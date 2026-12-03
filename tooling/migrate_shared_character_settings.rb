# frozen_string_literal: true

require 'fileutils'
require 'yaml'

path = File.expand_path(ARGV.fetch(0))
document = YAML.safe_load(File.read(path), aliases: true) || {}
characters = document['characters'] || {}

def canonical_buff_entry(name, value)
  entry = value.is_a?(Hash) ? Marshal.load(Marshal.dump(value)) : {}
  entry['name'] = name
  if entry['focus'].is_a?(String)
    words = entry['focus'].split
    noun = words.pop
    focus = {'noun' => noun}
    focus['adjective'] = words.last unless words.empty?
    focus['worn'] = true if entry.delete('worn_focus') == true
    entry['focus'] = focus
  end
  entry
end

def merge_legacy_gear!(character)
  legacy = character.delete('combat_gear')
  return unless legacy.is_a?(Array)
  character['gear'] = {} unless character['gear'].is_a?(Hash)
  items = character['gear']['items'] ||= []
  legacy.each do |old|
    next unless old.is_a?(Hash) && old['name'].is_a?(String)
    item = items.find do |candidate|
      candidate.is_a?(Hash) &&
        candidate['noun'].to_s.casecmp?(old['name'].to_s) &&
        candidate['adjective'].to_s.casecmp?(old['adjective'].to_s)
    end
    unless item
      item = {
        'description' => [old['adjective'], old['name']].compact.join(' '),
        'adjective' => old['adjective'], 'noun' => old['name'],
        'category' => 'other'
      }.compact
      items << item
    end
    item['worn'] = true if old['is_worn'] == true
    item['hinders_lockpicking'] = true if old['hinders_lockpicking'] == true
    item['swappable'] = true if old['swappable'] == true
    item['container'] = old['container'] if old['container']
    item['belt'] = old['tie_to'] if old['tie_to']
    item['repair'] = 'never' if old['skip_repair'] == true
  end
end

characters.each_value do |character|
  next unless character.is_a?(Hash)
  magic = character['magic'] = {} unless character['magic'].is_a?(Hash)
  magic ||= character['magic']
  {
    'cambrinth' => 'cambrinth',
    'cambrinth_cap' => 'cambrinth_cap',
    'cambrinth_invoke_exact_amount' => 'cambrinth_invoke_exact_amount'
  }.each do |old, canonical|
    magic[canonical] = character.delete(old) if character.key?(old)
  end

  sets = {}
  waggles = character.delete('waggle_sets')
  if waggles.is_a?(Hash)
    waggles.each do |set_name, entries|
      if entries.is_a?(Hash)
        sets[set_name] = entries.map { |name, value| canonical_buff_entry(name, value) }
      elsif entries.is_a?(Array)
        sets[set_name] = Marshal.load(Marshal.dump(entries))
      end
    end
  end
  nonspells = character.delete('buff_nonspells')
  if sets['default'].nil? && nonspells.is_a?(Hash)
    abilities = nonspells['barb_buffs'] || nonspells['khri']
    sets['default'] = abilities if abilities.is_a?(Array)
  end
  character.delete('buff_spells')
  unless sets.empty?
    magic['buff_configuration'] = {} unless magic['buff_configuration'].is_a?(Hash)
    magic['buff_configuration']['sets'] = sets
    if character.key?('barb_buffs_inner_fire_threshold')
      magic['buff_configuration']['inner_fire_threshold'] =
        character['barb_buffs_inner_fire_threshold']
    end
  end

  activities = character['activities'] = {} unless character['activities'].is_a?(Hash)
  activities ||= character['activities']
  migrated_safe_room = activities.delete('safe_room')
  character['safe_room'] ||= migrated_safe_room if migrated_safe_room
  old_buff_room = character.delete('prehunt_buffing_room')
  if magic['buff_configuration'] || character['character'].to_h['guild'] == 'Barbarian'
    activities['buffing_room'] ||= old_buff_room || 'safe_room'
  end

  %w[combat_buff_waggle prehunt_buff_waggle prehunt_buffs
     cambrinth_items cambrinth_num_charges stored_cambrinth dedicated_camb_use
     combat_trainer_buffs_force_cambrinth].each { |key| character.delete(key) }
  merge_legacy_gear!(character)
  plan = character.dig('master_train', 'plan')
  if plan.is_a?(Array)
    plan.each do |entry|
      entry.delete('room') if entry.is_a?(Hash) && entry['activity'] == 'buffs'
    end
  end
end

# Matza's three Bard buffs lived only in the checked-in compatibility table;
# materialize them so the single Buffs editor owns them like every other
# character instead of silently depending on script source.
if characters['Matza'].is_a?(Hash)
  magic = characters['Matza']['magic'] ||= {}
  magic['buff_configuration'] ||= {
    'sets' => {
      'default' => [
        {'name' => 'Manifest Force', 'mana' => 30,
         'cambrinth' => [16, 16, 16]},
        {'name' => "Hodierna's Lilt", 'mana' => 5,
         'cyclic' => true, 'recast' => 0},
        {'name' => 'Rage of the Clans', 'mana' => 15,
         'cambrinth' => [11, 11, 11]}
      ]
    }
  }
  characters['Matza']['activities'] ||= {}
  characters['Matza']['activities']['buffing_room'] ||= 'safe_room'
end

backup = path + '.before-shared-settings'
FileUtils.cp(path, backup) unless File.exist?(backup)
File.write(path, YAML.dump(document))
puts "migrated #{characters.length} characters in #{path}"
puts "backup: #{backup}"
