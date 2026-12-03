# Offline converter: Lich base-spells.yaml -> GrayDR Lua spell data.
#
# Per project doctrine, we use the FACTS in Lich's data (game message
# patterns, spell properties collected by the community over years) but
# not its organization. This runs offline, once per refresh; the GrayDR
# runtime never opens the Lich file.
#
# Usage: ruby convert_spell_data.rb <base-spells.yaml> <output.lua>

require 'yaml'

SOURCE = ARGV[0] || 'C:/Ruby4Lich5/Lich5/scripts/data/base-spells.yaml'
OUTPUT = ARGV[1] || 'C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/engine-lab-0.3.5-soaked-travel-20260815/scripts/lib/40-spell-data.lua'

# Per-spell properties we carry over. Everything else in the Lich file
# is either a Lich-internal training default or derivable at runtime.
SPELL_FIELDS = %w[
  abbrev skill guild mana mana_type prep cyclic ritual harmless
  triggers_justice expire heavy metamagic invisibility recast
].freeze

BARB_FIELDS = %w[type start_command activated_message expired_message].freeze

def lua_string(value)
  s = value.to_s
  escaped = s.gsub('\\', '\\\\\\\\').gsub('"', '\\"').gsub("\n", '\\n')
  "\"#{escaped}\""
end

def lua_scalar(value)
  case value
  when true, false then value.to_s
  when Numeric then value.to_s
  else lua_string(value)
  end
end

def lua_list(items, indent)
  pad = ' ' * indent
  lines = items.map { |item| "#{pad}#{lua_string(item)}," }
  "{\n#{lines.join("\n")}\n#{' ' * (indent - 2)}}"
end

def lua_flat_map(hash, fields, indent)
  pad = ' ' * indent
  entries = fields.select { |field| !hash[field].nil? }
                  .map { |field| "#{pad}#{field} = #{lua_scalar(hash[field])}," }
  "{\n#{entries.join("\n")}\n#{' ' * (indent - 2)}}"
end

data = YAML.unsafe_load(File.read(SOURCE))

out = +""
out << "-- GENERATED DATA FILE - regenerate with\n"
out << "--   ruby graydr-engine-lab-tooling/convert_spell_data.rb\n"
out << "-- Source facts: Lich base-spells.yaml (community-collected game\n"
out << "-- messages and spell properties). Converted #{Time.now.strftime('%Y-%m-%d')}.\n"
out << "-- Small live-verified additions are fine here - comment them so a\n"
out << "-- regeneration knows to keep them.\n\n"
out << "dr_spell_data = {\n"

%w[prep_messages cast_messages charge_messages invoke_messages segue_messages khri_preps].each do |key|
  list = data[key]
  raise "missing #{key}" unless list.is_a?(Array)
  out << "  #{key} = #{lua_list(list, 4)},\n\n"
end

out << "  barb_abilities = {\n"
(data['barb_abilities'] || {}).each do |name, properties|
  out << "    [#{lua_string(name)}] = #{lua_flat_map(properties, BARB_FIELDS, 6)},\n"
end
out << "  },\n\n"

out << "  spells = {\n"
(data['spell_data'] || {}).each do |name, properties|
  next unless properties.is_a?(Hash)
  out << "    [#{lua_string(name)}] = #{lua_flat_map(properties, SPELL_FIELDS, 6)},\n"
end
out << "  },\n"
out << "}\n"

File.write(OUTPUT, out)
counts = "spells=#{(data['spell_data'] || {}).size} barb=#{(data['barb_abilities'] || {}).size}"
%w[prep_messages cast_messages charge_messages invoke_messages segue_messages khri_preps].each do |key|
  counts << " #{key}=#{data[key].size}"
end
puts "wrote #{OUTPUT} (#{counts})"
