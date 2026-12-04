// Asset Inspector (docs/content.md): the decoded asset of Content Browser > Inspect. Tabs: Preview (renderPreview orbit
// view with wireframe / normals / tangents / bones / collision / bounds overlays), Meshes (statistics per mesh and
// submesh), Vertices (attribute ranges and values), UVs (layout over the texture), Skeleton (bone tree, bind pose),
// Collision (physics::loadObjectPhysics primitives and markers), Validation, Texture.
#include <algorithm>
#include <cmath>
#include <functional>

#include <imgui.h>

#include "edit/MeshInspection.hpp"
#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

class AssetInspectorPanel final : public Panel {
public:
    AssetInspectorPanel() : Panel("Asset Inspector", Slot::Floating) {}

    void draw(EditorContext& ctx) override {
        ContentServices& cs = content(ctx);
        Inspector& in = cs.inspector;
        if (cs.inspectorFocus) ImGui::SetNextWindowFocus(), cs.inspectorFocus = false;
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2(std::min(1100.0f, vp->WorkSize.x * 0.9f), std::min(760.0f, vp->WorkSize.y * 0.9f)), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (!in.loaded()) {
            ImGui::TextDisabled("Content Browser > Inspect (or double-click) an object, DRM, mesh or texture.");
            return ImGui::End();
        }
        ImGui::Text("%s", in.assetId.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s | %zu mesh(es), %zu texture(s), %zu skeleton(s)", edit::assetKindName(in.kind), in.scene.meshes.size(),
                            in.scene.textures.size(), in.scene.skeletons.size());
        if (ImGui::BeginTabBar("##inspector")) {
            const auto tab = [&](const char* name) {
                const bool pick = in.tab == name;
                if (pick) in.tab.clear();
                return ImGui::BeginTabItem(name, nullptr, pick ? ImGuiTabItemFlags_SetSelected : 0);
            };
            if (!in.scene.meshes.empty()) {
                if (tab("Preview")) preview(ctx, in), ImGui::EndTabItem();
                if (tab("Meshes")) meshes(in), ImGui::EndTabItem();
                if (tab("Vertices")) vertices(in), ImGui::EndTabItem();
                if (tab("UVs")) uvs(in), ImGui::EndTabItem();
                if (tab("Skeleton")) skeleton(in), ImGui::EndTabItem();
                if (tab("Collision")) collision(in), ImGui::EndTabItem();
                if (tab("Validation")) validation(in), ImGui::EndTabItem();
            }
            if (tab("Texture")) in.drawTexture(ctx), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    static void meshCombo(Inspector& in, bool all = true) {
        const auto name = [&](int i) { return i < 0 ? std::string("every mesh") : "mesh " + std::to_string(i) + " (" + in.scene.meshes[size_t(i)].origin + ")"; };
        if (!all && in.view.mesh < 0) in.view.mesh = 0;
        ImGui::SetNextItemWidth(360);
        if (ImGui::BeginCombo("Mesh", name(in.view.mesh).c_str())) {
            for (int i = all ? -1 : 0; i < int(in.scene.meshes.size()); ++i)
                if (ImGui::Selectable(name(i).c_str(), in.view.mesh == i)) in.view.mesh = i;
            ImGui::EndCombo();
        }
    }

    void preview(EditorContext& ctx, Inspector& in) {
        const int before = in.view.mesh;
        meshCombo(in);
        if (in.view.mesh != before) in.frame();
        ImGui::SameLine();
        if (ImGui::Button("Frame")) in.frame();
        ImGui::Checkbox("Unlit (albedo)", &in.view.albedo), ImGui::SameLine();
        ImGui::Checkbox("Wireframe", &in.view.wireframe), ImGui::SameLine();
        ImGui::Checkbox("Normals", &in.view.normals), ImGui::SameLine();
        ImGui::Checkbox("Tangents", &in.view.tangents), ImGui::SameLine();
        ImGui::BeginDisabled(in.scene.skeletons.empty());
        ImGui::Checkbox("Bones", &in.view.bones);
        ImGui::EndDisabled();
        if (in.scene.skeletons.empty()) ImGui::SetItemTooltip("no skeleton in this asset");
        ImGui::SameLine();
        ImGui::BeginDisabled(!in.physics);
        ImGui::Checkbox("Collision", &in.view.collision);
        ImGui::EndDisabled();
        if (!in.physics) ImGui::SetItemTooltip("%s", in.physicsNote.c_str());
        ImGui::SameLine();
        ImGui::Checkbox("Bounds", &in.view.bounds);
        ImGui::TextDisabled("LMB orbit | RMB / MMB pan | wheel zoom. Overlay lines are not depth tested (wireframe / normals thinned on large meshes).");
        in.drawPreview(ctx, ImGui::GetContentRegionAvail());
    }

    static void meshes(Inspector& in) {
        if (!ImGui::BeginTable("##meshes", 9, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
            return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"Mesh", "Vertices", "Triangles", "Submeshes", "Bounds (mesh space)", "LOD range", "Skin", "Origin", ""}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < in.scene.meshes.size(); ++i) {
            const auto& m = in.scene.meshes[i];
            const auto& s = in.stats[i];
            ImGui::PushID(int(i));
            ImGui::TableNextRow(), ImGui::TableNextColumn();
            const bool open = ImGui::TreeNodeEx("##m", ImGuiTreeNodeFlags_SpanAllColumns, "%zu", i);
            ImGui::TableNextColumn(), ImGui::Text("%zu", s.vertices);
            ImGui::TableNextColumn(), ImGui::Text("%zu", s.triangles);
            ImGui::TableNextColumn(), ImGui::Text("%zu", s.submeshes);
            ImGui::TableNextColumn(), ImGui::Text("(%.1f %.1f %.1f) - (%.1f %.1f %.1f)", s.min.x, s.min.y, s.min.z, s.max.x, s.max.y, s.max.z);
            ImGui::TableNextColumn();
            if (s.lodFar >= std::numeric_limits<float>::max()) ImGui::Text("%.0f .. any", s.lodNear);
            else ImGui::Text("%.0f .. %.0f", s.lodNear, s.lodFar);
            ImGui::TableNextColumn();
            if (s.skinned) ImGui::Text("skeleton %d, %zu bones", s.skeleton, s.influencedBones);
            else ImGui::TextDisabled("rigid");
            ImGui::TableNextColumn(), ImGui::TextDisabled("%s", m.origin.c_str());
            ImGui::TableNextColumn();
            if (open) {
                for (size_t k = 0; k < m.submeshes.size(); ++k) {
                    const auto& sm = m.submeshes[k];
                    static const char* const blends[] = {"opaque", "alpha", "additive", "average"};
                    ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::TextDisabled("  submesh %zu", k);
                    ImGui::TableNextColumn(), ImGui::TextDisabled("first index %u", sm.firstIndex);
                    ImGui::TableNextColumn(), ImGui::Text("%u", sm.indexCount / 3);
                    ImGui::TableNextColumn(), ImGui::Text("material %u", sm.materialId);
                    ImGui::TableNextColumn(), ImGui::Text("texture %u%s", sm.textureId, sm.textureId ? "" : " (none)");
                    ImGui::TableNextColumn(), ImGui::Text("%s%s%s", blends[size_t(sm.blend)], sm.doubleSided ? ", two-sided" : "",
                                                           sm.alphaRef ? ", alpha test" : "");
                    ImGui::TableNextColumn(), ImGui::Text("draw group %u", sm.drawGroup);
                    ImGui::TableNextColumn(), ImGui::TextDisabled("%s", sm.castsShadow ? "casts shadow" : "no shadow");
                    ImGui::TableNextColumn();
                    if (sm.textureId) {
                        const auto it = std::ranges::find(in.scene.textures, sm.textureId, &scene::TextureData::id);
                        ImGui::BeginDisabled(it == in.scene.textures.end());
                        if (ImGui::SmallButton(("View##t" + std::to_string(k)).c_str()))
                            in.texture = int(it - in.scene.textures.begin()), in.mip = 0, in.tab = "Texture";
                        ImGui::SetItemTooltip("%s", it == in.scene.textures.end() ? "This asset does not carry that texture." : "Shows the texture in the Texture tab.");
                        ImGui::EndDisabled();
                    }
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    static void vertices(Inspector& in) {
        meshCombo(in, false);
        const auto& m = in.scene.meshes[size_t(in.view.mesh)];
        if (ImGui::BeginTable("##ranges", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (const char* c : {"Attribute", "Min", "Max", ""}) ImGui::TableSetupColumn(c);
            ImGui::TableHeadersRow();
            for (const auto& r : edit::attributeRanges(m)) {
                ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::TextUnformatted(r.name);
                for (const glm::vec4* v : {&r.min, &r.max}) {
                    ImGui::TableNextColumn();
                    if (r.components == 2) ImGui::Text("%.4f %.4f", v->x, v->y);
                    else if (r.components == 3) ImGui::Text("%.4f %.4f %.4f", v->x, v->y, v->z);
                    else ImGui::Text("%.3f %.3f %.3f %.3f", v->x, v->y, v->z, v->w);
                }
                ImGui::TableNextColumn(), ImGui::TextDisabled("%s", r.present ? "" : "absent (all zero)");
            }
            ImGui::EndTable();
        }
        ImGui::Separator();
        const bool skin = !m.skin.empty();
        if (!ImGui::BeginTable("##verts", skin ? 7 : 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"#", "Position", "Normal", "Tangent", "UV", "Colour"}) ImGui::TableSetupColumn(c);
        if (skin) ImGui::TableSetupColumn("Skin (bone:weight)");
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(int(m.vertices.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const auto& v = m.vertices[size_t(i)];
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::Text("%d", i);
                ImGui::TableNextColumn(), ImGui::Text("%.3f %.3f %.3f", v.position[0], v.position[1], v.position[2]);
                ImGui::TableNextColumn(), ImGui::Text("%.3f %.3f %.3f", v.normal[0], v.normal[1], v.normal[2]);
                ImGui::TableNextColumn(), ImGui::Text("%.3f %.3f %.3f", v.tangent[0], v.tangent[1], v.tangent[2]);
                ImGui::TableNextColumn(), ImGui::Text("%.4f %.4f", v.uv[0], v.uv[1]);
                ImGui::TableNextColumn(), ImGui::Text("%08x", v.color);
                if (skin) {
                    const auto& w = m.skin[size_t(i)];
                    ImGui::TableNextColumn(), ImGui::Text("%u:%u %u:%u %u:%u %u:%u", w.bone[0], w.weight[0], w.bone[1], w.weight[1], w.bone[2],
                                                          w.weight[2], w.bone[3], w.weight[3]);
                }
            }
        ImGui::EndTable();
    }

    void uvs(Inspector& in) {
        meshCombo(in, false);
        const auto& m = in.scene.meshes[size_t(in.view.mesh)];
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160);
        const std::string sub = submesh_ < 0 ? "every submesh" : "submesh " + std::to_string(submesh_);
        if (ImGui::BeginCombo("##sub", sub.c_str())) {
            for (int k = -1; k < int(m.submeshes.size()); ++k)
                if (ImGui::Selectable(k < 0 ? "every submesh" : ("submesh " + std::to_string(k)).c_str(), submesh_ == k)) submesh_ = k;
            ImGui::EndCombo();
        }
        submesh_ = std::min(submesh_, int(m.submeshes.size()) - 1);
        ImGui::SameLine(), ImGui::Checkbox("Light-map UVs (uv1)", &uv1_);
        ImGui::SameLine();
        // the texture underneath: the submesh's, viewed in the Texture tab's CPU view
        const uint32_t texId = submesh_ >= 0 ? m.submeshes[size_t(submesh_)].textureId : 0;
        const auto it = std::ranges::find(in.scene.textures, texId, &scene::TextureData::id);
        ImGui::BeginDisabled(!texId || it == in.scene.textures.end());
        ImGui::Checkbox("Texture underneath", &underlay_);
        ImGui::EndDisabled();
        if (!texId || it == in.scene.textures.end()) ImGui::SetItemTooltip("pick a submesh whose texture this asset carries");
        ImGui::SameLine(), ImGui::Checkbox("Fit range", &fit_);
        ImGui::SetItemTooltip("show the whole UV range (whole tiles) instead of the 0..1 square");
        uint32_t first = 0, count = uint32_t(m.indices.size());
        if (submesh_ >= 0) first = m.submeshes[size_t(submesh_)].firstIndex, count = m.submeshes[size_t(submesh_)].indexCount;
        const uint32_t end = uint32_t(std::min<uint64_t>(m.indices.size(), uint64_t(first) + count));
        const auto uvOf = [&](uint32_t k) { return uv1_ ? m.vertices[k].uv1 : m.vertices[k].uv; };
        float lo[2] = {0, 0}, hi[2] = {1, 1};
        size_t outside = 0;
        for (uint32_t t = first; t < end; ++t)
            if (m.indices[t] < m.vertices.size()) {
                const float* u = uvOf(m.indices[t]);
                outside += u[0] < 0 || u[0] > 1 || u[1] < 0 || u[1] > 1;
                if (fit_ && std::isfinite(u[0]) && std::isfinite(u[1]))
                    for (int a = 0; a < 2; ++a) lo[a] = std::min(lo[a], std::floor(u[a])), hi[a] = std::max(hi[a], std::ceil(u[a]));
            }
        const float span = std::max(hi[0] - lo[0], hi[1] - lo[1]);
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float side = std::max(64.0f, std::min(avail.x, avail.y - ImGui::GetTextLineHeightWithSpacing()) - 4);
        const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + side, p0.y + side);
        ImGui::InvisibleButton("##uv", ImVec2(side, side));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, IM_COL32(25, 25, 28, 255));
        const auto at = [&](float u, float v) { // v down, as D3D samples it
            return ImVec2(p0.x + (u - lo[0]) / span * side, p0.y + (v - lo[1]) / span * side);
        };
        if (underlay_ && texId && it != in.scene.textures.end()) {
            in.texture = int(it - in.scene.textures.begin()), in.mip = 0, in.channels = 5;
            if (const auto v = in.cpuTexture())
                for (float u = lo[0]; u < lo[0] + span; ++u)
                    for (float w = lo[1]; w < lo[1] + span; ++w) dl->AddImage(v->ref, at(u, w), at(u + 1, w + 1), ImVec2(0, 0), v->uv1);
        }
        for (float g = 0.25f; g < span; g += span > 4 ? 1.0f : 0.25f) { // quarter grid, whole tiles when zoomed out
            dl->AddLine(at(lo[0] + g, lo[1]), at(lo[0] + g, lo[1] + span), IM_COL32(70, 70, 80, 255));
            dl->AddLine(at(lo[0], lo[1] + g), at(lo[0] + span, lo[1] + g), IM_COL32(70, 70, 80, 255));
        }
        dl->AddRect(at(0, 0), at(1, 1), IM_COL32(200, 200, 120, 255)); // the 0..1 tile
        dl->PushClipRect(p0, p1, true);
        const uint32_t stride = std::max(1u, (end - first) / 3 / 40000) * 3;
        size_t drawn = 0;
        for (uint32_t t = first; t + 2 < end; t += stride) {
            const uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
            if (std::max({a, b, c}) >= m.vertices.size()) continue;
            const float *ua = uvOf(a), *ub = uvOf(b), *uc = uvOf(c);
            dl->AddTriangle(at(ua[0], ua[1]), at(ub[0], ub[1]), at(uc[0], uc[1]), IM_COL32(120, 220, 255, 150));
            ++drawn;
        }
        dl->PopClipRect();
        ImGui::TextDisabled("%zu triangle(s) drawn%s; %zu corner(s) outside 0..1 (tiling); view U %.0f..%.0f, V %.0f..%.0f", drawn,
                            stride > 3 ? " (thinned)" : "", outside, lo[0], lo[0] + span, lo[1], lo[1] + span);
        in.uvTriangles = drawn;
    }

    void skeleton(Inspector& in) {
        if (in.scene.skeletons.empty()) return ImGui::TextDisabled("No skeleton: the meshes are rigid.");
        skel_ = std::clamp(skel_, 0, int(in.scene.skeletons.size()) - 1);
        ImGui::SetNextItemWidth(200);
        ImGui::SliderInt("Skeleton", &skel_, 0, int(in.scene.skeletons.size()) - 1);
        const auto& s = in.scene.skeletons[size_t(skel_)];
        ImGui::SameLine();
        ImGui::TextDisabled("%zu bones, deforms render model %u, %zu mirror swap(s); %s", s.bones.size(), s.renderModelId, s.mirrorSwaps.size(),
                            s.origin.c_str());
        ImGui::TextDisabled("Bind pose: no rotations, a bone's bind position is the sum of the pivots up its chain. Click a bone to highlight it in the Preview (Bones).");
        const auto pos = edit::bindPositions(s);
        const auto tree = edit::boneTree(s);
        if (!ImGui::BeginTable("##bones", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"Bone", "Pivot (from parent)", "Bind position (model)"}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        const std::function<void(uint32_t)> row = [&](uint32_t b) {
            ImGui::TableNextRow(), ImGui::TableNextColumn();
            ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow;
            if (tree.children[b].empty()) f |= ImGuiTreeNodeFlags_Leaf;
            if (in.view.bone == int(b)) f |= ImGuiTreeNodeFlags_Selected;
            const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(uintptr_t(b) + 1), f, "bone %u", b);
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) in.view.bone = int(b), in.view.bones = true;
            ImGui::TableNextColumn(), ImGui::Text("%.2f %.2f %.2f", s.bones[b].pivot[0], s.bones[b].pivot[1], s.bones[b].pivot[2]);
            ImGui::TableNextColumn(), ImGui::Text("%.2f %.2f %.2f", pos[b].x, pos[b].y, pos[b].z);
            if (!open) return;
            for (const uint32_t c : tree.children[b]) row(c);
            ImGui::TreePop();
        };
        for (const uint32_t r : tree.roots) row(r);
        ImGui::EndTable();
    }

    static void collision(Inspector& in) {
        if (!in.physics) return ImGui::TextDisabled("%s", in.physicsNote.c_str());
        const auto& ph = *in.physics;
        ImGui::TextDisabled("physics::loadObjectPhysics of model 0: %zu segment(s), %zu primitive(s), %zu marker(s), %zu HInfo marker(s), %zu "
                            "feature(s), %zu markup item(s)",
                            ph.segments.size(), ph.prims.size(), ph.markers.size(), ph.hmarkers.size(), ph.features.size(), ph.markup.size());
        ImGui::Text("Object flags 0x%08x, physical class %d%s, bounds (%.1f %.1f %.1f) - (%.1f %.1f %.1f)", ph.oflags, ph.physClass,
                    ph.physClass == physics::kClassRigidBody ? " (rigid body)" : "", ph.boxMin.x, ph.boxMin.y, ph.boxMin.z, ph.boxMax.x,
                    ph.boxMax.y, ph.boxMax.z);
        if (ph.jointLimit) ImGui::Text("Joint limit %.2f .. %.2f (%s)", ph.jointLimit->lo, ph.jointLimit->hi, ph.jointLimitOn ? "on" : "off");
        if (ImGui::CollapsingHeader("Primitives", ImGuiTreeNodeFlags_DefaultOpen) &&
            ImGui::BeginTable("##prims", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
            for (const char* c : {"#", "Kind", "Segment", "Position", "Size / radius, length", "Solid", "Damage", "Mass / id"}) ImGui::TableSetupColumn(c);
            ImGui::TableHeadersRow();
            static const char* const kinds[] = {"sphere", "box", "capsule"};
            for (size_t i = 0; i < ph.prims.size(); ++i) {
                const auto& p = ph.prims[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::Text("%zu", i);
                ImGui::TableNextColumn(), ImGui::TextUnformatted(kinds[size_t(p.kind)]);
                ImGui::TableNextColumn(), ImGui::Text("%d", p.segment);
                ImGui::TableNextColumn(), ImGui::Text("%.1f %.1f %.1f", p.pos.x, p.pos.y, p.pos.z);
                ImGui::TableNextColumn();
                if (p.kind == physics::PrimKind::Box) ImGui::Text("%.1f %.1f %.1f", p.size.x, p.size.y, p.size.z);
                else ImGui::Text("r %.1f%s", p.radius, p.kind == physics::PrimKind::Capsule ? (", l " + std::to_string(int(p.length))).c_str() : "");
                ImGui::TableNextColumn(), ImGui::TextUnformatted(p.head[1] & 1 ? "yes [I]" : "no");
                ImGui::TableNextColumn(), ImGui::Text("%d", p.damage);
                ImGui::TableNextColumn(), ImGui::Text("%u / %u", p.mass, p.id);
            }
            ImGui::EndTable();
        }
        if (ImGui::CollapsingHeader("Markers")) {
            for (size_t i = 0; i < ph.markers.size(); ++i)
                ImGui::BulletText("marker %zu: (%.1f %.1f %.1f), kind %u, link %d", i, ph.markers[i].pos.x, ph.markers[i].pos.y, ph.markers[i].pos.z,
                                  ph.markers[i].kind, ph.markers[i].link);
            for (const auto& h : ph.hmarkers)
                ImGui::BulletText("HInfo marker id %u (birth %u), segment %d: (%.1f %.1f %.1f)", h.id, h.birthId, h.segment, h.pos.x, h.pos.y, h.pos.z);
            for (const auto& f : ph.features)
                ImGui::BulletText("feature mask 0x%x%s, segment %d: (%.1f %.1f %.1f)", f.mask, f.mask & physics::kFeatureGrapple ? " (grapple)" : "",
                                  f.segment, f.pos.x, f.pos.y, f.pos.z);
        }
    }

    static void validation(Inspector& in) {
        const auto& t = in.totalIssues;
        if (t.total() == 0) ImGui::TextColored(themeColour(Tone::Success), "No problems found.");
        else ImGui::TextColored(themeColour(Tone::Warning), "%zu finding(s).", t.total());
        if (ImGui::BeginTable("##val", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
            for (const char* c : {"Mesh", "Degenerate", "NaN / inf", "Unused verts", "Bad indices", "Bad normals", "Partial tri", "Bad submesh"})
                ImGui::TableSetupColumn(c);
            ImGui::TableHeadersRow();
            const auto row = [](const char* name, const edit::GeometryIssues& g) {
                ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::TextUnformatted(name);
                for (const size_t v : {g.degenerate, g.nonFinite, g.unused, g.badIndices, g.badNormals, g.partialTriangle, g.badSubmeshes}) {
                    ImGui::TableNextColumn();
                    if (v) ImGui::TextColored(themeColour(Tone::Warning), "%zu", v);
                    else ImGui::TextDisabled("0");
                }
            };
            row("all", t);
            for (size_t i = 0; i < in.issues.size(); ++i) row(std::to_string(i).c_str(), in.issues[i]);
            ImGui::EndTable();
        }
        for (const auto& e : t.examples) ImGui::BulletText("%s", e.c_str());
        if (!in.warnings.empty() && ImGui::CollapsingHeader(("Decoder warnings (" + std::to_string(in.warnings.size()) + ")").c_str()))
            for (const auto& w : in.warnings) ImGui::BulletText("%s", w.c_str());
    }

    int submesh_ = -1, skel_ = 0;
    bool uv1_ = false, underlay_ = false, fit_ = true;
};

} // namespace

OU_EDITOR_PANEL(AssetInspectorPanel, 800);

} // namespace ou::editor
