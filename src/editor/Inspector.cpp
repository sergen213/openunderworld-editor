// Asset Inspector model and views (Inspector.hpp).
#include "editor/Inspector.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui_impl_vulkan.h>
#include <imgui_internal.h>
#include <vulkan/vulkan.h>

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"
#include "formats/Formats.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {

using edit::Asset;
using edit::AssetKind;

namespace {

ImTextureData* makeTexture(int w, int h) {
    auto* t = IM_NEW(ImTextureData)();
    t->Create(ImTextureFormat_RGBA32, w, h);
    t->UseColors = true;
    ImGui::RegisterUserTexture(t);
    return t;
}

void dropTexture(ImTextureData* t) {
    ImGui::UnregisterUserTexture(t); // its GPU copy went with the backend (EditorApp::shutdown order)
    IM_DELETE(t);
}

void upload(ImTextureData* t, int w, int h) {
    if (t->Status == ImTextureStatus_OK || t->Status == ImTextureStatus_WantUpdates) ImTextureDataQueueUpload(t, 0, 0, w, h);
}

glm::mat4 meshMatrix(const scene::MeshData& m) { return glm::make_mat4(m.transform); }

void boxLines(std::vector<Inspector::Line>& out, const glm::mat4& m, glm::vec3 lo, glm::vec3 hi, ImU32 c) {
    glm::vec3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = glm::vec3(m * glm::vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1));
    for (int i = 0; i < 8; ++i)
        for (const int bit : {1, 2, 4})
            if (!(i & bit)) out.push_back({p[i], p[i | bit], c});
}

// Circle of radius r around `centre` in the plane of the frame's axes a, b.
void circle(std::vector<Inspector::Line>& out, const glm::mat4& m, glm::vec3 centre, int a, int b, float r, ImU32 c, float from = 0,
            float to = 2 * glm::pi<float>(), int n = 24) {
    const auto at = [&](float t) {
        glm::vec3 p = centre;
        p[a] += r * std::cos(t), p[b] += r * std::sin(t);
        return glm::vec3(m * glm::vec4(p, 1));
    };
    for (int i = 0; i < n; ++i) out.push_back({at(from + (to - from) * float(i) / float(n)), at(from + (to - from) * float(i + 1) / float(n)), c});
}

const char* formatName(scene::PixelFormat f) {
    static const char* const names[] = {"RGBA8", "BGRA8", "BC1 (DXT1)", "BC2 (DXT3)", "BC3 (DXT5)"};
    return names[size_t(f)];
}

} // namespace

Inspector::Inspector() : preview_(makeTexture(kPreviewMax, kPreviewMax)), texView_(makeTexture(kTextureMax, kTextureMax)) {}

Inspector::~Inspector() {
    dropTexture(preview_);
    dropTexture(texView_);
}

