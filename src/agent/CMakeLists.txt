# ou_agent: the editor's agent bridge core (no UI, no Dear ImGui, no engine): a local MCP server over a Unix socket, the
# tool broker with permissions / turn limits, project-confined file access and the stdio proxy the agent CLIs launch.
# docs/agent.md. The editor side (tools bound to EditorContext) is src/editor/Agent*.cpp.
find_package(nlohmann_json REQUIRED CONFIG)
find_package(Threads REQUIRED)
# ou_stb (stb_image_write, PNG for screenshots) is made by src/edit/CMakeLists.txt, which is added first.
file(GLOB OU_AGENT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ou_agent STATIC ${OU_AGENT_SOURCES})
target_include_directories(ou_agent PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../)
target_link_libraries(ou_agent PUBLIC nlohmann_json::nlohmann_json Threads::Threads PRIVATE ou_stb)

if(OU_EDITOR_TESTS)
  file(GLOB OU_AGENT_TESTS CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/agent/*.cpp)
  add_executable(ou_agent_tests ${OU_AGENT_TESTS})
  target_link_libraries(ou_agent_tests PRIVATE ou_agent ou_edit GTest::gtest_main)
  gtest_discover_tests(ou_agent_tests DISCOVERY_TIMEOUT 60)
  # The mock agent CLI (tests/agent/mock/mock_agent.cpp): the editor's chat tests run it instead of a real agent.
  add_executable(ou_mock_agent ${PROJECT_SOURCE_DIR}/tests/agent/mock/mock_agent.cpp)
  target_link_libraries(ou_mock_agent PRIVATE ou_agent)
endif()
