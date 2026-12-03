#include "editor/ScriptWiring.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>

#include "script/Vm.hpp"

namespace ou::editor {

const char* wireKindName(WireEdge::Kind k) {
    switch (k) {
    case WireEdge::Kind::Vtable: return "calls";
    case WireEdge::Kind::Link: return "link";
    case WireEdge::Kind::InstanceRef: return "instanceref";
    case WireEdge::Kind::Watch: return "watches";
    case WireEdge::Kind::Placed: return "placed in";
    case WireEdge::Kind::Rides: return "rides";
    case WireEdge::Kind::Observed: return "observed call";
    }
    return "?";
}

std::string WireEdge::label() const {
    std::string s = wireKindName(kind);
    if (vt >= 0) s += " vt " + std::to_string(vt);
    if (kind == Kind::Observed) s += " x" + std::to_string(count);
    return s;
}

const char* kindName(script::Kind k) {
    switch (k) {
    case script::Kind::Volume: return "trigger volume";
    case script::Kind::Plane: return "trigger plane";
    case script::Kind::Switch: return "switch";
    case script::Kind::Door: return "door";
    case script::Kind::Scripted: return "scripted";
    }
    return "?";
}

std::vector<std::pair<uint32_t, std::string>> typeChain(const script::Object& o) {
    std::vector<std::pair<uint32_t, std::string>> out;
    if (!o.script || !o.script->program) return out;
    const auto& p = *o.script->program;
    for (const script::ScriptType* t = p.type(o.script->typeId); t && out.size() < 32; t = t->superId ? p.type(t->superId) : nullptr)
        out.emplace_back(t->id, t->nativeName);
    return out;
}

std::vector<ScriptSlot> scriptSlots(const script::Object& o) {
    std::vector<ScriptSlot> out;
    if (!o.script || !o.script->program) return out;
    const auto& p = *o.script->program;
    std::set<int16_t> slots;
    for (const auto& [id, name] : typeChain(o))
        for (const auto& f : p.type(id)->functions)
            if (f.vtIndex >= 0) slots.insert(f.vtIndex);
    for (const int16_t vt : slots) {
        const script::Function* f = p.method(o.script->typeId, vt);
        if (!f) continue;
        ScriptSlot s;
        s.vt = vt, s.owner = p.owner(f), s.index = p.functionIndex(f), s.args = f->argCount, s.native = f->native;
        if (const script::ScriptType* t = p.type(s.owner)) s.targets = script::functionTargets(*t, *f);
        out.push_back(std::move(s));
    }
    return out;
}

const char* slotMeaning(const script::Object& o, int16_t vt) {
    using script::Kind;
    if (o.kind == Kind::Volume) {
        if (vt == 54) return "Enter (native)";
        if (vt == 55) return "Exit (native)";
        if (vt == script::kVtOnIn) return "OnIn";
        if (vt == script::kVtOnOut) return "OnOut";
        if (vt == script::kVtOnFirstIn) return "OnFirstIn";
        if (vt == 58 || vt == 59) return "tracked Lara enter / exit";
    }
    if (o.kind == Kind::Plane && vt == script::kVtPlaneCross) return "plane crossed";
    if (o.kind == Kind::Switch && vt == script::kVtSwitchUsed) return "switch used";
    switch (vt) {
    case 0: return "OnMessage(channel, id, payload)";
    case 14: return "player sensor (sensor, inside)";
    case 19: return "anim graph transition";
    case 20: return "anim graph state";
    case 21: return "contact damage (attacker, victim)";
    case 22: return "weapon hit (attacker, victim, damage, type)";
    case 34: return "joint range entered";
    case 37: return "joint range left";
    case 40: return "spline range entered";
    case 41: return "spline range left";
    case 45: return "cinematic event";
    case 49: return "insert / remove / engage";
    case 50: return "engage released";
    default: return "";
    }
}

void shapeLines(const script::Object& o, uint32_t color, std::vector<render::DebugLine>& out) {
    if (o.kind != script::Kind::Volume && o.kind != script::Kind::Plane) return;
    glm::mat4 r(1); // R = Rx * Ry * Rz, as script::inside
    r = glm::rotate(r, o.rot.x, {1, 0, 0}), r = glm::rotate(r, o.rot.y, {0, 1, 0}), r = glm::rotate(r, o.rot.z, {0, 0, 1});
    const glm::mat3 m(r);
    const auto line = [&](glm::vec3 a, glm::vec3 b) {
        a = o.pos + m * a, b = o.pos + m * b;
        out.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, color});
    };
    const glm::vec3 h = o.shape.half;
    if (o.shape.kind == script::ShapeKind::Sphere) {
        for (int axis = 0; axis < 3; ++axis)
            for (int k = 0; k < 32; ++k) {
                const auto pt = [&](int i) {
                    const float a = float(i) * 6.2831853f / 32;
                    glm::vec3 v(0);
                    v[(axis + 1) % 3] = std::cos(a) * o.shape.radius, v[(axis + 2) % 3] = std::sin(a) * o.shape.radius;
                    return v;
                };
                line(pt(k), pt(k + 1));
            }
    } else if (o.shape.kind == script::ShapeKind::Plane) {
        const glm::vec3 q[4] = {{-h.x, 0, -h.z}, {h.x, 0, -h.z}, {h.x, 0, h.z}, {-h.x, 0, h.z}};
        for (int k = 0; k < 4; ++k) line(q[k], q[(k + 1) % 4]);
        line(q[0], q[2]), line(q[1], q[3]);
    } else {
        const auto corner = [&](int i) { return glm::vec3((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z); };
        for (int i = 0; i < 8; ++i)
            for (const int bit : {1, 2, 4})
                if (!(i & bit)) line(corner(i), corner(i | bit));
    }
}

