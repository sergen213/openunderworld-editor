# ou_editor: the editor application (Dear ImGui workspace, EditorHooks implementation); ou-editor: ou-game's host loop
# (the engine's ou_game_app) with it plugged in. docs/ARCHITECTURE.md §1, §5.
include(${PROJECT_SOURCE_DIR}/cmake/ImGui.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/ImGuizmo.cmake)

# Every .cpp here and in panels/ (but main.cpp): new files join without touching a shared list. An OBJECT library, so
# every object reaches the executables: panels and test modules register from static initialisers in TUs nothing
# references (Panel.hpp, TestModule.hpp), which a static archive's link would drop.
file(GLOB OU_EDITOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/panels/*.cpp)
list(REMOVE_ITEM OU_EDITOR_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp)
# The agent's step vocabulary is the comment block of EditorTest.hpp, compiled in so the two cannot drift apart.
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/EditorTest.hpp OU_STEP_HEADER)
string(FIND "${OU_STEP_HEADER}" "#pragma once" OU_STEP_END)
string(SUBSTRING "${OU_STEP_HEADER}" 0 ${OU_STEP_END} OU_STEP_DOC)
# ... plus the leading comment of every test module (EditorTest*.cpp: their steps and probes), so a module's steps reach the
# agent without anyone editing EditorTest.hpp.
file(GLOB OU_STEP_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/EditorTest?*.cpp)
list(SORT OU_STEP_MODULES)
foreach(m ${OU_STEP_MODULES})
  file(READ ${m} OU_STEP_MODULE)
  if(OU_STEP_MODULE MATCHES "^((//[^\n]*\n)+)")
    string(APPEND OU_STEP_DOC "\n" "${CMAKE_MATCH_1}")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${m})
endforeach()
configure_file(AgentHelp.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/AgentHelp.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/EditorTest.hpp)
list(APPEND OU_EDITOR_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/AgentHelp.cpp)
add_library(ou_editor OBJECT ${OU_EDITOR_SOURCES})
target_include_directories(ou_editor PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ou_editor PUBLIC ou_game_app ou_edit ou_agent ou_imgui ou_imguizmo ou_project)
get_directory_property(OU_ENGINE_VER DIRECTORY ${OU_ENGINE_DIR} DEFINITION PROJECT_VERSION)
target_compile_definitions(ou_editor PRIVATE OU_EDITOR_VERSION="${PROJECT_VERSION}" OU_ENGINE_VERSION="${OU_ENGINE_VER}")
add_executable(ou-editor main.cpp)
target_link_libraries(ou-editor PRIVATE ou_editor ou_config) # ou_config: the configured game directory (main.cpp)
target_compile_definitions(ou-editor PRIVATE OU_EDITOR_VERSION="${PROJECT_VERSION}")
install(TARGETS ou-editor RUNTIME DESTINATION bin)

if(OU_EDITOR_TESTS)
  file(GLOB OU_EDITOR_SHELL_TESTS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/test_editor_*.cpp)
  add_executable(ou_editor_shell_tests ${OU_EDITOR_SHELL_TESTS})
  target_link_libraries(ou_editor_shell_tests PRIVATE ou_editor GTest::gtest_main)
  gtest_discover_tests(ou_editor_shell_tests DISCOVERY_TIMEOUT 30)
  # Editor scenarios (EditorTest.hpp) against the real game data in a window: OU_GAME_DIR and a display, else 77. The
  # XDG dirs are absolute scratch dirs under the build tree (a relative or missing one would reach the user's saves and
  # config); screenshots land in the scenario's scratch dir.
  file(GLOB OU_EDITOR_TESTS_JSON CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/editor/*.json)
  foreach(scenario ${OU_EDITOR_TESTS_JSON})
    get_filename_component(name ${scenario} NAME_WE)
    foreach(renderer opengl vulkan)
      set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/${name}_${renderer})
      add_test(NAME editor_selftest_${name}_${renderer} COMMAND sh -c [=[
        [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
        case "$2" in /*) ;; *) exit 1 ;; esac
        rm -rf "$2" && mkdir -p "$2/data" "$2/config" && cd "$2" || exit 1
        XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --self-test "$1" \
          --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/report.txt" 2>"$2/log.txt"
        code=$?
        cat "$2/report.txt"
        [ $code = 0 ] || grep -E 'error|editor' "$2/log.txt" | tail -n 40
        exit $code]=] $<TARGET_FILE:ou-editor> ${scenario} ${dir} ${renderer})
      set_tests_properties(editor_selftest_${name}_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "OU_AGENT_MOCK=$<TARGET_FILE:ou_mock_agent>;OU_AGENT_FAKE_DIR=${PROJECT_SOURCE_DIR}/tests/agent/fake")
    endforeach()
  endforeach()
  # Crash recovery: run 1 edits, autosaves and dies by SIGKILL (exit 137, no shutdown); run 2 reopens the same project
  # directory, is offered the autosave and recovers it (tests/editor/recovery/).
  foreach(renderer opengl vulkan)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/crash_recovery_${renderer})
    add_test(NAME editor_selftest_crash_recovery_${renderer} COMMAND sh -c [=[
      [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
      case "$2" in /*) ;; *) exit 1 ;; esac
      rm -rf "$2" && mkdir -p "$2/data" "$2/config" && cd "$2" || exit 1
      run() {
        XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --editor-test "$1/$4.json" \
          --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/$4.report.txt" 2>"$2/$4.log.txt"
      }
      run "$@" 1_crash; code=$?
      cat "$2/1_crash.report.txt"
      [ $code = 137 ] || { echo "run 1 ended with $code, not SIGKILL (137)"; grep -E 'error|editor' "$2/1_crash.log.txt" | tail -n 40; exit 1; }
      run "$@" 2_recover; code=$?
      cat "$2/2_recover.report.txt"
      [ $code = 0 ] || grep -E 'error|editor' "$2/2_recover.log.txt" | tail -n 40
      exit $code]=] $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/editor/recovery ${dir} ${renderer})
    set_tests_properties(editor_selftest_crash_recovery_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
  endforeach()
  # The agent bridge as an agent CLI uses it: ou-editor runs a live session (tests/agent/live.json) and tests/agent/mcp_client.py
  # launches the session's own MCP config command (`ou-editor --agent-bridge-stdio`) and drives the tools over stdio.
  find_program(OU_PYTHON3 python3)
  foreach(renderer opengl vulkan)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/agent_external_${renderer})
    add_test(NAME editor_agent_external_${renderer} COMMAND sh -c [=[
      [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] && [ -n "$5" ] || exit 77
      case "$2" in /*) ;; *) exit 1 ;; esac
      rm -rf "$2" && mkdir -p "$2/data" "$2/config" && cd "$2" || exit 1
      XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --self-test "$1" \
        --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/report.txt" 2>"$2/log.txt" &
      editor=$!
      "$5" "$4" "$editor" "$2/out"; code=$?
      kill -KILL $editor 2>/dev/null; wait $editor 2>/dev/null
      rm -f "${XDG_RUNTIME_DIR:-/tmp}"/ou-editor/agent-$editor-* 2>/dev/null
      [ $code = 0 ] || grep -E 'error|agent' "$2/log.txt" | tail -n 30
      exit $code]=] $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/agent/live.json ${dir} ${renderer}
      ${PROJECT_SOURCE_DIR}/tests/agent/mcp_client.py "${OU_PYTHON3}")
    set_tests_properties(editor_agent_external_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
  endforeach()
  # The Profiler's GPU pass times exist only with OU_VK_PRESENT_STATS (read at renderer start).
  set_tests_properties(editor_selftest_profiler_gpu_vulkan PROPERTIES ENVIRONMENT OU_VK_PRESENT_STATS=1)
  # `ou-game --editor --self-test FILE` reaches ou-editor's scenario runner (entry.cpp forwards the arguments; on PATH
  # here): a missing scenario is ou-editor's "editor test" error, exit 2, before any window.
  add_test(NAME editor_game_launch_self_test COMMAND sh -c [=[
    out=$(PATH="$1:$PATH" "$0" --editor --self-test /nonexistent/editor-test.json 2>&1); code=$?
    echo "$out"
    [ $code = 2 ] && echo "$out" | grep -q 'ou-editor: editor test /nonexistent/editor-test.json']=] $<TARGET_FILE:ou-game> $<TARGET_FILE_DIR:ou-editor>)
  # The game carries no editor: no Dear ImGui / ImGuizmo and no ou::editor / ou::edit symbol in ou-game, none of them
  # in its shared libraries (ou-editor must show ImGui, else the check proves nothing).
  add_test(NAME editor_game_links_no_editor COMMAND sh -c [=[
    nm -C "$1" | grep -q 'ImGui::' || { echo "no ImGui symbols in ou-editor: the check would prove nothing"; exit 1; }
    [ "$(nm "$0" | head -c 1)" ] || { echo "no symbols in ou-game"; exit 1; }
    bad=$(nm -C "$0" | grep -E 'ImGui|ImGuizmo|ou::editor::|ou::edit::' | head -n 5)
    [ -z "$bad" ] || { echo "ou-game links editor code:"; echo "$bad"; exit 1; }
    ! ldd "$0" | grep -Ei 'imgui|ou-editor']=] $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor>)
  # Protected-system regression from the editor side: the engine's ballcourt lever input script through ou-game, then
  # through ou-editor's Play (tests/determinism/play_determinism.json), with OU_STATE_HASH_LOG: the first 360 ticks'
  # World::stateHash must be the same sequence (the attached editor leaves the simulation as the game runs it).
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/play_determinism)
  add_test(NAME editor_play_determinism COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 scenario=$2 script=$3 dir=$4 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" && cd "$dir" || exit 1
    run() {
      tag=$1 bin=$2; shift 2
      XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --input-script "$script" --no-audio \
        --no-movies --no-cinematics --sync-loads --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    run game "$game" --frames 420 || { echo "ou-game failed"; tail -n 20 "$dir/game.log"; exit 1; }
    run editor "$editor" --self-test "$scenario" || { echo "ou-editor failed"; cat "$dir/editor.out"; exit 1; }
    head -n $n "$dir/game.hashes" >"$dir/game.first" && head -n $n "$dir/editor.hashes" >"$dir/editor.first"
    [ "$(wc -l <"$dir/game.first")" = $n ] && [ "$(wc -l <"$dir/editor.first")" = $n ] || { echo "fewer than $n ticks logged"; exit 1; }
    echo "game:   $(sed -n "${n}p" "$dir/game.first")"; echo "editor: $(sed -n "${n}p" "$dir/editor.first")"
    diff "$dir/game.first" "$dir/editor.first" | head -n 6
    cmp -s "$dir/game.first" "$dir/editor.first"]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/determinism/play_determinism.json
    ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir})
  set_tests_properties(editor_play_determinism PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
  # `ou-game --project DIR` (engine app/game/PlayProject.hpp) plays what the editor made: tests/project_play/make_project.json
  # authors a ballcourt project (an intro raised, an event graph moving an object) and saves it; then the lever input
  # script runs through ou-game without it, ou-game with it and ou-editor --project's Play. The project must change the
  # simulation (stateHash) and the standalone game must simulate it as the editor's Play does (first 360 ticks equal).
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/project_play)
  add_test(NAME editor_game_project_play COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 make=$2 play=$3 script=$4 dir=$5 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" && cd "$dir" || exit 1
    run() {
      tag=$1 bin=$2; shift 2
      XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --no-audio \
        --no-movies --no-cinematics --sync-loads --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    run make "$editor" --self-test "$make" || { echo "making the project failed"; cat "$dir/make.out"; exit 1; }
    [ -f proj/levels/l4_ballcourt.json ] && [ -f proj/levels/l4_ballcourt.graph.json ] || { echo "no project documents"; ls -R proj; exit 1; }
    run plain "$game" --input-script "$script" --frames 420 || { echo "ou-game failed"; tail -n 20 plain.log; exit 1; }
    run project "$game" --input-script "$script" --frames 420 --project "$dir/proj" || { echo "ou-game --project failed"; tail -n 20 project.log; exit 1; }
    grep 'ou-game: project ' project.log
    grep -q 'ou-game: project PlayFixture: 1 level override documents, 1 event graphs' project.log || { echo "--project not applied"; exit 1; }
    run editor "$editor" --input-script "$script" --project "$dir/proj" --self-test "$play" || { echo "ou-editor failed"; cat editor.out; exit 1; }
    for t in plain project editor; do
      head -n $n $t.hashes >$t.first
      [ "$(wc -l <$t.first)" = $n ] || { echo "$t: fewer than $n ticks logged"; exit 1; }
      echo "$t: $(sed -n "${n}p" $t.first)"
    done
    cmp -s plain.first project.first && { echo "the project changed nothing"; exit 1; }
    diff project.first editor.first | head -n 6
    cmp -s project.first editor.first]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/project_play/make_project.json
    ${PROJECT_SOURCE_DIR}/tests/determinism/play_determinism.json ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir})
  set_tests_properties(editor_game_project_play PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  # Play in Game Window and live reload (docs/play-in-game.md). Runs of the ballcourt lever script on an editor-made
  # project: ou-game --project on a changed project (the reference), the editor's Play in Game Window starting the game
  # (game-play: the editor builds the command line: level, spawn, renderer, --project-watch) on the unchanged project, and
  # ou-game --project-watch whose project is swapped for the changed one before its first tick (it must then equal the
  # reference, tick for tick), then given half a save (refused, the run goes on) and a good project mid-run (reloaded).
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/project_launch)
  add_test(NAME editor_game_project_launch COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 make=$2 script=$3 dir=$4 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" "$dir/state" && cd "$dir" || exit 1
    export PATH="$(dirname "$game"):$PATH" XDG_STATE_HOME="$dir/state"
    run() { # tag bin args...: ou-game / ou-editor with the common flags, its state hashes in <tag>.hashes
      tag=$1 bin=$2; shift 2
      XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --no-audio --no-movies --no-cinematics --sync-loads \
        --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    first() { head -n $n "$dir/$1.hashes" >"$dir/$1.first"; [ "$(wc -l <"$dir/$1.first")" = $n ] || { echo "$1: fewer than $n ticks logged"; exit 1; }; }
    run make "$editor" --self-test "$make" || { echo "making the project failed"; cat make.out; exit 1; }
    cp -r proj projB && cp -r proj projR && cp -r proj projL
    sed -i 's/"every": *30/"every": 45/' projB/levels/l4_ballcourt.graph.json
    grep -q '"every": 45' projB/levels/l4_ballcourt.graph.json || { echo "the changed project was not made"; exit 1; }
    # 1. the reference: ou-game --project on the project as the editor saved it
    run base "$game" --input-script "$script" --frames 420 --project "$dir/proj" || { echo "ou-game failed"; tail -n 20 base.log; exit 1; }
    first base
    # 2. started by the editor's Play in Game Window on that project: the same run, tick for tick
    cat >launch.json <<EOF
{"version": 1, "name": "launch", "maxFrames": 40000, "steps": [
  {"do": "wait-frames", "frames": 10},
  {"do": "open-level", "unit": "l4_ballcourt", "spawn": [-20066, 14150, 3540, 0]},
  {"do": "wait-frames", "frames": 20},
  {"do": "game-args", "args": "--no-audio --sync-loads --width 1280 --height 720 --input-script $script --frames 420"},
  {"do": "game-play"},
  {"do": "game-wait", "timeoutMs": 180000},
  {"expect": "game.state", "eq": "exited"},
  {"expect": "game.exitCode", "eq": 0},
  {"expect": "game.arg:--project-watch", "eq": true}
]}
EOF
    run launch "$editor" --project "$dir/projL" --self-test launch.json || { echo "the launched game failed"; cat launch.out; tail -n 20 launch.log; exit 1; }
    first launch
    echo "base:   $(sed -n "${n}p" base.first)"; echo "launch: $(sed -n "${n}p" launch.first)"
    cmp -s base.first launch.first || { diff base.first launch.first | head -n 6; echo "the launched game differs from ou-game --project"; exit 1; }
    # 3. the changed project swapped in under a watching ou-game before its first tick, then half a save, then a good one
    run fresh "$game" --input-script "$script" --frames 420 --project "$dir/projB" || { echo "ou-game failed"; tail -n 20 fresh.log; exit 1; }
    first fresh
    cmp -s base.first fresh.first && { echo "the changed project changed nothing"; exit 1; }
    (run reload "$game" --input-script "$script" --frames 600 --project "$dir/projR" --project-watch) &
    pid=$!
    until grep -q 'ou-game: project PlayFixture' reload.log 2>/dev/null; do kill -0 $pid 2>/dev/null || break; sleep 0.02; done
    cp -r projB/. projR/
    until grep -q 'reloaded at tick' reload.log 2>/dev/null; do kill -0 $pid 2>/dev/null || break; sleep 0.1; done
    echo '{"unit": "l4_ballcourt", "nodes": [' >projR/levels/l4_ballcourt.graph.json   # half a save
    until grep -q 'reload refused' reload.log 2>/dev/null; do kill -0 $pid 2>/dev/null || break; sleep 0.1; done
    sed 's/"every": *45/"every": 60/' projB/levels/l4_ballcourt.graph.json >projR/levels/l4_ballcourt.graph.json
    wait $pid; code=$?
    grep -E 'ou-game: project|reload refused' reload.log
    [ $code = 0 ] || { echo "ou-game --project-watch ended with $code"; exit 1; }
    [ "$(grep -c 'reloaded at tick' reload.log)" = 2 ] || { echo "expected a reload before the first tick and one after the refusal"; exit 1; }
    grep -q 'reloaded at tick 0:' reload.log || { echo "the first reload was not before tick 0"; exit 1; }
    at=$(grep 'reloaded at tick' reload.log | tail -n 1 | sed 's/.*reloaded at tick \([0-9]*\).*/\1/')
    [ "$at" -gt 0 ] && [ "$at" -lt 1000 ] || { echo "the second reload was at tick $at"; exit 1; }
    m=$(( at < n ? at : n ))
    head -n $m reload.hashes >reload.first; head -n $m fresh.hashes >fresh.m
    echo "fresh: $(sed -n "${m}p" fresh.m)"; echo "reload: $(sed -n "${m}p" reload.first)"
    diff fresh.m reload.first | head -n 6
    cmp -s fresh.m reload.first]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/project_play/make_project.json
    ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir})
  set_tests_properties(editor_game_project_launch PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  # Play in Game Window from the editor (tests/game_window/): the unsaved-changes prompt, the child game, a save reaching it
  # while it runs, Stop Game; the editor's renderer is the game's.
  foreach(renderer opengl vulkan)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/play_in_game_${renderer})
    add_test(NAME editor_selftest_play_in_game_${renderer} COMMAND sh -c [=[
      [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
      case "$2" in /*) ;; *) exit 1 ;; esac
      rm -rf "$2" && mkdir -p "$2/data" "$2/config" "$2/state" && cd "$2" || exit 1
      export PATH="$(dirname "$4"):$PATH" XDG_STATE_HOME="$2/state"
      XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --level 'pc-w\l4_ballcourt.drm' \
        --spawn -20066,14150,3540,0 --self-test "$1" --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/report.txt" 2>"$2/log.txt"
      code=$?
      cat "$2/report.txt"
      [ $code = 0 ] || { grep -E 'error|editor|game' "$2/log.txt" | tail -n 40; tail -n 30 "$2"/state/openunderworld-editor/logs/game-*.log 2>/dev/null; }
      exit $code]=] $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/game_window/play_in_game.json ${dir} ${renderer} $<TARGET_FILE:ou-game>)
    set_tests_properties(editor_selftest_play_in_game_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  endforeach()
  # The whole flow (tests/ship/ship.json): edit, save, the launched game reloads, Stop, install, export, import.
  foreach(renderer opengl vulkan)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/ship_${renderer})
    add_test(NAME editor_selftest_ship_${renderer} COMMAND sh -c [=[
      [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
      case "$2" in /*) ;; *) exit 1 ;; esac
      rm -rf "$2" && mkdir -p "$2/data" "$2/config" "$2/state" && cd "$2" || exit 1
      export PATH="$(dirname "$4"):$PATH" XDG_STATE_HOME="$2/state"
      XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --level 'pc-w\l4_ballcourt.drm' \
        --spawn -20066,14150,3540,0 --self-test "$1" --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/report.txt" 2>"$2/log.txt"
      code=$?
      cat "$2/report.txt"
      [ $code = 0 ] || { grep -E 'error|editor|game' "$2/log.txt" | tail -n 40; tail -n 30 "$2"/state/openunderworld-editor/logs/game-*.log 2>/dev/null; }
      exit $code]=] $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/ship/ship.json ${dir} ${renderer} $<TARGET_FILE:ou-game>)
    set_tests_properties(editor_selftest_ship_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  endforeach()
  # Install to Game, Export Package and the game launcher's side (docs/packages.md): the editor installs a project and
  # makes it active, ou-game --config plays it exactly as ou-game --project plays the folder; the exported package is
  # imported by `ou-project` alone (no editor, a fresh data home) and plays the same; misplaced imports are refused.
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/install_share)
  add_test(NAME editor_install_share COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 make=$2 script=$3 dir=$4 pj=$5 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" "$dir/state" "$dir/data2" "$dir/config2" && cd "$dir" || exit 1
    export PATH="$(dirname "$game"):$PATH" XDG_STATE_HOME="$dir/state"
    run() { # tag data config bin args...
      tag=$1 data=$2 conf=$3 bin=$4; shift 4
      XDG_DATA_HOME="$data" XDG_CONFIG_HOME="$conf" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --no-audio --no-movies --no-cinematics --sync-loads \
        --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    first() { head -n $n "$dir/$1.hashes" >"$dir/$1.first"; [ "$(wc -l <"$dir/$1.first")" = $n ] || { echo "$1: fewer than $n ticks logged"; exit 1; }; }
    run make "$dir/data" "$dir/config" "$editor" --self-test "$make" || { echo "making the project failed"; cat make.out; exit 1; }
    # the reference: the project folder itself
    run base "$dir/data" "$dir/config" "$game" --input-script "$script" --frames 420 --project "$dir/proj" || { echo "ou-game failed"; tail -n 20 base.log; exit 1; }
    first base
    # 1. the editor: install, make active, export, refused imports, then the game the launcher's way
    cat >share.json <<EOF
{"version": 1, "name": "install", "maxFrames": 40000, "steps": [
  {"do": "wait-frames", "frames": 10},
  {"expect": "share.isInstalled", "eq": false},
  {"do": "command", "id": "file.update-installed", "fails": true},
  {"do": "share-install"},
  {"do": "wait-frames", "frames": 3},
  {"expect": "share.isInstalled", "eq": true},
  {"expect": "share.installed", "eq": "PlayFixture"},
  {"expect": "prompt.title", "eq": "Install to Game"},
  {"expect": "prompt.buttons", "eq": ["Make active and launch", "Make active", "Not now"]},
  {"do": "prompt", "button": "Make active"},
  {"do": "wait-frames", "frames": 3},
  {"expect": "share.active", "eq": "PlayFixture"},
  {"do": "share-install", "update": true},
  {"do": "wait-frames", "frames": 3},
  {"do": "share-export", "file": "$dir/pkg.ouproject"},
  {"do": "wait-frames", "frames": 3},
  {"do": "share-import", "file": "$dir/pkg.ouproject", "dest": "$OU_GAME_DIR/inside-game", "fails": true},
  {"do": "share-import", "file": "$dir/pkg.ouproject", "dest": "$dir/proj", "fails": true},
  {"do": "share-import", "file": "$dir/pkg.ouproject", "dest": "$dir/imported"},
  {"do": "share-import", "file": "$dir/missing.ouproject", "dest": "$dir/imported2", "fails": true},
  {"do": "game-args", "args": "--no-audio --sync-loads --width 1280 --height 720 --renderer opengl --level 'pc-w\\\\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --input-script $script --frames 420"},
  {"do": "share-game"},
  {"do": "game-wait", "timeoutMs": 180000},
  {"expect": "game.state", "eq": "exited"},
  {"expect": "game.exitCode", "eq": 0},
  {"expect": "game.arg:--project", "eq": false},
  {"expect": "game.arg:--config", "eq": true}
]}
EOF
    XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/installed.hashes" "$editor" --game-dir "$OU_GAME_DIR" --renderer opengl \
      --project "$dir/proj" --self-test share.json --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >share.out 2>share.log \
      || { echo "the editor scenario failed"; cat share.out; tail -n 20 share.log; tail -n 20 state/openunderworld-editor/logs/game-*.log; exit 1; }
    [ -f "$dir/imported/project.json" ] || { echo "the import did not make the project"; exit 1; }
    [ ! -e "$OU_GAME_DIR/inside-game" ] || { echo "an import reached the game folder"; exit 1; }
    grep -q 'project PlayFixture:' state/openunderworld-editor/logs/game-*.log || { echo "the installed game did not play the project"; exit 1; }
    first installed
    cmp -s base.first installed.first || { diff base.first installed.first | head -n 6; echo "the installed project plays differently from the folder"; exit 1; }
    # 2. the package alone: ou-project imports and activates it in a fresh data home (no editor), ou-game --config plays it
    export XDG_DATA_HOME="$dir/data2" XDG_CONFIG_HOME="$dir/config2"
    "$pj" verify pkg.ouproject | grep -q 'PlayFixture' || { echo "verify failed"; exit 1; }
    "$pj" import pkg.ouproject | grep -qx PlayFixture || { echo "import failed"; exit 1; }
    "$pj" activate PlayFixture && "$pj" list | grep -q '^\* PlayFixture' || { echo "activate failed"; exit 1; }
    "$pj" import pkg.ouproject >/dev/null && [ "$("$pj" list | wc -l)" = 2 ] || { echo "a second import must be its own entry"; exit 1; }
    run pkg "$dir/data2" "$dir/config2" "$game" --config "$dir/config2/openunderworld/config.json" --input-script "$script" --frames 420 || { echo "ou-game failed"; tail -n 20 pkg.log; exit 1; }
    grep -q 'project PlayFixture:' pkg.log || { echo "the config's active project was not played"; exit 1; }
    first pkg
    cmp -s base.first pkg.first || { diff base.first pkg.first | head -n 6; echo "the imported package plays differently"; exit 1; }
    # 3. --no-project wins over the config, and a removed active project is a warning and the plain game
    run plain "$dir/data2" "$dir/config2" "$game" --config "$dir/config2/openunderworld/config.json" --no-project --frames 5 || { echo "ou-game failed"; exit 1; }
    ! grep -q 'project PlayFixture:' plain.log || { echo "--no-project still played the project"; exit 1; }
    "$pj" remove PlayFixture-2; "$pj" remove PlayFixture
    run gone "$dir/data2" "$dir/config2" "$game" --config "$dir/config2/openunderworld/config.json" --frames 5 || { echo "ou-game failed"; exit 1; }
    ! grep -q 'project PlayFixture:' gone.log || { echo "a removed project was played"; exit 1; }
    echo "base:      $(sed -n "${n}p" base.first)"; echo "installed: $(sed -n "${n}p" installed.first)"; echo "package:   $(sed -n "${n}p" pkg.first)"]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/project_play/make_project.json
    ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir} $<TARGET_FILE:ou-project>)
  set_tests_properties(editor_install_share PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200)
  # The same with an animation edit (tests/project_play/make_anim_project.json: Lara's ng_idle at twice the speed): the
  # project must change the simulation and ou-game --project must play the edited clip as the editor's Play does, tick for tick.
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/project_play_anim)
  add_test(NAME editor_game_project_play_anim COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 make=$2 play=$3 script=$4 dir=$5 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" && cd "$dir" || exit 1
    run() {
      tag=$1 bin=$2; shift 2
      XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --no-audio \
        --no-movies --no-cinematics --sync-loads --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    run make "$editor" --self-test "$make" || { echo "making the project failed"; cat "$dir/make.out"; exit 1; }
    [ -f proj/animations/lara.json ] || { echo "no animation document"; ls -R proj; exit 1; }
    run plain "$game" --input-script "$script" --frames 420 || { echo "ou-game failed"; tail -n 20 plain.log; exit 1; }
    run project "$game" --input-script "$script" --frames 420 --project "$dir/proj" || { echo "ou-game --project failed"; tail -n 20 project.log; exit 1; }
    grep 'ou-game: project ' project.log
    grep -q 'ou-game: project AnimFixture: 0 level override documents, 0 event graphs, 1 animation override sets' project.log || { echo "--project not applied"; exit 1; }
    run editor "$editor" --input-script "$script" --project "$dir/proj" --self-test "$play" || { echo "ou-editor failed"; cat editor.out; exit 1; }
    for t in plain project editor; do
      head -n $n $t.hashes >$t.first
      [ "$(wc -l <$t.first)" = $n ] || { echo "$t: fewer than $n ticks logged"; exit 1; }
      echo "$t: $(sed -n "${n}p" $t.first)"
    done
    cmp -s plain.first project.first && { echo "the project changed nothing"; exit 1; }
    diff project.first editor.first | head -n 6
    cmp -s project.first editor.first]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/project_play/make_anim_project.json
    ${PROJECT_SOURCE_DIR}/tests/determinism/play_determinism.json ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir})
  set_tests_properties(editor_game_project_play_anim PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  # Live reload of an animation edit: a watching ou-game on a project WITHOUT the edit has the animation document copied
  # in right after it started; its first reload (before tick 0) must play exactly as ou-game --project on the edited
  # project does, tick for tick (World::reloadAnims through ProjectWatch), and differ from the unedited game.
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/project_reload_anim)
  add_test(NAME editor_game_project_reload_anim COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    game=$0 editor=$1 make=$2 script=$3 dir=$4 n=360
    case "$dir" in /*) ;; *) exit 1 ;; esac
    rm -rf "$dir" && mkdir -p "$dir/data" "$dir/config" && cd "$dir" || exit 1
    run() {
      tag=$1 bin=$2; shift 2
      XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" OU_STATE_HASH_LOG="$dir/$tag.hashes" "$bin" --game-dir "$OU_GAME_DIR" \
        --renderer opengl --level 'pc-w\l4_ballcourt.drm' --spawn -20066,14150,3540,0 --no-audio \
        --no-movies --no-cinematics --sync-loads --width 1280 --height 720 "$@" >"$dir/$tag.out" 2>"$dir/$tag.log"
    }
    run make "$editor" --self-test "$make" || { echo "making the project failed"; cat "$dir/make.out"; exit 1; }
    [ -f proj/animations/lara.json ] || { echo "no animation document"; ls -R proj; exit 1; }
    cp -r proj projR && rm -rf projR/animations
    run plain "$game" --input-script "$script" --frames 420 || { echo "ou-game failed"; tail -n 20 plain.log; exit 1; }
    run fresh "$game" --input-script "$script" --frames 420 --project "$dir/proj" || { echo "ou-game --project failed"; tail -n 20 fresh.log; exit 1; }
    (run reload "$game" --input-script "$script" --frames 600 --project "$dir/projR" --project-watch) &
    pid=$!
    until grep -q 'ou-game: project AnimFixture' reload.log 2>/dev/null; do kill -0 $pid 2>/dev/null || break; sleep 0.02; done
    cp -r proj/animations projR/
    wait $pid; code=$?
    grep -E 'ou-game: project|reload' reload.log
    [ $code = 0 ] || { echo "ou-game --project-watch ended with $code"; exit 1; }
    grep -q 'reloaded at tick 0:' reload.log || { echo "no reload before tick 0"; exit 1; }
    for t in plain fresh reload; do
      head -n $n $t.hashes >$t.first
      [ "$(wc -l <$t.first)" = $n ] || { echo "$t: fewer than $n ticks logged"; exit 1; }
      echo "$t: $(sed -n "${n}p" $t.first)"
    done
    cmp -s plain.first fresh.first && { echo "the animation edit changed nothing"; exit 1; }
    diff fresh.first reload.first | head -n 6
    cmp -s fresh.first reload.first]=]
    $<TARGET_FILE:ou-game> $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/project_play/make_anim_project.json
    ${OU_ENGINE_DIR}/tests/replays/ballcourt_door_lever.txt ${dir})
  set_tests_properties(editor_game_project_reload_anim PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
  # The keyboard shortcut reference is the registry's: docs/shortcuts.md must be `ou-editor --list-commands`'s output.
  add_test(NAME editor_shortcuts_doc COMMAND sh -c [=["$0" --list-commands | diff -u "$1" -]=] $<TARGET_FILE:ou-editor>
    ${PROJECT_SOURCE_DIR}/docs/shortcuts.md)
  # docs/agent-reference.md is the agent's reference: the editor's own output (rules, permission classes, step vocabulary).
  add_test(NAME editor_agent_reference_doc COMMAND sh -c [=["$0" --agent-reference | diff -u "$1" -]=] $<TARGET_FILE:ou-editor>
    ${PROJECT_SOURCE_DIR}/docs/agent-reference.md)
  add_test(NAME editor_version COMMAND sh -c [=[v=$("$0" --version) && echo "$v" && [ "$v" = "ou-editor $1" ]]=] $<TARGET_FILE:ou-editor> ${PROJECT_VERSION})
  # Without --game-dir and with no configured one (scratch XDG dirs: no launcher or game config), ou-editor says how to
  # set it (the launcher) and exits 2 before any window; --list-layouts / --list-themes feed the launcher's choices.
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/editor_selftest/no_game_dir)
  add_test(NAME editor_no_game_dir COMMAND sh -c [=[
    case "$1" in /*) ;; *) exit 1 ;; esac
    rm -rf "$1" && mkdir -p "$1/data" "$1/config" || exit 1
    out=$(XDG_DATA_HOME="$1/data" XDG_CONFIG_HOME="$1/config" "$0" 2>&1); code=$?
    echo "$out"
    [ $code = 2 ] && echo "$out" | grep -q 'ou-editor-launcher' || exit 1
    "$0" --list-layouts | grep -q '^level-design	Level Design$' && "$0" --list-themes | grep -q '^dark	Dark$']=] $<TARGET_FILE:ou-editor> ${dir})
endif()
