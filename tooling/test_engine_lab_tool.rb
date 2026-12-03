#!/usr/bin/env ruby

require "minitest/autorun"
require "rbconfig"
require "tmpdir"

require_relative "engine_lab_tool"

class StageFailure < StandardError; end

class RecordingEngineLabTool < EngineLabTool
  attr_reader :events

  def initialize(package: nil, fail_at: nil)
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: package)
    @events = []
    @fail_at = fail_at
  end

private

  def stage(name, detail = nil)
    @events << (detail.nil? ? name : [name, detail])
    raise StageFailure, name.to_s if @fail_at == name
  end

  def doctor = stage(:doctor)
  def run_tool_tests = stage(:tool_tests)
  def run_script_api_audit = stage(:script_api_audit)
  def run_configuration_corpus_audit = stage(:configuration_corpus_audit)
  def run_map_corpus_audit = stage(:map_corpus_audit)
  def run_map_action_inventory = stage(:map_action_inventory)
  def build_targets(targets) = stage(:build, targets)
  def run_tests(targets = nil) = stage(:tests, targets)
  def run_game_data_pack_smoke = stage(:game_data_pack_smoke)
  def run_map_pack_smoke = stage(:map_pack_smoke)
  def run_map_runtime_smoke = stage(:map_runtime_smoke)
  def run_devlab = stage(:devlab)
  def run_devlab_scale = stage(:devlab_scale)
  def gui_smoke = stage(:gui_smoke)
  def require_clean_worktree(command_name) = stage(:commit_gate, command_name)
  def finalize_package = stage(:finalize_package)
end

class FinalizeRecordingTool < EngineLabTool
  attr_reader :events

  def initialize(fail_at: nil)
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: "engine-lab-tool-test")
    @events = []
    @fail_at = fail_at
  end

  def exercise_finalize
    send(:finalize_package)
  end

private

  def package_stage
    @events << [:stage, "incomplete"]
    "incomplete"
  end

  def bridge_smoke(path = nil)
    @events << [:bridge, path]
    raise StageFailure, "bridge" if @fail_at == :bridge
  end

  def verify_package(path = nil)
    @events << [:verify, path]
  end

  def promote_package(path)
    @events << [:promote, path]
    "final"
  end

  def record_release
    @events << :record
  end

  # Never the real prune: until 2026-09-26 this ran prune_packages against
  # the REAL package folder on every test-tool run (it removed packages
  # 205933 and 061321 that night).
  def prune_packages
    @events << :prune
  end

  # Never the real manual build either: it writes C:/GrayDRmanual and pushes.
  def build_manual(push: false, strict: true)
    @events << [:manual, push, strict]
  end
end

class EarlyExitGuiTool < EngineLabTool
  def initialize
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: nil)
  end

  def exercise_gui_smoke
    send(:gui_smoke)
  end

private

  def gui_executable = ENV.fetch("COMSPEC", "C:\\Windows\\System32\\cmd.exe")
  def gui_smoke_arguments(*) = ["/d", "/c", "exit", "1"]
  # Windows can take longer than 50 ms merely to schedule cmd.exe while the
  # parallel MinGW gate is busy. Give the deliberately exiting child enough
  # time to run so this tests exit detection rather than scheduler latency.
  def gui_smoke_wait_seconds = 1.0
  def runtime_environment = {}
end

class DevLabCommandTool < EngineLabTool
  def initialize
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: nil)
  end

  def exercise(executable, arguments)
    send(:run_devlab_command, executable, arguments)
  end

private

  def runtime_environment = {}
end

class DevLabStressTool < EngineLabTool
  attr_reader :calls

  def initialize
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: nil)
    @calls = 0
  end

  def exercise(launches, connections: 6, messages: 100)
    @expected_arguments = ["load", "--connections", connections.to_s,
                           "--messages", messages.to_s]
    send(:run_devlab_load_stress, "fake-devlab", launches,
         connections: connections, messages: messages)
  end

private

  def run_devlab_command(_executable, arguments)
    @calls += 1
    raise "unexpected load arguments: #{arguments.inspect}" unless arguments == @expected_arguments
    rates = [120, 80, 100]
    { "operation" => "load", "status" => "ok",
      "connections" => arguments.fetch(2).to_i,
      "messages_per_connection" => arguments.fetch(4).to_i,
      "bytes_per_second" => rates.fetch(@calls - 1),
      "elapsed_ms" => @calls * 10 }
  end
end

class DevLabScaleTool < EngineLabTool
  attr_reader :arguments

  def initialize(root)
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: nil)
    @arguments = []
    @build_root = root
  end

  def exercise
    send(:run_devlab_scale)
  end

private

  def devlab_executable = "fake-devlab"

  def run_devlab_command(_executable, arguments)
    @arguments << arguments
    if arguments.first == "memory"
      { "operation" => "memory", "status" => "ok", "states" => 64,
        "private_bytes_delta" => 6400 }
    else
      { "operation" => "load", "status" => "ok", "connections" => 64,
        "messages_per_connection" => 100, "bytes_per_second" => 6400,
        "elapsed_ms" => 25 }
    end
  end
end

class ToolHarnessDiscoveryTest < Minitest::Test
  def test_discovers_orchestrator_and_live_validation_harnesses
    tool = EngineLabTool.new(
      jobs: 2, target_jobs: 2, tree: "tool-test", target: nil,
      scripts_root: nil, package: nil
    )
    names = tool.send(:tooling_test_files).map { |path| File.basename(path) }

    assert_includes names, "test_engine_lab_tool.rb"
    assert_includes names, "test_workflow_live_validation.rb"
    assert_includes names, "test_skills_live_validation.rb"
  end
end

class ConcurrentBuildTool < EngineLabTool
  attr_reader :finished, :maximum_active, :started

  def initialize(target_jobs:, fail_target: nil)
    super(jobs: 1, target_jobs: target_jobs, tree: "tool-test", target: nil,
          scripts_root: nil, package: nil)
    @active = 0
    @fail_target = fail_target
    @finished = []
    @maximum_active = 0
    @mutex = Mutex.new
    @started = []
    @started_cv = ConditionVariable.new
  end

  def exercise(targets)
    send(:build_targets, targets)
  end

private

  def build_target(target)
    @mutex.synchronize do
      @active += 1
      @maximum_active = [@maximum_active, @active].max
      @started << target
      @started_cv.broadcast
    end
    if target == @fail_target
      # Deterministic ordering (raw sleeps flaked under load 2026-08-30):
      # the failing build must not complete until the other worker has
      # actually dequeued its in-flight target — otherwise the assertion
      # races the thread scheduler. Bounded wait; a deadlock is impossible.
      deadline = Time.now + 5
      @mutex.synchronize do
        while @started.size < 2 && Time.now < deadline
          @started_cv.wait(@mutex, 0.05)
        end
      end
      raise StageFailure, target
    end
    sleep 0.08

    @mutex.synchronize { @finished << target }
  ensure
    @mutex.synchronize { @active -= 1 }
  end
end

class ChangedRecordingTool < EngineLabTool
  attr_reader :events

  def initialize(fail_at: nil)
    super(jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: nil)
    @events = []
    @fail_at = fail_at
  end

  def exercise(plan)
    send(:run_changed_validation, plan)
  end

private

  def stage(name, detail = nil)
    @events << (detail.nil? ? name : [name, detail])
    raise StageFailure, name.to_s if @fail_at == name
  end

  def doctor = stage(:doctor)
  def run_tool_tests = stage(:tool_tests)
  def run_script_api_audit = stage(:script_api_audit)
  def run_configuration_corpus_audit = stage(:configuration_corpus_audit)
  def run_map_corpus_audit = stage(:map_corpus_audit)
  def run_map_action_inventory = stage(:map_action_inventory)
  def build_targets(targets) = stage(:build, targets)
  def run_tests(targets) = stage(:tests, targets)
  def run_game_data_pack_smoke = stage(:game_data_pack_smoke)
  def run_map_pack_smoke = stage(:map_pack_smoke)
  def run_devlab = stage(:devlab)
  def gui_smoke = stage(:gui_smoke)
end

