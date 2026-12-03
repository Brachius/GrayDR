#!/usr/bin/env ruby

require "digest"
require "json"
require "optparse"
require "pathname"

module GrayEngine
  class MapCorpus
    class ValidationError < StandardError; end

    MAX_SOURCE_BYTES = 64 * 1024 * 1024
    MAX_ROOMS = 100_000
    KNOWN_FIELDS = %w[
      check_location climate description id image image_coords location paths
      tags terrain timeto title uid unique_loot wayto
    ].freeze
    REQUIRED_FIELDS = %w[id timeto wayto].freeze

    def initialize(input)
      @input = File.expand_path(input)
    end

    def run
      source = resolve_source
      bytes = File.size(source)
      raise ValidationError, "map source is empty" if bytes.zero?
      if bytes > MAX_SOURCE_BYTES
        raise ValidationError, "map source exceeds #{MAX_SOURCE_BYTES} bytes"
      end

      document = JSON.parse(File.binread(source))
      raise ValidationError, "map root must be an array" unless document.is_a?(Array)
      if document.length > MAX_ROOMS
        raise ValidationError, "map exceeds #{MAX_ROOMS} rooms"
      end

      analyze(source, bytes, document)
    rescue JSON::ParserError => error
      raise ValidationError, "invalid map JSON: #{error.message.lines.first.to_s.strip}"
    end

    private

    def resolve_source
      if File.file?(@input)
        return @input
      elsif File.directory?(@input)
        candidates = Dir.glob(File.join(@input, "map-*.json")).sort
        raise ValidationError, "no map-*.json source found" if candidates.empty?

        return candidates.last
      end
      raise ValidationError, "map source does not exist"
    end

    def analyze(source, bytes, rooms)
      field_presence = Hash.new(0)
      ids = {}
      duplicate_ids = 0
      missing_required = Hash.new(0)
      invalid_room_records = 0
      rooms.each do |room|
        unless room.is_a?(Hash)
          invalid_room_records += 1
          next
        end
        room.each_key { |field| field_presence[field] += 1 }
        REQUIRED_FIELDS.each do |field|
          missing_required[field] += 1 unless room.key?(field)
        end
        id = room["id"]
        unless id.is_a?(Integer) && id >= 0
          invalid_room_records += 1
          next
        end
        duplicate_ids += 1 if ids.key?(id)
        ids[id] = true
      end

      unknown_fields = field_presence.keys - KNOWN_FIELDS
      unless unknown_fields.empty?
        raise ValidationError, "unknown map fields: #{unknown_fields.sort.join(', ')}"
      end
      unless missing_required.values.all?(&:zero?)
        fields = missing_required.select { |_field, count| count.positive? }
        raise ValidationError, "missing required map fields: #{fields.sort.to_h.inspect}"
      end
      if invalid_room_records.positive? || duplicate_ids.positive?
        raise ValidationError,
              "invalid rooms=#{invalid_room_records} duplicate_ids=#{duplicate_ids}"
      end

      graph = graph_metrics(rooms, ids)
      text = text_metrics(rooms)
      {
        "schema_version" => 1,
        "source" => {
          "basename" => File.basename(source),
          "bytes" => bytes,
          "sha256" => Digest::SHA256.file(source).hexdigest
        },
        "rooms" => {
          "count" => rooms.length,
          "minimum_id" => ids.keys.min || 0,
          "maximum_id" => ids.keys.max || 0,
          "id_gaps" => id_gap_count(ids),
          "field_presence" => field_presence.sort.to_h
        },
        "graph" => graph,
        "text" => text,
        "status" => "ok"
      }
    end

    def id_gap_count(ids)
      return 0 if ids.empty?

      (ids.keys.max - ids.keys.min + 1) - ids.length
    end

    def graph_metrics(rooms, ids)
      edges = 0
      timing_edges = 0
      maximum_out_degree = 0
      missing_destinations = 0
      invalid_destination_keys = 0
      wayto_without_timeto = 0
      timeto_without_wayto = 0
      wayto_types = Hash.new(0)
      timeto_types = Hash.new(0)
      maximum_wayto_value_bytes = 0
      maximum_timeto_value_bytes = 0

      rooms.each do |room|
        wayto = room.fetch("wayto")
        timeto = room.fetch("timeto")
        unless wayto.is_a?(Hash) && timeto.is_a?(Hash)
          raise ValidationError, "wayto and timeto must be objects"
        end
        edges += wayto.length
        timing_edges += timeto.length
        maximum_out_degree = [maximum_out_degree, wayto.length].max
        wayto_without_timeto += (wayto.keys - timeto.keys).length
        timeto_without_wayto += (timeto.keys - wayto.keys).length

        wayto.each do |destination, value|
          destination_id = integer_key(destination)
          if destination_id.nil?
            invalid_destination_keys += 1
          elsif !ids.key?(destination_id)
            missing_destinations += 1
          end
          wayto_types[value_type(value)] += 1
          maximum_wayto_value_bytes = [
            maximum_wayto_value_bytes, serialized_bytes(value)
          ].max
        end
        timeto.each_value do |value|
          timeto_types[value_type(value)] += 1
          maximum_timeto_value_bytes = [
            maximum_timeto_value_bytes, serialized_bytes(value)
          ].max
        end
      end

      {
        "edges" => edges,
        "timing_edges" => timing_edges,
        "maximum_out_degree" => maximum_out_degree,
        "missing_destination_edges" => missing_destinations,
        "invalid_destination_keys" => invalid_destination_keys,
        "wayto_without_timeto" => wayto_without_timeto,
        "timeto_without_wayto" => timeto_without_wayto,
        "wayto_value_types" => wayto_types.sort.to_h,
        "timeto_value_types" => timeto_types.sort.to_h,
        "maximum_wayto_value_bytes" => maximum_wayto_value_bytes,
        "maximum_timeto_value_bytes" => maximum_timeto_value_bytes
      }
    end

    def integer_key(value)
      return nil unless value.is_a?(String) && value.match?(/\A(?:0|[1-9]\d*)\z/)

      value.to_i
    end

    def serialized_bytes(value)
      value.is_a?(String) ? value.encode(Encoding::UTF_8).bytesize :
        JSON.generate(value).bytesize
    end

    def value_type(value)
      return "null" if value.nil?
      return "number" if value.is_a?(Numeric)

      value.class.name.downcase
    end

    def text_metrics(rooms)
      result = {
        "title_variants" => 0,
        "description_variants" => 0,
        "path_variants" => 0,
        "tag_assignments" => 0,
        "unique_tags" => 0,
        "uid_assignments" => 0,
        "unique_uids" => 0,
        "maximum_titles_per_room" => 0,
        "maximum_descriptions_per_room" => 0,
        "maximum_paths_per_room" => 0,
        "maximum_tags_per_room" => 0,
        "maximum_uids_per_room" => 0,
        "maximum_title_utf8_bytes" => 0,
        "maximum_description_utf8_bytes" => 0,
        "maximum_path_utf8_bytes" => 0,
        "maximum_tag_utf8_bytes" => 0,
        "maximum_uid_utf8_bytes" => 0,
        "path_value_types" => {},
        "uid_value_types" => {}
      }
      unique_tags = {}
      unique_uids = {}
      rooms.each do |room|
        accumulate_value_array(result, room, "title", "title", [String])
        accumulate_value_array(result, room, "description", "description", [String])
        accumulate_value_array(result, room, "paths", "path", [String, NilClass])
        tags = accumulate_value_array(result, room, "tags", "tag", [String])
        uids = accumulate_value_array(result, room, "uid", "uid", [Integer])
        tags.each { |value| unique_tags[value] = true }
        uids.each { |value| unique_uids[value] = true }
      end
      result["unique_tags"] = unique_tags.length
      result["unique_uids"] = unique_uids.length
      result
    end

    def accumulate_value_array(result, room, field, singular, allowed_classes)
      values = room[field] || []
      unless values.is_a?(Array) && values.all? { |value| allowed_classes.any? { |type| value.is_a?(type) } }
        expected = allowed_classes.map(&:name).join(" or ")
        raise ValidationError, "#{field} must be an array of #{expected} values"
      end
      result["#{singular}_variants"] += values.length if %w[title description path].include?(singular)
      result["#{singular}_assignments"] += values.length if %w[tag uid].include?(singular)
      result["maximum_#{singular == 'path' ? 'paths' : singular + 's'}_per_room"] = [
        result.fetch("maximum_#{singular == 'path' ? 'paths' : singular + 's'}_per_room"),
        values.length
      ].max
      values.each do |value|
        key = "maximum_#{singular}_utf8_bytes"
        result[key] = [result.fetch(key), serialized_bytes(value)].max
      end
      if %w[path uid].include?(singular)
        types = Hash.new(0)
        result.fetch("#{singular}_value_types").each { |type, count| types[type] = count }
        values.each { |value| types[value_type(value)] += 1 }
        result["#{singular}_value_types"] = types.sort.to_h
      end
      values
    end
  end
end

if $PROGRAM_NAME == __FILE__
  options = {}
  parser = OptionParser.new do |opts|
    opts.banner = "Usage: ruby map_corpus.rb [--output PATH] MAP_FILE_OR_DIRECTORY"
    opts.on("--output PATH", "Write JSON report") { |value| options[:output] = value }
  end
  parser.parse!
  abort parser.to_s unless ARGV.length == 1

  begin
    report = GrayEngine::MapCorpus.new(ARGV.first).run
    json = JSON.pretty_generate(report)
    if options[:output]
      File.write(options[:output], json + "\n")
      puts options[:output]
    else
      puts json
    end
  rescue GrayEngine::MapCorpus::ValidationError => error
    warn "map-corpus-error|#{error.message}"
    exit 1
  end
end
