// Editor-test modules (EditorTest.hpp; docs/ARCHITECTURE.md §5 "Adding a test module"): the steps and probes of one
// area, registered from that area's own .cpp so a new area touches no central list:
//
//   const TestModuleRegistration kModule{{.name = "physics", .order = 600, .steps = {"physics-query", ...},
//                                         .step = physicsStep, .probe = physicsProbe, .check = physicsCheck}};
//
// EditorTest::parse accepts the core steps plus every module's; EditorApp::run / probe try the core first, then the
// modules by ascending order (the first that answers wins), then the remaining core steps.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ou::editor {

struct EditorContext;

struct TestModule {
    std::string name;
    int order = 0;                  // dispatch order, unique: lower is tried first
    std::vector<std::string> steps; // the "do" names it handles
    // nullopt: not one of its steps / probes. Either may be null.
    std::optional<std::string> (*step)(EditorContext& c, const std::string& d, const nlohmann::json& s) = nullptr;
    std::optional<nlohmann::json> (*probe)(EditorContext& c, const std::string& name) = nullptr;
    // Parse-time argument check of one of its steps: "" fine, else why not (EditorTest::parse prefixes the step number).
    std::string (*check)(const std::string& d, const nlohmann::json& s) = nullptr;
};

struct TestModuleRegistration {
    explicit TestModuleRegistration(TestModule m);
};

// Every registered module, by order.
const std::vector<TestModule>& testModules();

// Check helpers: "" fine, else why not.
std::string vec3Problem(const nlohmann::json& s, const char* key); // s[key] is [x, y, z] numbers

} // namespace ou::editor
