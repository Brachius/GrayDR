# frozen_string_literal: true

# One-time, idempotent engine.yaml migration for the configuration retirement
# batch introduced after Engine Lab 0.5.61.
#
# - runestone_storage -> magic.runestone_storage
# - removes the unused Pick quick-threshold fields
# - adds workorders.diff.default = challenging beside existing overrides
# - converts training_abilities maps to ordered rows for Studio's name dropdown
# - folds effective cast_only_to_train into each offensive-spell row
#
# Check mode is read-only. Apply mode creates or reuses a verified backup in
# D:\LUABackup before replacing the profile.

require "digest"
require "fileutils"
require "optparse"
require "tempfile"
require "yaml"

options = {
  profile: nil,
  source: File.expand_path("../graydr-engine-lab-source", __dir__),
  backup_root: "D:/LUABackup",
  apply: false,
}
OptionParser.new do |parser|
  parser.on("--profile FILE") { |value| options[:profile] = value }
  parser.on("--source DIR") { |value| options[:source] = value }
  parser.on("--backup-root DIR") { |value| options[:backup_root] = value }
  parser.on("--apply") { options[:apply] = true }
end.parse!
abort("--profile required") unless options[:profile]

profile_path = File.expand_path(options[:profile])
runtime_path = File.join(
  options[:source], "deploy", "common", "scripts", "lib",
  "64-combat-processes.lua"
)
runtime = File.read(runtime_path)
ability_match = runtime.match(
  /processes\.TRAINING_ABILITY_NAMES\s*=\s*\{(.*?)^\}/m,
)
abort("TRAINING_ABILITY_NAMES not found in #{runtime_path}") unless ability_match
ability_names = ability_match[1].scan(/"([^"]+)"/).flatten
ability_by_lower = ability_names.to_h { |name| [name.downcase, name] }

document = YAML.load_file(profile_path, aliases: true) || {}
abort("engine.yaml root must be a map") unless document.is_a?(Hash)
global = document["global"] ||= {}
characters = document["characters"] ||= {}
abort("global must be a map") unless global.is_a?(Hash)
abort("characters must be a map") unless characters.is_a?(Hash)

changes = []

deep_copy = lambda do |value|
  Marshal.load(Marshal.dump(value))
end

normalize_cooldown = lambda do |value|
  next value unless value.is_a?(String) && value.match?(/\A\d+\z/)

  value.to_i
end

convert_training_abilities = lambda do |scope, scope_name|
  value = scope["training_abilities"]
  return unless value.is_a?(Hash) || value.is_a?(Array)

  rows = if value.is_a?(Hash)
    value.map do |configured_name, spec|
      canonical = ability_by_lower[configured_name.to_s.downcase]
      abort("#{scope_name}: unknown training ability #{configured_name.inspect}") unless canonical
      if spec.is_a?(Hash)
        { "name" => canonical }.merge(spec).tap do |row|
          row["cooldown"] = normalize_cooldown.call(row["cooldown"])
        end
      else
        {
          "name" => canonical,
          "cooldown" => normalize_cooldown.call(spec),
        }
      end
    end
  else
    value.map.with_index do |entry, index|
      abort("#{scope_name}.training_abilities[#{index}] must be a map") unless entry.is_a?(Hash)
      canonical = ability_by_lower[entry["name"].to_s.downcase]
      abort("#{scope_name}: unknown training ability #{entry['name'].inspect}") unless canonical
      entry.merge("name" => canonical).tap do |row|
        row["cooldown"] = normalize_cooldown.call(row["cooldown"])
      end
    end
  end
  return if rows == value

  scope["training_abilities"] = rows
  changes << "#{scope_name}: training_abilities -> ordered rows"
end

apply_cast_only = lambda do |spells, enabled, context|
  return spells unless enabled
  abort("#{context} must be an array") unless spells.is_a?(Array)

  spells.map.with_index do |spell, index|
    abort("#{context}[#{index}] must be a map") unless spell.is_a?(Hash)
    spell.merge("cast_only_to_train" => true)
  end
end

