# ou_editor: the editor application (Dear ImGui workspace, EditorHooks implementation); ou-editor: ou-game's host loop
# (the engine's ou_game_app) with it plugged in. docs/ARCHITECTURE.md §1, §5.
include(${PROJECT_SOURCE_DIR}/cmake/ImGui.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/ImGuizmo.cmake)

add_library(ou_editor STATIC
  EditorApp.cpp EditorCommands.cpp EditorContext.cpp Workspace.cpp CommandRegistry.cpp Selection.cpp Notifications.cpp
  Preferences.cpp EditorCamera.cpp LogCapture.cpp EditorTest.cpp EditorTestEdit.cpp EditorTestContent.cpp Content.cpp Inspector.cpp ImportExport.cpp ProjectUi.cpp ViewportTools.cpp
  panels/ViewportPanel.cpp panels/OutlinerPanel.cpp panels/DetailsPanel.cpp panels/ContentBrowserPanel.cpp
  panels/LogPanel.cpp panels/WorldSettingsPanel.cpp panels/HistoryPanel.cpp panels/AssetInspectorPanel.cpp panels/ImportExportPanel.cpp
  EditorTestPie.cpp RuntimeLog.cpp panels/PlayerPanel.cpp panels/CameraPanel.cpp panels/TriggersPanel.cpp
  panels/EnemiesPanel.cpp panels/RuntimeStatsPanel.cpp Console.cpp LevelValidation.cpp panels/ConsolePanel.cpp
  panels/ProfilerPanel.cpp panels/ValidationPanel.cpp
  RenderSettings.cpp EditorTestRender.cpp panels/RenderingPanel.cpp
  Lighting.cpp panels/LightingPanel.cpp panels/EnvironmentPanel.cpp
  Water.cpp Materials.cpp EditorTestWater.cpp panels/WaterPanel.cpp panels/MaterialsPanel.cpp
  Gameplay.cpp ScriptWiring.cpp EditorTestGameplay.cpp panels/NodeCanvas.cpp panels/InteractionPanel.cpp panels/EventGraphPanel.cpp
  AnimWorkbench.cpp UiImage.cpp EditorTestAnim.cpp panels/AnimationPanel.cpp
  AudioWorkbench.cpp FxWorkbench.cpp EditorTestAudio.cpp panels/AudioPanel.cpp panels/EffectsPanel.cpp
  Physics.cpp EditorTestPhysics.cpp panels/PhysicsPanel.cpp
  LevelTools.cpp panels/PlacementPanel.cpp Organize.cpp panels/OrganizePanel.cpp Levels.cpp panels/LevelsPanel.cpp)
target_include_directories(ou_editor PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ou_editor PUBLIC ou_game_app ou_edit ou_imgui ou_imguizmo)
add_executable(ou-editor main.cpp)
target_link_libraries(ou-editor PRIVATE ou_editor)
install(TARGETS ou-editor RUNTIME DESTINATION bin)

if(OU_EDITOR_TESTS)
  add_executable(ou_editor_shell_tests ${PROJECT_SOURCE_DIR}/tests/test_editor_shell.cpp ${PROJECT_SOURCE_DIR}/tests/test_editor_core.cpp
    ${PROJECT_SOURCE_DIR}/tests/test_editor_render.cpp)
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
  # The Profiler's GPU pass times exist only with OU_VK_PRESENT_STATS (read at renderer start).
  set_tests_properties(editor_selftest_profiler_gpu_vulkan PROPERTIES ENVIRONMENT OU_VK_PRESENT_STATS=1)
endif()
