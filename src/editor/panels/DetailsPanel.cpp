// Details: the primary selected instance's properties (read only until property editing lands), or the selected unit's.
#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

const char* kindName(script::Kind k) {
    static constexpr const char* names[] = {"Volume", "Plane", "Switch", "Door", "Scripted"};
    return size_t(k) < std::size(names) ? names[size_t(k)] : "?";
}

class DetailsPanel final : public Panel {
public:
    DetailsPanel() : Panel("Details", Slot::RightBottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (const edit::Instance* in = ctx.primaryInstance()) instance(ctx, *in);
        else if (!ctx.selection.unit().empty()) unit(ctx, ctx.selection.unit());
        else ImGui::TextDisabled("Select a unit or an object in the Outliner.");
        ImGui::End();
    }

private:
    static void instance(EditorContext& ctx, const edit::Instance& in) {
        const auto& w = *ctx.host->world;
        const int32_t uid = int32_t(in.key.id);
        const script::Object* o = in.key.kind == edit::Kind::Intro ? w.script().find(uid) : nullptr;
        ImGui::TextUnformatted(in.typeName.empty() ? in.name.c_str() : in.typeName.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Focus")) ctx.focusSelection();
        if (const size_t n = ctx.selection.keys().size(); n > 1) ImGui::SameLine(), ImGui::TextDisabled("(%zu selected; showing the last)", n);
        if (ImGui::BeginTable("##details", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 120);
            textRow("Unique id", "%d", uid);
            textRow("Unit", "%s", in.key.unit.c_str());
            const edit::Transform t = edit::fromMatrix(in.local);
            textRow("Object type", "%u", unsigned(in.objectId));
            vec3Row("Position", glm::vec3(in.world[3]));
            vec3Row("Rotation (deg)", glm::degrees(t.rotation));
            vec3Row("Scale", t.scale);
            textRow("Intro script", in.scriptId ? "section %u" : "none", in.scriptId);
            if (o) {
                textRow("Script kind", "%s", kindName(o->kind));
                if (const auto at = w.objectOrigin(o->uid)) vec3Row("Origin now", *at);
            } else {
                textRow("Script object", "%s", "none (not scripted, or the world has not ticked into this unit yet)");
            }
            const auto m = ctx.host->objectMeshes->find(uid);
            textRow("Render meshes", "%zu", m == ctx.host->objectMeshes->end() ? size_t(0) : m->second.size());
            ImGui::EndTable();
        }
        ImGui::TextDisabled("Read-only: editing comes with the edit data model (milestone 2).");
    }

    static void unit(EditorContext& ctx, const std::string& name) {
        const auto& units = ctx.host->world->units();
        const auto it = std::ranges::find_if(units, [&](const auto& u) { return u.data.name == name; });
        if (it == units.end()) return ImGui::TextDisabled("%s is no longer loaded.", name.c_str());
        if (!ImGui::BeginTable("##unit", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) return;
        const size_t index = size_t(it - units.begin());
        const auto& meshes = *ctx.host->unitMeshes;
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 120);
        textRow("Unit", "%s", it->data.name.c_str());
        vec3Row("Offset", it->offset);
        if (index < meshes.size()) textRow("Scene meshes", "%u from %u", meshes[index].second, meshes[index].first);
        textRow("Portals", "%zu", it->data.portals.size());
        for (const auto& p : it->data.portals) textRow("", "-> %s", p.toUnit.c_str());
        textRow("Checkpoints", "%zu", it->data.checkpoints.size());
        textRow("Music", "%s", it->data.music.empty() ? "-" : it->data.music.c_str());
        textRow("Sky dome", "%s", it->data.skyObject.empty() ? "-" : it->data.skyObject.c_str());
        ImGui::EndTable();
    }
};

} // namespace

std::unique_ptr<Panel> makeDetailsPanel() { return std::make_unique<DetailsPanel>(); }

} // namespace ou::editor