class EngineLabToolTest < Minitest::Test
  CORE_TARGETS = EngineLabTool::ENGINE_TARGETS +
                 EngineLabTool::DEVLAB_TARGETS +
                 EngineLabTool::GAME_DATA_TOOL_TARGETS +
                 EngineLabTool::MAP_PACK_TOOL_TARGETS +
                 EngineLabTool::TEST_TARGETS

  def expected_validation_events
    [
      :doctor,
      :tool_tests,
      :script_api_audit,
      :configuration_corpus_audit,
      :map_corpus_audit,
      :map_action_inventory,
      [:build, CORE_TARGETS],
      :tests,
      :game_data_pack_smoke,
      :map_pack_smoke,
      :devlab,
      [:build, ["gui"]],
      :gui_smoke
    ]
  end

  def test_uses_dedicated_ryzen_backup_root
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )

    assert_equal "D:/LUABackup", tool.instance_variable_get(:@backup_root)
  end

  def test_backup_files_skips_clean_tracked_files_and_deduplicates_dirty_files
    with_backup_git_project do |tool, repo, backup_root, _project_root|
      tracked = File.join(repo, "tracked.txt")

      clean_output, = capture_io { tool.send(:backup_files, [tracked]) }
      assert_includes clean_output, "reason=tracked-clean"
      assert_empty Dir.children(backup_root)

      File.write(tracked, "dirty\n")
      first_output, = capture_io { tool.send(:backup_files, [tracked]) }
      assert_includes first_output, "state=tracked-dirty"
      assert_equal 1, Dir.children(backup_root).length

      second_output, = capture_io { tool.send(:backup_files, [tracked]) }
      assert_includes second_output, "reason=identical-backup"
      assert_equal 1, Dir.children(backup_root).length
    end
  end

  def test_backup_files_copies_untracked_files_and_skips_generated_package_binaries
    with_backup_git_project do |tool, repo, backup_root, project_root|
      untracked = File.join(repo, "new-source.cpp")
      File.write(untracked, "// new\n")
      output, = capture_io { tool.send(:backup_files, [untracked]) }
      assert_includes output, "state=untracked"

      external = File.join(project_root, "HANDOFF.md")
      File.write(external, "project state\n")
      output, = capture_io { tool.send(:backup_files, [external]) }
      assert_includes output, "state=outside-git"

      package_root = File.join(project_root, "package")
      FileUtils.mkdir_p(package_root)
      executable = File.join(package_root, "GrayDR.exe")
      File.binwrite(executable, "generated")
      output, = capture_io { tool.send(:backup_files, [executable]) }
      assert_includes output, "reason=generated-artifact"
      assert_equal 2, Dir.children(backup_root).length
    end
  end

  def test_git_paths_use_the_index_spelling_regardless_of_case
    # Live 2026-09-26: the Git root moved up to the whole project folder;
    # the tool spells "Codex/work" while git's index says "Codex/Work".
    # The release-pointer commit died on "pathspec did not match" (every
    # finalize-package exit 1) and backup-files took clean tracked files
    # for untracked ones.
    with_backup_git_project do |tool, repo, backup_root, _project_root|
      FileUtils.mkdir_p(File.join(repo, "Work"))
      File.write(File.join(repo, "Work", "status.md"), "committed\n")
      run_git!(repo, "add", "Work/status.md")
      run_git!(repo, "commit", "--quiet", "-m", "status")
      lower = File.join(repo, "work", "status.md")

      clean_output, = capture_io { tool.send(:backup_files, [lower]) }
      assert_includes clean_output, "reason=tracked-clean"
      assert_empty Dir.children(backup_root)

      File.write(lower, "pointer\n")
      tool.instance_variable_set(:@resolved_package_name, "engine-lab-test")
      output, = capture_io { tool.send(:commit_release_pointers, lower) }
      assert_includes output, "release pointers -> engine-lab-test"
      status, = Open3.capture3("git", "-C", repo, "status", "--porcelain=v1")
      assert_empty status.strip
    end
  end

  def test_backup_worktree_captures_history_patch_status_and_changed_files
    with_backup_git_project do |tool, repo, backup_root, project_root|
      File.write(File.join(repo, "tracked.txt"), "dirty\n")
      File.write(File.join(repo, "new-source.cpp"), "// new\n")
      File.write(File.join(project_root, "HANDOFF.md"), "current state\n")

      output, = capture_io { tool.send(:backup_worktree, []) }
      assert_includes output, "bundle=verified"
      snapshot = Dir.glob(File.join(backup_root, "graydr-engine-lab-worktree-*")).fetch(0)
      assert File.file?(File.join(snapshot, "repository.bundle"))
      assert File.file?(File.join(snapshot, "working-tree.patch"))
      assert File.file?(File.join(snapshot, "status.txt"))
      assert File.file?(File.join(snapshot, "files", "tracked.txt"))
      assert File.file?(File.join(snapshot, "files", "new-source.cpp"))
      assert_equal "current state\n",
                   File.read(File.join(snapshot, "project-state", "HANDOFF.md"))
      assert_includes File.read(File.join(snapshot, "working-tree.patch")), "dirty"
    end
  end

  # Commit gate (user rule 2026-09-01): package and hot-drop refuse a
  # dirty worktree; --commit "reason" commits everything first.
  def test_clean_worktree_gate_refuses_dirty_tree_without_commit_message
    with_backup_git_project do |tool, repo, _backup_root, _project_root|
      File.write(File.join(repo, "tracked.txt"), "dirty\n")
      File.write(File.join(repo, "new-source.cpp"), "// new\n")
      error = assert_raises(SystemExit) do
        capture_io { tool.send(:require_clean_worktree, "hot-drop") }
      end
      refute error.success?
      assert_equal 2, tool.send(:dirty_worktree_lines, repo).size
    end
  end

  def test_clean_worktree_gate_commits_with_message_then_passes
    with_backup_git_project do |tool, repo, _backup_root, _project_root|
      File.write(File.join(repo, "tracked.txt"), "dirty\n")
      File.write(File.join(repo, "new-source.cpp"), "// new\n")
      tool.instance_variable_get(:@options)[:commit] =
        "Fix the thing\n\nLonger explanation."
      output, = capture_io { tool.send(:require_clean_worktree, "package") }
      assert_includes output, "commit|"
      assert_includes output, "changes=2"
      assert_empty tool.send(:dirty_worktree_lines, repo)
      stdout, = Open3.capture3("git", "-C", repo, "log", "-1", "--format=%s%n%b")
      assert_includes stdout, "Fix the thing"
      assert_includes stdout, "Longer explanation."
      assert_includes stdout, "Co-Authored-By: Claude Fable 5.1"
      # A clean tree passes silently, with or without a message.
      output, = capture_io { tool.send(:require_clean_worktree, "package") }
      assert_empty output
    end
  end

  def test_pcre2_limit_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-pcre2-limits"
  end

  def test_master_launcher_points_at_the_promoted_package
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    content = tool.send(:engine_lab_launcher_content,
                        "engine-lab-9.9.9-example-20260101")
    assert_includes content,
                    'set "ENGINE_LAB_DIR=%~dp0engine-lab-9.9.9-example-20260101"'
    assert_includes content, 'cd /d "%~dp0"'
    assert_includes content, 'start "" "%ENGINE_LAB_DIR%\\GrayDR.exe" ' \
                             '--profile default --profile-root "%~dp0profiles"'
    refute_includes content, "\r", "CRLF conversion happens at write time"
  end

  def test_prune_plan_keeps_newest_launcher_and_running_packages_only
  Dir.mktmpdir do |root|
    %w[engine-lab-a engine-lab-b engine-lab-c engine-lab-d engine-lab-e profiles].each_with_index do |name, index|
      path = File.join(root, name)
      FileUtils.mkdir_p(path)
      stamp = Time.now - (600 - index * 60)
      File.utime(stamp, stamp, path)
    end
    FileUtils.mkdir_p(File.join(root, "engine-lab-z.incomplete-20260101-000000-1"))
    File.write(File.join(root, "Launch Engine Lab.cmd"),
               "set \"ENGINE_LAB_DIR=%~dp0engine-lab-b\"\n")
    tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                             scripts_root: nil, package: nil)
    tool.instance_variable_set(:@package_root, root)
    plan = tool.send(:prune_plan, 2, ["engine-lab-a"])
    kept = plan[:keep].map { |path| File.basename(path) }.sort
    removed = plan[:remove].map { |path| File.basename(path) }.sort
    assert_equal %w[engine-lab-a engine-lab-b engine-lab-d engine-lab-e], kept
    assert_equal %w[engine-lab-c engine-lab-z.incomplete-20260101-000000-1], removed
    refute_includes removed, "profiles"
  end
end

