// A CPU image shown in Dear ImGui (render::Renderer::renderPreview results): an ImTextureData registered as a user
// texture, so the renderer backend (OpenGL / Vulkan, ImGuiBackendFlags_RendererHasTextures) creates and updates it with
// the font atlas (EditorApp's withQueue upload). Survives renderer swaps (the new backend recreates it).
#pragma once

#include <memory>

#include <imgui.h>

#include "render/Renderer.hpp"

struct ImTextureData;

namespace ou::editor {

class UiImage {
public:
    UiImage() = default;
    UiImage(const UiImage&) = delete;
    UiImage& operator=(const UiImage&) = delete;
    ~UiImage();
    // The image's pixels (RGB8) become the texture's from the next drawn UI frame. A new size replaces the texture.
    void set(const render::Image& img);
    bool empty() const { return !tex_; }
    ImTextureRef ref() const;
    ImVec2 size() const;

private:
    void release();
    std::unique_ptr<ImTextureData> tex_;
};

} // namespace ou::editor
