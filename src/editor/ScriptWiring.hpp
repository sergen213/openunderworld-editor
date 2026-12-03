// The real wiring of the loaded units' script objects (read only; docs/event-graph.md "Level wiring"): what each intro
// script names and calls, read from the engine's decoded data — vtable functions' instance targets
// (script::functionTargets), instanceref members, trigger watch lists, receptacles, anchors, message channels — plus the
// virtual calls observed while the world ticked (script::Runtime::onCall).
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "render/Renderer.hpp"
#include "script/Script.hpp"

namespace ou::editor {

struct WireEdge {
    enum class Kind : uint8_t { Vtable, Link, InstanceRef, Watch, Placed, Rides, Observed };
    int32_t from = 0, to = 0;
    Kind kind = Kind::Vtable;
    int16_t vt = -1;    // Vtable / Link / Observed: the slot
    uint64_t count = 0; // Observed: calls seen
    std::string label() const;
};
const char* wireKindName(WireEdge::Kind k);

struct ScriptWiring {
    std::vector<WireEdge> edges;                       // deduplicated, in object order
    std::map<int32_t, std::set<std::string>> channels; // object -> messagechannel names it holds
};
// Objects of `unit` (empty: every loaded unit) and what they name; observed calls from `calls`.
ScriptWiring scriptWiring(const script::Runtime& rt, const std::string& unit,
                          const std::map<std::tuple<int32_t, int32_t, int16_t>, uint64_t>& calls);

// One virtual slot an object's script implements: the most-derived function for it.
struct ScriptSlot {
    int16_t vt = -1;
    uint32_t owner = 0;    // the type that defines it (the object's own type or a super type)
    uint32_t index = 0;    // function index within the owner
    uint16_t args = 0;
    bool native = false;
    std::vector<int32_t> targets; // script::functionTargets
};
// The object's script type chain, most derived first: (type id, native name or "").
std::vector<std::pair<uint32_t, std::string>> typeChain(const script::Object& o);
std::vector<ScriptSlot> scriptSlots(const script::Object& o); // by slot
// What the engine knows a slot to be (Script.hpp: trigger volumes, switches, messages, ...), "" when not documented.
const char* slotMeaning(const script::Object& o, int16_t vt);
const char* kindName(script::Kind k);
// A trigger volume's / plane's shape outline (world frame) as debug lines; nothing for other kinds.
void shapeLines(const script::Object& o, uint32_t color, std::vector<render::DebugLine>& out);

} // namespace ou::editor
