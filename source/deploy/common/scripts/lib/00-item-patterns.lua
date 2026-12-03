-- DATA FILE: game response patterns for item verbs.
-- Ported from Lich lib/dragonrealms/commons/common-items.rb pattern
-- constants (the community's years of collected game messages) plus
-- our own live findings (e.g. "You work your way out of" for plate).
-- EDIT THIS FILE when the game words something new — no rebuild needed;
-- libraries reload on every script run.
--
-- Each verb has:
--   success — the action worked
--   failure — the action definitively failed
--   retry   — try the same command again (transient)
-- Patterns are PCRE alternations matched per line. "(?i)" = ignore case.

dr_item_patterns = {

  get = {
    success = "(?i)you draw (?!\\w+'s wounds)|^You get|^You pick"
      .. "|^You pluck|^You slip|^You scoop|^You deftly remove"
      .. "|^You are already holding|^You fade in for a moment as you"
      .. "|^You carefully lift|^You carefully remove .* from the bundle"
      .. "|^With a flick of your wrist, you stealthily unsheath",
    failure = "^A magical force keeps you from grasping"
      .. "|^You'll need both hands free|^You need both hands free"
      .. "|^You need a free hand"
      .. "|^You can't pick that up with your hand that damaged"
      .. "|^Your (left|right) hand is too injured|^You just can't"
      .. "|^You stop as you realize the .* is not yours"
      .. "|^You can't reach that from here"
      .. "|^You don't seem to be able to move|^You should untie"
      .. "|^You can't do that|^Get what|^I could not|^What were you"
      .. "|already in your inventory",
    retry = "Something appears different about"
      .. "|perhaps try doing that again",
  },

  remove = {
    success = "^Dropping your shoulder|^The .* slide|^Without any effort"
      .. "|^You detach|^You loosen|^You pull|^You.*remove|^You slide"
      .. "|^You sling|^You slip|^You struggle|^You take"
      .. "|^You untie|^You slam the heels|^You work your way"
      .. "|(?i)you tug|as you remove|slide themselves off of your"
      .. "|you manage to loosen|you unlace",
    failure = "^You'll need both hands free|^You need a free hand"
      .. "|^You aren't wearing|^You don't seem to be able to move"
      .. "|^Remove what|^I could not|^What were you|already holding",
    retry = "",
  },

  wear = {
    success = "^You put|^You pull|^You sling|^You attach|^You strap"
      .. "|^You slide|^You spin|^You slip|^You place|^You hang"
      .. "|^You tug|^You struggle|^You squeeze|^You manage"
      .. "|^You gently place|^You work your way|^Fluidly, you sling",
    failure = "^You can't wear|^You (need to|should) unload"
      .. "|close the fan|^You don't seem to be able to move"
      .. "|^Wear what|^I could not|^What were you",
    retry = "",
  },

  untie = {
    success = "^You remove|(?i)you untie",
    failure = "^You don't seem to be able to move"
      .. "|^You fumble with the ties|^You are a little too busy"
      .. "|^You are a bit too busy|^Untie what|^What were you referring",
    retry = "",
  },

  tie = {
    success = "^You .*tie|^You attach|has already been tied off"
      .. "|Tie it off when it's empty\\?",
    failure = "^There's no more free ties|^Tie what"
      .. "|^You are a little too busy|^You don't seem to be able to move"
      .. "|^You must be holding|^Your wounds hinder your ability"
      .. "|close the fan|doesn't seem to fit",
    retry = "",
  },

  stow = {
    success = "^You put|^You hold out|^You stuff|^You tuck"
      .. "|^You open your pouch and put|(?i)^You guide your"
      .. "|(?i)^You nudge your|^As you open your hand to release the"
      .. "|nods toward you as your .* falls into the .* bin|^You add"
      .. "|^You rearrange|^You combine the stacks|^You secure"
      .. "|(?i)^You drop|(?i)^You set"
      .. "|^You carefully fit .* into your bundle"
      .. "|(?i)you draw (?!\\w+'s wounds)|^You get|^You slip"
      .. "|Sheathing your|^You sheath|you slip the .* into your",
    failure = "^Stow what"
      .. "|^I can't find your container for stowing things in"
      .. "|^Please rephrase that command|^What were you referring to"
      .. "|^I could not find what you were referring to"
      .. "|^There isn't any more room in|^There's no room"
      .. "|^(The|That).* too heavy to go in there"
      .. "|^You (need to|should) unload|^You can't do that"
      .. "|^You just can't get|^You can't put items"
      .. "|^You can only take items out"
      .. "|^You don't seem to be able to move|^You need a free hand",
    retry = "Something appears different about"
      .. "|perhaps try doing that again",
  },

  unload = {
    success = "You unload|^Your .* fall.*to your feet\\.$"
      .. "|As you release the string|You .* unloading",
    failure = "But your .* isn't loaded|You can't unload such a weapon"
      .. "|You don't have a ranged weapon to unload"
      .. "|You must be holding the weapon to do that",
    retry = "",
  },

  open = {
    success = "^You open|^You slowly open|^The .* opens|^You unbutton"
      .. "|(It's|is) already open"
      .. "|^You spread your arms, carefully holding your bag",
    failure = "^Please rephrase that command|^What were you referring to"
      .. "|^I could not find what you were referring to",
    retry = "",
  },

  close = {
    success = "^You close|^You quickly close|^You pull|is already closed",
    failure = "^Please rephrase that command|^What were you referring to"
      .. "|^I could not find what you were referring to",
    retry = "",
  },

  dispose = {
    success = "^You drop|^You put|^You spread .* on the ground"
      .. "|smashing it to bits|^As you open your hand to release the"
      .. "|^You toss .* at the domesticated gelapod"
      .. "|^You feed .* a bit warily to the domesticated gelapod",
    failure = "^What were you referring to|^I could not find"
      .. "|^You're kidding, right|^You can't do that|No littering"
      .. "|^Where do you want to put that|^You really shouldn't be loitering"
      .. "|^You don't seem to be able to move"
      .. "|^You need to be standing|^Oddly, when you attempt to stash"
      .. "|^You need something in your right hand|^You can't put that there"
      .. "|^The domesticated gelapod glances warily at"
      .. "|^You should empty it out, first",
    -- "...wait N seconds": the game discarded the drop (roundtime ended a
    -- second early, live Croflux 2026-09-14); the retry path waits out the
    -- published roundtime and sends again, as lich_compat.bput does.
    retry = "^If you still wish to drop it|would damage it"
      .. "|^Something appears different about|perhaps try doing that again"
      .. "|^\\.\\.\\.\\s?wait \\d+ seconds?",
    not_held = "^Perhaps you should be holding that first"
      .. "|^But you aren't holding that",
  },

  trashcan_verb = {
    success = "^You drum your fingers|^You pull a lever"
      .. "|^You poke your finger around",
    failure = "^What were you referring to|^I could not find",
    retry = "",
  },
}
