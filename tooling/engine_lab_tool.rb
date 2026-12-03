#!/usr/bin/env ruby

require "fileutils"
require "digest"
require "json"
require "open3"
require "optparse"
require "pathname"
require "rbconfig"
require "set"
require "socket"
require "tempfile"
require "time"
require "tmpdir"

class EngineLabTool
  BACKUP_ROOT = "D:/LUABackup".freeze
  GENERATED_BACKUP_EXTENSIONS = Set.new(%w[
    .a .dll .exe .ilk .lib .o .obj .pdb
  ]).freeze
  EXTERNAL_PROJECT_STATE_PATHS = %w[
    AGENTS.md
    CLAUDE.md
    HANDOFF.md
    .agents/skills/lich-scripting-testing
    Codex/Work/graydr-engine-lab-package/profiles/default/engine.yaml
    Codex/Work/graydr-engine-lab-package/profiles/default/studio-layout.json
  ].freeze
  PCRE2_VERSION = "10.47".freeze
  PCRE2_ARCHIVE_SHA256 = "D74C183C86C77248AD50017C7F45BAE8F88106A6CCA5D87AD09917E1C6FB0784".freeze
  RYML_VERSION = "0.16.0".freeze
  RYML_SOURCE_REVISION = "f8ac8dd50f4f7916579d55a05ebf9c6488e52670".freeze
  GAME_DATA_PACKAGE_RELATIVE_PATH = "game-data/spells.sqlite3".freeze
  TRAVEL_PACK_PACKAGE_RELATIVE_PATH = "game-data/travel-map.sqlite3".freeze
  TRAVEL_RESPONSES_PACKAGE_RELATIVE_PATH = "game-data/travel-responses.yaml".freeze
  TRAVEL_CROSSINGS_PACKAGE_RELATIVE_PATH = "game-data/travel-crossings.yaml".freeze
  GEAR_RULES_PACKAGE_RELATIVE_PATH = "game-data/gear-rules.yaml".freeze
  # User-owned data files that ship into game-data/ and may be hot-dropped
  # (project data/<name> -> package game-data/<name>).
  MAP_PICTURE_EXTENSIONS = %w[.png .gif .jpg .jpeg].freeze
  USER_GAME_DATA_FILES = %w[travel-crossings.yaml hunting-zones.yaml spell-messages.yaml command-messages.yaml zasele.yaml skills.yaml crafting-tools.yaml skill-gain-rules.yaml].freeze
  DEDICATED_TARGET_JOBS = 6
  DEDICATED_MAKE_JOBS = 4

  TEST_TARGETS = %w[
    engine-account-board
    engine-data-editor
    engine-adapter
    engine-auth
    engine-baseline
    engine-boundary
    engine-combat
    engine-capture-workflow
    engine-command-intent
    engine-commands
    engine-configuration
    engine-configuration-lua
    engine-configuration-studio
    engine-user-yaml
    engine-user-configuration-store
    engine-user-configuration-service
    engine-user-configuration-studio
    engine-game-data-contract
    engine-game-data-pack
    engine-game-data-cache
    engine-game-data-lua
    engine-game-data-runtime
    engine-game-data-sqlite
    engine-gear
    engine-container
    engine-control
    engine-crossing-procedures
    engine-devlab
    engine-dispatch
    engine-domain-state
    engine-headless
    engine-gui-boundary
    engine-gui-transport
    engine-inventory
    engine-lua
    engine-lua-capabilities
    engine-lua-file-safety
    engine-lua-guard
    engine-lua-native-allocation
    engine-lua-native-cpu-safety
    engine-lua-output-safety
    engine-lua-preemption
    engine-lua-session
    engine-lua-timer
    engine-master-train
    engine-native-matcher-safety
    engine-pcre2-limits
    engine-profit
    engine-room
    engine-response
    engine-response-history
    engine-response-watch
    engine-runtime
    engine-scheduler
    engine-session-logger
    engine-state
    engine-state-projection-safety
    engine-skills
    engine-skills-parser
    engine-skills-scale
    engine-supervision
    engine-task-examples
    engine-task-lua
    engine-tasks
    engine-transport
    engine-travel-executor
    engine-travel-graph
    engine-travel-lua
    engine-travel-pack
    engine-travel-responses
    engine-travel-runtime
    engine-travel-session
    engine-room-marks
    engine-map-window
    engine-workflow-handoff
    engine-workflow-handoff-runtime
    engine-workflow-diagnostics
    engine-workflow-lifecycle
    engine-workflow-leases
    engine-workflow-lua
    engine-workflow-messages
    engine-workflow-runtime
    engine-xml
  ].freeze

  ENGINE_TARGETS = %w[engine-host-app engine-control-app account-board-app data-editor-app].freeze
  DEVLAB_TARGETS = %w[engine-devlab-app].freeze
  GAME_DATA_TOOL_TARGETS = %w[engine-game-data-pack-builder-app].freeze
  MAP_PACK_TOOL_TARGETS = %w[engine-map-pack-builder-app].freeze
  GAME_DATA_SMOKE_TARGETS = (GAME_DATA_TOOL_TARGETS +
                             %w[engine-game-data-sqlite engine-game-data-cache
                                engine-game-data-lua
                                engine-game-data-runtime]).freeze
  PACKAGE_EXCLUDED_DIRECTORIES = %w[logs profiles snapshots].freeze
  PACKAGE_EXCLUDED_PREFIXES = %w[engine-lab-].freeze
  PACKAGE_EXCLUDED_FILES = [
    /^Makefile(?:\.|$)/,
    /^object_script\./,
    /^\.qmake\.stash$/,
    /\.pro\.user(?:\.|$)/,
    /\.log$/i
  ].freeze
  MANUAL_WORKFLOW_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
    ../engine/runtimecoordinator.cpp
    ../engine/runtimeworkflowclient.cpp
  ].freeze
  MANUAL_WORKFLOW_PROJECT_REQUIREMENTS = %w[
    ../engine/workflowmessages.cpp
    ../engine/workflowmessages.h
  ].freeze
  MANUAL_TASK_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
    ../engine/enginesession.cpp
    ../engine/supervisionstate.cpp
  ].freeze
  MANUAL_TASK_PROJECT_REQUIREMENTS = %w[
    ../engine/cooperativetasks.cpp
    ../engine/cooperativetasks.h
  ].freeze
  MANUAL_LUA_GUARD_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
  ].freeze
  MANUAL_LUA_GUARD_PROJECT_REQUIREMENTS = %w[
    ../engine/luaexecutionguard.cpp
    ../engine/luaexecutionguard.h
  ].freeze
  MANUAL_GAME_DATA_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
  ].freeze
  MANUAL_GAME_DATA_PROJECT_REQUIREMENTS = %w[
    ../engine/luagamedatamodule.cpp
    ../engine/luagamedatamodule.h
    ../engine/gamedataservice.cpp
    ../engine/gamedataservice.h
  ].freeze
  MANUAL_TRAVEL_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
  ].freeze
  MANUAL_TRAVEL_PROJECT_REQUIREMENTS = %w[
    ../engine/luatravelmodule.cpp
    ../engine/luatravelmodule.h
    ../engine/travelgraph.cpp
    ../engine/travelgraph.h
    ../engine/travelexecutor.cpp
    ../engine/travelexecutor.h
    ../engine/travelsession.cpp
    ../engine/travelsession.h
    ../engine/roommarks.cpp
    ../engine/roommarks.h
  ].freeze
  MANUAL_CONFIGURATION_PROJECT_TRIGGERS = %w[
    ../engine/luaengine.cpp
  ].freeze
  MANUAL_CONFIGURATION_PROJECT_REQUIREMENTS = %w[
    ../engine/configurationservice.cpp
    ../engine/configurationservice.h
    ../engine/luaconfigurationmodule.cpp
    ../engine/luaconfigurationmodule.h
  ].freeze
  MANUAL_SKILL_PROJECT_TRIGGERS = %w[
    ../engine/domainstate.cpp
    ../engine/sessionstate.cpp
  ].freeze
  MANUAL_SKILL_PROJECT_REQUIREMENTS = %w[
    ../engine/skillstateparser.cpp
    ../engine/skillstateparser.h
  ].freeze
  MANUAL_SKILL_CATALOG_PROJECT_TRIGGERS = %w[
    ../engine/enginesession.cpp
  ].freeze
  MANUAL_SKILL_CATALOG_PROJECT_REQUIREMENTS = %w[
    ../engine/skillcatalogparser.cpp
    ../engine/skillcatalogparser.h
  ].freeze
  MANUAL_WORKFLOW_PROJECTION_PROJECT_TRIGGERS = %w[
    ../engine/runtimeadapter.cpp
    ../engine/enginecontrolserver.cpp
  ].freeze
  MANUAL_WORKFLOW_PROJECTION_PROJECT_REQUIREMENTS = %w[
    ../engine/workflowstateprojection.cpp
    ../engine/workflowstateprojection.h
  ].freeze
  MANUAL_PCRE2_PROJECT_TRIGGERS = %w[
    ../engine/nativematcher.cpp
  ].freeze
  MANUAL_PCRE2_PROJECT_REQUIREMENTS = %w[
    include(../engine/pcre2.pri)
  ].freeze
  MANUAL_RYML_PROJECT_TRIGGERS = %w[
    ../engine/useryamladapter.cpp
  ].freeze
  MANUAL_RYML_PROJECT_REQUIREMENTS = %w[
    include(../engine/rapidyaml.pri)
  ].freeze
  AGGREGATE_ENGINE_PROJECT_INCLUDES = %w[
    include(../engine/core.pri)
    include(../engine/engine.pri)
  ].freeze
  QT_RUNTIME_SAFETY_ENTRYPOINTS = %w[
    engine-host/main.cpp
    gui/main.cpp
    devlab/main.cpp
  ].freeze
  QMAKE_DEPENDENCY_EXTENSIONS = %w[.c .cc .cpp .h .hpp .pri .pro .qrc .ui .json].freeze
  FAIL_CLOSED_SOURCE_EXTENSIONS = %w[.c .cc .cpp .h .hpp .pri .pro .qrc .ui].freeze

  def initialize(options)
    @options = options.dup
    if @options[:live_safe]
      # DISABLED by user directive (2026-08-26): serialized builds cost
      # hours for no benefit — this machine handles full-speed builds
      # alongside live game sessions. The flag is accepted so existing
      # invocations don't break, but it never throttles anything.
      warn "live-safe is DISABLED on this machine (user directive " \
           "2026-08-26); building at full speed instead."
      @options[:live_safe] = false
    end
    if @options[:dedicated]
      @options[:jobs] = DEDICATED_MAKE_JOBS
      @options[:target_jobs] = DEDICATED_TARGET_JOBS
    end
    @project_root = File.expand_path("../../..", __dir__)
    @codex_root = File.join(@project_root, "Codex")
    @source_root = File.join(@codex_root, "work", "graydr-engine-lab-source")
    # Public release build only (release\make_release.ps1): build the
    # stripped public copy instead. Never set for normal work.
    override = ENV["GRAYDR_SOURCE_ROOT"].to_s.strip
    @source_root = File.expand_path(override) unless override.empty?
    @build_root = File.join(@codex_root, "work", "graydr-engine-lab-build")
    @package_root = File.join(@codex_root, "work", "graydr-engine-lab-package")
    @qt_root = File.join(@codex_root, "work", "frostbite-tooling", "Qt")
    @pcre2_source_root = File.join(@codex_root, "sources", "pcre2-#{PCRE2_VERSION}")
    @ryml_source_root = File.join(@codex_root, "sources", "rapidyaml-#{RYML_VERSION}")
    @backup_root = BACKUP_ROOT
  end

  def run(command, arguments = [])
    case command
    when "backup-files"
      backup_files(arguments)
    when "backup-worktree"
      backup_worktree(arguments)
    when "plan-changed"
      emit_changed_plan(changed_plan(changed_files(arguments)))
    when "check-changed"
      plan = changed_plan(changed_files(arguments))
      emit_changed_plan(plan)
      run_changed_validation(plan)
    when "doctor"
      doctor
    when "project-audit"
      audit_manual_engine_projects
    when "test-tool"
      run_tool_tests
    when "build-tests"
      doctor
      build_targets(selected_test_targets)
    when "build-engine"
      doctor
      build_targets(ENGINE_TARGETS)
    when "build-devlab"
      doctor
      build_targets(DEVLAB_TARGETS)
    when "game-data-pack-smoke"
      doctor
      build_targets(GAME_DATA_SMOKE_TARGETS)
      run_game_data_pack_smoke
    when "build-map-pack"
      doctor
      build_targets(MAP_PACK_TOOL_TARGETS)
    when "map-rebuild"
      map_rebuild
    when "build-manual"
      build_manual(push: true)
    when "lich-rooms"
      build_lich_rooms
    when "event-rooms"
      build_event_rooms
    when "map-pack-artifact"
      # The travel map into the build tree only (no package touched), with
      # the builder's counts: a check before packaging.
      doctor
      build_targets(MAP_PACK_TOOL_TARGETS)
      puts "map-pack-artifact|#{travel_pack_artifact}|#{JSON.generate(build_travel_pack_artifact)}"
    when "map-pack-smoke"
      doctor
      build_targets(MAP_PACK_TOOL_TARGETS)
      run_map_pack_smoke
    when "map-runtime-smoke"
      doctor
      build_targets(MAP_PACK_TOOL_TARGETS + ["engine-travel-runtime"])
      run_map_runtime_smoke
    when "devlab"
      doctor
      run_devlab
    when "devlab-scale"
      doctor
      run_devlab_scale
    when "scale"
      doctor
      run_tool_tests
      scale_targets = ["engine-workflow-lua"] + DEVLAB_TARGETS
      build_targets(scale_targets)
      run_tests(["engine-workflow-lua"])
      run_devlab_scale
    when "script-api-audit"
      run_script_api_audit
    when "configuration-corpus-audit"
      run_configuration_corpus_audit
    when "map-corpus-audit"
      run_map_corpus_audit
    when "map-action-audit"
      run_map_action_inventory
    when "test"
      doctor
      run_tests(selected_test_targets)
    when "build-gui"
      doctor
      build_targets(["gui"])
    when "gui-smoke"
      doctor
      gui_smoke
    when "all"
      run_validation_pipeline
      if @options[:package]
        require_clean_worktree("package")
        finalize_package
      end
    when "package"
      run_validation_pipeline
      # Commit gate AFTER the full gate passed: a finished fix is a
      # committed fix, but a failed gate must not leave a commit behind.
      require_clean_worktree("package")
      finalize_package
    when "bridge-smoke"
      doctor
      bridge_smoke
    when "verify-package"
      verify_package
    when "hot-drop"
      hot_drop(arguments)
    when "prune-packages"
      prune_packages
    when "finalize-package"
      doctor
      finalize_existing_package
    else
      abort "Unknown command #{command.inspect}. Use backup-files, backup-worktree, plan-changed, check-changed, doctor, project-audit, test-tool, build-tests, build-engine, build-devlab, game-data-pack-smoke, build-map-pack, map-pack-smoke, map-runtime-smoke, devlab, devlab-scale, scale, script-api-audit, configuration-corpus-audit, map-corpus-audit, map-action-audit, test, build-gui, gui-smoke, bridge-smoke, verify-package, hot-drop, prune-packages, finalize-package, build-manual, package, or all."
    end
  end

  private

  def run_validation_pipeline
    doctor
    run_tool_tests
    run_script_api_audit
    run_configuration_corpus_audit
    run_map_corpus_audit
    run_map_action_inventory
    build_targets(ENGINE_TARGETS + DEVLAB_TARGETS + GAME_DATA_TOOL_TARGETS +
                  MAP_PACK_TOOL_TARGETS + TEST_TARGETS)
    run_tests
    run_game_data_pack_smoke
    run_map_pack_smoke
    run_devlab
    build_targets(["gui"])
    gui_smoke
  end

  def run_changed_validation(plan)
    doctor
    run_tool_tests
    run_script_api_audit if plan.fetch(:run_script_api_audit)
    run_configuration_corpus_audit if plan.fetch(:run_configuration_corpus_audit)
    run_map_corpus_audit if plan.fetch(:run_map_corpus_audit)
    build_targets(plan.fetch(:test_targets) + plan.fetch(:application_targets)) unless
      plan.fetch(:test_targets).empty? && plan.fetch(:application_targets).empty?
    run_tests(plan.fetch(:test_targets)) unless plan.fetch(:test_targets).empty?
    run_game_data_pack_smoke if plan.fetch(:run_game_data_pack, false)
    run_map_pack_smoke if plan.fetch(:run_map_pack, false)
    run_devlab if plan.fetch(:run_devlab)
    gui_smoke if plan.fetch(:gui_smoke)
  end

  def changed_files(arguments)
    return explicit_changed_files(arguments) unless arguments.empty?

    git_root = git_repository_root
    tracked = git_lines(git_root, "diff", "--name-only", "--diff-filter=ACDMRTUXB",
                        "HEAD", "--")
    untracked = git_lines(git_root, "ls-files", "--others", "--exclude-standard")
    (tracked + untracked).uniq.sort.map { |path| File.expand_path(path, git_root) }
  end

  def explicit_changed_files(arguments)
    git_root = git_repository_root
    arguments.map do |path|
      File.expand_path(path, git_root)
    end.uniq.sort
  end

  def git_repository_root
    stdout, stderr, status = Open3.capture3("git", "-C", @source_root,
                                            "rev-parse", "--show-toplevel")
    abort "Could not locate Engine Lab Git root: #{stderr.strip}" unless status.success?

    stdout.strip
  end

  def git_lines(root, *arguments)
    stdout, stderr, status = Open3.capture3("git", "-C", root, *arguments)
    abort "git #{arguments.join(' ')} failed: #{stderr.strip}" unless status.success?

    stdout.lines.map(&:strip).reject(&:empty?)
  end

  # Commit gate (user rule 2026-09-01: "I do want you to commit from now
  # on" — and the rule only holds when it is hardcoded into the tool).
  # package and hot-drop are the two doors a finished fix leaves through,
  # so both refuse a dirty worktree. `--commit "reason"` commits every
  # tracked and untracked change under the Git root first (the root
  # .gitignore already excludes build trees and packages), then proceeds.
  COMMIT_TRAILER = "Co-Authored-By: Claude Fable 5.1 <noreply@anthropic.com>"

  def dirty_worktree_lines(root)
    git_lines(root, "status", "--porcelain=v1", "--untracked-files=all")
  end

  def require_clean_worktree(command_name)
    root = git_repository_root
    dirty = dirty_worktree_lines(root)
    return if dirty.empty?

    message = @options[:commit].to_s.strip
    if message.empty?
      preview = dirty.first(20).join("\n  ")
      more = dirty.size > 20 ? "\n  ... #{dirty.size - 20} more" : ""
      abort "#{command_name} refused: #{dirty.size} uncommitted change(s) " \
            "in #{root} (user rule 2026-09-01: a finished fix is a " \
            "committed fix). Re-run with --commit \"<one-line reason>\" " \
            "to commit them first, or commit by hand.\n  #{preview}#{more}"
    end
    commit_worktree(root, message, dirty.size)
  end

  def commit_worktree(root, message, change_count)
    git_lines(root, "add", "-A")
    Tempfile.create(["engine-lab-commit", ".txt"]) do |file|
      file.write("#{message.lines.first.to_s.strip}\n")
      body = message.lines.drop(1).join.strip
      file.write("\n#{body}\n") unless body.empty?
      file.write("\n#{COMMIT_TRAILER}\n")
      file.flush
      git_lines(root, "commit", "--quiet", "-F", file.path)
    end
    head = git_lines(root, "rev-parse", "--short", "HEAD").first
    puts "commit|#{head}|changes=#{change_count}|#{message.lines.first.to_s.strip}"
  end

  def changed_plan(files)
    absolute_files = files.map { |path| File.expand_path(path) }.uniq.sort
    test_targets = Set.new
    application_targets = Set.new
    run_devlab = false
    run_script_api_audit = false
    run_configuration_corpus_audit = false
    run_map_corpus_audit = false
    unmapped = []
    candidate_targets = TEST_TARGETS + ENGINE_TARGETS + DEVLAB_TARGETS +
                        GAME_DATA_TOOL_TARGETS + MAP_PACK_TOOL_TARGETS + ["gui"]
    dependencies = candidate_targets.to_h do |target|
      [target, qmake_dependencies(target_project(target)).map do |path|
        filesystem_path_key(path)
      end.to_set]
    end
    fixture_root = File.join(@source_root, "tests", "fixtures")
    dev_root = File.join(@source_root, "dev")

    absolute_files.each do |path|
      if path_within?(path, fixture_root)
        run_devlab = true
        application_targets << "engine-devlab-app"
        next
      end
      if path_within?(path, dev_root) && File.extname(path).casecmp?(".rb")
        case File.basename(path)
        when "configuration_corpus.rb", "test_configuration_corpus.rb"
          run_configuration_corpus_audit = true
        when "map_corpus.rb", "test_map_corpus.rb"
          run_map_corpus_audit = true
        when "script_api_census.rb", "test_script_api_census.rb"
          run_script_api_audit = true
        else
          run_script_api_audit = true
          run_configuration_corpus_audit = true
          run_map_corpus_audit = true
        end
        next
      end
      next unless path_within?(path, @source_root)
      next unless QMAKE_DEPENDENCY_EXTENSIONS.include?(File.extname(path).downcase)

      path_key = filesystem_path_key(path)
      matched = candidate_targets.select do |target|
        dependencies.fetch(target).include?(path_key)
      end
      dependency_include = {
        File.dirname(pcre2_project) => File.join(@source_root, "engine", "pcre2.pri"),
        File.dirname(ryml_project) => File.join(@source_root, "engine", "rapidyaml.pri")
      }.find { |directory, _include| path_within?(path, directory) }
      if matched.empty? && dependency_include
        included_path = dependency_include.last
        matched = candidate_targets.select do |target|
          dependencies.fetch(target).include?(filesystem_path_key(included_path))
        end
      end
      if matched.empty? && !File.exist?(path)
        matched = deleted_path_targets(path, candidate_targets)
      end
      if matched.empty?
        unmapped << path if FAIL_CLOSED_SOURCE_EXTENSIONS.include?(
          File.extname(path).downcase
        )
        next
      end
      matched.each do |target|
        if TEST_TARGETS.include?(target)
          test_targets << target
        else
          application_targets << target
        end
      end
    end

    unless unmapped.empty?
      relative = unmapped.map { |path| relative_path(path, @source_root) }
      abort "Changed compilable source is not covered by a declared qmake target: #{relative.join(', ')}"
    end

    game_data_runtime_targets = %w[engine-game-data-sqlite engine-game-data-cache
                                   engine-game-data-lua
                                   engine-game-data-runtime]
    if game_data_runtime_targets.any? { |target| test_targets.include?(target) }
      game_data_runtime_targets.each { |target| test_targets << target }
      application_targets << "engine-game-data-pack-builder-app"
    end
    travel_pack_targets = %w[engine-travel-pack engine-travel-runtime]
    if travel_pack_targets.any? { |target| test_targets.include?(target) }
      travel_pack_targets.each { |target| test_targets << target }
      application_targets << "engine-map-pack-builder-app"
    end
    run_devlab ||= application_targets.include?("engine-devlab-app")
    {
      files: absolute_files,
      test_targets: TEST_TARGETS.select { |target| test_targets.include?(target) },
      application_targets: (ENGINE_TARGETS + DEVLAB_TARGETS +
                            GAME_DATA_TOOL_TARGETS + MAP_PACK_TOOL_TARGETS +
                            ["gui"]).select do |target|
        application_targets.include?(target)
      end,
      run_game_data_pack: application_targets.include?("engine-game-data-pack-builder-app"),
      run_map_pack: application_targets.include?("engine-map-pack-builder-app"),
      run_devlab: run_devlab,
      run_script_api_audit: run_script_api_audit,
      run_configuration_corpus_audit: run_configuration_corpus_audit,
      run_map_corpus_audit: run_map_corpus_audit,
      gui_smoke: application_targets.include?("gui")
    }
  end

  def emit_changed_plan(plan)
    printable = plan.merge(
      files: plan.fetch(:files).map do |path|
        path_within?(path, @project_root) ? relative_path(path, @project_root) : path
      end
    )
    puts "changed-plan|#{JSON.generate(printable)}"
  end

  def qmake_dependencies(project, visited = Set.new)
    project = File.expand_path(project)
    return Set.new if visited.include?(project) || !File.file?(project)

    visited << project
    dependencies = Set.new([project])
    directory = File.dirname(project)
    content = File.read(project, encoding: "UTF-8")
    content.scan(/!?include\(([^)]+)\)/).flatten.each do |entry|
      included = resolve_qmake_path(entry, directory)
      dependencies.merge(qmake_dependencies(included, visited)) if included
    end
    content.each_line do |line|
      line = line.sub(/#.*/, "")
      line.scan(/[^\s\\]+/).each do |token|
        token = token.gsub(/\A[({"']+|[),}"']+\z/, "")
        next if token.include?("include(")
        next unless QMAKE_DEPENDENCY_EXTENSIONS.include?(File.extname(token).downcase)

        dependency = resolve_qmake_path(token, directory)
        dependencies << dependency if dependency
      end
    end
    dependencies
  end

  def resolve_qmake_path(value, directory)
    value = value.strip.gsub(/\A["']|["']\z/, "")
    value = value.sub(/\A\$\$PWD(?=\/|\\|\z)/, directory.tr("\\", "/"))
    return nil if value.include?("$$") || value.empty?

    File.expand_path(value.tr("\\", File::SEPARATOR), directory)
  end

  def path_within?(path, root)
    relative = Pathname.new(File.expand_path(path)).relative_path_from(
      Pathname.new(File.expand_path(root))).to_s
    relative != ".." && !relative.start_with?("..#{File::SEPARATOR}")
  end

  def relative_path(path, root)
    Pathname.new(File.expand_path(path)).relative_path_from(
      Pathname.new(File.expand_path(root))).to_s.tr("\\", "/")
  end

  # Git and Ruby can report the same Windows path with different directory
  # casing (for example Codex/Work versus the configured Codex/work). NTFS is
  # case-insensitive, but Set<String> is not, so dependency planning must use a
  # platform-appropriate identity key rather than the display spelling.
  def filesystem_path_key(path)
    key = File.expand_path(path).tr("\\", "/")
    Gem.win_platform? ? key.downcase : key
  end

  # A deleted file cannot appear in the current qmake dependency graph. Route
  # it conservatively by owning source area so removal still compiles the
  # affected product instead of either failing planning or being ignored.
  def deleted_path_targets(path, candidate_targets)
    relative = relative_path(path, @source_root)
    case relative
    when %r{\Agui/} then ["gui"]
    when %r{\Aengine-host/} then ["engine-host-app"]
    when %r{\Aengine-control/} then ["engine-control-app"]
    when %r{\Aaccount-board/} then ["account-board-app"]
    when %r{\Adata-editor/} then ["data-editor-app"]
    when %r{\Adevlab/} then ["engine-devlab-app"]
    when %r{\Agamedata/} then ["engine-game-data-pack-builder-app"]
    when %r{\Atravelpack/} then ["engine-map-pack-builder-app"]
    when %r{\Atests/} then TEST_TARGETS
    when %r{\Aengine/} then candidate_targets
    else []
    end
  end

  def run_tool_tests
    tests = tooling_test_files
    abort "Missing Engine Lab tool tests under #{__dir__}" if tests.empty?

    loader = "ARGV.each { |path| require File.expand_path(path) }"
    stdout, stderr, status = Open3.capture3(
      RbConfig.ruby, "-I", __dir__, "-e", loader, *tests, chdir: __dir__
    )
    unless status.success?
      abort "Engine Lab tool tests failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}"
    end
    totals = stdout.lines.grep(/\d+ runs?, \d+ assertions?/).last.to_s.strip
    puts "tool-tests|#{totals.empty? ? "passed" : totals}"
  end

  def tooling_test_files
    Dir.glob(File.join(__dir__, "test_*.rb")).sort
  end

  def qt_bin
    File.join(@qt_root, "5.12.12", "mingw73_64", "bin")
  end

  def mingw_bin
    File.join(@qt_root, "Tools", "mingw730_64", "bin")
  end

  def openssl_bin
    File.join(@qt_root, "Tools", "QtCreator", "bin")
  end

  def qmake
    File.join(qt_bin, "qmake.exe")
  end

  def make
    File.join(mingw_bin, "mingw32-make.exe")
  end

  def runtime_environment
    {
      "PATH" => [openssl_bin, mingw_bin, qt_bin, ENV.fetch("PATH", "")].join(File::PATH_SEPARATOR),
      "QT_PLUGIN_PATH" => File.join(@qt_root, "5.12.12", "mingw73_64", "plugins"),
      "QT_QPA_PLATFORM_PLUGIN_PATH" => File.join(@qt_root, "5.12.12", "mingw73_64", "plugins", "platforms")
    }
  end

  # DR map corpus location. A native `data/DR` home under the project root
  # wins when it holds map sources; otherwise fall back to the community
  # data inside the Lich reference checkout, which is where the corpus
  # currently lives. `--map-root` still overrides either.
  def default_map_root
    native = File.join(@project_root, "data", "DR")
    return native if Dir.glob(File.join(native, "map-*.json")).any?

    File.join(@project_root, "Lich reference", "data", "DR")
  end

  # Same relocation rule for the scripts corpus: a native project-root
  # `scripts` home wins when present; otherwise the audits read the Lich
  # reference checkout, where the corpus lives on this machine.
  def default_scripts_root
    native = File.join(@project_root, "scripts")
    return native if Dir.exist?(native)

    File.join(@project_root, "Lich reference", "scripts")
  end

  def build_tree
    @build_tree ||= begin
      name = @options[:tree]
      name = "rebuild-#{Time.now.strftime("%Y%m%d-%H%M%S")}-automation" if name.nil? || name.empty?
      File.expand_path(name, @build_root)
    end
  end

  def target_directory(target)
    File.join(build_tree, target)
  end

  def target_project(target)
    return File.join(@source_root, "gui", "gui.pro") if target == "gui"
    return File.join(@source_root, "engine-host", "engine-host.pro") if target == "engine-host-app"
    return File.join(@source_root, "engine-control", "engine-control.pro") if target == "engine-control-app"
    return File.join(@source_root, "account-board", "account-board.pro") if target == "account-board-app"
    return File.join(@source_root, "data-editor", "data-editor.pro") if target == "data-editor-app"
    return File.join(@source_root, "devlab", "engine-devlab.pro") if target == "engine-devlab-app"
    return File.join(@source_root, "gamedata", "game-data-pack-builder.pro") if target == "engine-game-data-pack-builder-app"
    return File.join(@source_root, "travelpack", "travel-pack-builder.pro") if target == "engine-map-pack-builder-app"
    return File.join(@source_root, "tests", "tests.pro") if target == "engine-xml"

    File.join(@source_root, "tests", "#{target}.pro")
  end

  def doctor
    required = {
      "qmake" => qmake,
      "mingw32-make" => make,
      "source" => @source_root,
      "Qt Windows plugin" => File.join(@qt_root, "5.12.12", "mingw73_64", "plugins", "platforms", "qwindows.dll"),
      "OpenSSL crypto" => File.join(openssl_bin, "libcrypto-1_1-x64.dll"),
      "OpenSSL TLS" => File.join(openssl_bin, "libssl-1_1-x64.dll"),
      "PCRE2 source" => File.join(@pcre2_source_root, "src", "pcre2_internal.h"),
      "PCRE2 generic config" => File.join(@pcre2_source_root, "src", "config.h.generic"),
      "PCRE2 generic header" => File.join(@pcre2_source_root, "src", "pcre2.h.generic"),
      "PCRE2 license" => File.join(@pcre2_source_root, "LICENCE.md"),
      "PCRE2 build project" => pcre2_project,
      "Rapid YAML source" => File.join(@ryml_source_root, "src", "ryml.hpp"),
      "Rapid YAML c4core source" => File.join(@ryml_source_root, "ext", "c4core.src", "c4", "substr.hpp"),
      "Rapid YAML license" => File.join(@ryml_source_root, "LICENSE.txt"),
      "Rapid YAML build project" => ryml_project
    }
    missing = required.reject { |_name, path| File.exist?(path) }
    abort "Engine Lab doctor failed: #{missing.map { |name, path| "#{name}=#{path}" }.join("; ")}" unless missing.empty?
    audit_manual_engine_projects
    audit_qt_runtime_safety
    audit_display_contract
    audit_spell_registry

    stdout, stderr, status = Open3.capture3(runtime_environment, qmake, "-query")
    abort "qmake -query failed: #{stderr.strip}" unless status.success?
    ensure_pcre2_dependency
    ensure_ryml_dependency
    puts "doctor|device=#{ENV.fetch("COMPUTERNAME", "unknown")}|qmake=#{qmake}|make=#{make}"
    puts stdout.lines.grep(/QT_VERSION|QT_INSTALL_PREFIX|QMAKE_SPEC/).map(&:strip)
  end

  def audit_manual_engine_projects
    projects = Dir.glob(File.join(@source_root, "**", "*.pro")).sort
    workflow_checked = []
    task_checked = []
    lua_guard_checked = []
    game_data_checked = []
    travel_checked = []
    configuration_checked = []
    skill_checked = []
    skill_catalog_checked = []
    workflow_projection_checked = []
    pcre2_checked = []
    ryml_checked = []
    failures = []
    projects.each do |project|
      content = File.read(project, encoding: "UTF-8").tr("\\", "/")
      aggregate_engine_sources = AGGREGATE_ENGINE_PROJECT_INCLUDES.any? do |entry|
        content.include?(entry)
      end
      if MANUAL_WORKFLOW_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        workflow_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_WORKFLOW_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_TASK_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        task_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_TASK_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_LUA_GUARD_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        lua_guard_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_LUA_GUARD_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_GAME_DATA_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        game_data_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_GAME_DATA_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_TRAVEL_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        travel_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_TRAVEL_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_CONFIGURATION_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        configuration_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_CONFIGURATION_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_SKILL_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        skill_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_SKILL_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_SKILL_CATALOG_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        skill_catalog_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_SKILL_CATALOG_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_WORKFLOW_PROJECTION_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        workflow_projection_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_WORKFLOW_PROJECTION_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_PCRE2_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        pcre2_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_PCRE2_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
      if MANUAL_RYML_PROJECT_TRIGGERS.any? { |entry| content.include?(entry) }
        ryml_checked << project
        missing = aggregate_engine_sources ? [] : MANUAL_RYML_PROJECT_REQUIREMENTS.reject do |entry|
          content.include?(entry)
        end
        failures << "#{project}: missing #{missing.join(", ")}" unless missing.empty?
      end
    end
    abort "Manual engine project dependency audit failed: #{failures.join("; ")}" unless failures.empty?
    puts "project-audit|manual_workflow_projects=#{workflow_checked.length}|workflow_requirements=#{MANUAL_WORKFLOW_PROJECT_REQUIREMENTS.length}|manual_task_projects=#{task_checked.length}|task_requirements=#{MANUAL_TASK_PROJECT_REQUIREMENTS.length}|manual_lua_guard_projects=#{lua_guard_checked.length}|lua_guard_requirements=#{MANUAL_LUA_GUARD_PROJECT_REQUIREMENTS.length}|manual_game_data_projects=#{game_data_checked.length}|game_data_requirements=#{MANUAL_GAME_DATA_PROJECT_REQUIREMENTS.length}|manual_travel_projects=#{travel_checked.length}|travel_requirements=#{MANUAL_TRAVEL_PROJECT_REQUIREMENTS.length}|manual_configuration_projects=#{configuration_checked.length}|configuration_requirements=#{MANUAL_CONFIGURATION_PROJECT_REQUIREMENTS.length}|manual_skill_projects=#{skill_checked.length}|skill_requirements=#{MANUAL_SKILL_PROJECT_REQUIREMENTS.length}|manual_skill_catalog_projects=#{skill_catalog_checked.length}|skill_catalog_requirements=#{MANUAL_SKILL_CATALOG_PROJECT_REQUIREMENTS.length}|manual_workflow_projection_projects=#{workflow_projection_checked.length}|workflow_projection_requirements=#{MANUAL_WORKFLOW_PROJECTION_PROJECT_REQUIREMENTS.length}|manual_pcre2_projects=#{pcre2_checked.length}|pcre2_requirements=#{MANUAL_PCRE2_PROJECT_REQUIREMENTS.length}|manual_ryml_projects=#{ryml_checked.length}|ryml_requirements=#{MANUAL_RYML_PROJECT_REQUIREMENTS.length}|ok"
  end

  def audit_qt_runtime_safety
    header = File.join(@source_root, "engine", "qtruntimesafety.h")
    failures = []
    unless File.file?(header) && File.read(header, encoding: "UTF-8").include?("QT_ENABLE_REGEXP_JIT")
      failures << "#{header}: missing QT regex JIT policy"
    end
    QT_RUNTIME_SAFETY_ENTRYPOINTS.each do |relative|
      path = File.join(@source_root, relative)
      content = File.file?(path) ? File.read(path, encoding: "UTF-8") : ""
      unless content.include?("qtruntimesafety.h") &&
             content.include?("GrayEngine::configureQtRuntimeSafety();")
        failures << "#{path}: missing runtime-safety initialization"
      end
    end
    abort "Qt runtime-safety audit failed: #{failures.join("; ")}" unless failures.empty?
    puts "runtime-safety-audit|entrypoints=#{QT_RUNTIME_SAFETY_ENTRYPOINTS.length}|regexp_jit=disabled|ok"
  end

  # Story-window display contract (user directive 2026-08-26, after the
  # ordering was broken and re-fixed four times in one day): the story
  # window is a pure PASS-THROUGH — every game line paints at arrival in
  # stream order, command echoes paint at dispatch, and NOTHING on the
  # display side holds, groups, reorders, or defers text. This matches
  # Lich, Warlock 3, and Frostbite, and the game's own atomic response
  # chunks. Enforced here so any rewiring fails EVERY tool command
  # immediately, no matter who makes it or why.
  # Spell registry audit (Brachius 2026-09-29: "we need a procedure for adding
  # new spells"): every spell in data/spell-messages.yaml carries the fields
  # the scripts and the configuration check rely on, and a spell the
  # trainers release after training carries the release line the RELEASE
  # send is answered by (its wear_off). Runs with doctor, so a half-filled
  # entry never reaches a package or a hot-drop.
  def audit_spell_registry
    require "yaml"
    path = File.join(@project_root, "data", "spell-messages.yaml")
    abort "spell-registry audit: missing #{path}" unless File.file?(path)
    document = YAML.safe_load(File.read(path, encoding: "bom|utf-8"))
    spells = document.is_a?(Hash) ? document["spells"] : nil
    abort "spell-registry audit: #{path} has no spells: block" unless spells.is_a?(Hash)
    failures = []
    spells.each do |name, entry|
      unless entry.is_a?(Hash)
        failures << "#{name}: not a mapping"
        next
      end
      # A metaspell modifies another spell and is never prepared or cast by
      # a script: it may lack a trained skill and an abbreviation.
      required = entry["metaspell"] == true ? %w[guild] : %w[guild skill abbrev]
      required.each do |field|
        value = entry[field]
        failures << "#{name}: missing #{field}" if value.nil? || value.to_s.strip.empty?
      end
      if entry["release_after_training"] == true
        wear_off = entry["wear_off"]
        wear_off = [wear_off] unless wear_off.is_a?(Array)
        if wear_off.compact.map(&:to_s).all?(&:empty?)
          failures << "#{name}: release_after_training without a wear_off line " \
                      "(the RELEASE send is answered by it)"
        end
      end
      success = entry["success"]
      success = [success] unless success.is_a?(Array)
      if entry["release_after_training"] == true && success.compact.empty?
        failures << "#{name}: release_after_training without a success line"
      end
    end
    unless failures.empty?
      abort "spell-registry audit failed (#{failures.size}):\n  " + failures.join("\n  ")
    end
    puts "spell-registry-audit|spells=#{spells.size}|ok"
  end

  def audit_display_contract
    session = File.join(@source_root, "gui", "session.cpp")
    content = File.file?(session) ? File.read(session, encoding: "UTF-8") : ""
    failures = []
    failures << "#{session}: missing file" if content.empty?
    unless content.include?("PASS-THROUGH by design")
      failures << "#{session}: dispatchGameText no longer declares the " \
                  "pass-through contract marker"
    end
    if content =~ /responsePresentation_\.(accept|begin|finish|deferEcho)/
      failures << "#{session}: display routing through the retired " \
                  "presentation queue has been reintroduced"
    end
    unless failures.empty?
      abort "Story-window display contract violated: #{failures.join("; ")}. " \
            "The story window MUST stay a pure pass-through (lines paint at " \
            "arrival in stream order, echoes at dispatch). See graydr.md " \
            "'SUPERSEDED 2026-08-26' and gui/responsepresentationqueue.h."
    end
    puts "display-contract|story=pass-through|ok"
  end

  def build_targets(targets)
    started_at = Process.clock_gettime(Process::CLOCK_MONOTONIC)
    worker_count = [target_build_jobs, targets.length].min
    if worker_count <= 1
      targets.each { |target| build_target(target) }
      elapsed_ms = ((Process.clock_gettime(Process::CLOCK_MONOTONIC) - started_at) * 1000).round
      puts "builds|targets=#{targets.length}|target_jobs=#{worker_count}|make_jobs=#{@options[:jobs]}|elapsed_ms=#{elapsed_ms}|failed=0"
      return
    end

    queue = Queue.new
    targets.each { |target| queue << target }
    failure = nil
    failure_mutex = Mutex.new
    workers = Array.new(worker_count) do
      Thread.new do
        loop do
          break if failure_mutex.synchronize { !failure.nil? }
          begin
            target = queue.pop(true)
          rescue ThreadError
            break
          end
          break if failure_mutex.synchronize { !failure.nil? }

          begin
            build_target(target)
          rescue SystemExit, StandardError => error
            failure_mutex.synchronize { failure ||= [target, error] }
          end
        end
      end
    end
    workers.each(&:join)

    elapsed_ms = ((Process.clock_gettime(Process::CLOCK_MONOTONIC) - started_at) * 1000).round
    if failure
      target, error = failure
      warn "builds|targets=#{targets.length}|target_jobs=#{worker_count}|make_jobs=#{@options[:jobs]}|elapsed_ms=#{elapsed_ms}|failed=#{target}"
      raise error
    end
    puts "builds|targets=#{targets.length}|target_jobs=#{worker_count}|make_jobs=#{@options[:jobs]}|elapsed_ms=#{elapsed_ms}|failed=0"
  end

  def target_build_jobs
    count = Integer(@options.fetch(:target_jobs, 2))
    abort "target-jobs must be between 1 and 8" unless count.between?(1, 8)
    count
  rescue ArgumentError, TypeError
    abort "target-jobs must be an integer between 1 and 8"
  end

  def build_target(target)
    directory = target_directory(target)
    FileUtils.mkdir_p(directory)
    project = target_project(target)
    qmake_log = File.join(directory, "qmake.log")
    make_log = File.join(directory, "make.log")

    run_logged("#{target}:qmake", qmake_log, runtime_environment, qmake, project,
               "-spec", "win32-g++", *qmake_configuration_arguments,
               *pcre2_qmake_arguments, *ryml_qmake_arguments, chdir: directory)
    validate_generated_target_path(directory, target_executable_name(target))
    run_logged("#{target}:make", make_log, runtime_environment, make, "-j#{@options[:jobs]}", chdir: directory)
    puts "built|#{target}|#{directory}"
  end

  def qmake_configuration_arguments
    [
      "CONFIG-=debug_and_release",
      "CONFIG-=debug_and_release_target",
      "CONFIG+=release"
    ]
  end

  def target_executable_name(target)
    return "GrayDR.exe" if target == "gui"
    return "EngineHost.exe" if target == "engine-host-app"
    return "EngineCtl.exe" if target == "engine-control-app"
    return "AccountBoard.exe" if target == "account-board-app"
    return "DataEditor.exe" if target == "data-editor-app"
    return "EngineDevLab.exe" if target == "engine-devlab-app"
    return "EngineGameDataPackBuilder.exe" if target == "engine-game-data-pack-builder-app"
    return "EngineMapPackBuilder.exe" if target == "engine-map-pack-builder-app"
    return "testxml.exe" if target == "engine-xml"

    "#{target}.exe"
  end

  def validate_generated_target_path(directory, executable_name)
    makefile = File.join(directory, "Makefile")
    abort "qmake did not create #{makefile}" unless File.file?(makefile)

    line = File.readlines(makefile, encoding: "UTF-8").find do |entry|
      entry.match?(/^DESTDIR_TARGET\s*=/)
    end
    abort "qmake output has no DESTDIR_TARGET: #{makefile}" if line.nil?

    destination = line.split("=", 2).last.to_s.strip
    abort "qmake output has an unresolved DESTDIR_TARGET: #{destination}" if destination.empty? || destination.include?("$")
    resolved = File.expand_path(destination.tr("\\", File::SEPARATOR), directory)
    root = File.expand_path(directory)
    root_prefix = "#{root}#{File::SEPARATOR}".downcase
    unless resolved.downcase.start_with?(root_prefix) &&
           File.basename(resolved).casecmp?(executable_name)
      abort "qmake target escaped its build directory: expected #{executable_name} under #{root}, got #{resolved}"
    end
    resolved
  end

  def pcre2_project
    File.join(@source_root, "dependencies", "pcre2-16", "pcre2-16.pro")
  end

  def pcre2_build_root
    File.join(@build_root, "dependencies", "pcre2-#{PCRE2_VERSION}")
  end

  def pcre2_generated_root
    File.join(pcre2_build_root, "generated")
  end

  def pcre2_library
    File.join(pcre2_build_root, "lib", "libpcre2-16.a")
  end

  def pcre2_qmake_arguments
    [
      "GRAYDR_PCRE2_INCLUDE=#{File.join(pcre2_generated_root).tr("\\", "/")}",
      "GRAYDR_PCRE2_LIBRARY=#{pcre2_library.tr("\\", "/")}"
    ]
  end

  def ensure_pcre2_dependency
    generated = pcre2_generated_root
    FileUtils.mkdir_p(generated)
    generic_config = File.read(
      File.join(@pcre2_source_root, "src", "config.h.generic"), encoding: "UTF-8"
    )
    write_if_changed(File.join(generated, "config.h"), pcre2_config_content(generic_config))
    copy_if_changed(File.join(@pcre2_source_root, "src", "pcre2.h.generic"),
                    File.join(generated, "pcre2.h"))
    copy_if_changed(File.join(@pcre2_source_root, "src", "pcre2_chartables.c.dist"),
                    File.join(generated, "pcre2_chartables.c"))

    FileUtils.mkdir_p(pcre2_build_root)
    stamp = File.join(pcre2_build_root, "dependency.sha256")
    fingerprint = pcre2_dependency_fingerprint
    if File.file?(pcre2_library) && File.file?(stamp) && File.read(stamp).strip == fingerprint
      puts "pcre2|version=#{PCRE2_VERSION}|width=16|jit=disabled|cached=1|library=#{pcre2_library}"
      return
    end

    source_argument = "PCRE2_SOURCE_ROOT=#{@pcre2_source_root.tr("\\", "/")}"
    generated_argument = "PCRE2_GENERATED_ROOT=#{generated.tr("\\", "/")}"
    run_logged("pcre2:qmake", File.join(pcre2_build_root, "qmake.log"),
               runtime_environment, qmake, pcre2_project, "-spec", "win32-g++",
               source_argument, generated_argument, chdir: pcre2_build_root)
    run_logged("pcre2:make", File.join(pcre2_build_root, "make.log"),
               runtime_environment, make, "-j#{@options[:jobs]}", chdir: pcre2_build_root)
    abort "PCRE2 static library was not created: #{pcre2_library}" unless File.file?(pcre2_library)
    write_if_changed(stamp, "#{fingerprint}\n")

    puts "pcre2|version=#{PCRE2_VERSION}|width=16|jit=disabled|cached=0|library=#{pcre2_library}"
  end

  def pcre2_dependency_fingerprint
    files = [pcre2_project] +
            Dir.glob(File.join(@pcre2_source_root, "src", "*.{c,h,generic,dist}")) +
            Dir.glob(File.join(pcre2_generated_root, "*"))
    digest = Digest::SHA256.new
    digest << "pcre2=#{PCRE2_VERSION}\narchive=#{PCRE2_ARCHIVE_SHA256}\n"
    files.sort.each do |path|
      next unless File.file?(path)

      digest << path.tr("\\", "/") << "\0" << File.binread(path) << "\0"
    end
    digest.hexdigest.upcase
  end

  def pcre2_config_content(generic)
    defines = %w[
      HAVE_ASSERT_H
      HAVE_INTTYPES_H
      HAVE_LIMITS_H
      HAVE_STDINT_H
      HAVE_STDIO_H
      HAVE_STDLIB_H
      HAVE_STRING_H
      HAVE_SYS_STAT_H
      HAVE_SYS_TYPES_H
      HAVE_WCHAR_H
      HAVE_WINDOWS_H
      SUPPORT_PCRE2_16
      SUPPORT_UNICODE
    ]
    defines.reduce(generic.dup) do |content, name|
      marker = "/* #undef #{name} */"
      abort "PCRE2 config marker missing: #{marker}" unless content.include?(marker)
      content.sub(marker, "#define #{name} 1")
    end
  end

  def ryml_project
    File.join(@source_root, "dependencies", "rapidyaml", "rapidyaml.pro")
  end

  def ryml_build_root
    File.join(@build_root, "dependencies", "rapidyaml-#{RYML_VERSION}")
  end

  def ryml_library
    File.join(ryml_build_root, "lib", "librapidyaml.a")
  end

  def ryml_qmake_arguments
    [
      "GRAYDR_RYML_INCLUDE=#{File.join(@ryml_source_root, "src").tr("\\", "/")}",
      "GRAYDR_RYML_C4CORE_INCLUDE=#{File.join(@ryml_source_root, "ext", "c4core.src").tr("\\", "/")}",
      "GRAYDR_RYML_LIBRARY=#{ryml_library.tr("\\", "/")}"
    ]
  end

  def ensure_ryml_dependency
    FileUtils.mkdir_p(ryml_build_root)
    stamp = File.join(ryml_build_root, "dependency.sha256")
    fingerprint = ryml_dependency_fingerprint
    if File.file?(ryml_library) && File.file?(stamp) && File.read(stamp).strip == fingerprint
      puts "rapidyaml|version=#{RYML_VERSION}|revision=#{RYML_SOURCE_REVISION}|cached=1|library=#{ryml_library}"
      return
    end

    source_argument = "RYML_SOURCE_ROOT=#{@ryml_source_root.tr("\\", "/")}"
    run_logged("rapidyaml:qmake", File.join(ryml_build_root, "qmake.log"),
               runtime_environment, qmake, ryml_project, "-spec", "win32-g++",
               *qmake_configuration_arguments, source_argument, chdir: ryml_build_root)
    run_logged("rapidyaml:make", File.join(ryml_build_root, "make.log"),
               runtime_environment, make, "-j#{@options[:jobs]}", chdir: ryml_build_root)
    abort "Rapid YAML static library was not created: #{ryml_library}" unless File.file?(ryml_library)
    write_if_changed(stamp, "#{fingerprint}\n")

    puts "rapidyaml|version=#{RYML_VERSION}|revision=#{RYML_SOURCE_REVISION}|cached=0|library=#{ryml_library}"
  end

  def ryml_dependency_fingerprint
    files = [ryml_project] +
            Dir.glob(File.join(@ryml_source_root, "src", "**", "*.{cpp,h,hpp}")) +
            Dir.glob(File.join(@ryml_source_root, "ext", "c4core.src", "**", "*.{cpp,h,hpp}"))
    digest = Digest::SHA256.new
    digest << "rapidyaml=#{RYML_VERSION}\nrevision=#{RYML_SOURCE_REVISION}\n"
    files.sort.each do |path|
      next unless File.file?(path)

      digest << path.tr("\\", "/") << "\0" << File.binread(path) << "\0"
    end
    digest.hexdigest.upcase
  end

  def write_if_changed(path, content)
    return if File.file?(path) && File.binread(path) == content.b

    File.binwrite(path, content)
  end

  def copy_if_changed(source, destination)
    return if File.file?(destination) && File.binread(destination) == File.binread(source)

    FileUtils.cp(source, destination)
  end

  def selected_test_targets
    target = @options[:target]
    return TEST_TARGETS if target.nil? || target.empty?
    targets = target.split(",").map(&:strip).reject(&:empty?).uniq
    unknown = targets - TEST_TARGETS
    abort "Unknown test target(s) #{unknown.join(", ")}; choose #{TEST_TARGETS.join(", ")}" unless unknown.empty?

    targets
  end

  def run_tests(targets = TEST_TARGETS)
    failures = []
    passed_count = 0
    targets.each do |target|
      directory = target_directory(target)
      executable_name = target_executable_name(target)
      executable = build_artifact(target, executable_name)
      abort "Missing test executable under #{directory}: #{executable_name}" if executable.nil?
      log = File.join(directory, "test-run-qt.log")
      error_log = File.join(directory, "test-run-qt.err.log")
      stdout, stderr, status = Open3.capture3(runtime_environment, executable, "-o", log, chdir: directory)
      File.write(error_log, stderr)
      total = File.exist?(log) ? File.readlines(log).grep(/Totals:/).last.to_s.strip : "no totals"
      puts "test|#{target}|exit=#{status.exitstatus}|#{total}"
      failures << target unless status.success? && total !~ /\s[1-9][0-9]* failed/
      passed_count += total[/Totals:\s+(\d+) passed/, 1].to_i
      warn stdout unless stdout.empty? || File.exist?(log)
    end
    abort "Offline test failures: #{failures.join(", ")}" unless failures.empty?
    @last_test_pass_count = passed_count if targets == TEST_TARGETS
    puts "tests|targets=#{targets.length}|passed=#{passed_count}|failed=0"
  end

  def devlab_executable
    build_artifact("engine-devlab-app", "EngineDevLab.exe")
  end

  def game_data_pack_builder_executable
    build_artifact("engine-game-data-pack-builder-app", "EngineGameDataPackBuilder.exe")
  end

  def game_data_sqlite_test_executable
    build_artifact("engine-game-data-sqlite",
                   target_executable_name("engine-game-data-sqlite"))
  end

  def game_data_cache_test_executable
    build_artifact("engine-game-data-cache",
                   target_executable_name("engine-game-data-cache"))
  end

  def game_data_lua_test_executable
    build_artifact("engine-game-data-lua",
                   target_executable_name("engine-game-data-lua"))
  end

  def game_data_runtime_test_executable
    build_artifact("engine-game-data-runtime",
                   target_executable_name("engine-game-data-runtime"))
  end

  def run_game_data_pack_smoke
    executable = game_data_pack_builder_executable
    abort "Missing EngineGameDataPackBuilder.exe" if executable.nil?
    data_root = @options[:data_root] || File.join(default_scripts_root, "data")
    source = File.join(data_root, "base-spells.yaml")
    abort "Missing spell-pack source: #{source}" unless File.file?(source)
    recipes = File.join(data_root, "base-recipes.yaml")
    abort "Missing recipe-pack source: #{recipes}" unless File.file?(recipes)
    outputs = %w[spell-pack-smoke-a.sqlite3 spell-pack-smoke-b.sqlite3].map do |name|
      File.join(build_tree, name)
    end
    results = outputs.map do |output|
      stdout, stderr, status = Open3.capture3(
        runtime_environment, executable,
        "--source", source, "--recipes", recipes, "--output", output,
        chdir: File.dirname(executable)
      )
      abort "Spell-pack build failed: #{stderr.strip} #{stdout.strip}" unless status.success?
      JSON.parse(stdout)
    end
    unless results.all? { |result| result["status"] == "ok" && result["spell_count"] == 379 &&
                                   result["recipe_count"] == 1248 }
      abort "Spell-pack build returned unexpected evidence: #{results.inspect}"
    end
    unless results.map { |result| result["pack_sha256"] }.uniq.length == 1
      abort "Spell-pack build is not deterministic for the current source"
    end
    stdout, stderr, status = Open3.capture3(
      runtime_environment, executable, "--validate", outputs.first,
      chdir: File.dirname(executable)
    )
    abort "Spell-pack immutable validation failed: #{stderr.strip} #{stdout.strip}" unless status.success?
    validation = JSON.parse(stdout)
    unless validation["status"] == "ok" &&
           validation["pack_sha256"] == results.first["pack_sha256"] &&
           validation["source_sha256"] == results.first["source_sha256"]
      abort "Spell-pack validation evidence is inconsistent: #{validation.inspect}"
    end

    adapter = game_data_sqlite_test_executable
    abort "Missing engine-game-data-sqlite test executable" if adapter.nil?
    adapter_log = File.join(build_tree, "game-data-pack-smoke-adapter.log")
    adapter_environment = runtime_environment.merge(
      "GRAYDR_GAME_DATA_PACK" => outputs.first,
      "GRAYDR_GAME_DATA_EXPECTED_SPELLS" => validation.fetch("spell_count").to_s,
      "GRAYDR_GAME_DATA_EXPECTED_SOURCE_SHA256" => validation.fetch("source_sha256")
    )
    _adapter_stdout, adapter_stderr, adapter_status = Open3.capture3(
      adapter_environment, adapter, "-o", adapter_log,
      chdir: File.dirname(adapter)
    )
    adapter_totals = File.file?(adapter_log) ?
      File.readlines(adapter_log).grep(/Totals:/).last.to_s.strip : "no totals"
    unless adapter_status.success? && adapter_totals !~ /\s[1-9][0-9]* failed/
      abort "Real spell-pack adapter validation failed: #{adapter_stderr.strip} #{adapter_totals}"
    end

    cache = game_data_cache_test_executable
    abort "Missing engine-game-data-cache test executable" if cache.nil?
    cache_log = File.join(build_tree, "game-data-pack-smoke-cache.log")
    _cache_stdout, cache_stderr, cache_status = Open3.capture3(
      adapter_environment, cache, "-o", cache_log,
      chdir: File.dirname(cache)
    )
    cache_lines = File.file?(cache_log) ? File.readlines(cache_log) : []
    cache_totals = cache_lines.grep(/Totals:/).last.to_s.strip
    cache_evidence_line = cache_lines.find do |line|
      line.include?("game-data-cache-evidence|")
    end
    unless cache_status.success? && cache_totals !~ /\s[1-9][0-9]* failed/ &&
           cache_evidence_line
      abort "Real spell-pack cache validation failed: #{cache_stderr.strip} #{cache_totals}"
    end
    cache_evidence = cache_evidence_line[
      cache_evidence_line.index("game-data-cache-evidence|")..
    ].strip
    runtime_root = File.join(build_tree, "game-data-runtime-smoke")
    runtime_artifact = File.join(runtime_root, GAME_DATA_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(runtime_artifact))
    FileUtils.cp(outputs.first, runtime_artifact)
    runtime = game_data_runtime_test_executable
    abort "Missing engine-game-data-runtime test executable" if runtime.nil?
    runtime_log = File.join(build_tree, "game-data-pack-smoke-runtime.log")
    runtime_environment = adapter_environment.merge(
      "GRAYDR_GAME_DATA_PACKAGE_ROOT" => runtime_root
    )
    _runtime_stdout, runtime_stderr, runtime_status = Open3.capture3(
      runtime_environment, runtime, "-o", runtime_log,
      chdir: File.dirname(runtime)
    )
    runtime_totals = File.file?(runtime_log) ?
      File.readlines(runtime_log).grep(/Totals:/).last.to_s.strip : "no totals"
    unless runtime_status.success? && runtime_totals !~ /\s[1-9][0-9]* failed/
      abort "Real packaged game-data runtime validation failed: #{runtime_stderr.strip} #{runtime_totals}"
    end
    lua = game_data_lua_test_executable
    abort "Missing engine-game-data-lua test executable" if lua.nil?
    lua_log = File.join(build_tree, "game-data-pack-smoke-lua.log")
    _lua_stdout, lua_stderr, lua_status = Open3.capture3(
      runtime_environment, lua, "-o", lua_log,
      chdir: File.dirname(lua)
    )
    lua_lines = File.file?(lua_log) ? File.readlines(lua_log) : []
    lua_totals = lua_lines.grep(/Totals:/).last.to_s.strip
    lua_evidence = lua_lines.select { |line| line.include?("game-data-lua-") }
                            .map { |line| line[line.index("game-data-lua-")..].strip }
    unless lua_status.success? && lua_totals !~ /\s[1-9][0-9]* failed/ &&
           lua_evidence.length >= 2
      abort "Real Lua game-data validation failed: #{lua_stderr.strip} #{lua_totals}"
    end
    puts cache_evidence
    puts lua_evidence
    puts "game-data-pack-smoke|spells=#{validation.fetch("spell_count")}|source_sha256=#{validation.fetch("source_sha256")}|pack_sha256=#{validation.fetch("pack_sha256")}|deterministic=ok|immutable=ok|runtime_adapter=ok|shared_cache=ok|runtime_composition=ok|lua_api=ok"
  end

  def map_pack_builder_executable
    build_artifact("engine-map-pack-builder-app", "EngineMapPackBuilder.exe")
  end

  # Native per-route crossing data (live-verified edge actions replacing
  # quarantined lich-script waytos). Applied whenever the data file exists.
  # When the wayto converter's machine-generated file is present too, the
  # two are merged into a build-tree temp: HAND entries win on (from,to)
  # conflicts, and generated entries carry "optional": true so a stale
  # one is skipped by the builder rather than aborting the build.
  def map_pack_override_arguments
    hand = File.join(@project_root, "data", "travel-edge-overrides.json")
    issues = File.join(@project_root, "data",
                       "travel-edge-overrides-issues.json")
    auto = File.join(@project_root, "data", "travel-edge-overrides-auto.json")
    events = File.join(@project_root, "data", "event-rooms.json")
    sources = [hand, issues, auto].select { |path| File.file?(path) }
    return [] if sources.empty? && !File.file?(events)
    return ["--overrides", hand] if sources == [hand] && !File.file?(events)

    require "json"
    merged = { "edges" => [] }
    seen = {}
    # Priority: hand fixes > live-capture benches > machine conversions.
    sources.each_with_index do |path, index|
      (JSON.parse(File.read(path))["edges"] || []).each do |edge|
        next if seen[[edge["from"], edge["to"]]]
        seen[[edge["from"], edge["to"]]] = true
        edge["optional"] = true unless index.zero?
        merged["edges"] << edge
      end
    end
    # Room tags from the hand file (the Data Editor's dark marks,
    # 2026-10-10) ride along: the builder reads the document's "rooms".
    if File.file?(hand)
      hand_rooms = JSON.parse(File.read(hand))["rooms"]
      merged["rooms"] = hand_rooms if hand_rooms.is_a?(Array) && !hand_rooms.empty?
    end
    # Learned-map supplement (rooms/edges recorded from live play):
    # embedded in the same document; the builder applies it last, at
    # the lowest priority.
    supplement = File.join(@project_root, "data",
                           "travel-map-supplement.json")
    if File.file?(supplement)
      supplement_doc = JSON.parse(File.read(supplement))
      merged["supplement"] = {
        "rooms" => supplement_doc["rooms"] || [],
        "edges" => supplement_doc["edges"] || []
      }
    end
    # Event rooms with our own names (h1.. = Hollow Eve; `event-rooms`).
    merged["event_rooms"] = JSON.parse(File.read(events, encoding: "UTF-8")) if File.file?(events)
    FileUtils.mkdir_p(build_tree)
    merged_path = File.join(build_tree, "travel-edge-overrides-merged.json")
    File.write(merged_path, JSON.pretty_generate(merged))
    ["--overrides", merged_path]
  end

  # Offline uid <-> Lich map number table for scripts/lichroom.lua
  # (user 2026-09-16: ".lichroom <uid>" answers with the Lich number).
  # The runtime map dropped Lich's array index on purpose and GrayDR
  # never opens a Lich file, so this is a one-shot conversion of the
  # newest map corpus into a plain Lua table the script reads on demand.
  # A uid shared by several Lich rooms maps to a list.
  LICH_ROOMS_RELATIVE_PATH = File.join("deploy", "common", "scripts", "data", "lich-rooms.lua").freeze

  def build_lich_rooms(source = nil, output = nil)
    if source.nil?
      map_root = @options[:map_root] || default_map_root
      abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)
      source = File.file?(map_root) ? map_root :
        Dir.glob(File.join(map_root, "map-*.json")).sort.last
      abort "No map-*.json source found under #{map_root}" if source.nil?
    end
    rooms = JSON.parse(File.read(source, encoding: "UTF-8"))
    abort "Map source is not a room array: #{source}" unless rooms.is_a?(Array)
    by_uid = Hash.new { |hash, key| hash[key] = [] }
    rooms.each do |room|
      next unless room.is_a?(Hash) && room["id"].is_a?(Integer)
      Array(room["uid"]).each do |uid|
        number = uid.is_a?(Integer) ? uid : (uid.to_s =~ /\A\d+\z/ ? uid.to_i : nil)
        next if number.nil? || number <= 0  # uid 0 = "no uid recorded", not a room
        by_uid[number] << room["id"] unless by_uid[number].include?(room["id"])
      end
    end
    output ||= File.join(@source_root, LICH_ROOMS_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(output))
    lines = [
      "-- GENERATED by `engine_lab_tool.rb lich-rooms` from #{File.basename(source)}:",
      "-- #{by_uid.length} GrayDR room uids -> Lich map numbers (a list when shared).",
      "-- Read on demand by scripts/lichroom.lua, never at startup. Rebuild, don't edit.",
      "return {"
    ]
    by_uid.keys.sort.each do |uid|
      ids = by_uid[uid].sort
      value = ids.length == 1 ? ids.first.to_s : "{ #{ids.join(', ')} }"
      lines << "  [#{uid}] = #{value},"
    end
    lines << "}"
    File.write(output, lines.join("\n") + "\n", encoding: "UTF-8")
    puts "lich-rooms|source=#{File.basename(source)}|uids=#{by_uid.length}|output=#{output}"
    output
  end

  # Event rooms the game sends with no number ("(**)", Brachius 2026-11-01):
  # each gets OUR stable name, a letter per event plus a running number
  # (h1, h2... = Hollow Eve, Andreshlew), kept in data/event-rooms.json
  # with only the facts that identify it (title, descriptions). The map
  # builder turns a name into a fixed room key, and GrayDR recognizes the
  # room by title + description when the game sends no number. Names
  # already in the file are KEPT (matched by title + description); only
  # new rooms get the next number, so a name never changes. A room with a
  # real game number keeps that number and gets no name. Fails if a room
  # would be ambiguous (shares title + description with another room).
  EVENT_ROOM_SETS = [
    { "letter" => "h", "event" => "Hollow Eve (Andreshlew)",
      "image" => /\AAndreshlew, Hollows Eve/, "title" => /\AAndreshlew,/ }
  ].freeze

  def event_room_text(value)
    value.to_s.sub(/\A\[+/, "").sub(/\]+\s*(\([^)]*\))?\s*\z/, "").gsub(/\s+/, " ").strip
  end

  # A room is known by its title + the FIRST sentence of its description,
  # the same rule as eventRoomIdentity in engine/travelgraph.cpp: the game
  # rewrites later sentences now and then (East Dock, 2026-11-01).
  def event_room_first_sentence(value)
    text = event_room_text(value)
    text[/\A.*?[.!?](?=\s|\z)/] || text
  end

  def build_event_rooms(source = nil, output = nil)
    require "json"
    if source.nil?
      map_root = @options[:map_root] || default_map_root
      abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)
      source = File.file?(map_root) ? map_root :
        Dir.glob(File.join(map_root, "map-*.json")).sort.last
      abort "No map-*.json source found under #{map_root}" if source.nil?
    end
    output ||= File.join(@project_root, "data", "event-rooms.json")
    rooms = JSON.parse(File.read(source, encoding: "UTF-8"))
    abort "Map source is not a room array: #{source}" unless rooms.is_a?(Array)
    numbered = ->(room) { Array(room["uid"]).any? { |uid| uid.to_s =~ /\A\d+\z/ && uid.to_i > 0 } }
    identity = lambda do |room|
      title = event_room_text(Array(room["title"]).first)
      Array(room["description"]).map { |d| "#{title}\n#{event_room_first_sentence(d)}" }.uniq
    end
    # Every identity in the whole map, to prove each event room is unique.
    owners = Hash.new { |hash, key| hash[key] = [] }
    rooms.each_with_index do |room, index|
      identity.call(room).each { |key| owners[key] << index unless owners[key].include?(index) }
    end
    existing = File.file?(output) ? JSON.parse(File.read(output, encoding: "UTF-8")) : {}
    sets = []
    EVENT_ROOM_SETS.each do |spec|
      letter = spec["letter"]
      old_set = Array(existing["events"]).find { |set| set["letter"] == letter } || {}
      old_rooms = Array(old_set["rooms"])
      by_identity = {}
      old_rooms.each do |old|
        Array(old["descriptions"]).each do |d|
          by_identity["#{event_room_text(old['title'])}\n#{event_room_first_sentence(d)}"] = old["name"]
        end
      end
      next_number = old_rooms.map { |old| old["name"].to_s.delete_prefix(letter).to_i }.max.to_i
      picked = rooms.each_index.select do |index|
        room = rooms[index]
        next false if numbered.call(room)
        room["image"].to_s =~ spec["image"] || event_room_text(Array(room["title"]).first) =~ spec["title"]
      end
      # A room that looks exactly like another one anywhere in the map (a
      # merchant's shop that tours every festival) gets no name: standing
      # in it stays "unknown" rather than guessing which copy it is.
      skipped = []
      picked.reject! do |index|
        clash = identity.call(rooms[index]).any? { |key| (owners[key] - [index]).any? }
        skipped << event_room_text(Array(rooms[index]["title"]).first) if clash
        clash
      end
      skipped.uniq.each { |title| puts "event-rooms|#{letter}|unnamed (looks like another room)|#{title}" }
      # Stable order for NEW names: picture position, then title.
      picked.sort_by! do |index|
        box = Array(rooms[index]["image_coords"])
        [box[1] || 1 << 30, box[0] || 1 << 30, event_room_text(Array(rooms[index]["title"]).first)]
      end
      out_rooms = []
      kept = 0
      picked.each do |index|
        room = rooms[index]
        name = identity.call(room).map { |key| by_identity[key] }.compact.first
        if name
          kept += 1
        else
          next_number += 1
          name = "#{letter}#{next_number}"
        end
        title = event_room_text(Array(room["title"]).first)
        descriptions = Array(room["description"]).map { |d| event_room_text(d) }.uniq
        # A wording added to the file by hand (the game's night text, Brachius
        # 2026-11-15) is kept: the map source lacks it, and dropping it
        # would make the room unknown again.
        firsts = descriptions.map { |d| event_room_first_sentence(d) }
        old_rooms.select { |old| old["name"] == name }.each do |old|
          Array(old["descriptions"]).each do |d|
            first = event_room_first_sentence(d)
            next if firsts.include?(first)
            firsts << first
            descriptions << event_room_text(d)
          end
        end
        out_rooms << { "name" => name, "title" => title, "descriptions" => descriptions }
      end
      # A named room that is no longer in the map, or no longer safe to
      # recognize, stops the rebuild: keeping it would let the map name a
      # look-alike room wrongly; dropping it silently would lose a name.
      out_names = out_rooms.map { |room| room["name"] }
      lost = old_rooms.reject { |old| out_names.include?(old["name"]) }
      unless lost.empty?
        abort "event-rooms: #{letter}: named rooms no longer found or no longer unique: " +
              lost.map { |old| "#{old['name']} #{old['title']}" }.join("; ")
      end
      out_rooms.sort_by! { |room| room["name"].delete_prefix(letter).to_i }
      sets << { "letter" => letter, "event" => spec["event"], "rooms" => out_rooms }
      puts "event-rooms|letter=#{letter}|rooms=#{out_rooms.size}|kept=#{kept}|new=#{picked.size - kept}"
    end
    document = {
      "about" => "Event rooms the game sends with no number. GENERATED by `engine_lab_tool.rb event-rooms`; " \
                 "names never change (existing names are kept on a rebuild). Rooms are recognized by title + description.",
      "events" => sets
    }
    File.write(output, JSON.pretty_generate(document) + "\n", encoding: "UTF-8")
    puts "event-rooms|source=#{File.basename(source)}|output=#{output}"
    output
  end

  # Offline smoke for the ENGINE_TRAVEL.md slice-2 real-map pack converter.
  # Builds twice from the real corpus, requires matching pack hashes,
  # validates one immutably. There is no runtime consumer yet (that is item
  # 3 in ENGINE_TRAVEL.md), so unlike game-data-pack-smoke this does not
  # exercise a downstream adapter/cache/Lua path.
  def run_map_pack_smoke
    executable = map_pack_builder_executable
    abort "Missing EngineMapPackBuilder.exe" if executable.nil?
    map_root = @options[:map_root] || default_map_root
    abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)
    source = File.file?(map_root) ? map_root :
      Dir.glob(File.join(map_root, "map-*.json")).sort.last
    abort "No map-*.json source found under #{map_root}" if source.nil?

    outputs = %w[map-pack-smoke-a.sqlite3 map-pack-smoke-b.sqlite3].map do |name|
      File.join(build_tree, name)
    end
    results = outputs.map do |output|
      stdout, stderr, status = Open3.capture3(
        runtime_environment, executable,
        "--source", source, "--output", output,
        *map_pack_override_arguments,
        chdir: File.dirname(executable)
      )
      abort "Map-pack build failed: #{stderr.strip} #{stdout.strip}" unless status.success?
      JSON.parse(stdout)
    end
    unless results.all? { |result| result["status"] == "ok" }
      abort "Map-pack build returned unexpected evidence: #{results.inspect}"
    end
    unless results.map { |result| result["pack_sha256"] }.uniq.length == 1
      abort "Map-pack build is not deterministic for the current source"
    end
    stdout, stderr, status = Open3.capture3(
      runtime_environment, executable, "--validate", outputs.first,
      chdir: File.dirname(executable)
    )
    abort "Map-pack immutable validation failed: #{stderr.strip} #{stdout.strip}" unless status.success?
    validation = JSON.parse(stdout)
    unless validation["status"] == "ok" &&
           validation["pack_sha256"] == results.first["pack_sha256"] &&
           validation["source_sha256"] == results.first["source_sha256"]
      abort "Map-pack validation evidence is inconsistent: #{validation.inspect}"
    end
    favor_audit = File.join(@source_root, "dev", "shard_favor_route_audit.rb")
    crossings = File.join(@project_root, "data", "travel-crossings.yaml")
    audit_stdout, audit_stderr, audit_status = Open3.capture3(
      RbConfig.ruby, favor_audit, "--pack", outputs.first,
      "--crossings", crossings, chdir: File.dirname(favor_audit)
    )
    unless audit_status.success?
      abort "Shard Favor route audit failed: #{audit_stderr.strip} #{audit_stdout.strip}"
    end
    favor_evidence = JSON.parse(audit_stdout)
    puts "shard-favor-route-audit|status=#{favor_evidence.fetch("status")}|obligations=#{favor_evidence.fetch("obligations")}|origins=#{favor_evidence.fetch("origins")}|altars=#{favor_evidence.fetch("altars")}|theurgist_search_rooms=#{favor_evidence.fetch("theurgist_search_rooms")}"
    puts "map-pack-smoke|rooms=#{validation.fetch("room_count")}|edges=#{validation.fetch("edge_count")}|synthetic_keys=#{results.first["synthetic_key_count"]}|excluded_edges=#{results.first["excluded_edge_count"]}|unsupported_actions=#{results.first["unsupported_action_count"]}|override_edges=#{results.first["override_edge_count"]}|dropped_tags=#{results.first["dropped_tag_count"]}|metadata_tags=#{results.first["metadata_tag_count"]}|extra_titles=#{results.first["extra_title_count"]}|descriptions=#{results.first["description_count"]}|source_sha256=#{validation.fetch("source_sha256")}|pack_sha256=#{validation.fetch("pack_sha256")}|deterministic=ok|immutable=ok"
  end

  def travel_runtime_probe_executable
    build_artifact("engine-travel-runtime",
                   target_executable_name("engine-travel-runtime"))
  end

  # Offline real-corpus measurement for ENGINE_TRAVEL.md slice 3: build the
  # real pack, then run the shared-graph load/consumer/format probes against
  # it and retain the evidence lines. Latency and memory numbers are recorded
  # evidence; only sanity ceilings abort. No character or session is touched.
  def run_map_runtime_smoke
    builder = map_pack_builder_executable
    abort "Missing EngineMapPackBuilder.exe" if builder.nil?
    probe = travel_runtime_probe_executable
    abort "Missing engine-travel-runtime probe executable" if probe.nil?
    map_root = @options[:map_root] || default_map_root
    abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)
    source = File.file?(map_root) ? map_root :
      Dir.glob(File.join(map_root, "map-*.json")).sort.last
    abort "No map-*.json source found under #{map_root}" if source.nil?

    pack = File.join(build_tree, "map-runtime-smoke.sqlite3")
    stdout, stderr, status = Open3.capture3(
      runtime_environment, builder,
      "--source", source, "--output", pack,
      *map_pack_override_arguments,
      chdir: File.dirname(builder)
    )
    abort "Map-pack build failed: #{stderr.strip} #{stdout.strip}" unless status.success?
    build_evidence = JSON.parse(stdout)

    report_path = File.join(build_tree, "travel-runtime-report.jsonl")
    evidence_lines = []
    %w[load consumers-1 consumers-6 consumers-64 sqlcompare search].each do |mode|
      stdout, stderr, status = Open3.capture3(
        runtime_environment, probe,
        "--travel-runtime-probe", mode, "--pack", pack,
        chdir: File.dirname(probe)
      )
      lines = stdout.lines.map(&:strip)
                    .select { |entry| entry.start_with?("travel-runtime|") }
      unless status.success? && !lines.empty?
        abort "Travel runtime probe #{mode} failed: #{stderr.strip} #{stdout.strip}"
      end
      evidence_lines.concat(lines)
      lines.each { |line| puts line }
    end

    load_line = evidence_lines.find { |line| line.include?("|case=load|") }
    load_ms = load_line[/\|load_ms=(\d+)/, 1].to_i
    retained = load_line[/\|graph_retained_bytes=(\d+)/, 1].to_i
    abort "Shared travel graph load exceeded 15000 ms sanity ceiling" if load_ms > 15_000
    abort "Shared travel graph retained more than 256 MiB" if retained > 256 * 1024 * 1024

    File.open(report_path, "w") do |file|
      file.puts JSON.generate({ "case" => "pack-build" }.merge(build_evidence))
      evidence_lines.each do |line|
        fields = line.split("|").drop(1).to_h { |entry| entry.split("=", 2) }
        file.puts JSON.generate(fields)
      end
    end
    puts "map-runtime-smoke|rooms=#{build_evidence.fetch("room_count")}|edges=#{build_evidence.fetch("edge_count")}|load_ms=#{load_ms}|graph_retained_bytes=#{retained}|report=#{report_path}"
  end

  def run_devlab
    executable = devlab_executable
    abort "Missing EngineDevLab.exe; build engine-devlab-app first" if executable.nil?
    manifest = File.join(@source_root, "tests", "fixtures", "manifest.json")
    fixture = File.join(@source_root, "tests", "fixtures", "room-flowered-path.xml")
    replay_commands = [
      ["validate-fixtures", "--manifest", manifest],
      ["verify-replays", "--manifest", manifest],
      ["replay", "--fixture", fixture, "--mode", "random", "--chunk-size", "31", "--seed", "20260810"]
    ]
    benchmark_commands = [
      ["memory", "--states", "6"],
      ["match-bench", "--iterations", "100000"]
    ]
    report_path = File.join(build_tree, "devlab-report.jsonl")
    FileUtils.mkdir_p(build_tree)
    File.open(report_path, "w", encoding: "UTF-8") do |report|
      replay_commands.each do |arguments|
        result = run_devlab_command(executable, arguments)
        report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                    "command" => arguments.first,
                                    "result" => result }))
        puts "devlab|#{arguments.first}|#{JSON.generate(result)}"
      end
      workflow = run_capture_workflow_smoke(executable, manifest)
      report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                  "command" => "capture-workflow-smoke",
                                  "result" => workflow }))
      puts "devlab|capture-workflow-smoke|#{JSON.generate(workflow)}"
      benchmark_commands.each do |arguments|
        result = run_devlab_command(executable, arguments)
        report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                    "command" => arguments.first,
                                    "result" => result }))
        puts "devlab|#{arguments.first}|#{JSON.generate(result)}"
      end
      load = run_devlab_load_stress(executable)
      report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                  "command" => "load",
                                  "result" => load }))
      puts "devlab|load|#{JSON.generate(load)}"
    end
    puts "devlab-report|#{report_path}"
  end

  def run_devlab_command(executable, arguments)
    stdout, stderr, status = Open3.capture3(runtime_environment, executable, *arguments,
                                            chdir: File.dirname(executable))
    unless status.success?
      abort "EngineDevLab #{arguments.first} failed: exit=#{status.exitstatus.inspect} " \
            "termsig=#{status.termsig.inspect} stdout=#{stdout.strip.inspect} " \
            "stderr=#{stderr.strip.inspect}"
    end
    JSON.parse(stdout)
  end

  def run_devlab_scale
    executable = devlab_executable
    abort "Missing EngineDevLab.exe; build engine-devlab-app first" if executable.nil?
    report_path = File.join(build_tree, "devlab-scale-report.jsonl")
    FileUtils.mkdir_p(build_tree)
    File.open(report_path, "w", encoding: "UTF-8") do |report|
      memory = run_devlab_command(executable, ["memory", "--states", "64"])
      report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                  "command" => "memory", "result" => memory }))
      puts "devlab-scale|memory|#{JSON.generate(memory)}"

      load = run_devlab_load_stress(executable, 5,
                                    connections: 64, messages: 100)
      report.puts(JSON.generate({ "recorded_utc" => Time.now.utc.iso8601,
                                  "command" => "load", "result" => load }))
      puts "devlab-scale|load|#{JSON.generate(load)}"
    end
    puts "devlab-scale-report|#{report_path}"
    report_path
  end

  def run_devlab_load_stress(executable, launches = 25,
                             connections: 6, messages: 100)
    results = launches.times.map do
      run_devlab_command(executable, ["load", "--connections", connections.to_s,
                                      "--messages", messages.to_s])
    end
    result = results.last.dup
    result["launches"] = launches
    result["minimum_bytes_per_second"] = results.map { |row| row.fetch("bytes_per_second") }.min
    result["maximum_elapsed_ms"] = results.map { |row| row.fetch("elapsed_ms") }.max
    result
  end

  def run_capture_workflow_smoke(executable, source_manifest)
    Dir.mktmpdir("capture-workflow-", build_tree) do |workspace|
      private_capture = File.join(workspace, "private.jsonl")
      plan = File.join(workspace, "review-plan.json")
      sanitized_capture = File.join(workspace, "sanitized.jsonl")
      review = File.join(workspace, "promotion-review.json")
      fixture_directory = File.join(workspace, "fixtures")
      FileUtils.mkdir_p(fixture_directory)
      Dir.children(File.dirname(source_manifest)).each do |entry|
        FileUtils.cp_r(File.join(File.dirname(source_manifest), entry), fixture_directory)
      end
      manifest = File.join(fixture_directory, "manifest.json")

      rows = [
        { "format" => "graydr-capture-v1", "provenance" => "unverified-recorded",
          "sanitized" => false, "description" => "synthetic private CLI smoke" },
        { "offset_ms" => 0, "direction" => "outbound",
          "payload_base64" => ["SESSION-SECRET\r\n"].pack("m0"),
          "contains_authentication_secret" => true, "purpose" => "session-key" },
        { "offset_ms" => 1, "direction" => "inbound",
          "payload_base64" => ["Welcome Alice<prompt>&gt;</prompt>"].pack("m0") }
      ]
      File.write(private_capture, rows.map { |row| JSON.generate(row) }.join("\n") + "\n")
      File.write(plan, JSON.pretty_generate({
        "version" => 1, "reviewed" => true,
        "provenance" => "live-verbatim-sanitized",
        "description" => "reviewed synthetic CLI smoke",
        "redactions" => [{
          "label" => "character", "direction" => "inbound",
          "find_base64" => ["Alice"].pack("m0"),
          "replacement_base64" => ["USERX"].pack("m0"),
          "minimum_matches" => 1, "maximum_matches" => 1
        }],
        "required_absent_base64" => [
          ["Alice"].pack("m0"), ["SESSION-SECRET"].pack("m0")
        ]
      }))
      sanitized = run_devlab_command(executable, [
        "sanitize-capture", "--acknowledge-reviewed-plan",
        "--input", private_capture, "--plan", plan, "--output", sanitized_capture
      ])

      File.write(review, JSON.pretty_generate({
        "version" => 1, "reviewed" => true,
        "fixture_path" => "capture-workflow-smoke.jsonl",
        "description" => "reviewed synthetic CLI promotion smoke",
        "assertions" => [{
          "path" => "prompt_visible", "operation" => "equals", "value" => true
        }]
      }))
      promoted = run_devlab_command(executable, [
        "promote-capture", "--acknowledge-reviewed-promotion",
        "--capture", sanitized_capture, "--review", review, "--manifest", manifest
      ])
      validation = run_devlab_command(executable, ["validate-fixtures", "--manifest", manifest])
      {
        "operation" => "capture-workflow-smoke", "status" => "ok",
        "sanitized_sha256" => sanitized.fetch("sha256"),
        "promoted_sha256" => promoted.fetch("sha256"),
        "validated_fixtures" => validation.fetch("count")
      }
    end
  end

  def run_script_api_audit
    analyzer = File.join(@source_root, "dev", "script_api_census.rb")
    test = File.join(@source_root, "dev", "test_script_api_census.rb")
    scripts_root = @options[:scripts_root] || default_scripts_root
    abort "Missing script API census: #{analyzer}" unless File.file?(analyzer)
    abort "Missing script API census test: #{test}" unless File.file?(test)
    abort "Missing script corpus: #{scripts_root}" unless Dir.exist?(scripts_root)

    stdout, stderr, status = Open3.capture3(RbConfig.ruby, test, chdir: File.dirname(test))
    abort "Script API census tests failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}" unless status.success?

    report = File.join(build_tree, "script-api-census.json")
    FileUtils.mkdir_p(File.dirname(report))
    stdout, stderr, status = Open3.capture3(
      RbConfig.ruby, analyzer, "--output", report, scripts_root,
      chdir: File.dirname(analyzer)
    )
    abort "Script API census failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}" unless status.success?

    data = JSON.parse(File.read(report))
    bput_used = data.dig("command_response_usage", "used", "occurrences").to_i
    bput_ignored = data.dig("command_response_usage", "ignored", "occurrences").to_i
    history_used = data.dig("history_query_usage", "used", "occurrences").to_i
    history_ignored = data.dig("history_query_usage", "ignored", "occurrences").to_i
    history_filtered = data.dig("history_query_usage", "with_filters", "occurrences").to_i
    history_limit_max = data.dig("history_query_usage", "maximum_literal_limit").to_i
    profile_loads = data.dig("configuration_usage", "profile", "calls", "total", "occurrences").to_i
    data_loads = data.dig("configuration_usage", "data", "calls", "total", "occurrences").to_i
    mutable_store_refs = data.fetch("configuration_usage").fetch("stores").values.sum do |store|
      store.fetch("operations").values.sum { |metric| metric.fetch("occurrences") }
    end
    skill_current = data.dig("skills_usage", "categories", "current_state_query", "occurrences").to_i
    skill_mutations = data.dig("skills_usage", "categories", "compatibility_mutation", "occurrences").to_i
    skill_tracking = data.dig("skills_usage", "categories", "session_tracking", "occurrences").to_i
    skill_enumerations = data.dig("skills_usage", "categories", "enumeration", "occurrences").to_i
    travel_execution = data.dig("travel_usage", "categories", "travel_execution", "occurrences").to_i
    travel_planning = data.dig("travel_usage", "categories", "route_planning", "occurrences").to_i
    travel_resolution = data.dig("travel_usage", "categories", "destination_resolution", "occurrences").to_i
    travel_overlap = data.fetch("travel_usage").fetch("excluded_family_overlap").values.sum do |metric|
      metric.fetch("occurrences")
    end
    puts "script-api-audit|files=#{data.dig("files", "total")}|native=#{data.dig("files", "native")}|custom=#{data.dig("files", "custom")}|bput=#{bput_used + bput_ignored}|bput_used=#{bput_used}|bput_ignored=#{bput_ignored}|history=#{history_used + history_ignored}|history_used=#{history_used}|history_ignored=#{history_ignored}|history_filtered=#{history_filtered}|history_limit_max=#{history_limit_max}|flags=#{data.dig("qualified_calls", "flags_add", "occurrences")}|regex=#{data.dig("regex", "literals", "occurrences")}|profile_loads=#{profile_loads}|data_loads=#{data_loads}|mutable_store_refs=#{mutable_store_refs}|skill_current=#{skill_current}|skill_mutations=#{skill_mutations}|skill_tracking=#{skill_tracking}|skill_enumerations=#{skill_enumerations}|travel_execution=#{travel_execution}|travel_planning=#{travel_planning}|travel_resolution=#{travel_resolution}|travel_overlap_excluded=#{travel_overlap}|report=#{report}"
  end

  def run_configuration_corpus_audit
    analyzer = File.join(@source_root, "dev", "configuration_corpus.rb")
    test = File.join(@source_root, "dev", "test_configuration_corpus.rb")
    profiles_root = @options[:profiles_root] || File.join(default_scripts_root, "profiles")
    data_root = @options[:data_root] || File.join(default_scripts_root, "data")
    abort "Missing configuration corpus analyzer: #{analyzer}" unless File.file?(analyzer)
    abort "Missing configuration corpus test: #{test}" unless File.file?(test)
    abort "Missing profile corpus: #{profiles_root}" unless Dir.exist?(profiles_root)
    abort "Missing data corpus: #{data_root}" unless Dir.exist?(data_root)

    stdout, stderr, status = Open3.capture3(RbConfig.ruby, test, chdir: File.dirname(test))
    abort "Configuration corpus tests failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}" unless status.success?

    report = File.join(build_tree, "configuration-corpus.json")
    FileUtils.mkdir_p(File.dirname(report))
    stdout, stderr, status = Open3.capture3(
      RbConfig.ruby, analyzer,
      "--profiles", profiles_root, "--data", data_root, "--output", report,
      chdir: File.dirname(analyzer)
    )
    abort "Configuration corpus analyzer did not write #{report}: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}" unless File.file?(report)

    data = JSON.parse(File.read(report))
    issue_count = data.fetch("issue_totals").values.sum
    truncated_count = data.fetch("issues_truncated").values.sum
    puts "configuration-corpus-audit|status=#{data.fetch("status")}|profiles=#{data.dig("profiles", "file_count")}|profile_bytes=#{data.dig("profiles", "total_bytes")}|profile_max_nodes=#{data.dig("profiles", "maximum_nodes")}|data=#{data.dig("data", "file_count")}|data_bytes=#{data.dig("data", "total_bytes")}|data_max_nodes=#{data.dig("data", "maximum_nodes")}|include_depth=#{data.dig("include_graph", "maximum_depth")}|issues=#{issue_count}|issues_truncated=#{truncated_count}|report=#{report}"
    abort "Configuration corpus audit failed closed with #{issue_count} issue(s); see #{report}" unless status.success? && data.fetch("status") == "ok"
  end

  def run_map_corpus_audit
    analyzer = File.join(@source_root, "dev", "map_corpus.rb")
    test = File.join(@source_root, "dev", "test_map_corpus.rb")
    map_root = @options[:map_root] || default_map_root
    abort "Missing map corpus analyzer: #{analyzer}" unless File.file?(analyzer)
    abort "Missing map corpus test: #{test}" unless File.file?(test)
    abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)

    stdout, stderr, status = Open3.capture3(RbConfig.ruby, test,
                                             chdir: File.dirname(test))
    unless status.success?
      abort "Map corpus tests failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}"
    end

    report = File.join(build_tree, "map-corpus.json")
    FileUtils.mkdir_p(File.dirname(report))
    stdout, stderr, status = Open3.capture3(
      RbConfig.ruby, analyzer, "--output", report, map_root,
      chdir: File.dirname(analyzer)
    )
    unless status.success? && File.file?(report)
      abort "Map corpus audit failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}"
    end

    data = JSON.parse(File.read(report))
    puts "map-corpus-audit|status=#{data.fetch("status")}|source=#{data.dig("source", "basename")}|bytes=#{data.dig("source", "bytes")}|rooms=#{data.dig("rooms", "count")}|edges=#{data.dig("graph", "edges")}|max_out=#{data.dig("graph", "maximum_out_degree")}|dangling=#{data.dig("graph", "missing_destination_edges")}|max_wayto_bytes=#{data.dig("graph", "maximum_wayto_value_bytes")}|report=#{report}"
    abort "Map corpus audit did not report ok; see #{report}" unless data.fetch("status") == "ok"
  end

  def run_map_action_inventory
    analyzer = File.join(@source_root, "dev", "map_action_inventory.rb")
    test = File.join(@source_root, "dev", "test_map_action_inventory.rb")
    map_root = @options[:map_root] || default_map_root
    abort "Missing map action inventory analyzer: #{analyzer}" unless File.file?(analyzer)
    abort "Missing map action inventory test: #{test}" unless File.file?(test)
    abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)

    stdout, stderr, status = Open3.capture3(RbConfig.ruby, test,
                                             chdir: File.dirname(test))
    unless status.success?
      abort "Map action inventory tests failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}"
    end

    report = File.join(build_tree, "map-action-inventory.json")
    FileUtils.mkdir_p(File.dirname(report))
    stdout, stderr, status = Open3.capture3(
      RbConfig.ruby, analyzer, "--output", report, map_root,
      chdir: File.dirname(analyzer)
    )
    unless status.success? && File.file?(report)
      abort "Map action inventory audit failed: stdout=#{stdout.strip.inspect} stderr=#{stderr.strip.inspect}"
    end

    data = JSON.parse(File.read(report))
    puts "map-action-audit|status=#{data.fetch("status")}|source=#{data.dig("source", "basename")}|wayto_total=#{data.dig("wayto", "total")}|invalid_destination_keys=#{data.dig("wayto", "invalid_destination_keys")}|compound=#{data.dig("wayto", "compound", "count")}|unclassified_residual=#{data.dig("wayto", "value_shapes", "unclassified_residual").to_i}|report=#{report}"
    abort "Map action inventory did not report ok; see #{report}" unless data.fetch("status") == "ok"
  end

  def gui_executable
    directory = target_directory("gui")
    candidates = [
      File.join(directory, "GrayDR.exe"),
      *Dir.glob(File.join(directory, "release", "**", "GrayDR.exe"))
    ]
    candidates.find { |path| File.file?(path) }
  end

  def gui_smoke
    executable = gui_executable
    abort "Missing GUI executable under #{target_directory("gui")}" if executable.nil?
    workdir = File.dirname(executable)
    profile = "engine-lab-smoke-#{Time.now.strftime("%Y%m%d%H%M%S")}"
    env = runtime_environment.merge("QT_QPA_PLATFORM" => "offscreen")
    pid = Process.spawn(env, executable, *gui_smoke_arguments(profile), chdir: workdir)
    sleep gui_smoke_wait_seconds
    finished = Process.waitpid2(pid, Process::WNOHANG)
    if finished
      status = finished.last
      abort "GUI smoke failed: process exited before #{gui_smoke_wait_seconds}s " \
            "with status #{status.exitstatus.inspect} (#{executable})"
    end

    begin
      Process.kill("KILL", pid)
    rescue Errno::ESRCH
      finished = Process.waitpid2(pid)
      status = finished&.last
      abort "GUI smoke failed: process exited during the smoke window " \
            "with status #{status&.exitstatus.inspect} (#{executable})"
    end
    Process.wait(pid)
    puts "gui-smoke|pid=#{pid}|alive_after_#{gui_smoke_wait_seconds}s=true|executable=#{executable}"
  end

  def package_name
    return @resolved_package_name if @resolved_package_name

    value = @options[:package]
    value = "engine-lab-#{Time.now.utc.strftime("%Y%m%d-%H%M%S")}" if value.nil? || value.empty?
    abort "Invalid package name: #{value.inspect}" unless value.match?(/\A[a-zA-Z0-9][a-zA-Z0-9._-]*\z/)

    @resolved_package_name = value
  end

  def gui_smoke_wait_seconds
    3
  end

  def gui_smoke_arguments(profile)
    ["--engine-lab", "--profile=#{profile}"]
  end

  def package_stage
    abort "Runtime package source is missing: #{@package_root}" unless Dir.exist?(@package_root)
    final = final_package_path
    abort "Refusing to overwrite existing package: #{final}" if File.exist?(final)

    destination = File.join(
      @package_root,
      "#{package_name}.incomplete-#{Time.now.utc.strftime("%Y%m%d-%H%M%S")}-#{Process.pid}"
    )
    abort "Refusing to overwrite existing package staging: #{destination}" if File.exist?(destination)

    FileUtils.mkdir_p(destination)
    copy_runtime_package(destination)
    copy_engine_artifacts(destination)
    copy_gui_artifacts(destination)
    copy_game_data_pack(destination)
    copy_travel_pack(destination)
    copy_travel_responses(destination)
    copy_travel_crossings(destination)
    copy_gear_rules(destination)
    copy_map_pictures(destination)
    copy_hunting_zones(destination)
    copy_zasele_data(destination)
    copy_spell_registry(destination)
    copy_command_registry(destination)
    copy_validator_data(destination)
    copy_game_data_runtime_dependencies(destination)
    copy_user_configuration_seed(destination)
    copy_lua_scripts(destination)
    copy_dependency_licenses(destination)
    write_manifest(destination)
    puts "package-staged|#{destination}"
    destination
  end

  def finalize_package
    staging = package_stage
    bridge_smoke(staging)
    verify_package(staging)
    promote_package(staging)
    record_release
    # Every build ends by pruning (user 2026-09-14): the folder never grows
    # past the newest few plus whatever is running.
    prune_packages
    # And by rebuilding the user manual (Brachius 2026-10-10): the settings
    # tables are generated from the same sheets the package ships, so a new
    # field or script is in the manual the moment it is in a package. The
    # package is already live here, so a manual failure is reported, not
    # turned into a failed build.
    build_manual(push: true, strict: false)
  end

  # The GrayDR manual (github.com/Brachius/GrayDRmanual). build_manual.rb
  # reads the settings sheets, the built-in Studio fields and every script,
  # merges the hand-written chapters, writes C:/GrayDRmanual, and with push
  # commits and pushes it. A push failure only prints a line, because a
  # package must never depend on GitHub being reachable. A generation
  # failure aborts the standalone command (strict) and is only printed from
  # finalize-package, where the package is already live.
  def build_manual(push: false, strict: true)
    script = File.join(__dir__, "build_manual.rb")
    arguments = [RbConfig.ruby, script, "--source", @source_root]
    arguments << "--push" if push
    stdout, stderr, status = Open3.capture3(*arguments)
    puts stdout unless stdout.strip.empty?
    unless status.success?
      abort "build-manual failed: #{stderr.strip}" if strict
      puts "build-manual|FAILED|#{stderr.strip.lines.last.to_s.strip}|run `engine_lab_tool.rb build-manual` after fixing it"
      return
    end
    warn stderr unless stderr.strip.empty?
  end

  # Resume the verification tail for a package that was safely left under an
  # .incomplete name. This is intentionally strict: a package name must have
  # exactly one staging directory so we can never promote an ambiguous build.
  def finalize_existing_package
    if Dir.exist?(final_package_path)
      bridge_smoke(final_package_path)
      verify_package(final_package_path)
      record_release
      return
    end

    staging = resumable_package_staging
    bridge_smoke(staging)
    verify_package(staging)
    promote_package(staging)
    record_release
    prune_packages
    build_manual(push: true, strict: false)
  end

  def resumable_package_staging
    candidates = Dir.glob("#{final_package_path}.incomplete-*")
                    .select { |path| Dir.exist?(path) }
                    .sort
    if candidates.empty?
      # Focused-promotion staging (2026-08-26): stage the build tree's
      # current artifacts directly. This is the first-class form of the
      # targeted promotions the project already performs (0.5.55, 0.5.66)
      # when the full `package` pipeline is blocked by documented
      # pre-existing test failures. The caller remains responsible for
      # having run the focused builds/tests for what changed; bridge
      # smoke and full manifest verification still run below.
      puts "focused-promotion|staging current build artifacts for #{package_name}"
      return package_stage
    end
    if candidates.length != 1
      abort "Multiple incomplete packages are available for #{package_name}: " \
            "#{candidates.map { |path| File.basename(path) }.join(', ')}"
    end
    candidates.first
  end

  # Every package build leaves its dated folder behind and nothing ever
