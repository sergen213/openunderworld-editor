#include "editor/UiImage.hpp"

#include <imgui_internal.h> // ImGui::RegisterUserTexture

namespace ou::editor {

UiImage::~UiImage() { release(); }

void UiImage::release() {
    // Without a context the backend shutdown already destroyed the GPU copy (it destroys every listed texture).
    if (tex_ && ImGui::GetCurrentContext()) ImGui::UnregisterUserTexture(tex_.get());
    tex_.reset();
}

void UiImage::set(const render::Image& img) {
    if (img.width <= 0 || img.height <= 0) return;
    if (tex_ && (tex_->Width != img.width || tex_->Height != img.height)) {
        // shortcut: a resize unregisters the old texture without destroying its GPU copy (a leak per size change);
        // callers keep one size. Upgrade to a destroy request (WantDestroyNextFrame) kept alive until the backend acts.
        release();
    }
    const bool fresh = !tex_;
    if (fresh) {
        tex_ = std::make_unique<ImTextureData>();
        tex_->Create(ImTextureFormat_RGBA32, img.width, img.height);
        tex_->UseColors = true;
    }
    auto* px = static_cast<unsigned char*>(tex_->GetPixels());
    for (size_t i = 0, n = size_t(img.width) * size_t(img.height); i < n; ++i) {
        px[4 * i] = img.rgb[3 * i], px[4 * i + 1] = img.rgb[3 * i + 1], px[4 * i + 2] = img.rgb[3 * i + 2], px[4 * i + 3] = 255;
    }
    if (fresh) {
        tex_->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(tex_.get());
    } else if (tex_->Status == ImTextureStatus_OK) {
        const ImTextureRect all{0, 0, (unsigned short)img.width, (unsigned short)img.height};
        tex_->Updates.push_back(all);
        tex_->UpdateRect = all;
        tex_->SetStatus(ImTextureStatus_WantUpdates);
    } // WantCreate / WantUpdates (whole texture) pending: the upload reads the new pixels
}

ImTextureRef UiImage::ref() const { return tex_ ? tex_->GetTexRef() : ImTextureRef(); }

ImVec2 UiImage::size() const { return tex_ ? ImVec2(float(tex_->Width), float(tex_->Height)) : ImVec2(0, 0); }

} // namespace ou::editor
