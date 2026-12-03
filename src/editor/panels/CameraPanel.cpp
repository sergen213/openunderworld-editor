// Camera: the game camera as the last tick left it (World::camera, the orbit camera's mode / distance / pivot, the
// camera trigger volumes it reads, a playing camera spline). In Edit and Simulate the viewport shows the editor camera.
#include <string>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/panels/RuntimeWidgets.hpp"

namespace ou::editor {
namespace {

const char* orbitModeName(int m) { // World::cameraMode: tru.exe CameraManager request slot 17 values
    switch (m) {
    case -1: return "not updated yet";
    case 1: return "on foot";
    case 4: return "free climb";
    case 11: return "hang";
    case 19: return "under water";
    case 20: return "water surface";
    default: return "other";
    }
}

class CameraPanel final : public Panel {
public:
    CameraPanel() : Panel("Camera", Slot::RightBottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        runtimeHeader(ctx);
        const game::World& w = *ctx.host->world;
        const game::CameraState& c = w.camera();
        if (ctx.mode != Mode::Play) ImGui::TextDisabled("The viewport shows the editor camera; these are the game camera's values.");
        if (ImGui::BeginTable("##camera", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 110);
            textRow("Mode", "%d (%s)", w.cameraMode(), orbitModeName(w.cameraMode()));
            if (!w.cameraTriggerList().empty()) textRow("Mode record", "%d", w.cameraTriggerList()[0]);
            textRow("Spline", "%s", w.splineCameraActive() ? "a unit camera spline plays" : "-");
            textRow("Unit", "%s", w.cameraUnit().c_str());
            textRow("Distance", "%.1f", w.cameraDistance());
            vec3Row("Pivot", w.cameraPivot());
            vec3Row("Position", c.position);
            vec3Row("Target", c.target);
            textRow("Yaw / pitch", "%.1f / %.1f deg", glm::degrees(c.yaw), glm::degrees(c.pitch));
            textRow("FOV", "%.1f deg", c.fovDeg > 0 ? c.fovDeg : w.fovDeg);
            if (const auto v = w.cameraRecordVolume()) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::TextUnformatted("Level camera");
                ImGui::TableNextColumn(), uidCell(ctx, *v, "from volume " + std::to_string(*v), false);
            }
            ImGui::EndTable();
        }
        ImGui::SeparatorText("Camera trigger volumes");
        const auto& list = w.cameraTriggerList(); // [the mode record id, active volume uids..., -1000 - markup with a block]
        if (list.size() < 2) ImGui::TextDisabled("none active");
        for (size_t i = 1; i < list.size(); ++i) {
            const int32_t uid = list[i];
            if (uid <= -1000) {
                ImGui::Text("markup %d (its camera command block)", -1000 - uid);
                continue;
            }
            const script::Object* o = w.script().find(uid);
            uidCell(ctx, uid, std::to_string(uid) + "  " + (o ? o->name : std::string("?")), false);
        }
        ImGui::End();
    }
};

} // namespace

std::unique_ptr<Panel> makeCameraPanel() { return std::make_unique<CameraPanel>(); }

} // namespace ou::editor
