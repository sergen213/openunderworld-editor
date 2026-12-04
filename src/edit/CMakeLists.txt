# ou_edit: the editor's data model (no UI, no Dear ImGui): instance index, project documents, history, commands,
# picking. docs/ARCHITECTURE.md §4.
find_package(glm REQUIRED CONFIG)
find_package(nlohmann_json REQUIRED CONFIG)
find_package(OpenSSL REQUIRED) # SHA-256 of imported sources (Import.cpp)
include(${PROJECT_SOURCE_DIR}/cmake/Stb.cmake)
file(GLOB OU_EDIT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp) # new files join without a shared list
add_library(ou_edit STATIC ${OU_EDIT_SOURCES})
target_include_directories(ou_edit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../)
target_link_libraries(ou_edit PUBLIC ou_game ou_formats ou_collision glm::glm nlohmann_json::nlohmann_json PRIVATE ou_stb OpenSSL::Crypto)

if(OU_EDITOR_TESTS)
  file(GLOB OU_EDIT_TESTS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/edit/*.cpp)
  add_executable(ou_edit_tests ${OU_EDIT_TESTS})
  target_link_libraries(ou_edit_tests PRIVATE ou_edit ou_fx ou_audio GTest::gtest_main)
  # Real-data tests skip without OU_GAME_DIR; run them with absolute scratch XDG_DATA_HOME / XDG_CONFIG_HOME.
  gtest_discover_tests(ou_edit_tests DISCOVERY_TIMEOUT 60)
endif()
