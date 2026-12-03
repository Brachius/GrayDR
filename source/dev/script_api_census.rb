#!/usr/bin/env ruby

require "json"
require "optparse"
require "pathname"
require "ripper"
require "set"

module GrayEngine
  class ScriptApiCensus
    CALL_GROUPS = {
      "command_response" => %w[bput],
      "command_send" => %w[put fput],
      "passive_wait" => %w[waitfor waitforre matchwait matchbefore matchafter matchboth],
      "history_query" => %w[reget regetall],
      "stream_queue" => %w[get get? gets gets? clear],
      "timing" => %w[pause waitrt waitrt?],
      "regex_query" => %w[match match? scan],
      "regex_replace" => %w[sub gsub],
      "script_lifecycle" => %w[start_script run_script wait_for_script_to_complete]
    }.freeze

    QUALIFIED_CALLS = {
      "flags_add" => ["Flags", "add"],
      "flags_reset" => ["Flags", "reset"],
      "flags_delete" => ["Flags", "delete"],
      "downstream_hook_add" => ["DownstreamHook", "add"],
      "downstream_hook_remove" => ["DownstreamHook", "remove"],
      "regexp_union" => ["Regexp", "union"],
      "regexp_new" => ["Regexp", "new"],
      "script_current" => ["Script", "current"]
    }.freeze

    API_FAMILIES = {
      "character_state" => {
        "constants" => %w[Account Char DRStats Society Stats XMLData]
      },
      "configuration_persistence" => {
        "constants" => %w[CharSettings GameSettings SessionVars Settings UserVars Vars],
        "calls" => %w[get_data get_settings parse_args]
      },
      "coordination_network" => {
        "constants" => %w[LNet]
      },
      "dragonrealms_core" => {
        "constants" => %w[DRC],
        "calls" => %w[move]
      },
      "frontend_gui" => {
        "constants" => %w[Frontend Gtk TextSubs]
      },
      "hooks" => {
        "constants" => %w[DownstreamHook UpstreamHook Watchfor]
      },
      "inventory_equipment" => {
        "constants" => %w[DRCI EquipmentManager GameObj]
      },
      "lich_services" => {
        "constants" => %w[Lich]
      },
      "magic_casting" => {
        "constants" => %w[DRCA Cooldowns DRSpells Effects Spell Spells]
      },
      "maps_travel" => {
        "constants" => %w[AutoMap DRCT ElanthiaMap Go2 Map]
      },
      "messaging_output" => {
        "constants" => %w[Messaging],
        "calls" => %w[_respond echo respond]
      },
      "money_banking" => {
        "constants" => %w[DRCM]
      },
      "profession_crafting" => {
        "constants" => %w[DRCC]
      },
      "profession_healing" => {
        "constants" => %w[DRCH]
      },
      "profession_holy" => {
        "constants" => %w[DRCTH]
      },
      "profession_moon_mage" => {
        "constants" => %w[DRCMM]
      },
      "profession_summoned_weapon" => {
        "constants" => %w[DRCS]
      },
      "room_objects" => {
        "constants" => %w[DRRoom Room]
      },
      "script_lifecycle" => {
        "constants" => %w[Script],
        "calls" => %w[
          before_dying force_start_script hide_me no_kill_all no_pause_all
          pause_script running? start_script start_scripts_if_available
          stop_script unpause_script
        ]
      },
      "skills_experience" => {
        "constants" => %w[DRSkill Skills]
      }
    }.freeze

    CONFIGURATION_STORES = %w[
      CharSettings GameSettings SessionVars Settings UserVars Vars
    ].freeze
    CONFIGURATION_STORE_METHODS = %w[
      add change clear delete list save save_all to_hash
    ].freeze
    CONFIGURATION_KEY_METHODS = %w[add change delete].freeze

    SKILL_METHOD_CATEGORIES = {
      "getxp" => "current_state_query",
      "getrank" => "current_state_query",
      "getpercent" => "current_state_query",
      "getmodrank" => "current_state_query",
      "getskillset" => "current_state_query",
      "clear_mind" => "compatibility_mutation",
      "reset" => "compatibility_mutation",
      "gained_exp" => "session_tracking",
      "gained_skills" => "session_tracking",
      "start_time" => "session_tracking",
      "exp_modifiers" => "session_tracking",
      "list" => "enumeration"
    }.freeze
    SKILL_NAME_METHODS = %w[
      clear_mind gained_exp getmodrank getpercent getrank getskillset getxp
    ].freeze

    TRAVEL_METHOD_CATEGORIES = {
      "DRCT.walk_to" => "travel_execution",
      "DRCT.retreat" => "tactical_movement",
      "DRCT.sort_destinations" => "destination_ordering",
      "DRCT.get_hometown_target_id" => "destination_resolution",
      "DRCT.tag_to_id" => "destination_resolution",
      "DRCT.find_empty_room" => "destination_resolution",
      "Map.current" => "current_location",
      "Map.ids_from_uid" => "destination_resolution",
      "Map.dijkstra" => "route_planning",
      "Map.findpath" => "route_planning",
      "Map.estimate_time" => "route_estimation",
      "Map.list" => "graph_read",
      "Map.reload" => "graph_maintenance",
      "Map.save_json" => "graph_maintenance",
      "Map.apply_wayto_overrides" => "graph_maintenance",
      "AutoMap.actions" => "map_authoring",
      "AutoMap.confirm" => "map_authoring",
      "AutoMap.link" => "map_authoring",
      "AutoMap.normalize" => "map_authoring",
      "AutoMap.resolve_room" => "map_authoring",
      "ElanthiaMap.current_window" => "frontend_map",
      "ElanthiaMap.run" => "frontend_map",
      "Go2.hinterwilds_travel" => "travel_execution",
      "Go2.data" => "legacy_go2_internal",
      "Go2.get_script_version" => "legacy_go2_internal",
      "Go2.load" => "legacy_go2_internal",
      "Go2.load_go2_settings" => "legacy_go2_internal",
      "Go2.min_fragment_count" => "legacy_go2_internal",
      "Go2.mounted" => "legacy_go2_internal",
      "Go2.save_go2_settings" => "legacy_go2_internal",
      "Go2.silent_command" => "legacy_go2_internal"
    }.freeze
    TRAVEL_RECEIVERS = %w[AutoMap DRCT ElanthiaMap Go2 Map].freeze

    IGNORED_TOKENS = %i[on_sp on_nl on_ignored_nl on_comment].freeze
    EXAMPLE_LIMIT = 8

    def initialize(root)
      @root = Pathname.new(root).expand_path
      raise ArgumentError, "script root does not exist: #{@root}" unless @root.directory?

      @call_lookup = {}
      CALL_GROUPS.each do |group, names|
        names.each { |name| (@call_lookup[name] ||= []) << group }
      end
      @api_family_constant_lookup = Hash.new { |hash, key| hash[key] = [] }
      @api_family_call_lookup = Hash.new { |hash, key| hash[key] = [] }
      API_FAMILIES.each do |family, definition|
        Array(definition["constants"]).each do |constant|
          @api_family_constant_lookup[constant] << family
        end
        Array(definition["calls"]).each do |call|
          @api_family_call_lookup[call] << family
        end
      end
    end

    def run
      files = Dir.glob(@root.join("**", "*.{lic,rb}").to_s).sort
      aggregate = new_aggregate
      parse_failures = []

      files.each do |filename|
        source = File.binread(filename).force_encoding(Encoding::UTF_8).scrub
        relative = Pathname.new(filename).relative_path_from(@root).to_s.tr("\\", "/")
        scope = relative.start_with?("custom/") ? "custom" : "native"
        syntax_tree = Ripper.sexp(source)
        if syntax_tree.nil?
          parse_failures << relative
        else
          analyze_ast_usage(syntax_tree, relative, scope, aggregate)
        end
        analyze_tokens(Ripper.lex(source), relative, scope, aggregate)
      end

      {
        "schema_version" => 1,
        "root" => @root.to_s.tr("\\", "/"),
        "files" => {
          "total" => files.length,
          "native" => files.count { |file| !relative_custom?(file) },
          "custom" => files.count { |file| relative_custom?(file) },
          "parse_failures" => parse_failures
        },
        "call_groups" => finalize_metrics(aggregate.fetch("call_groups")),
        "call_methods" => finalize_metrics(aggregate.fetch("call_methods")),
        "command_response_usage" =>
          finalize_metrics(aggregate.fetch("command_response_usage")),
        "history_query_usage" =>
          finalize_history_query_usage(aggregate.fetch("history_query_usage")),
        "flag_usage" => finalize_flag_usage(aggregate.fetch("flag_usage")),
        "qualified_calls" => finalize_metrics(aggregate.fetch("qualified_calls")),
        "api_families" => finalize_api_families(aggregate.fetch("api_families")),
        "skills_usage" => finalize_skills_usage(aggregate.fetch("skills_usage")),
        "travel_usage" => finalize_travel_usage(aggregate.fetch("travel_usage")),
        "configuration_usage" =>
          finalize_configuration_usage(aggregate.fetch("configuration_usage")),
        "regex" => finalize_regex(aggregate.fetch("regex"))
      }
    end

    private

    def relative_custom?(filename)
      Pathname.new(filename).relative_path_from(@root).each_filename.first == "custom"
    end

    def new_metric
      {
        "occurrences" => 0,
        "native" => 0,
        "custom" => 0,
        "files" => Set.new,
        "examples" => []
      }
    end

    def new_aggregate
      {
        "call_groups" => Hash.new { |hash, key| hash[key] = new_metric },
        "call_methods" => Hash.new { |hash, key| hash[key] = new_metric },
        "command_response_usage" => Hash.new { |hash, key| hash[key] = new_metric },
        "history_query_usage" => {
          "metrics" => Hash.new { |hash, key| hash[key] = new_metric },
          "maximum_literal_limit" => 0
        },
        "flag_usage" => {
          "metrics" => Hash.new { |hash, key| hash[key] = new_metric },
          "maximum_matchers_per_registration" => 0,
          "maximum_literal_matcher_utf8_bytes" => 0,
          "registrations_by_file" => Hash.new(0),
          "matchers_by_file" => Hash.new(0)
        },
        "qualified_calls" => Hash.new { |hash, key| hash[key] = new_metric },
        "skills_usage" => {
          "calls" => Hash.new { |hash, key| hash[key] = new_metric },
          "categories" => Hash.new { |hash, key| hash[key] = new_metric },
          "argument_kinds" => Hash.new { |hash, key| hash[key] = new_metric },
          "literal_names" => Hash.new { |hash, key| hash[key] = new_metric },
          "maximum_literal_name_utf8_bytes" => 0
        },
        "travel_usage" => {
          "calls" => Hash.new { |hash, key| hash[key] = new_metric },
          "categories" => Hash.new { |hash, key| hash[key] = new_metric },
          "arities" => Hash.new { |hash, key| hash[key] = new_metric },
          "argument_kinds" => Hash.new { |hash, key| hash[key] = new_metric },
          "destination_kinds" => Hash.new { |hash, key| hash[key] = new_metric },
          "literal_destinations" => Hash.new { |hash, key| hash[key] = new_metric },
          "literal_destination_ids" => Hash.new { |hash, key| hash[key] = new_metric },
          "excluded_family_overlap" =>
            Hash.new { |hash, key| hash[key] = new_metric },
          "maximum_literal_destination_utf8_bytes" => 0,
          "maximum_literal_destination_id" => 0
        },
        "configuration_usage" => new_configuration_aggregate,
        "api_families" => Hash.new do |hash, key|
          hash[key] = {
            "metric" => new_metric,
            "constants" => Hash.new { |members, member| members[member] = new_metric },
            "calls" => Hash.new { |members, member| members[member] = new_metric },
            "qualified_methods" =>
              Hash.new { |members, member| members[member] = new_metric }
          }
        end,
        "regex" => {
          "literals" => new_metric,
          "features" => Hash.new { |hash, key| hash[key] = new_metric },
          "options" => Hash.new { |hash, key| hash[key] = new_metric }
        }
      }
    end

    def new_configuration_source
      {
        "calls" => Hash.new { |hash, key| hash[key] = new_metric },
        "operations" => Hash.new { |hash, key| hash[key] = new_metric },
        "keys" => Hash.new { |hash, key| hash[key] = new_metric }
      }
    end

    def new_configuration_aggregate
      {
        "profile" => new_configuration_source.merge(
          "suffixes" => Hash.new { |hash, key| hash[key] = new_metric }
        ),
        "data" => new_configuration_source.merge(
          "types" => Hash.new { |hash, key| hash[key] = new_metric }
        ),
        "stores" => CONFIGURATION_STORES.to_h do |store|
          [store, {
            "operations" => Hash.new { |hash, key| hash[key] = new_metric },
            "keys" => Hash.new { |hash, key| hash[key] = new_metric }
          }]
        end
      }
    end

    def analyze_tokens(tokens, relative, scope, aggregate)
      significant = tokens.reject { |token| IGNORED_TOKENS.include?(token[1]) }
      significant.each_with_index do |token, index|
        position, type, value = token
        next unless type == :on_ident
        next if definition_identifier?(significant, index)
        next if symbol_identifier?(significant, index)

        Array(@call_lookup[value]).each do |group|
          record(aggregate["call_groups"][group], relative, position[0], scope)
          record(aggregate["call_methods"][value], relative, position[0], scope)
        end
      end

      QUALIFIED_CALLS.each do |label, (constant, method)|
        significant.each_with_index do |token, index|
          next unless token[1] == :on_const && token[2] == constant
          period = significant[index + 1]
          identifier = significant[index + 2]
          next unless period && %i[on_period on_op].include?(period[1]) && period[2] == "."
          next unless identifier && identifier[1] == :on_ident && identifier[2] == method

          record(aggregate["qualified_calls"][label], relative, token[0][0], scope)
        end
      end

      significant.each_with_index do |token, index|
        position, type, value = token
        next unless type == :on_const

        Array(@api_family_constant_lookup[value]).each do |family|
          family_aggregate = aggregate.fetch("api_families")[family]
          record(family_aggregate.fetch("metric"), relative, position[0], scope)
          record(family_aggregate.fetch("constants")[value],
                 relative, position[0], scope)

          period = significant[index + 1]
          identifier = significant[index + 2]
          next unless period && %i[on_period on_op].include?(period[1]) &&
                      period[2] == "."
          next unless identifier && %i[on_ident on_const on_op].include?(identifier[1])

          record(family_aggregate.fetch("qualified_methods")["#{value}.#{identifier[2]}"],
                 relative, position[0], scope)
        end
      end

      analyze_regexes(tokens, relative, scope, aggregate["regex"])
    end

    def definition_identifier?(tokens, index)
      previous = index.positive? ? tokens[index - 1] : nil
      previous && previous[1] == :on_kw && previous[2] == "def"
    end

    def symbol_identifier?(tokens, index)
      previous = index.positive? ? tokens[index - 1] : nil
      previous && previous[1] == :on_symbeg
    end

    def analyze_ast_usage(syntax_tree, relative, scope, aggregate)
      analyze_skills_usage(
        syntax_tree, relative, scope, aggregate.fetch("skills_usage")
      )
      analyze_travel_usage(
        syntax_tree, relative, scope, aggregate.fetch("travel_usage")
      )
      analyze_configuration_usage(
        syntax_tree, relative, scope, aggregate.fetch("configuration_usage")
      )
      walk_usage_node(syntax_tree, :value) do |node, context|
        analyze_api_family_node(node, relative, scope, aggregate.fetch("api_families"))
        analyze_flag_node(node, relative, scope, aggregate.fetch("flag_usage"))

        if command_response_invocation?(node)
          line = command_response_line(node)
          metrics = aggregate.fetch("command_response_usage")
          record(metrics[context == :statement ? "ignored" : "used"],
                 relative, line, scope)
        end

        invocation = history_query_invocation(node)
        next unless invocation

        history = aggregate.fetch("history_query_usage")
        metrics = history.fetch("metrics")
        line = invocation.fetch("line")
        arguments = invocation.fetch("arguments")
        record(metrics[context == :statement ? "ignored" : "used"],
               relative, line, scope)

        literal_limit = literal_history_limit(arguments.first)
        filters = arguments
        if literal_limit
          record(metrics["literal_limit"], relative, line, scope)
          history["maximum_literal_limit"] =
            [history.fetch("maximum_literal_limit"), literal_limit].max
          filters = arguments.drop(1)
        else
          record(metrics["dynamic_or_default_limit"], relative, line, scope)
        end

        record(metrics[filters.empty? ? "without_filters" : "with_filters"],
               relative, line, scope)
        filters.each do |filter|
          label =
            case filter&.first
            when :string_literal then "string_filter"
            when :regexp_literal then "regex_filter"
            else "dynamic_filter"
            end
          record(metrics[label], relative, line, scope)
        end
      end
    end

    def analyze_skills_usage(syntax_tree, relative, scope, skills_usage)
      walk_configuration_node(syntax_tree) do |node, parent|
        invocation = skill_invocation(node, parent)
        next unless invocation

        method = invocation.fetch("method")
        line = invocation.fetch("line")
        record(skills_usage.fetch("calls")[method], relative, line, scope)
        category = SKILL_METHOD_CATEGORIES.fetch(method, "other")
        record(skills_usage.fetch("categories")[category], relative, line, scope)
        next unless SKILL_NAME_METHODS.include?(method)

        argument = invocation.fetch("arguments").first
        name = literal_string(argument) || literal_symbol(argument)
        kind = name.nil? ? (argument.nil? ? "missing" : "dynamic") : "literal"
        record(skills_usage.fetch("argument_kinds")["#{method}.#{kind}"],
               relative, line, scope)
        next unless name

        record(skills_usage.fetch("literal_names")[name], relative, line, scope)
        bytes = name.encode(Encoding::UTF_8).bytesize
        skills_usage["maximum_literal_name_utf8_bytes"] = [
          skills_usage.fetch("maximum_literal_name_utf8_bytes"), bytes
        ].max
      end
    end

    def skill_invocation(node, parent)
      return nil unless node.is_a?(Array)

      receiver = nil
      token = nil
      arguments = []
      case node.first
      when :method_add_arg
        call = node[1]
        return nil unless call.is_a?(Array) && call.first == :call

        receiver = call[1]
        token = call[3]
        arguments = argument_nodes(node[2])
      when :command_call
        receiver = node[1]
        token = node[3]
        arguments = argument_nodes(node[4])
      when :call
        return nil if parent.is_a?(Array) && parent.first == :method_add_arg &&
                      parent[1].equal?(node)

        receiver = node[1]
        token = node[3]
      else
        return nil
      end
      return nil unless drskill_receiver?(receiver)
      return nil unless token.is_a?(Array) && token.first == :@ident

      { "method" => token[1], "arguments" => arguments,
        "line" => token.dig(2, 0) }
    end

    def drskill_receiver?(node)
      node.is_a?(Array) && node.first == :var_ref &&
        node.dig(1, 0) == :@const && node.dig(1, 1) == "DRSkill"
    end

    def analyze_travel_usage(syntax_tree, relative, scope, travel_usage)
      walk_configuration_node(syntax_tree) do |node, parent|
        invocation = travel_invocation(node, parent)
        next unless invocation

        qualified_method = invocation.fetch("qualified_method")
        line = invocation.fetch("line")
        category = TRAVEL_METHOD_CATEGORIES[qualified_method]
        unless category
          record(travel_usage.fetch("excluded_family_overlap")[qualified_method],
                 relative, line, scope)
          next
        end

        arguments = invocation.fetch("arguments")
        record(travel_usage.fetch("calls")[qualified_method], relative, line, scope)
        record(travel_usage.fetch("categories")[category], relative, line, scope)
        record(travel_usage.fetch("arities")["#{qualified_method}.#{arguments.length}"],
               relative, line, scope)
        arguments.each_with_index do |argument, index|
          kind = travel_argument_kind(argument)
          record(travel_usage.fetch("argument_kinds")[
                   "#{qualified_method}.arg#{index}.#{kind}"],
                 relative, line, scope)
        end

        next unless qualified_method == "DRCT.walk_to"

        destination = arguments.first
        kind = destination.nil? ? "missing" : travel_argument_kind(destination)
        record(travel_usage.fetch("destination_kinds")[kind], relative, line, scope)
        if (name = literal_string(destination))
          record(travel_usage.fetch("literal_destinations")[name],
                 relative, line, scope)
          bytes = name.encode(Encoding::UTF_8).bytesize
          travel_usage["maximum_literal_destination_utf8_bytes"] = [
            travel_usage.fetch("maximum_literal_destination_utf8_bytes"), bytes
          ].max
        elsif (id = literal_integer(destination))
          record(travel_usage.fetch("literal_destination_ids")[id.to_s],
                 relative, line, scope)
          travel_usage["maximum_literal_destination_id"] = [
            travel_usage.fetch("maximum_literal_destination_id"), id
          ].max
        end
      end
    end

    def travel_invocation(node, parent)
      return nil unless node.is_a?(Array)

      receiver = nil
      token = nil
      arguments = []
      case node.first
      when :method_add_arg
        call = node[1]
        return nil unless call.is_a?(Array) && call.first == :call

        receiver = call[1]
        token = call[3]
        arguments = argument_nodes(node[2])
      when :command_call
        receiver = node[1]
        token = node[3]
        arguments = argument_nodes(node[4])
      when :call
        return nil if parent.is_a?(Array) && parent.first == :method_add_arg &&
                      parent[1].equal?(node)

        receiver = node[1]
        token = node[3]
      else
        return nil
      end
      receiver_name = constant_receiver_name(receiver)
      return nil unless TRAVEL_RECEIVERS.include?(receiver_name)
      return nil unless token.is_a?(Array) && token.first == :@ident

      { "qualified_method" => "#{receiver_name}.#{token[1]}",
        "arguments" => arguments, "line" => token.dig(2, 0) }
    end

    def constant_receiver_name(node)
      return nil unless node.is_a?(Array) && node.first == :var_ref

      token = node[1]
      token[1] if token.is_a?(Array) && token.first == :@const
    end

    def travel_argument_kind(node)
      return "missing" if node.nil?
      return "string" unless literal_string(node).nil?
      return "symbol" unless literal_symbol(node).nil?
      return "integer" unless literal_integer(node).nil?
      return node.first.to_s if %i[array hash].include?(node.first)

      literal_keyword(node) || "dynamic"
    end

    def analyze_api_family_node(node, relative, scope, api_families)
      token =
        case node.first
        when :vcall, :fcall, :command then node[1]
        end
      return unless token.is_a?(Array) && token.first == :@ident

      Array(@api_family_call_lookup[token[1]]).each do |family|
        family_aggregate = api_families[family]
        record(family_aggregate.fetch("metric"), relative, token.dig(2, 0), scope)
        record(family_aggregate.fetch("calls")[token[1]],
               relative, token.dig(2, 0), scope)
      end
    end

    def analyze_configuration_usage(syntax_tree, relative, scope, configuration)
      bindings = configuration_bindings(syntax_tree)
      walk_configuration_node(syntax_tree) do |node, parent|
        invocation = configuration_invocation(node)
        unless invocation.nil? || wrapped_unqualified_call?(node, parent)
          record_configuration_invocation(
            invocation, relative, scope, configuration
          )
        end

        analyze_configuration_source_access(
          node, bindings, relative, scope, configuration
        )
        analyze_configuration_store_access(
          node, relative, scope, configuration.fetch("stores")
        )
      end
    end

    def configuration_bindings(syntax_tree)
      bindings = {}
      walk_configuration_node(syntax_tree) do |node, _parent|
        next unless node.first == :assign

        name = configuration_binding_name(node[1])
        invocation = configuration_invocation(node[2])
        next unless name && invocation

        bindings[name] = invocation.fetch("kind")
      end
      bindings
    end

    def walk_configuration_node(node, parent = nil, &block)
      return unless node.is_a?(Array)

      type = node.first
      unless type.is_a?(Symbol)
        node.each { |child| walk_configuration_node(child, parent, &block) }
        return
      end

      yield node, parent
      node.drop(1).each { |child| walk_configuration_node(child, node, &block) }
    end

    def configuration_invocation(node)
      return nil unless node.is_a?(Array)

      token = nil
      arguments = []
      case node.first
      when :vcall, :fcall
        token = node[1]
      when :command
        token = node[1]
        arguments = argument_nodes(node[2])
      when :method_add_arg
        call = node[1]
        return nil unless call.is_a?(Array) && %i[fcall vcall].include?(call.first)

        token = call[1]
        arguments = argument_nodes(node[2])
      else
        return nil
      end
      return nil unless token.is_a?(Array) && token.first == :@ident

      kind = { "get_settings" => "profile", "get_data" => "data" }[token[1]]
      return nil unless kind

      { "kind" => kind, "arguments" => arguments, "line" => token.dig(2, 0) }
    end

    def wrapped_unqualified_call?(node, parent)
      %i[vcall fcall].include?(node.first) && parent.is_a?(Array) &&
        parent.first == :method_add_arg && parent[1].equal?(node)
    end

    def record_configuration_invocation(invocation, relative, scope, configuration)
      source = configuration.fetch(invocation.fetch("kind"))
      calls = source.fetch("calls")
      line = invocation.fetch("line")
      arguments = invocation.fetch("arguments")
      record(calls["total"], relative, line, scope)

      if invocation.fetch("kind") == "profile"
        if arguments.empty?
          record(calls["default"], relative, line, scope)
          return
        end

        literal_suffix = literal_string(arguments.first)
        suffixes = if literal_suffix
                     [literal_suffix]
                   else
                     literal_string_array(arguments.first)
                   end
        if suffixes
          record(calls["literal_suffixes"], relative, line, scope)
          suffixes.each do |suffix|
            record(source.fetch("suffixes")[suffix], relative, line, scope)
          end
        else
          record(calls["dynamic_suffixes"], relative, line, scope)
          record(source.fetch("suffixes")["<dynamic>"], relative, line, scope)
        end
      else
        type = literal_string(arguments.first)
        if type
          record(calls["literal_type"], relative, line, scope)
          record(source.fetch("types")[type], relative, line, scope)
        else
          record(calls["dynamic_type"], relative, line, scope)
          record(source.fetch("types")["<dynamic>"], relative, line, scope)
        end
      end
    end

    def literal_string_array(node)
      return nil unless node.is_a?(Array) && node.first == :array

      elements = node[1] || []
      values = elements.map { |element| literal_string(element) }
      values.all? ? values : nil
    end

    def configuration_binding_name(node)
      return nil unless node.is_a?(Array) && node.first == :var_field

      token = node[1]
      return nil unless token.is_a?(Array) &&
                        %i[@ident @ivar @gvar].include?(token.first)

      token[1]
    end

    def configuration_bound_source(node, bindings)
      return nil unless node.is_a?(Array) && node.first == :var_ref

      token = node[1]
      return nil unless token.is_a?(Array) &&
                        %i[@ident @ivar @gvar].include?(token.first)

      bindings[token[1]]
    end

    def configuration_source_name(node, bindings)
      configuration_bound_source(node, bindings) ||
        configuration_invocation(node)&.fetch("kind")
    end

    def analyze_configuration_source_access(node, bindings, relative, scope,
                                            configuration)
      case node.first
      when :call
        source_name = configuration_source_name(node[1], bindings)
        token = node[3]
        return unless source_name && token.is_a?(Array) && token.first == :@ident

        record_configuration_source_key(
          configuration.fetch(source_name), "reads", token[1], relative,
          token.dig(2, 0), scope
        )
      when :aref
        source_name = configuration_source_name(node[1], bindings)
        return unless source_name

        key = configuration_key_label(argument_nodes(node[2]).first)
        record_configuration_source_key(
          configuration.fetch(source_name), "reads", key, relative,
          configuration_node_line(node), scope
        )
      when :assign, :opassign
        access = configuration_source_write(node[1], bindings)
        return unless access

        operation = node.first == :opassign ? "read_writes" : "writes"
        record_configuration_source_key(
          configuration.fetch(access.fetch("source")), operation,
          access.fetch("key"), relative, access.fetch("line"), scope
        )
      end
    end

    def configuration_source_write(node, bindings)
      return nil unless node.is_a?(Array)

      case node.first
      when :field
        source = configuration_bound_source(node[1], bindings)
        token = node[3]
        return nil unless source && token.is_a?(Array)

        { "source" => source, "key" => token[1], "line" => token.dig(2, 0) }
      when :aref_field
        source = configuration_bound_source(node[1], bindings)
        return nil unless source

        { "source" => source,
          "key" => configuration_key_label(argument_nodes(node[2]).first),
          "line" => configuration_node_line(node) }
      end
    end

    def record_configuration_source_key(source, operation, key, relative, line,
                                        scope)
      record(source.fetch("operations")[operation], relative, line, scope)
      record(source.fetch("keys")[key], relative, line, scope)
    end

    def analyze_configuration_store_access(node, relative, scope, stores)
      case node.first
      when :call
        store = configuration_store_receiver(node[1])
        token = node[3]
        return unless store && token.is_a?(Array) && token.first == :@ident

        method = token[1]
        if CONFIGURATION_STORE_METHODS.include?(method)
          record(stores.fetch(store).fetch("operations")["method_#{method}"],
                 relative, token.dig(2, 0), scope)
        else
          record_configuration_store_key(
            stores.fetch(store), "reads", method, relative, token.dig(2, 0), scope
          )
        end
      when :aref
        store = configuration_store_receiver(node[1])
        return unless store

        record_configuration_store_key(
          stores.fetch(store), "reads",
          configuration_key_label(argument_nodes(node[2]).first), relative,
          configuration_node_line(node), scope
        )
      when :assign, :opassign
        access = configuration_store_write(node[1])
        return unless access

        operation = node.first == :opassign ? "read_writes" : "writes"
        record_configuration_store_key(
          stores.fetch(access.fetch("store")), operation, access.fetch("key"),
          relative, access.fetch("line"), scope
        )
      when :method_add_arg, :command_call
        invocation = configuration_store_method_invocation(node)
        return unless invocation
        if node.first == :command_call &&
           CONFIGURATION_STORE_METHODS.include?(invocation.fetch("method"))
          record(stores.fetch(invocation.fetch("store")).fetch("operations")[
                   "method_#{invocation.fetch('method')}"],
                 relative, invocation.fetch("line"), scope)
        end
        return unless CONFIGURATION_KEY_METHODS.include?(invocation.fetch("method"))

        record(stores.fetch(invocation.fetch("store")).fetch("keys")[
                 configuration_key_label(invocation.fetch("arguments").first)],
               relative, invocation.fetch("line"), scope)
      end
    end

    def configuration_store_receiver(node)
      return nil unless node.is_a?(Array) && node.first == :var_ref

      token = node[1]
      return nil unless token.is_a?(Array) && token.first == :@const
      return nil unless CONFIGURATION_STORES.include?(token[1])

      token[1]
    end

    def configuration_store_write(node)
      return nil unless node.is_a?(Array)

      case node.first
      when :field
        store = configuration_store_receiver(node[1])
        token = node[3]
        return nil unless store && token.is_a?(Array)

        { "store" => store, "key" => token[1], "line" => token.dig(2, 0) }
      when :aref_field
        store = configuration_store_receiver(node[1])
        return nil unless store

        { "store" => store,
          "key" => configuration_key_label(argument_nodes(node[2]).first),
          "line" => configuration_node_line(node) }
      end
    end

    def configuration_store_method_invocation(node)
      call = nil
      arguments = []
      if node.first == :method_add_arg
        call = node[1]
        arguments = argument_nodes(node[2])
      elsif node.first == :command_call
        call = node
        arguments = argument_nodes(node[4])
      end
      return nil unless call.is_a?(Array)
      return nil unless %i[call command_call].include?(call.first)

      receiver = call[1]
      token = call[3]
      store = configuration_store_receiver(receiver)
      return nil unless store && token.is_a?(Array) && token.first == :@ident

      { "store" => store, "method" => token[1], "arguments" => arguments,
        "line" => token.dig(2, 0) }
    end

    def record_configuration_store_key(store, operation, key, relative, line,
                                       scope)
      record(store.fetch("operations")[operation], relative, line, scope)
      record(store.fetch("keys")[key], relative, line, scope)
    end

    def configuration_key_label(node)
      literal_string(node) || literal_symbol(node) || "<dynamic>"
    end

    def configuration_node_line(node)
      return nil unless node.is_a?(Array)
      return node.dig(2, 0) if node.first.to_s.start_with?("@") &&
                                node[2].is_a?(Array)

      node.drop(1).each do |child|
        line = configuration_node_line(child)
        return line if line
      end
      nil
    end

    def analyze_flag_node(node, relative, scope, flag_usage)
      metrics = flag_usage.fetch("metrics")
      if (invocation = qualified_flag_invocation(node))
        method = invocation.fetch("method")
        arguments = invocation.fetch("arguments")
        line = invocation.fetch("line")
        operation = { "add" => "registrations", "reset" => "resets",
                      "delete" => "deletes" }[method]
        if operation
          record(metrics[operation], relative, line, scope)
          key = arguments.first
          prefix = method == "add" ? "registration" : method
          record(metrics["#{prefix}_#{literal_name?(key) ? 'literal' : 'dynamic'}_name"],
                 relative, line, scope)
        end
        if method == "add"
          matchers = arguments.drop(1)
          flag_usage.fetch("registrations_by_file")[relative] += 1
          flag_usage.fetch("matchers_by_file")[relative] += matchers.length
          flag_usage["maximum_matchers_per_registration"] = [
            flag_usage.fetch("maximum_matchers_per_registration"), matchers.length
          ].max
          matcher_kinds = matchers.map do |matcher|
            if (literal = literal_matcher(matcher))
              flag_usage["maximum_literal_matcher_utf8_bytes"] = [
                flag_usage.fetch("maximum_literal_matcher_utf8_bytes"),
                literal.encode(Encoding::UTF_8).bytesize
              ].max
            end
            kind =
              case matcher&.first
              when :string_literal then "string"
              when :regexp_literal then "regex"
              else "dynamic"
              end
            record(metrics["matcher_#{kind}"], relative, line, scope)
            if kind == "regex"
              case_sensitive = !regexp_options(matcher).include?("i")
              record(metrics["matcher_regex_#{case_sensitive ? 'case_sensitive' : 'case_insensitive'}"],
                     relative, line, scope)
            end
            kind
          end
          registration_kind =
            if matcher_kinds.empty?
              "no_matchers"
            elsif matcher_kinds.uniq.length == 1
              "#{matcher_kinds.first}_only"
            else
              "mixed_matcher_kinds"
            end
          record(metrics["registration_#{registration_kind}"], relative, line, scope)
        end
      end

      if (read = flag_aref(node))
        record(metrics["reads"], relative, read.fetch("line"), scope)
        record(metrics["read_#{literal_name?(read.fetch('key')) ? 'literal' : 'dynamic'}_name"],
               relative, read.fetch("line"), scope)
      end

      if (capture = flag_capture_access(node))
        line = capture.fetch("line")
        record(metrics["capture_reads"], relative, line, scope)
        record(metrics["capture_#{literal_name?(capture.fetch('capture')) ? 'literal' : 'dynamic'}_name"],
               relative, line, scope)
      end

      return unless node.first == :assign && (write = flag_aref_field(node[1]))

      line = write.fetch("line")
      record(metrics["writes"], relative, line, scope)
      record(metrics["write_#{literal_name?(write.fetch('key')) ? 'literal' : 'dynamic'}_name"],
             relative, line, scope)
      value_kind = literal_keyword(node[2])
      record(metrics["write_#{value_kind || 'other'}"], relative, line, scope)
    end

    def walk_usage_node(node, context, &block)
      return unless node.is_a?(Array)

      type = node.first
      unless type.is_a?(Symbol)
        node.each { |child| walk_usage_node(child, context, &block) }
        return
      end

      yield node, context
      case type
      when :program
        walk_statement_list(node[1], &block)
      when :bodystmt
        walk_statement_list(node[1], &block)
        node[2..].each { |child| walk_usage_node(child, :value, &block) }
      when :if, :unless
        walk_usage_node(node[1], :value, &block)
        walk_statement_list(node[2], &block)
        walk_usage_node(node[3], :value, &block)
      when :elsif
        walk_usage_node(node[1], :value, &block)
        walk_statement_list(node[2], &block)
        walk_usage_node(node[3], :value, &block)
      when :while, :until
        walk_usage_node(node[1], :value, &block)
        walk_statement_list(node[2], &block)
      when :for
        walk_usage_node(node[1], :value, &block)
        walk_usage_node(node[2], :value, &block)
        walk_statement_list(node[3], &block)
      when :if_mod, :unless_mod, :while_mod, :until_mod
        walk_usage_node(node[1], :value, &block)
        walk_usage_node(node[2], :statement, &block)
      when :when
        walk_usage_node(node[1], :value, &block)
        walk_statement_list(node[2], &block)
        walk_usage_node(node[3], :value, &block)
      when :else
        walk_statement_list(node[1], &block)
      when :rescue
        walk_usage_node(node[1], :value, &block)
        walk_usage_node(node[2], :value, &block)
        walk_statement_list(node[3], &block)
        walk_usage_node(node[4], :value, &block)
      when :ensure
        walk_statement_list(node[1], &block)
      else
        node.drop(1).each { |child| walk_usage_node(child, :value, &block) }
      end
    end

    def walk_statement_list(statements, &block)
      return unless statements.is_a?(Array)

      statements.each { |statement| walk_usage_node(statement, :statement, &block) }
    end

    def command_response_invocation?(node)
      return false unless %i[method_add_arg command command_call].include?(node.first)

      command_response_line(node)
    end

    def command_response_line(node)
      return nil unless node.is_a?(Array)

      token =
        case node[0]
        when :method_add_arg
          call = node[1]
          next_token = call[0] == :call ? call[3] : call[1] if call.is_a?(Array)
          next_token
        when :command
          node[1]
        when :command_call
          node[3]
        end
      if token.is_a?(Array) && token[0] == :@ident && token[1] == "bput"
        token.dig(2, 0)
      end
    end

    def history_query_invocation(node)
      token = nil
      arguments = []
      case node.first
      when :method_add_arg
        call = node[1]
        token = call[0] == :call ? call[3] : call[1] if call.is_a?(Array)
        arguments = argument_nodes(node[2])
      when :command
        token = node[1]
        arguments = argument_nodes(node[2])
      when :command_call
        token = node[3]
        arguments = argument_nodes(node[4])
      when :vcall
        token = node[1]
      else
        return nil
      end
      return nil unless token.is_a?(Array) && token[0] == :@ident
      return nil unless %w[reget regetall].include?(token[1])

      { "line" => token.dig(2, 0), "arguments" => arguments }
    end

    def qualified_flag_invocation(node)
      receiver = nil
      token = nil
      arguments = []
      case node.first
      when :method_add_arg
        call = node[1]
        return nil unless call.is_a?(Array) && call.first == :call

        receiver = call[1]
        token = call[3]
        arguments = argument_nodes(node[2])
      when :command_call
        receiver = node[1]
        token = node[3]
        arguments = argument_nodes(node[4])
      else
        return nil
      end
      return nil unless flags_receiver?(receiver)
      return nil unless token.is_a?(Array) && token.first == :@ident
      return nil unless %w[add reset delete].include?(token[1])

      { "method" => token[1], "line" => token.dig(2, 0),
        "arguments" => arguments }
    end

    def flag_aref(node)
      return nil unless node.is_a?(Array) && node.first == :aref
      return nil unless flags_receiver?(node[1])

      { "key" => argument_nodes(node[2]).first,
        "line" => node.dig(1, 1, 2, 0) }
    end

    def flag_aref_field(node)
      return nil unless node.is_a?(Array) && node.first == :aref_field
      return nil unless flags_receiver?(node[1])

      { "key" => argument_nodes(node[2]).first,
        "line" => node.dig(1, 1, 2, 0) }
    end

    def flag_capture_access(node)
      return nil unless node.is_a?(Array) && node.first == :aref

      flag = flag_aref(node[1])
      return nil unless flag

      { "capture" => argument_nodes(node[2]).first, "line" => flag.fetch("line") }
    end

    def flags_receiver?(node)
      node.is_a?(Array) && node.first == :var_ref &&
        node.dig(1, 0) == :@const && node.dig(1, 1) == "Flags"
    end

    def literal_name?(node)
      !literal_string(node).nil? || !literal_symbol(node).nil?
    end

    def literal_string(node)
      return nil unless node.is_a?(Array) && node.first == :string_literal

      content = node[1]
      return nil unless content.is_a?(Array) && content.first == :string_content
      return "" if content.length == 1
      return nil unless content.length == 2 && content[1].is_a?(Array) &&
                        content[1].first == :@tstring_content

      content[1][1]
    end

    def literal_symbol(node)
      return nil unless node.is_a?(Array) && node.first == :symbol_literal

      token = node.dig(1, 1)
      token[1] if token.is_a?(Array) && %i[@ident @const @op @kw].include?(token.first)
    end

    def literal_integer(node)
      return nil unless node.is_a?(Array) && node.first == :@int
      return nil unless node[1].match?(/\A\d+\z/)

      node[1].to_i
    end

    def literal_matcher(node)
      string = literal_string(node)
      return string unless string.nil?
      return nil unless node.is_a?(Array) && node.first == :regexp_literal

      content = node[1]
      return "" if content == []
      return nil unless content.is_a?(Array) && content.all? do |part|
        part.is_a?(Array) && part.first == :@tstring_content
      end

      content.map { |part| part[1] }.join
    end

    def literal_keyword(node)
      return nil unless node.is_a?(Array) && node.first == :var_ref

      token = node[1]
      return nil unless token.is_a?(Array) && token.first == :@kw
      return token[1] if %w[true false nil].include?(token[1])
    end

    def regexp_options(node)
      return "" unless node.is_a?(Array) && node.first == :regexp_literal

      ending = node[2]
      return "" unless ending.is_a?(Array) && ending.first == :@regexp_end

      ending[1].to_s.sub(%r{\A/}, "")
    end

    def argument_nodes(node)
      return [] unless node.is_a?(Array)

      case node.first
      when :arg_paren
        argument_nodes(node[1])
      when :args_add_block
        node[1].is_a?(Array) ? node[1] : []
      else
        []
      end
    end

    def literal_history_limit(node)
      return nil unless node.is_a?(Array)

      value =
        if node.first == :@int
          node[1]
        elsif node.first == :string_literal
          content = node.dig(1, 1)
          content[1] if content.is_a?(Array) && content.first == :@tstring_content
        end
      return nil unless value&.match?(/\A[1-9]\d*\z/)

      value.to_i
    end

    def analyze_regexes(tokens, relative, scope, regex_aggregate)
      current = nil
      tokens.each do |position, type, value|
        case type
        when :on_regexp_beg
          current = { "line" => position[0], "source" => +"", "interpolated" => false }
        when :on_tstring_content
          current["source"] << value if current
        when :on_embexpr_beg
          if current
            current["interpolated"] = true
            current["source"] << "\#{...}"
          end
        when :on_regexp_end
          next unless current

          record(regex_aggregate["literals"], relative, current["line"], scope)
          regex_features(current["source"], current["interpolated"]).each do |feature|
            record(regex_aggregate["features"][feature], relative, current["line"], scope)
          end
          options = value[/[A-Za-z]+\z/] || ""
          options.each_char do |option|
            record(regex_aggregate["options"][option], relative, current["line"], scope)
          end
          current = nil
        end
      end
    end

    def regex_features(source, interpolated)
      features = []
      features << "interpolated" if interpolated
      features << "named_capture" if source.match?(/\(\?<[_A-Za-z]/)
      features << "lookaround" if source.match?(/\(\?(?:=|!|<=|<!)/)
      features << "absolute_anchor" if source.match?(/\\[Az]/)
      features << "line_anchor" if source.match?(/(?:\A|[^\\])[\^$]/)
      features << "backreference" if source.match?(/\\(?:[1-9]|k[<'])/)
      features << "word_boundary" if source.include?("\\b")
      features
    end

    def record(metric, relative, line, scope)
      metric["occurrences"] += 1
      metric[scope] += 1
      metric["files"] << relative
      example = "#{relative}:#{line}"
      metric["examples"] << example if metric["examples"].length < EXAMPLE_LIMIT
    end

    def finalize_metrics(metrics)
      metrics.keys.sort.to_h do |key|
        metric = metrics.fetch(key)
        [key, {
          "occurrences" => metric.fetch("occurrences"),
          "files" => metric.fetch("files").length,
          "native" => metric.fetch("native"),
          "custom" => metric.fetch("custom"),
          "examples" => metric.fetch("examples")
        }]
      end
    end

    def finalize_history_query_usage(history)
      finalize_metrics(history.fetch("metrics")).merge(
        "maximum_literal_limit" => history.fetch("maximum_literal_limit")
      )
    end

    def finalize_flag_usage(flag_usage)
      finalize_metrics(flag_usage.fetch("metrics")).merge(
        "maximum_matchers_per_registration" =>
          flag_usage.fetch("maximum_matchers_per_registration"),
        "maximum_literal_matcher_utf8_bytes" =>
          flag_usage.fetch("maximum_literal_matcher_utf8_bytes"),
        "maximum_registrations_per_file" =>
          (flag_usage.fetch("registrations_by_file").values.max || 0),
        "maximum_matchers_per_file" =>
          (flag_usage.fetch("matchers_by_file").values.max || 0)
      )
    end

    def finalize_regex(regex)
      {
        "literals" => finalize_metrics("literals" => regex.fetch("literals")).fetch("literals"),
        "features" => finalize_metrics(regex.fetch("features")),
        "options" => finalize_metrics(regex.fetch("options"))
      }
    end

    def finalize_api_families(api_families)
      API_FAMILIES.keys.sort.to_h do |family|
        aggregate = api_families[family]
        metric = aggregate.fetch("metric")
        [family, {
          "occurrences" => metric.fetch("occurrences"),
          "files" => metric.fetch("files").length,
          "native" => metric.fetch("native"),
          "custom" => metric.fetch("custom"),
          "constants" => finalize_metrics(aggregate.fetch("constants")),
          "calls" => finalize_metrics(aggregate.fetch("calls")),
          "qualified_methods" =>
            finalize_metrics(aggregate.fetch("qualified_methods"))
        }]
      end
    end

    def finalize_skills_usage(skills_usage)
      {
        "calls" => finalize_metrics(skills_usage.fetch("calls")),
        "categories" => finalize_metrics(skills_usage.fetch("categories")),
        "argument_kinds" => finalize_metrics(skills_usage.fetch("argument_kinds")),
        "literal_names" => finalize_metrics(skills_usage.fetch("literal_names")),
        "maximum_literal_name_utf8_bytes" =>
          skills_usage.fetch("maximum_literal_name_utf8_bytes")
      }
    end

    def finalize_travel_usage(travel_usage)
      {
        "calls" => finalize_metrics(travel_usage.fetch("calls")),
        "categories" => finalize_metrics(travel_usage.fetch("categories")),
        "arities" => finalize_metrics(travel_usage.fetch("arities")),
        "argument_kinds" => finalize_metrics(travel_usage.fetch("argument_kinds")),
        "destination_kinds" => finalize_metrics(travel_usage.fetch("destination_kinds")),
        "literal_destinations" =>
          finalize_metrics(travel_usage.fetch("literal_destinations")),
        "literal_destination_ids" =>
          finalize_metrics(travel_usage.fetch("literal_destination_ids")),
        "excluded_family_overlap" =>
          finalize_metrics(travel_usage.fetch("excluded_family_overlap")),
        "maximum_literal_destination_utf8_bytes" =>
          travel_usage.fetch("maximum_literal_destination_utf8_bytes"),
        "maximum_literal_destination_id" =>
          travel_usage.fetch("maximum_literal_destination_id")
      }
    end

    def finalize_configuration_usage(configuration)
      profile = configuration.fetch("profile")
      data = configuration.fetch("data")
      {
        "profile" => {
          "calls" => finalize_metrics(profile.fetch("calls")),
          "operations" => finalize_metrics(profile.fetch("operations")),
          "suffixes" => finalize_metrics(profile.fetch("suffixes")),
          "keys" => finalize_metrics(profile.fetch("keys"))
        },
        "data" => {
          "calls" => finalize_metrics(data.fetch("calls")),
          "operations" => finalize_metrics(data.fetch("operations")),
          "types" => finalize_metrics(data.fetch("types")),
          "keys" => finalize_metrics(data.fetch("keys"))
        },
        "stores" => CONFIGURATION_STORES.to_h do |store_name|
          store = configuration.fetch("stores").fetch(store_name)
          [store_name, {
            "operations" => finalize_metrics(store.fetch("operations")),
            "keys" => finalize_metrics(store.fetch("keys"))
          }]
        end
      }
    end
  end
end

if $PROGRAM_NAME == __FILE__
  options = { output: nil }
  parser = OptionParser.new do |opts|
    opts.banner = "Usage: script_api_census.rb [options] SCRIPT_ROOT"
    opts.on("-o", "--output FILE", "Write JSON to FILE instead of stdout") do |value|
      options[:output] = value
    end
  end
  parser.parse!

  root = ARGV.shift or abort(parser.to_s)
  json = JSON.pretty_generate(GrayEngine::ScriptApiCensus.new(root).run) + "\n"
  if options[:output]
    File.write(options[:output], json)
  else
    $stdout.write(json)
  end
end
