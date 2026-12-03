#!/usr/bin/env ruby

require "fileutils"
require "json"
require "minitest/autorun"
require "open3"
require "tmpdir"

require_relative "script_api_census"

class ScriptApiCensusTest < Minitest::Test
  def with_fixture_tree
    Dir.mktmpdir("gray-engine-script-census") do |root|
      FileUtils.mkdir_p(File.join(root, "custom"))
      File.write(File.join(root, "native.lic"), <<~RUBY)
        def bput
          :definition_is_not_a_call
        end
        result = DRC.bput("look", /^You (?<verb>see)/i)
        settings = get_settings
        event_settings = get_settings(['events', 'combat'])
        dynamic_settings = get_settings([profile_suffix])
        trigger_data = get_settings('triggers').lich_triggers
        hometown = settings.hometown
        container = settings['loot_container']
        settings.runtime_override = true
        data = get_data('items')
        dynamic_data = get_data(data_type)
        lootables = data.lootables
        args = parse_args({})
        DRCI.get_item?('sword')
        DRCT.walk_to(42)
        DRCT.walk_to('Crossing')
        DRCT.walk_to(destination, true)
        DRCT.order_item('rope')
        Map.dijkstra(1, 2)
        DRSkill.getxp('Athletics')
        DRSkill.getrank('Outdoorsmanship')
        DRSkill.getxp(skill_name)
        DRSkill.getpercent(:Evasion)
        DRSkill.getmodrank('Arcana')
        DRSkill.getskillset(skill_name)
        DRSkill.clear_mind('Attunement')
        DRSkill.gained_exp('Athletics')
        DRSkill.gained_skills.clear
        DRSkill.reset
        DRSkill.start_time
        DRSkill.exp_modifiers
        DRSkill.list
        XMLData.room_title
        UserVars.timer = Time.now
        timer = UserVars.timer
        bag = UserVars['bag']
        UserVars[variable_name] = 3
        UserVars.counter ||= 0
        UserVars.delete('old')
        UserVars.list
        marker = SessionVars.marker
        SessionVars.marker = 1
        rooms = CharSettings['rooms']
        CharSettings['rooms'] = {}
        routes = GameSettings['routes']
        scripts = Settings['scripts']
        Settings.save
        Vars.list
        Room.current
        Map.current
        Lich.log('message')
        echo('message')
        respond('message')
        before_dying { stop_script('worker') }
        DRC.bput("inventory", /You are carrying/)
        DRC.respond_to?(:bput)
        case DRC.bput("case", "matched")
        when "matched" then :ok
        end
        DRC.bput("chain", "matched").length
        DRC.bput("conditional statement", "matched") if ready
        if DRC.bput("condition", "matched")
          :ok
        end
        consume(DRC.bput("argument", "matched"))
        begin
          work
        rescue
          DRC.bput("rescue body", "matched")
        ensure
          DRC.bput("ensure body", "matched")
        end
        if ready
          work
        elsif DRC.bput("elsif condition", "matched")
          DRC.bput("elsif body", "matched")
        end
        for item in [1]
          DRC.bput("for body", "matched")
        end
        history = reget(30)
        found = reget(5, "needle", /history regex/i)
        reget()
        waitforre(/foo.bar/m)
        result.scan(/\\d+/)
        Regexp.union(/one/, /two/)
        value.match?(%r{space separated}x)
      RUBY
      File.write(File.join(root, "custom", "worker.rb"), <<~RUBY)
        Flags.add("ready", "ready text", /(?<item>(?=ready)ready)/i, matcher)
        work if Flags["ready"]
        captured = Flags["ready"][:item]
        Flags["ready"] = true
        Flags[key] = value
        Flags.reset("ready")
        Flags.delete(key)
        DownstreamHook.add("observer", proc { |line| line })
        UpstreamHook.add("command", proc { |line| line })
        Watchfor.new(/notice/, proc {})
        GameObj.inv
        EquipmentManager.new({})
        DRCA.cast_spell('Ease Burden')
        DRCC.find_recipe2('item')
        DRCH.check_health
        DRCM.wealth
        DRCMM.predict
        DRCS.summon_weapon
        DRCTH.has_holy_water?
        LNet.send_message('notice')
        Gtk.queue { work }
        reget(5, "ready")
        # bput("comments do not count")
      RUBY
      yield root
    end
  end

  def test_reports_calls_regex_features_scopes_and_examples
    with_fixture_tree do |root|
      report = GrayEngine::ScriptApiCensus.new(root).run

      assert_equal({ "total" => 2, "native" => 1, "custom" => 1, "parse_failures" => [] },
                   report.fetch("files"))
      assert_equal 12, report.dig("call_groups", "command_response", "occurrences")
      assert_equal 12, report.dig("call_methods", "bput", "occurrences")
      assert_equal 6, report.dig("command_response_usage", "used", "occurrences")
      assert_equal 6, report.dig("command_response_usage", "ignored", "occurrences")
      assert_equal 2, report.dig("history_query_usage", "used", "occurrences")
      assert_equal 2, report.dig("history_query_usage", "ignored", "occurrences")
      assert_equal 3, report.dig("history_query_usage", "literal_limit", "occurrences")
      assert_equal 1, report.dig("history_query_usage", "dynamic_or_default_limit", "occurrences")
      assert_equal 2, report.dig("history_query_usage", "with_filters", "occurrences")
      assert_equal 2, report.dig("history_query_usage", "without_filters", "occurrences")
      assert_equal 2, report.dig("history_query_usage", "string_filter", "occurrences")
      assert_equal 1, report.dig("history_query_usage", "regex_filter", "occurrences")
      assert_equal 30, report.dig("history_query_usage", "maximum_literal_limit")
      assert_equal 1, report.dig("call_methods", "scan", "occurrences")
      assert_equal 1, report.dig("call_groups", "passive_wait", "occurrences")
      assert_equal 1, report.dig("call_groups", "history_query", "custom")
      assert_equal 1, report.dig("qualified_calls", "flags_add", "occurrences")
      assert_equal 1, report.dig("flag_usage", "registrations", "occurrences")
      assert_equal 1, report.dig("flag_usage", "registration_literal_name", "occurrences")
      assert_equal 1, report.dig("flag_usage", "matcher_string", "occurrences")
      assert_equal 1, report.dig("flag_usage", "matcher_regex", "occurrences")
      assert_equal 1, report.dig("flag_usage", "matcher_regex_case_insensitive", "occurrences")
      assert_equal 1, report.dig("flag_usage", "matcher_dynamic", "occurrences")
      assert_equal 1, report.dig("flag_usage", "registration_mixed_matcher_kinds", "occurrences")
      assert_equal 3, report.dig("flag_usage", "maximum_matchers_per_registration")
      assert_equal 23, report.dig("flag_usage", "maximum_literal_matcher_utf8_bytes")
      assert_equal 1, report.dig("flag_usage", "maximum_registrations_per_file")
      assert_equal 3, report.dig("flag_usage", "maximum_matchers_per_file")
      assert_equal 2, report.dig("flag_usage", "reads", "occurrences")
      assert_equal 2, report.dig("flag_usage", "read_literal_name", "occurrences")
      assert_equal 1, report.dig("flag_usage", "capture_reads", "occurrences")
      assert_equal 1, report.dig("flag_usage", "capture_literal_name", "occurrences")
      assert_equal 2, report.dig("flag_usage", "writes", "occurrences")
      assert_equal 1, report.dig("flag_usage", "write_literal_name", "occurrences")
      assert_equal 1, report.dig("flag_usage", "write_dynamic_name", "occurrences")
      assert_equal 1, report.dig("flag_usage", "write_true", "occurrences")
      assert_equal 1, report.dig("flag_usage", "write_other", "occurrences")
      assert_equal 1, report.dig("flag_usage", "resets", "occurrences")
      assert_equal 1, report.dig("flag_usage", "reset_literal_name", "occurrences")
      assert_equal 1, report.dig("flag_usage", "deletes", "occurrences")
      assert_equal 1, report.dig("flag_usage", "delete_dynamic_name", "occurrences")
      assert_equal 1, report.dig("qualified_calls", "downstream_hook_add", "occurrences")
      assert_equal 1, report.dig("qualified_calls", "regexp_union", "occurrences")
      assert_equal 2, report.dig("api_families", "configuration_persistence", "calls",
                                 "get_data", "occurrences")
      assert_equal 4, report.dig("api_families", "configuration_persistence", "calls",
                                 "get_settings", "occurrences")
      assert_equal 1, report.dig("api_families", "configuration_persistence", "calls",
                                 "parse_args", "occurrences")
      assert_equal 1, report.dig("api_families", "configuration_persistence", "files")
      assert_equal 1, report.dig("api_families", "inventory_equipment", "constants",
                                 "DRCI", "occurrences")
      assert_equal 1, report.dig("api_families", "maps_travel", "qualified_methods",
                                 "DRCT.order_item", "occurrences")
      assert_equal 3, report.dig("travel_usage", "calls", "DRCT.walk_to",
                                 "occurrences")
      assert_equal 3, report.dig("travel_usage", "categories", "travel_execution",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "categories", "route_planning",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "categories", "current_location",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "excluded_family_overlap",
                                 "DRCT.order_item", "occurrences")
      assert_equal 2, report.dig("travel_usage", "arities", "DRCT.walk_to.1",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "arities", "DRCT.walk_to.2",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "argument_kinds",
                                 "DRCT.walk_to.arg0.integer", "occurrences")
      assert_equal 1, report.dig("travel_usage", "argument_kinds",
                                 "DRCT.walk_to.arg0.string", "occurrences")
      assert_equal 1, report.dig("travel_usage", "argument_kinds",
                                 "DRCT.walk_to.arg0.dynamic", "occurrences")
      assert_equal 1, report.dig("travel_usage", "argument_kinds",
                                 "DRCT.walk_to.arg1.true", "occurrences")
      assert_equal 1, report.dig("travel_usage", "literal_destinations", "Crossing",
                                 "occurrences")
      assert_equal 1, report.dig("travel_usage", "literal_destination_ids", "42",
                                 "occurrences")
      assert_equal 8, report.dig("travel_usage", "maximum_literal_destination_utf8_bytes")
      assert_equal 42, report.dig("travel_usage", "maximum_literal_destination_id")
      assert_equal 1, report.dig("api_families", "hooks", "files")
      assert_equal 1, report.dig("api_families", "coordination_network", "constants",
                                 "LNet", "occurrences")
      assert_equal 1, report.dig("api_families", "profession_crafting",
                                 "qualified_methods", "DRCC.find_recipe2", "occurrences")
      assert_equal 2, report.dig("skills_usage", "calls", "getxp", "occurrences")
      assert_equal 6, report.dig("skills_usage", "categories", "current_state_query",
                                 "occurrences")
      assert_equal 2, report.dig("skills_usage", "categories", "compatibility_mutation",
                                 "occurrences")
      assert_equal 4, report.dig("skills_usage", "categories", "session_tracking",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "categories", "enumeration",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "argument_kinds", "getxp.literal",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "argument_kinds", "getxp.dynamic",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "argument_kinds", "getpercent.literal",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "argument_kinds", "getskillset.dynamic",
                                 "occurrences")
      assert_equal 2, report.dig("skills_usage", "literal_names", "Athletics",
                                 "occurrences")
      assert_equal 1, report.dig("skills_usage", "literal_names", "Evasion",
                                 "occurrences")
      assert_equal 15, report.dig("skills_usage", "maximum_literal_name_utf8_bytes")
      assert_equal 4, report.dig("configuration_usage", "profile", "calls",
                                 "total", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "calls",
                                 "default", "occurrences")
      assert_equal 2, report.dig("configuration_usage", "profile", "calls",
                                 "literal_suffixes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "calls",
                                 "dynamic_suffixes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "suffixes",
                                 "events", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "suffixes",
                                 "combat", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "suffixes",
                                 "triggers", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "suffixes",
                                 "<dynamic>", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "keys",
                                 "hometown", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "keys",
                                 "loot_container", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "operations",
                                 "writes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "keys",
                                 "runtime_override", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "profile", "keys",
                                 "lich_triggers", "occurrences")
      assert_equal 2, report.dig("configuration_usage", "data", "calls",
                                 "total", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "data", "calls",
                                 "literal_type", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "data", "calls",
                                 "dynamic_type", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "data", "types",
                                 "items", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "data", "types",
                                 "<dynamic>", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "data", "keys",
                                 "lootables", "occurrences")
      assert_equal 2, report.dig("configuration_usage", "stores", "UserVars",
                                 "operations", "reads", "occurrences")
      assert_equal 2, report.dig("configuration_usage", "stores", "UserVars",
                                 "operations", "writes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "operations", "read_writes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "operations", "method_delete", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "operations", "method_list", "occurrences")
      assert_equal 2, report.dig("configuration_usage", "stores", "UserVars",
                                 "keys", "timer", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "keys", "bag", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "keys", "<dynamic>", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "keys", "old", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "UserVars",
                                 "keys", "counter", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "SessionVars",
                                 "operations", "reads", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "SessionVars",
                                 "operations", "writes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "CharSettings",
                                 "operations", "reads", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "CharSettings",
                                 "operations", "writes", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "GameSettings",
                                 "operations", "reads", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "Settings",
                                 "operations", "reads", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "Settings",
                                 "operations", "method_save", "occurrences")
      assert_equal 1, report.dig("configuration_usage", "stores", "Vars",
                                 "operations", "method_list", "occurrences")
      assert_equal 10, report.dig("regex", "literals", "occurrences")
      assert_equal 2, report.dig("regex", "features", "named_capture", "occurrences")
      assert_equal 1, report.dig("regex", "features", "lookaround", "occurrences")
      assert_equal 3, report.dig("regex", "options", "i", "occurrences")
      assert_equal 1, report.dig("regex", "options", "m", "occurrences")
      assert_equal 1, report.dig("regex", "options", "x", "occurrences")
      refute report.dig("regex", "options").key?("}")
      assert_match(/native\.lic:4/, report.dig("call_groups", "command_response", "examples").first)
      assert_match(/native\.lic:4/, report.dig("command_response_usage", "used", "examples").first)
      assert_match(/native\.lic:57/, report.dig("command_response_usage", "ignored", "examples").first)
    end
  end

  def test_cli_writes_parseable_json
    with_fixture_tree do |root|
      output = File.join(root, "report.json")
      stdout, stderr, status = Open3.capture3(
        RbConfig.ruby, File.expand_path("script_api_census.rb", __dir__),
        "--output", output, root
      )

      assert status.success?, "stdout=#{stdout}\nstderr=#{stderr}"
      assert_equal 2, JSON.parse(File.read(output)).dig("files", "total")
    end
  end
end
