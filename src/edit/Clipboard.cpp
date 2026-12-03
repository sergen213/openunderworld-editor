#include "edit/Clipboard.hpp"

#include <algorithm>

namespace ou::edit {
namespace {

json vec3(glm::vec3 v) { return {v.x, v.y, v.z}; }

glm::vec3 vec3From(const json& j) {
    if (!j.is_array() || j.size() != 3 || !std::ranges::all_of(j, &json::is_number)) throw std::runtime_error("expected [x, y, z]");
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}

} // namespace

std::variant<json, std::string> copyItems(const Commands& c, const Project& p, std::span<const Key> keys) {
    if (keys.empty()) return std::string("nothing selected");
    json items = json::array();
    glm::vec3 centre(0);
    for (const Key& k : keys) {
        if (k.kind != Kind::Intro) return "only placed objects (intros) can be copied: " + k.local() + " is not one";
        const auto u = c.effectiveUnit(k.unit);
        const formats::Intro* in = nullptr;
        if (u)
            for (const auto& i : u->intros)
                if (i.uniqueId == k.id) in = &i;
        const auto t = c.transform(k);
        if (!in || !t) return k.local() + " does not exist";
        const Document* d = p.find(k.unit);
        const std::string id = std::to_string(k.id);
        json copyOf = k.id;
        if (formats::isEditorUid(int32_t(k.id))) copyOf = d ? d->get("added", id).value("copyOf", json()) : json();
        const json trig = d ? d->get("triggers", id) : json();
        items.push_back({{"unit", k.unit}, {"uid", k.id}, {"objectId", in->objectId}, {"position", vec3(t->position)},
                         {"rotation", vec3(t->rotation)}, {"scale", vec3(t->scale)}, {"flags", std::vector<int>(std::begin(in->flags), std::end(in->flags))},
                         {"copyOf", copyOf}, {"needsSource", !copyOf.is_null() && (in->data.has_value() || in->scriptId != 0 || in->spline)},
                         {"trigger", trig.is_object() ? trig.value("values", json()) : json()}});
        centre += t->position;
    }
    centre /= float(keys.size());
    return json{{"schema", "ou-editor-clipboard"}, {"version", 1}, {"centre", vec3(centre)}, {"items", std::move(items)}};
}

Result pasteItems(Commands& c, const std::string& text, const std::string& unit, glm::vec3 at) {
    json clip;
    glm::vec3 centre;
    try {
        clip = json::parse(text);
        if (clip.value("schema", "") != "ou-editor-clipboard") return {false, "the clipboard holds no editor objects", {}, {}};
        if (clip.value("version", 0) != 1) return {false, "clipboard version " + clip.value("version", json()).dump() + " is not supported", {}, {}};
        centre = vec3From(clip.at("centre"));
        if (!clip.at("items").is_array()) throw std::runtime_error("items: expected an array");
    } catch (const std::exception& e) {
        return {false, std::string("the clipboard holds no editor objects (") + e.what() + ")", {}, {}};
    }
    Result out;
    c.beginBatch();
    for (const auto& it : clip["items"]) try {
            const std::string from = it.at("unit").get<std::string>();
            const std::string what = it.at("objectId").dump() + " (" + from + " uid " + it.at("uid").dump() + ")";
            const bool own = from == unit;
            if (it.value("needsSource", false) && !own) {
                out.warnings.push_back("object " + what + " not pasted: its intro data or script is in " + from + " (paste it there)");
                continue;
            }
            const json flagsJ = it.at("flags");
            std::array<uint8_t, 4> flags{};
            if (!flagsJ.is_array() || flagsJ.size() != 4) throw std::runtime_error("flags: expected 4 bytes");
            for (size_t i = 0; i < 4; ++i) flags[i] = flagsJ[i].get<uint8_t>();
            const Transform t{at + vec3From(it.at("position")) - centre, vec3From(it.at("rotation")), vec3From(it.at("scale"))};
            const json copyOf = it.value("copyOf", json());
            const auto source = own && copyOf.is_number_integer() ? std::optional(copyOf.get<int32_t>()) : std::nullopt;
            Result r = c.place(unit, it.at("objectId").get<uint16_t>(), t, source, flags, it.value("trigger", json()));
            if (!r.ok) out.warnings.push_back("object " + what + " not pasted: " + r.error);
            out.created.insert(out.created.end(), r.created.begin(), r.created.end());
        } catch (const std::exception& e) {
            out.warnings.push_back(std::string("a clipboard item was skipped: ") + e.what());
        }
    if (out.created.empty()) {
        c.endBatch("", false);
        out.ok = false, out.error = out.warnings.empty() ? "nothing to paste" : out.warnings.front();
        return out;
    }
    if (auto r = c.endBatch("Paste " + std::to_string(out.created.size()) + " object(s)"); !r.ok) return r;
    return out;
}

} // namespace ou::edit
