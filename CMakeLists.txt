cmake_minimum_required(VERSION 3.25)
project(OpenUnderworldEditor VERSION 0.1.0 LANGUAGES C CXX)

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

# src/edit: editor data model (no UI). src/editor: the editor application (Dear ImGui). Each owns its CMakeLists.txt.
foreach(dir src/edit src/editor)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${dir}/CMakeLists.txt")
    add_subdirectory(${dir})
  endif()
endforeach()
