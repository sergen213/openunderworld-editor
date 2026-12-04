// Materials: the uploaded scene's materials (Materials.hpp): their textures, blend state, registers and shaders (the
// D3D9 programs and the GLSL the engine translates them to, with a compile check). Read only: see docs/materials.md.
#include <cinttypes>
#include <cstdio>
#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Materials.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"
#include "scene/Assets.hpp"

namespace ou::editor {
namespace {

const char* status(EditorContext& ctx, uint64_t hash, bool skin) {
    if (!hash) return "generic";
    const ShaderInfo& s = shaderInfo(ctx, hash, skin);
    return s.translated ? "translated" : s.present ? "failed" : "missing";
}

class MaterialsPanel final : public Panel {
public:
    MaterialsPanel() : Panel("Materials", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        retireMaterialImages(ctx);
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const scene::SceneData* scene = ctx.host->scene;
        auto& st = ctx.render.materials;
        if (!scene) {
            ImGui::TextDisabled("No scene is uploaded.");
            return ImGui::End();
        }
        const auto rows = sceneMaterials(ctx);
        ImGui::Text("%zu materials, %zu shader programs in the scene", rows.size(), scene->shaders.size());
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##filter", "Filter by id or shader hash", st.filter, sizeof st.filter);
        list(ctx, *scene, rows);
        ImGui::Separator();
        if (st.selected >= 0 && size_t(st.selected) < scene->materials.size()) details(ctx, scene->materials[size_t(st.selected)], rows[size_t(st.selected)]);
        else ImGui::TextDisabled("Select a material.");
        ImGui::End();
    }

private:
    void list(EditorContext& ctx, const scene::SceneData& scene, const std::vector<MaterialRow>& rows) {
        auto& st = ctx.render.materials;
        const ImGuiTableFlags f = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
        if (!ImGui::BeginTable("materials", 6, f, ImVec2(0, ImGui::GetContentRegionAvail().y * 0.4f))) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"Id", "Vertex", "Pixel", "Blend", "Uses", "2-sided"}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        for (const auto& r : rows) {
            const auto& m = scene.materials[r.index];
            char idText[96];
            std::snprintf(idText, sizeof idText, "%u##%zu", m.id, r.index);
            char hashes[64];
            std::snprintf(hashes, sizeof hashes, "%u %016" PRIx64 " %016" PRIx64, m.id, m.vertexShader, m.pixelShader);
            if (!matches(hashes, st.filter)) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(idText, st.selected == int(r.index), ImGuiSelectableFlags_SpanAllColumns)) st.selected = int(r.index);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(status(ctx, m.vertexShader, m.skinParams));
            ImGui::TableNextColumn(), ImGui::TextUnformatted(status(ctx, m.pixelShader, false));
            ImGui::TableNextColumn(), ImGui::Text("%u", m.blendMode);
            ImGui::TableNextColumn(), ImGui::Text("%zu", r.uses);
            ImGui::TableNextColumn(), ImGui::Text("%zu", r.doubleSided);
        }
        ImGui::EndTable();
    }

    void details(EditorContext& ctx, const scene::Material& m, const MaterialRow& r) {
        ImGui::Text("Material %u: blend mode %u, alpha threshold %u, flags 0x%08X%s%s", m.id, m.blendMode, m.alphaThreshold, m.flags,
                    m.flags & 4 ? " (fogged)" : "", m.skinParams ? ", skin params" : "");
        ImGui::Text("%zu sub-meshes draw with it, %zu of them double-sided", r.uses, r.doubleSided);
        if (ImGui::CollapsingHeader("Textures", ImGuiTreeNodeFlags_DefaultOpen))
            for (const auto& s : m.samplers) {
                ImGui::PushID(s.reg);
                std::string why;
                const uint64_t img = scene::readsRenderTarget(s) ? 0 : materialImage(ctx, s.textureId, &why);
                if (img) ImGui::Image(ImTextureID(img), ImVec2(64, 64));
                else ImGui::Dummy(ImVec2(64, 64));
                ImGui::SameLine();
                ImGui::BeginGroup();
                ImGui::Text("s%u  texture %u  source %u class %u  category %u", s.reg, s.textureId, s.source, s.cls, s.category);
                if (scene::readsRenderTarget(s)) ImGui::TextDisabled("Bound to the %s copy at draw time", s.cls == 9 ? "back buffer" : "depth buffer");
                else if (!img) ImGui::TextDisabled("%s", why.c_str());
                ImGui::EndGroup();
                ImGui::PopID();
            }
        if (ImGui::CollapsingHeader("Registers (read only)")) {
            ImGui::TextDisabled("Uploaded once per scene from the DRM's material records; the renderers have no");
            ImGui::TextDisabled("per-material override path that leaves the Original shading untouched.");
            const auto regs = [](const char* what, int base, const std::vector<float>& p) {
                for (size_t i = 0; i + 3 < p.size(); i += 4) ImGui::Text("%s c%zu  %.4f %.4f %.4f %.4f", what, base + i / 4, p[i], p[i + 1], p[i + 2], p[i + 3]);
            };
            regs("VS", 25, m.vsParams);
            regs("PS", 100, m.psParams);
        }
        shader(ctx, "Vertex shader", m.vertexShader, m.skinParams);
        shader(ctx, "Pixel shader", m.pixelShader, false);
    }

    void shader(EditorContext& ctx, const char* label, uint64_t hash, bool skin) {
        ImGui::PushID(label);
        if (!ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen)) return ImGui::PopID();
        if (!hash) {
            ImGui::TextDisabled("None: the material draws with the generic shading.");
            return ImGui::PopID();
        }
        const ShaderInfo& s = shaderInfo(ctx, hash, skin);
        ImGui::Text("Hash %016" PRIx64 ": %s", hash, s.translated ? "translated to GLSL" : s.present ? "translation failed: generic shading" : "missing");
        if (!s.error.empty()) ImGui::TextWrapped("%s", s.error.c_str());
        ImGui::BeginDisabled(!s.translated);
        if (ImGui::Button("Compile check")) validateShader(ctx, hash, skin);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", !s.translated ? "No GLSL translation for this shader." : "Compiles the translation for OpenGL 4.5 and Vulkan 1.3 (libshaderc) and shows the diagnostics");
        if (s.validation) {
            ImGui::SameLine();
            if (s.validation->empty()) ImGui::TextColored(themeColour(Tone::Success), "both compile");
            else ImGui::TextColored(themeColour(Tone::Error), "errors");
            if (!s.validation->empty()) ImGui::TextWrapped("%s", s.validation->c_str());
        }
        if (ImGui::BeginTabBar("src")) {
            for (const auto& [tab, text] : {std::pair{"GLSL", &s.glsl}, {"D3D9", &s.disassembly}})
                if (ImGui::BeginTabItem(tab)) {
                    ImGui::InputTextMultiline("##src", const_cast<char*>(text->c_str()), text->size() + 1, ImVec2(-1, 200), ImGuiInputTextFlags_ReadOnly);
                    ImGui::EndTabItem();
                }
            ImGui::EndTabBar();
        }
        ImGui::TextDisabled("Draws with it while Original shaders are on (the preset's default).");
        ImGui::PopID();
    }
};

} // namespace

OU_EDITOR_PANEL(MaterialsPanel, 2500);

} // namespace ou::editor