std::string Inspector::open(EditorContext& ctx, const Asset& a) {
    const auto& c = content(ctx).catalog;
    const cdc::BigfileSet& bf = *ctx.host->bigfile;
    scene::SceneData sc;
    std::optional<physics::ObjectPhysics> ph;
    std::string note;
    try {
        if (a.kind == AssetKind::Object || a.kind == AssetKind::Drm) {
            sc = formats::loadDrmScene(bf, a.id);
            const auto bytes = bf.read(a.id);
            if (!bytes) return "not in the bigfile: " + a.id;
            try {
                ph = physics::loadObjectPhysics(cdc::parseDrm(*bytes));
                if (ph->segments.empty() && ph->prims.empty()) ph.reset(), note = "no object section (model 0) in this DRM";
            } catch (const cdc::FormatError& e) {
                note = std::string("collision not decoded: ") + e.what();
            }
        } else if (a.kind == AssetKind::Mesh) {
            const Asset& drm = c.assets()[a.parent];
            if (drm.source == "hash") return "its DRM has no known name (formats::loadDrmScene reads by path)";
            sc = formats::loadDrmScene(bf, drm.id);
            const std::string tag = "#section " + std::to_string(a.hash) + " ";
            std::erase_if(sc.meshes, [&](const scene::MeshData& m) { return m.origin.find(tag) == std::string::npos; });
            if (sc.meshes.empty()) return "the render resource has no decodable mesh";
            note = "a render resource carries no collision: inspect its object DRM (" + drm.name + ")";
        } else if (a.kind == AssetKind::Texture) {
            const Asset& drmAsset = c.assets()[a.parent];
            const cdc::Bigfile* ar = c.archive(a);
            std::optional<cdc::BigfileRecord> rec;
            if (ar)
                for (const auto& r : ar->find(drmAsset.hash))
                    if (r.sector == drmAsset.sector) rec = r;
            if (!rec) return "its DRM record is missing";
            const cdc::Drm drm = cdc::parseDrm(ar->read(*rec));
            std::string why;
            auto t = formats::decodeTexture(drm.sections.at(a.section), &why);
            if (!t) return "texture not decoded: " + why;
            sc.textures.push_back(std::move(*t));
            note = "a texture has no collision";
        } else {
            return a.kind == AssetKind::Unit ? "a unit is a whole level: open it in the viewport"
                                             : std::string(edit::assetKindName(a.kind)) + " assets are not decoded by the inspector";
        }
    } catch (const std::exception& e) {
        return e.what();
    }
    scene = std::move(sc);
    stats.clear(), issues.clear(), totalIssues = {};
    for (const auto& m : scene.meshes) {
        stats.push_back(edit::meshStats(m));
        issues.push_back(edit::validateGeometry(m));
        totalIssues.add(issues.back());
    }
    physics = std::move(ph), physicsNote = note, warnings = scene.warnings;
    assetId = a.id, assetName = a.name, kind = a.kind;
    view = {};
    frame();
    texture = scene.textures.empty() ? -1 : 0, mip = 0, channels = 0, gpu = false;
    part_ = {}, partMesh_ = -2, rendered_.reset(), pixelsTexture_ = -1;
    tab = a.kind == AssetKind::Texture ? "Texture" : "Preview";
    content(ctx).touch(ctx, a.id);
    return "";
}

void Inspector::frame() {
    glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
    for (size_t i = 0; i < scene.meshes.size(); ++i)
        if (view.mesh < 0 || size_t(view.mesh) == i) {
            const glm::mat4 m = meshMatrix(scene.meshes[i]);
            for (int k = 0; k < 8; ++k) {
                const glm::vec3 p(m * glm::vec4(k & 1 ? stats[i].max.x : stats[i].min.x, k & 2 ? stats[i].max.y : stats[i].min.y,
                                                k & 4 ? stats[i].max.z : stats[i].min.z, 1));
                lo = glm::min(lo, p), hi = glm::max(hi, p);
            }
        }
    if (lo.x > hi.x) lo = hi = glm::vec3(0);
    const float r = std::max(0.5f * glm::length(hi - lo), 1.0f);
    view.target = 0.5f * (lo + hi);
    view.distance = r / std::sin(glm::radians(30.0f)) * 1.1f;
}

render::Camera Inspector::camera() const {
    render::Camera c;
    c.yaw = view.yaw, c.pitch = view.pitch;
    c.position = view.target - c.forward() * view.distance;
    c.nearZ = std::max(view.distance * 0.002f, 0.05f), c.farZ = view.distance * 20;
    return c;
}