ScriptWiring scriptWiring(const script::Runtime& rt, const std::string& unit,
                          const std::map<std::tuple<int32_t, int32_t, int16_t>, uint64_t>& calls) {
    ScriptWiring w;
    std::set<std::tuple<int32_t, int32_t, int, int16_t>> seen;
    std::set<int32_t> mine;
    const auto edge = [&](int32_t from, int32_t to, WireEdge::Kind k, int16_t vt = -1, uint64_t count = 0) {
        if (to == 0 || !seen.insert({from, to, int(k), vt}).second) return;
        w.edges.push_back({from, to, k, vt, count});
    };
    for (const script::Object& o : rt.objects()) {
        if (!unit.empty() && o.unit != unit) continue;
        mine.insert(o.uid);
        for (const auto& s : scriptSlots(o))
            for (const int32_t t : s.targets) edge(o.uid, t, WireEdge::Kind::Vtable, s.vt);
        for (const auto& [vt, targets] : o.links)
            for (const int32_t t : targets) edge(o.uid, t, WireEdge::Kind::Link, vt);
        if (o.script && o.script->program) {
            const auto& p = *o.script->program;
            for (const auto& [id, name] : typeChain(o))
                for (const auto& m : p.type(id)->members) {
                    if (m.typeId == script::kInstanceRefType && m.init) edge(o.uid, int32_t(*m.init), WireEdge::Kind::InstanceRef);
                    const char* native = m.typeId ? p.nativeName(m.typeId) : nullptr;
                    if (native && !std::strcmp(native, "messagechannel") && !m.initText.empty()) w.channels[o.uid].insert(m.initText);
                }
        }
        for (const int32_t t : o.added) edge(o.uid, t, WireEdge::Kind::Watch);
        if (o.placedIn) edge(o.uid, o.placedIn, WireEdge::Kind::Placed);
        if (const auto a = rt.anchor(o.uid)) edge(o.uid, a->first, WireEdge::Kind::Rides);
    }
    for (const auto& [k, n] : calls) {
        const auto& [from, to, vt] = k;
        if (unit.empty() || mine.contains(from) || mine.contains(to)) edge(from, to, WireEdge::Kind::Observed, vt, n);
    }
    return w;
}

} // namespace ou::editor
