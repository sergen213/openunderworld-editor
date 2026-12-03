# ou_edit: the editor's data model (no UI, no Dear ImGui): instance index, project documents, history, commands,
# picking. docs/ARCHITECTURE.md §4.
find_package(glm REQUIRED CONFIG)
find_package(nlohmann_json REQUIRED CONFIG)
find_package(OpenSSL REQUIRED) # SHA-256 of imported sources (Import.cpp)
include(${PROJECT_SOURCE_DIR}/cmake/Stb.cmake)
add_library(ou_edit STATIC AssetCatalog.cpp MeshInspection.cpp Project.cpp History.cpp InstanceIndex.cpp Commands.cpp Picking.cpp
            Gltf.cpp Import.cpp Validation.cpp Graphs.cpp Anim.cpp Placement.cpp Organization.cpp Arrange.cpp Clipboard.cpp LevelFiles.cpp)
target_include_directories(ou_edit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../)
target_link_libraries(ou_edit PUBLIC ou_game ou_formats ou_collision glm::glm nlohmann_json::nlohmann_json PRIVATE ou_stb OpenSSL::Crypto)

if(OU_EDITOR_TESTS)
  add_executable(ou_edit_tests ${CMAKE_SOURCE_DIR}/tests/edit/test_edit.cpp ${CMAKE_SOURCE_DIR}/tests/edit/test_edit_real.cpp ${CMAKE_SOURCE_DIR}/tests/edit/test_assets.cpp
                 ${CMAKE_SOURCE_DIR}/tests/edit/test_import.cpp
    ${CMAKE_SOURCE_DIR}/tests/edit/test_validation.cpp
    ${CMAKE_SOURCE_DIR}/tests/edit/test_graph.cpp ${CMAKE_SOURCE_DIR}/tests/edit/test_graph_real.cpp
    ${CMAKE_SOURCE_DIR}/tests/edit/test_anim_real.cpp ${CMAKE_SOURCE_DIR}/tests/edit/test_audio_real.cpp
    ${CMAKE_SOURCE_DIR}/tests/edit/test_organize.cpp)
  target_link_libraries(ou_edit_tests PRIVATE ou_edit ou_fx ou_audio GTest::gtest_main)
  # Real-data tests skip without OU_GAME_DIR; run them with absolute scratch XDG_DATA_HOME / XDG_CONFIG_HOME.
  gtest_discover_tests(ou_edit_tests DISCOVERY_TIMEOUT 60)
endif()
