# Offline, one-way converter for data\dragonrealms-xml-baselines raw
# captures into plain replay fixtures EngineDevLab accepts via --fixture.
# Two input shapes:
#   *.xml.gz      pure concatenated server stream — gunzip only
#   *.raw.log.gz  Lich diagnostic snapshot — drop the header through the
#                 "--- RAW SERVER BUFFER ---" line and every
#                 "----- RAW ENTRY N -----" delimiter line
# Output is LF-normalized (the replay loader restores CRLF), written as
# <base>.converted.xml beside the input or under --out-dir. The GrayDR
# runtime never opens the originals; this is the offline conversion the
# project doctrine requires.
#
# Usage: ruby baseline_convert.rb INPUT.gz [INPUT2.gz ...] [--out-dir DIR]

require "zlib"
require "fileutils"

args = ARGV.dup
out_dir = nil
if (index = args.index("--out-dir"))
  out_dir = args[index + 1]
  abort "--out-dir requires a directory" if out_dir.nil?
  args.slice!(index, 2)
  FileUtils.mkdir_p(out_dir)
end
abort "Usage: ruby baseline_convert.rb INPUT.gz [...] [--out-dir DIR]" if args.empty?

RAW_ENTRY = /\A----- RAW ENTRY \d+ -----\s*\z/.freeze
BUFFER_MARK = "--- RAW SERVER BUFFER ---".freeze

args.each do |input|
  abort "Not found: #{input}" unless File.file?(input)
  data = Zlib::GzipReader.open(input, encoding: "BINARY") { |gz| gz.read }
  data.force_encoding("BINARY")
  data.gsub!("\r\n", "\n")

  entries = nil
  if data.start_with?("Raw Lich diagnostic snapshot")
    lines = data.split("\n", -1)
    mark = lines.index { |line| line.strip == BUFFER_MARK }
    abort "Snapshot missing '#{BUFFER_MARK}': #{input}" if mark.nil?
    body = lines[(mark + 1)..-1]
    entries = body.count { |line| line =~ RAW_ENTRY }
    body.reject! { |line| line =~ RAW_ENTRY }
    data = body.join("\n")
  end
  data << "\n" unless data.empty? || data.end_with?("\n")

  base = File.basename(input).sub(/\.gz\z/, "").sub(/\.(xml|raw\.log)\z/, "")
  output = File.join(out_dir || File.dirname(input), "#{base}.converted.xml")
  File.binwrite(output, data)
  detail = entries ? "snapshot entries=#{entries}" : "pure stream"
  puts "converted|#{input}|#{output}|bytes=#{data.bytesize}|#{detail}"
end