# cleaned up (2026-09-14: 93 folders, 7.9 GB). Keep the newest KEEP
# packages, whatever a launcher points at, and whatever GrayDR.exe or
# EngineHost.exe is running; remove the rest plus abandoned staging
# folders. profiles/ and the launcher .cmd files are never touched.
def prune_packages
  keep = [(@options[:keep] || 3).to_i, 1].max
  dry_run = @options[:dry_run] == true
  remove_name = @options[:remove].to_s.strip
  return remove_named_package(remove_name, dry_run) unless remove_name.empty?

  plan = prune_plan(keep, running_package_names)
  plan[:remove].each do |path|
    puts "prune|#{dry_run ? 'would-remove' : 'remove'}|#{File.basename(path)}|bytes=#{directory_bytes(path)}"
    FileUtils.rm_rf(path) unless dry_run
  end
  kept = plan[:keep].map { |path| File.basename(path) }.join(",")
  puts "prune-packages|kept=#{kept}|removed=#{plan[:remove].size}|dry_run=#{dry_run}"
end

def prune_plan(keep, running_names)
  entries = Dir.children(@package_root)
    .map { |name| File.join(@package_root, name) }
    .select { |path| File.directory?(path) }
  packages = entries.select do |path|
    name = File.basename(path)
    name.start_with?("engine-lab-") && !name.include?(".incomplete-")
  end
  staging = entries.select { |path| File.basename(path).include?(".incomplete-") }
  ordered = packages.sort_by { |path| [package_age_key(path), File.basename(path)] }.reverse
  protected_paths = ordered.first(keep).to_a
  (launcher_package_names + running_names).each do |name|
    protected_paths << File.join(@package_root, name)
  end
  normalized = protected_paths.map { |path| path.tr("\\", "/").downcase }.uniq
  keep_paths, remove_paths = ordered.partition do |path|
    normalized.include?(path.tr("\\", "/").downcase)
  end
  { keep: keep_paths, remove: remove_paths + staging }
