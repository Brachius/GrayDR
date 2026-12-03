# frozen_string_literal: true

# Restores the migrated Lich base layer as GrayDR's global/default layer and
# removes only character copies that have provenance as inherited defaults.
# Explicit keys in each original <Character>-setup.yaml are preserved even
# when they happen to equal the base value.

require "optparse"
require "yaml"

options = {
  engine: "C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/profiles/default/engine.yaml",
  fragment: "C:/LUAScriptEngine/combat-port/combat-config-fragment.yaml",
  profiles: "C:/Ruby4Lich5/Lich5/scripts/profiles",
  out: File.join(__dir__, "engine-cleaned-preview.yaml"),
  apply: false,
}
OptionParser.new do |parser|
  parser.on("--engine PATH") { |value| options[:engine] = value }
  parser.on("--fragment PATH") { |value| options[:fragment] = value }
  parser.on("--profiles DIR") { |value| options[:profiles] = value }
  parser.on("--out PATH") { |value| options[:out] = value }
  parser.on("--apply") { options[:apply] = true }
end.parse!

document = YAML.unsafe_load_file(options[:engine]) || {}
fragment = YAML.unsafe_load_file(options[:fragment]) || {}
defaults = fragment.fetch("global")
global = document["global"] ||= {}
characters = document.fetch("characters")
defaults.each { |key, value| global[key] = value unless global.key?(key) }

removed_defaults = Hash.new(0)
removed_spell_lists = Hash.new(0)
characters.each do |name, character|
  profile_path = File.join(options[:profiles], "#{name}-setup.yaml")
  explicit = File.exist?(profile_path) ? (YAML.unsafe_load_file(profile_path) || {}) : {}
  defaults.each do |key, value|
    next unless character.key?(key) && character[key] == value
    next if explicit.key?(key)

    character.delete(key)
    removed_defaults[name] += 1
  end
  if character["character"].is_a?(Hash)
    removed_spell_lists[name] += 1 if character["character"].delete("known_spells")
  end
  if character["magic"].is_a?(Hash)
    removed_spell_lists[name] += 1 if character["magic"].delete("known_spells")
    character.delete("magic") if character["magic"].empty?
  end
end

yaml = YAML.dump(document)
target = options[:apply] ? options[:engine] : options[:out]
temporary = "#{target}.tmp-#{Process.pid}"
File.binwrite(temporary, yaml)
File.rename(temporary, target)
puts "configuration-cleanup|mode=#{options[:apply] ? 'apply' : 'preview'}|" \
     "global_defaults=#{defaults.size}|removed_defaults=#{removed_defaults.values.sum}|" \
     "removed_spell_lists=#{removed_spell_lists.values.sum}|target=#{target}"
removed_defaults.sort.each do |name, count|
  puts "character=#{name}|removed_inherited=#{count}|removed_spell_lists=#{removed_spell_lists[name]}"
end