def test_prune_orders_by_the_build_stamp_in_the_name_not_folder_mtime
  # Live 2026-09-26: a hot-drop into engine-lab-20260922-185550 made its
  # folder look newest; a keep-3 prune kept it and removed two of that
  # day's packages.
  Dir.mktmpdir do |root|
    names = %w[engine-lab-20260922-185550 engine-lab-20260925-061321
               engine-lab-20260925-205933 engine-lab-20260926-032106
               engine-lab-20260926-035436]
    names.each_with_index do |name, index|
      FileUtils.mkdir_p(File.join(root, name))
      stamp = Time.now - (600 - index * 60)
      File.utime(stamp, stamp, File.join(root, name))
    end
    touched = Time.now + 60
    File.utime(touched, touched, File.join(root, "engine-lab-20260922-185550"))
    tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                             scripts_root: nil, package: nil)
    tool.instance_variable_set(:@package_root, root)
    plan = tool.send(:prune_plan, 3, [])
    assert_equal %w[engine-lab-20260925-205933 engine-lab-20260926-032106 engine-lab-20260926-035436],
                 plan[:keep].map { |path| File.basename(path) }.sort
    assert_equal %w[engine-lab-20260922-185550 engine-lab-20260925-061321],
                 plan[:remove].map { |path| File.basename(path) }.sort
  end
end

def test_prune_remove_takes_exactly_the_named_package_and_refuses_protected_ones
  Dir.mktmpdir do |root|
    %w[engine-lab-old engine-lab-live engine-lab-launched].each do |name|
      FileUtils.mkdir_p(File.join(root, name))
    end
    File.write(File.join(root, "Launch Engine Lab.cmd"),
               "set \"ENGINE_LAB_DIR=%~dp0engine-lab-launched\"\n")
    build = lambda do |name|
      tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                               scripts_root: nil, package: nil, remove: name)
      tool.instance_variable_set(:@package_root, root)
      tool.define_singleton_method(:running_package_names) { ["engine-lab-live"] }
      tool
    end

    assert_raises(SystemExit) { capture_io { build.call("engine-lab-live").send(:prune_packages) } }
    assert_raises(SystemExit) { capture_io { build.call("engine-lab-launched").send(:prune_packages) } }
    assert_raises(SystemExit) { capture_io { build.call("profiles").send(:prune_packages) } }
    output, = capture_io { build.call("engine-lab-old").send(:prune_packages) }
    assert_includes output, "prune|remove|engine-lab-old"
    assert_equal %w[engine-lab-launched engine-lab-live],
                 Dir.children(root).select { |n| n.start_with?("engine-lab-") }.sort
  end
end

def test_any_program_running_from_a_package_protects_it
  # Live 2026-09-26: AccountBoard.exe was running from the stale package;
  # only GrayDR/EngineHost counted as running, so --remove deleted the
  # folder under it. Any program started from a package must count.
  Dir.mktmpdir do |root|
    package = File.join(root, "engine-lab-inuse")
    FileUtils.mkdir_p(package)
    program = File.join(package, "Board.exe")
    FileUtils.cp(File.join(ENV.fetch("SystemRoot", "C:/Windows"), "System32", "PING.EXE"), program)
    pid = Process.spawn(program, "-n", "20", "127.0.0.1", out: File::NULL, err: File::NULL)
    begin
      sleep 0.5
      tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                               scripts_root: nil, package: nil, remove: "engine-lab-inuse")
      tool.instance_variable_set(:@package_root, root)
      assert_includes tool.send(:running_package_names), "engine-lab-inuse"
      assert_raises(SystemExit) { capture_io { tool.send(:prune_packages) } }
      assert File.exist?(program)
    ensure
      Process.kill("KILL", pid) rescue nil
      Process.wait(pid) rescue nil
    end
  end
end

