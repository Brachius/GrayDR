# Strips wrayth-prime (client-control priming) from a source tree.
# Usage: ruby strip_prime.rb <source-root>
root = ARGV.fetch(0)

def rd(path) = File.binread(path).force_encoding("UTF-8")
def wr(path, text) = File.binwrite(path, text)
def nl(text) = text.include?("\r\n") ? "\r\n" : "\n"

def cut_between(path, from_marker, to_marker)
  s = rd(path)
  a = s.index(from_marker) or abort("#{path}: start marker missing")
  b = s.index(to_marker, a) or abort("#{path}: end marker missing")
  wr(path, s[0...a] + s[b..])
end

def replace_once(path, old, new)
  s = rd(path)
  count = s.scan(old).length
  abort("#{path}: expected 1 match, got #{count} for #{old[0, 60].inspect}") unless count == 1
  wr(path, s.sub(old) { new })
end

Dir.chdir(root)
File.delete("deploy/common/scripts/wrayth-prime.lua")

f = "engine/luaengine.cpp"
cut_between(f, "// Frontend client controls (the bare command prefix, _STATE, _swclose) are",
            "int LuaEngine::send(lua_State* state) {")
n = nl(rd(f))
replace_once(f, "    lua_pushlightuserdata(lua_, this);#{n}    lua_pushcclosure(lua_, &LuaEngine::sendClientControl, 1);#{n}    lua_setfield(lua_, -2, \"send_client_control\");#{n}#{n}", "")

f = "engine/luaengine.h"
replace_once(f, "    static int sendClientControl(lua_State* state);#{nl(rd(f))}", "")

f = "engine/userconfigurationschema.cpp"
cut_between(f, "    ConfigurationFieldSchema wraythPrime;", "    ConfigurationFieldSchema printExperienceGains;")
replace_once(f, "subscriptionTier, wraythPrime,", "subscriptionTier,")

f = "gui/session.cpp"
cut_between(f, "    // wrayth-prime primes the connection's client controls, so it runs",
            "    // \"Print experience gains\": read at print time")
n = nl(rd(f))
replace_once(f, "    if (primeEnabled) names.append(QStringLiteral(\"wrayth-prime\"));#{n}", "")
replace_once(f, "login scripts (afk,#{n}    // wrayth-prime): by name", "login scripts (afk,#{n}    // profit-tracker-service): by name")

f = "gui/session.h"
n = nl(rd(f))
replace_once(f, "    // Automatic login scripts. wrayth-prime is included unless this#{n}    // character turns it off, so the list is recomputed once the#{n}    // character's configuration is known.",
             "    // Automatic login scripts, recomputed once the character's#{n}    // configuration is known.")
puts "strip-prime|ok|#{root}"
