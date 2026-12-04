// Physics: the World's Jolt scene (statistics, layers, the fixed simulation constants), its bodies (filtered, selection
// sync, an inspector with the owner object's collision primitives), the collision query tool and the terrain group
// overrides (Physics.hpp; docs/physics.md).
#include <algorithm>
#include <cstdio>
#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Physics.hpp"
#include "editor/RenderSettings.hpp"
#include "editor/Widgets.hpp"
#include "game/Game.hpp"
#include "physics/Physics.hpp"

namespace ou::editor {
namespace {

using Kind = physics::Scene::DebugKind;
constexpr int kKinds = int(Kind::Character) + 1;
constexpr const char* kMotion[] = {"static", "kinematic", "dynamic"};
constexpr const char* kPrim[] = {"sphere", "box", "capsule"};

// The Jolt system's gravity (physics::kJointGravity, units per 30 Hz frame squared) and the engine's units: shown, not
// editable (the game's own; replays and saves assume them).
constexpr float kGravityPerFrame2 = physics::kJointGravity, kUnitsPerMetre = physics::kUnitsPerMetre;
constexpr const char* kFixed = "Read only: the simulation's fixed constants (tru.exe's values). Changing them would change every replay "
                               "and save; the Jolt solver settings are private to the engine (src/physics/Physics.cpp).";

ImVec4 colorOf(uint32_t c) { return ImGui::ColorConvertU32ToFloat4(c); }

class PhysicsPanel final : public Panel {
public:
    PhysicsPanel() : Panel("Physics", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        auto& st = ctx.render.physics;
        const auto& w = *ctx.host->world;
        const auto& scene = w.physics();
        const auto rows = physicsBodies(ctx);
        ImGui::Text("%u bodies, %u awake | physics %.2f ms a tick", scene.bodyCount(), scene.activeBodyCount(), st.stepMs);
        if (st.contacts) ImGui::SameLine(), ImGui::TextDisabled("| %zu contacts", scene.contacts().size());
        if (rows.empty())
            ImGui::TextDisabled("No Jolt bodies: the scene builds them while something can land (loose objects, vehicles, ragdolls, joints).");
        world(scene);
        query(ctx);
        bodies(ctx, rows);
        inspector(ctx, rows);
        terrain(ctx);
        ImGui::End();
    }

private:
    void world(const physics::Scene& scene) {
        if (!ImGui::CollapsingHeader("World")) return;
        if (ImGui::BeginTable("##const", 2, ImGuiTableFlags_SizingStretchProp)) {
            textRow("Tick", "60 Hz (1/60 s)");
            textRow("Gravity", "%.5f units/frame^2 = %.1f m/s^2 (30 Hz frames)", kGravityPerFrame2, kGravityPerFrame2 * 900 / kUnitsPerMetre);
            textRow("Units", "%.0f per metre", kUnitsPerMetre);
            ImGui::EndTable();
        }
        ImGui::TextDisabled("(read only)");
        ImGui::SetItemTooltip("%s", kFixed);
        const auto layers = scene.layerTable();
        if (ImGui::TreeNode("##layers", "Object layers (%zu)", layers.size())) {
            if (ImGui::BeginTable("##layers", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Layer"), ImGui::TableSetupColumn("Broad phase"), ImGui::TableSetupColumn("Collides with");
                ImGui::TableHeadersRow();
                for (const auto& l : layers) {
                    std::string with;
                    for (size_t i = 0; i < layers.size(); ++i)
                        if (l.collides >> i & 1) with += (with.empty() ? "" : ", ") + std::string(layers[i].name);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(std::string(l.name).c_str());
                    ImGui::TableNextColumn(), ImGui::Text("%u", l.broadPhase);
                    ImGui::TableNextColumn(), ImGui::TextWrapped("%s", with.empty() ? "-" : with.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Shape colours")) {
            for (int k = 0; k < kKinds; ++k) {
                ImGui::ColorButton(("##k" + std::to_string(k)).c_str(), colorOf(physics::Scene::debugKindColor(Kind(k))), ImGuiColorEditFlags_NoTooltip, {12, 12});
                ImGui::SameLine(), ImGui::TextUnformatted(std::string(physics::Scene::debugKindName(Kind(k))).c_str());
            }
            ImGui::TreePop();
        }
    }

    void query(EditorContext& ctx) {
        if (!ImGui::CollapsingHeader("Collision query", ImGuiTreeNodeFlags_DefaultOpen)) return;
        auto& st = ctx.render.physics;
        int q = int(st.query);
        ImGui::SetNextItemWidth(160);
        if (ImGui::Combo("Tool", &q, "Off (click selects)\0Ray cast\0Sphere sweep\0Capsule sweep\0Overlap (capsule)\0Ground probe\0"))
            st.query = PhysicsQuery(q), st.hover.reset();
        ImGui::SetItemTooltip("While a tool is on, a click in the viewport runs it (read only: CollisionMesh / Jolt queries) instead of "
                              "selecting; the cursor previews it.");
        int mask = st.mask == collision::kSolidMask ? 0 : st.mask == collision::kCameraMask ? 1 : st.mask == collision::kSightMask ? 2 : 3;
        ImGui::SetNextItemWidth(160);
        if (ImGui::Combo("Mask", &mask, "Lara (solid)\0Camera\0Sight\0Lara terrain only\0"))
            st.mask = mask == 0 ? collision::kSolidMask : mask == 1 ? collision::kCameraMask : mask == 2 ? collision::kSightMask : collision::kTerrainMask;
        ImGui::SetItemTooltip("The query mask: which faces count (collision::queryable)");
        ImGui::SetNextItemWidth(160), ImGui::DragFloat("Max distance", &st.maxDistance, 50, 100, 200000, "%.0f");
        if (st.query == PhysicsQuery::SphereSweep || st.query == PhysicsQuery::CapsuleSweep || st.query == PhysicsQuery::Overlap)
            ImGui::SetNextItemWidth(160), ImGui::DragFloat("Radius", &st.radius, 1, 1, 2000, "%.1f");
        if (st.query == PhysicsQuery::CapsuleSweep || st.query == PhysicsQuery::Overlap)
            ImGui::SetNextItemWidth(160), ImGui::DragFloat("Height", &st.height, 1, 1, 5000, "%.0f");
        if (st.query == PhysicsQuery::GroundProbe) {
            ImGui::SetNextItemWidth(160), ImGui::DragFloat("Above", &st.probeAbove, 1, 0, 5000, "%.0f");
            ImGui::SetNextItemWidth(160), ImGui::DragFloat("Below", &st.probeBelow, 1, 0, 5000, "%.0f");
        }
        if (st.last) {
            ImGui::TextWrapped("%s", describe(*st.last).c_str());
            if (st.last->jolt && st.last->hit)
                ImGui::TextDisabled("Jolt narrow phase: %.2f units from it", glm::distance(*st.last->jolt, st.last->hit->point));
            else if (st.last->query == PhysicsQuery::Ray && st.last->hit)
                ImGui::TextDisabled("Jolt: no shape met (the Jolt scene holds terrain and colliders only while something can land)");
            if (st.last->owner) {
                if (const auto k = ctx.instances.keyForUid(st.last->owner); k && ImGui::SmallButton("Select the object")) ctx.selection.select(*k);
            }
            if (ImGui::SmallButton("Clear")) st.last.reset();
        }
    }

    void bodies(EditorContext& ctx, const std::vector<BodyRow>& rows) {
        if (!ImGui::CollapsingHeader("Bodies", ImGuiTreeNodeFlags_DefaultOpen)) return;
        auto& st = ctx.render.physics;
        const auto layers = ctx.host->world->physics().layerTable();
        ImGui::SetNextItemWidth(110);
        if (ImGui::BeginCombo("##kind", st.kindFilter < 0 ? "Any kind" : std::string(physics::Scene::debugKindName(Kind(st.kindFilter))).c_str())) {
            if (ImGui::Selectable("Any kind", st.kindFilter < 0)) st.kindFilter = -1;
            for (int k = 0; k < kKinds; ++k)
                if (ImGui::Selectable(std::string(physics::Scene::debugKindName(Kind(k))).c_str(), st.kindFilter == k)) st.kindFilter = k;
            ImGui::EndCombo();
        }
        ImGui::SameLine(), ImGui::SetNextItemWidth(110);
        if (ImGui::BeginCombo("##layer", st.layerFilter < 0 || size_t(st.layerFilter) >= layers.size() ? "Any layer" : std::string(layers[st.layerFilter].name).c_str())) {
            if (ImGui::Selectable("Any layer", st.layerFilter < 0)) st.layerFilter = -1;
            for (size_t i = 0; i < layers.size(); ++i)
                if (ImGui::Selectable(std::string(layers[i].name).c_str(), st.layerFilter == int(i))) st.layerFilter = int(i);
            ImGui::EndCombo();
        }
        ImGui::SameLine(), ImGui::SetNextItemWidth(90);
        ImGui::Combo("##sleep", &st.sleepFilter, "Any\0Awake\0Asleep\0");
        if (!ImGui::BeginTable("##bodies", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp,
                               {0, 180}))
            return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"Kind", "Owner", "Layer", "Motion", "Mass", "Speed"}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        const edit::Key* sel = ctx.selection.primary();
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            if (st.kindFilter >= 0 && int(r.d.kind) != st.kindFilter) continue;
            if (st.layerFilter >= 0 && int(r.d.layer) != st.layerFilter) continue;
            if (st.sleepFilter && r.d.asleep != (st.sleepFilter == 2)) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool picked = (st.body && st.body->first == r.d.kind && st.body->second == r.d.key) || (sel && r.key && *sel == *r.key);
            const std::string label = std::string(physics::Scene::debugKindName(r.d.kind)) + "##b" + std::to_string(i);
            ImGui::PushStyleColor(ImGuiCol_Text, colorOf(r.d.asleep ? 0xFF909090u : physics::Scene::debugKindColor(r.d.kind)));
            if (ImGui::Selectable(label.c_str(), picked, ImGuiSelectableFlags_SpanAllColumns)) {
                st.body = {r.d.kind, r.d.key};
                if (r.key) ctx.selection.select(*r.key);
            }
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            if (r.uid) ImGui::Text("%d %s", r.uid, r.object.c_str());
            else ImGui::TextDisabled("%s", r.d.name.empty() ? "-" : r.d.name.c_str());
            ImGui::TableNextColumn(), ImGui::TextUnformatted(r.d.layer < layers.size() ? std::string(layers[r.d.layer].name).c_str() : "?");
            ImGui::TableNextColumn(), ImGui::Text("%s%s", kMotion[int(r.d.motion)], r.d.asleep ? " (asleep)" : "");
            ImGui::TableNextColumn(), ImGui::Text("%.1f", r.d.mass);
            ImGui::TableNextColumn(), ImGui::Text("%.0f", glm::length(r.d.vel));
        }
        ImGui::EndTable();
    }

    void inspector(EditorContext& ctx, const std::vector<BodyRow>& rows) {
        if (!ImGui::CollapsingHeader("Body", ImGuiTreeNodeFlags_DefaultOpen)) return;
        auto& st = ctx.render.physics;
        auto it = st.body ? std::ranges::find_if(rows, [&](const BodyRow& r) { return r.d.kind == st.body->first && r.d.key == st.body->second; })
                          : rows.end();
        if (it == rows.end()) // else the selected instance's first body
            if (const edit::Key* sel = ctx.selection.primary())
                it = std::ranges::find_if(rows, [&](const BodyRow& r) { return r.key && *r.key == *sel; });
        if (it == rows.end()) return ImGui::TextDisabled("Pick a body in the list, or select an object that has one.");
        const auto& d = it->d;
        if (ImGui::BeginTable("##body", 2, ImGuiTableFlags_SizingStretchProp)) {
            textRow("Kind", "%s", std::string(physics::Scene::debugKindName(d.kind)).c_str());
            textRow("Key", "0x%llX", (unsigned long long)d.key);
            if (it->uid) textRow("Owner", "%d %s", it->uid, it->object.c_str());
            if (!d.name.empty()) textRow("Name", "%s", d.name.c_str());
            const auto layers = ctx.host->world->physics().layerTable();
            textRow("Layer", "%s", d.layer < layers.size() ? std::string(layers[d.layer].name).c_str() : "?");
            textRow("Motion", "%s%s%s", kMotion[int(d.motion)], d.asleep ? ", asleep" : "", d.sensor ? ", sensor" : "");
            vec3Row("Centre of mass", d.pos);
            const glm::vec3 e = glm::degrees(glm::eulerAngles(d.rot));
            vec3Row("Rotation (deg)", e);
            vec3Row("Velocity", d.vel);
            vec3Row("Angular (rad/s)", d.angVel);
            vec3Row("Bounds min", d.boundsMin);
            vec3Row("Bounds max", d.boundsMax);
            textRow("Mass", "%.2f kg", d.mass);
            textRow("Friction", "%.2f", d.friction);
            textRow("Restitution", "%.2f", d.restitution);
            ImGui::EndTable();
        }
        if (it->object.empty()) return;
        const physics::ObjectPhysics* o = objectPhysics(ctx, it->object);
        if (!o) return ImGui::TextDisabled("%s: no object collision data", it->object.c_str());
        const auto mp = physics::massProps(*o);
        ImGui::SeparatorText(("Object " + it->object).c_str());
        ImGui::Text("class %d, %zu primitives, %zu markers, %zu engagement sets, data mass %.1f", o->physClass, o->prims.size(), o->markers.size(),
                    o->engagements.size(), mp.mass);
        ImGui::TextDisabled("(read only)");
        ImGui::SetItemTooltip("The object's collision primitives come from its DRM (HInfo); the project override layer has no record "
                              "for them, so they cannot be edited here.");
        if (o->prims.empty() || !ImGui::BeginTable("##prims", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp))
            return;
        for (const char* c : {"Shape", "Solid", "Segment", "Position", "Size", "Mass"}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        for (const auto& p : o->prims) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(), ImGui::TextUnformatted(kPrim[int(p.kind)]);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(p.solid() ? "yes" : "no");
            ImGui::TableNextColumn(), ImGui::Text("%d", p.segment);
            ImGui::TableNextColumn(), ImGui::Text("%.0f %.0f %.0f", p.pos.x, p.pos.y, p.pos.z);
            ImGui::TableNextColumn();
            if (p.kind == physics::PrimKind::Box) ImGui::Text("%.0f x %.0f x %.0f", p.size.x, p.size.y, p.size.z);
            else if (p.kind == physics::PrimKind::Capsule) ImGui::Text("r %.0f, length %.0f", p.radius, p.length);
            else ImGui::Text("r %.0f", p.radius);
            ImGui::TableNextColumn(), ImGui::Text("%u", p.mass);
        }
        ImGui::EndTable();
    }

    void terrain(EditorContext& ctx) {
        if (!ImGui::CollapsingHeader("Terrain groups")) return;
        const auto groups = terrainGroups(ctx);
        const std::string blocked = ctx.editBlocked();
        ImGui::TextWrapped("A group off: none of its faces collide (red with Show > Collision). Saved as a project override, applied as the "
                           "unit loads; the unit reloads.");
        std::string unit;
        bool open = false;
        for (size_t i = 0; i < groups.size(); ++i) {
            const auto& g = groups[i];
            if (g.unit != unit) {
                if (open) ImGui::TreePop();
                unit = g.unit;
                open = ImGui::TreeNode(("##tg" + unit).c_str(), "%s", unit.c_str());
            }
            if (!open) continue;
            ImGui::PushID(int(i));
            bool on = g.enabled;
            const std::string why = !blocked.empty() ? blocked : !g.model ? "This group has no model-list index: no override key." : "";
            ImGui::BeginDisabled(!why.empty());
            if (ImGui::Checkbox("##on", &on))
                if (const auto e = setTerrainGroup(ctx, g.unit, *g.model, on); !e.empty()) ctx.notify.error(e);
            ImGui::EndDisabled();
            if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
            ImGui::SameLine();
            if (g.model) ImGui::Text("group %u (model %u), %zu faces%s", g.group, *g.model, g.faces, g.overridden ? " *" : "");
            else ImGui::TextDisabled("group %u, %zu faces", g.group, g.faces);
            if (g.overridden) {
                ImGui::SameLine();
                ImGui::BeginDisabled(!blocked.empty());
                if (ImGui::SmallButton("Reset"))
                    if (const auto e = setTerrainGroup(ctx, g.unit, *g.model, nullptr); !e.empty()) ctx.notify.error(e);
                ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : "Back to the data's own state for this group.");
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
        if (open) ImGui::TreePop();
    }
};

} // namespace

OU_EDITOR_PANEL(PhysicsPanel, 3100);

} // namespace ou::editor
