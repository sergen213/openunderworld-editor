# ou-editor-launcher: the editor's Qt launcher and project browser (docs/launcher.md). Built when Qt 6 Widgets and
# Network are found, as the engine's ou-launcher. Projects are made with ou_edit (src/edit); the shared preferences file
# with the editor's Preferences.cpp (plain JSON, no Dear ImGui).
find_package(Qt6 6.5 COMPONENTS Widgets Network Concurrent)
find_package(Vulkan REQUIRED) # headers for the renderer probe; the loader is dlopen'ed
if(NOT Qt6_FOUND)
  message(STATUS "Qt6 Widgets/Network not found: ou-editor-launcher not built")
  return()
endif()
get_directory_property(OU_ENGINE_VERSION DIRECTORY ${OU_ENGINE_DIR} DEFINITION PROJECT_VERSION)
add_executable(ou-editor-launcher main.cpp ${PROJECT_SOURCE_DIR}/src/editor/Preferences.cpp)
target_include_directories(ou-editor-launcher PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(ou-editor-launcher PRIVATE OU_EDITOR_VERSION="${PROJECT_VERSION}" OU_ENGINE_VERSION="${OU_ENGINE_VERSION}")
target_link_libraries(ou-editor-launcher PRIVATE ou_edit ou_config ou_importer ou_locale Vulkan::Headers Qt6::Widgets Qt6::Network
                      Qt6::Concurrent ${CMAKE_DL_LIBS})
# Next to ou-editor in the build tree too: the launcher starts the ou-editor beside it.
set_target_properties(ou-editor-launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/src/editor)
install(TARGETS ou-editor-launcher RUNTIME DESTINATION bin)

if(OU_EDITOR_TESTS)
  # Offscreen, in absolute scratch XDG dirs under the build tree: config round trip (the game's config.json is read,
  # never written), project create / list / remove / locate, the wizard's refusals, the ou-editor command line; with
  # OU_GAME_DIR also the game's validation and level list (read only).
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/launcher_selftest)
  add_test(NAME editor_launcher_self_test COMMAND sh -c [=[
    case "$1" in /*) ;; *) exit 1 ;; esac
    rm -rf "$1" && mkdir -p "$1/data" "$1/config" "$1/state" || exit 1
    XDG_DATA_HOME="$1/data" XDG_CONFIG_HOME="$1/config" XDG_STATE_HOME="$1/state" QT_QPA_PLATFORM=offscreen OU_DISABLE_UPDATES=1 \
      "$0" --self-test]=] $<TARGET_FILE:ou-editor-launcher> ${dir})
  set_tests_properties(editor_launcher_self_test PROPERTIES TIMEOUT 120)
  # ou-editor as the launcher starts it, minus the launcher: no --game-dir (the launcher's config.json gives it, with
  # the renderer and window), a project whose settings.startLevel is l4_trailstart, --layout / --theme. The scenario
  # (tests/launcher/open_project.json) checks the project, the unit, the layout and the theme. Real game and a display.
  set(dir ${CMAKE_CURRENT_BINARY_DIR}/launcher_open_project)
  add_test(NAME editor_launcher_open_project COMMAND sh -c [=[
    [ -n "$OU_GAME_DIR" ] && [ -n "$DISPLAY$WAYLAND_DISPLAY" ] || exit 77
    case "$2" in /*) ;; *) exit 1 ;; esac
    rm -rf "$2" && mkdir -p "$2/data" "$2/config/openunderworld-editor" "$2/proj/levels" && cd "$2" || exit 1
    esc() { printf '%s' "$1" | sed 's/\\/\\\\/g; s/"/\\"/g'; }
    printf '{"game_dir": "%s", "renderer": "opengl", "width": 1280, "height": 720}\n' "$(esc "$OU_GAME_DIR")" \
      >"$2/config/openunderworld-editor/config.json"
    printf '{"schema": "ou-editor-project", "version": 1, "name": "Launched", "gameDir": "%s", "settings": {"startLevel": "l4_trailstart"}}\n' \
      "$(esc "$OU_GAME_DIR")" >"$2/proj/project.json"
    XDG_DATA_HOME="$2/data" XDG_CONFIG_HOME="$2/config" "$0" --project "$2/proj" --layout lighting --theme slate \
      --self-test "$1" --no-audio --no-movies --no-cinematics --sync-loads >"$2/report.txt" 2>"$2/log.txt"
    code=$?
    cat "$2/report.txt"
    [ $code = 0 ] || grep -E 'error|editor' "$2/log.txt" | tail -n 40
    exit $code]=] $<TARGET_FILE:ou-editor> ${PROJECT_SOURCE_DIR}/tests/launcher/open_project.json ${dir})
  set_tests_properties(editor_launcher_open_project PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
endif()
