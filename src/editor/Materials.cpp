// Material browser (Materials.hpp; docs/materials.md).
#include "editor/Materials.hpp"

#include <algorithm>

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include "editor/EditorContext.hpp"
#include "formats/Shader.hpp"
#include "render/ShaderTranslate.hpp"

namespace ou::editor {
namespace {
// The renderer object: a swap makes a new one (and a new UI descriptor pool).
std::string rendererKey(const EditorContext& ctx) { return ctx.host->rendererName + std::to_string(uintptr_t(ctx.host->renderer)); }
} // namespace

std::vector<MaterialRow> sceneMaterials(EditorContext& ctx) {
    const scene::SceneData* s = ctx.host->scene;
    if (!s) return {};
    std::vector<MaterialRow> rows(s->materials.size());
    std::map<uint32_t, size_t> byId;
    for (size_t i = 0; i < rows.size(); ++i) rows[i].index = i, byId.emplace(s->materials[i].id, i);
    for (const auto& m : s->meshes)
        for (const auto& sm : m.submeshes)
            if (const auto it = byId.find(sm.materialId); it != byId.end()) ++rows[it->second].uses, rows[it->second].doubleSided += sm.doubleSided;
    return rows;
}

const ShaderInfo& shaderInfo(EditorContext& ctx, uint64_t hash, bool colorFromVertex) {
    auto& slot = ctx.render.materials.shaders[{hash, colorFromVertex}];
    if (slot.present || !slot.error.empty() || !hash) return slot;
    const scene::SceneData* s = ctx.host->scene;
    const auto code = s ? std::ranges::find(s->shaders, hash, &scene::ShaderCode::hash) : decltype(s->shaders.end()){};
    if (!s || code == s->shaders.end()) {
        slot.error = "not in the uploaded scene";
        return slot;
    }
    slot.present = true;
    try {
        const auto program = formats::d3d9::parse(std::span<const uint8_t>(code->bytecode));
        slot.disassembly = formats::d3d9::disassemble(program);
        const auto g = render::sm3::translate(program, ctx.host->rendererName == "vulkan", colorFromVertex && !code->pixel);
        slot.translated = !g.source.empty(), slot.glsl = g.source, slot.error = g.error;
    } catch (const std::exception& e) {
        slot.error = e.what();
    }
    return slot;
}

std::string validateShader(EditorContext& ctx, uint64_t hash, bool colorFromVertex) {
    auto& info = const_cast<ShaderInfo&>(shaderInfo(ctx, hash, colorFromVertex));
    if (!info.translated) return info.validation.emplace(info.error.empty() ? "not translated" : info.error);
    const scene::SceneData* s = ctx.host->scene;
    const auto code = std::ranges::find(s->shaders, hash, &scene::ShaderCode::hash);
    const auto program = formats::d3d9::parse(std::span<const uint8_t>(code->bytecode));
    std::string out;
    for (const bool vulkan : {false, true}) { // each flavour from its own translation (the prelude's #define differs)
        const auto g = render::sm3::translate(program, vulkan, colorFromVertex && !code->pixel);
        std::string error;
        if (render::sm3::compileSpirv(g.source, code->pixel, vulkan, error).empty())
            out += std::string(vulkan ? "Vulkan: " : "OpenGL: ") + (error.empty() ? g.error : error) + "\n";
    }
    return *(info.validation = out);
}

uint64_t materialImage(EditorContext& ctx, uint32_t textureId, std::string* why) {
    auto& st = ctx.render.materials;
    auto& r = *ctx.host->renderer;
    if (st.imagesRenderer != rendererKey(ctx)) // a swap: the old sets died with the old UI pool
        st.images.clear(), st.retired.clear(), st.imagesRenderer = rendererKey(ctx), st.imagesScene = ctx.host->sceneVersion;
    if (st.imagesScene != ctx.host->sceneVersion) { // a new upload: the old views go once the frames that drew them retire
        for (const auto& [id, set] : st.images) st.retired.emplace_back(ImGui::GetFrameCount() + 3, set);
        st.images.clear(), st.imagesScene = ctx.host->sceneVersion;
    }
    const render::NativeTexture t = r.uiTexture(textureId);
    if (t.api == render::NativeUi::Api::None) {
        if (why) *why = "not a 2D texture of the uploaded scene (absent, failed or a cube map)";
        return 0;
    }
    if (t.api == render::NativeUi::Api::OpenGL) return t.glTexture;
    if (const auto it = st.images.find(textureId); it != st.images.end()) return uint64_t(uintptr_t(it->second));
    if (st.images.size() >= 32) { // the UI pool holds 64 sets: keep the newest 32
        st.retired.emplace_back(ImGui::GetFrameCount() + 3, st.images.begin()->second);
        st.images.erase(st.images.begin());
    }
    const VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(VkImageView(t.vkImageView), VkImageLayout(t.vkLayout));
    if (!set) {
        if (why) *why = "no UI descriptor set left";
        return 0;
    }
    st.images[textureId] = set;
    return uint64_t(uintptr_t(set));
}

void retireMaterialImages(EditorContext& ctx) {
    auto& st = ctx.render.materials;
    if (st.imagesRenderer != rendererKey(ctx)) st.images.clear(), st.retired.clear(), st.imagesRenderer = rendererKey(ctx);
    if (st.retired.empty() || ctx.host->rendererName != "vulkan") return st.retired.clear();
    std::erase_if(st.retired, [](const auto& e) {
        if (ImGui::GetFrameCount() < e.first) return false;
        ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet(e.second));
        return true;
    });
}

} // namespace ou::editor
