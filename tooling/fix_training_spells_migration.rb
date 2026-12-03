# Repairs the 2026-08-23 migration's training_spells routing (user-authorized):
# Lich's training_spells were copied to crafting.training_spells (the
# while-crafting casting slot, which the user never used) instead of
# magic.training.spells (what utility-/ward-/sorcery-train actually read).
#
# - Fills magic.training.spells for every character except Brachius,
#   ADD-ONLY per skill key, resolving full spell names from the packaged
#   spell data (abbrev kept as override only when a name is ambiguous).
# - Removes crafting.training_spells from EVERY character (user directive:
#   no spell casting at all during crafting).
# - Backs up engine.yaml to D:\LUABackup first.
require "yaml"
require "fileutils"

ENGINE_YAML = "C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/profiles/default/engine.yaml"
SPELL_DATA = "C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-source/deploy/common/scripts/lib/40-spell-data.lua"
LICH_PROFILES = "C:/Ruby4Lich5/Lich5/scripts/profiles"
FIX_CHARACTERS = %w[Alaint Tirax Jang Dehaka Braxa]
TRAINER_SKILLS = %w[Utility Warding Sorcery]

# abbrev(downcased) -> list of full spell names, from packaged spell data.
names_by_abbrev = Hash.new { |hash, key| hash[key] = [] }
current_name = nil
File.foreach(SPELL_DATA) do |line|
  if (match = line.match(/\[\"([^\"]+)\"\]\s*=\s*\{/))
    current_name = match[1]
  elsif current_name && (match = line.match(/abbrev\s*=\s*\"([^\"]+)\"/))
    names_by_abbrev[match[1].downcase] << current_name
    current_name = nil
  end
end
abort("spell data parse produced nothing") if names_by_abbrev.empty?

stamp = Time.now.strftime("%Y%m%d-%H%M%S")
backup = "D:/LUABackup/engine-yaml-pre-training-spells-fix-#{stamp}"
FileUtils.cp(ENGINE_YAML, backup)
puts "backup|#{backup}"

doc = YAML.load_file(ENGINE_YAML, aliases: true)
characters = doc.fetch("characters")

added = []
skipped = []
unresolved = []
FIX_CHARACTERS.each do |name|
  profile = File.join(LICH_PROFILES, "#{name}-setup.yaml")
  next unless File.exist?(profile)
  lich = YAML.load_file(profile, aliases: true)["training_spells"] || {}
  character = characters[name] or abort("#{name} missing from engine.yaml")
  lich.each do |skill, entry|
    next unless TRAINER_SKILLS.include?(skill)
    target = ((character["magic"] ||= {})["training"] ||= {})
    spells = (target["spells"] ||= {})
    if spells.key?(skill)
      skipped << "#{name}/#{skill} (already configured)"
      next
    end
    abbrev = entry["abbrev"].to_s
    matches = names_by_abbrev[abbrev.downcase]
    built = {}
    if matches.length == 1
      built["name"] = matches.first
    else
      built["abbrev"] = abbrev
      unresolved << "#{name}/#{skill} abbrev=#{abbrev} matches=#{matches.inspect}"
    end
    built["mana"] = entry["mana"] if entry["mana"]
    built["cambrinth"] = entry["cambrinth"] if entry["cambrinth"]
    built["symbiosis"] = true if entry["symbiosis"] == true
    built["tattoo"] = true if entry["tattoo"] == true
    spells[skill] = built
    added << "#{name}/#{skill} -> #{built["name"] || abbrev}"
  end
end

removed = []
characters.each do |name, character|
  crafting = character["crafting"]
  next unless crafting.is_a?(Hash) && crafting.key?("training_spells")
  crafting.delete("training_spells")
  character.delete("crafting") if crafting.empty?
  removed << name
end

File.write(ENGINE_YAML, doc.to_yaml)
puts "added|#{added.join(", ")}"
puts "skipped|#{skipped.empty? ? "none" : skipped.join(", ")}"
puts "unresolved-abbrev|#{unresolved.empty? ? "none" : unresolved.join("; ")}"
puts "removed-crafting-training-spells|#{removed.join(", ")}"