end

# `prune-packages --remove NAME`: remove exactly one package. The newest-N
# prune orders by folder mtime, and a hot-drop into an old package makes it
# look newest (engine-lab-20260922-185550, 2026-09-25): the prune then kept
# the stale package and removed good ones. Refused for a package that a
# launcher points at or that GrayDR/EngineHost is running from.
def remove_named_package(name, dry_run)
  path = File.join(@package_root, name)
  abort "remove refused: #{name} is not an engine-lab package folder" unless
    name.start_with?("engine-lab-") && !name.include?(".incomplete-") && File.directory?(path)
  protected_names = (launcher_package_names + running_package_names).map(&:downcase)
  abort "remove refused: #{name} is running or a launcher points at it" if
    protected_names.include?(name.downcase)
  puts "prune|#{dry_run ? 'would-remove' : 'remove'}|#{name}|bytes=#{directory_bytes(path)}"
  FileUtils.rm_rf(path) unless dry_run
  puts "prune-packages|removed=#{dry_run ? 0 : 1}|dry_run=#{dry_run}"
end

# "Newest" comes from the build stamp in the package NAME
# (engine-lab-YYYYMMDD-HHMMSS, UTC). Folder mtime lies: a hot-drop into an
# old package makes it look newest (engine-lab-20260922-185550 survived a
# keep-3 prune on 2026-09-26 while 205933 and 061321 were removed). A name
# without a stamp falls back to its folder mtime, in the same UTC form.
def package_age_key(path)
  stamp = File.basename(path)[/\Aengine-lab-(\d{8}-\d{6})\z/, 1]
  stamp ? stamp.delete("-") : File.mtime(path).utc.strftime("%Y%m%d%H%M%S")
