// Import / Export (docs/content.md "Import and export"): import models (glTF / GLB / OBJ) and textures (PNG / JPEG) into
// the open project, the asset registry (sources, SHA-256, history, re-import of changed sources, retexture), placing
// imported models in the current unit and editing those placements, and exporting the Asset Inspector's asset.
#include <algorithm>

#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>

#include "edit/Project.hpp"
#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ImportExport.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

using nlohmann::json;

class ImportExportPanel final : public Panel {
public:
    ImportExportPanel() : Panel("Import / Export", Slot::Floating) {}

    void draw(EditorContext& ctx) override {
        ImportState& st = importState(ctx);
        if (st.focus) ImGui::SetNextWindowFocus(), st.focus = false;
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2(std::min(980.0f, vp->WorkSize.x * 0.9f), std::min(640.0f, vp->WorkSize.y * 0.9f)), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        edit::AssetRegistry* r = registry(ctx);
        if (!r) {
            ImGui::TextDisabled("Open or create a project (File menu): imports and exports live in its assets/ and generated/ folders.");
            return ImGui::End();
        }
        if (ImGui::CollapsingHeader("Import", ImGuiTreeNodeFlags_DefaultOpen)) importUi(ctx);
        if (ImGui::CollapsingHeader("Registry", ImGuiTreeNodeFlags_DefaultOpen)) registryUi(ctx, *r);
        if (ImGui::CollapsingHeader("Placed in this unit", ImGuiTreeNodeFlags_DefaultOpen)) placedUi(ctx);
        if (ImGui::CollapsingHeader("Export", ImGuiTreeNodeFlags_DefaultOpen)) exportUi(ctx);
        ImGui::End();
    }

private:
    void importUi(EditorContext& ctx) {
        ImGui::SetNextItemWidth(-220);
        ImGui::InputTextWithHint("##file", "/path/to/model.gltf | .glb | .obj | texture.png | .jpg", &file_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        ImGui::InputTextWithHint("##name", "name (optional)", &name_);
        ImGui::SameLine();
        ImGui::BeginDisabled(file_.empty());
        if (ImGui::Button("Import")) {
            if (const std::string why = importFile(ctx, file_, frame_, name_); !why.empty()) ctx.notify.error("import: " + why);
            else ctx.notify.info("imported " + importState(ctx).last->file);
        }
        ImGui::SetItemTooltip("%s", file_.empty() ? "Enter a file path first." : "Imports the file into the project's assets.");
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(120);
        ImGui::InputFloat("Game units per file unit", &frame_.scale, 0, 0, "%.3g");
        frame_.scale = std::max(frame_.scale, 1e-4f);
        ImGui::SetItemTooltip("glTF and most OBJ files are in metres: 280 game units each (Lara is about 500 units tall)");
        ImGui::SameLine(), ImGui::Checkbox("Y up", &frame_.yUp);
        ImGui::SetItemTooltip("the file's up axis is Y (glTF always; most OBJ exporters). Off: Z up, as the game");
        ImGui::SameLine(), ImGui::TextDisabled("OBJ texture rows are flipped (origin bottom left); audio is not imported: the engine plays only the game's own sound banks");
        if (const auto& l = importState(ctx).last)
            ImGui::TextDisabled("Last: %s - %zu vertices, %zu triangles, %zu submesh(es), %zu texture(s)%s", l->file.c_str(), l->vertices, l->triangles,
                                l->submeshes, l->textures, l->warnings.empty() ? "" : " (warnings in the log)");
    }

    void registryUi(EditorContext& ctx, edit::AssetRegistry& r) {
        ImportState& st = importState(ctx);
        if (ImGui::SmallButton("Check sources")) {
            st.changed.clear();
            for (const auto& [k, e] : r.entries)
                try {
                    if (const auto sha = edit::sourceChanged(r, k)) st.changed[k] = *sha;
                } catch (const std::exception& ex) {
                    ctx.notify.warn(k + ": " + ex.what());
                }
            ctx.notify.info(std::to_string(st.changed.size()) + " changed source(s)");
        }
        ImGui::SetItemTooltip("compares every imported source's SHA-256 with the registry's");
        ImGui::SameLine();
        ImGui::Checkbox("Solid when placed", &collide_);
        ImGui::SetItemTooltip("placements join the unit's collision: Lara stands on them, the camera and rays meet them");
        if (!ImGui::BeginTable("##reg", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY, ImVec2(0, 200))) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* c : {"Name", "Kind", "Source", "SHA-256", "History", ""}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        std::string reimport, place;
        for (const auto& [k, e] : r.entries) {
            ImGui::PushID(k.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn(), ImGui::TextUnformatted(k.c_str());
            ImGui::TableNextColumn(), ImGui::TextUnformatted(e.kind.c_str());
            ImGui::TableNextColumn(), ImGui::TextUnformatted(e.source.c_str());
            if (!e.dependencies.empty() && ImGui::IsItemHovered()) {
                std::string deps;
                for (const auto& d : e.dependencies) deps += d + "\n";
                ImGui::SetTooltip("copies under the project:\n%s", deps.c_str());
            }
            ImGui::TableNextColumn();
            const bool changed = st.changed.contains(k);
            if (changed) ImGui::TextColored(themeColour(Tone::Warning), "changed");
            else ImGui::TextDisabled("%.12s", e.sha256.c_str());
            ImGui::TableNextColumn();
            if (!e.history.empty()) {
                const auto& h = e.history.back();
                ImGui::Text("%s %s (%zu)", h.value("action", "").c_str(), h.value("time", "").c_str(), e.history.size());
                if (ImGui::IsItemHovered()) {
                    std::string all;
                    for (const auto& x : e.history) all += x.value("time", "") + "  " + x.value("action", "") + (x.contains("note") ? "  " + x["note"].get<std::string>() : "") + "\n";
                    ImGui::SetTooltip("%s", all.c_str());
                }
            }
            ImGui::TableNextColumn();
            if (e.kind != "export") {
                if (ImGui::SmallButton(changed ? "Reimport (changed)" : "Reimport")) reimport = k;
            }
            if (e.kind == "model") {
                ImGui::SameLine();
                const std::string why = ctx.editBlocked();
                ImGui::BeginDisabled(!why.empty());
                if (ImGui::SmallButton("Place")) place = k;
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("%s", why.empty() ? "at the camera's pivot in the current unit" : why.c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (!reimport.empty())
            if (const std::string why = reimportAsset(ctx, reimport); !why.empty()) ctx.notify.error("reimport: " + why);
        if (!place.empty())
            if (const std::string why = placeModel(ctx, place, std::nullopt, collide_); !why.empty()) ctx.notify.error("place: " + why);
        // retexture: a submesh of an imported model takes an imported texture
        std::vector<std::string> models, textures;
        for (const auto& [k, e] : r.entries)
            if (e.kind == "model") models.push_back(k);
            else if (e.kind == "texture") textures.push_back(k);
        const char* noAssets = models.empty() ? "Import a model first." : textures.empty() ? "Import a texture first." : nullptr;
        const auto tip = [&] {
            if (noAssets) ImGui::SetItemTooltip("%s", noAssets);
        };
        ImGui::BeginDisabled(noAssets);
        ImGui::SetNextItemWidth(200);
        combo("##rmodel", models, model_);
        tip();
        ImGui::SameLine(), ImGui::SetNextItemWidth(80), ImGui::InputInt("submesh", &submesh_), submesh_ = std::max(submesh_, 0);
        tip();
        ImGui::SameLine(), ImGui::SetNextItemWidth(200);
        combo("##rtex", textures, texture_);
        tip();
        ImGui::SameLine();
        if (ImGui::Button("Retexture")) try {
                edit::retexture(r, model_, size_t(submesh_), texture_);
                ctx.notify.info(model_ + " submesh " + std::to_string(submesh_) + " now uses " + texture_ + " (re-enter its units to see it)");
            } catch (const std::exception& e) {
                ctx.notify.error(std::string("retexture: ") + e.what());
            }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", noAssets ? noAssets : "The model's submesh takes this texture (re-enter its units to see it).");
    }

    static void combo(const char* id, const std::vector<std::string>& items, std::string& value) {
        if (std::ranges::find(items, value) == items.end()) value = items.empty() ? "" : items.front();
        if (ImGui::BeginCombo(id, value.c_str())) {
            for (const auto& i : items)
                if (ImGui::Selectable(i.c_str(), i == value)) value = i;
            ImGui::EndCombo();
        }
    }

    void placedUi(EditorContext& ctx) {
        if (!ctx.project || !ctx.host->world) return;
        const std::string unit = ctx.host->world->currentUnit().data.name;
        const auto& docs = ctx.project->documents();
        const auto d = docs.find(unit);
        if (d == docs.end() || d->second.section("meshes").empty()) return ImGui::TextDisabled("No project mesh in %s.", unit.c_str());
        const std::string why = ctx.editBlocked();
        ImGui::BeginDisabled(!why.empty());
        if (!ImGui::BeginTable("##placed", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return ImGui::EndDisabled();
        for (const char* c : {"Uid", "Asset", "Position", "Rotation (deg)", "Scale", ""}) ImGui::TableSetupColumn(c);
        ImGui::TableHeadersRow();
        std::optional<std::pair<int32_t, json>> change;
        for (const auto& [k, rec] : d->second.section("meshes").items()) {
            const int32_t uid = rec.value("uid", 0);
            ImGui::PushID(uid);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(), ImGui::Text("%d", uid);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(rec.value("asset", "").c_str());
            const auto field = [&](const char* name, const char* label, float k, glm::vec3 def) {
                glm::vec3 v = def;
                if (rec.contains(name)) v = {rec[name][0].get<float>(), rec[name][1].get<float>(), rec[name][2].get<float>()};
                v *= k;
                ImGui::TableNextColumn(), ImGui::SetNextItemWidth(-1);
                ImGui::InputFloat3(label, &v.x, "%.1f");
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    json r2 = rec;
                    r2[name] = {v.x / k, v.y / k, v.z / k};
                    change = {uid, r2};
                }
            };
            field("position", "##p", 1, glm::vec3(0));
            field("rotation", "##r", 180.0f / glm::pi<float>(), glm::vec3(0));
            field("scale", "##s", 1, glm::vec3(1));
            ImGui::TableNextColumn();
            bool solid = rec.value("collide", false);
            if (ImGui::Checkbox("Solid", &solid)) {
                json r2 = rec;
                if (solid) r2["collide"] = true;
                else r2.erase("collide");
                change = {uid, r2};
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove")) change = {uid, json()};
            ImGui::PopID();
        }
        ImGui::EndTable();
        ImGui::EndDisabled();
        if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
        if (change) ctx.report(ctx.edits->setMesh(unit, change->first, change->second));
    }

    void exportUi(EditorContext& ctx) {
        Inspector& in = content(ctx).inspector;
        if (!in.loaded()) return ImGui::TextDisabled("Inspect an asset (Content Browser > Inspect or Export...) to export it.");
        ImGui::Text("%s", in.assetId.c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(in.scene.meshes.empty());
        if (ImGui::Button("Export model (glTF)"))
            if (const std::string why = exportInspected(ctx); !why.empty()) ctx.notify.error("export: " + why);
        ImGui::EndDisabled();
        if (in.scene.meshes.empty()) ImGui::SetItemTooltip("the asset has no mesh");
        ImGui::SameLine();
        ImGui::BeginDisabled(in.texture < 0);
        if (ImGui::Button("Export texture (PNG)"))
            if (const std::string why = exportInspected(ctx, in.texture, size_t(std::max(in.mip, 0))); !why.empty()) ctx.notify.error("export: " + why);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", in.texture < 0 ? "the asset has no texture" : "the Asset Inspector's Texture tab selection (texture and mip)");
        if (const auto& x = importState(ctx).lastExport)
            ImGui::TextDisabled("Last: %s - %zu meshes, %zu triangles, %zu textures, %zu joints%s", x->files.front().filename().c_str(), x->meshes,
                                x->triangles, x->textures, x->joints, x->warnings.empty() ? "" : " (warnings in the log)");
    }

    std::string file_, name_, model_, texture_;
    edit::ImportFrame frame_;
    int submesh_ = 0;
    bool collide_ = true;
};

} // namespace

OU_EDITOR_PANEL(ImportExportPanel, 900);

} // namespace ou::editor
