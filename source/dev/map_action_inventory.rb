#!/usr/bin/env ruby

require "digest"
require "json"
require "optparse"

require_relative "map_corpus"

module GrayEngine
  # Value-free legacy action-form inventory (ENGINE_TRAVEL.md slice 2).
  #
  # Classifies wayto/timeto values by structural shape only. It never copies
  # a literal wayto/timeto string into its report; only counts, histograms,
  # and shape names are retained. This is the prerequisite census for the
  # real-map pack converter's typed action classifier: it tells the
  # converter which legacy forms are common enough to support and which
  # remain an explicit, unexecuted quarantine bucket.
  class MapActionInventory
    class ValidationError < StandardError; end

    MAX_SOURCE_BYTES = MapCorpus::MAX_SOURCE_BYTES
    MAX_ROOMS = MapCorpus::MAX_ROOMS
    KNOWN_FIELDS = MapCorpus::KNOWN_FIELDS
    REQUIRED_FIELDS = MapCorpus::REQUIRED_FIELDS
    MAX_WAYTO_VALUE_BYTES = 8192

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
      missing_required = Hash.new(0)
      invalid_room_records = 0
      wayto_total = 0
      invalid_destination_keys = 0
      wayto_shapes = Hash.new(0)
      compound_count = 0
      compound_segment_count_histogram = Hash.new(0)
      compound_segment_shapes = Hash.new(0)
      timeto_total = 0
      timeto_shapes = Hash.new(0)

      rooms.each do |room|
        unless room.is_a?(Hash)
          invalid_room_records += 1
          next
        end
        room.each_key { |field| field_presence[field] += 1 }
        REQUIRED_FIELDS.each do |field|
          missing_required[field] += 1 unless room.key?(field)
        end
        next unless room.key?("wayto") && room.key?("timeto")

        wayto = room.fetch("wayto")
        timeto = room.fetch("timeto")
        unless wayto.is_a?(Hash) && timeto.is_a?(Hash)
          raise ValidationError, "wayto and timeto must be objects"
        end

        wayto.each do |destination, value|
          wayto_total += 1
          invalid_destination_keys += 1 unless integer_key?(destination)
          shape, segment_count, segment_shapes = classify_wayto_value(value)
          wayto_shapes[shape] += 1
          next unless shape == "compound"

          compound_count += 1
          compound_segment_count_histogram[segment_count] += 1
          segment_shapes.each { |segment_shape| compound_segment_shapes[segment_shape] += 1 }
        end

        timeto.each_value do |value|
          timeto_total += 1
          timeto_shapes[timeto_shape(value)] += 1
        end
      end

      unknown_fields = field_presence.keys - KNOWN_FIELDS
      unless unknown_fields.empty?
        raise ValidationError, "unknown map fields: #{unknown_fields.sort.join(', ')}"
      end
      unless missing_required.values.all?(&:zero?)
        fields = missing_required.select { |_field, count| count.positive? }
        raise ValidationError, "missing required map fields: #{fields.sort.to_h.inspect}"
      end
      if invalid_room_records.positive?
        raise ValidationError, "invalid room records: #{invalid_room_records}"
      end

      {
        "schema_version" => 1,
        "source" => {
          "basename" => File.basename(source),
          "bytes" => bytes,
          "sha256" => Digest::SHA256.file(source).hexdigest
        },
        "wayto" => {
          "total" => wayto_total,
          "invalid_destination_keys" => invalid_destination_keys,
          "value_shapes" => wayto_shapes.sort.to_h,
          "compound" => {
            "count" => compound_count,
            "segment_count_histogram" =>
              compound_segment_count_histogram.sort.to_h.transform_keys(&:to_s),
            "segment_shapes" => compound_segment_shapes.sort.to_h
          }
        },
        "timeto" => {
          "total" => timeto_total,
          "value_shapes" => timeto_shapes.sort.to_h
        },
        "status" => "ok"
      }
    end

    def integer_key?(value)
      value.is_a?(String) && value.match?(/\A(?:0|[1-9]\d*)\z/)
    end

    # Returns [top_level_shape, segment_count, segment_shapes]. segment_count
    # and segment_shapes are only meaningful when the top-level shape is
    # "compound"; a non-compound value is classified the same way a single
    # compound segment would be.
    def classify_wayto_value(value)
      return ["null", 0, []] if value.nil?
      unless value.is_a?(String)
        raise ValidationError, "wayto value must be a string or null"
      end
      if value.bytesize > MAX_WAYTO_VALUE_BYTES
        raise ValidationError, "wayto value exceeds #{MAX_WAYTO_VALUE_BYTES} bytes"
      end

      if value.include?(";")
        segments = value.split(";", -1)
        shapes = segments.map { |segment| classify_segment(segment) }
        ["compound", segments.length, shapes]
      else
        [classify_segment(value), 0, []]
      end
    end

    def classify_segment(segment)
      trimmed = segment.strip
      return "empty" if trimmed.empty?
      return "go_phrase" if trimmed.match?(/\Ago\s+\S/i)
      return "climb_phrase" if trimmed.match?(/\A(?:cli|clim|climb)(\s|\z)/i)
      if trimmed.match?(/\A(?:wait|pause)\b/i)
        return trimmed.match?(/\d/) ? "wait_with_duration" : "wait"
      end
      return "single_word" if trimmed.match?(/\A[A-Za-z]+\z/)
      return "quoted_dialogue" if trimmed.include?('"') || trimmed.include?("'")

      "unclassified_residual"
    end

    def timeto_shape(value)
      return "null" if value.nil?
      return "numeric" if value.is_a?(Numeric)
      return "string" if value.is_a?(String)

      raise ValidationError, "timeto value must be numeric, string, or null"
    end
  end
end

if $PROGRAM_NAME == __FILE__
  options = {}
  parser = OptionParser.new do |opts|
    opts.banner = "Usage: ruby map_action_inventory.rb [--output PATH] MAP_FILE_OR_DIRECTORY"
    opts.on("--output PATH", "Write JSON report") { |value| options[:output] = value }
  end
  parser.parse!
  abort parser.to_s unless ARGV.length == 1

  begin
    report = GrayEngine::MapActionInventory.new(ARGV.first).run
    json = JSON.pretty_generate(report)
    if options[:output]
      File.write(options[:output], json + "\n")
      puts options[:output]
    else
      puts json
    end
  rescue GrayEngine::MapActionInventory::ValidationError => error
    warn "map-action-inventory-error|#{error.message}"
    exit 1
  end
end
