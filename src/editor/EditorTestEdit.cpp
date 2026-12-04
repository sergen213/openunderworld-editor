// Editor-test steps and probes for projects and edits (EditorTest.hpp lists them). Steps act as the UI does: through
// EditorContext and edit::Commands, the registered commands where one exists.
#include <filesystem>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "editor/EditorApp.hpp"
#include "formats/Overrides.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;

std::optional<edit::Key> parseKey(const std::string& s) { // "unit/intro:123"
    const size_t slash = s.find('/');
    if (slash == std::string::npos) return std::nullopt;
    return edit::Key::parseLocal(s.substr(0, slash), std::string_view(s).substr(slash + 1));
}

glm::vec3 vec3(const nlohmann::json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    for (size_t a = 0, b; a <= s.size(); a = b + 1) {
        b = std::min(s.find('.', a), s.size());
        out.push_back(s.substr(a, b - a));
    }
    return out;
}

nlohmann::json axis(glm::vec3 v, const std::string& a) {
    if (a == "x") return v.x;
    if (a == "y") return v.y;
    if (a == "z") return v.z;
    return nullptr;
}

} // namespace

static std::optional<std::string> editStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    EditorContext& c = ctx;
    const auto needEdits = [&]() -> std::string { return c.editBlocked(); };
    if (d == "new-project") return c.newProject(fs::absolute(s["path"].get<std::string>()), s.value("name", ""));
    if (d == "open-project") {
        if (c.dirty() && !s.value("discard", false)) return std::string("unsaved changes (pass \"discard\": true)");
        return c.openProject(fs::absolute(s["path"].get<std::string>()));
    }
    if (d == "close-project") {
        if (!c.project) return std::string("no project open");
        if (c.dirty() && !s.value("discard", false)) return std::string("unsaved changes (pass \"discard\": true)");
        c.closeProject();
        return "";
    }
    if (d == "save-project") return c.saveProject() ? "" : "not saved (see the log)";
    if (d == "reload") return c.openLevel(c.host->world->currentUnit().data.name), "";
    if (d == "select-key") {
        c.refreshInstances();
        const auto k = parseKey(s["key"].get<std::string>());
        if (!k) return "malformed key " + s["key"].get<std::string>() + " (unit/kind:id)";
        if (!c.instances.find(*k)) return "no instance " + s["key"].get<std::string>() + " in the loaded units";
        s.value("toggle", false) ? c.selection.toggle(*k) : c.selection.select(*k);
        return "";
    }
    if (d == "set-transform") { // every selected instance; absolute "position" / "rotation" (degrees) / "scale", or "offset"
        if (auto why = needEdits(); !why.empty()) return why;
        std::vector<edit::Key> keys;
        std::vector<edit::Transform> ts;
        for (const auto& k : c.selection.keys()) {
            auto t = c.edits->transform(k);
            if (!t) return "no transform for " + k.local();
            if (s.contains("position")) t->position = vec3(s["position"]);
            if (s.contains("offset")) t->position += vec3(s["offset"]);
            if (s.contains("rotation")) t->rotation = glm::radians(vec3(s["rotation"]));
            if (s.contains("scale")) t->scale = vec3(s["scale"]);
            keys.push_back(k), ts.push_back(*t);
        }
        if (keys.empty()) return std::string("nothing selected");
        const auto r = c.edits->setTransform(keys, ts);
        return r.ok ? "" : r.error;
    }
    if (d == "set-property" || d == "set-meta") {
        if (auto why = needEdits(); !why.empty()) return why;
        if (!c.selection.primary()) return std::string("nothing selected");
        const auto r = d == "set-property" ? c.edits->setProperty(*c.selection.primary(), s["field"].get<std::string>(), s["value"])
                                           : c.edits->setMeta(c.selection.keys(), s["field"].get<std::string>(), s["value"]);
        return r.ok ? "" : r.error;
    }
    if (d == "create") {
        if (auto why = needEdits(); !why.empty()) return why;
        const std::string unit = s.value("unit", c.host->world->currentUnit().data.name);
        const auto r = c.edits->create(unit, s["objectId"].get<uint16_t>(), {vec3(s["position"]), glm::vec3(0), glm::vec3(1)});
        if (!r.ok) return r.error;
        c.selection.select(r.created.front());
        return "";
    }
    // ---- viewport ----
    const auto at = [&](const nlohmann::json& f) { // a fraction of the viewport -> logical point
        const auto& r = c.viewportRect;
        return glm::vec2(r[0] + f[0].get<float>() * r[2], r[1] + f[1].get<float>() * r[3]);
    };
    const auto modOf = [&] { const std::string m = s.value("mod", ""); return m == "shift" ? 1 : m == "ctrl" ? 2 : 0; };
    if (d == "tool") return c.commands.execute("view.tool-" + s.value("tool", std::string("move")), c);
    if (d == "click") { // at a viewport fraction, or at an instance (its bounds' centre, else its origin) as the camera sees it
        glm::vec2 p;
        if (s.contains("at")) {
            p = at(s["at"]);
        } else {
            c.refreshInstances();
            const auto k = parseKey(s.value("key", std::string()));
            const edit::Instance* in = k ? c.instances.find(*k) : nullptr;
            if (!in) return "no instance " + s.value("key", std::string());
            const glm::vec3 w = in->bounds ? ((*in->bounds)[0] + (*in->bounds)[1]) * 0.5f : glm::vec3(in->world[3]);
            const auto sp = c.toScreen(w);
            if (!sp) return std::string("the instance is behind the camera");
            p = *sp;
        }
        c.clickSelect(p, modOf());
        return "";
    }
    if (d == "box") return c.boxSelect(at(s["from"]), at(s["to"]), s.value("add", false)), "";
    if (d == "gizmo") { // what a gizmo drag over `steps` frames does: translate / rotate (deg) / scale about the pivot
        const auto pivot = c.gizmoMatrix();
        if (!pivot) return std::string("nothing transformable selected");
        glm::mat4 axes = *pivot; // the gizmo's frame without its scale
        for (int i = 0; i < 3; ++i) axes[i] = glm::vec4(glm::normalize(glm::vec3(axes[i])), 0);
        const int steps = std::max(1, s.value("steps", 1));
        if (auto why = c.beginTransform(*pivot); !why.empty()) return why;
        edit::Result r;
        for (int i = 1; i <= steps && r.ok; ++i) {
            const float f = float(i) / float(steps);
            glm::mat4 local(1);
            if (s.contains("translate")) local = glm::translate(local, vec3(s["translate"]) * f);
            if (s.contains("rotate")) {
                const glm::vec3 a = glm::radians(vec3(s["rotate"])) * f;
                local = glm::rotate(local, a.x, {1, 0, 0}), local = glm::rotate(local, a.y, {0, 1, 0}), local = glm::rotate(local, a.z, {0, 0, 1});
            }
            if (s.contains("scale")) local = glm::scale(local, glm::mix(glm::vec3(1), vec3(s["scale"]), f));
            glm::mat4 total = axes * local * glm::inverse(axes);
            if (s.contains("translate") && c.view.snapGrid && c.view.grid > 0) { // as the gizmo snaps the pivot
                const glm::vec3 q(total * (*pivot)[3]);
                total = glm::translate(glm::mat4(1), glm::round(q / c.view.grid) * c.view.grid - q) * total;
            }
            r = c.updateTransform(total);
        }
        c.endTransform();
        return r.ok ? "" : r.error;
    }
    if (d == "surface") { // a Move drag with surface snapping released over the viewport point
        const auto pivot = c.gizmoMatrix();
        if (!pivot) return std::string("nothing transformable selected");
        if (auto why = c.beginTransform(*pivot); !why.empty()) return why;
        const auto total = c.surfaceTotal(at(s["at"]));
        const auto r = total ? c.updateTransform(*total) : edit::Result{false, "no surface there"};
        c.endTransform();
        return r.ok ? "" : r.error;
    }
    if (d == "bookmark") {
        if (s.contains("store")) return c.commands.execute("view.bookmark-store-" + std::to_string(s["store"].get<int>()), c);
        return c.commands.execute("view.bookmark-recall-" + std::to_string(s.value("recall", 1)), c);
    }
    if (d == "set-view") { // toolbar / Show menu values: {"field": value}
        auto& v = c.view;
        for (const auto& [k, val] : s.items()) {
            if (k == "do") continue;
            bool* b = k == "local" ? &v.local : k == "snapGrid" ? &v.snapGrid : k == "snapAngle" ? &v.snapAngle : k == "snapScale" ? &v.snapScale
                    : k == "surface" ? &v.surface : k == "alignNormal" ? &v.alignNormal : k == "showMarkers" ? &v.showMarkers
                    : k == "showTriggers" ? &v.showTriggers : k == "showLights" ? &v.showLights : k == "showWater" ? &v.showWater
                    : k == "showPortals" ? &v.showPortals : nullptr;
            float* f = k == "grid" ? &v.grid : k == "angle" ? &v.angle : k == "scaleStep" ? &v.scaleStep : nullptr;
            if (b) *b = val.get<bool>();
            else if (f) *f = val.get<float>();
            else return "unknown view setting " + k;
        }
        return "";
    }
    // the registered commands, as the menus / shortcuts run them
    static const std::map<std::string, std::string> kCommands{{"duplicate", "edit.duplicate"}, {"delete", "edit.delete"}, {"undo", "edit.undo"},
                                                              {"redo", "edit.redo"},
                                                              {"frame-all", "view.frame-all"}, {"drop-to-surface", "view.drop-to-surface"},
                                                              {"focus", "edit.focus-selection"}, {"clear-selection", "edit.clear-selection"}};
    if (const auto it = kCommands.find(d); it != kCommands.end()) return c.commands.execute(it->second, c);
    return std::nullopt;
}