retire_simple_fields = lambda do |scope, scope_name|
  if scope.key?("runestone_storage")
    legacy = scope.delete("runestone_storage")
    magic = scope["magic"] ||= {}
    abort("#{scope_name}.magic must be a map") unless magic.is_a?(Hash)
    if magic.key?("runestone_storage") && magic["runestone_storage"] != legacy
      abort("#{scope_name}: legacy and canonical runestone storage differ")
    end
    magic["runestone_storage"] ||= legacy
    changes << "#{scope_name}: runestone_storage -> magic.runestone_storage"
  end

  {
    "pick" => %w[pick_quick_threshold disarm_quick_threshold],
    "activities" => %w[pick_pick_quick_threshold pick_disarm_quick_threshold],
  }.each do |parent_name, keys|
    parent = scope[parent_name]
    next unless parent.is_a?(Hash)
    keys.each do |key|
      next unless parent.key?(key)
      parent.delete(key)
      changes << "#{scope_name}: removed #{parent_name}.#{key}"
    end
    scope.delete(parent_name) if parent.empty?
  end

  diff = scope.dig("workorders", "diff")
  if diff.is_a?(Hash) && !diff.key?("default")
    scope["workorders"]["diff"] = { "default" => "challenging" }.merge(diff)
    changes << "#{scope_name}: workorders.diff.default=challenging"
  end

  convert_training_abilities.call(scope, scope_name)
end

original_global_spells = deep_copy.call(global["offensive_spells"])
global_cast = global.key?("cast_only_to_train") ? global["cast_only_to_train"] : false
unless [true, false].include?(global_cast)
  abort("global.cast_only_to_train must be boolean")
end

retire_simple_fields.call(global, "global")
if global.key?("offensive_spells")
  migrated = apply_cast_only.call(
    global["offensive_spells"], global_cast, "global.offensive_spells"
  )
  if migrated != global["offensive_spells"]
    global["offensive_spells"] = migrated
    changes << "global: cast_only_to_train -> offensive spell rows"
  end
end
if global.delete("cast_only_to_train") != nil
  changes << "global: removed cast_only_to_train"
end

characters.each do |name, scope|
  abort("character #{name} must be a map") unless scope.is_a?(Hash)
  explicit_cast = scope.key?("cast_only_to_train")
  effective_cast = explicit_cast ? scope["cast_only_to_train"] : global_cast
  unless [true, false].include?(effective_cast)
    abort("character #{name}.cast_only_to_train must be boolean")
  end

  retire_simple_fields.call(scope, "character #{name}")
  if scope.key?("offensive_spells")
    migrated = apply_cast_only.call(
      scope["offensive_spells"], effective_cast,
      "characters.#{name}.offensive_spells"
    )
    if migrated != scope["offensive_spells"]
      scope["offensive_spells"] = migrated
      changes << "character #{name}: cast_only_to_train -> offensive spell rows"
    end
  elsif explicit_cast && effective_cast != global_cast && original_global_spells
    scope["offensive_spells"] = apply_cast_only.call(
      deep_copy.call(original_global_spells), effective_cast,
      "characters.#{name}.offensive_spells"
    )
    changes << "character #{name}: materialized inherited offensive spells"
  end
  if scope.delete("cast_only_to_train") != nil
    changes << "character #{name}: removed cast_only_to_train"
  end
end

if changes.empty?
  puts "migration|clean|profile=#{profile_path}"
  exit 0
end

unless options[:apply]
  puts "migration|pending=#{changes.length}|profile=#{profile_path}"
  changes.each { |change| puts "pending|#{change}" }
  exit 2
end

backup_root = File.expand_path(options[:backup_root])
FileUtils.mkdir_p(backup_root)
source_digest = Digest::SHA256.file(profile_path).hexdigest
existing_backup = Dir.glob(
  File.join(backup_root, "engine-yaml-pre-configuration-retirement-*.yaml")
).find { |path| Digest::SHA256.file(path).hexdigest == source_digest }
backup_path = existing_backup || File.join(
  backup_root,
  "engine-yaml-pre-configuration-retirement-#{Time.now.strftime('%Y%m%d-%H%M%S')}.yaml"
)
unless existing_backup
  FileUtils.cp(profile_path, backup_path)
  abort("backup verification failed") unless Digest::SHA256.file(backup_path).hexdigest == source_digest
end
puts "backup|#{backup_path}|#{existing_backup ? 'reused' : 'created'}"

payload = document.to_yaml
Tempfile.create(["engine-retirement-", ".yaml"], File.dirname(profile_path)) do |temp|
  temp.binmode
  temp.write(payload)
  temp.flush
  temp.fsync
  FileUtils.cp(temp.path, profile_path)
end
abort("profile write verification failed") unless File.binread(profile_path) == payload
puts "migration|applied=#{changes.length}|profile=#{profile_path}"
changes.each { |change| puts "applied|#{change}" }