std::vector<Inspector::Line> Inspector::overlayLines() const {
    std::vector<Line> out;
    float radius = 1;
    for (size_t i = 0; i < stats.size(); ++i) radius = std::max(radius, 0.5f * glm::length(stats[i].max - stats[i].min));
    const auto shown = [&](size_t i) { return view.mesh < 0 || size_t(view.mesh) == i; };
    size_t tris = 0, verts = 0;
    for (size_t i = 0; i < scene.meshes.size(); ++i)
        if (shown(i)) tris += scene.meshes[i].indices.size() / 3, verts += scene.meshes[i].vertices.size();
    const size_t triStride = std::max<size_t>(1, tris / 60000), vtxStride = std::max<size_t>(1, verts / 6000);
    glm::mat4 skelMatrix(1);
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        if (!shown(i)) continue;
        const auto& m = scene.meshes[i];
        const glm::mat4 M = meshMatrix(m);
        const glm::mat3 N(M);
        if (m.skeleton >= 0) skelMatrix = M;
        const auto P = [&](uint32_t k) { return glm::vec3(M * glm::vec4(glm::make_vec3(m.vertices[k].position), 1)); };
        if (view.bounds) boxLines(out, M, stats[i].min, stats[i].max, IM_COL32(255, 220, 60, 255));
        if (view.wireframe)
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3 * triStride) {
                const uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
                if (std::max({a, b, c}) >= m.vertices.size()) continue;
                const ImU32 col = IM_COL32(230, 230, 230, 110);
                out.push_back({P(a), P(b), col}), out.push_back({P(b), P(c), col}), out.push_back({P(c), P(a), col});
            }
        const float len = 0.012f * radius;
        for (size_t k = 0; (view.normals || view.tangents) && k < m.vertices.size(); k += vtxStride) {
            const auto& v = m.vertices[k];
            if (view.normals) out.push_back({P(uint32_t(k)), P(uint32_t(k)) + len * glm::normalize(N * glm::make_vec3(v.normal) + 1e-9f), IM_COL32(80, 150, 255, 255)});
            if (view.tangents) {
                const glm::vec3 t = N * glm::make_vec3(v.tangent);
                if (glm::length(t) > 1e-6f) out.push_back({P(uint32_t(k)), P(uint32_t(k)) + len * glm::normalize(t), IM_COL32(255, 90, 90, 255)});
            }
        }
    }
    if (view.bones)
        for (const auto& sk : scene.skeletons) {
            const auto pos = edit::bindPositions(sk);
            for (size_t b = 0; b < sk.bones.size(); ++b) {
                const glm::vec3 p(skelMatrix * glm::vec4(pos[b], 1));
                const bool hi = int(b) == view.bone;
                const ImU32 col = hi ? IM_COL32(255, 150, 0, 255) : IM_COL32(90, 255, 120, 255);
                if (sk.bones[b].parent >= 0 && size_t(sk.bones[b].parent) < pos.size())
                    out.push_back({glm::vec3(skelMatrix * glm::vec4(pos[size_t(sk.bones[b].parent)], 1)), p, col});
                const float s = (hi ? 0.04f : 0.01f) * radius;
                for (int a = 0; a < 3; ++a) {
                    glm::vec3 d(0);
                    d[a] = s;
                    out.push_back({p - d, p + d, col});
                }
            }
        }
    if (view.collision && physics) {
        const auto& ph = *physics;
        for (const auto& pr : ph.prims) {
            const glm::mat4 F = (size_t(pr.segment) < ph.segments.size() ? ph.segments[size_t(pr.segment)] : glm::mat4(1)) *
                                glm::translate(glm::mat4(1), pr.pos) * glm::mat4_cast(pr.rot);
            const ImU32 col = (pr.head[1] & 1) ? IM_COL32(0, 230, 255, 255) : IM_COL32(0, 130, 160, 255);
            if (pr.kind == physics::PrimKind::Box) boxLines(out, F, -0.5f * pr.size, 0.5f * pr.size, col);
            else if (pr.kind == physics::PrimKind::Sphere)
                for (const auto [a, b] : {std::pair(0, 1), std::pair(1, 2), std::pair(0, 2)}) circle(out, F, glm::vec3(0), a, b, pr.radius, col);
            else { // capsule along its local Z [I]
                const float h = 0.5f * pr.length, r = pr.radius, pi = glm::pi<float>();
                circle(out, F, {0, 0, h}, 0, 1, r, col), circle(out, F, {0, 0, -h}, 0, 1, r, col);
                for (const int a : {0, 1}) {
                    circle(out, F, {0, 0, h}, 2, a, r, col, 0, pi, 12), circle(out, F, {0, 0, -h}, 2, a, r, col, pi, 2 * pi, 12);
                    for (const float s : {-r, r}) {
                        glm::vec3 p0(0, 0, -h), p1(0, 0, h);
                        p0[a] = p1[a] = s;
                        out.push_back({glm::vec3(F * glm::vec4(p0, 1)), glm::vec3(F * glm::vec4(p1, 1)), col});
                    }
                }
            }
        }
        for (const auto& mk : ph.markers) { // model space
            const float s = 0.03f * radius;
            for (int a = 0; a < 3; ++a) {
                glm::vec3 d(0);
                d[a] = s;
                out.push_back({mk.pos - d, mk.pos + d, IM_COL32(255, 80, 255, 255)});
            }
        }
        if (ph.boxMax != ph.boxMin) boxLines(out, glm::mat4(1), ph.boxMin, ph.boxMax, IM_COL32(255, 80, 255, 160));
    }
    return out;
}