static std::optional<nlohmann::json> editProbe(EditorContext& ctx, const std::string& name) {
    EditorContext& c = ctx;
    if (name == "project.open") return c.project.has_value();
    if (name == "pick") { // what a click at the viewport's centre meets: "unit/kind:id", "surface" (no instance), "none"
        const auto& r = c.viewportRect;
        const auto ray = c.rayAt({r[0] + r[2] / 2, r[1] + r[3] / 2});
        const auto hit = ray ? c.pickRay(*ray) : std::nullopt;
        return !hit ? "none" : hit->key ? hit->key->unit + "/" + hit->key->local() : "surface";
    }
    if (name == "tool") return std::array{"select", "move", "rotate", "scale"}[size_t(c.view.tool)];
    if (name == "gizmo") // the viewport draws a gizmo for the selection
        return c.mode != Mode::Play && c.view.tool != EditorContext::Tool::Select && c.editBlocked().empty() && c.gizmoMatrix().has_value();
    if (name.starts_with("selection.rotation.") || name.starts_with("selection.scale.")) { // primary's, degrees / factor
        if (!c.edits || !c.selection.primary()) return nullptr;
        const auto t = c.edits->transform(*c.selection.primary());
        if (!t) return nullptr;
        return name[10] == 'r' ? axis(glm::degrees(t->rotation), name.substr(19)) : axis(t->scale, name.substr(16));
    }
    if (name == "project.dirty") return c.dirty();
    if (name == "project.name") return c.project ? nlohmann::json(c.project->name()) : nlohmann::json();
    if (name == "history.size") return c.history.size();
    if (name == "history.position") return c.history.position();
    if (name == "instances.count") return c.instances.all().size();
    if (name.starts_with("instances.")) { // instances.<category name>: the outliner's count of that category
        c.refreshInstances();
        for (int i = 0; i <= int(edit::Category::Portal); ++i)
            if (name.substr(10) == edit::categoryName(edit::Category(i))) return c.instances.count(edit::Category(i));
        return std::nullopt;
    }
    if (name == "project.problems") { // Document::validate of every document against its unit's game data
        if (!c.project) return nullptr;
        size_t n = 0;
        for (const auto& [unit, doc] : c.project->documents())
            if (const auto u = c.originals(unit)) n += doc.validate(*u).size();
        return n;
    }
    const auto parts = split(name);
    // selection.local.<axis>: the primary's unit-frame position (the project's value)
    if (parts.size() == 3 && parts[0] == "selection" && parts[1] == "local") {
        if (!c.edits || !c.selection.primary()) return nullptr;
        const auto t = c.edits->transform(*c.selection.primary());
        return t ? axis(t->position, parts[2]) : nullptr;
    }
    if (name == "selection.key") return c.selection.primary() ? nlohmann::json(c.selection.primary()->unit + "/" + c.selection.primary()->local()) : nlohmann::json();
    if (name == "selection.uid") return c.selection.primary() ? nlohmann::json(c.selection.primary()->id) : nlohmann::json(-1);
    // instance.<unit/kind:id>.exists | .objectId | .category | .label (editor metadata) | .x/.y/.z (the index's world
    // position: the loader's view with the overrides)
    if (name.starts_with("instance.")) {
        const size_t dot = name.rfind('.');
        const auto k = parseKey(name.substr(9, dot - 9));
        if (!k) return std::nullopt;
        c.refreshInstances();
        const edit::Instance* in = c.instances.find(*k);
        if (name.substr(dot + 1) == "exists") return in != nullptr;
        if (name.substr(dot + 1) == "objectId") return in ? nlohmann::json(in->objectId) : nlohmann::json();
        if (name.substr(dot + 1) == "category") return in ? nlohmann::json(edit::categoryName(in->category)) : nlohmann::json();
        if (name.substr(dot + 1) == "label") return c.edits ? c.edits->meta(*k).value("label", nlohmann::json()) : nlohmann::json();
        return in ? axis(glm::vec3(in->world[3]), name.substr(dot + 1)) : nullptr;
    }
    // world.object.<uid>.<axis>: the live script object's origin (null: no such object)
    if (parts.size() == 4 && parts[0] == "world" && parts[1] == "object") {
        const int32_t uid = std::stoi(parts[2]);
        const script::Object* o = c.host->world->script().find(uid);
        return o ? axis(c.host->world->objectOrigin(uid).value_or(o->pos), parts[3]) : nullptr;
    }
    // saved.<unit>.intro.<uid>.<x|y|z|deleted|objectId> and saved.<unit>.added: what the engine's loader reads from the
    // saved project (formats::loadOverrides of levels/)
    if (parts.size() >= 3 && parts[0] == "saved") {
        if (!c.project) return nullptr;
        std::map<std::string, formats::UnitOverrides> all;
        try {
            all = formats::loadOverrides(c.project->dir() / "levels");
        } catch (const std::exception& e) {
            return std::string("loadOverrides: ") + e.what();
        }
        const auto u = all.find(parts[1]);
        if (u == all.end()) return nullptr;
        if (parts[2] == "added") return u->second.added.size();
        if (parts.size() != 5 || parts[2] != "intro") return std::nullopt;
        const int32_t uid = std::stoi(parts[3]);
        if (formats::isEditorUid(uid)) {
            for (const auto& a : u->second.added)
                if (a.uid == uid) {
                    if (parts[4] == "objectId") return a.objectId;
                    return axis(glm::make_vec3(a.position.data()), parts[4]);
                }
            return nullptr;
        }
        const auto in = u->second.intros.find(uid);
        if (in == u->second.intros.end()) return nullptr;
        if (parts[4] == "deleted") return in->second.deleted;
        if (parts[4] == "objectId") return in->second.objectId ? nlohmann::json(*in->second.objectId) : nlohmann::json();
        return in->second.position ? axis(glm::make_vec3(in->second.position->data()), parts[4]) : nullptr;
    }
    return std::nullopt;
}