end

def launcher_package_names
  Dir.glob(File.join(@package_root, "*.cmd")).flat_map do |launcher|
    File.read(launcher).scan(/ENGINE_LAB_DIR=%~dp0([^"\r\n]+)/).flatten
  end.uniq
end

# Package folder names of every running program started from a package
# (GrayDR, EngineHost, Account Board, Configuration Studio, EngineCtl...).
# Until 2026-09-26 only GrayDR.exe and EngineHost.exe counted: a
# `--remove engine-lab-20260922-185550` deleted that package under a running
# AccountBoard.exe and left its 19 locked files behind.
def running_package_names
  output, _status = Open3.capture2(
    "powershell", "-NoProfile", "-Command",
    "Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path } | Select-Object -ExpandProperty Path")
  root = @package_root.tr("\\", "/").downcase
  output.to_s.lines.map(&:strip).reject(&:empty?).filter_map do |path|
    normalized = path.tr("\\", "/")
    next unless normalized.downcase.start_with?(root + "/")
    normalized[(root.length + 1)..].split("/").first
  end.uniq
rescue StandardError
  []
end

def directory_bytes(path)
  Dir.glob(File.join(path, "**", "*"), File::FNM_DOTMATCH).sum do |entry|
    File.file?(entry) ? File.size(entry) : 0
  end
end

def final_package_path
    File.join(@package_root, package_name)
  end

  def promote_package(staging)
    final = final_package_path
    staging_path = File.expand_path(staging)
    package_root = File.expand_path(@package_root)
    same_parent = if Gem.win_platform?
                    File.dirname(staging_path).casecmp?(package_root)
                  else
                    File.dirname(staging_path) == package_root
                  end
    expected_name = "#{package_name}.incomplete-"
    valid_name = File.basename(staging_path).start_with?(expected_name)
    abort "Invalid package staging path: #{staging}" unless same_parent && valid_name
    abort "Missing package staging directory: #{staging}" unless Dir.exist?(staging_path)
    abort "Refusing to overwrite existing package: #{final}" if File.exist?(final)

    # Every promotion records its source state first (user directive
    # 2026-08-26): no package may exist without a diffable snapshot.
    snapshot_source(package_name)

    FileUtils.mv(staging_path, final)
    update_engine_lab_launcher(package_name)
    puts "packaged|#{final}"
    final
  end

  # One master launcher in the package root (user rule 2026-08-13:
  # desktop-shortcut friendly, updated in place, never per-version
  # files); every promotion repoints it at the new package. It lives
  # beside the packages so %~dp0 keeps the working directory at the
  # package root, where profiles\ resolves.
  def engine_lab_launcher_content(package_directory_name)
    <<~CMD
      @echo off
      setlocal
      set "ENGINE_LAB_DIR=%~dp0#{package_directory_name}"

      if not exist "%ENGINE_LAB_DIR%\\GrayDR.exe" (
          echo Engine Lab package was not found:
          echo "%ENGINE_LAB_DIR%\\GrayDR.exe"
          pause
          exit /b 1
      )

      cd /d "%~dp0"
      start "" "%ENGINE_LAB_DIR%\\GrayDR.exe" --profile default --profile-root "%~dp0profiles"
      endlocal
    CMD
  end

  def update_engine_lab_launcher(package_directory_name)
    path = File.join(@package_root, "Launch Engine Lab.cmd")
    content = engine_lab_launcher_content(package_directory_name)
      .gsub("\n", "\r\n")
    File.write(path, content, mode: "wb")
    puts "launcher|#{path}|package=#{package_directory_name}"
    # Every stable entry point moves together: the headless host
    # launcher pins the same package directory, so releasing without
    # repointing it would silently run the previous engine.
    host_path = File.join(@package_root, "Launch Engine Host.cmd")
    if File.file?(host_path)
      host = File.read(host_path)
      host_updated = host.gsub(/engine-lab-[A-Za-z0-9._-]+/,
                               package_directory_name)
      if host_updated != host
        File.write(host_path, host_updated, mode: "wb")
        puts "launcher|#{host_path}|package=#{package_directory_name}"
      end
    end
    # Standalone Configuration Studio (2026-08-23): same package, no game
    # session — GrayDR.exe --configuration-studio.
    studio_path = File.join(@package_root, "Launch Configuration Studio.cmd")
    studio = <<~CMD
      @echo off
      setlocal
      set "ENGINE_LAB_DIR=%~dp0#{package_directory_name}"

      if not exist "%ENGINE_LAB_DIR%\\GrayDR.exe" (
          echo Engine Lab package was not found:
          echo "%ENGINE_LAB_DIR%\\GrayDR.exe"
          pause
          exit /b 1
      )

      cd /d "%~dp0"
      start "" "%ENGINE_LAB_DIR%\\GrayDR.exe" --configuration-studio --profile default --profile-root "%~dp0profiles"
      endlocal
    CMD
    File.write(studio_path, studio.gsub("\n", "\r\n"), mode: "wb")
    puts "launcher|#{studio_path}|package=#{package_directory_name}"
    # Account Board (2026-09-15): standalone read-only window over the
    # session logs; same package, never talks to GrayDR.
    board_path = File.join(@package_root, "Launch Account Board.cmd")
    board = <<~CMD
      @echo off
      setlocal
      set "ENGINE_LAB_DIR=%~dp0#{package_directory_name}"

      if not exist "%ENGINE_LAB_DIR%\\AccountBoard.exe" (
          echo Account Board was not found in the Engine Lab package:
          echo "%ENGINE_LAB_DIR%\\AccountBoard.exe"
          pause
          exit /b 1
      )

      cd /d "%~dp0"
      start "" "%ENGINE_LAB_DIR%\\AccountBoard.exe" --profile default --profile-root "%~dp0profiles"
      endlocal
    CMD
    File.write(board_path, board.gsub("\n", "\r\n"), mode: "wb")
    puts "launcher|#{board_path}|package=#{package_directory_name}"
    # Data Editor (2026-10-05): standalone editor for the hand-edited files
    # under <project>/data; it finds that folder by walking up from the
    # package, the way the scripts do.
    editor_path = File.join(@package_root, "Launch Data Editor.cmd")
    editor = <<~CMD
      @echo off
      setlocal
      set "ENGINE_LAB_DIR=%~dp0#{package_directory_name}"

      if not exist "%ENGINE_LAB_DIR%\\DataEditor.exe" (
          echo Data Editor was not found in the Engine Lab package:
          echo "%ENGINE_LAB_DIR%\\DataEditor.exe"
          pause
          exit /b 1
      )

      cd /d "%~dp0"
      start "" "%ENGINE_LAB_DIR%\\DataEditor.exe"
      endlocal
    CMD
    File.write(editor_path, editor.gsub("\n", "\r\n"), mode: "wb")
    puts "launcher|#{editor_path}|package=#{package_directory_name}"
  end

  def copy_runtime_package(destination)
    Dir.children(@package_root).each do |entry|
      next if entry == package_name
      next if entry == File.basename(destination)
      next if entry.include?(".incomplete-")
      next if PACKAGE_EXCLUDED_DIRECTORIES.include?(entry)
      next if PACKAGE_EXCLUDED_PREFIXES.any? { |prefix| entry.start_with?(prefix) }
      next if PACKAGE_EXCLUDED_FILES.any? { |pattern| entry.match?(pattern) }

      source = File.join(@package_root, entry)
      target = File.join(destination, entry)
      FileUtils.cp_r(source, target)
    end
  end

  def build_artifact(target, filename)
    candidates = [
      File.join(target_directory(target), filename),
      File.join(target_directory(target), "release", filename),
      *Dir.glob(File.join(target_directory(target), "**", filename))
    ]
    candidates.find { |path| File.file?(path) }
  end

  def copy_engine_artifacts(destination)
    {
      "engine-host-app" => "EngineHost.exe",
      "engine-control-app" => "EngineCtl.exe",
      "account-board-app" => "AccountBoard.exe",
      "data-editor-app" => "DataEditor.exe",
      "engine-devlab-app" => "EngineDevLab.exe"
    }.each do |target, filename|
      source = build_artifact(target, filename)
      abort "Missing #{filename}; build #{target} first" if source.nil?

      FileUtils.cp(source, File.join(destination, filename))
    end
    report = File.join(build_tree, "devlab-report.jsonl")
    abort "Missing developer-lab report; run the devlab stage first" unless File.file?(report)
    FileUtils.cp(report, File.join(destination, "ENGINE_DEVLAB_REPORT.jsonl"))
    script_api_report = File.join(build_tree, "script-api-census.json")
    FileUtils.cp(script_api_report, File.join(destination, "SCRIPT_API_CENSUS.json")) if File.file?(script_api_report)
    configuration_report = File.join(build_tree, "configuration-corpus.json")
    FileUtils.cp(configuration_report, File.join(destination, "CONFIGURATION_CORPUS.json")) if File.file?(configuration_report)
    map_report = File.join(build_tree, "map-corpus.json")
    FileUtils.cp(map_report, File.join(destination, "MAP_CORPUS.json")) if File.file?(map_report)
    map_action_report = File.join(build_tree, "map-action-inventory.json")
    if File.file?(map_action_report)
      FileUtils.cp(map_action_report, File.join(destination, "MAP_ACTION_INVENTORY.json"))
    end
  end

  # Lua scripts are staged from SOURCE, overwriting whatever the package
  # root's legacy scripts folder contributed via copy_runtime_package.
  # Root cause (2026-08-14): session fixes land in source scripts, but the
  # root folder is a stale snapshot — 0.3.3 shipped an old go2.lua. The
  # composable activity suite lives under deploy/common/scripts and is copied
  # last so its release-ready entry points, libraries, and activities win.
  def copy_lua_scripts(destination)
    source = File.join(@source_root, "scripts")
    target = File.join(destination, "scripts")
    FileUtils.mkdir_p(target)
    if Dir.exist?(source)
      Dir.glob(File.join(source, "*.lua")).each do |script|
        FileUtils.cp(script, File.join(target, File.basename(script)))
      end
    end

    deploy_source = File.join(@source_root, "deploy", "common", "scripts")
    return unless Dir.exist?(deploy_source)

    Dir.glob(File.join(deploy_source, "**", "*"), File::FNM_DOTMATCH).each do |entry|
      relative = Pathname.new(entry).relative_path_from(Pathname.new(deploy_source)).to_s
      next if relative.split(File::SEPARATOR).any? { |part| part == "." || part == ".." }

      deployed = File.join(target, relative)
      if File.directory?(entry)
        FileUtils.mkdir_p(deployed)
      elsif File.file?(entry)
        FileUtils.mkdir_p(File.dirname(deployed))
        FileUtils.cp(entry, deployed)
      end
    end
  end

  def dependency_license_sources
    {
      "LICENSE-PCRE2.txt" => File.join(@pcre2_source_root, "LICENCE.md"),
      "LICENSE-rapidyaml-c4core.txt" => File.join(@ryml_source_root, "LICENSE.txt")
    }
  end

  def copy_dependency_licenses(destination)
    dependency_license_sources.each do |filename, source|
      abort "Missing dependency license: #{source}" unless File.file?(source)

      FileUtils.cp(source, File.join(destination, filename))
    end
  end

  def user_configuration_seed
    File.join(@source_root, "deploy", "common", "engine.yaml")
  end

  def copy_user_configuration_seed(destination)
    target = File.join(destination, "engine.yaml")
    return if File.file?(target)

    abort "Missing user configuration seed: #{user_configuration_seed}" unless File.file?(user_configuration_seed)
    FileUtils.cp(user_configuration_seed, target)
  end

  def game_data_pack_artifact
    File.join(build_tree, "spell-pack-smoke-a.sqlite3")
  end

  def copy_game_data_pack(destination)
    source = game_data_pack_artifact
    abort "Missing validated game-data pack: #{source}" unless File.file?(source)
    target = File.join(destination, GAME_DATA_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  def travel_pack_artifact
    File.join(build_tree, "map-pack-smoke-a.sqlite3")
  end

  def copy_travel_pack(destination)
    source = travel_pack_artifact
    abort "Missing validated travel pack: #{source}" unless File.file?(source)
    target = File.join(destination, TRAVEL_PACK_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  def copy_travel_responses(destination)
    source = File.join(@project_root, "data", "travel-responses.yaml")
    abort "Missing travel response catalog: #{source}" unless File.file?(source)
    target = File.join(destination, TRAVEL_RESPONSES_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  def copy_travel_crossings(destination)
    source = File.join(@project_root, "data", "travel-crossings.yaml")
    abort "Missing travel crossing catalog: #{source}" unless File.file?(source)
    target = File.join(destination, TRAVEL_CROSSINGS_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end


  # Community-drawn map pictures (project data/maps -> package
  # game-data/maps). These are community mapping work, the same category
  # as room uids and exits, and the map window paints one of them at a
  # time. Only the picture being viewed is ever loaded, so this is disk
  # cost, not memory cost.
  def copy_map_pictures(destination)
    source = File.join(@project_root, "data", "maps")
    unless Dir.exist?(source)
      abort "Missing map picture directory: #{source}"
    end
    pictures = Dir.glob(File.join(source, "*")).select do |path|
      File.file?(path) && MAP_PICTURE_EXTENSIONS.include?(File.extname(path).downcase)
    end
    abort "No map pictures found under #{source}" if pictures.empty?
    target_directory = File.join(destination, "game-data", "maps")
    FileUtils.mkdir_p(target_directory)
    pictures.each do |path|
      FileUtils.cp(path, File.join(target_directory, File.basename(path)))
    end
  end

  def copy_gear_rules(destination)
    source = File.join(@project_root, "data", "gear-rules.yaml")
    abort "Missing gear rules catalog: #{source}" unless File.file?(source)
    target = File.join(destination, GEAR_RULES_PACKAGE_RELATIVE_PATH)
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  # data/hunting-zones.yaml (user 2026-09-13): the user's own hunting
  # zones, read by the hunt from game-data/. Optional — a missing file
  # never blocks a package.
  def copy_zasele_data(destination)
    source = File.join(@project_root, "data", "zasele.yaml")
    return unless File.file?(source)
    target = File.join(destination, "game-data", "zasele.yaml")
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  def copy_hunting_zones(destination)
    source = File.join(@project_root, "data", "hunting-zones.yaml")
    return unless File.file?(source)
    target = File.join(destination, "game-data", "hunting-zones.yaml")
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

  # data/spell-messages.yaml (2026-09-17): THE spell registry the casting
  # library reads (game-data/ copy is the fallback behind the project
  # file). Required — nothing casts without it.
  def copy_spell_registry(destination)
    source = File.join(@project_root, "data", "spell-messages.yaml")
    abort "Missing spell registry: #{source}" unless File.file?(source)
    target = File.join(destination, "game-data", "spell-messages.yaml")
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
  end

# data/command-messages.yaml (2026-09-19): the command registry every
# plain script send reads its answers from (game-data/ copy is the
# fallback behind the project file). Required — no plain send works
# without it.
def copy_command_registry(destination)
  source = File.join(@project_root, "data", "command-messages.yaml")
  abort "Missing command registry: #{source}" unless File.file?(source)
  target = File.join(destination, "game-data", "command-messages.yaml")
  FileUtils.mkdir_p(File.dirname(target))
  FileUtils.cp(source, target)
end

  # data/skills.yaml + data/crafting-tools.yaml (2026-09-28): the skill
  # name list and the per-discipline tool list the configuration check
  # (.validate, Studio Save) and the Tarantula cutoff read (game-data/
  # copy is the fallback behind the project file). Required.
  def copy_validator_data(destination)
    %w[skills.yaml crafting-tools.yaml skill-gain-rules.yaml].each do |name|
      source = File.join(@project_root, "data", name)
      abort "Missing validator data file: #{source}" unless File.file?(source)
      target = File.join(destination, "game-data", name)
      FileUtils.mkdir_p(File.dirname(target))
      FileUtils.cp(source, target)
    end
  end

  def copy_game_data_runtime_dependencies(destination)
    game_data_runtime_dependency_sources.each do |relative, source|
      abort "Missing game-data runtime dependency: #{source}" unless File.file?(source)
      target = File.join(destination, relative)
      FileUtils.mkdir_p(File.dirname(target))
      FileUtils.cp(source, target)
    end
  end

  def game_data_runtime_dependency_sources
    {
      "Qt5Sql.dll" => File.join(qt_bin, "Qt5Sql.dll"),
      "plugins/sqldrivers/qsqlite.dll" =>
        File.join(@qt_root, "5.12.12", "mingw73_64", "plugins",
                  "sqldrivers", "qsqlite.dll")
    }
  end

  def gui_runtime_directory
    directory = target_directory("gui")
    deployed = Dir.glob(File.join(directory, "release", "GrayDR-*"))
                    .find { |path| File.directory?(path) && File.file?(File.join(path, "GrayDR.exe")) }
    deployed || File.dirname(gui_executable.to_s)
  end

  def copy_gui_artifacts(destination)
    source_directory = gui_runtime_directory
    source_executable = File.join(source_directory, "GrayDR.exe")
    abort "Missing deployed GUI executable under #{target_directory("gui")}" unless File.file?(source_executable)

    %w[
      GrayDR.exe
      Qt5Core.dll Qt5Gui.dll Qt5Network.dll Qt5Svg.dll Qt5Widgets.dll Qt5Xml.dll
      libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll
      libcrypto-1_1-x64.dll libssl-1_1-x64.dll
    ].each do |filename|
      source = File.join(source_directory, filename)
      FileUtils.cp(source, File.join(destination, filename)) if File.file?(source)
    end
    plugins = File.join(source_directory, "plugins")
    FileUtils.cp_r(plugins, File.join(destination, "plugins")) if Dir.exist?(plugins)
  end

  def write_manifest(destination)
    manifest = File.join(destination, "ENGINE_LAB_PACKAGE_MANIFEST.txt")
    # Exclude the manifest by its RELATIVE name, exactly like
    # verify_package: full-path comparison misses glob's path-form
    # variants of the same file (the 2026-08-13 lesson; bit the writer
    # via hot-drop 2026-08-31 — the manifest listed itself).
    rows = Dir.glob(File.join(destination, "**", "*"), File::FNM_DOTMATCH)
               .select { |path| File.file?(path) }
               .map do |path|
                 relative = Pathname.new(path).relative_path_from(Pathname.new(destination)).to_s.tr("\\", "/")
                 [relative, path]
               end
               .reject { |relative, _| relative == "ENGINE_LAB_PACKAGE_MANIFEST.txt" }
               .map do |relative, path|
                 "#{relative}|#{File.size(path)}|#{Digest::SHA256.file(path).hexdigest}"
               end
               .sort
    File.open(manifest, "w", encoding: "UTF-8") do |file|
      file.puts "Engine Lab package manifest"
      file.puts "generated_utc=#{Time.now.utc.iso8601}"
      file.puts "build_tree=#{build_tree}"
      file.puts "relative_path|bytes|sha256"
      rows.each { |row| file.puts row }
    end
  end

  def bridge_smoke(package = final_package_path)
    host = File.join(package, "EngineHost.exe")
    ctl = File.join(package, "EngineCtl.exe")
    abort "Missing isolated package: #{package}" unless Dir.exist?(package)
    abort "Missing EngineHost.exe in #{package}" unless File.file?(host)
    abort "Missing EngineCtl.exe in #{package}" unless File.file?(ctl)

    profile = "engine-lab-automation-smoke"
    profile_directory = File.join(package, "profiles", profile)
    profile_file = File.join(profile_directory, "client.ini")
    FileUtils.mkdir_p(profile_directory)
    File.write(profile_file, <<~INI)
      [EngineSessions]
      profileCount=1
      profile0/id=automation-smoke
      profile0/game=DR
      profile0/host=
      profile0/key=
      profile0/user=
      profile0/character=
    INI

    port_server = TCPServer.new("127.0.0.1", 0)
    port = port_server.addr[1]
    port_server.close
    stdin, stdout, stderr, wait_thread = Open3.popen3(
      runtime_environment,
      host,
      "--profile", profile,
      "--bridge-port", port.to_s,
      chdir: package
    )
    sleep 2
    list_stdout, list_stderr, list_status = Open3.capture3(
      runtime_environment,
      ctl,
      "--port", port.to_s,
      "--no-start",
      "--list",
      chdir: package
    )
    abort "bridge-smoke EngineCtl failed: #{list_stderr.strip}" unless list_status.success?
    state_stdout, state_stderr, state_status = Open3.capture3(
      runtime_environment,
      ctl,
      "--port", port.to_s,
      "--no-start",
      "--state",
      "--character", "automation-smoke",
      chdir: package
    )
    abort "bridge-smoke state query failed: #{state_stderr.strip}" unless state_status.success?
    state = JSON.parse(state_stdout)
    validate_bridge_state(state)
    workflow_stdout, workflow_stderr, workflow_status = Open3.capture3(
      runtime_environment,
      ctl,
      "--port", port.to_s,
      "--no-start",
      "--workflow-state",
      chdir: package
    )
    abort "bridge-smoke workflow-state query failed: #{workflow_stderr.strip}" unless workflow_status.success?
    workflow_state = JSON.parse(workflow_stdout)
    validate_workflow_state(workflow_state)
    settings_script = File.join(package, ".engine-lab-settings-smoke.lua")
    File.write(settings_script, <<~LUA, encoding: "UTF-8")
      local value, failure = dr.settings.get("logging.normal_enabled")
      assert(failure == nil, failure)
      assert(value == true, "unexpected normal logging default: " .. tostring(value))
      dr.log("settings-smoke=true")
      local skill, skill_failure = dr.skills.get("Athletics")
      assert(skill == nil and skill_failure == "not_observed",
             "unexpected skill absence: " .. tostring(skill_failure))
      local skills = dr.skills.snapshot()
      assert(not skills.complete and #skills.skills == 0,
             "unexpected initial skills snapshot")
      dr.log("skills-smoke=not_observed")
    LUA
    lua_stdout, lua_stderr, lua_status = Open3.capture3(
      runtime_environment,
      ctl,
      "--port", port.to_s,
      "--no-start",
      "--run", settings_script,
      "--character", "automation-smoke",
      chdir: package
    )
    abort "bridge-smoke Lua settings run failed: #{lua_stderr.strip}" unless lua_status.success?
    validate_bridge_lua_smoke_output(lua_stdout)
    puts "bridge-smoke|port=#{port}|exit=#{list_status.exitstatus}|state=ok|structured_state=v1|supervision=v1|workflow_state=v1|settings_api=v1|skills_api=preview|#{list_stdout.strip}"
  ensure
    if stdin
      begin
        stdin.puts("quit")
      rescue Errno::EPIPE
        nil
      end
      stdin.close unless stdin.closed?
    end
    wait_thread&.join(5)
    if wait_thread && wait_thread.alive?
      Process.kill("KILL", wait_thread.pid)
      wait_thread.join
    end
    stdout&.close unless stdout&.closed?
    stderr&.close unless stderr&.closed?
    FileUtils.rm_f(settings_script) if settings_script
    FileUtils.remove_entry(profile_directory) if profile_directory && Dir.exist?(profile_directory)
    profiles_root = File.join(package, "profiles") if package
    FileUtils.remove_entry(profiles_root) if profiles_root && Dir.exist?(profiles_root) && Dir.empty?(profiles_root)
  end

  def validate_bridge_state(state)
    abort "bridge-smoke state response missing prompt_visible" unless state.is_a?(Hash) && state.key?("prompt_visible")
    structured_state = state["structured_state"]
    unless structured_state.is_a?(Hash) && structured_state["schema_version"] == 1
      abort "bridge-smoke state response missing structured_state schema version 1"
    end
    supervision = state["supervision"]
    unless supervision.is_a?(Hash) && supervision["schema_version"] == 1
      abort "bridge-smoke state response missing supervision schema version 1"
    end
    true
  end

  def validate_workflow_state(state)
    unless state.is_a?(Hash) && state["schema_version"] == 1
      abort "bridge-smoke workflow response missing schema version 1"
    end
    counts = state["counts"]
    unless counts.is_a?(Hash) && counts.key?("active_leases") &&
           counts.key?("pending_waits") && counts.key?("pending_handoffs") &&
           counts.key?("pending_messages")
      abort "bridge-smoke workflow response missing counts"
    end
    true
  end

  def validate_bridge_lua_smoke_output(output)
    unless output.include?("[automation-smoke] settings-smoke=true")
      abort "bridge-smoke Lua settings output missing typed value sentinel"
    end
    unless output.include?("[automation-smoke] skills-smoke=not_observed")
      abort "bridge-smoke Lua skills output missing unobserved-state sentinel"
    end
    unless output.include?("[automation-smoke] Lua finished.")
      abort "bridge-smoke Lua settings output missing successful completion"
    end
    true
  end

  # Sanctioned script hot-drop (user directive 2026-08-31): the ONLY way
  # script files reach a built package outside a full pipeline run. The
  # Claude-side backup gate refuses hand copies into packages; this is
  # the door. Replaced package files are preserved under
  # D:\LUABackup\hot-drop-history\<package>\<stamp>\ before overwrite;
  # the manifest is regenerated and the package fully verified.
  def hot_drop(arguments)
    name = @options[:package]
    abort "hot-drop requires --package NAME" if name.nil? || name.empty?
    # A hot-drop is a finished fix leaving for a live package: commit it
    # first (user rule 2026-09-01), or refuse.
    require_clean_worktree("hot-drop")
    abort "hot-drop requires one or more source-relative script paths " \
          "(relative to deploy/common/scripts, e.g. lib/60-master-train.lua)" \
      if arguments.empty?
    destination = File.join(@package_root, name)
    abort "No such package: #{destination}" unless Dir.exist?(destination)
    scripts_source = File.join(@source_root, "deploy", "common", "scripts")
    stamp = Time.now.strftime("%Y%m%d-%H%M%S")
    history = File.join("D:/LUABackup/hot-drop-history", name, stamp)
    dropped = []
    arguments.each do |relative|
      relative = relative.tr("\\", "/")
      # Whitelisted data drops ride the same door: these yaml files live
      # at <project>/data and ship as game-data/ (2026-08-31 crossings,
      # 2026-09-13 hunting zones).
      if relative.start_with?("data/") &&
         USER_GAME_DATA_FILES.include?(File.basename(relative))
        source = File.join(@project_root, relative)
        target = File.join(destination, "game-data", File.basename(relative))
      else
        source = File.join(scripts_source, relative)
        target = File.join(destination, "scripts", relative)
      end
      abort "No such source file: #{source}" unless File.file?(source)
      if File.file?(target)
        keep = File.join(history, relative)
        FileUtils.mkdir_p(File.dirname(keep))
        FileUtils.cp(target, keep)
      end
      FileUtils.mkdir_p(File.dirname(target))
      FileUtils.cp(source, target)
      dropped << relative
    end
    write_manifest(destination)
    verify_package(destination)
    puts "hot-drop|package=#{name}|files=#{dropped.length}" \
         "|history=#{history}|#{dropped.join(',')}"
  end

  # map-rebuild (Brachius 2026-10-10): the Data Editor's Apply button, and a
  # command he can run by hand. Commits the data-file edits, rebuilds the
  # travel map from the hand files (overrides, supplement, crossings),
  # drops it into every kept package through the package door (history
  # snapshot, manifest, verify) and writes map-report.txt beside the
  # packages in plain words. Refuses while a package's GrayDR or Engine
  # Host is running: they hold the travel map open.
  def map_rebuild
    # The Data Editor runs this bare: use the newest existing rebuild tree
    # and the dedicated preset, never a fresh dated tree (build hygiene).
    if @options[:tree].to_s.empty?
      trees = Dir.glob(File.join(@build_root, "rebuild-*")).select { |p| File.directory?(p) }
                 .sort_by { |p| File.mtime(p) }
      abort "map-rebuild: no rebuild-* tree under #{@build_root}; run a build first" if trees.empty?
      @options[:tree] = File.basename(trees.last)
      @build_tree = nil
      puts "map-rebuild|tree=#{@options[:tree]}"
    end
    @options[:dedicated] = true
    # Only the game processes hold the travel map open; the Data Editor
    # itself runs from a package folder and must not trip this.
    running = running_game_processes
    unless running.empty?
      abort "map-rebuild refused: #{running.join(', ')} is running and holds the " \
            "travel map open. Close GrayDR (and the Engine Host), then Apply again."
    end
    root = git_repository_root
    dirty = dirty_worktree_lines(root)
    unless dirty.empty?
      commit_worktree(root, "Map: changes from the Data Editor (map-rebuild)",
                      dirty.size)
    end
    check_crossings_file
    doctor
    build_targets(MAP_PACK_TOOL_TARGETS)
    evidence = build_travel_pack_artifact
    packages = prune_plan((@options[:keep] || 3).to_i, []).fetch(:keep)
    abort "map-rebuild: no package to update under #{@package_root}" if packages.empty?
    stamp = Time.now.strftime("%Y%m%d-%H%M%S")
    packages.each { |package| drop_travel_pack(package, stamp) }
    report = write_map_report(evidence, packages)
    retired = retire_map_issues(stamp)
    File.open(report, "a") do |file|
      file.puts
      file.puts "Failures retired: #{retired[:count]} (they were against the old map; " \
                "archived at #{retired[:archive] || 'nothing to archive'})."
    end
    puts "map-rebuild|packages=#{packages.map { |p| File.basename(p) }.join(',')}" \
         "|rooms=#{evidence['room_count']}|edges=#{evidence['edge_count']}" \
         "|retired=#{retired[:count]}|report=#{report}"
  end

  # Every failure in logs/map-issues.jsonl was recorded against the map that
  # a rebuild has just replaced, so it is no longer evidence (Brachius
  # 2026-10-10: months of stale problems in the Map tab). The lines move to
  # logs/map-issues-archive/<stamp>.jsonl and the live file starts empty.
  def retire_map_issues(stamp)
    issues_path = File.join(@package_root, "logs", "map-issues.jsonl")
    return { count: 0, archive: nil } unless File.file?(issues_path)
    lines = File.readlines(issues_path, encoding: "UTF-8")
    return { count: 0, archive: nil } if lines.empty?
    archive_dir = File.join(@package_root, "logs", "map-issues-archive")
    FileUtils.mkdir_p(archive_dir)
    archive = File.join(archive_dir, "#{stamp}.jsonl")
    File.write(archive, lines.join)
    File.write(issues_path, "")
    puts "map-rebuild|retired-failures=#{lines.size}|archive=#{archive}"
    { count: lines.size, archive: archive }
  end

  # The crossings file the Data Editor appends to must still read as YAML
  # with a procedures list, and every link that names a crossing must
  # name one that exists (the engine fails closed on an unknown name at
  # the first walk, which is the wrong time to find out).
  def check_crossings_file
    require "yaml"
    path = File.join(@project_root, "data", "travel-crossings.yaml")
    abort "map-rebuild: missing #{path}" unless File.file?(path)
    begin
      document = YAML.safe_load(File.read(path), aliases: true)
    rescue StandardError => error
      abort "map-rebuild refused: data/travel-crossings.yaml does not read as YAML " \
            "(#{error.message}). Fix the last block added, or restore the backup " \
            "from D:/LUABackup/data-files."
    end
    procedures = document.is_a?(Hash) ? document["procedures"] : nil
    abort "map-rebuild refused: travel-crossings.yaml has no procedures list" unless procedures.is_a?(Array)
    names = {}
    procedures.each do |procedure|
      name = procedure.is_a?(Hash) ? procedure["name"].to_s : ""
      abort "map-rebuild refused: a crossing has no name" if name.empty?
      abort "map-rebuild refused: crossing '#{name}' has no steps" unless procedure["steps"].is_a?(Array) && !procedure["steps"].empty?
      abort "map-rebuild refused: crossing '#{name}' is listed twice" if names[name]
      names[name] = true
    end
    overrides = File.join(@project_root, "data", "travel-edge-overrides.json")
    if File.file?(overrides)
      (JSON.parse(File.read(overrides))["edges"] || []).each do |edge|
        procedure = edge["procedure"].to_s
        next if procedure.empty? || names[procedure]
        abort "map-rebuild refused: the link #{edge['from']} -> #{edge['to']} names the " \
              "crossing '#{procedure}', which is not in travel-crossings.yaml"
      end
    end
    puts "crossings-check|procedures=#{names.size}|ok"
  end

  # GrayDR.exe / EngineHost.exe processes running from any package folder,
  # as "name (package)".
  def running_game_processes
    output, _status = Open3.capture2(
      "powershell", "-NoProfile", "-Command",
      "Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path } | Select-Object -ExpandProperty Path")
    root = @package_root.tr("\\", "/").downcase
    output.to_s.lines.map(&:strip).reject(&:empty?).filter_map do |path|
      normalized = path.tr("\\", "/")
      next unless normalized.downcase.start_with?(root + "/")
      name = File.basename(normalized)
      next unless %w[graydr.exe enginehost.exe].include?(name.downcase)
      "#{name} (#{normalized[(root.length + 1)..].split('/').first})"
    end.uniq
  rescue StandardError
    []
  end

  # Builds the real travel pack into the build tree (deterministic build,
  # immutable validation) and returns the builder's evidence.
  def build_travel_pack_artifact
    executable = map_pack_builder_executable
    abort "Missing EngineMapPackBuilder.exe" if executable.nil?
    map_root = @options[:map_root] || default_map_root
    abort "Missing map corpus: #{map_root}" unless File.exist?(map_root)
    source = File.file?(map_root) ? map_root :
      Dir.glob(File.join(map_root, "map-*.json")).sort.last
    abort "No map-*.json source found under #{map_root}" if source.nil?
    output = travel_pack_artifact
    FileUtils.mkdir_p(File.dirname(output))
    stdout, stderr, status = Open3.capture3(
      runtime_environment, executable,
      "--source", source, "--output", output,
      *map_pack_override_arguments,
      chdir: File.dirname(executable)
    )
    abort "Map-pack build failed: #{stderr.strip} #{stdout.strip}" unless status.success?
    evidence = JSON.parse(stdout)
    abort "Map-pack build returned unexpected evidence: #{evidence.inspect}" unless evidence["status"] == "ok"
    stdout, stderr, status = Open3.capture3(
      runtime_environment, executable, "--validate", output,
      chdir: File.dirname(executable)
    )
    abort "Map-pack validation failed: #{stderr.strip} #{stdout.strip}" unless status.success?
    validation = JSON.parse(stdout)
    abort "Map-pack validation evidence is inconsistent: #{validation.inspect}" unless validation["status"] == "ok"
    evidence.merge("room_count" => validation["room_count"],
                   "edge_count" => validation["edge_count"])
  end

  # The pack's own door into a package: the old pack is kept under the
  # hot-drop history, the manifest is regenerated and the package verified.
  def drop_travel_pack(package, stamp)
    source = travel_pack_artifact
    abort "Missing validated travel pack: #{source}" unless File.file?(source)
    target = File.join(package, TRAVEL_PACK_PACKAGE_RELATIVE_PATH)
    history = File.join("D:/LUABackup/hot-drop-history", File.basename(package), stamp)
    if File.file?(target)
      keep = File.join(history, TRAVEL_PACK_PACKAGE_RELATIVE_PATH)
      FileUtils.mkdir_p(File.dirname(keep))
      FileUtils.cp(target, keep)
    end
    FileUtils.mkdir_p(File.dirname(target))
    FileUtils.cp(source, target)
    write_manifest(package)
    verify_package(package)
    puts "map-drop|package=#{File.basename(package)}|history=#{history}"
  end

  # map-report.txt: what the map now holds, what was decided in the Data
  # Editor, and the links still failing with nothing decided about them.
  def write_map_report(evidence, packages)
    data = File.join(@project_root, "data")
    read_json = lambda do |name|
      path = File.join(data, name)
      File.file?(path) ? JSON.parse(File.read(path)) : {}
    rescue JSON::ParserError
      {}
    end
    hand = read_json.call("travel-edge-overrides.json")["edges"] || []
    benches = read_json.call("travel-edge-overrides-issues.json")["edges"] || []
    supplement = read_json.call("travel-map-supplement.json")
    decisions = read_json.call("travel-map-decisions.json")["decisions"] || []
    decided_at = {}
    decisions.each do |decision|
      key = [decision["from"].to_i, decision["to"].to_i]
      decided_at[key] = decision["at"].to_s if decision["at"].to_s > decided_at[key].to_s
    end
    issues_path = File.join(@package_root, "logs", "map-issues.jsonl")
    open_problems = Hash.new { |hash, key| hash[key] = { "count" => 0 } }
    if File.file?(issues_path)
      File.foreach(issues_path) do |line|
        issue = JSON.parse(line) rescue next
        key = [issue["from"].to_i, issue["to"].to_i]
        next if decided_at.key?(key) && issue["ts"].to_s <= decided_at[key]
        problem = open_problems[key]
        problem["count"] += 1
        problem["command"] = issue["command"]
        problem["answer"] = issue["matched_text"].to_s.empty? ? issue["diagnostic"] : issue["matched_text"]
        problem["last"] = issue["ts"]
      end
    end
    lines = []
    lines << "GrayDR travel map report, #{Time.now.strftime('%Y-%m-%d %H:%M')}"
    lines << ""
    lines << "The map was rebuilt and put into: #{packages.map { |p| File.basename(p) }.join(', ')}"
    lines << "Restart GrayDR to use it."
    lines << ""
    lines << "The map now holds #{evidence['room_count']} rooms and #{evidence['edge_count']} links."
    lines << "Hand fixes applied: #{hand.count { |e| !e['benched'] }} (benched by hand: #{hand.count { |e| e['benched'] }})."
    lines << "Links benched after failing in play: #{benches.size}."
    lines << "Rooms learned from walks: #{(supplement['rooms'] || []).size}; links learned from walks: #{(supplement['edges'] || []).size}."
    lines << ""
    lines << "Decided in the Data Editor (newest first):"
    if decisions.empty?
      lines << "  nothing yet"
    else
      decisions.sort_by { |d| d["at"].to_s }.reverse.first(40).each do |decision|
        what = decision["kind"].to_s
        what += " with '#{decision['command']}'" if what == "fix" && decision["command"]
        lines << "  #{decision['at'].to_s[0, 16].tr('T', ' ')}  #{decision['from']} -> #{decision['to']}  #{what}"
      end
    end
    lines << ""
    lines << "Links still failing with nothing decided (most frequent first):"
    if open_problems.empty?
      lines << "  none"
    else
      open_problems.sort_by { |_, p| -p["count"] }.first(40).each do |(from, to), problem|
        lines << "  #{problem['count']} time(s)  #{from} -> #{to}  '#{problem['command']}'  the game said: #{problem['answer']}  (last #{problem['last'].to_s[0, 16].tr('T', ' ')})"
      end
      lines << "  Open the Data Editor, Map tab, Problems to decide these."
    end
    path = File.join(@package_root, "map-report.txt")
    File.write(path, lines.join("\r\n") + "\r\n")
    path
  end

  def verify_package(package = nil)
    if package.nil?
      abort "verify-package requires --package NAME" if @options[:package].nil? || @options[:package].empty?
      package = final_package_path
    end

    abort "Missing isolated package: #{package}" unless Dir.exist?(package)
    required = %W[EngineHost.exe EngineCtl.exe EngineDevLab.exe ENGINE_DEVLAB_REPORT.jsonl GrayDR.exe engine.yaml scripts/master-train.lua scripts/activities/burgle.lua scripts/lib/56-activities.lua plugins/platforms/qwindows.dll Qt5Sql.dll plugins/sqldrivers/qsqlite.dll LICENSE-PCRE2.txt LICENSE-rapidyaml-c4core.txt ENGINE_LAB_PACKAGE_MANIFEST.txt #{GAME_DATA_PACKAGE_RELATIVE_PATH} #{TRAVEL_PACK_PACKAGE_RELATIVE_PATH} #{TRAVEL_RESPONSES_PACKAGE_RELATIVE_PATH} #{TRAVEL_CROSSINGS_PACKAGE_RELATIVE_PATH}]
    missing = required.reject { |relative| File.file?(File.join(package, relative)) }
    abort "Package verification missing: #{missing.join(", ")}" unless missing.empty?
    forbidden = PACKAGE_EXCLUDED_DIRECTORIES.select { |name| Dir.exist?(File.join(package, name)) }
    abort "Package verification found excluded directories: #{forbidden.join(", ")}" unless forbidden.empty?

    manifest = File.join(package, "ENGINE_LAB_PACKAGE_MANIFEST.txt")
    rows = File.readlines(manifest, chomp: true).drop(4)
    listed = rows.map do |row|
      relative, bytes, sha256 = row.split("|", 3)
      abort "Malformed package manifest row: #{row}" if relative.nil? || bytes.nil? || sha256.nil?

      path = File.join(package, relative.tr("/", File::SEPARATOR))
      abort "Manifest file missing: #{relative}" unless File.file?(path)
      abort "Manifest size mismatch: #{relative}" unless File.size(path) == bytes.to_i
      abort "Manifest hash mismatch: #{relative}" unless Digest::SHA256.file(path).hexdigest == sha256

      relative
    end
    # Exclude the manifest by its RELATIVE name, not by comparing full-path
    # strings: glob can emit a path-form variant of the same file (seen
    # 2026-08-13, "manifest file set mismatch" with the manifest itself as
    # the extra file), and normalized relative paths are stable.
    actual = Dir.glob(File.join(package, "**", "*"), File::FNM_DOTMATCH)
                 .select { |path| File.file?(path) }
                 .map { |path| Pathname.new(path).relative_path_from(Pathname.new(package)).to_s.tr("\\", "/") }
                 .reject { |relative| relative == "ENGINE_LAB_PACKAGE_MANIFEST.txt" }
                 .uniq
                 .sort
    unless listed.sort == actual
      extra = actual - listed
      missing = listed - actual
      abort "Package manifest file set mismatch " \
            "(on disk but unlisted: #{extra.join(', ')}; " \
            "listed but absent: #{missing.join(', ')})"
    end
    puts "package-verify|#{package}|files=#{actual.length}|manifest=sha256-ok|excluded=ok"
  end

  def record_release
    abort "record-release is only supported on RYZEN" unless ENV.fetch("COMPUTERNAME", "").casecmp?("RYZEN")

    status_path = File.join(@source_root, "ENGINE_STATUS.md")
    readme_path = File.join(__dir__, "README.md")
    status = File.read(status_path, encoding: "UTF-8")
    updated_status = update_status_release(status)

    readme = File.read(readme_path, encoding: "UTF-8")
    updated_readme = update_readme_release_examples(readme)
    status_backup = "unchanged"
    readme_backup = "unchanged"
    if updated_status != status
      status_backup = backup_file_if_needed(
        status_path, "graydr-engine-lab-engine-status", ".md"
      )
      File.write(status_path, updated_status, mode: "w", encoding: "UTF-8")
    end
    if updated_readme != readme
      readme_backup = backup_file_if_needed(
        readme_path, "graydr-engine-lab-tooling-readme", ".md"
      )
      File.write(readme_path, updated_readme, mode: "w", encoding: "UTF-8")
    end
    puts "recorded-release|package=#{package_name}|status_backup=#{status_backup}|readme_backup=#{readme_backup}"
    commit_release_pointers(status_path, readme_path)
  end

  # The release pointers are written AFTER the commit gate's commit, so
  # every package used to leave two dirty files for a hand commit (wrinkle
  # 2026-09-07, fixed at the user's direction 2026-09-08): commit them here.
  def commit_release_pointers(*paths)
    root = git_repository_root
    relative = paths.map { |path| Pathname.new(File.expand_path(path)).relative_path_from(Pathname.new(root)).to_s.tr("\\", "/") }
                    .map { |rel| git_tracked_spelling(root, rel) || rel }
    dirty = dirty_worktree_lines(root).select { |line| relative.any? { |rel| line.include?(rel) } }
    return if dirty.empty?

    git_lines(root, "add", "--", *relative)
    Tempfile.create(["engine-lab-pointer-commit", ".txt"]) do |file|
      file.write("Docs: point ENGINE_STATUS and the tooling README at package #{package_name}\n")
      file.write("\n#{COMMIT_TRAILER}\n")
      file.flush
      git_lines(root, "commit", "--quiet", "-F", file.path, "--", *relative)
    end
    head = git_lines(root, "rev-parse", "--short", "HEAD").first
    puts "commit|#{head}|changes=#{dirty.size}|release pointers -> #{package_name}"
  end

  def update_status_release(status)
    package_windows = File.join(@package_root, package_name).tr("/", "\\")
    # Match the stable "Codex\work\graydr-engine-lab-package\<name>" suffix
    # regardless of drive/machine-root prefix, so this keeps working across
    # a project relocation instead of pinning to one machine's literal root.
    package_pattern = /`[^`]*Codex\\work\\graydr-engine-lab-package\\[^`]+`/
    updated = status.sub(package_pattern, "`#{package_windows}`")
    status_matches_package = status.include?("`#{package_windows}`")
    if updated == status && !status_matches_package
      abort "Could not locate validation package entry in ENGINE_STATUS.md"
    end
    updated = updated.sub(
      /Offline validation currently passes all \d+ registered Qt test targets/,
      "Offline validation currently passes all #{TEST_TARGETS.length} registered Qt test targets"
    )
    if @last_test_pass_count
      updated = updated.sub(/\(\d+ passed, 0 failed\)/,
                            "(#{@last_test_pass_count} passed, 0 failed)")
    end
    updated
  end

  def update_readme_release_examples(readme)
    updated = readme.gsub(/(--tree\s+)rebuild-[A-Za-z0-9._-]+-automation\b/) do
      "#{Regexp.last_match(1)}#{File.basename(build_tree)}"
    end
    updated.gsub(/(--package\s+)(\S+)/) do
      current_argument = Regexp.last_match(2)
      replacement = if current_argument.match?(/[\\\/:]/)
                      File.join(@package_root, package_name).tr("/", "\\")
                    else
                      package_name
                    end
      "#{Regexp.last_match(1)}#{replacement}"
    end
  end

  def backup_file(source, label, extension)
    FileUtils.mkdir_p(@backup_root)
    destination = unique_backup_path(label, extension)
    FileUtils.cp(source, destination)
    destination
  end

  def backup_file_if_needed(source, label, extension)
    state = git_backup_state(source)
    return "git-head" if state == "tracked-clean"

    existing = identical_backup(source, label, extension)
    return "existing:#{existing}" if existing

    backup_file(source, label, extension)
  end

  def unique_backup_path(label, extension)
    stamp = Time.now.strftime("%Y%m%d-%H%M%S")
    counter = 0
    loop do
      suffix = counter.zero? ? "" : "-#{counter}"
      candidate = File.join(@backup_root, "#{label}-#{stamp}#{suffix}#{extension}")
      return candidate unless File.exist?(candidate) || File.exist?("#{candidate}.incomplete")

      counter += 1
    end
  end

  def backup_files(paths)
    abort "backup-files requires one or more file paths" if paths.empty?

    project_path = Pathname.new(File.realpath(@project_root))
    paths.each do |path|
      source = File.realpath(File.expand_path(path, @project_root))
      source_path = Pathname.new(source)
      relative = source_path.relative_path_from(project_path).to_s
      if relative == ".." || relative.start_with?("..#{File::SEPARATOR}")
        abort "Refusing to back up a file outside #{@project_root}: #{source}"
      end
      abort "Backup source is not a file: #{source}" unless File.file?(source)

      if generated_backup_artifact?(source)
        puts "backup-skip|source=#{source}|reason=generated-artifact"
        next
      end

      state = git_backup_state(source)
      if state == "tracked-clean"
        puts "backup-skip|source=#{source}|reason=tracked-clean"
        next
      end

      extension = File.extname(source)
      label_path = extension.empty? ? relative : relative.delete_suffix(extension)
      label = label_path.gsub(/[^A-Za-z0-9._-]+/, "__")
      if (existing = identical_backup(source, label, extension))
        puts "backup-skip|source=#{source}|reason=identical-backup|existing=#{existing}|state=#{state}"
        next
      end

      destination = backup_file(source, label, extension)
      puts "backup|source=#{source}|destination=#{destination}|state=#{state}"
    end
  rescue Errno::ENOENT => error
    abort "Backup source does not exist: #{error.message}"
  end

  def backup_worktree(arguments)
    abort "backup-worktree does not accept file paths" unless arguments.empty?

    git_root = git_repository_root
    FileUtils.mkdir_p(@backup_root)
    destination = unique_backup_path("graydr-engine-lab-worktree", "")
    staging = "#{destination}.incomplete"
    FileUtils.mkdir_p(staging)

    bundle = File.join(staging, "repository.bundle")
    _stdout, stderr, status = Open3.capture3(
      "git", "-C", git_root, "bundle", "create", bundle, "--all"
    )
    abort "Could not create Git bundle: #{stderr.strip}" unless status.success?

    patch, stderr, status = Open3.capture3(
      "git", "-C", git_root, "diff", "--binary", "HEAD", "--"
    )
    abort "Could not capture working-tree patch: #{stderr.strip}" unless status.success?
    File.binwrite(File.join(staging, "working-tree.patch"), patch)

    porcelain, stderr, status = Open3.capture3(
      "git", "-C", git_root, "status", "--porcelain=v1", "--untracked-files=all"
    )
    abort "Could not capture Git status: #{stderr.strip}" unless status.success?
    File.write(File.join(staging, "status.txt"), porcelain, mode: "w", encoding: "UTF-8")

    copied = []
    changed_files([]).each do |source|
      next unless File.file?(source)

      relative = Pathname.new(source).relative_path_from(Pathname.new(git_root)).to_s
      target = File.join(staging, "files", relative)
      FileUtils.mkdir_p(File.dirname(target))
      FileUtils.cp(source, target)
      copied << relative.tr("\\", "/")
    end

    external = []
    EXTERNAL_PROJECT_STATE_PATHS.each do |relative|
      source = File.join(@project_root, relative)
      next unless File.exist?(source)

      target = File.join(staging, "project-state", relative)
      FileUtils.mkdir_p(File.dirname(target))
      File.directory?(source) ? FileUtils.cp_r(source, target) : FileUtils.cp(source, target)
      external << relative
    end

    head, stderr, status = Open3.capture3("git", "-C", git_root, "rev-parse", "HEAD")
    abort "Could not record Git HEAD: #{stderr.strip}" unless status.success?
    manifest = {
      "created_at" => Time.now.iso8601,
      "git_root" => git_root,
      "head" => head.strip,
      "copied_files" => copied.sort,
      "external_project_state" => external.sort
    }
    File.write(File.join(staging, "manifest.json"), JSON.pretty_generate(manifest) + "\n",
               mode: "w", encoding: "UTF-8")

    _stdout, stderr, status = Open3.capture3(
      "git", "-C", git_root, "bundle", "verify", bundle
    )
    abort "Git bundle verification failed: #{stderr.strip}" unless status.success?

    File.rename(staging, destination)
    puts "backup-worktree|destination=#{destination}|files=#{copied.length}|bundle=verified"
    # Backup-gate marker (2026-08-31): the Claude-side PreToolUse hook
    # refuses source modifications unless this marker is fresh. Written
    # ONLY after the bundle verified above.
    File.write("D:/LUABackup/backup-marker.json", JSON.generate(
      timestamp: Time.now.iso8601, destination: destination,
      files: copied.length
    ), mode: "w", encoding: "UTF-8")
    destination
  end

  # Per-package source snapshot (user directive 2026-08-26): every package
  # promotion records the exact source state, tagged with the package name,
  # under D:\LUABackup\source-snapshots\<package>\ so any two builds can
  # always be diffed (the 2026-08-26 logging hunt had no per-build source
  # record and paid for it). No history bundle: HEAD sha + binary patch +
  # copies of every modified/untracked source file reconstruct the tree and
  # diff directly. Fail-closed: a promotion aborts if its snapshot fails.
  def snapshot_source(package_directory_name)
    git_root = git_repository_root
    snapshot_root = File.join(@backup_root, "source-snapshots")
    FileUtils.mkdir_p(snapshot_root)
    destination = File.join(snapshot_root, package_directory_name)
    if Dir.exist?(destination)
      destination = "#{destination}-resnap-#{Time.now.strftime('%Y%m%d-%H%M%S')}"
    end
    staging = "#{destination}.incomplete"
    FileUtils.rm_rf(staging)
    FileUtils.mkdir_p(staging)

    head, stderr, status = Open3.capture3(
      "git", "-C", git_root, "rev-parse", "HEAD"
    )
    abort "Source snapshot: could not record Git HEAD: #{stderr.strip}" unless status.success?

    patch, stderr, status = Open3.capture3(
      "git", "-C", git_root, "diff", "--binary", "HEAD", "--"
    )
    abort "Source snapshot: could not capture working-tree patch: #{stderr.strip}" unless status.success?
    File.binwrite(File.join(staging, "working-tree.patch"), patch)

    porcelain, stderr, status = Open3.capture3(
      "git", "-C", git_root, "status", "--porcelain=v1", "--untracked-files=all"
    )
    abort "Source snapshot: could not capture Git status: #{stderr.strip}" unless status.success?
    File.write(File.join(staging, "status.txt"), porcelain, mode: "w", encoding: "UTF-8")

    copied = []
    changed_files([]).each do |source|
      next unless File.file?(source)

      relative = Pathname.new(source).relative_path_from(Pathname.new(git_root)).to_s
      target = File.join(staging, "files", relative)
      FileUtils.mkdir_p(File.dirname(target))
      FileUtils.cp(source, target)
      copied << relative.tr("\\", "/")
    end

    manifest = {
      "created_at" => Time.now.iso8601,
      "package" => package_directory_name,
      "git_root" => git_root,
      "head" => head.strip,
      "copied_files" => copied.sort
    }
    File.write(File.join(staging, "manifest.json"), JSON.pretty_generate(manifest) + "\n",
               mode: "w", encoding: "UTF-8")

    File.rename(staging, destination)
    puts "source-snapshot|destination=#{destination}|files=#{copied.length}|head=#{head.strip[0, 12]}"
    destination
  end

  def generated_backup_artifact?(source)
    return true if path_within_root?(source, @build_root)

    path_within_root?(source, @package_root) &&
      GENERATED_BACKUP_EXTENSIONS.include?(File.extname(source).downcase)
  end

  # Git's own spelling of a repository path, or nil when git does not
  # track it. Since the Git root moved up to the whole project folder
  # (2026-09-25) the tool's "Codex/work" spelling reaches git, whose index
  # says "Codex/Work"; git pathspecs are case-sensitive, so a plain path
  # misses the tracked file ("pathspec did not match": every
  # finalize-package ended exit 1; backup-files took clean tracked files
  # for untracked). ls-files with :(icase) answers the index spelling.
  def git_tracked_spelling(root, relative)
    stdout, stderr, status = Open3.capture3(
      "git", "-C", root, "ls-files", "--full-name", "--", ":(icase)#{relative}"
    )
    abort "Could not inspect Git tracking for #{relative}: #{stderr.strip}" unless status.success?

    stdout.lines.map(&:strip).find { |line| line.casecmp?(relative) }
  end

  def git_backup_state(source)
    git_root = git_repository_root
    relative = relative_path_within(source, git_root)
    return "outside-git" unless relative

    relative = git_tracked_spelling(git_root, relative.tr("\\", "/"))
    return "untracked" unless relative

    stdout, stderr, status = Open3.capture3(
      "git", "-C", git_root, "status", "--porcelain=v1", "--untracked-files=no", "--", relative
    )
    abort "Could not inspect Git state for #{source}: #{stderr.strip}" unless status.success?

    stdout.strip.empty? ? "tracked-clean" : "tracked-dirty"
  end

  def identical_backup(source, label, extension)
    return nil unless Dir.exist?(@backup_root)

    candidates = Dir.glob(File.join(@backup_root, "#{label}-*#{extension}"))
                    .select { |path| File.file?(path) && File.size(path) == File.size(source) }
                    .sort_by { |path| File.mtime(path) }
                    .reverse
    return nil if candidates.empty?

    source_digest = Digest::SHA256.file(source).hexdigest
    candidates.find { |path| Digest::SHA256.file(path).hexdigest == source_digest }
  end

  def relative_path_within(path, root)
    relative = Pathname.new(File.realpath(path))
                       .relative_path_from(Pathname.new(File.realpath(root))).to_s
    return nil if relative == ".." || relative.start_with?("..#{File::SEPARATOR}")

    relative
  rescue Errno::ENOENT
    nil
  end

  def path_within_root?(path, root)
    expanded_path = File.expand_path(path).tr("\\", "/").downcase
    expanded_root = File.expand_path(root).tr("\\", "/").sub(%r{/+\z}, "").downcase
    expanded_path == expanded_root || expanded_path.start_with?("#{expanded_root}/")
  end

  def process_alive?(pid)
    Process.kill(0, pid)
    true
  rescue Errno::ESRCH
    false
  end

  def run_logged(label, log_path, environment, *argv, chdir:)
    stdout, stderr, status = Open3.capture3(environment, *argv, chdir: chdir)
    File.write(log_path, stdout)
    File.open(log_path, "ab") { |file| file.write(stderr) unless stderr.empty? }
    abort "#{label} failed with exit #{status.exitstatus}; see #{log_path}" unless status.success?
  end
end

if $PROGRAM_NAME == __FILE__
  options = { jobs: 2, target_jobs: 2, tree: nil, target: nil, scripts_root: nil,
              profiles_root: nil, data_root: nil, map_root: nil,
              live_safe: false, dedicated: false }
  OptionParser.new do |parser|
    parser.banner = "Usage: engine_lab_tool.rb [options] command"
    parser.on("--tree NAME", "Build tree name under Codex/work/graydr-engine-lab-build") { |value| options[:tree] = value }
    parser.on("--package NAME", "Package name under Codex/work/graydr-engine-lab-package") { |value| options[:package] = value }
    parser.on("--target NAME[,NAME]", "One or more comma-separated test targets") { |value| options[:target] = value }
    parser.on("--scripts-root PATH", "Ruby script corpus for script-api-audit") { |value| options[:scripts_root] = value }
    parser.on("--profiles-root PATH", "Profile corpus for configuration-corpus-audit") { |value| options[:profiles_root] = value }
    parser.on("--data-root PATH", "Data corpus for configuration-corpus-audit") { |value| options[:data_root] = value }
    parser.on("--map-root PATH", "DR map file or directory for map-corpus-audit") { |value| options[:map_root] = value }
    parser.on("--target-jobs COUNT", Integer, "Concurrent independent targets (default: 2, maximum: 8)") { |value| options[:target_jobs] = value }
    parser.on("-j", "--jobs COUNT", Integer, "MinGW make parallel jobs (default: 2)") { |value| options[:jobs] = value }
    parser.on("--live-safe", "DISABLED (user directive 2026-08-26): accepted but ignored; builds always run at full speed") { options[:live_safe] = true }
    parser.on("--dedicated", "Use the measured RYZEN 6-target/4-make-worker preset") { options[:dedicated] = true }
    parser.on("--commit MESSAGE", "Commit the dirty worktree with this one-line reason before package/hot-drop (user rule 2026-09-01: a finished fix is a committed fix)") { |value| options[:commit] = value }
    parser.on("--keep COUNT", Integer, "prune-packages: newest packages to keep (default: 3)") { |value| options[:keep] = value }
    parser.on("--dry-run", "prune-packages: list what would be removed without removing it") { options[:dry_run] = true }
    parser.on("--remove NAME", "prune-packages: remove exactly this package (refused if running or a launcher points at it)") { |value| options[:remove] = value }
    parser.on("-h", "--help", "Show this help") { puts parser; exit }
  end.parse!

  command = ARGV.shift || "all"
  EngineLabTool.new(options).run(command, ARGV)
end
