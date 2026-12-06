cmake_minimum_required(VERSION 3.25)
project(OpenUnderworldEditor VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The engine: the OpenUnderworld repository, pinned as the `engine` submodule. Point OU_ENGINE_DIR at another checkout
# (e.g. a game worktree) to build the editor against it.
set(OU_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/engine" CACHE PATH "OpenUnderworld engine source tree")
option(OU_EDITOR_TESTS "Build the editor's tests" ON)
option(OU_ENGINE_TESTS "Also build the engine's own test suite" OFF)
if(NOT EXISTS "${OU_ENGINE_DIR}/CMakeLists.txt")
  message(FATAL_ERROR "OU_ENGINE_DIR=${OU_ENGINE_DIR} has no CMakeLists.txt (run: git submodule update --init)")
endif()
set(OU_BUILD_TESTS ${OU_ENGINE_TESTS} CACHE BOOL "engine tests (set through OU_ENGINE_TESTS)" FORCE)
add_subdirectory(${OU_ENGINE_DIR} engine)

if(OU_EDITOR_TESTS)
  enable_testing()
  find_package(GTest REQUIRED)
  include(GoogleTest)
endif()

# src/edit: editor data model (no UI). src/editor: the editor application (Dear ImGui). src/launcher: ou-editor-launcher
# (Qt). Each owns its CMakeLists.txt.
foreach(dir src/edit src/agent src/editor src/launcher)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${dir}/CMakeLists.txt")
    add_subdirectory(${dir})
  endif()
endforeach()

# `cmake --install`: ou-editor (src/editor), ou-editor-launcher (src/launcher, with Qt), the engine's ou-game and tools
# (its own install rules), and the manual (docs/README.md is its index) under share/doc/OpenUnderworldEditor.
# tools/package.sh makes the tarball from it.
include(GNUInstallDirs)
install(FILES README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR}/manual FILES_MATCHING PATTERN "*.md" PATTERN audit EXCLUDE)
install(FILES packaging/ou-editor.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${OU_ENGINE_DIR}/packaging/openunderworld.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
  RENAME ou-editor.svg)
if(OU_EDITOR_TESTS)
  # The installed tree works: the programs and the manual are there, the installed ou-editor starts (--version), the
  # launcher (when built) too, and the installed ou-game knows --project. Stripped, into the build tree (nothing outside
  # it is touched).
  set(_launcher "")
  if(TARGET ou-editor-launcher)
    set(_launcher bin/ou-editor-launcher)
  endif()
  add_test(NAME editor_install_smoke COMMAND sh -c [=[
    rm -rf "$1" && cmake --install "$0" --prefix "$1" --strip >/dev/null || exit 1
    for f in bin/ou-editor bin/ou-game share/doc/OpenUnderworldEditor/README.md share/doc/OpenUnderworldEditor/manual/README.md \
             share/doc/OpenUnderworldEditor/manual/shortcuts.md share/doc/OpenUnderworldEditor/manual/launcher.md $2; do
      [ -e "$1/$f" ] || { echo "not installed: $f"; exit 1; }
    done
    [ ! -e "$1/share/doc/OpenUnderworldEditor/manual/audit" ] || { echo "internal audit notes installed"; exit 1; }
    [ -z "$2" ] || QT_QPA_PLATFORM=offscreen "$1/$2" --version || exit 1
    "$1/bin/ou-editor" --version && "$1/bin/ou-game" --help 2>&1 | grep -q -- '--project DIR']=] ${CMAKE_BINARY_DIR} ${CMAKE_BINARY_DIR}/install-smoke
    "${_launcher}")
  set_tests_properties(editor_install_smoke PROPERTIES TIMEOUT 300)
endif()