void Inspector::drawPreview(EditorContext& ctx, ImVec2 size) {
    const int side = std::clamp(int(std::min(size.x, size.y)), 64, kPreviewMax);
    const scene::SceneData* part = &scene;
    if (view.mesh >= 0 && size_t(view.mesh) < scene.meshes.size()) {
        if (partMesh_ != view.mesh) { // the one mesh with the scene's textures, materials and skeletons
            part_ = {};
            part_.meshes = {scene.meshes[size_t(view.mesh)]};
            part_.textures = scene.textures, part_.materials = scene.materials, part_.skeletons = scene.skeletons;
            partMesh_ = view.mesh;
        }
        part = &part_;
    }
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##preview", ImVec2(float(side), float(side)), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const ImGuiIO& io = ImGui::GetIO();
    const bool active = ImGui::IsItemActive();
    if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        view.yaw -= io.MouseDelta.x * 0.01f, view.pitch = std::clamp(view.pitch - io.MouseDelta.y * 0.01f, -1.55f, 1.55f);
    if (active && (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))) {
        const render::Camera c = camera();
        const glm::vec3 up = glm::cross(c.right(), c.forward());
        view.target += (-io.MouseDelta.x * c.right() + io.MouseDelta.y * up) * view.distance * 0.002f;
    }
    if (ImGui::IsItemHovered() && io.MouseWheel != 0) view.distance *= std::pow(0.9f, io.MouseWheel);
    const Rendered want{view.yaw, view.pitch, view.distance, view.target, view.albedo, view.mesh, side};
    const double now = ImGui::GetTime();
    if ((!rendered_ || *rendered_ != want) && (!active || now - lastRender_ > 0.05) && !part->meshes.empty()) {
        render::FrameOptions look;
        if (view.albedo) look.debugView = render::DebugView::Albedo;
        // kept on the GPU between orbits (Renderer::renderPreviewKept; another asset's layout replaces it)
        const render::Image img = ctx.host->renderer->renderPreviewKept(0x15EC7, *part, camera(), side, side, look);
        rendered_ = want, lastRender_ = now, ++previews;
        if (img.width == side && img.height == side) {
            previewLit = 0;
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x) {
                    const uint8_t* s = &img.rgb[(size_t(y) * size_t(side) + size_t(x)) * 3];
                    uint8_t* d = static_cast<uint8_t*>(preview_->GetPixelsAt(x, y));
                    d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = 255;
                    previewLit += std::memcmp(s, img.rgb.data(), 3) != 0;
                }
            upload(preview_, side, side);
            previewSize_ = side;
        } else {
            previewSize_ = 0;
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + float(side), p0.y + float(side));
    if (previewSize_) {
        const float u = float(previewSize_) / kPreviewMax;
        dl->AddImage(preview_->GetTexRef(), p0, p1, ImVec2(0, 0), ImVec2(u, u));
    } else {
        dl->AddRectFilled(p0, p1, IM_COL32(30, 30, 30, 255));
        dl->AddText(ImVec2(p0.x + 8, p0.y + 8), IM_COL32(200, 200, 200, 255),
                    part->meshes.empty() ? "nothing to draw" : "the renderer made no preview (Renderer::renderPreview unsupported)");
    }
    const render::Camera c = camera();
    const glm::mat4 vp = c.projection(1.0f) * c.view();
    lastOverlayLines = 0;
    dl->PushClipRect(p0, p1, true);
    for (const auto& l : overlayLines()) {
        const glm::vec4 a = vp * glm::vec4(l.a, 1), b = vp * glm::vec4(l.b, 1);
        if (a.w <= c.nearZ || b.w <= c.nearZ) continue; // behind the camera (no clipping: dropped)
        const auto px = [&](const glm::vec4& q) {
            return ImVec2(p0.x + (q.x / q.w * 0.5f + 0.5f) * float(side), p0.y + (0.5f - q.y / q.w * 0.5f) * float(side));
        };
        dl->AddLine(px(a), px(b), l.color);
        ++lastOverlayLines;
    }
    dl->PopClipRect();
}

// ---- texture viewer ---------------------------------------------------------------------------------------------------

const std::vector<uint8_t>& Inspector::texturePixels(uint32_t& w, uint32_t& h) {
    if (texture < 0 || size_t(texture) >= scene.textures.size()) {
        pixels_.clear(), w = h = 0;
        return pixels_;
    }
    const auto& t = scene.textures[size_t(texture)];
    mip = std::clamp(mip, 0, int(t.mips.size()) - 1);
    if (pixelsTexture_ != texture || pixelsMip_ != mip) {
        const auto& m = t.mips[size_t(mip)];
        const auto bytes = t.cube ? std::span<const uint8_t>(m.data).first(m.data.size() / 6) : std::span<const uint8_t>(m.data);
        pixels_ = formats::toRgba8(t.format, m.width, m.height, bytes);
        pixelsW_ = m.width, pixelsH_ = m.height, pixelsTexture_ = texture, pixelsMip_ = mip, uploadedChannels_ = -1;
    }
    w = pixelsW_, h = pixelsH_;
    return pixels_;
}

