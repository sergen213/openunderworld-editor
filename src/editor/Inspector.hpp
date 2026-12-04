// The Asset Inspector's model (docs/content.md "Asset Inspector"): one asset decoded the way the engine decodes it
// (formats::loadDrmScene, formats::decodeTexture, physics::loadObjectPhysics), its mesh statistics and validation
// (edit/MeshInspection.hpp), and the views' state: an orbit preview drawn by Renderer::renderPreview with line overlays
// projected by the same camera, and a texture viewer (CPU-decoded mips with channel isolation, or the renderer's own
// uploaded texture through Renderer::uiTexture when the current scene has it).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

#include "edit/AssetCatalog.hpp"
#include "edit/MeshInspection.hpp"
#include "physics/Physics.hpp"
#include "render/Camera.hpp"
#include "scene/Assets.hpp"
#include "editor/UiImage.hpp"

namespace ou::render {
class Renderer;
}

namespace ou::editor {

struct EditorContext;

class Inspector {
public:
    static constexpr int kPreviewMax = 768, kTextureMax = 2048;
    static constexpr uint64_t kPreviewSlot = 0x15EC7; // Renderer::renderPreviewUi slot of the preview
    Inspector();
    ~Inspector(); // the Dear ImGui context must still exist
    Inspector(const Inspector&) = delete;
    Inspector& operator=(const Inspector&) = delete;

    // Decodes `a` (objects, other named DRMs, meshes, textures). "" = loaded; else why not (the old asset stays).
    std::string open(EditorContext& ctx, const edit::Asset& a);
    bool loaded() const { return !assetId.empty(); }

    // ---- what was decoded ----
    std::string assetId, assetName;
    edit::AssetKind kind = edit::AssetKind::Object;
    scene::SceneData scene; // meshes, textures (a texture asset: its one texture), skeletons
    std::vector<edit::MeshStats> stats;            // per scene mesh
    std::vector<edit::GeometryIssues> issues;      // per scene mesh
    edit::GeometryIssues totalIssues;
    std::optional<physics::ObjectPhysics> physics; // the object's model 0
    std::string physicsNote;                       // why there is none
    std::vector<std::string> warnings;             // the decoder's

    // ---- the views ----
    std::string tab; // requested tab (the panel selects it once): Preview, Meshes, Vertices, UVs, Skeleton, Collision, Validation, Texture
    struct View {
        float yaw = glm::radians(60.0f), pitch = glm::radians(-20.0f), distance = 1;
        glm::vec3 target{0};
        bool albedo = false; // unlit (DebugView::Albedo)
        bool wireframe = false, normals = false, tangents = false, bones = false, collision = false, bounds = false;
        int mesh = -1; // -1 every mesh, else that scene mesh alone
        int bone = -1; // highlighted bone
    } view;
    void frame(); // the camera frames the shown meshes
    render::Camera camera() const;
    // The preview's image (rendered again when the view changed), drawn at `size` with the overlays; mouse: LMB orbit,
    // RMB / MMB pan, wheel zoom.
    void drawPreview(EditorContext& ctx, ImVec2 size);
    // The overlay lines (world = mesh space with MeshData::transform), as the preview draws them.
    struct Line {
        glm::vec3 a, b;
        ImU32 color;
    };
    std::vector<Line> overlayLines() const;
    size_t previewLit(EditorContext& ctx) const; // pixels of the preview unlike its corner pixel (tests; reads it back)
    size_t lastOverlayLines = 0;
    uint64_t previews = 0;     // renderPreview calls
    size_t uvTriangles = 0;    // triangles the UVs tab drew last

    // texture viewer
    int texture = -1;   // scene.textures index
    int mip = 0;
    int channels = 0;   // 0 RGBA, 1 R, 2 G, 3 B, 4 A, 5 RGB (opaque)
    float zoom = 1;
    bool gpu = false;   // the renderer's upload (Renderer::uiTexture) instead of the CPU decode
    void drawTexture(EditorContext& ctx);
    // The selected mip decoded to RGBA8 (cached); empty: nothing selected.
    const std::vector<uint8_t>& texturePixels(uint32_t& w, uint32_t& h);
    // Why the renderer's texture cannot be shown ("" = it can).
    std::string gpuUnavailable(EditorContext& ctx) const;
    // The CPU texture view image (Dear ImGui texture, top-left `w` x `h` of it in use), for the UV layout underlay.
    struct TextureView {
        ImTextureRef ref;
        ImVec2 uv1;
    };
    std::optional<TextureView> cpuTexture(); // the selected texture's mip as last uploaded

    void forget(); // drops renderer-made UI textures (renderer swap; scene re-upload)

private:
    void uploadTexture(); // the selected mip, channels applied, into texView_
    std::optional<ImTextureRef> gpuTexture(EditorContext& ctx);

    scene::SceneData part_; // what the preview draws (the shown meshes)
    int partMesh_ = -2;
    UiImage preview_;
    ImTextureData* texView_ = nullptr;
    struct Rendered {
        float yaw, pitch, distance;
        glm::vec3 target;
        bool albedo;
        int mesh, size;
        bool operator==(const Rendered&) const = default;
    };
    std::optional<Rendered> rendered_;
    double lastRender_ = 0;
    std::vector<uint8_t> pixels_; // decoded mip
    int pixelsTexture_ = -1, pixelsMip_ = -1, uploadedChannels_ = -1;
    uint32_t pixelsW_ = 0, pixelsH_ = 0;
    // Renderer::uiTexture handles made for Dear ImGui (Vulkan descriptor sets), freed a few frames after their last use
    struct GpuSet {
        uint32_t texture = 0;
        uint64_t sceneVersion = 0, set = 0; // ImTextureID
        int retireIn = -1;                  // frames until freed (-1 = live)
    };
    std::vector<GpuSet> gpuSets_;
    const render::Renderer* gpuRenderer_ = nullptr;
};

} // namespace ou::editor