static std::string editCheck(const std::string& d, const nlohmann::json& s) {
    if ((d == "new-project" || d == "open-project") && !s.value("path", std::string()).size()) return d + " needs \"path\"";
    if (d == "select-key" && !s.value("key", std::string()).size()) return "select-key needs \"key\" (unit/kind:id)";
    if (d == "set-transform") {
        if (!s.contains("position") && !s.contains("offset") && !s.contains("rotation") && !s.contains("scale"))
            return "set-transform needs position / offset / rotation / scale";
        for (const char* k : {"position", "offset", "rotation", "scale"})
            if (s.contains(k))
                if (auto why = vec3Problem(s, k); !why.empty()) return why;
    }
    if ((d == "set-property" || d == "set-meta") && (!s.value("field", std::string()).size() || !s.contains("value")))
        return d + " needs \"field\" and \"value\"";
    if (d == "create" && !(s.contains("objectId") && s["objectId"].is_number_integer())) return "create needs \"objectId\"";
    if (d == "create") return vec3Problem(s, "position");
    const auto frac = [&](const char* k) -> std::string {
        if (!(s.contains(k) && s[k].is_array() && s[k].size() == 2 && s[k][0].is_number() && s[k][1].is_number()))
            return d + " needs \"" + k + "\": [fx, fy]";
        return "";
    };
    if (d == "click" && !s.contains("key")) return frac("at");
    if (d == "box") {
        if (auto why = frac("from"); !why.empty()) return why;
        return frac("to");
    }
    if (d == "surface") return frac("at");
    if (d == "gizmo") {
        if (!s.contains("translate") && !s.contains("rotate") && !s.contains("scale")) return "gizmo needs translate / rotate / scale";
        for (const char* k : {"translate", "rotate", "scale"})
            if (s.contains(k))
                if (auto why = vec3Problem(s, k); !why.empty()) return why;
    }
    if (d == "bookmark" && !s.contains("store") && !s.contains("recall")) return "bookmark needs \"store\" or \"recall\": 1..9";
    return "";
}

const TestModuleRegistration kEditTests{{.name = "edit",
                                         .order = 200,
                                         .steps = {"new-project", "open-project", "close-project", "save-project", "reload",
                                                   "select-key", "set-transform", "set-property", "set-meta", "create",
                                                   "duplicate", "delete", "undo", "redo", "tool", "click", "box", "gizmo",
                                                   "surface", "bookmark", "set-view", "frame-all", "drop-to-surface", "focus",
                                                   "clear-selection"},
                                         .step = editStep,
                                         .probe = editProbe,
                                         .check = editCheck}};

} // namespace ou::editor