void Inspector::uploadTexture() {
    uint32_t w, h;
    const auto& px = texturePixels(w, h);
    if (px.empty() || w > uint32_t(kTextureMax) || h > uint32_t(kTextureMax) || uploadedChannels_ == channels) return;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* s = &px[(size_t(y) * w + x) * 4];
            uint8_t* d = static_cast<uint8_t*>(texView_->GetPixelsAt(int(x), int(y)));
            if (channels >= 1 && channels <= 4) d[0] = d[1] = d[2] = s[channels - 1], d[3] = 255;
            else d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = channels == 5 ? 255 : s[3];
        }
    upload(texView_, int(w), int(h));
    uploadedChannels_ = channels;
}

std::optional<Inspector::TextureView> Inspector::cpuTexture() {
    uploadTexture();
    if (uploadedChannels_ < 0) return std::nullopt;
    return TextureView{texView_->GetTexRef(), ImVec2(float(pixelsW_) / kTextureMax, float(pixelsH_) / kTextureMax)};
}

std::string Inspector::gpuUnavailable(EditorContext& ctx) const {
    if (texture < 0 || size_t(texture) >= scene.textures.size()) return "no texture selected";
    if (scene.textures[size_t(texture)].cube) return "cube maps are not handed to the UI (Renderer::uiTexture)";
    if (ctx.host->renderer->nativeUi().api == render::NativeUi::Api::None) return "the renderer has no native UI";
    if (ctx.host->renderer->uiTexture(scene.textures[size_t(texture)].id).api == render::NativeUi::Api::None)
        return "texture " + std::to_string(scene.textures[size_t(texture)].id) + " is not in the current scene upload (open a level that uses it)";
    return "";
}

void Inspector::forget() {
    for (auto& s : gpuSets_)
        if (s.retireIn < 0) s.retireIn = 4;
}

std::optional<ImTextureRef> Inspector::gpuTexture(EditorContext& ctx) {
    render::Renderer& r = *ctx.host->renderer;
    if (gpuRenderer_ != &r) gpuSets_.clear(), gpuRenderer_ = &r; // the old sets went with the old backend's pool
    for (auto& s : gpuSets_) // retire sets a few frames after their last use (frames in flight may still read them)
        if (s.retireIn > 0 && --s.retireIn == 0) ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet(s.set));
    std::erase_if(gpuSets_, [](const GpuSet& s) { return s.retireIn == 0; });
    if (!gpuUnavailable(ctx).empty()) return std::nullopt;
    const uint32_t id = scene.textures[size_t(texture)].id;
    const render::NativeTexture nt = r.uiTexture(id);
    if (nt.api == render::NativeUi::Api::OpenGL) return ImTextureRef(ImTextureID(nt.glTexture));
    for (auto& s : gpuSets_)
        if (s.retireIn < 0 && s.texture == id && s.sceneVersion == ctx.host->sceneVersion) return ImTextureRef(ImTextureID(s.set));
    forget();
    const VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(VkImageView(nt.vkImageView), VkImageLayout(nt.vkLayout));
    gpuSets_.push_back({id, ctx.host->sceneVersion, uint64_t(set), -1});
    return ImTextureRef(ImTextureID(set));
}