def test_lich_rooms_table_maps_uids_to_lich_numbers_and_skips_uid_zero
    Dir.mktmpdir do |root|
      source = File.join(root, "map-1.json")
      File.write(source, JSON.generate([
        { "id" => 1900, "uid" => [19104], "wayto" => {}, "timeto" => {} },
        { "id" => 19276, "uid" => [2014101, 2014101], "wayto" => {}, "timeto" => {} },
        { "id" => 5, "uid" => [0], "wayto" => {}, "timeto" => {} },
        { "id" => 6, "uid" => [777], "wayto" => {}, "timeto" => {} },
        { "id" => 7, "uid" => ["777"], "wayto" => {}, "timeto" => {} },
        { "id" => 8, "wayto" => {}, "timeto" => {} }
      ]))
      output = File.join(root, "out", "lich-rooms.lua")
      tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                               scripts_root: nil, package: nil)
      capture_io { tool.send(:build_lich_rooms, source, output) }
      text = File.read(output)
      assert_includes text, "[19104] = 1900,"
      assert_includes text, "[2014101] = 19276,"
      assert_includes text, "[777] = { 6, 7 },"
      refute_includes text, "[0]"
      assert_match(/\A-- GENERATED/, text)
      assert_equal 3, text.scan(/^  \[/).length
    end
  end

  def test_lua_output_safety_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-lua-output-safety"
  end

  def test_configuration_studio_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-configuration-studio"
  end

  def test_user_yaml_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-user-yaml"
  end

  def test_user_configuration_store_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-user-configuration-store"
  end

  def test_user_configuration_service_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-user-configuration-service"
  end

  def test_configuration_lua_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-configuration-lua"
  end

  def test_skills_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-skills"
    assert_includes EngineLabTool::TEST_TARGETS, "engine-skills-parser"
    assert_includes EngineLabTool::TEST_TARGETS, "engine-skills-scale"
  end

  def test_user_configuration_studio_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-user-configuration-studio"
  end

  def test_game_data_contract_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-contract"
  end

  def test_game_data_pack_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-pack"
  end

  def test_game_data_cache_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-cache"
  end

  def test_game_data_lua_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-lua"
  end

  def test_game_data_runtime_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-runtime"
  end

  def test_game_data_sqlite_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-game-data-sqlite"
  end

  def test_lua_native_allocation_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-lua-native-allocation"
  end

  def test_lua_native_cpu_safety_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-lua-native-cpu-safety"
  end

  def test_response_history_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-response-history"
  end

  def test_response_watch_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-response-watch"
  end

  def test_lua_file_safety_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-lua-file-safety"
  end

  def test_lua_timer_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-lua-timer"
  end

  def test_configuration_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-configuration"
  end

  def test_state_projection_safety_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-state-projection-safety"
  end

  def test_travel_graph_harness_is_in_the_offline_matrix
    assert_includes EngineLabTool::TEST_TARGETS, "engine-travel-graph"
  end

  def test_pcre2_generated_config_enables_16_bit_unicode_without_jit
    EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    ).tap do |configured_tool|
      source_root = configured_tool.instance_variable_get(:@pcre2_source_root)
      source = File.read(File.join(source_root, "src", "config.h.generic"), encoding: "UTF-8")
      configured = configured_tool.send(:pcre2_config_content, source)
      assert_includes configured, "#define SUPPORT_PCRE2_16 1"
      assert_includes configured, "#define SUPPORT_UNICODE 1"
      assert_includes configured, "#define HAVE_WINDOWS_H 1"
      assert_includes configured, "/* #undef SUPPORT_JIT */"
    end
  end

  def test_rapidyaml_dependency_is_pinned_and_passed_to_qmake
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )

    assert_equal "0.16.0", EngineLabTool::RYML_VERSION
    assert_equal "f8ac8dd50f4f7916579d55a05ebf9c6488e52670",
                 EngineLabTool::RYML_SOURCE_REVISION
    arguments = tool.send(:ryml_qmake_arguments)
    assert_equal 3, arguments.length
    assert arguments.any? { |argument| argument.start_with?("GRAYDR_RYML_INCLUDE=") }
    assert arguments.any? { |argument| argument.start_with?("GRAYDR_RYML_C4CORE_INCLUDE=") }
    assert arguments.any? { |argument| argument.start_with?("GRAYDR_RYML_LIBRARY=") }
  end

  def test_runtime_package_declares_native_dependency_licenses
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )

    licenses = tool.send(:dependency_license_sources)
    assert_equal ["LICENSE-PCRE2.txt", "LICENSE-rapidyaml-c4core.txt"],
                 licenses.keys.sort
    licenses.each_value { |path| assert File.file?(path), path }
  end

  def test_user_configuration_seed_is_added_without_overwriting_existing_settings
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    assert File.file?(tool.send(:user_configuration_seed))

    Dir.mktmpdir("engine-lab-user-config") do |directory|
      tool.send(:copy_user_configuration_seed, directory)
      seeded = File.join(directory, "engine.yaml")
      assert_equal File.binread(tool.send(:user_configuration_seed)), File.binread(seeded)

      File.binwrite(seeded, "schema_version: 1\nuser_value: keep\n")
      tool.send(:copy_user_configuration_seed, directory)
      assert_equal "schema_version: 1\nuser_value: keep\n", File.binread(seeded)
    end
  end

  def test_lua_packaging_overlays_complete_deploy_script_tree
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )

    Dir.mktmpdir("engine-lab-lua-package") do |directory|
      source = File.join(directory, "source")
      destination = File.join(directory, "package")
      FileUtils.mkdir_p(File.join(source, "scripts"))
      FileUtils.mkdir_p(File.join(source, "deploy", "common", "scripts",
                                  "activities"))
      FileUtils.mkdir_p(File.join(source, "deploy", "common", "scripts", "lib"))
      File.binwrite(File.join(source, "scripts", "go2.lua"), "source-go2")
      File.binwrite(File.join(source, "scripts", "source-only.lua"), "source-only")
      deploy = File.join(source, "deploy", "common", "scripts")
      File.binwrite(File.join(deploy, "go2.lua"), "deploy-go2")
      File.binwrite(File.join(deploy, "master-train.lua"), "master-train")
      File.binwrite(File.join(deploy, "activities", "burgle.lua"), "burgle")
      File.binwrite(File.join(deploy, "lib", "56-activities.lua"), "registry")
      tool.instance_variable_set(:@source_root, source)

      tool.send(:copy_lua_scripts, destination)

      scripts = File.join(destination, "scripts")
      assert_equal "deploy-go2", File.binread(File.join(scripts, "go2.lua"))
      assert_equal "source-only", File.binread(File.join(scripts, "source-only.lua"))
      assert_equal "master-train", File.binread(File.join(scripts, "master-train.lua"))
      assert_equal "burgle", File.binread(File.join(scripts, "activities", "burgle.lua"))
      assert_equal "registry", File.binread(File.join(scripts, "lib", "56-activities.lua"))
    end
  end

  def test_validated_game_data_pack_uses_the_fixed_package_convention
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    assert_equal "game-data/spells.sqlite3",
                 EngineLabTool::GAME_DATA_PACKAGE_RELATIVE_PATH
    Dir.mktmpdir("engine-lab-game-data-package") do |directory|
      build_tree = File.join(directory, "build")
      destination = File.join(directory, "package")
      FileUtils.mkdir_p(build_tree)
      FileUtils.mkdir_p(destination)
      File.binwrite(File.join(build_tree, "spell-pack-smoke-a.sqlite3"),
                    "validated-pack")
      tool.instance_variable_set(:@build_tree, build_tree)

      tool.send(:copy_game_data_pack, destination)

      assert_equal "validated-pack", File.binread(File.join(
        destination, EngineLabTool::GAME_DATA_PACKAGE_RELATIVE_PATH
      ))
    end
  end

  def test_all_runs_validation_without_packaging
    tool = RecordingEngineLabTool.new
    tool.run("all")
    assert_equal expected_validation_events, tool.events
  end

  def test_all_with_package_validates_before_finalizing
    tool = RecordingEngineLabTool.new(package: "engine-lab-tool-test")
    tool.run("all")
    assert_equal expected_validation_events +
                 [[:commit_gate, "package"], :finalize_package], tool.events
  end

  def test_package_uses_the_same_full_validation_pipeline
    tool = RecordingEngineLabTool.new(package: "engine-lab-tool-test")
    tool.run("package")
    assert_equal expected_validation_events +
                 [[:commit_gate, "package"], :finalize_package], tool.events
  end

  def test_configuration_corpus_command_routes_standalone_audit
    tool = RecordingEngineLabTool.new

    tool.run("configuration-corpus-audit")

    assert_equal [:configuration_corpus_audit], tool.events
  end

  def test_map_corpus_command_routes_standalone_audit
    tool = RecordingEngineLabTool.new

    tool.run("map-corpus-audit")

    assert_equal [:map_corpus_audit], tool.events
  end

  def test_map_action_audit_command_routes_standalone_audit
    tool = RecordingEngineLabTool.new

    tool.run("map-action-audit")

    assert_equal [:map_action_inventory], tool.events
  end

  def test_map_pack_smoke_builds_tool_then_runs_smoke
    tool = RecordingEngineLabTool.new

    tool.run("map-pack-smoke")

    assert_equal [:doctor, [:build, EngineLabTool::MAP_PACK_TOOL_TARGETS],
                  :map_pack_smoke], tool.events
  end

  def test_map_runtime_smoke_builds_tool_and_probe_then_measures
    tool = RecordingEngineLabTool.new

    tool.run("map-runtime-smoke")

    assert_equal [:doctor,
                  [:build, EngineLabTool::MAP_PACK_TOOL_TARGETS +
                           ["engine-travel-runtime"]],
                  :map_runtime_smoke], tool.events
  end

  def test_game_data_pack_smoke_builds_tool_before_running_real_corpus
    tool = RecordingEngineLabTool.new

    tool.run("game-data-pack-smoke")

    assert_equal [
      :doctor,
      [:build, EngineLabTool::GAME_DATA_SMOKE_TARGETS],
      :game_data_pack_smoke
    ], tool.events
  end

  def test_devlab_scale_runs_doctor_before_the_scale_gate
    tool = RecordingEngineLabTool.new

    tool.run("devlab-scale")

    assert_equal [:doctor, :devlab_scale], tool.events
  end

  def test_scale_builds_and_runs_the_complete_offline_scale_gate
    tool = RecordingEngineLabTool.new

    tool.run("scale")

    assert_equal [
      :doctor,
      :tool_tests,
      [:build, ["engine-workflow-lua"] + EngineLabTool::DEVLAB_TARGETS],
      [:tests, ["engine-workflow-lua"]],
      :devlab_scale
    ], tool.events
  end

  def test_focused_builds_accept_multiple_comma_separated_targets
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: "engine-response, engine-transport,engine-response",
      scripts_root: nil, package: nil
    )
    assert_equal %w[engine-response engine-transport],
                 tool.send(:selected_test_targets)
  end

  def test_parallel_target_builds_honor_the_worker_bound
    tool = ConcurrentBuildTool.new(target_jobs: 3)

    capture_io { tool.exercise(%w[one two three four five six]) }

    assert_equal 3, tool.maximum_active
    assert_equal %w[one two three four five six].sort, tool.finished.sort
  end

  def test_parallel_target_builds_stop_dequeuing_after_first_failure
    tool = ConcurrentBuildTool.new(target_jobs: 2, fail_target: "fail")

    capture_io do
      assert_raises(StageFailure) do
        tool.exercise(%w[fail in-flight later-one later-two])
      end
    end

    assert_includes tool.started, "fail"
    assert_includes tool.started, "in-flight"
    refute_includes tool.started, "later-one"
    refute_includes tool.started, "later-two"
  end

  def test_generated_build_tree_is_stable_for_the_lifetime_of_the_tool
    tool = EngineLabTool.new(
      jobs: 2, target_jobs: 2, tree: nil, target: nil, scripts_root: nil,
      package: nil
    )

    first = tool.send(:build_tree)
    sleep 1.1
    assert_equal first, tool.send(:build_tree)
  end

  # Live-safe is permanently DISABLED (user directive 2026-08-26): the
  # flag is accepted, warned about, and ignored — builds keep full speed.
  def test_live_safe_mode_is_disabled_and_keeps_full_speed
    options = {
      jobs: 8, target_jobs: 8, live_safe: true, tree: "tool-test",
      target: nil, scripts_root: nil, package: nil
    }

    tool = nil
    _stdout, stderr = capture_io do
      tool = EngineLabTool.new(options)
    end
    effective = tool.instance_variable_get(:@options)

    assert_includes stderr, "live-safe is DISABLED"
    refute effective[:live_safe]
    assert_equal 8, effective[:jobs]
  end

  def test_dedicated_mode_applies_the_measured_high_throughput_preset
    options = {
      jobs: 2, target_jobs: 2, dedicated: true, tree: "tool-test",
      target: nil, scripts_root: nil, package: nil
    }

    tool = EngineLabTool.new(options)
    effective = tool.instance_variable_get(:@options)

    assert_equal 4, effective[:jobs]
    assert_equal 6, tool.send(:target_build_jobs)
    assert_equal 2, options[:jobs]
    assert_equal 2, options[:target_jobs]
  end

  # With live-safe permanently disabled, combining it with dedicated no
  # longer aborts: dedicated wins and the ignored flag only warns.
  def test_dedicated_with_ignored_live_safe_keeps_dedicated_preset
    options = {
      jobs: 2, target_jobs: 2, dedicated: true, live_safe: true,
      tree: "tool-test", target: nil, scripts_root: nil, package: nil
    }

    tool = nil
    _stdout, stderr = capture_io do
      tool = EngineLabTool.new(options)
    end
    effective = tool.instance_variable_get(:@options)

    assert_includes stderr, "live-safe is DISABLED"
    refute effective[:live_safe]
    assert_equal 4, effective[:jobs]
    assert_equal 6, tool.send(:target_build_jobs)
  end

  def test_qmake_builds_one_release_configuration_without_path_rewriting
    tool = EngineLabTool.new(
      jobs: 2, target_jobs: 2, tree: "native-cpu-debug-gate", target: nil,
      scripts_root: nil, package: nil
    )

    arguments = tool.send(:qmake_configuration_arguments)
    assert_includes arguments, "CONFIG-=debug_and_release"
    assert_includes arguments, "CONFIG-=debug_and_release_target"
    assert_includes arguments, "CONFIG+=release"
  end

  def test_generated_target_must_remain_inside_its_build_directory
    Dir.mktmpdir("engine-lab-target-path") do |root|
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      makefile = File.join(root, "Makefile")
      File.write(makefile, "DESTDIR_TARGET = .\\EngineCtl.exe\n")
      assert_equal File.join(root, "EngineCtl.exe"),
                   tool.send(:validate_generated_target_path, root,
                             "EngineCtl.exe")

      File.write(makefile, "DESTDIR_TARGET = ..\\other-tree\\EngineCtl.exe\n")
      error = nil
      capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:validate_generated_target_path, root, "EngineCtl.exe")
        end
      end
      refute_predicate error, :success?
    end
  end

  def test_artifact_lookup_prefers_the_current_single_release_root
    Dir.mktmpdir("engine-lab-artifact") do |root|
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@build_root, root)
      target = File.join(root, "tool-test", "engine-control-app")
      FileUtils.mkdir_p(File.join(target, "release"))
      File.write(File.join(target, "EngineCtl.exe"), "current")
      File.write(File.join(target, "release", "EngineCtl.exe"), "historical")

      assert_equal File.join(target, "EngineCtl.exe"),
                   tool.send(:build_artifact, "engine-control-app",
                             "EngineCtl.exe")
    end
  end

  def test_doctor_failure_stops_every_later_stage
    tool = RecordingEngineLabTool.new(fail_at: :doctor)
    assert_raises(StageFailure) { tool.run("all") }
    assert_equal [:doctor], tool.events
  end

  def test_configuration_corpus_failure_stops_before_builds
    tool = RecordingEngineLabTool.new(fail_at: :configuration_corpus_audit)

    assert_raises(StageFailure) { tool.run("all") }
    assert_equal [
      :doctor, :tool_tests, :script_api_audit, :configuration_corpus_audit
    ], tool.events
  end

  def test_map_corpus_failure_stops_before_builds
    tool = RecordingEngineLabTool.new(fail_at: :map_corpus_audit)

    assert_raises(StageFailure) { tool.run("all") }
    assert_equal [
      :doctor, :tool_tests, :script_api_audit, :configuration_corpus_audit,
      :map_corpus_audit
    ], tool.events
  end

  def test_devlab_failure_reports_child_exit_status
    tool = DevLabCommandTool.new
    executable = ENV.fetch("COMSPEC", "C:\\Windows\\System32\\cmd.exe")

    _, diagnostic = capture_io do
      error = assert_raises(SystemExit) do
        tool.exercise(executable, ["/d", "/c", "exit", "7"])
      end
      refute_predicate error, :success?
    end

    assert_includes diagnostic, "exit=7"
    assert_includes diagnostic, "stdout=\"\""
    assert_includes diagnostic, "stderr=\"\""
  end

  def test_devlab_load_stress_relaunches_and_aggregates
    tool = DevLabStressTool.new
    result = tool.exercise(3)

    assert_equal 3, tool.calls
    assert_equal 3, result.fetch("launches")
    assert_equal 80, result.fetch("minimum_bytes_per_second")
    assert_equal 30, result.fetch("maximum_elapsed_ms")
    assert_equal "load", result.fetch("operation")
  end

  def test_devlab_load_stress_accepts_an_explicit_scale_workload
    tool = DevLabStressTool.new

    result = tool.exercise(3, connections: 64, messages: 250)

    assert_equal 3, tool.calls
    assert_equal 64, result.fetch("connections")
    assert_equal 250, result.fetch("messages_per_connection")
  end

  def test_devlab_scale_records_64_state_and_connection_evidence
    Dir.mktmpdir("engine-lab-scale-tool") do |root|
      tool = DevLabScaleTool.new(root)

      report_path = nil
      capture_io { report_path = tool.exercise }
      rows = File.readlines(report_path, chomp: true).map { |line| JSON.parse(line) }

      assert_equal ["memory", "--states", "64"], tool.arguments.first
      assert_equal 5, tool.arguments.drop(1).length
      tool.arguments.drop(1).each do |arguments|
        assert_equal ["load", "--connections", "64", "--messages", "100"],
                     arguments
      end
      assert_equal %w[memory load], rows.map { |row| row.fetch("command") }
      assert_equal 5, rows.last.fetch("result").fetch("launches")
    end
  end

  def test_qt_runtime_safety_audit_requires_every_entrypoint
    Dir.mktmpdir("engine-lab-runtime-safety") do |root|
      header = File.join(root, "engine", "qtruntimesafety.h")
      FileUtils.mkdir_p(File.dirname(header))
      File.write(header, "QT_ENABLE_REGEXP_JIT")
      EngineLabTool::QT_RUNTIME_SAFETY_ENTRYPOINTS.each do |relative|
        path = File.join(root, relative)
        FileUtils.mkdir_p(File.dirname(path))
        File.write(path, "#include \"qtruntimesafety.h\"\nGrayEngine::configureQtRuntimeSafety();\n")
      end
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      output, = capture_io { tool.send(:audit_qt_runtime_safety) }
      assert_includes output, "entrypoints=3"

      File.write(File.join(root, "gui", "main.cpp"), "int main() {}\n")
      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) { tool.send(:audit_qt_runtime_safety) }
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "gui/main.cpp"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_workflow_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, "SOURCES += ../engine/luaengine.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      error = nil
      capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
      end
      refute_predicate error, :success?
    end
  end

  def test_manual_engine_project_audit_accepts_complete_workflow_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/cooperativetasks.cpp \\
                   ../engine/luaexecutionguard.cpp \\
                   ../engine/luagamedatamodule.cpp \\
                   ../engine/gamedataservice.cpp \\
                   ../engine/luatravelmodule.cpp \\
                   ../engine/travelgraph.cpp \\
                   ../engine/travelexecutor.cpp \\
                   ../engine/travelsession.cpp \\
                   ../engine/roommarks.cpp \\
                   ../engine/configurationservice.cpp \\
                   ../engine/luaconfigurationmodule.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/cooperativetasks.h \\
                   ../engine/luaexecutionguard.h \\
                   ../engine/luagamedatamodule.h \\
                   ../engine/gamedataservice.h \\
                   ../engine/luatravelmodule.h \\
                   ../engine/travelgraph.h \\
                   ../engine/travelexecutor.h \\
                   ../engine/travelsession.h \\
                   ../engine/roommarks.h \\
                   ../engine/configurationservice.h \\
                   ../engine/luaconfigurationmodule.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_workflow_projects=1"
      assert_includes output, "manual_task_projects=1"
      assert_includes output, "manual_lua_guard_projects=1"
      assert_includes output, "manual_game_data_projects=1"
      assert_includes output, "manual_configuration_projects=1"
      assert_includes output, "|ok"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_game_data_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/cooperativetasks.cpp \\
                   ../engine/luaexecutionguard.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/cooperativetasks.h \\
                   ../engine/luaexecutionguard.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "gamedataservice.cpp"
      assert_includes diagnostic, "gamedataservice.h"
      assert_includes diagnostic, "luagamedatamodule.cpp"
      assert_includes diagnostic, "luagamedatamodule.h"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_travel_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/cooperativetasks.cpp \\
                   ../engine/luaexecutionguard.cpp \\
                   ../engine/luagamedatamodule.cpp \\
                   ../engine/gamedataservice.cpp \\
                   ../engine/configurationservice.cpp \\
                   ../engine/luaconfigurationmodule.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/cooperativetasks.h \\
                   ../engine/luaexecutionguard.h \\
                   ../engine/luagamedatamodule.h \\
                   ../engine/gamedataservice.h \\
                   ../engine/configurationservice.h \\
                   ../engine/luaconfigurationmodule.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      error = nil
      output, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
      end
      refute_predicate error, :success?
      assert_includes output + diagnostic, "luatravelmodule.cpp"
      assert_includes output + diagnostic, "travelsession.cpp"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_task_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/luaexecutionguard.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/luaexecutionguard.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      error = nil
      output, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
      end
      refute_predicate error, :success?
      assert_includes output + diagnostic, "cooperativetasks.cpp"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_configuration_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/cooperativetasks.cpp \\
                   ../engine/luaexecutionguard.cpp \\
                   ../engine/luagamedatamodule.cpp \\
                   ../engine/gamedataservice.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/cooperativetasks.h \\
                   ../engine/luaexecutionguard.h \\
                   ../engine/luagamedatamodule.h \\
                   ../engine/gamedataservice.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "configurationservice.cpp"
      assert_includes diagnostic, "configurationservice.h"
      assert_includes diagnostic, "luaconfigurationmodule.cpp"
      assert_includes diagnostic, "luaconfigurationmodule.h"
    end
  end

  def test_manual_engine_project_audit_enforces_skill_parser_linkage
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/domainstate.cpp \
                   ../engine/sessionstate.cpp
        HEADERS += ../engine/domainstate.h \
                   ../engine/sessionstate.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "skillstateparser.cpp"
      assert_includes diagnostic, "skillstateparser.h"

      File.write(project, <<~PRO)
        SOURCES += ../engine/domainstate.cpp \
                   ../engine/skillstateparser.cpp \
                   ../engine/sessionstate.cpp
        HEADERS += ../engine/domainstate.h \
                   ../engine/skillstateparser.h \
                   ../engine/sessionstate.h
      PRO
      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_skill_projects=1"
      assert_includes output, "skill_requirements=2"
    end
  end

  def test_manual_engine_project_audit_enforces_skill_catalog_linkage
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, "SOURCES += ../engine/enginesession.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "skillcatalogparser.cpp"
      assert_includes diagnostic, "skillcatalogparser.h"

      File.write(project, <<~PRO)
        SOURCES += ../engine/enginesession.cpp \
                   ../engine/cooperativetasks.cpp \
                   ../engine/skillcatalogparser.cpp
        HEADERS += ../engine/cooperativetasks.h \
                   ../engine/skillcatalogparser.h
      PRO
      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_skill_catalog_projects=1"
      assert_includes output, "skill_catalog_requirements=2"
    end
  end

  def test_manual_engine_project_audit_enforces_native_matcher_linkage
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, "SOURCES += ../engine/nativematcher.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) { tool.send(:audit_manual_engine_projects) }
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "pcre2.pri"

      File.write(project, <<~PRO)
        include(../engine/pcre2.pri)
        SOURCES += ../engine/nativematcher.cpp
      PRO
      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_pcre2_projects=1"
    end
  end

  def test_aggregate_engine_include_satisfies_transitive_dependencies
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "aggregate.pro")
      File.write(project, <<~PRO)
        include(../engine/engine.pri)
        SOURCES += ../engine/enginecontrolserver.cpp
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_workflow_projection_projects=1"
      assert_includes output, "|ok"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_lua_guard_dependency
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/luaengine.cpp \\
                   ../engine/workflowmessages.cpp \\
                   ../engine/cooperativetasks.cpp
        HEADERS += ../engine/workflowmessages.h \\
                   ../engine/cooperativetasks.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      error = nil
      output, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
      end
      refute_predicate error, :success?
      assert_includes output + diagnostic, "luaexecutionguard.cpp"
    end
  end

  def test_manual_engine_project_audit_rejects_missing_workflow_projection
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, "SOURCES += ../engine/runtimeadapter.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      error = nil
      output, diagnostic = capture_io do
        error = assert_raises(SystemExit) do
          tool.send(:audit_manual_engine_projects)
        end
      end
      refute_predicate error, :success?
      assert_includes output + diagnostic, "workflowstateprojection.cpp"
    end
  end

  def test_manual_engine_project_audit_accepts_workflow_projection
    Dir.mktmpdir("engine-lab-project-audit") do |root|
      project = File.join(root, "manual.pro")
      File.write(project, <<~PRO)
        SOURCES += ../engine/runtimeadapter.cpp \\
                   ../engine/workflowstateprojection.cpp
        HEADERS += ../engine/workflowstateprojection.h
      PRO
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      output, = capture_io { tool.send(:audit_manual_engine_projects) }
      assert_includes output, "manual_workflow_projection_projects=1"
      assert_includes output, "workflow_projection_requirements=2"
    end
  end

  def test_workflow_state_validation_requires_schema_and_counts
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
      package: nil
    )
    valid = {
      "schema_version" => 1,
      "counts" => {
        "active_leases" => 0,
        "pending_waits" => 0,
        "pending_handoffs" => 0,
        "pending_messages" => 0
      }
    }
    assert tool.send(:validate_workflow_state, valid)
    capture_io do
      assert_raises(SystemExit) do
        tool.send(:validate_workflow_state, {"schema_version" => 1})
      end
    end
  end

  def test_gui_smoke_failure_blocks_package_finalization
    tool = RecordingEngineLabTool.new(package: "engine-lab-tool-test",
                                      fail_at: :gui_smoke)
    assert_raises(StageFailure) { tool.run("all") }
    assert_equal expected_validation_events, tool.events
    refute_includes tool.events, :finalize_package
  end

  def test_finalize_verifies_incomplete_package_before_promotion
    tool = FinalizeRecordingTool.new
    tool.exercise_finalize
    assert_equal [
      [:stage, "incomplete"],
      [:bridge, "incomplete"],
      [:verify, "incomplete"],
      [:promote, "incomplete"],
      :record,
      :prune,
      [:manual, true, false]
    ], tool.events
  end

  def test_bridge_failure_never_promotes_or_records
    tool = FinalizeRecordingTool.new(fail_at: :bridge)
    assert_raises(StageFailure) { tool.exercise_finalize }
    assert_equal [[:stage, "incomplete"], [:bridge, "incomplete"]], tool.events
  end

  def test_real_gui_smoke_aborts_when_process_exits_early
    error = nil
    capture_io do
      error = assert_raises(SystemExit) { EarlyExitGuiTool.new.exercise_gui_smoke }
    end
    refute_predicate error, :success?
  end

  def test_promotion_moves_only_incomplete_package_to_final_name
    Dir.mktmpdir("engine-lab-tool") do |root|
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: "engine-lab-tool-test"
      )
      tool.instance_variable_set(:@package_root, root)
      staging = File.join(root, "engine-lab-tool-test.incomplete-unit")
      Dir.mkdir(staging)
      File.write(File.join(staging, "marker.txt"), "verified")

      result = nil
      capture_io { result = tool.send(:promote_package, staging) }
      assert_equal File.join(root, "engine-lab-tool-test"), result
      refute Dir.exist?(staging)
      assert_equal "verified", File.read(File.join(result, "marker.txt"))
    end
  end

  def test_promotion_rejects_directory_outside_package_root
    Dir.mktmpdir("engine-lab-tool-root") do |root|
      Dir.mktmpdir("engine-lab-tool-outside") do |outside|
        tool = EngineLabTool.new(
          jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
          package: "engine-lab-tool-test"
        )
        tool.instance_variable_set(:@package_root, root)
        error = nil
        capture_io do
          error = assert_raises(SystemExit) do
            tool.send(:promote_package, outside)
          end
        end
        refute_predicate error, :success?
        assert Dir.exist?(outside)
      end
    end
  end

  def test_release_readme_update_only_changes_option_values
    tool = EngineLabTool.new(
      jobs: 2, tree: "typed-domain-0.1.74", target: nil, scripts_root: nil,
      package: "engine-lab-0.1.74-typed-domain-20260810"
    )
    expected_package_path = File.join(
      tool.instance_variable_get(:@package_root),
      "engine-lab-0.1.74-typed-domain-20260810"
    ).tr("/", "\\")
    # The prior absolute path is a placeholder for whatever machine the
    # README last recorded a package on; the update must fully replace it
    # with this environment's own package root, not merely preserve it.
    readme = <<~TEXT
      Engine Lab Tool.cmd backup-files C:\\work\\graydr-engine-lab-source\\engine\\enginesession.cpp
      Engine Lab Tool.cmd all --tree rebuild-old-automation --package engine-lab-old
      Workflow Live Validation.cmd --ack-live --package C:\\SomeOtherMachine\\Codex\\work\\graydr-engine-lab-package\\engine-lab-old --profile C:\\saved\\client.ini
      Keep graydr-engine-lab-tooling and engine-lab-example unchanged.
    TEXT

    updated = tool.send(:update_readme_release_examples, readme)

    assert_includes updated, "C:\\work\\graydr-engine-lab-source\\engine\\enginesession.cpp"
    assert_includes updated, "--tree typed-domain-0.1.74"
    assert_includes updated, "--package engine-lab-0.1.74-typed-domain-20260810"
    assert_includes updated, "--package #{expected_package_path} --profile"
    refute_includes updated, "SomeOtherMachine"
    assert_includes updated, "graydr-engine-lab-tooling and engine-lab-example unchanged"
  end

  def test_release_status_update_refreshes_package_target_and_pass_counts
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
      package: "engine-lab-current"
    )
    tool.instance_variable_set(:@last_test_pass_count, 403)
    # The prior absolute path is a placeholder for whatever machine
    # ENGINE_STATUS.md last recorded a package on; the pattern match must be
    # machine-root-agnostic so this keeps working across a project move.
    status = <<~TEXT
      Latest package:
      `C:\\SomeOtherMachine\\Codex\\work\\graydr-engine-lab-package\\engine-lab-old`
      Offline validation currently passes all 26 registered Qt test targets
      (182 passed, 0 failed).
    TEXT

    updated = tool.send(:update_status_release, status)

    assert_includes updated, "\\engine-lab-current`"
    assert_includes updated,
                    "all #{EngineLabTool::TEST_TARGETS.length} registered Qt test targets"
    assert_includes updated, "(403 passed, 0 failed)"
    refute_includes updated, "engine-lab-old"
    refute_includes updated, "SomeOtherMachine"
  end

  def test_bridge_state_requires_both_versioned_projections
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    state = {
      "prompt_visible" => false,
      "structured_state" => { "schema_version" => 1 },
      "supervision" => { "schema_version" => 1 }
    }

    assert tool.send(:validate_bridge_state, state)
  end

  def test_bridge_state_rejects_missing_supervision_projection
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    state = {
      "prompt_visible" => false,
      "structured_state" => { "schema_version" => 1 }
    }

    error = nil
    capture_io do
      error = assert_raises(SystemExit) do
        tool.send(:validate_bridge_state, state)
      end
    end
    refute_predicate error, :success?
  end

  def test_bridge_lua_api_smoke_requires_values_and_completion
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    valid = <<~TEXT
      [automation-smoke] settings-smoke=true
      [automation-smoke] skills-smoke=not_observed
      [automation-smoke] Lua finished.
    TEXT
    assert tool.send(:validate_bridge_lua_smoke_output, valid)

    [
      "[automation-smoke] Lua finished.\n",
      "[automation-smoke] settings-smoke=true\n[automation-smoke] Lua finished.\n",
      "[automation-smoke] skills-smoke=not_observed\n[automation-smoke] Lua finished.\n"
    ].each do |incomplete|
      capture_io do
        assert_raises(SystemExit) do
          tool.send(:validate_bridge_lua_smoke_output, incomplete)
        end
      end
    end
  end

  def test_finalize_package_resolves_exactly_one_incomplete_staging_directory
    Dir.mktmpdir("engine-lab-finalize") do |root|
      name = "engine-lab-resume-test"
      staging = File.join(root, "#{name}.incomplete-20260816-120000-1")
      FileUtils.mkdir_p(staging)
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil,
        package: name
      )
      tool.instance_variable_set(:@package_root, root)
      assert_equal staging, tool.send(:resumable_package_staging)

      FileUtils.mkdir_p(File.join(root, "#{name}.incomplete-20260816-120001-2"))
      capture_io do
        assert_raises(SystemExit) do
          tool.send(:resumable_package_staging)
        end
      end
    end
  end

  def test_changed_plan_resolves_transitive_qmake_dependencies
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "engine"))
      FileUtils.mkdir_p(File.join(root, "tests"))
      source = File.join(root, "engine", "sessionstate.cpp")
      shared = File.join(root, "engine", "core.pri")
      File.write(source, "// state\n")
      File.write(shared, "SOURCES += $$PWD/sessionstate.cpp\n")
      File.write(File.join(root, "tests", "engine-domain-state.pro"),
                 "include(../engine/core.pri)\nSOURCES += tst_engine_domain_state.cpp\n")
      File.write(File.join(root, "tests", "tst_engine_domain_state.cpp"), "// test\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      source_plan = tool.send(:changed_plan, [source])
      include_plan = tool.send(:changed_plan, [shared])

      assert_equal ["engine-domain-state"], source_plan.fetch(:test_targets)
      assert_equal ["engine-domain-state"], include_plan.fetch(:test_targets)
    end
  end

  def test_changed_plan_matches_windows_paths_case_insensitively
    skip "Windows path identity only" unless Gem.win_platform?

    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "engine"))
      FileUtils.mkdir_p(File.join(root, "tests"))
      source = File.join(root, "engine", "sessionstate.cpp")
      File.write(source, "// state\n")
      File.write(File.join(root, "tests", "engine-domain-state.pro"),
                 "SOURCES += ../engine/sessionstate.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      differently_cased = source.tr("A-Za-z", "a-zA-Z")
      plan = tool.send(:changed_plan, [differently_cased])

      assert_equal ["engine-domain-state"], plan.fetch(:test_targets)
    end
  end

  def test_changed_plan_routes_deleted_gui_source_to_gui_build
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "gui"))
      File.write(File.join(root, "gui", "gui.pro"), "SOURCES += main.cpp\n")
      File.write(File.join(root, "gui", "main.cpp"), "// main\n")
      deleted = File.join(root, "gui", "retired.cpp")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [deleted])

      assert_equal ["gui"], plan.fetch(:application_targets)
      assert plan.fetch(:gui_smoke)
    end
  end

  def test_changed_plan_routes_spell_pack_builder_through_harness_tool_and_smoke
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    source_root = tool.instance_variable_get(:@source_root)
    source = File.join(source_root, "gamedata", "spellpackbuilder.cpp")

    plan = tool.send(:changed_plan, [source])

    assert_includes plan.fetch(:test_targets), "engine-game-data-pack"
    assert_includes plan.fetch(:application_targets),
                    "engine-game-data-pack-builder-app"
    assert plan.fetch(:run_game_data_pack)
  end

  def test_changed_plan_routes_cache_through_complete_real_pack_smoke
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )
    source_root = tool.instance_variable_get(:@source_root)
    source = File.join(source_root, "gamedata", "cachinggamedataservice.cpp")

    plan = tool.send(:changed_plan, [source])

    assert_includes plan.fetch(:test_targets), "engine-game-data-cache"
    assert_includes plan.fetch(:test_targets), "engine-game-data-sqlite"
    assert_includes plan.fetch(:test_targets), "engine-game-data-lua"
    assert_includes plan.fetch(:test_targets), "engine-game-data-runtime"
    assert_includes plan.fetch(:application_targets),
                    "engine-game-data-pack-builder-app"
    assert plan.fetch(:run_game_data_pack)
  end

  def test_game_data_runtime_dependencies_are_explicit_qt_sql_artifacts
    tool = EngineLabTool.new(
      jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
    )

    dependencies = tool.send(:game_data_runtime_dependency_sources)

    assert_equal ["Qt5Sql.dll", "plugins/sqldrivers/qsqlite.dll"],
                 dependencies.keys
    dependencies.each_value { |source| assert File.file?(source), source }
  end

  def test_changed_plan_routes_static_dependency_projects_through_their_include
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "engine"))
      FileUtils.mkdir_p(File.join(root, "tests"))
      FileUtils.mkdir_p(File.join(root, "dependencies", "rapidyaml"))
      include_file = File.join(root, "engine", "rapidyaml.pri")
      dependency = File.join(root, "dependencies", "rapidyaml", "rapidyaml.pro")
      File.write(include_file, "LIBS += rapidyaml\n")
      File.write(dependency, "TEMPLATE = lib\n")
      File.write(File.join(root, "tests", "engine-user-yaml.pro"),
                 "include(../engine/rapidyaml.pri)\nSOURCES += tst_engine_user_yaml.cpp\n")
      File.write(File.join(root, "tests", "tst_engine_user_yaml.cpp"), "// test\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [dependency])

      assert_equal ["engine-user-yaml"], plan.fetch(:test_targets)
    end
  end

  def test_changed_plan_selects_only_the_direct_test_target
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "tests"))
      source = File.join(root, "tests", "tst_engine_combat.cpp")
      File.write(source, "// test\n")
      File.write(File.join(root, "tests", "engine-combat.pro"),
                 "SOURCES += tst_engine_combat.cpp\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [source])

      assert_equal ["engine-combat"], plan.fetch(:test_targets)
      assert_empty plan.fetch(:application_targets)
      refute plan.fetch(:run_devlab)
    end
  end

  def test_changed_plan_routes_fixture_changes_through_devlab
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      fixture_root = File.join(root, "tests", "fixtures")
      FileUtils.mkdir_p(fixture_root)
      manifest = File.join(fixture_root, "manifest.json")
      File.write(manifest, "{}\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [manifest])

      assert plan.fetch(:run_devlab)
      assert_equal ["engine-devlab-app"], plan.fetch(:application_targets)
      assert_empty plan.fetch(:test_targets)
    end
  end

  def test_changed_plan_treats_unmapped_json_evidence_as_non_compilable
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      evidence_root = File.join(root, "dev", "evidence")
      FileUtils.mkdir_p(evidence_root)
      report = File.join(evidence_root, "workflow-live.json")
      File.write(report, "{}\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [report])

      assert_empty plan.fetch(:test_targets)
      assert_empty plan.fetch(:application_targets)
      refute plan.fetch(:run_devlab)
      refute plan.fetch(:run_script_api_audit)
      refute plan.fetch(:run_configuration_corpus_audit)
      refute plan.fetch(:run_map_corpus_audit)
    end
  end

  def test_changed_plan_routes_configuration_analyzer_to_its_audit
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      dev_root = File.join(root, "dev")
      FileUtils.mkdir_p(dev_root)
      analyzer = File.join(dev_root, "configuration_corpus.rb")
      File.write(analyzer, "# analyzer\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [analyzer])

      assert plan.fetch(:run_configuration_corpus_audit)
      refute plan.fetch(:run_script_api_audit)
      refute plan.fetch(:run_map_corpus_audit)
      assert_empty plan.fetch(:test_targets)
      assert_empty plan.fetch(:application_targets)
    end
  end

  def test_changed_plan_routes_map_analyzer_only_to_map_audit
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      dev_root = File.join(root, "dev")
      FileUtils.mkdir_p(dev_root)
      analyzer = File.join(dev_root, "map_corpus.rb")
      File.write(analyzer, "# analyzer\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      plan = tool.send(:changed_plan, [analyzer])

      assert plan.fetch(:run_map_corpus_audit)
      refute plan.fetch(:run_configuration_corpus_audit)
      refute plan.fetch(:run_script_api_audit)
      assert_empty plan.fetch(:test_targets)
      assert_empty plan.fetch(:application_targets)
    end
  end

  def test_changed_plan_fails_closed_for_unmapped_source_code
    Dir.mktmpdir("engine-lab-changed-plan") do |root|
      FileUtils.mkdir_p(File.join(root, "engine"))
      source = File.join(root, "engine", "orphan.cpp")
      File.write(source, "// orphan\n")
      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@source_root, root)

      _, diagnostic = capture_io do
        error = assert_raises(SystemExit) { tool.send(:changed_plan, [source]) }
        refute_predicate error, :success?
      end
      assert_includes diagnostic, "orphan.cpp"
    end
  end

  def test_changed_validation_runs_in_fail_fast_stage_order
    plan = {
      test_targets: %w[engine-combat engine-domain-state],
      application_targets: %w[engine-devlab-app engine-game-data-pack-builder-app gui],
      run_script_api_audit: true,
      run_configuration_corpus_audit: true,
      run_map_corpus_audit: true,
      run_game_data_pack: true,
      run_devlab: true,
      gui_smoke: true
    }
    tool = ChangedRecordingTool.new

    tool.exercise(plan)

    assert_equal [
      :doctor,
      :tool_tests,
      :script_api_audit,
      :configuration_corpus_audit,
      :map_corpus_audit,
      [:build, %w[engine-combat engine-domain-state engine-devlab-app engine-game-data-pack-builder-app gui]],
      [:tests, %w[engine-combat engine-domain-state]],
      :game_data_pack_smoke,
      :devlab,
      :gui_smoke
    ], tool.events
  end

  def test_changed_validation_stops_immediately_when_doctor_fails
    plan = {
      test_targets: ["engine-combat"], application_targets: [],
      run_script_api_audit: false, run_configuration_corpus_audit: false,
      run_map_corpus_audit: false,
      run_devlab: false, gui_smoke: false
    }
    tool = ChangedRecordingTool.new(fail_at: :doctor)

    assert_raises(StageFailure) { tool.exercise(plan) }
    assert_equal [:doctor], tool.events
  end

  # A rebuild retires every recorded failure: they were against the old map
  # (Brachius 2026-10-10). The lines move to an archive and the live file empties.
  def test_map_rebuild_retires_the_failure_log_into_an_archive
    Dir.mktmpdir("engine-lab-retire") do |root|
      tool = EngineLabTool.new(jobs: 2, tree: "tool-test", target: nil,
                               scripts_root: nil, package: nil)
      package_root = File.join(root, "package")
      logs = File.join(package_root, "logs")
      FileUtils.mkdir_p(logs)
      tool.instance_variable_set(:@package_root, package_root)
      issues = File.join(logs, "map-issues.jsonl")
      File.write(issues, "{\"from\":1,\"to\":2,\"ts\":\"2026-10-01T00:00:00\"}\n" \
                         "{\"from\":2,\"to\":3,\"ts\":\"2026-10-02T00:00:00\"}\n")

      result = capture_io { @result = tool.send(:retire_map_issues, "20261010-000000") }

      assert_equal 2, @result[:count]
      assert_equal File.join(logs, "map-issues-archive", "20261010-000000.jsonl"), @result[:archive]
      assert_equal 2, File.readlines(@result[:archive]).size
      assert_equal "", File.read(issues)
      assert_includes result.first, "retired-failures=2"

      again = capture_io { @again = tool.send(:retire_map_issues, "20261010-000001") }
      assert_equal 0, @again[:count]
      assert_nil @again[:archive]
      assert_equal "", again.first
    end
  end

  private

  def with_backup_git_project
    Dir.mktmpdir("engine-lab-backup") do |container|
      project_root = File.join(container, "project")
      repo = File.join(project_root, "repo")
      backup_root = File.join(container, "backup")
      FileUtils.mkdir_p(repo)
      FileUtils.mkdir_p(backup_root)
      run_git!(repo, "init", "--quiet")
      run_git!(repo, "config", "user.email", "backup-test@example.invalid")
      run_git!(repo, "config", "user.name", "Backup Test")
      run_git!(repo, "config", "core.autocrlf", "false")
      File.write(File.join(repo, "tracked.txt"), "committed\n")
      run_git!(repo, "add", "tracked.txt")
      run_git!(repo, "commit", "--quiet", "-m", "initial")

      tool = EngineLabTool.new(
        jobs: 2, tree: "tool-test", target: nil, scripts_root: nil, package: nil
      )
      tool.instance_variable_set(:@project_root, project_root)
      tool.instance_variable_set(:@source_root, repo)
      tool.instance_variable_set(:@build_root, File.join(project_root, "build"))
      tool.instance_variable_set(:@package_root, File.join(project_root, "package"))
      tool.instance_variable_set(:@backup_root, backup_root)
      yield tool, repo, backup_root, project_root
    end
  end

  def run_git!(repo, *arguments)
    _stdout, stderr, status = Open3.capture3("git", "-C", repo, *arguments)
    raise "git #{arguments.join(' ')} failed: #{stderr}" unless status.success?
  end

end
