#!/usr/bin/env ruby

require "digest"
require "json"
require "optparse"
require "pathname"
require "psych"
require "set"

module GrayEngine
  class ConfigurationCorpus
    ISSUE_KEYS = %w[
      parse_failures
      duplicate_keys
      missing_includes
      include_cycles
      non_scalar_keys
      unresolved_aliases
      invalid_includes
      multiple_documents
    ].freeze
    MAX_ISSUES_PER_TYPE = 100
    MAX_MESSAGE_BYTES = 300

    def initialize(profiles_root, data_root)
      @profiles_root = File.expand_path(profiles_root)
      @data_root = File.expand_path(data_root)
      @issues = ISSUE_KEYS.to_h { |key| [key, []] }
      @issue_totals = ISSUE_KEYS.to_h { |key| [key, 0] }
    end

    def run
      profile_records = analyze_files(profile_paths, @profiles_root)
      data_records = analyze_files(data_paths, @data_root)
      include_graph = analyze_include_graph(profile_records)

      {
        "schema_version" => 1,
        "status" => @issue_totals.values.all?(&:zero?) ? "ok" : "invalid",
        "profiles" => summarize(profile_records),
        "data" => summarize(data_records),
        "include_graph" => include_graph,
        "issues" => @issues,
        "issue_totals" => @issue_totals,
        "issues_truncated" => ISSUE_KEYS.to_h do |key|
          [key, @issue_totals.fetch(key) - @issues.fetch(key).length]
        end
      }
    end

    private

    def profile_paths
      Dir.glob(File.join(@profiles_root, "*.yaml")).sort
    end

    def data_paths
      (Dir.glob(File.join(@data_root, "*.yaml")) +
        Dir.glob(File.join(@data_root, "custom", "*.yaml"))).sort
    end

    def analyze_files(paths, root)
      paths.map { |path| analyze_file(path, root) }
    end

    def analyze_file(path, root)
      source = File.binread(path)
      record = empty_record(relative_name(path, root), source.bytesize)
      stream = Psych.parse_stream(source, filename: path)
      documents = stream.children
      record["documents"] = documents.length
      add_issue("multiple_documents", "file" => record["file"], "documents" => documents.length) if documents.length > 1

      anchors = Set.new
      alias_names = []
      documents.each do |document|
        walk(document.root, record, anchors, alias_names, 1) if document.root
      end
      record["anchors"] = anchors.length
      record["aliases"] = alias_names.length
      alias_names.reject { |name| anchors.include?(name) }.uniq.sort.each do |name|
        add_issue(
          "unresolved_aliases",
          "file" => record["file"],
          "alias_sha256" => Digest::SHA256.hexdigest(name.to_s)
        )
      end
      record["includes"] = extract_includes(documents.first&.root, record["file"])
      record
    rescue Psych::SyntaxError => error
      add_issue(
        "parse_failures",
        "file" => record["file"],
        "line" => error.line,
        "column" => error.column,
        "message" => bounded(error.problem || error.message)
      )
      record
    end

    def empty_record(file, bytes)
      {
        "file" => file,
        "bytes" => bytes,
        "documents" => 0,
        "nodes" => 0,
        "maximum_depth" => 0,
        "maximum_mapping_entries" => 0,
        "maximum_sequence_items" => 0,
        "maximum_scalar_bytes" => 0,
        "maximum_key_bytes" => 0,
        "anchors" => 0,
        "aliases" => 0,
        "merge_keys" => 0,
        "includes" => []
      }
    end

    def walk(node, record, anchors, alias_names, depth)
      return unless node

      record["nodes"] += 1
      record["maximum_depth"] = [record["maximum_depth"], depth].max
      anchor = node.respond_to?(:anchor) ? node.anchor : nil
      anchors.add(anchor) unless anchor.nil? || anchor.empty? || node.is_a?(Psych::Nodes::Alias)

      case node
      when Psych::Nodes::Mapping
        pairs = node.children.each_slice(2).to_a
        record["maximum_mapping_entries"] = [record["maximum_mapping_entries"], pairs.length].max
        seen_keys = Set.new
        pairs.each do |key_node, value_node|
          if key_node.is_a?(Psych::Nodes::Scalar)
            key = key_node.value.to_s
            record["maximum_key_bytes"] = [record["maximum_key_bytes"], key.bytesize].max
            if seen_keys.include?(key)
              add_issue(
                "duplicate_keys",
                "file" => record["file"],
                "line" => key_node.start_line.to_i + 1,
                "key_sha256" => Digest::SHA256.hexdigest(key)
              )
            end
            seen_keys.add(key)
            record["merge_keys"] += 1 if key == "<<"
          else
            add_issue(
              "non_scalar_keys",
              "file" => record["file"],
              "line" => key_node.start_line.to_i + 1
            )
          end
          walk(key_node, record, anchors, alias_names, depth + 1)
          walk(value_node, record, anchors, alias_names, depth + 1)
        end
      when Psych::Nodes::Sequence
        record["maximum_sequence_items"] = [record["maximum_sequence_items"], node.children.length].max
        node.children.each { |child| walk(child, record, anchors, alias_names, depth + 1) }
      when Psych::Nodes::Scalar
        record["maximum_scalar_bytes"] = [record["maximum_scalar_bytes"], node.value.to_s.bytesize].max
      when Psych::Nodes::Alias
        alias_names << node.anchor.to_s
      else
        node.children.each { |child| walk(child, record, anchors, alias_names, depth + 1) } if node.respond_to?(:children)
      end
    end

    def extract_includes(root, file)
      return [] unless root.is_a?(Psych::Nodes::Mapping)

      includes = []
      root.children.each_slice(2) do |key_node, value_node|
        next unless key_node.is_a?(Psych::Nodes::Scalar) && key_node.value == "include"

        unless value_node.is_a?(Psych::Nodes::Sequence)
          add_issue("invalid_includes", "file" => file, "line" => value_node.start_line.to_i + 1)
          next
        end
        value_node.children.each do |child|
          if child.is_a?(Psych::Nodes::Scalar) && !child.value.to_s.empty?
            includes << child.value.to_s
          else
            add_issue("invalid_includes", "file" => file, "line" => child.start_line.to_i + 1)
          end
        end
      end
      includes
    end

    def analyze_include_graph(records)
      known = records.to_h { |record| [record["file"], record] }
      adjacency = known.keys.to_h { |file| [file, []] }
      edge_count = 0

      records.each do |record|
        record["includes"].each do |suffix|
          target = "include-#{suffix}.yaml"
          unless known.key?(target)
            add_issue("missing_includes", "file" => record["file"], "target" => target)
            next
          end
          adjacency.fetch(record["file"]) << target
          edge_count += 1
        end
      end
      adjacency.each_value(&:sort!)

      cycle_signatures = Set.new
      visiting = Set.new
      visited = Set.new
      stack = []
      visit = lambda do |file|
        if visiting.include?(file)
          start = stack.index(file) || 0
          cycle = stack[start..] + [file]
          signature = cycle[0...-1].sort.join("|")
          unless cycle_signatures.include?(signature)
            cycle_signatures.add(signature)
            add_issue("include_cycles", "files" => cycle)
          end
          return
        end
        return if visited.include?(file)

        visiting.add(file)
        stack << file
        adjacency.fetch(file, []).each { |target| visit.call(target) }
        stack.pop
        visiting.delete(file)
        visited.add(file)
      end
      adjacency.keys.sort.each { |file| visit.call(file) }

      maximum_depth = adjacency.keys.map do |file|
        longest_include_path(file, adjacency, Set.new)
      end.max || 0

      {
        "node_count" => adjacency.length,
        "edge_count" => edge_count,
        "maximum_depth" => maximum_depth
      }
    end

    def longest_include_path(file, adjacency, path)
      return 0 if path.include?(file)

      targets = adjacency.fetch(file, [])
      return 0 if targets.empty?

      next_path = path.dup.add(file)
      1 + targets.map { |target| longest_include_path(target, adjacency, next_path) }.max
    end

    def summarize(records)
      public_records = records.map { |record| record.reject { |key, _value| key == "includes" } }
      {
        "file_count" => records.length,
        "total_bytes" => records.sum { |record| record["bytes"] },
        "maximum_file_bytes" => maximum(records, "bytes"),
        "maximum_depth" => maximum(records, "maximum_depth"),
        "maximum_nodes" => maximum(records, "nodes"),
        "maximum_mapping_entries" => maximum(records, "maximum_mapping_entries"),
        "maximum_sequence_items" => maximum(records, "maximum_sequence_items"),
        "maximum_scalar_bytes" => maximum(records, "maximum_scalar_bytes"),
        "maximum_key_bytes" => maximum(records, "maximum_key_bytes"),
        "anchors" => records.sum { |record| record["anchors"] },
        "aliases" => records.sum { |record| record["aliases"] },
        "merge_keys" => records.sum { |record| record["merge_keys"] },
        "files" => public_records
      }
    end

    def maximum(records, key)
      records.map { |record| record[key] }.max || 0
    end

    def relative_name(path, root)
      Pathname.new(path).relative_path_from(Pathname.new(root)).to_s.tr("\\", "/")
    end

    def add_issue(type, details)
      @issue_totals[type] += 1
      list = @issues.fetch(type)
      list << details if list.length < MAX_ISSUES_PER_TYPE
    end

    def bounded(value)
      text = value.to_s.encode("UTF-8", invalid: :replace, undef: :replace)
      return text if text.bytesize <= MAX_MESSAGE_BYTES

      text.byteslice(0, MAX_MESSAGE_BYTES).to_s.force_encoding("UTF-8").scrub
    end
  end
end

if $PROGRAM_NAME == __FILE__
  options = {}
  OptionParser.new do |parser|
    parser.banner = "Usage: configuration_corpus.rb --profiles DIR --data DIR --output FILE"
    parser.on("--profiles DIR") { |value| options[:profiles] = value }
    parser.on("--data DIR") { |value| options[:data] = value }
    parser.on("--output FILE") { |value| options[:output] = value }
  end.parse!

  missing = %i[profiles data output].reject { |key| options[key] }
  abort("missing required options: #{missing.join(', ')}") unless missing.empty?

  report = GrayEngine::ConfigurationCorpus.new(options[:profiles], options[:data]).run
  File.write(options[:output], JSON.pretty_generate(report) + "\n")
  exit(report.fetch("status") == "ok" ? 0 : 1)
end