void Inspector::drawTexture(EditorContext& ctx) {
    if (scene.textures.empty()) return ImGui::TextDisabled("This asset has no textures.");
    texture = std::clamp(texture, 0, int(scene.textures.size()) - 1);
    const auto label = [&](size_t i) {
        const auto& t = scene.textures[i];
        return std::to_string(t.id) + " (" + std::to_string(t.mips.empty() ? 0 : t.mips[0].width) + " x " +
               std::to_string(t.mips.empty() ? 0 : t.mips[0].height) + ", " + formatName(t.format) + (t.cube ? ", cube" : "") + ")";
    };
    ImGui::SetNextItemWidth(320);
    if (ImGui::BeginCombo("Texture", label(size_t(texture)).c_str())) {
        for (size_t i = 0; i < scene.textures.size(); ++i)
            if (ImGui::Selectable(label(i).c_str(), int(i) == texture)) texture = int(i), mip = 0;
        ImGui::EndCombo();
    }
    const auto& t = scene.textures[size_t(texture)];
    if (t.mips.empty()) return ImGui::TextDisabled("No mip levels decoded.");
    // the mips that fit the viewer's texture (larger ones are listed, not shown)
    int firstFit = 0;
    while (firstFit + 1 < int(t.mips.size()) && std::max(t.mips[size_t(firstFit)].width, t.mips[size_t(firstFit)].height) > uint32_t(kTextureMax)) ++firstFit;
    ImGui::SetNextItemWidth(200);
    ImGui::SliderInt("Mip", &mip, 0, int(t.mips.size()) - 1);
    mip = std::clamp(mip, firstFit, int(t.mips.size()) - 1);
    ImGui::SameLine();
    ImGui::Text("%u x %u", t.mips[size_t(mip)].width, t.mips[size_t(mip)].height);
    const std::string why = gpuUnavailable(ctx);
    static const char* const ch[] = {"RGBA", "R", "G", "B", "A", "RGB"};
    for (int i = 0; i < 6; ++i) {
        ImGui::SameLine();
        const bool off = gpu && i == 4;
        ImGui::BeginDisabled(off);
        if (ImGui::RadioButton(ch[i], channels == i)) channels = i;
        ImGui::EndDisabled();
        if (off) ImGui::SetItemTooltip("the renderer's texture is shown through a colour tint: alpha alone cannot be isolated");
    }
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Zoom", &zoom, 0.0625f, 16, "%.3gx", ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine();
    if (ImGui::SmallButton("1:1")) zoom = 1;
    ImGui::SameLine();
    ImGui::BeginDisabled(!why.empty());
    ImGui::Checkbox("Renderer's upload (uiTexture)", &gpu);
    ImGui::EndDisabled();
    if (!why.empty()) gpu = false, ImGui::SetItemTooltip("%s", why.c_str());
    else ImGui::SetItemTooltip("the texture as the renderer uploaded it for the current scene (every mip, sampled by the GPU)");
    if (ImGui::BeginTable("##tex", 2, ImGuiTableFlags_SizingStretchProp)) {
        textRow("Section id", "%u", t.id);
        textRow("Format", "%s%s", formatName(t.format), t.cube ? " cube map (face +X shown)" : "");
        textRow("Size", "%u x %u, %zu mip(s)", t.mips[0].width, t.mips[0].height, t.mips.size());
        if (!t.origin.empty()) textRow("Origin", "%s", t.origin.c_str());
        ImGui::EndTable();
    }
    ImGui::BeginChild("##texview", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    uint32_t w = 0, h = 0;
    const auto& px = texturePixels(w, h);
    const ImVec2 shown(float(w) * zoom, float(h) * zoom);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (channels == 0) // checker under the alpha
        for (float y = 0; y < shown.y; y += 16)
            for (float x = 0; x < shown.x; x += 16)
                dl->AddRectFilled(ImVec2(p0.x + x, p0.y + y), ImVec2(p0.x + std::min(x + 16, shown.x), p0.y + std::min(y + 16, shown.y)),
                                  (int(x / 16) + int(y / 16)) & 1 ? IM_COL32(90, 90, 90, 255) : IM_COL32(60, 60, 60, 255));
    if (gpu) {
        if (const auto ref = gpuTexture(ctx)) {
            static const ImVec4 tint[] = {{1, 1, 1, 1}, {1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}};
            ImGui::ImageWithBg(*ref, shown, ImVec2(0, 0), ImVec2(1, 1), ImVec4(0, 0, 0, 0), tint[channels]);
        }
    } else if (const auto v = cpuTexture()) {
        ImGui::Image(v->ref, shown, ImVec2(0, 0), v->uv1);
        if (ImGui::IsItemHovered() && !px.empty()) { // texel readout (decoded values, before channel isolation)
            const ImVec2 m = ImGui::GetMousePos();
            const uint32_t x = std::min(w - 1, uint32_t((m.x - p0.x) / zoom)), y = std::min(h - 1, uint32_t((m.y - p0.y) / zoom));
            const uint8_t* s = &px[(size_t(y) * w + x) * 4];
            ImGui::SetTooltip("texel %u, %u: R %u G %u B %u A %u", x, y, s[0], s[1], s[2], s[3]);
        }
    }
    ImGui::EndChild();
}

} // namespace ou::editor
