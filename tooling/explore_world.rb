# explore_world.rb — walk a character through the known world over LabLink
# and record what the travel map lacks (Brachius 2026-10-12: "run around to
# all the places we don't have mapped and map them all out").
#
#   ruby explore_world.rb --character Brachius [--hours 8] [--max-moves N]
#                         [--resume] [--pilot]   (pilot = 40 moves, no quit)
#
# Needs a visible GrayDR started with GRAYDR_LAB_PORT=17895 (LabLink). The
# driver never changes GrayDR: it types commands exactly as the user would
# and reads the character's always-on debug log for what the game said.
# The engine's own ".automap" recorder and the water/dark watcher do the
# remembering; this script decides where to walk and writes findings.
#
# What it does in each room:
#   1. compares the game's "Obvious paths" with the map's compass exits;
#      an exit the map lacks is stepped through once (the recorder logs
#      the new room), then stepped back;
#   2. walks every mapped exit (north, go gate, climb ladder) not yet
#      visited, depth first, using go2 to get back when the path ends;
#   3. in a dark room lights the gaethzen salamander, looks, snuffs it;
#   4. if health actually drops, steps back out, stops, and writes an
#      ALERT file for Brachius; stops at death or disconnect.
# Swims, enters Tiger Clan, takes crossings (through go2) like anywhere
# else (Brachius 2026-10-12: "I told you to map the entire world").

require 'json'
require 'set'
require 'socket'
require 'sqlite3'
require 'time'
require 'optparse'

options = { character: 'Brachius', hours: 8.0, max_moves: 100_000, resume: false, pilot: false, athletics: nil,
            port: (ENV['GRAYDR_LAB_PORT'] || 17895).to_i }
OptionParser.new do |o|
  o.on('--character NAME') { |v| options[:character] = v }
  o.on('--hours H', Float) { |v| options[:hours] = v }
  o.on('--max-moves N', Integer) { |v| options[:max_moves] = v }
  o.on('--resume') { options[:resume] = true }
  o.on('--pilot') { options[:pilot] = true }
  o.on('--athletics N', Integer) { |v| options[:athletics] = v }
  o.on('--avoid-title REGEX') { |v| options[:avoid_title] = Regexp.new(v, Regexp::IGNORECASE) }
  o.on('--buffs-later') { options[:buffs_later] = true }   # already buffed by hand: first upkeep in 15 min
end.parse!
if options[:pilot]
  options[:max_moves] = 40
  options[:hours] = 0.5
end

PACK = 'C:/LUAScriptEngine/Codex/work/graydr-engine-lab-build/rebuild-0.1.64-devlab-release/map-pack-smoke-a.sqlite3'
LOG_ROOT = "D:/GrayDR logs/debug/DR-#{options[:character]}"
OUT_DIR = File.join(ENV['EXPLORE_OUT'] || 'C:/LUAScriptEngine/logs/explore', options[:character])
Dir.mkdir('C:/LUAScriptEngine/logs') unless Dir.exist?('C:/LUAScriptEngine/logs')
Dir.mkdir('C:/LUAScriptEngine/logs/explore') unless Dir.exist?('C:/LUAScriptEngine/logs/explore')
Dir.mkdir(OUT_DIR) unless Dir.exist?(OUT_DIR)
STAMP = Time.now.strftime('%Y%m%d-%H%M%S')
DRIVER_LOG = File.join(OUT_DIR, "explore-#{STAMP}.log")
FINDINGS = File.join(OUT_DIR, 'findings.jsonl')
STATE = File.join(OUT_DIR, 'state.json')
SHARED = 'C:/LUAScriptEngine/logs/explore/shared-visited.txt'
AUTOMAP = 'C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/logs/map-automap.jsonl'

COMPASS = %w[north south east west northeast northwest southeast southwest up down out clockwise widdershins].freeze
OPPOSITE = { 'north' => 'south', 'south' => 'north', 'east' => 'west', 'west' => 'east',
             'northeast' => 'southwest', 'southwest' => 'northeast',
             'northwest' => 'southeast', 'southeast' => 'northwest',
             'up' => 'down', 'down' => 'up', 'clockwise' => 'widdershins', 'widdershins' => 'clockwise' }.freeze

$log = File.open(DRIVER_LOG, 'a')
$log.sync = true
def say(text)
  line = "#{Time.now.strftime('%H:%M:%S')} #{text}"
  $log.puts(line)
  puts line
  $stdout.flush
end

