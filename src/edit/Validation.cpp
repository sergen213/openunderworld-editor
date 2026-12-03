#include "edit/Validation.hpp"

#include <cmath>
#include <cstdio>
#include <set>

namespace ou::edit {
namespace {

std::string uidText(int32_t uid) { return "intro " + std::to_string(uid); }

bool finite(const glm::mat4& m) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            if (!std::isfinite(m[c][r])) return false;
    return true;
}

} // namespace

std::vector<Issue> validate(const ValidationInput& in) {
    std::vector<Issue> out;
    const auto add = [&](Issue::Level l, const char* check, std::string text, std::optional<Key> key = {}) {
        out.push_back({l, check, std::move(text), std::move(key)});
    };
    std::map<int32_t, Key> placed; // uid -> its instance (the loaded units)
    if (in.instances)
        for (const Instance& i : *in.instances)
            if (i.key.kind == Kind::Intro) placed.emplace(int32_t(i.key.id), i.key);
    const auto keyOf = [&](int32_t uid) -> std::optional<Key> {
        const auto it = placed.find(uid);
        return it == placed.end() ? std::nullopt : std::optional<Key>(it->second);
    };

    if (in.project) {
        std::map<int32_t, std::string> deleted;       // uid -> unit
        std::map<int32_t, std::vector<std::string>> addedIn; // editor uid -> units adding it
        for (const auto& [unit, doc] : in.project->documents()) {
            if (in.original)
                if (const auto o = in.original(unit))
                    for (std::string& p : doc.validate(*o)) add(Issue::Level::Error, "project", unit + ": " + std::move(p));
            for (const auto& [uid, rec] : doc.section("intros").items())
                if (rec.value("deleted", false)) deleted.emplace(std::stoi(uid), unit);
            for (const auto& [uid, rec] : doc.section("added").items()) addedIn[std::stoi(uid)].push_back(unit);
        }
        for (const auto& [uid, units] : addedIn)
            if (units.size() > 1) {
                std::string list;
                for (const auto& u : units) list += (list.empty() ? "" : ", ") + u;
                add(Issue::Level::Error, "duplicate-uid", "editor " + uidText(uid) + " is added by several units: " + list, keyOf(uid));
            }
        // Deleted intros something still names.
        for (const auto& [unit, doc] : in.project->documents()) {
            for (const auto& [uid, rec] : doc.section("added").items())
                if (const auto c = rec.find("copyOf"); c != rec.end() && c->is_number_integer() && deleted.contains(c->get<int32_t>()))
                    add(Issue::Level::Warning, "deleted-referenced",
                        unit + ": editor " + uidText(std::stoi(uid)) + " copies deleted " + uidText(c->get<int32_t>()), keyOf(std::stoi(uid)));
            for (const auto& [local, meta] : doc.section("editor").items())
                if (const auto k = Key::parseLocal(unit, local); k && k->kind == Kind::Intro && deleted.contains(int32_t(k->id)))
                    add(Issue::Level::Warning, "deleted-referenced", unit + ": editor metadata (label, layer, group) for deleted " + uidText(int32_t(k->id)));
        }
        for (const auto& [from, to] : in.references)
            for (const int32_t uid : to)
                if (const auto d = deleted.find(uid); d != deleted.end())
                    add(Issue::Level::Error, "deleted-referenced", uidText(from) + " names deleted " + uidText(uid) + " (" + d->second + ")", keyOf(from));
    }

    // One uid placed twice: only one of them is selectable / editable, scripts reach one of them.
    std::map<int32_t, std::vector<std::string>> where;
    for (const auto& [unit, uids] : in.unitUids)
        for (const int32_t uid : uids) where[uid].push_back(unit);
    for (const auto& [uid, units] : where)
        if (units.size() > 1) {
            std::string list;
            for (const auto& u : units) list += (list.empty() ? "" : ", ") + u;
            add(Issue::Level::Error, "duplicate-uid", uidText(uid) + " is placed " + std::to_string(units.size()) + " times (" + list + ")", keyOf(uid));
        }

    if (in.instances)
        for (const Instance& i : *in.instances) {
            const std::string name = i.key.unit + "/" + i.key.local() + " " + i.name;
            if (!finite(i.world)) {
                add(Issue::Level::Error, "non-finite", name + ": its transform is not finite", i.key);
                continue;
            }
            if (i.key.kind != Kind::Intro) continue;
            const auto b = in.unitBounds.find(i.key.unit);
            if (b == in.unitBounds.end()) continue;
            const glm::vec3 p(i.world[3]);
            if (glm::any(glm::lessThan(p, b->second[0] - in.margin)) || glm::any(glm::greaterThan(p, b->second[1] + in.margin))) {
                char at[96];
                std::snprintf(at, sizeof at, " at (%.0f, %.0f, %.0f)", p.x, p.y, p.z);
                add(Issue::Level::Warning, "outside-unit", name + at + " is outside its unit's collision bounds", i.key);
            }
        }
    return out;
}

} // namespace ou::edit
