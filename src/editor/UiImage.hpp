// A renderer preview shown in Dear ImGui: the renderer's own GPU image (Renderer::renderPreviewUi), drawn by the UI
// pass straight from the GPU, without a readback or a texture upload per update. Vulkan: an ImGui descriptor set per
// image, freed a few frames after the image changes; a UI backend restart (renderer swap) drops the image (its sets went
// with the old UI pool) until the next render.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <imgui.h>

#include "render/Renderer.hpp"

namespace ou::editor {

class UiImage {
public:
    UiImage() = default;
    UiImage(const UiImage&) = delete;
    UiImage& operator=(const UiImage&) = delete;
    // Draws `part` into the renderer's preview `slot` and shows that image from now on; false = the renderer made none.
    bool render(render::Renderer& r, uint64_t slot, const scene::SceneData& part, const render::Camera& camera, int w, int h,
                const render::FrameOptions& look);
    // Frees the slot (Renderer::releasePreview) and the image's set.
    void release(render::Renderer& r, uint64_t slot);
    bool empty() const; // nothing rendered on the current UI backend
    ImTextureRef ref() const;
    ImVec2 size() const;
    // EditorApp: the UI backend was (re)created; every image is empty until its next render.
    static void backendStarted();

private:
    void retire(bool all);
    render::NativeTexture tex_;
    uint64_t set_ = 0; // Vulkan ImTextureID (VkDescriptorSet)
    uint64_t backend_ = 0;
    std::vector<std::pair<int, uint64_t>> retired_; // (ImGui frame to free it at, set)
};

} // namespace ou::editor
