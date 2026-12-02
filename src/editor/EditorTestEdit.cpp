// Editor-test steps and probes for projects and edits (EditorTest.hpp lists them). Steps act as the UI does: through
// EditorContext and edit::Commands, the registered commands where one exists.
#include <filesystem>

#include <glm/gtc/type_ptr.hpp>

#include "editor/EditorApp.hpp"
#include "formats/Overrides.hpp"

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

std::optional<std::string> EditorApp::editStep(const std::string& d, const nlohmann::json& s) {
    EditorContext& c = ctx_;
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
    // the registered commands, as the menus / shortcuts run them
    static const std::map<std::string, std::string> kCommands{{"duplicate", "edit.duplicate"}, {"delete", "edit.delete"}, {"undo", "edit.undo"},
                                                              {"redo", "edit.redo"}};
    if (const auto it = kCommands.find(d); it != kCommands.end()) return c.commands.execute(it->second, c);
    return std::nullopt;
}

std::optional<nlohmann::json> EditorApp::editProbe(const std::string& name) {
    EditorContext& c = ctx_;
    if (name == "project.open") return c.project.has_value();
    if (name == "project.dirty") return c.dirty();
    if (name == "project.name") return c.project ? nlohmann::json(c.project->name()) : nlohmann::json();
    if (name == "history.size") return c.history.size();
    if (name == "history.position") return c.history.position();
    if (name == "instances.count") return c.instances.all().size();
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
    if (name == "selection.uid") return c.selection.primary() ? nlohmann::json(c.selection.primary()->id) : nlohmann::json(-1);
    // instance.<unit/kind:id>.exists | .x/.y/.z (the index's world position: the loader's view with the overrides)
    if (name.starts_with("instance.")) {
        const size_t dot = name.rfind('.');
        const auto k = parseKey(name.substr(9, dot - 9));
        if (!k) return std::nullopt;
        c.refreshInstances();
        const edit::Instance* in = c.instances.find(*k);
        if (name.substr(dot + 1) == "exists") return in != nullptr;
        if (name.substr(dot + 1) == "objectId") return in ? nlohmann::json(in->objectId) : nlohmann::json();
        if (name.substr(dot + 1) == "category") return in ? nlohmann::json(edit::categoryName(in->category)) : nlohmann::json();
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

} // namespace ou::editor
