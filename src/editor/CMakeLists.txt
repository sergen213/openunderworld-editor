# ou_editor: the editor application (Dear ImGui workspace, EditorHooks implementation); ou-editor: ou-game's host loop
# (the engine's ou_game_app) with it plugged in. docs/ARCHITECTURE.md §1, §5.
include(${PROJECT_SOURCE_DIR}/cmake/ImGui.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/ImGuizmo.cmake)

# Every .cpp here and in panels/ (but main.cpp): new files join without touching a shared list. An OBJECT library, so
# every object reaches the executables: panels and test modules register from static initialisers in TUs nothing
# references (Panel.hpp, TestModule.hpp), which a static archive's link would drop.
file(GLOB OU_EDITOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/panels/*.cpp)
list(REMOVE_ITEM OU_EDITOR_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp)
add_library(ou_editor OBJECT ${OU_EDITOR_SOURCES})
target_include_directories(ou_editor PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ou_editor PUBLIC ou_game_app ou_edit ou_imgui ou_imguizmo)
add_executable(ou-editor main.cpp)
target_link_libraries(ou-editor PRIVATE ou_editor)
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
        XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --game-dir "$OU_GAME_DIR" --renderer "$3" --editor-test "$1" \
          --no-audio --no-movies --no-cinematics --sync-loads --width 1280 --height 720 >"$2/report.txt" 2>"$2/log.txt"
        code=$?
        cat "$2/report.txt"
        [ $code = 0 ] || grep -E 'error|editor' "$2/log.txt" | tail -n 40
        exit $code]=] $<TARGET_FILE:ou-editor> ${scenario} ${dir} ${renderer})
      set_tests_properties(editor_selftest_${name}_${renderer} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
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
  # The Profiler's GPU pass times exist only with OU_VK_PRESENT_STATS (read at renderer start).
  set_tests_properties(editor_selftest_profiler_gpu_vulkan PROPERTIES ENVIRONMENT OU_VK_PRESENT_STATS=1)
endif()
