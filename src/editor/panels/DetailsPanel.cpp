// Details: the selection's properties. Header; Transform (unit frame, editable: one drag = one undo step; several
// instances: common values, "(mixed)" where they differ); Object (type, flags) for placed objects; Light values; IMF
// matrix; Editor metadata; read-only runtime state (script object, enemy, colliders, meshes). Every edit goes through
// edit::Commands (undo / redo, live in the world). Without a project or outside Edit mode the fields are read-only.
#include <cmath>
#include <map>

#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

const char* kindName(script::Kind k) {
    static constexpr const char* names[] = {"Volume", "Plane", "Switch", "Door", "Scripted"};
    return size_t(k) < std::size(names) ? names[size_t(k)] : "?";
}

void tipBlocked(const std::string& blocked) {
    if (!blocked.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", blocked.c_str());
}

// One selected instance's current (effective: game data + project) values.
struct Values {
    edit::Key key;
    std::optional<edit::Transform> transform; // unit frame; lights: position only
    std::array<uint8_t, 4> flags{};           // intros
    std::optional<formats::LightValues> light;
    std::array<float, 16> imf{};
};

class DetailsPanel final : public Panel {
public:
    DetailsPanel() : Panel("Details", Slot::RightBottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (const edit::Instance* in = ctx.primaryInstance()) {
            refresh(ctx);
            instance(ctx, *in);
        } else if (!ctx.selection.unit().empty()) {
            unit(ctx, ctx.selection.unit());
        } else {
            ImGui::TextDisabled("Select a unit or an object in the Outliner.");
        }
        ImGui::End();
    }

private:
    // The selected instances' values, re-read when the selection or the documents changed (not while a drag runs: the
    // drag writes them itself).
    void refresh(EditorContext& ctx) {
        const std::tuple sig{ctx.selection.version(), ctx.historyRevision, ctx.instancesRevision, ctx.project.has_value()};
        if ((sig_ && *sig_ == sig) || ctx.dragActive) return;
        sig_ = sig;
        values_.clear();
        std::map<std::string, std::optional<formats::Unit>> units;
        for (const auto& k : ctx.selection.keys()) {
            auto& u = units[k.unit];
            if (!u) u = ctx.edits ? ctx.edits->effectiveUnit(k.unit) : ctx.originals ? ctx.originals(k.unit) : std::nullopt;
            Values v{k};
            if (u) {
                if (k.kind == edit::Kind::Intro) {
                    for (const auto& in : u->intros)
                        if (in.uniqueId == k.id) {
                            v.transform = edit::Transform{{in.position[0], in.position[1], in.position[2]},
                                                          {in.rotation[0], in.rotation[1], in.rotation[2]},
                                                          in.scaled() ? glm::vec3(in.scale[0], in.scale[1], in.scale[2]) : glm::vec3(1)};
                            std::copy(in.flags, in.flags + 4, v.flags.begin());
                        }
                } else if (k.kind == edit::Kind::Imf && size_t(k.id) < u->imfs.size()) {
                    const auto& m = u->imfs[size_t(k.id)].matrix;
                    std::copy(m, m + 16, v.imf.begin());
                    v.transform = edit::fromMatrix(glm::make_mat4(m));
                } else if (k.kind == edit::Kind::Light && size_t(k.id) < u->environment.lights.size()) {
                    v.light = formats::LightValues::of(u->environment.lights[size_t(k.id)]);
                    v.transform = edit::Transform{{v.light->position[0], v.light->position[1], v.light->position[2]}, {}, glm::vec3(1)};
                }
            } else if (const edit::Instance* in = ctx.instances.find(k); in && k.kind != edit::Kind::Portal) { // unknown unit data
                v.transform = edit::fromMatrix(in->local);
            }
            values_.push_back(std::move(v));
        }
    }

    void instance(EditorContext& ctx, const edit::Instance& in) {
        const std::string blocked = ctx.editBlocked();
        const nlohmann::json meta = ctx.meta(in.key);
        const std::string label = meta.value("label", "");
        ImGui::TextUnformatted(!label.empty() ? label.c_str() : !in.typeName.empty() ? in.typeName.c_str() : in.name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Focus")) ctx.focusSelection();
        if (const size_t n = ctx.selection.keys().size(); n > 1) ImGui::SameLine(), ImGui::TextDisabled("%zu selected (primary shown; Transform edits all)", n);
        ImGui::TextDisabled("%s/%s | %s%s%s", in.key.unit.c_str(), in.key.local().c_str(), edit::categoryName(in.category),
                            in.typeName.empty() ? "" : " | ", in.typeName.c_str());
        if (meta.value("locked", false)) ImGui::TextColored(themeColour(Tone::Warning), "Locked: unlock it (Outliner) to edit.");
        transform(ctx, in, blocked);
        if (in.key.kind == edit::Kind::Intro) object(ctx, in, blocked);
        if (in.key.kind == edit::Kind::Intro) triggerDetails(ctx, in, blocked); // LevelTools.cpp: trigger volumes / planes only
        if (in.key.kind == edit::Kind::Light) light(ctx, blocked);
        if (in.key.kind == edit::Kind::Imf && ImGui::CollapsingHeader("IMF matrix") && !values_.empty())
            for (int r = 0; r < 4; ++r) // column-major storage: row r = elements r, r+4, r+8, r+12
                ImGui::Text("%10.3f %10.3f %10.3f %10.3f", values_.back().imf[r], values_.back().imf[r + 4], values_.back().imf[r + 8], values_.back().imf[r + 12]);
        editorMeta(ctx, in, meta, blocked);
        runtime(ctx, in);
    }

    // ---- transform ----

    const Values* primaryValues() const { return values_.empty() ? nullptr : &values_.back(); }

    void transform(EditorContext& ctx, const edit::Instance& in, const std::string& blocked) {
        if (in.key.kind == edit::Kind::Portal || !ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) return;
        std::vector<Values*> movable;
        bool lightsOnly = false, anyLight = false;
        for (auto& v : values_)
            if (v.transform) movable.push_back(&v), anyLight |= v.key.kind == edit::Kind::Light;
        lightsOnly = anyLight;
        for (const Values* v : movable) lightsOnly &= v->key.kind == edit::Kind::Light;
        if (movable.empty()) return ImGui::TextDisabled("No placement data for this instance.");
        const bool locked = std::ranges::any_of(movable, [&](const Values* v) { return ctx.meta(v->key).value("locked", false); });
        const std::string why = !blocked.empty() ? blocked : locked ? "A selected instance is locked." : "";
        bool active = false; // (EditorContext::settle ends the drag once no item is active)
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::BeginTable("##transform", 4, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableSetupColumn("##l", ImGuiTableColumnFlags_WidthFixed, 96);
            component(ctx, movable, "Position", 0, 1.0f, 1.0f, active, why);
            if (!anyLight) {
                component(ctx, movable, "Rotation (deg)", 1, glm::degrees(1.0f), 0.25f, active, why);
                component(ctx, movable, "Scale", 2, 1.0f, 0.005f, active, why);
            }
            ImGui::EndTable();
        }
        ImGui::EndDisabled();
        if (lightsOnly) ImGui::TextDisabled("Lights have a position only.");
        else if (anyLight) ImGui::TextDisabled("Rotation / scale hidden: lights are in the selection.");
        ImGui::TextDisabled("World: %.1f  %.1f  %.1f (unit offset added)", in.world[3][0], in.world[3][1], in.world[3][2]);
    }

    // One row: X Y Z drags of field `f` (0 position, 1 rotation, 2 scale) shown x `show`; mixed values read "(mixed)".
    void component(EditorContext& ctx, std::vector<Values*>& vs, const char* label, int f, float show, float speed, bool& active, const std::string& why) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn(), ImGui::TextUnformatted(label);
        static constexpr const char* kAxis[] = {"##x", "##y", "##z"};
        const auto field = [f](edit::Transform& t) -> glm::vec3& { return f == 0 ? t.position : f == 1 ? t.rotation : t.scale; };
        for (int a = 0; a < 3; ++a) {
            ImGui::TableNextColumn();
            ImGui::PushID(label);
            float value = field(*vs.back()->transform)[a] * show;
            const bool mixed = std::ranges::any_of(vs, [&](Values* v) { return std::abs(field(*v->transform)[a] * show - value) > 1e-4f; });
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool changed = ImGui::DragFloat(kAxis[a], &value, speed, 0, 0, mixed ? "(mixed)" : f == 2 ? "%.3f" : "%.2f");
            tipBlocked(why);
            if (ImGui::IsItemActivated()) mergeKey_ = ++drags_;
            active |= ImGui::IsItemActive();
            ImGui::PopID();
            if (!changed || !ctx.edits) continue;
            std::vector<edit::Key> keys;
            std::vector<edit::Transform> ts;
            for (Values* v : vs) {
                field(*v->transform)[a] = value / show; // the drag keeps these (refresh waits for its end)
                keys.push_back(v->key), ts.push_back(*v->transform);
            }
            ctx.dragActive = true;
            if (!ctx.report(ctx.edits->setTransform(keys, ts, mergeKey_))) sig_.reset();
        }
    }

    // ---- object ----

    void object(EditorContext& ctx, const edit::Instance& in, const std::string& blocked) {
        if (!ImGui::CollapsingHeader("Object", ImGuiTreeNodeFlags_DefaultOpen) || !primaryValues()) return;
        const Values& v = *primaryValues();
        const bool single = ctx.selection.keys().size() == 1;
        const std::string why = !blocked.empty() ? blocked : !single ? "Select one instance to change its type or flags." : "";
        ImGui::BeginDisabled(!why.empty());
        const auto name = ctx.objectList.find(in.objectId);
        const std::string preview = (name != ctx.objectList.end() ? name->second : "object") + " (" + std::to_string(in.objectId) + ")";
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##type", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(), typeFilter_.clear();
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##tf", "Filter object types", &typeFilter_);
            for (const auto& [id, n] : ctx.objectList) {
                if (!matches(n + " " + std::to_string(id), typeFilter_)) continue;
                const std::string item = n + " (" + std::to_string(id) + ")";
                if (ImGui::Selectable(item.c_str(), id == in.objectId) && id != in.objectId)
                    ctx.report(ctx.edits->setProperty(in.key, "objectId", id));
            }
            ImGui::EndCombo();
        }
        tipBlocked(why);
        // The intro flags the game reads at the load (formats::dormant / introHidden): byte +0x72.
        const auto flag = [&](const char* label, uint8_t bit, const char* tip) {
            bool on = v.flags[2] & bit;
            if (ImGui::Checkbox(label, &on)) {
                std::array<int, 4> f{v.flags[0], v.flags[1], v.flags[2], v.flags[3]};
                f[2] = on ? f[2] | bit : f[2] & ~bit;
                ctx.report(ctx.edits->setProperty(in.key, "flags", f));
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why.empty() ? tip : why.c_str());
        };
        flag("Dormant", 0x80, "Not introduced when the unit loads; a script's Birth (or a cinematic) introduces it later.");
        ImGui::SameLine();
        flag("Hidden at birth", 0x10, "Introduced hidden (the game notifier hides it).");
        ImGui::EndDisabled();
        textTable([&] {
            textRow("Intro script", in.scriptId ? "section %u" : "none", in.scriptId);
            textRow("Origin", "%s", in.editorCreated ? "editor (added by the project)" : "game data");
        });
    }

    // ---- light ----

    void light(EditorContext& ctx, const std::string& blocked) {
        if (!ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen) || !primaryValues() || !primaryValues()->light) return;
        const Values& v = *primaryValues();
        const bool single = ctx.selection.keys().size() == 1;
        const std::string why = !blocked.empty() ? blocked : !single ? "Select one light to edit its values." : "";
        // edited locally while the control is held; one property edit (one undo step, one scene re-decode) at release
        if (!lightEdit_ || !ImGui::IsAnyItemActive()) lightEdit_ = *v.light;
        formats::LightValues& l = *lightEdit_;
        ImGui::BeginDisabled(!why.empty());
        ImGui::ColorEdit3("Colour x intensity", l.color.data(), ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
        tipBlocked(why);
        if (ImGui::IsItemDeactivatedAfterEdit()) ctx.report(ctx.edits->setProperty(v.key, "values/color", l.color));
        ImGui::DragFloat("Radius", &l.radius, 5, 0, 1e6f, "%.0f");
        tipBlocked(why);
        if (ImGui::IsItemDeactivatedAfterEdit()) ctx.report(ctx.edits->setProperty(v.key, "values/radius", l.radius));
        if (ImGui::Checkbox("Lit", &l.lit)) ctx.report(ctx.edits->setProperty(v.key, "values/lit", l.lit));
        ImGui::EndDisabled();
        tipBlocked(why);
        ImGui::TextDisabled("Shadow slot: %s | cone %.1f / %.1f", l.shadow ? "yes" : "no", l.coneInner, l.coneOuter);
    }

    // ---- editor metadata ----

    void editorMeta(EditorContext& ctx, const edit::Instance& in, const nlohmann::json& meta, const std::string& blocked) {
        if (!ImGui::CollapsingHeader("Editor")) return;
        ImGui::BeginDisabled(!blocked.empty());
        const auto text = [&](const char* label, const char* field) {
            if (metaKey_ != in.key || metaRevision_ != ctx.historyRevision) metaText_[field] = meta.value(field, ""); // follow undo / redo
            std::string& s = metaText_[field];
            ImGui::InputText(label, &s);
            tipBlocked(blocked);
            if (ImGui::IsItemDeactivatedAfterEdit())
                ctx.report(ctx.edits->setMeta(ctx.selection.keys(), field, s.empty() ? nlohmann::json() : nlohmann::json(s)));
        };
        text("Label", "label");
        text("Layer", "layer");
        text("Group", "group");
        metaKey_ = in.key, metaRevision_ = ctx.historyRevision;
        bool hidden = meta.value("hidden", false), locked = meta.value("locked", false);
        if (ImGui::Checkbox("Hidden in the editor", &hidden)) ctx.report(ctx.edits->setMeta(ctx.selection.keys(), "hidden", hidden ? nlohmann::json(true) : nlohmann::json()));
        tipBlocked(blocked);
        ImGui::SameLine();
        if (ImGui::Checkbox("Locked", &locked)) ctx.report(ctx.edits->setMeta(ctx.selection.keys(), "locked", locked ? nlohmann::json(true) : nlohmann::json()));
        ImGui::EndDisabled();
        tipBlocked(blocked);
        ImGui::TextDisabled("Editor-only: saved in the project, never read by the game.");
    }

    // ---- runtime ----

    template <class F> static void textTable(F rows) {
        if (!ImGui::BeginTable("##rows", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) return;
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 120);
        rows();
        ImGui::EndTable();
    }

    static void runtime(EditorContext& ctx, const edit::Instance& in) {
        if (!ImGui::CollapsingHeader("Runtime (read only)")) return;
        const auto& w = *ctx.host->world;
        const int32_t uid = in.key.kind == edit::Kind::Intro ? int32_t(in.key.id) : 0;
        textTable([&] {
            textRow("Render meshes", "%zu", in.meshes.size());
            if (in.bounds) {
                const glm::vec3 s = (*in.bounds)[1] - (*in.bounds)[0];
                textRow("Bounds size", "%.0f x %.0f x %.0f", s.x, s.y, s.z);
            }
            if (!uid) return;
            size_t colliders = 0, vertices = 0;
            for (const auto& d : w.collision().dynamics)
                if (d.id == uid) ++colliders, vertices += d.shape ? d.shape->vertices.size() : 0;
            textRow("Colliders", colliders ? "%zu (%zu vertices)" : "none", colliders, vertices);
            textRow("Dormant / hidden", "%s / %s", in.dormant ? "yes" : "no", in.hidden ? "yes" : "no");
            if (const script::Object* o = w.script().find(uid)) {
                textRow("Script kind", "%s", kindName(o->kind));
                textRow("State", "%d (%.2f s in)", o->state, o->t);
                textRow("Script", "%s", o->script ? "VM instance" : "none");
                vec3Row("Origin now", w.objectOrigin(uid).value_or(o->pos));
                for (const auto& [vt, targets] : o->links) {
                    std::string list;
                    for (const int32_t t : targets) list += (list.empty() ? "" : ", ") + std::to_string(t);
                    textRow("Links", "function %d -> %s", int(vt), list.c_str());
                }
            } else {
                textRow("Script object", "%s", "none (not scripted, or the world has not ticked into this unit yet)");
            }
            for (const auto& e : w.enemies().all())
                if (e->uid() == uid) {
                    textRow("Enemy", "%s", e->type().name.c_str());
                    textRow("Health", "%.1f", e->health());
                    vec3Row("Position now", e->position());
                }
        });
    }

    static void unit(EditorContext& ctx, const std::string& name) {
        const auto& units = ctx.host->world->units();
        const auto it = std::ranges::find_if(units, [&](const auto& u) { return u.data.name == name; });
        if (it == units.end()) return ImGui::TextDisabled("%s is no longer loaded.", name.c_str());
        const size_t index = size_t(it - units.begin());
        const auto& meshes = *ctx.host->unitMeshes;
        textTable([&] {
            textRow("Unit", "%s", it->data.name.c_str());
            vec3Row("Offset", it->offset);
            if (index < meshes.size()) textRow("Scene meshes", "%u from %u", meshes[index].second, meshes[index].first);
            textRow("Portals", "%zu", it->data.portals.size());
            for (const auto& p : it->data.portals) textRow("", "-> %s", p.toUnit.c_str());
            textRow("Checkpoints", "%zu", it->data.checkpoints.size());
            textRow("Music", "%s", it->data.music.empty() ? "-" : it->data.music.c_str());
            textRow("Sky dome", "%s", it->data.skyObject.empty() ? "-" : it->data.skyObject.c_str());
        });
    }

    std::optional<std::tuple<uint64_t, uint64_t, uint64_t, bool>> sig_;
    std::vector<Values> values_; // per selected key, selection order (the primary last)
    uint64_t drags_ = 0, mergeKey_ = 0;
    std::optional<formats::LightValues> lightEdit_;
    std::string typeFilter_;
    std::map<std::string, std::string> metaText_;
    edit::Key metaKey_;
    uint64_t metaRevision_ = UINT64_MAX;
};

} // namespace

OU_EDITOR_PANEL(DetailsPanel, 300);

} // namespace ou::editor