# ----------------------------------------------------------------- the map
class WorldMap
  attr_reader :rooms, :edges, :pictured
  attr_accessor :facts

  def initialize(path)
    @facts = {}
    db = SQLite3::Database.new(path)
    @rooms = {}
    db.execute('select room_key, title, is_synthetic_key from rooms') do |key, title, synthetic|
      @rooms[key] = { title: (title || '').gsub(/\A\[\[|\]\]\z/, ''), synthetic: synthetic == 1 }
    end
    @edges = Hash.new { |h, k| h[k] = [] }
    db.execute('select from_key, to_key, action_kind, action_payload, conditions from edges') do |from, to, kind, payload, conditions|
      data = JSON.parse(payload) rescue {}
      command = case kind
                when 'direction' then data['direction']
                when 'go' then "go #{data['text']}"
                when 'climb' then data['text'] == 'climb' ? 'climb' : "climb #{data['text']}"
                else nil
                end
      # A compound edge is several steps (search, then go portal; climb
      # wall twice): typed in order, the last room reached is the result.
      steps = nil
      if kind == 'compound' && data['steps'].is_a?(Array)
        steps = data['steps'].map { |st| [st['kind'].to_s, st['text'].to_s] }.reject { |_, t| t.empty? }
        steps = nil if steps.empty? || steps.any? { |k, _| !%w[interact go climb direction].include?(k) }
      end
      label = command || (steps && steps.map { |k, t| k == 'interact' || k == 'direction' ? t : "#{k} #{t}" }.join('; ')) || "#{kind}->#{to}"
      @edges[from] << { to: to, kind: kind, command: command, steps: steps, label: label,
                        direction: (kind == 'direction' ? data['direction'] : nil), conditions: conditions.to_s }
    end
    @inbound = Hash.new { |h, k| h[k] = [] }
    @edges.each { |from, list| list.each { |e| @inbound[e[:to]] << e.merge(from: from) } }
    @pictured = Set.new(db.execute('select room_key from room_map_positions').map(&:first))
    @image_of = {}
    db.execute('select room_key, image from room_map_positions') { |key, image| @image_of[key] = image }
    db.close
    @by_title = Hash.new { |h, k| h[k] = [] }
    @rooms.each { |key, room| @by_title[room[:title]] << key }
    @alias = {}   # live uid -> pack key, learned by title
  end

  # The pack key for a live room: itself when known, else the one pack
  # room with exactly that title (preferring a made-up key), else nil.
  def keys_for_title(title) = @by_title[title.to_s]

  def key_for(id, title)
    return nil if id.nil? || id <= 0
    return id if @rooms.key?(id)
    return @alias[id] if @alias.key?(id)
    candidates = @by_title[title.to_s]
    synthetic = candidates.select { |k| @rooms[k][:synthetic] }
    pick = synthetic.size == 1 ? synthetic.first : nil
    @alias[id] = pick if pick
    pick
  end

  # The one REAL map room with this title, when the live uid is not on
  # the map: the map's number may be wrong (10177 vs 10277, 2026-10-12).
  def real_match(title)
    real = @by_title[title.to_s].reject { |k| @rooms[k][:synthetic] }
    real.size == 1 ? real.first : nil
  end

  # Walks the recorder saw (every move with the commands typed) become
  # edges the map lacks, so a hand path can use a way found by probing
  # (the attic's way back to the stairwell, 2026-10-12). The planner does
  # not know them; the driver walks them itself.
  def learn_walks(path)
    return 0 unless File.exist?(path)
    added = 0
    File.foreach(path) do |line|
      row = JSON.parse(line) rescue next
      from, to, commands = row['from'], row['to'], row['commands']
      next unless from.is_a?(Integer) && to.is_a?(Integer) && from > 0 && to > 0 && from != to
      next unless commands.is_a?(Array) && !commands.empty? && row['dark_steps'].to_i.zero?
      commands = commands.map { |c| c.to_s.strip.downcase }.reject(&:empty?)
      next if commands.empty? || commands.any? { |c| c.start_with?('.') || c.size > 40 }
      next if @edges[from].any? { |e| e[:to] == to }
      steps = commands.map { |c| [step_kind(c), c] }
      next if steps.last[0] == 'interact'   # the walk must end in a move
      # A row with several moves is refused tries before the one that
      # worked OR a go2 burst written to its first arrival (122012 ->
      # 122013 carries seven wests): the row cannot say which, so only a
      # row with ONE move is a link, with the steps before it that open a
      # way (search, open, knock...).
      moves = steps.each_index.select { |i| steps[i][0] != 'interact' }
      next unless moves.size == 1
      last = moves.first
      openers = steps[0...last].select { |k, c| k == 'interact' && c =~ /\A(?:search|open|knock|pull|push|turn|unlock|dig|kneel|stand|sit)\b/ }
      steps = openers + [steps[last]]
      commands = steps.map(&:last)
      edge = if steps.size == 1
               { to: to, kind: 'learned', command: commands.first, steps: nil, label: commands.first,
                 direction: (COMPASS.include?(commands.first) ? commands.first : nil), conditions: '' }
             else
               texts = steps.map do |k, c|
                 t = k == 'go' ? c.sub(/\Ago\s+/, '') : (k == 'climb' ? c.sub(/\Aclimb\s*/, '') : c)
                 [k, (k == 'climb' && t.empty?) ? 'climb' : t]
               end
               { to: to, kind: 'learned', command: nil, steps: texts, label: commands.join('; '), direction: nil, conditions: '' }
             end
      @edges[from] << edge
      @inbound[to] << edge.merge(from: from)
      added += 1
    end
    added
  end

  # A walk just made: from -> to by this command, when no link joins them.
  def add_edge(from, command, to)
    return if from.nil? || to.nil? || from <= 0 || to <= 0 || from == to
    return if @edges[from].any? { |e| e[:to] == to }
    edge = { to: to, kind: 'learned', command: command, steps: nil, label: command,
             direction: (COMPASS.include?(command) ? command : nil), conditions: '' }
    @edges[from] << edge
    @inbound[to] << edge.merge(from: from)
  end

  def inbound(key) = @inbound[key]

  # A link the game refused from this room: gone from the graph.
  def drop_edge(from, command)
    return if from.nil? || command.nil?
    before = @edges[from].size
    @edges[from].reject! { |e| e[:command] && e[:command].downcase == command.downcase }
    before - @edges[from].size
  end

  def step_kind(command)
    return 'direction' if COMPASS.include?(command)
    return 'go' if command.start_with?('go ')
    return 'climb' if command.start_with?('climb')
    'interact'
  end

  # Can this character enter the room at all: some link in qualifies.
  def enterable?(key)
    ins = @inbound[key]
    return true if ins.nil? || ins.empty?
    ins.any? { |e| qualifies?(e) }
  end

  # "Zoluren, 11a, Leucros & Vipers.gif" and "zoluren-11a-leucros_vipers-
  # 1542637050.gif" are one map: province plus map number.
  def map_key(image)
    name = image.to_s.downcase
    return '' if name.empty?
    province = name[/\A[a-z']+/] || ''
    number = name[/(?<![a-z])(\d{1,3}[a-z]?)(?![0-9])/, 1]
    number ? "#{province}:#{number}" : name
  end

  def title(key) = (@rooms[key] || {})[:title].to_s
  def image_of(key) = @image_of[key].to_s
  def known?(key) = @rooms.key?(key)
  def synthetic?(key) = (@rooms[key] || {})[:synthetic] ? true : false
  # A live uid proven by an edge: the pack says this room + this command
  # leads to a made-up key; the game showed which uid that room has.
  def learn(id, key) = (@alias[id] = key)
  def compass_exits(key) = @edges[key].map { |e| e[:direction] }.compact
  # Every mapped exit. Typed ones (north, go gate, climb ladder, swim
  # north) are sent as typed; the rest (crossings, scripted moves) are
  # reached by asking go2 for the far room.
  def walkable_edges(key)
    @edges[key].reject do |e|
      e[:kind] == 'unsupported' || e[:kind] == 'interact' || (e[:kind] == 'compound' && e[:steps].nil?) || !qualifies?(e)
    end
  end

  # Every condition on the link must hold for this character; a fact we
  # do not know counts as not met (the planner may still use the link).
  def qualifies?(edge)
    conditions = JSON.parse(edge[:conditions].to_s) rescue []
    return true unless conditions.is_a?(Array)
    conditions.all? do |c|
      next true unless c.is_a?(Hash)
      key = c['key'].to_s
      value = c['value'].to_s
      case c['kind']
      when 'at_least' then @facts[key].to_i >= value.to_i && @facts.key?(key)
      when 'equals' then @facts[key].to_s.downcase == value.downcase
      else false
      end
    end
  end
end

# -------------------------------------------------------------- the session
class Lab
  def initialize(port, character)
    @port = port
    @character = character
  end

  def request(hash)
    socket = TCPSocket.new('127.0.0.1', @port)
    socket.write(JSON.generate(hash) + "\n")
    line = socket.gets
    socket.close
    JSON.parse(line.to_s)
  rescue StandardError => e
    { 'ok' => false, 'error' => e.message }
  end

  def list = request('op' => 'list')
  def launch = request('op' => 'launch', 'character' => @character)
  def close = request('op' => 'close', 'character' => @character)
  def command(text) = request('op' => 'command', 'character' => @character, 'text' => text)
end

# The character's debug log, read live from wherever it is now.
class GameLog
  attr_reader :path

  def initialize(root, after_stamp = nil)
    @root = root
    @after = after_stamp
    @path = nil
    @pos = 0
  end

  def newest
    files = Dir.glob(File.join(@root, '*', 'debug-*.log')).sort
    files = files.select { |f| File.basename(f) > @after } if @after
    files.last
  end

  def open_newest!
    @path = newest
    raise "no debug log under #{@root}" unless @path
    @pos = File.size(@path)
    @path
  end

  # New text since the last call.
  def read_new
    return '' unless @path
    size = File.size(@path)
    return '' if size <= @pos
    File.open(@path, 'rb') do |f|
      f.seek(@pos)
      chunk = f.read(size - @pos)
      @pos = size
      chunk.force_encoding('UTF-8').scrub
    end
  end
end

# ---------------------------------------------------------- what the game said
Arrival = Struct.new(:id, :title, :exits, :ways, :dark, :desc)

WAY_WORDS = /\A(door|doors|arch|archway|gate|gateway|gates|path|pathway|footpath|trail|stair|stairs|stairway|staircase|stairwell|ladder|opening|passage|passageway|bridge|hole|tunnel|portal|entrance|exit|curtain|hatch|ramp|steps|crevice|crack|gap|dock|boardwalk|walkway|alley|cave|ford|shortcut|wall|walls|ledge|outcropping|outcrop|boulder|fissure|rope|vine|vines|slope|incline|embankment|cliff|rockface|gash|chasm|rift|crevasse|gully|ravine)\z/i

# Places a description names that a GO may reach even when the room
# shows no object for them: "this narrow tunnel leads south to the
# Spiral Road" (Ain Ghazal 4122202, where "go road" was the only way
# out, 2026-10-12).
PLACE_WORDS = /\A(road|roads|street|lane|avenue|square|plaza|court|courtyard|market|bazaar|dock|docks|pier|wharf|beach|shore|bank|field|fields|garden|gardens|grove|clearing|ruins|temple|shrine|tower|keep|hall|chambers|chamber|shop|inn|tavern|stable|stables|wall|hill|cliff|cliffs|ledge|cavern|grotto|hollow|meadow|glade|river|stream|lake|pond|pool|well|fountain|forest|woods|tree|trees|rock|rocks|boulder|slope|ridge|canyon|valley|ravine|gully|gorge|mountain|cove|harbor|harbour|bay|island|marsh|swamp|bog|moor|plain|plains|camp|outpost|fort|fortress|castle|palace|manor|house|cottage|hut|cabin|tent|wagon|cart|ship|boat|barge|ferry|raft|gangplank|plank|deck|platform|balcony|porch|veranda|terrace|roof|attic|cellar|basement|crypt|tomb|catacombs|sewer|sewers|drain|pipe|shaft|chasm|pit|crater|fissure|rift|vent|chimney|doorway|lobby|foyer|corridor|hallway|alcove|niche|nook|vault|den|lair|nest|burrow|mine|quarry|pass|crossroads|intersection|junction|fork|outcropping|outcrop|column|columns|ridge|ridges|crevices|fissure|fissures|crack|cracks|stalagmite|stalagmites|formation|dome|spring|springs|water|waters|waterfall|falls)\z/i

class Reader
  attr_reader :health, :last_text

  def initialize(log)
    @log = log
    @buffer = +''
    @health = 100
    @last_text = +''
  end

  # Pull new log text, keep the tail for patterns split across reads.
  def pump
    chunk = @log.read_new
    return '' if chunk.empty?
    @last_text << chunk
    @last_text = @last_text[-20_000..] if @last_text.size > 20_000
    chunk.scan(/progressBar id='health' value='(\d+)'/) { |m| @health = m[0].to_i }
    chunk.scan(/<roundTime value='(\d+)'\/>/) { |m| @roundtime_until = m[0].to_i }
    chunk.scan(/<prompt time="(\d+)"/) { |m| @server_time = m[0].to_i }
    chunk
  end

  # Seconds still to wait before the game will take a command.
  def roundtime_left
    return 0 unless @roundtime_until && @server_time
    [@roundtime_until - @server_time, 0].max
  end

  # Wait until the text matches, up to `seconds`; returns the text seen.
  def wait_for(regex, seconds)
    deadline = Time.now + seconds
    seen = +''
    loop do
      seen << pump
      return seen if seen =~ regex
      return nil if Time.now > deadline
      sleep 0.2
    end
  end

  # The room the game just showed. A move brings the room as a window
  # subtitle " - [Title] (id)" plus a 'room exits' component; a LOOK
  # brings a roomName style line "[Title] (id)" plus a plain
  # "Obvious paths: ..." line. Darkness is an arrival with id 0.
  EXITS = /Obvious (?:paths|exits):\s*(.*?)\./m
  ROOM = /(?:subtitle=" - |<style id="roomName" \/>)\[(.+?)\] \((\d+|\*\*)\)/

  # "a willow door adorned with a darkstone doorbell in the shape of a
  # raven" -> "go willow door": the game takes a noun with at most one
  # adjective (Brachius 2026-10-12), never the whole description.
  def self.way_command(item)
    words = item.sub(/\A(?:a|an|some|the)\s+/i, '').split(/\s+/)
    index = words.index { |w| w =~ WAY_WORDS }
    return nil unless index
    noun = words[index]
    adjective = index > 0 ? words[index - 1] : nil
    adjective = nil if adjective && (adjective =~ /\A(?:a|an|some|the|of|and|with|in|on|to|from)\z/i || adjective !~ /\A[\w'-]+\z/)
    ['go', adjective, noun].compact.join(' ')
  end

  # "go <noun>" for every way-word or place the description names, bare
  # (the game reads a noun with at most one adjective; "go spiral road"
  # was refused where "go road" went).
  PLURAL_BY_NATURE = %w[steps stairs ruins docks woods falls waters springs gardens fields cliffs rocks trees vines].freeze

  def self.description_ways(desc)
    desc.to_s.gsub(/<[^>]+>/, '').scan(/[A-Za-z][A-Za-z'-]*/).map(&:downcase)
        .map { |w| singular_way(w) }.compact.uniq
        .reject { |w| COMPASS.include?(w) }.map { |w| "go #{w}" }
  end

  # The way noun a prose word stands for: the word itself when singular,
  # its singular when the prose has a plural, nil when it is no way.
  def self.singular_way(word)
    way = ->(w) { w =~ WAY_WORDS || w =~ PLACE_WORDS }
    return (way.call(word) ? word : nil) if PLURAL_BY_NATURE.include?(word) || word !~ /s\z/
    base = word.sub(/ies\z/, 'y').sub(/(ch|sh|x|s)es\z/, '\1').sub(/s\z/, '')
    base = word.sub(/s\z/, '') if base == word
    way.call(base) ? base : nil
  end
  def self.arrival_in(text)
    dark_at = text.rindex("It's pitch dark and you can't see a thing!")
    matches = text.to_enum(:scan, ROOM).map { Regexp.last_match }
    matches = matches.select { |m| m.begin(0) > dark_at } if dark_at
    return Arrival.new(0, 'dark', []) if matches.empty? && dark_at
    return nil if matches.empty?
    title, id = matches.last[1], matches.last[2]
    id = id == '**' ? -1 : id.to_i
    start = text.rindex("[#{title}] (#{id == -1 ? '**' : id})") || 0
    tail = text[start..] || ''
    m = tail.match(EXITS)
    exits = if m
              m[1].gsub(/<[^>]+>/, '').split(/,\s*|\s+and\s+/).map(&:strip).reject { |w| w.empty? || w == 'none' }
            else
              []
            end
    objs = tail.scan(/<component id='room objs'>You also see (.*?)\.<\/component>|You also see (.*?)\./m).flatten.compact.last.to_s
    ways = objs.gsub(/<[^>]+>/, '').split(/,\s*|\s+and\s+/).map(&:strip).map { |item| way_command(item) }.compact.uniq
    desc = tail[/<component id='room desc'>(.*?)<\/component>/m, 1] || tail[/<preset id='roomDesc'>(.*?)<\/preset>/m, 1] || ''
    Arrival.new(id, title, exits, ways, !dark_at.nil?, desc.gsub(/<[^>]+>/, '').strip)
  end
end

# ------------------------------------------------------------- the explorer
class Explorer
  DANGER = /(?:swings?|lunges?|claws?|bites?|thrusts?|slashes?|fires?|charges?) (?:a |an |its |the |his |her )?[\w' -]* ?at you|attacks you|You are hit|hits you|You feel (?:yourself )?(?:stunned|dizzy)|is knocked|You have been (?:killed|slain)|you are dead|You are dead/i
  DEATH = /You have been (?:killed|slain)|you are dead\b|You are dead\b|\* .* just bit the dust/i
  WAIT = /\.\.\.wait (\d+) seconds?/
  FAILED_MOVE = /tugging sensation|as you attempt to enter|blocks your path|decide against it|You consider going through|become lost in the twists and turns|find yourself back where you started|You can't go there|There is nothing in that direction|I could not find what you were referring to|You can't swim|appears to be closed|seems to be closed|You cannot quite manage|is in the way|you'll need to|blocks your way|You would need|You'll have to|Climb what|Go where|There's no|you can't seem to|You are too|too dark to|What were you referring to|You can't|Please rephrase|I don't understand|Where are you trying|You don't see|You need to be|You will have to climb|You must be standing|You can't climb|You are already|There is no|You see nothing|Bonk!|smash your nose|not allowed to go there|are not allowed|stops you|is locked|won't budge|is closed|You bump into|preventing you from passing|You must be (?:a|an|either)|only .* may enter|not permitted|forbidden/i
  ENGAGED = /You are engaged to .+? at (?:melee|pole weapon|missile) range|You are too busy fighting|engaged in combat|You can't do that while engaged|while engaged|While in combat\?|better luck if you first retreat/i
  KILLED = /falls to the ground and goes still|collaps|collasp|\bdies\b|is dead|crumples|slain|killed|you kill|There is nothing (?:else )?to attack|What were you referring to|is not here|aren't engaged|no longer engaged|nothing to attack/i
  LIT = /glows softly|steady light|glow(?:s|ing)?\b|lit up|shining|radiat|lumin/i
  UNLIT = /bands of colou?r|swirl/i
  PROGRESS = %w[missing_exit new_room number_suspect uid_learned dark_room mismatch].freeze
  SLOW_WALK = /You step onto|You begin|begin (?:your|to)|You continue|journey|You board|climb aboard|sets? off|heading [a-z]+ward|turn on your heels|travel+ing|trek|never reach|seems you will|You wade|You swim|You start/i

  def initialize(map, lab, reader, options)
    @map = map
    @lab = lab
    @reader = reader
    @options = options
    @visited = Set.new
    @avoid = Set.new
    @probed = Set.new     # "room|direction" unknown exits already tried
    @findings = []
    @moves = 0
    @current = nil
    @light_ok = nil
    @started = Time.now
    @deadline = @started + options[:hours] * 3600
    @stack = []
    @learned = Set.new
    @unreachable = Set.new   # go2 could not get there from the room below
    @frontier_done = Set.new # frontier rooms already gone to this run: never twice
    @dropped_pictures = Set.new # far pictures given up for the run: never asked again
    @unreachable_room = nil
    @seek_failures = 0
    @taken = Set.new      # "packkey|command" exits already walked, never retaken
    @expanded = Set.new   # pack rooms whose exits went on the stack
    @live_exits = {}      # room -> the game's compass exits, from the recorder and our walks
    @refused = Set.new    # "room|command" the game refused: never typed again from there
    @carrying_light = false
    @dark_seen = Set.new
    @roundtimes = Set.new
    @closed_now = Set.new   # "room|command" closed at this hour: this run only
    @astray = Set.new       # "room|command" links the map has wrong, reported once
    @title_checked = Set.new   # known rooms whose live title was compared with the pack's
    @shifts = {}               # area -> moves that brought a different room than before
    @area_moves = Hash.new(0)  # area -> moves since the last new room or finding there
    @area_left = Set.new       # areas left for later this run: nothing new in sixty moves
    @maze_areas = Set.new      # areas left for later this run because their ways shift
    # Private crafting rooms charge platinum at the gate (Brachius 2026-10-12 05:58): never entered, never probed.
    # ...and the crafting societies as a whole (Brachius 2026-10-12 06:01: nothing dark or wet there, only paid rooms unmapped).
    skip = /Private|Society|Degti|Forge\b|Foundry|Smithy|Outfitting|Engineering|Alchemy|Enchanting|Artificing|Workshop|Crafting Hall/i
    @avoid_title = options[:avoid_title] ? Regexp.union(options[:avoid_title], skip) : skip
    @buffs_at = Time.now if options[:buffs_later]
    load_recorder_exits
    load_state if options[:resume] && File.exist?(STATE)
  end

  # ---------------------------------------------------------- bookkeeping
  def finding(kind, data)
    @area_moves[area_of(@current.title)] = 0 if @current && kind != :area_budget   # ground gained here
    entry = { at: Time.now.iso8601, kind: kind.to_s }.merge(data)
    @findings << entry
    File.open(FINDINGS, 'a') { |f| f.puts(JSON.generate(entry)) }
    say "FINDING #{kind}: #{data.map { |k, v| "#{k}=#{v}" }.join(' ')}"
  end

  def save_state
    File.write(STATE, JSON.pretty_generate(
      visited: @visited.to_a, avoid: @avoid.to_a, probed: @probed.to_a, taken: @taken.to_a, refused: @refused.to_a,
      frontier_done: @frontier_done.to_a,
      unreachable: @unreachable.to_a, buffs_at: (@buffs_at && @buffs_at.iso8601),
      unreachable_picture: (@current && @map.image_of(@map.key_for(@current.id, @current.title) || @current.id)),
      light_kit: @light_kit, light_ok: @light_ok,
      moves: @moves, current: @current && @current.id, saved: Time.now.iso8601))
  end

  def load_state
    data = JSON.parse(File.read(STATE))
    @visited = Set.new(data['visited'])
    @avoid = Set.new(data['avoid'] || [])
    @probed = Set.new(data['probed'])
    @frontier_done = Set.new(data['frontier_done'] || [])
    @taken = Set.new(data['taken'] || [])
    @unreachable = Set.new   # judged per run: a stale judgment blanked out whole pictures
    @unreachable_picture = nil
    if data['buffs_at'] && !@options[:buffs_later]
      at = (Time.parse(data['buffs_at']) rescue nil)
      @buffs_at = at if at && Time.now - at < 15 * 60   # still fresh: no rebuff at start
    end
    @refused = Set.new   # refusals are for the run that saw them (saved for the report only)
    if data['light_kit']
      @light_kit = data['light_kit'].to_sym
      @light_ok = data['light_ok'] ? true : false
      @light_known = true
    end
    @refused.each do |entry|
      room, command = entry.split('|', 2)
      @map.drop_edge(room.to_i, command)
    end
    say "resumed: #{@visited.size} rooms visited, #{@avoid.size} avoided"
  rescue StandardError => e
    say "state not resumed: #{e.message}"
  end

  # The engine's recorder wrote every arrival with the game's exits: the
  # memory that tells which visited rooms still have an exit the map lacks.
  def load_recorder_exits
    return unless File.exist?(AUTOMAP)
    rows = Hash.new { |h, k| h[k] = [] }
    File.foreach(AUTOMAP) do |line|
      row = JSON.parse(line) rescue next
      to = row['to']
      exits = row['exits']
      next unless to.is_a?(Integer) && exits.is_a?(Array)
      rows[to] << exits.map(&:to_s)
    end
    rows.each { |to, sets| @live_exits[to] = sets.reduce(:&) }   # only what every row agrees on
    say "recorder memory: exits of #{@live_exits.size} rooms"
  end

  def remember_exits(arrival)
    return unless arrival && arrival.id > 0
    @live_exits[arrival.id] = arrival.exits.select { |d| COMPASS.include?(d) }
  end

  # A visited room with an exit the game lists, the map lacks, and we
  # have not probed.
  def frontier?(room)
    exits = @live_exits[room]
    return false unless exits
    known = @map.compass_exits(room)
    exits.any? { |d| COMPASS.include?(d) && !known.include?(d) && !@probed.include?("#{room}|#{d}") }
  end

  # Seen by me, or by any character the recorder wrote an arrival for.
  def seen?(room)
    @visited.include?(room) || @live_exits.key?(room)
  end

  def progress_count
    @findings.count { |f| PROGRESS.include?(f[:kind]) }
  end

  def out_of_budget?
    @moves >= @options[:max_moves] || Time.now > @deadline
  end

  # ------------------------------------------------------------ the game
  # Type a command; wait for the prompt (and sit out a roundtime rebuff).
  def send(text)
    @reader.pump
    left = @reader.roundtime_left
    if left > 0
      sleep(left + 0.4)
      @reader.pump
    end
    reply = @lab.command(text)
    raise "LabLink refused #{text.inspect}: #{reply['error']}" unless reply['ok']
    @last_sent = text
    say "> #{text}"
    text
  end

  # A move: send it, wait for a room (or darkness) that comes AFTER
  # GrayDR's echo of the command and is followed by a prompt, say what
  # happened. The late tail of the previous room's text (the roomName
  # line, the exits) must never count as this move's arrival: that made
  # the pilot fire moves a quarter-second apart (2026-10-12).
  # Returns an Arrival, or nil when the game refused or nothing came.
  RING = %w[clockwise widdershins].freeze

  def move(command, expect: nil)
    origin = @current && @current.id > 0 ? @current.id : nil
    typed = RING.include?(command) ? "go #{command}" : command
    return nil if origin && (@refused.include?("#{origin}|#{typed}") || @closed_now.include?("#{origin}|#{typed}"))
    @moves += 1
    (@recent_moves ||= []) << typed
    @recent_moves.shift while @recent_moves.size > 6
    send(typed)
    echo = /^>#{Regexp.escape(typed)}\s*$/
    seen = +''
    engaged = 0
    climbed = false
    stood = false
    rolls = 0
    alternatives = nil
    @long_wait = false
    @trek_wait = false
    stuns = 0
    deadline = Time.now + 15
    loop do
      seen << @reader.pump
      after = (idx = seen.index(echo)) ? seen[idx..] : ''
      if (m = after.match(WAIT))
        wait = m[1].to_i
        say "  roundtime #{wait}s, resending"
        sleep(wait + 0.6)
        send(typed)
        seen = +''
        deadline = Time.now + 15
        next
      end
      if after =~ DEATH
        raise "DEAD: #{after[DEATH]}"
      end
      if after =~ /You will have to climb that/ && typed =~ /\Ago (.+)\z/ && !climbed
        climbed = true
        typed = "climb #{Regexp.last_match(1)}"
        say "  it must be climbed: #{typed}"
        send(typed)
        echo = /^>#{Regexp.escape(typed)}\s*$/
        seen = +''
        deadline = Time.now + 15
        next
      end
      if after =~ /You need to climb up or climb down/i && alternatives.nil?
        alternatives = ['climb up', 'climb down']
      end
      if alternatives && !alternatives.empty? && after =~ /You need to climb up or climb down|You can't go there|You can't climb|What were you referring to/i && Reader.arrival_in(after).nil?
        typed = alternatives.shift
        say "  the game names the move: #{typed}"
        send(typed)
        echo = /^>#{Regexp.escape(typed)}\s*$/
        seen = +''
        deadline = Time.now + 15
        next
      end
      if after =~ /You are (?:still )?stunned|too stunned|You are dazed/i
        stuns = (stuns || 0) + 1
        if stuns <= 8
          say '  stunned: waiting it out' if stuns == 1
          sleep 5
          send(typed)
          seen = +''
          deadline = Time.now + 15
          next
        end
      end
      if after =~ /You must be standing to do that|You can't do that while (?:kneeling|lying down|sitting|prone)|slip in the mud|fall flat on your back/i && !stood
        stood = true
        send('stand')
        prompt_text(4)
        send(typed)
        seen = +''
        deadline = Time.now + 15
        next
      end
      if after =~ ENGAGED
        engaged += 1
        unless engaged <= 6 && shake_off(engaged)
          say '  cannot shake the creature: giving up this move'
          return nil
        end
        send(typed)
        seen = +''
        deadline = Time.now + 15
        next
      end
      arrival = Reader.arrival_in(after)
      if arrival
        if arrival.id > 0
          # The exits line and the prompt can trail the subtitle by a packet.
          unless after =~ Reader::EXITS && after =~ /Obvious[^\n]*\n(?:.*\n)*?[^\n]*<prompt time=/
            extra = @reader.wait_for(/<prompt time=/, 3.0)
            seen << extra if extra
            after = seen[seen.index(echo)..]
            arrival = Reader.arrival_in(after) || arrival
          end
        end
        sleep 0.25
        seen << @reader.pump   # drain what trails the room
        if arrival.id > 0 && arrival.exits.empty? && !@map.known?(arrival.id)
          # A timed passage: wait for the room it leads to.
          later = Time.now + 14
          mark = seen.size
          while Time.now < later
            sleep 0.5
            seen << @reader.pump
            next_room = Reader.arrival_in(seen[mark..].to_s)
            if next_room && next_room.id > 0 && next_room.id != arrival.id && !next_room.exits.empty?
              say "  passed through #{arrival.title} to #{next_room.id} #{next_room.title}"
              sleep 0.25
              seen << @reader.pump
              arrival = next_room
              break
            end
          end
        end
        remember_exits(arrival)
        spend_area_budget(arrival)
        if origin && after =~ /That'll be (d+) (Kronars|Lirums|Dokoras)|You hand over the coins/i
          finding(:way_costs, from: origin, via: typed, to: arrival.id, answer: answer_in(after))
          @refused << "#{origin}|#{typed}"
          @map.drop_edge(origin, typed)
          @avoid << arrival.id if arrival.id > 0
          save_state
          say "  a sentry took coins for that way: never again, and #{arrival.id} is avoided for good"
        else
          if arrival.id > 0 && origin
            prior = @map.edges[origin].find { |e| e[:kind] == 'learned' && e[:command] == typed }
            note_shift(origin, typed, prior[:to], arrival) if prior && prior[:to] != arrival.id
          end
          @map.add_edge(origin, typed, arrival.id) if arrival.id > 0
        end
        if after =~ /hindered .* by your (?:ice )?skates/i && !@skates_off
          @skates_off = true
          say '  ice skates on: taking them off'
          send('remove my skates')
          prompt_text(4)
          send('stow my skates')
          prompt_text(4)
        end
        if arrival.id > 0 && origin && after !~ /by your (?:ice )?skates/i && (rt = after[/Roundtime:?\s*(\d+)\s*sec/i, 1] || after[/\[Roundtime (\d+) sec\.\]/i, 1]) && rt.to_i >= 2
          rkey = "#{origin}|#{typed}"
          unless @roundtimes.include?(rkey)
            @roundtimes << rkey
            finding(:move_roundtime, from: origin, command: typed, to: arrival.id, seconds: rt.to_i, rolls: rolls + 1)
          end
        end
        if arrival.id > 0 && arrival.dark && !@dark_seen.include?(arrival.id)
          @dark_seen << arrival.id
          finding(:dark_room, room: arrival.id, title: arrival.title, from: origin, via: typed)
        end
        if arrival.id > 0 && @carrying_light
          @lit_moves_left = arrival.dark ? 10 : (@lit_moves_left || 10) - 1
          put_light_away if @lit_moves_left <= 0
        end
        @last_worked = typed
        return arrival
      end
      if after =~ /You are already travelw+ /i
        seen = seen.sub(/You are already travel[^
]*/i) { 'the road still walks us' }
        after = (idx = seen.index(echo)) ? seen[idx..] : ''
        unless @trek_wait
          @trek_wait = true
          say '  the road is still walking us: waiting for the next room'
          deadline = [deadline, Time.now + 45].max
        end
      end
      if after =~ FAILED_MOVE
        say "  refused: #{after[FAILED_MOVE]}"
        @reader.wait_for(/<prompt time=/, 2.0)
        @last_refusal = answer_in(after)
        remember_refusal(origin, typed, @last_refusal)
        return nil
      end
      if after =~ /<prompt time=/
        words = answer_in(after)
        if words.empty? || words =~ /\b(?:says|asks|exclaims|shouts|whispers),? "|"[A-Z][^"]{3,}|blocks your path/
          settled = Time.now + 2.5   # silence, or someone answering: the game said no
          deadline = settled if settled < deadline
        elsif !@long_wait
          @long_wait = true
          if words =~ SLOW_WALK
            deadline = [deadline, Time.now + 40].max   # the game is walking us somewhere
          else
            settled = Time.now + 8                     # words that are not a walk: a short grace
            deadline = settled if settled < deadline
          end
        end
      end
      if Time.now > deadline && alternatives && !alternatives.empty?
        typed = alternatives.shift
        say "  the game names the move: #{typed}"
        send(typed)
        echo = /^>#{Regexp.escape(typed)}\s*$/
        seen = +''
        deadline = Time.now + 15
        next
      end
      if Time.now > deadline
        rt = after[/Roundtime:?\s*(\d+)\s*sec/i, 1] || after[/\[Roundtime (\d+) sec\.\]/i, 1]
        if rt && rolls < 1 && !COMPASS.include?(typed)
          rolls += 1
          say "  a skill roll (roundtime #{rt}s, no room): trying once more"
          sleep(rt.to_i + 0.5)
          @reader.pump
          send(typed)
          seen = +''
          deadline = Time.now + 15
          next
        end
        say "  no room came for #{command.inspect}"
        @last_refusal = answer_in(after)
        if rt && origin
          finding(:way_needs, from: origin, via: typed, answer: @last_refusal, needs: 'athletics', rolls: rolls + 1)
        end
        remember_refusal(origin, typed, @last_refusal)
        return nil
      end
      sleep 0.2
    end
  end

  # Engaged at ANY range blocks every move (the game: "You are engaged to
  # a seordhevor kartais at pole weapon range!" right after a retreat,
  # 2026-10-12). First two tries: retreat twice (melee -> pole -> missile)
  # and move at once, before the creature advances again (~1.5 s). Then
  # fight it (Brachius drops a kartais per blow), retreat, move. Real
  # damage ends the run with an ALERT (Brachius: leave, stop, alert me).
  def shake_off(attempt)
    stop_on_damage('in a fight') if @reader.health < 60
    if attempt <= 2
      say '  engaged: retreating twice, then moving at once'
      2.times do
        send('retreat')
        prompt_text(3)
      end
      return true
    end
    say '  it keeps engaging: fighting it'
    15.times do
      send('attack')
      text = prompt_text(8)
      break if text =~ KILLED
      if @reader.health < 60
        say "  health #{@reader.health}%: stopping the fight"
        return false
      end
    end
    send('retreat')
    prompt_text(3)
    true
  end

  def stop_on_damage(where)
    send('retreat')
    prompt_text(3)
    alert = File.join(OUT_DIR, 'ALERT.txt')
    File.write(alert, "#{Time.now} #{@options[:character]} was taking damage (health #{@reader.health}%) #{where}, " \
                      "room #{@current && @current.id} #{@current && @current.title}; stopped.\n")
    raise "STOPPED ON DAMAGE: health #{@reader.health}%, see #{alert}"
  end

  GUILDS = /\b(?:bards?|barbarians?|clerics?|empaths?|moon mages?|necromancers?|paladins?|rangers?|thie(?:f|ves)|traders?|warrior mages?|guild(?:'s)? members?|members? of the)\b/i

  # What a refusal says the way needs, when it says so.
  def requirement_in(answer)
    return nil if answer.to_s.empty?
    return 'citizenship' if answer =~ /citizen/i
    return 'premium' if answer =~ /premium|invisible force|holding you back/i
    return 'guild' if answer =~ GUILDS
    nil
  end

  # The game's words after a move, without tags, echoes and prompts.
  def answer_in(after)
    after.to_s.gsub(/<[^>]+>/, '').lines.map(&:strip).reject { |l| l.empty? || l =~ /^>|^\[/ }.first(2).join(' ')[0, 200]
  end

  CLOSED_NOW = /for the night|is closed|are closed|closed up|locked|Bonk!|smash your nose|come back (?:when|later|during)|not open|opens? at|hours/i

  # A refused move is remembered: for good, or for this run only when
  # the answer says the way is merely closed at this hour.
  def remember_refusal(origin, typed, answer)
    return unless origin
    key = "#{origin}|#{typed}"
    listed = COMPASS.include?(typed) && @current && @current.id == origin && @current.exits.include?(typed)
    if answer =~ CLOSED_NOW || listed
      unless @closed_now.include?(key)
        @closed_now << key
        finding(:closed_now, from: origin, via: typed, answer: answer)
      end
    else
      @refused << key
    end
    @map.drop_edge(origin, typed)
  end

  def danger?(_text)
    @reader.health < 60
  end

  # Where am I right now, by asking the game.
  def look
    arrival = nil
    4.times do |attempt|
      sleep 4 if attempt > 0
      send('look')
      text = @reader.wait_for(/Obvious (?:paths|exits):|pitch dark/, 8)
      arrival = Reader.arrival_in(text.to_s)
      break if arrival && arrival.id != 0
    end
    remember_exits(arrival)
    arrival
  end

  # Walk to a mapped room with go2; true when we got there.
  def go2(room, patient: false, budget: 240)
    return true if @current && @current.id == room
    return false if @current && @current.id < 0   # unknown ground: the planner would guess
    if @planner_stuck && @current && @current.id == @planner_stuck
      return false unless walk_out(6, any_known: false)
      @planner_stuck = nil
      return true if @current && @current.id == room
    end
    @go2_skipped = true
    unless @map.known?(room) && !@map.rooms[room][:synthetic]
      say "  go2 skipped: #{room} is not a room the planner knows"
      return false
    end
    unless route_proven?(room)
      say "  go2 skipped: no proven route to #{room} #{@map.title(room)} (dark rooms or areas left for later in the way)"
      @unreachable << room
      return false
    end
    @go2_skipped = false
    send(".go2 #{room}")
    deadline = Time.now + budget
    seen = +''
    loop do
      seen << @reader.pump
      if (m = seen.match(/\[travel\] waiting \(up to (\d+) s\)/))
        # A crossing waiting for its ferry or sea mammoth: give it its time
        # when the target is worth it (never for a random far-off room).
        extended = Time.now + m[1].to_i + 30
        deadline = extended if patient && extended > deadline
        seen = seen.sub(m[0]) { '[travel] waited' }
      end
      if seen =~ /\] \(#{room}\)/ && seen =~ Reader::EXITS
        sleep 1.0
        seen << @reader.pump
        @current = Reader.arrival_in(seen) || Arrival.new(room, @map.title(room), [])
        return true if @current.id == room
      end
      if seen =~ /cannot travel to|no route|no known way|\[no_route\]|plan failed|go2: .*(?:not found|unknown|unreachable|nothing|no such)|travel (?:failed|stopped|aborted)|Engine Lua finished: go2/i
        say "  go2 to #{room} failed: #{seen[/[^\n]*(?:cannot travel|no route|failed|stopped|aborted)[^\n]*/i]}"
        @dark_after = seen[/lost in the dark after '([^']+)'/, 1]
        hard = seen =~ /hard_failure|command_failure/i && seen !~ /plan failed/
        if seen =~ /that crossing is closed to this character|no recognized reply/i && seen !~ /plan failed/
          @avoid << room
          save_state   # a kill must not lose this
          say "  #{room} #{@map.title(room)} is closed to this character: never again"
        end
        @current = look
        if hard && @current && @current.id > 0
          # The planner's first step was refused here: it would only try
          # the same step again. Walk away by hand before asking again.
          @planner_stuck = @current.id
          say '  the planner is stuck on a refused step here: walking away by hand first'
        end
        return false
      end
      if seen =~ DEATH
        raise "DEAD during go2: #{seen[DEATH]}"
      end
      if Time.now > deadline
        say "  go2 to #{room} timed out"
        send('.k travel')
        sleep 2
        @current = look
        return false
      end
      sleep 0.3
    end
  end

  # -------------------------------------------------------------- light
  # Gaethzen (Brachius 2026-10-12, elanthipedia): CHARGE <item> <mana> fills
  # it, RUB lights it, and it stays lit until the mana is spent; rubbing
  # does NOT put it out. So the salamander is lit once and lives in the
  # closed backpack, which hides its light; a dark room means: open the
  # pack, take it out, look, stow it, close the pack.
  # Can my own graph reach the room without a dark room or an area left
  # for later on the way? Then go2 may be asked; its 15 s step budget on
  # a bad link is the tool's cost, and the tool avoids the links it knows
  # are bad (Brachius: never bend go2 for a tool).
  def route_proven?(target)
    here = @current && (@map.key_for(@current.id, @current.title) || @current.id)
    return false unless here
    return true if here == target
    here_area = area_of(@current.title)
    seen = Set.new([here])
    queue = [here]
    until queue.empty?
      room = queue.shift
      @map.walkable_edges(room).each do |edge|
        to = edge[:to]
        next if seen.include?(to)
        seen << to
        return true if to == target
        next if @dark_seen.include?(to) || @avoid.include?(to)
        next if impassable?(@map.title(to)) && area_of(@map.title(to)) != here_area
        queue << to
      end
      return false if seen.size > 20_000
    end
    false
  end

  def prompt_text(seconds = 6)
    text = @reader.wait_for(/<prompt/, seconds).to_s
    if (m = text.match(WAIT)) && @last_sent
      sleep(m[1].to_i + 0.5)
      @reader.pump
      reply = @lab.command(@last_sent)
      say "> #{@last_sent} (again after roundtime)" if reply['ok']
      text = @reader.wait_for(/<prompt/, seconds).to_s
    end
    text
  end

  # One .chain sends several non-movement commands and sits out each
  # roundtime (Brachius 2026-10-12); what came back up to the chain's finish
  # line is the game's answer.
  def chain(steps, seconds = 90)
    send('.chain ' + steps.join(' | '))
    text = @reader.wait_for(/Engine Lua finished: chain|chain did not complete/i, seconds)
    unless text
      say '  the chain gave no finish line'
      send('.k chain')
      text = prompt_text(5)
    end
    sleep 0.7
    text = text.to_s + @reader.pump   # the last answer trails the finish line
    text
  end

  def answer_lines(text)
    text.lines.map(&:strip).reject { |l| l.empty? || l =~ /<prompt|^>|Engine Lua|\[chain\]|<[a-zA-Z]/ }
  end

  # The salamander lives lit in the closed backpack (the pack hides its
  # light). Charge it, rub it, LOOK at it: lit = "glows softly"; unlit =
  # "bands of color swirl" (elanthipedia). If the look says unlit after
  # the rub, the rub put a lit one out: rub once more.
  # Brachius: the salamander lives lit in the closed backpack (the pack
  # hides its light). Charge, FOCUS (forges the link, without it a rub
  # does nothing: live 03:08), RUB, LOOK: lit = "glows softly"; unlit =
  # "bands of color swirl". If the look says unlit after the rub, the rub
  # put a lit one out: rub once more.
  # Braxa: wooden torches, flint and a thrusting blade (Brachius 2026-10-12:
  # lower the torch, blade in one hand, flint in the other, LIGHT TORCH
  # WITH FLINT; SNUFF puts it out). Her backpack stays open.
  def check_light
    @light_ok = false
    @light_kit = nil
    text = chain(['open my backpack', 'get my salamander', 'charge my salamander 30', 'focus my salamander', 'rub my salamander', 'look my salamander'])
    if text =~ /You get|salamander from|You are already holding|You rub/i
      @light_kit = :gaethzen
      look = text[/You rub [^\n]*\n(.*)\z/m, 1] || text
      if look =~ UNLIT && look !~ LIT
        say '  the rub put it out: rubbing again'
        look = chain(['rub my salamander', 'look my salamander'])
      end
      @light_ok = look =~ LIT ? true : false
      chain(['stow my salamander', 'close my backpack'])
      say "light check: #{@light_ok ? 'the salamander is lit and stowed' : 'no glow seen'}: #{answer_lines(look).last(3).join(' ')[0, 220]}"
      return
    end
    text = chain(['get my torch', 'stow my torch'])
    if text =~ /You get a[^\n]*torch|torch from/i
      @light_kit = :torch
      @light_ok = true
      say 'light check: torches and flint in the backpack; a dark room gets a torch lit with the blade and flint'
      return
    end
    say "no light in reach: dark rooms will be noted, not lit (#{answer_lines(text).last(2).join(' ')[0, 160]})"
  end

  # In a dark room: light up, look, put the light away. The gaethzen is
  # lit already and only comes out of the pack. A torch cannot be lit in
  # the dark ("It's much too dark in here to do that."): step back the
  # way we came (`back`), light it there, come in again (`again`).
  def ways_back(from, expected)
    return [] unless expected && from && @map.known?(expected)
    @map.walkable_edges(expected).select { |e| e[:to] == from && e[:command] }.map { |e| e[:command] }
  end

  def look_in_the_dark(back: nil, again: nil, from: nil, expected: nil)
    return nil unless @light_ok
    if @light_kit == :torch
      return nil unless again
      out = nil
      way_out = nil
      (ways_back(from, expected) + [back].compact + ['out', again] + (COMPASS - [back].compact)).uniq.each do |way|
        out = move(way)
        if out && out.id > 0
          way_out = way
          break
        end
      end
      return nil unless out && out.id > 0
      again = opposite(way_out) if COMPASS.include?(way_out) && opposite(way_out) && way_out != back
      @in_the_dark = false
      @current = out
      text = chain(['stow right', 'stow left', 'get my torch', 'lower torch to ground', 'get my thrusting blade', 'get my flint', 'light torch with my flint',
                    'stow my blade', 'stow my flint', 'get my torch'], 60)
      unless text =~ /bursts into flames|already (?:lit|burning)|is burning/i
        say "  the torch did not light: #{answer_lines(text).last(2).join(' ')[0, 160]}"
        chain(['stow my torch'])
        return nil
      end
      @carrying_light = true
      arrival = move(again)
      if arrival && arrival.id > 0
        @dark_seen << arrival.id
        @current = arrival
        return arrival
      end
      @in_the_dark = true if arrival && arrival.id == 0
      put_light_away if arrival.nil?
      return nil
    end
    text = chain(['stow right', 'stow left', 'open my backpack', 'get my salamander', 'look'])
    unless text =~ /You get |You are already holding|You remove|You pick up|salamander from/i
      say "  the gaethzen did not come out: #{answer_lines(text).last(2).join(' ')[0, 160]}"
      chain(['close my backpack'])
      return nil
    end
    if text =~ /pitch dark/ && text !~ Reader::EXITS
      text = chain(['charge my salamander 30', 'focus my salamander', 'rub my salamander', 'look'])
      if text =~ /need a free hand|hands are full/i
        say "  the gaethzen could not be rubbed: #{answer_lines(text).last(2).join(' ')[0, 160]}"
        chain(['stow my salamander', 'close my backpack'])
        return nil
      end
    end
    arrival = Reader.arrival_in(text)
    if arrival && arrival.id > 0
      @carrying_light = true
      @dark_seen << arrival.id
      arrival
    else
      chain(['stow my salamander', 'close my backpack'])
      nil
    end
  end

  def put_light_away
    @carrying_light = false
    if @light_kit == :torch
      chain(['snuff my torch', 'stow my torch'])
    elsif @light_kit == :gaethzen
      chain(['stow my salamander', 'close my backpack'])
    end
  end

  # Standing in the dark with no plan: the light comes out (gaethzen), or
  # every way is felt for a lit room. True when a room is known after.
  def find_light_or_way_out
    @in_the_dark = true
    if @light_kit == :gaethzen && @light_ok
      lit = look_in_the_dark
      if lit
        @current = lit
        return true
      end
    end
    if @light_kit == :torch && @light_ok && @dark_after
      # Out by the move that brought us in, torch lit outside, in again.
      again = @dark_after
      @dark_after = nil
      lit = look_in_the_dark(again: again)
      if lit
        @current = lit
        finding(:dark_room, room: lit.id, title: lit.title, via: again) unless @visited.include?(lit.id)
        process_room(lit) unless @visited.include?(lit.id)
        return true
      end
    end
    leave_the_dark(nil)
    @current && @current.id > 0
  end

  # Back out of a dark room we are still standing in.
  CAVE_WAYS = %w[crevice opening passage tunnel hole gap crack fissure crevasse ledge].map { |n| "go #{n}" }.freeze

  def leave_the_dark(back, again = nil, from: nil, expected: nil)
    return unless @in_the_dark
    @in_the_dark = false
    came = (@recent_moves || []).reverse.map { |c| COMPASS.include?(c) ? opposite(c) : nil }.compact
    (ways_back(from, expected) + [back].compact + came + ['out', again].compact + (COMPASS - [back].compact) + CAVE_WAYS).uniq.each do |way|
      out = move(way)
      if out && out.id > 0
        @current = out
        return
      end
      next unless out && out.id == 0 && COMPASS.include?(way) && opposite(way)
      # Still dark: a corridor is followed in a line, then walked back.
      steps = 1
      while steps < 5
        further = move(way)
        break unless further
        if further.id > 0
          @current = further
          say "  out of the dark after #{way} x#{steps + 1}"
          return
        end
        steps += 1
      end
      steps.times { move(opposite(way)) }
    end
    @current = look
  end

  # The character's default buff set, through the package's own script.
  def keep_buffs_up
    @buffs_at = Time.now
    send('.k buffs')
    prompt_text(3)
    sleep 1
    send('.buffs')
    text = @reader.wait_for(/Engine Lua finished: buffs|Engine Lua FAILED: buffs|buffs did not|\[buffs\].*(?:nothing|no set|unknown)/i, 240)
    say "  buffs: #{text ? 'done' : 'no finish line in 4 minutes'}"
    unless text
      send('.k buffs')
      prompt_text(5)
    end
  end

  def buffs_due?
    @buffs_at.nil? || Time.now - @buffs_at > 15 * 60
  end

  # ---------------------------------------------------------- exploring
  def opposite(direction) = OPPOSITE[direction]

  # Walk one of the map's edges by hand: its typed command, or a compound
  # edge's steps in order (an interact step is sent and its prompt
  # awaited; a move step must bring a room).
  def take_edge(edge)
    return move(edge[:command]) if edge[:command]
    return nil unless edge[:steps]
    arrival = nil
    edge[:steps].each do |kind, text|
      if kind == 'interact'
        send(text)
        prompt_text(8)
      else
        command = kind == 'direction' ? text : (text == kind ? kind : "#{kind} #{text}")
        arrival = move(command)
        return nil unless arrival
        @current = arrival if arrival.id > 0
      end
    end
    arrival
  end

  # Walk to a mapped room along the map's own edges, typed by hand, for
  # where the planner says there is no route (the manor attic 2026-10-12:
  # its rooms are mapped, the way back to the stairwell is not).
  def hand_path(target)
    here = @current && (@map.key_for(@current.id, @current.title) || @current.id)
    return false unless here
    here_area = area_of(@current.title)
    parent = { here => nil }
    queue = [here]
    found = here == target
    until queue.empty? || found
      room = queue.shift
      @map.walkable_edges(room).each do |edge|
        next unless edge[:command] || edge[:steps]   # nothing to type
        next if parent.key?(edge[:to])
        if edge[:to] != target
          next if @avoid.include?(edge[:to]) || @dark_seen.include?(edge[:to])
          next if impassable?(@map.title(edge[:to])) && area_of(@map.title(edge[:to])) != here_area
        end
        parent[edge[:to]] = [room, edge]
        if edge[:to] == target
          found = true
          break
        end
        queue << edge[:to]
      end
    end
    return false unless found
    path = []
    room = target
    while (step = parent[room])
      path.unshift(step[1])
      room = step[0]
    end
    return true if path.empty?
    say "  walking #{path.size} steps by hand to #{target} #{@map.title(target)}"
    path.each do |edge|
      room_before = @current && @current.id
      arrival = take_edge(edge)
      if arrival && arrival.id == 0
        @in_the_dark = true
        back = edge[:direction] && opposite(edge[:direction])
        arrival = look_in_the_dark(back: back, again: edge[:command] || edge[:label], from: (@current && @current.id), expected: edge[:to])
        leave_the_dark(back, edge[:command], from: (@current && @current.id), expected: edge[:to]) unless arrival
      end
      unless arrival && arrival.id > 0
        say "  the hand path stopped at #{room_before}: \"#{edge[:label]}\" brought no room (#{@last_refusal.to_s[0, 80]})"
        @map.edges[room_before].delete(edge) if room_before
        @unreachable << target
        return false
      end
      @current = arrival
      @visited << arrival.id
      claim(arrival.id)
      next if arrival.id == edge[:to]
      if @map.synthetic?(edge[:to]) && @map.title(edge[:to]) == arrival.title
        @map.learn(arrival.id, edge[:to])
        @visited << edge[:to]
        next
      end
      say "  the hand path went astray at #{arrival.id} #{arrival.title} (expected #{edge[:to]})"
      @map.edges[room_before].delete(edge) if room_before
      akey = "#{room_before}|#{edge[:label]}"
      unless @astray.include?(akey)
        @astray << akey
        finding(:mismatch, from: room_before, command: edge[:label], expected: edge[:to], expected_title: @map.title(edge[:to]),
                           got: arrival.id, got_title: arrival.title)
      end
      @unreachable << target
      return false
    end
    true
  end

  # From a room the planner cannot start in: the nearest room it knows,
  # over the map's links and the walks just learned, typed by hand.
  def hand_path_out
    here = @current && (@map.key_for(@current.id, @current.title) || @current.id)
    return false unless here
    seen = Set.new([here])
    queue = [here]
    target = nil
    until queue.empty? || target
      room = queue.shift
      @map.walkable_edges(room).each do |edge|
        next unless edge[:command] || edge[:steps]   # nothing to type
        to = edge[:to]
        next if seen.include?(to)
        seen << to
        if @map.known?(to) && !@map.synthetic?(to)
          target = to
          break
        end
        queue << to
      end
    end
    return false unless target
    say "  walking out by the links we know, to #{target} #{@map.title(target)}"
    hand_path(target)
  end

  # The region we stand in: every room reachable by the links we know.
  def region_from(here, limit = 4000)
    seen = Set.new([here])
    queue = [here]
    order = [here]
    until queue.empty? || seen.size > limit
      room = queue.shift
      @map.walkable_edges(room).each do |edge|
        to = edge[:to]
        next if seen.include?(to)
        seen << to
        order << to
        queue << to
      end
    end
    [seen, order]
  end

  # Out of a region the planner cannot leave: first the nearest room on
  # another map (by map number) over the links we know; then the gates
  # into the region (walkable links from outside leading in), tried from
  # the inside the same way or in reverse.
  def escape_region
    here = @current && (@map.key_for(@current.id, @current.title) || @current.id)
    return false unless here
    region, order = region_from(here)
    here_map = @map.map_key(@map.image_of(here))
    target = order.find { |to| to != here && @map.known?(to) && !@map.synthetic?(to) && !@map.image_of(to).empty? && @map.map_key(@map.image_of(to)) != here_map }
    if target
      say "  leaving by the links we know, to #{target} #{@map.title(target)} (#{@map.image_of(target)})"
      return true if hand_path(target)
    end
    gates = []
    order.each do |room|
      @map.inbound(room).each do |edge|
        from = edge[:from]
        next if from.nil? || region.include?(from)
        next if edge[:kind] == 'unsupported' || edge[:kind] == 'interact'
        back = edge[:direction] ? opposite(edge[:direction]) : edge[:command]
        next if back.nil?
        gates << [room, edge, from, back]
      end
    end
    gates.first(3).each do |inside, edge, outside, back|
      say "  a gate into this region: #{outside} -> #{inside} by \"#{edge[:label]}\"; going to #{inside} #{@map.title(inside)} and trying \"#{back}\""
      next unless hand_path(inside)
      there = move(back)
      next unless there && there.id > 0
      @current = there
      unless region.include?(there.id)
        say "  out of the region at #{there.id} #{there.title}"
        return true
      end
    end
    false
  end

  # Step back the way we came, or go2 home.
  def step_back(home, direction)
    back = direction && opposite(direction)
    back ||= direction if direction.to_s =~ /\Ago /   # a portal, a door: the same word from the other side
    if back
      arrival = move(back)
      if arrival && arrival.id == home
        @current = arrival
        return true
      end
    end
    go2(home, budget: 90) || hand_path(home)
  end

  # Real damage: step back out, stop, and leave an ALERT for Brachius.
  def retreat(home, direction)
    finding(:danger, room: (@current && @current.id), title: (@current && @current.title), health: @reader.health)
    send('retreat')
    sleep 1.5
    step_back(home, direction)
    alert = File.join(OUT_DIR, 'ALERT.txt')
    File.write(alert, "#{Time.now} #{@options[:character]} took damage (health #{@reader.health}%) in " \
                      "#{@current && @current.id} #{@current && @current.title}; stepped back out and stopped.\n")
    raise "STOPPED ON DAMAGE: health #{@reader.health}%, see #{alert}"
  end

  # One room: unknown exits first, then queue the mapped ones.
  def shared_visited
    return Set.new unless File.exist?(SHARED)
    Set.new(File.readlines(SHARED).map { |l| l.strip.to_i }.reject(&:zero?))
  end

  def claim(id)
    File.open(SHARED, 'a') { |f| f.puts(id) }
  end

  # Probe the exits the game lists that the map lacks (compass ways, OUT
  # from a room with no paths, GO-things), each once, stepping back.
  def probe_exits(arrival)
    id = arrival.id
    return if id <= 0
    key = @map.key_for(id, arrival.title)
    if key && @map.edges[key].any? { |e| %w[procedure compound].include?(e[:kind]) }
      say "  the map walks #{id} #{arrival.title} by its own procedure: not probed"
      return
    end
    known = key ? @map.compass_exits(key) : []
    unknown = arrival.exits.select { |d| COMPASS.include?(d) && !known.include?(d) }
    unknown << 'out' if arrival.exits.empty? && !known.include?('out') && (key.nil? || @map.walkable_edges(key).empty?)
    mapped_commands = key ? @map.walkable_edges(key).map { |e| e[:command].to_s.downcase } : []
    society = arrival.title.to_s =~ /Society|Forge|Guild|Workshop/i
    arrival.ways.to_a.each do |way|
      noun = way.split.last.to_s.downcase
      next if society && noun =~ /gate/   # a sentry and a fee behind it (Brachius 2026-10-12)
      unknown << way unless mapped_commands.any? { |c| c.start_with?('go ') && c.include?(noun) }
    end
    if key.nil?
      # A room the pack lacks: the ways its description names without an
      # object to see (the pawn broker's tunnel, 2026-10-12).
      Reader.description_ways(arrival.desc).each do |way|
        noun = way.split.last
        next if society && noun =~ /gate/
        next if unknown.include?(way) || arrival.ways.to_a.any? { |w| w.split.last.downcase == noun }
        unknown << way unless mapped_commands.any? { |c| c.start_with?('go ') && c.include?(noun) }
      end
    end
    unknown.each do |direction|
      pkey = "#{id}|#{direction}"
      next if @probed.include?(pkey)
      @probed << pkey
      break if out_of_budget?
      say "probing exit the map lacks: #{direction} from #{id} #{arrival.title}"
      @last_worked = nil
      there = move(direction)
      if there.nil? && direction.start_with?('go ') && direction.split.size > 2
        there = move('go ' + direction.split.last)   # the short noun
      end
      worked = @last_worked || direction
      if there.nil? && (need = requirement_in(@last_refusal))
        finding(:way_needs, from: id, via: direction, answer: @last_refusal, needs: need)
      end
      next unless there
      if there.id == 0
        @in_the_dark = true
        lit = look_in_the_dark(back: opposite(direction), again: direction)
        if lit
          finding(:dark_room, room: lit.id, title: lit.title, from: id, via: direction)
          there = lit
        else
          finding(:dark_unlit, from: id, via: direction)
          leave_the_dark(opposite(direction), direction)
          next
        end
      end
      finding(:missing_exit, from: id, via: worked, to: there.id, to_title: there.title, known_room: @map.known?(there.id))
      @current = there
      if danger?(nil)
        retreat(id, worked)
        next
      end
      process_room(there) unless @visited.include?(there.id)
      unless @current && @current.id == id
        step_back(id, worked)
        unless @current && @current.id == id
          say "  could not step back to #{id} #{arrival.title}: its other exits wait"
          break
        end
      end
    end
  end

  # Sixty moves in one area without a new room or a finding: the area
  # is left for later this run (Brachius: a tool must not spin its wheels).
  def spend_area_budget(arrival)
    return unless arrival && arrival.id > 0
    area = area_of(arrival.title)
    return if area.empty? || @area_left.include?(area)
    if @visited.include?(arrival.id)
      @area_moves[area] += 1
    else
      @area_moves[area] = 0
    end
    return if @area_moves[area] < 60
    @area_left << area
    finding(:area_budget, area: area, moves: @area_moves[area], room: arrival.id)
    @avoid_title = Regexp.union(@avoid_title, /\A#{Regexp.escape(area)}\b/i)
    say "  #{area}: sixty moves without a new room or a finding, left for later this run"
  end

  # The area of a title: "Forest of Night, Murky Woods" -> "Forest of Night".
  def area_of(title)
    title.to_s.split(',').first.to_s.strip
  end

  def note_shift(origin, typed, before, arrival)
    area = area_of(arrival.title)
    return if area.empty? || @maze_areas.include?(area)
    @shifts[area] = (@shifts[area] || 0) + 1
    say "  the way shifted: #{typed} from #{origin} brought #{arrival.id}, last time #{before} (#{area}: #{@shifts[area]})"
    @map.drop_edge(origin, typed)   # a teleport is no link to walk
    return if @shifts[area] < 3
    @maze_areas << area
    finding(:maze, area: area, from: origin, command: typed, got: arrival.id, before: before)
    @avoid_title = Regexp.union(@avoid_title, /\A#{Regexp.escape(area)}\b/i)
    say "  #{area} shifts its ways: left for later this run"
  end

  def left_for_later?(title)
    @avoid_title && title.to_s =~ @avoid_title ? true : false
  end

  # A wall for routes: an avoided or maze area, never one merely out of budget.
  def impassable?(title)
    left_for_later?(title) && !@area_left.include?(area_of(title))
  end

  def process_room(arrival)
    id = arrival.id
    return if id <= 0
    @visited << id
    claim(id)
    remember_exits(arrival)
    return if left_for_later?(arrival.title)
    key = @map.key_for(id, arrival.title)
    if key == id && !@map.synthetic?(id) && !@title_checked.include?(id)
      @title_checked << id
      pack_title = @map.title(id).gsub(/\A\[\[|\]\]\z/, '').strip
      if !pack_title.empty? && pack_title.downcase != arrival.title.to_s.strip.downcase
        finding(:title_mismatch, room: id, title: arrival.title, pack_title: pack_title, exits: arrival.exits.join(','))
      end
    end
    if key && key != id
      @visited << key
      finding(:uid_learned, room: id, title: arrival.title, pack_key: key) unless @learned.include?(id)
      @learned << id
    elsif key.nil?
      if (twin = @map.real_match(arrival.title))
        finding(:number_suspect, room: id, title: arrival.title, map_room: twin, exits: arrival.exits.join(','))
      else
        finding(:new_room, room: id, title: arrival.title, exits: arrival.exits.join(','))
      end
    end
    probe_exits(arrival)
    # Mapped exits, depth first. A room's exits go on the stack once and
    # an exit already walked is never walked again (Braxa went through
    # the Outfitting Society's cedar door for half an hour, 2026-10-12).
    return unless key
    return if @expanded.include?(key)
    @expanded << key
    @map.walkable_edges(key).reverse_each do |edge|
      next if @visited.include?(edge[:to]) || @avoid.include?(edge[:to])
      next if left_for_later?(@map.title(edge[:to]))   # a private room at a paid gate
      tkey = "#{key}|#{edge[:label]}"
      next if @taken.include?(tkey)
      @stack << [id, edge, tkey]
    end
  end

  VESSEL = /\bDeck\b|\bAboard\b|\bCabin\b|Platform|\bHold\b|Gondola|Airship|Riverhawk|Imperial Glory|Halasa Selhin|Bardess|Ferry\b|Barge|Skiff|Galley|Mammoth\b/i

  def aboard?(arrival)
    arrival && arrival.id != 0 && arrival.exits.empty? && arrival.title.to_s =~ VESSEL
  end

  # Ride it out: up to twenty minutes for the room to change, looking
  # every half minute.
  def ride_out
    say "  aboard #{@current.title}: waiting for the landing"
    40.times do
      sleep 30
      @reader.pump
      here = look
      next unless here && here.id > 0 && here.id != @current.id
      say "  landed at #{here.id} #{here.title}"
      @current = here
      return true
    end
    say '  no landing in twenty minutes'
    false
  end

  def planner_room?(arrival)
    arrival && arrival.id > 0 && @map.known?(arrival.id) && !@map.synthetic?(arrival.id) ? true : false
  end

  # Walk by hand: out of a room the planner cannot start in, or away from
  # a corner it cannot route out of (the manor, 2026-10-12: two rooms,
  # the way out a mahogany door the map lacks). A depth-first walk over
  # the rooms it enters: GO-things, the ways the description names,
  # exits the map lacks and fresh links first, each typed once per room;
  # a room with nothing left is SEARCHed once (hidden exits, the
  # Wilderness), then the walk backs up to the room before it and goes
  # on from there (the pawn broker's tunnel, 2026-10-12: two rooms
  # listing only each other, the way out "go road" from the description).
  # Stops at a planner room (any_known) or at one that still has
  # unvisited exits.
  def walk_out(steps = 12, any_known: true)
    return false unless @current && @current.id != 0   # unknown ground (-1) is walked out of too
    entered = Set.new([@current.id])
    tried = Set.new      # "room|command" already typed on this walk
    searched = Set.new   # rooms searched on this walk
    trail = []           # [the room before this one, the way back to it]
    came_by = nil
    start_area = area_of(@current.title)
    steps.times do |step|
      if planner_room?(@current) && (any_known || step > 0)
        return true if any_known
        return true if @map.walkable_edges(@current.id).any? { |e| !@visited.include?(e[:to]) }
        if !start_area.empty? && area_of(@current.title) != start_area
          say "  out of #{start_area} at #{@current.id} #{@current.title}: seeking again from here"
          return true
        end
      end
      here = @current
      key = @map.key_for(here.id, here.title)
      sources = ([key] + (key ? [] : @map.keys_for_title(here.title)) + [here.id]).compact.uniq
      mapped = sources.flat_map { |k| @map.walkable_edges(k) }
      known_dirs = mapped.map { |e| e[:direction] }.compact
      live = here.exits.select { |d| COMPASS.include?(d) }
      back = came_by && opposite(came_by)
      leads_back = lambda do |command|
        e = mapped.find { |m| m[:command] == command || (m[:direction] && m[:direction] == command) }
        e && entered.include?(e[:to])
      end
      ways = here.ways.to_a.reject { |w| leads_back.call(w) }
      named = Reader.description_ways(here.desc).reject { |w| ways.include?(w) || leads_back.call(w) }
      unknown_dirs = (live - known_dirs).reject { |d| d == back || leads_back.call(d) }
      fresh = mapped.reject { |e| entered.include?(e[:to]) || @visited.include?(e[:to]) }.map { |e| e[:command] }.compact
      fresh_edges = mapped.reject { |e| e[:command] || entered.include?(e[:to]) || @visited.include?(e[:to]) }.select { |e| e[:steps] }
      live_fresh = live.reject { |d| d == back || leads_back.call(d) }
      stale = mapped.reject { |e| entered.include?(e[:to]) }.map { |e| e[:command] }.compact
      features = (here.ways.to_a + named).map { |w| w.sub(/\Ago /, '') }
      climbs = features.select { |n| n =~ /stair|ladder|steps|rope|vine|tree|wall|cliff|rock|slope|bank|ledge|gash|crack|crevice|fissure|chimney|shaft|outcrop|column|ridge|stalagmite|formation|dome|boulder/i }.map { |n| "climb #{n}" }.uniq
      waters = features.select { |n| n =~ /pool|spring|stream|river|lake|pond|water|falls/i }.flat_map { |n| ["swim #{n}", "dive #{n}"] }.uniq
      came_in = @map.inbound(here.id).map { |e| e[:direction] && opposite(e[:direction]) }.compact
      guesses = live.empty? ? ['down', 'up'] + COMPASS + ['climb up', 'climb down', 'dive', 'jump', 'swim'] : []
      returning = (here.ways.to_a + live).select { |c| c == back || leads_back.call(c) }
      commands = (ways + unknown_dirs + fresh + live_fresh + stale + climbs + named + waters + (live.empty? ? ['out', 'go door'] : []) + live + came_in).uniq
      commands -= [back] if back   # the way we came is the trail's to take
      commands += returning.reject { |c| commands.include?(c) }   # ...unless nothing else leads anywhere
      commands += guesses.reject { |c| commands.include?(c) || c == back }
      commands += fresh_edges   # compound edges after the typed ones
      moved = false
      commands.each do |command|
        name = command.is_a?(Hash) ? command[:label] : command
        next if tried.include?("#{here.id}|#{name}")
        tried << "#{here.id}|#{name}"
        @last_worked = nil
        there = command.is_a?(Hash) ? take_edge(command) : move(command)
        command = (@last_worked if command.is_a?(String)) || name
        if there && there.id == 0
          @in_the_dark = true
          back_dir = COMPASS.include?(command) ? opposite(command) : nil
          there = look_in_the_dark(back: back_dir, again: command)
          leave_the_dark(back_dir, command) unless there
        end
        next unless there && there.id != 0
        if there.id > 0 && there.id != here.id && mapped.none? { |e| e[:to] == there.id }
          finding(:missing_exit, from: here.id, via: command, to: there.id, to_title: there.title, known_room: @map.known?(there.id))
        end
        way_back = COMPASS.include?(command) ? opposite(command) : nil
        way_back ||= (@map.walkable_edges(there.id).find { |e| e[:to] == here.id && e[:command] } || {})[:command] if there.id > 0
        trail << [here, way_back] if way_back
        came_by = COMPASS.include?(command) ? command : nil
        @current = there
        entered << there.id
        claim(there.id) if there.id > 0
        process_room(there) unless @visited.include?(there.id)
        @visited << there.id if there.id > 0
        entered << @current.id if @current
        moved = true
        break
      end
      next if moved
      # Nothing moved: a hidden exit may show after one search.
      unless searched.include?(here.id)
        searched << here.id
        send('search')
        prompt_text(6)
        looked = look
        if looked && looked.id == here.id
          @current = looked
          next
        end
      end
      # Back up the trail to the room before this one and go on from there.
      prev, way_back = trail.pop
      return false unless prev && way_back
      say "  backing up to #{prev.id} #{prev.title}"
      there = move(way_back)
      return false unless there && there.id == prev.id
      @current = there
      came_by = nil
    end
    planner_room?(@current)
  end

  def seek_next
    30.times do
      return false unless @current
      @unreachable_room = @current.id
      if @current.id == 0
        say 'in the dark: light out, or feeling for a lit room'
        return false unless find_light_or_way_out
      end
      if aboard?(@current)
        return true if ride_out
      end
      unless planner_room?(@current)
        say 'standing where the planner cannot start: walking out first'
        unless hand_path_out || walk_out(12, any_known: true)
          say 'could not walk out to a mapped room'
          return false
        end
        return true unless @stack.empty?
      end
      here = @current && @map.key_for(@current.id, @current.title)
      here_area = area_of(@current.title)
      target = nil
      frontier = nil
      [false].each do |with_crossings|   # on foot only; a crossing is the far-picture rule's business
        break if target || !here
        seen = Set.new([here])
        queue = [here]
        until queue.empty?
          room = queue.shift
          frontier ||= room if room != here && !@unreachable.include?(room) && !@frontier_done.include?(room) && !@avoid.include?(room) && !left_for_later?(@map.title(room)) && frontier?(room)
          @map.walkable_edges(room).each do |edge|
            next if !with_crossings && %w[procedure compound].include?(edge[:kind])   # crossings last
            to = edge[:to]
            next if seen.include?(to)
            seen << to
            next if @avoid.include?(to)
            next if impassable?(@map.title(to)) && area_of(@map.title(to)) != here_area   # never through an avoided or maze area
            next if @map.title(to) =~ VESSEL   # a ride is the far-picture rule's business, never a step on foot
            if !seen?(to) && !@unreachable.include?(to) && !@map.synthetic?(to) && @map.enterable?(to) && !@map.title(to).to_s.empty? && !left_for_later?(@map.title(to))
              target = to
              break
            end
            queue << to
          end
          break if target
        end
      end
      if target
        say "seeking #{target} #{@map.title(target)}"
        if go2(target, patient: true) || hand_path(target)
          @seek_failures = 0
          @current = look unless @current && @current.id == target && !@current.exits.empty?
          unless @current && @current.id == target
            @unreachable << target
            say "  #{target} #{@map.title(target)} is not where we stand after reaching it (a passage that moves on?): not sought again"
          end
          process_room(@current) if @current && @current.id > 0
          return true
        end
        @unreachable << target
        @seek_failures += 1 unless @go2_skipped
        if @seek_failures >= 3
          say '  three plans failed from here: walking out by hand before asking the planner again'
          @seek_failures = 0
          escape_region || walk_out(12, any_known: true)
          return true unless @stack.empty?
        end
        next
      end
      if frontier
        say "nothing unseen on foot: going to #{frontier} #{@map.title(frontier)} for an exit the map lacks"
        @frontier_done << frontier
        if go2(frontier, patient: true) || hand_path(frontier)
          @seek_failures = 0
          @current = look unless @current && @current.id == frontier && !@current.exits.empty?
          @unreachable << frontier unless @current && @current.id == frontier
          if @current && @current.id > 0
            remember_exits(@current)   # the live exits replace the recorder's memory
            probe_exits(@current)
            say "  #{frontier} #{@map.title(frontier)}: nothing left to probe, struck off for the run" if @current.id == frontier && frontier?(frontier)
          end
          return true
        end
        @unreachable << frontier
        next
      end
      # Nothing on foot: an unseen room on an ordinary picture (festival
      # maps are closed most of the year), through the planner.
      festival = /Hollow|Holloweve|GuildFest|ChrisMass|CornMaze|Droughtman|Taisidon|AesthenesClose|Andreshlew/i
      pool = @map.pictured.select do |k|
        !seen?(k) && !@avoid.include?(k) && !@unreachable.include?(k) && !@dropped_pictures.include?(@map.image_of(k)) &&
          !@map.rooms[k][:synthetic] && @map.image_of(k) !~ festival && @map.enterable?(k) && !left_for_later?(@map.title(k))
      end
      here_image = @current ? @map.image_of(@map.key_for(@current.id, @current.title) || @current.id) : ''
      target = here_image.empty? ? nil : pool.find { |k| @map.image_of(k) == here_image }
      unless target
        # Nothing left here: the picture with the most unseen rooms, kept
        # until it is done.
        @far_picture = nil if @far_picture && pool.none? { |k| @map.image_of(k) == @far_picture }
        @far_picture ||= pool.group_by { |k| @map.image_of(k) }.max_by { |_, ks| ks.size }&.first
        target = pool.find { |k| @map.image_of(k) == @far_picture } if @far_picture
        target ||= pool.sample
      end
      return false unless target
      if @seek_failures >= 2
        say 'the planner cannot route from here: leaving by the links we know, else walking out by hand'
        @seek_failures = 0
        escape_region || walk_out(12, any_known: false)
        return true unless @stack.empty?
        next
      end
      far = !here_image.empty? && @map.image_of(target) != here_image
      if far && !route_proven?(target)
        picture = @map.image_of(target)
        dropped = pool.select { |k| @map.image_of(k) == picture }
        dropped.each { |k| @unreachable << k }
        @dropped_pictures << picture
        @far_picture = nil
        say "  #{picture}: no proven route from here, its #{dropped.size} unseen rooms left for later this run"
        next
      end
      say "seeking #{target} #{@map.title(target)} (anywhere unseen#{far ? ', another picture: a crossing may be needed' : ''})"
      if go2(target, patient: far)
        @seek_failures = 0
        @current = look unless @current && @current.id == target && !@current.exits.empty?
        unless @current && @current.id == target
          @unreachable << target
          say "  #{target} #{@map.title(target)} is not where we stand after reaching it (a passage that moves on?): not sought again"
        end
        process_room(@current) if @current && @current.id > 0
        return true
      end
      @unreachable << target
      @seek_failures += 1 unless @go2_skipped
      if far && !@go2_skipped
        picture = @map.image_of(target)
        @dropped_pictures << picture
        @far_picture = nil
        say "  #{picture}: the planner refused the trip, its unseen rooms left for later this run"
      end
    end
    false
  end

  def run
    @lab_ok = true
    3.times do
      @current = look
      break if @current && @current.id != 0
      if @current && @current.id == 0
        say 'starting in the dark: light out, or feeling for a lit room'
        unless @light_known
          check_light
          @light_known = true
        end
        break if find_light_or_way_out
      end
      sleep 4
    end
    raise 'could not read the current room' unless @current && @current.id != 0
    say "standing in #{@current.id} #{@current.title}, exits #{@current.exits.join(',')}"
    here_picture = @map.image_of(@map.key_for(@current.id, @current.title) || @current.id).to_s
    if @unreachable_picture && !@unreachable.empty? && here_picture != @unreachable_picture
      say "  another picture than last time (#{here_picture.empty? ? 'none' : here_picture}): the #{@unreachable.size} rooms judged unreachable before are forgotten"
      @unreachable.clear
    end
    if @light_known
      say "light: #{@light_kit} (checked on an earlier run)"
    else
      check_light
    end
    if aboard?(@current)
      ride_out
    elsif @current.id < 0
      say 'on unknown ground: walking out by what the room shows'
      walk_out(12, any_known: true)
    end
    keep_buffs_up if buffs_due?
    send('.automap')
    @reader.wait_for(/\[automap\]/, 8)
    process_room(@current)
    dry = 0
    found_before = progress_count
    until out_of_budget?
      keep_buffs_up if buffs_due? && @current && @current.id > 0
      if @stack.empty?
        if progress_count > found_before
          dry = 0
          found_before = progress_count
        end
        if seek_next
          dry = 0
        else
          @current = look unless @current && @current.id > 0
          dry += 1
          break if dry >= 6
          if dry.odd? && escape_region
            say 'left the region: seeking again'
            @unreachable.clear   # another region: the planner may reach them from here
          else
            say 'nothing to seek from here: wandering by hand'
            walk_out(40, any_known: false)
          end
        end
        next
      end
      if @current.nil? || @current.id <= 0
        @current = look
        if @current && @current.id == 0
          say 'in the dark: light out, or feeling for a lit room'
          find_light_or_way_out
        end
        unless @current && @current.id > 0
          say 'on unknown ground: walking out by what the room shows'
          walk_out(12, any_known: true)
          next
        end
      end
      from, edge, tkey = @stack.pop
      next if @visited.include?(edge[:to]) || @avoid.include?(edge[:to])
      next if left_for_later?(@map.title(edge[:to]))
      next if tkey && @taken.include?(tkey)
      if (@moves % 5).zero?
        @visited.merge(shared_visited)   # rooms the other explorer walked
        next if @visited.include?(edge[:to])
      end
      unless @current && @current.id == from
        unless go2(from, patient: true) || hand_path(from)
          dropped = @stack.count { |entry| entry[0] == from }
          @stack.reject! { |entry| entry[0] == from }
          say "  cannot get back to #{from} #{@map.title(from)}: #{dropped + 1} exits from there left for later"
          next
        end
      end
      @taken << tkey if tkey
      unless edge[:command] || edge[:steps]
        # A crossing or scripted move: go2 knows how to do it.
        if go2(edge[:to], patient: true)
          process_room(@current) unless @visited.include?(@current.id)
        else
          finding(:crossing_skipped, from: from, to: edge[:to], to_title: @map.title(edge[:to]))
          @avoid << edge[:to]
        end
        next
      end
      arrival = take_edge(edge)
      unless arrival
        finding(:move_refused, from: from, command: edge[:label], expected: edge[:to], answer: @last_refusal, needs: requirement_in(@last_refusal))
        @current = look
        next
      end
      if arrival.id == 0
        @in_the_dark = true
        back = edge[:direction] && opposite(edge[:direction])
        lit = look_in_the_dark(back: back, again: edge[:command], from: from, expected: edge[:to])
        if lit
          finding(:dark_room, room: lit.id, title: lit.title, from: from, via: edge[:command])
          arrival = lit
        else
          finding(:dark_unlit, from: from, via: edge[:command], expected: edge[:to])
          leave_the_dark(back, edge[:command], from: from, expected: edge[:to])
          next
        end
      end
      @current = arrival
      if arrival.id != edge[:to]
        if @map.synthetic?(edge[:to]) && @map.title(edge[:to]) == arrival.title && !@map.known?(arrival.id)
          # The pack's made-up room IS this uid: the edge proves it.
          @map.learn(arrival.id, edge[:to])
          @visited << edge[:to]
          unless @learned.include?(arrival.id)
            finding(:uid_learned, room: arrival.id, title: arrival.title, pack_key: edge[:to], from: from, via: edge[:label])
            @learned << arrival.id
          end
        else
          finding(:mismatch, from: from, command: edge[:label], expected: edge[:to], expected_title: @map.title(edge[:to]),
                             got: arrival.id, got_title: arrival.title)
        end
      end
      if danger?(@reader.last_text[-3000..].to_s)
        retreat(from, edge[:direction])
        next
      end
      process_room(arrival) unless @visited.include?(arrival.id)
      save_state if (@moves % 20).zero?
    end
    save_state
    say "done: #{@moves} moves, #{@visited.size} rooms, #{@findings.size} findings, stack #{@stack.size}"
  ensure
    begin
      put_light_away if @carrying_light
      send('.automap stop')
      @reader.wait_for(/\[automap\]/, 8)
    rescue StandardError => e
      say "could not stop the recorder: #{e.message}"
    end
    save_state
  end
end

# ------------------------------------------------------------------ main
map = WorldMap.new(PACK)
# What the character is: the guild the engine observed, athletics from
# the planner's own log line (or --athletics).
ATHLETICS = { 'Brachius' => 1639, 'Braxa' => 1172 }.freeze
guilds_path = 'C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/profiles/default/observed-guilds.json'
guilds = File.exist?(guilds_path) ? (JSON.parse(File.read(guilds_path)) rescue {}) : {}
map.facts = { 'guild' => guilds[options[:character]].to_s, 'athletics' => (options[:athletics] || ATHLETICS[options[:character]] || 0) }
say "facts: #{map.facts.map { |k, v| "#{k}=#{v}" }.join(' ')}"
learned = map.learn_walks(AUTOMAP)
say "map: #{map.rooms.size} rooms, #{map.pictured.size} on pictures, #{learned} links learned from recorded walks"
lab = Lab.new(options[:port], options[:character])
listing = lab.list
raise "LabLink not answering on #{options[:port]}: #{listing['error']}" unless listing['ok']
say "LabLink: #{listing.reject { |k, _| k == 'ok' }.to_json[0, 300]}"

log = GameLog.new(LOG_ROOT)
running = listing.to_json =~ /"character":"#{options[:character]}","running":true/i

# Log the character in (a window left over from a quit still counts as
# "running" to the lab link, so a dead window is closed and relaunched).
def fresh_login(lab, log, reader_class, character)
  before = log.newest
  say "launching #{character}"
  reply = lab.launch
  raise "launch refused: #{reply['error']}" unless reply['ok']
  deadline = Time.now + 120
  loop do
    newest = log.newest
    break if newest && newest != before && File.read(newest, 200_000).to_s.include?("<app char=\"#{character}\"")
    raise 'login did not show up in the log within two minutes' if Time.now > deadline
    sleep 2
  end
  log.open_newest!
  say "reading #{log.path}"
  reader = reader_class.new(log)
  # The file appears before the game is ready: wait for a prompt after
  # the login banners, then let it settle.
  deadline = Time.now + 120
  seen = +''
  loop do
    seen << reader.pump
    break if seen =~ /<prompt time=/ && seen =~ /NEWS|Obvious/
    raise 'the game never reached a prompt after login' if Time.now > deadline
    sleep 1
  end
  sleep 6
  reader.pump
  reader
end

reader = nil
if running
  log.open_newest!
  say "reading #{log.path} (session already running)"
  reader = Reader.new(log)
  # Alive? A look must bring a room; a window left over from a quit
  # brings nothing.
  lab.command('look')
  text = reader.wait_for(/Obvious (?:paths|exits):|pitch dark/, 8)
  unless text && Reader.arrival_in(text)
    say 'the running window answers nothing: closing it and logging in again'
    lab.close
    sleep 3
    reader = fresh_login(lab, log, Reader, options[:character])
  end
else
  reader = fresh_login(lab, log, Reader, options[:character])
end
explorer = Explorer.new(map, lab, reader, options)
begin
  explorer.run
rescue StandardError => e
  $stopped_on_damage = e.message =~ /STOPPED ON DAMAGE|DEAD/ ? true : false
  say "STOPPED: #{e.message}"
  say e.backtrace.first(4).join(' | ')
ensure
  if !options[:pilot] && !$stopped_on_damage
    begin
      say 'parking: quitting the game'
      lab.command('quit')
      sleep 4
      lab.close
    rescue StandardError
      nil
    end
  end
end
