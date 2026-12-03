#!/usr/bin/env ruby
# frozen_string_literal: true

# apply_combat_help.rb - write the plain-language help in combat-help.yaml
# into combat-trainer.manifest.yaml (Brachius 2026-10-10). The sheet is the
# generator's YAML.dump output, so load, replace the help lines, dump with
# the same header. Only `help` changes; every other key stays as it is.
#
#   ruby apply_combat_help.rb [path to combat-trainer.manifest.yaml]

require "yaml"

manifest_path = ARGV[0] || File.join(__dir__, "..", "graydr-engine-lab-source",
                                     "deploy", "common", "scripts",
                                     "combat-trainer.manifest.yaml")
overrides = YAML.safe_load(File.read(File.join(__dir__, "combat-help.yaml"), encoding: "UTF-8"))
text = File.read(manifest_path, encoding: "UTF-8")
header = text.lines.take_while { |line| line.start_with?("#") }.join
document = YAML.safe_load(text)

ids = document["fields"].map { |field| field["id"] }
unknown = overrides.keys - ids
abort "combat-help.yaml names settings the sheet does not have: #{unknown.join(', ')}" unless unknown.empty?

changed = 0
document["fields"].each do |field|
  next unless overrides.key?(field["id"])
  next if field["help"] == overrides[field["id"]]
  field["help"] = overrides[field["id"]]
  changed += 1
end

File.write(manifest_path, header + YAML.dump(document).sub(/\A---\s*\n/, ""))
puts "apply-combat-help|changed=#{changed}|total=#{overrides.size}|#{manifest_path}"
