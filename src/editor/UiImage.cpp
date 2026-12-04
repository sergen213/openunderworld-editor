#include "editor/UiImage.hpp"

#include <imgui_impl_vulkan.h>
#include <vulkan/vulkan.h>

namespace ou::editor {

namespace {
uint64_t g_backend = 0; // UiImage::backendStarted calls
} // namespace

void UiImage::backendStarted() { ++g_backend; }

bool UiImage::empty() const { return backend_ != g_backend || tex_.api == render::NativeUi::Api::None; }

void UiImage::retire(bool all) {
    if (set_ && (all || tex_.api != render::NativeUi::Api::Vulkan)) // frames in flight may still draw it
        retired_.emplace_back(ImGui::GetFrameCount() + 3, std::exchange(set_, 0));
    std::erase_if(retired_, [](const auto& e) {
        if (ImGui::GetFrameCount() < e.first) return false;
        ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet(e.second));
        return true;
    });
}

bool UiImage::render(render::Renderer& r, uint64_t slot, const scene::SceneData& part, const render::Camera& camera, int w, int h,
                     const render::FrameOptions& look) {
    if (backend_ != g_backend) tex_ = {}, set_ = 0, retired_.clear(), backend_ = g_backend; // the old sets went with the old pool
    const render::NativeTexture t = r.renderPreviewUi(slot, part, camera, w, h, look);
    const bool newImage = t.api != tex_.api || t.vkImageView != tex_.vkImageView;
    tex_ = t;
    retire(newImage);
    if (t.api == render::NativeUi::Api::Vulkan && !set_)
        set_ = uint64_t(ImGui_ImplVulkan_AddTexture(VkImageView(t.vkImageView), VkImageLayout(t.vkLayout)));
    if (t.api == render::NativeUi::Api::Vulkan && !set_) tex_ = {}; // no UI descriptor set left
    return !empty();
}

void UiImage::release(render::Renderer& r, uint64_t slot) {
    r.releasePreview(slot);
    if (backend_ != g_backend) return void(tex_ = {});
    tex_ = {};
    retire(true);
}

ImTextureRef UiImage::ref() const {
    if (empty()) return ImTextureRef();
    return ImTextureRef(ImTextureID(tex_.api == render::NativeUi::Api::Vulkan ? set_ : tex_.glTexture));
}

ImVec2 UiImage::size() const { return empty() ? ImVec2(0, 0) : ImVec2(float(tex_.width), float(tex_.height)); }

} // namespace ou::editor
