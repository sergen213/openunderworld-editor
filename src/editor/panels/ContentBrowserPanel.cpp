// Content Browser (docs/content.md): the asset catalog as a folder tree (Favourites, Recent, Levels, Objects, other
// DRMs, textures / materials / meshes / animations / sounds by section id, bigfile records, project files), search,
// type filters, sorting, grid (thumbnails) or list, the selected asset's metadata, and the asset actions.
#include <algorithm>
#include <map>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

using edit::Asset;
using edit::AssetKind;

std::string bytes(uint64_t n) {
    char b[32];
    if (n >= (1u << 20)) std::snprintf(b, sizeof b, "%.1f MB", double(n) / (1 << 20));
    else if (n >= 1024) std::snprintf(b, sizeof b, "%.1f KB", double(n) / 1024);
    else std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(n));
    return b;
}

class ContentBrowserPanel final : public Panel {
public:
    ContentBrowserPanel() : Panel("Content Browser", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        ContentServices& cs = content(ctx);
        if (cs.focus) ImGui::SetNextWindowFocus(), cs.focus = false;
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        cs.update(ctx);
        refresh(ctx, cs);
        toolbar(ctx, cs);
        if (ImGui::BeginTable("##cb", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, ImGui::GetContentRegionAvail())) {
            ImGui::TableSetupColumn("folders", ImGuiTableColumnFlags_WidthFixed, 220);
            ImGui::TableSetupColumn("assets", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("details", ImGuiTableColumnFlags_WidthFixed, 330);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##tree")) folders(ctx, cs);
            ImGui::EndChild();
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##items")) cs.grid ? grid(ctx, cs) : list(ctx, cs);
            ImGui::EndChild();
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##details")) details(ctx, cs);
            ImGui::EndChild();
            ImGui::EndTable();
        }
        ImGui::End();
    }

private:
    struct Node {
        std::map<std::string, Node> kids;
        size_t count = 0;
    };

    // The listing follows the query and the catalog (at most twice a second while the scan adds assets).
    void refresh(EditorContext& ctx, ContentServices& cs) {
        const double now = ImGui::GetTime();
        const bool changed = cs.catalog.revision() != revision_ && (now - built_ > 0.5 || !cs.catalog.scanning());
        const bool queryChanged = cs.browse.folder != query_.folder || cs.browse.search != query_.search ||
                                  cs.browse.kinds != query_.kinds || cs.browse.sort != query_.sort;
        if (!changed && !queryChanged && !favouritesChanged_) return;
        favouritesChanged_ = false;
        if (changed) {
            tree_ = {};
            for (const auto* v : {&cs.catalog.assets(), &cs.catalog.projectFiles()})
                for (const auto& a : *v) {
                    Node* n = &tree_;
                    ++n->count;
                    for (size_t s = 0, e; s <= a.folder.size(); s = e + 1) {
                        e = std::min(a.folder.find('/', s), a.folder.size());
                        n = &n->kids[a.folder.substr(s, e - s)];
                        ++n->count;
                    }
                }
            revision_ = cs.catalog.revision(), built_ = now;
        }
        query_ = cs.browse;
        items_ = cs.query(ctx, query_);
    }

    void toolbar(EditorContext&, ContentServices& cs) {
        ImGui::SetNextItemWidth(240);
        ImGui::InputTextWithHint("##csearch", "Search names and paths", &cs.browse.search);
        ImGui::SameLine();
        if (ImGui::Button("Types")) ImGui::OpenPopup("##kinds");
        if (ImGui::BeginPopup("##kinds")) {
            for (size_t k = 0; k < edit::kAssetKinds; ++k) {
                bool on = cs.browse.kinds >> k & 1;
                if (ImGui::Checkbox(edit::assetKindName(AssetKind(k)), &on)) cs.browse.kinds ^= 1u << k;
            }
            if (ImGui::SmallButton("All")) cs.browse.kinds = ~0u;
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        static const char* const sorts[] = {"Name", "Kind", "Size", "Uses"};
        ImGui::SetNextItemWidth(90);
        int sort = cs.browse.sort;
        if (ImGui::Combo("##sort", &sort, sorts, 4)) cs.browse.sort = AssetQuery::Sort(sort);
        ImGui::SetItemTooltip("Sort by (Size: largest first; Uses: sections carried by the most DRMs first)");
        ImGui::SameLine();
        if (ImGui::RadioButton("Grid", cs.grid)) cs.grid = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("List", !cs.grid)) cs.grid = false;
        if (cs.grid) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::SliderFloat("##tile", &cs.tile, 48, 160, "%.0f px");
        }
        ImGui::SameLine();
        const size_t total = cs.catalog.assets().size() + cs.catalog.projectFiles().size();
        if (cs.catalog.scanning()) ImGui::TextDisabled("%zu shown of %zu | reading DRM headers (%zu read)...", items_.size(), total, cs.catalog.headersRead());
        else ImGui::TextDisabled("%zu shown of %zu | %zu DRM headers read", items_.size(), total, cs.catalog.headersRead());
    }

    void folders(EditorContext& ctx, ContentServices& cs) {
        const auto special = [&](const char* name, size_t n) {
            const std::string label = std::string(name) + " (" + std::to_string(n) + ")";
            if (ImGui::Selectable(label.c_str(), cs.browse.folder == name)) cs.browse.folder = name;
        };
        special("Favourites", cs.favourites(ctx).size());
        special("Recent", cs.recent(ctx).size());
        ImGui::Separator();
        const std::string all = "All (" + std::to_string(tree_.count) + ")";
        if (ImGui::Selectable(all.c_str(), cs.browse.folder.empty())) cs.browse.folder.clear();
        for (const auto& [name, n] : tree_.kids) node(cs, name, n, name);
    }

    void node(ContentServices& cs, const std::string& name, const Node& n, const std::string& path) {
        ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (n.kids.empty()) f |= ImGuiTreeNodeFlags_Leaf;
        if (cs.browse.folder == path) f |= ImGuiTreeNodeFlags_Selected;
        const bool open = ImGui::TreeNodeEx(path.c_str(), f, "%s (%zu)", name.c_str(), n.count);
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) cs.browse.folder = path;
        if (!open) return;
        for (const auto& [k, c] : n.kids) node(cs, k, c, path + "/" + k);
        ImGui::TreePop();
    }

    void select(EditorContext&, ContentServices& cs, const Asset& a) {
        cs.selected = a.id;
        cs.catalog.request(a.parent != SIZE_MAX ? cs.catalog.assets()[a.parent].id : a.id);
    }

    // Double-click: a unit opens, anything else goes to the Asset Inspector (and is remembered as recent).
    void activate(EditorContext& ctx, ContentServices& cs, const Asset& a) {
        select(ctx, cs, a);
        if (a.kind == AssetKind::Unit) open_ = a.id; // after the frame's listing (the load changes what is shown)
        else if (const std::string why = cs.inspect(ctx, a); !why.empty()) ctx.notify.warn("inspect: " + why), cs.touch(ctx, a.id);
        favouritesChanged_ = true;
    }

    void grid(EditorContext& ctx, ContentServices& cs) {
        const float tile = cs.tile, pad = ImGui::GetStyle().ItemSpacing.x;
        const int perRow = std::max(1, int((ImGui::GetContentRegionAvail().x + pad) / (tile + pad)));
        const float rowH = tile + ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        ImGuiListClipper clip;
        clip.Begin(int((items_.size() + size_t(perRow) - 1) / size_t(perRow)), rowH);
        while (clip.Step())
            for (int row = clip.DisplayStart; row < clip.DisplayEnd; ++row)
                for (int col = 0; col < perRow; ++col) {
                    const size_t i = size_t(row) * size_t(perRow) + size_t(col);
                    if (i >= items_.size()) break;
                    const Asset* a = cs.at(items_[i]);
                    if (!a) continue;
                    if (col) ImGui::SameLine();
                    ImGui::PushID(int(i));
                    ImGui::BeginGroup();
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    const bool sel = cs.selected == a->id;
                    if (ImGui::Selectable("##t", sel, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(tile, tile))) {
                        select(ctx, cs, *a);
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) activate(ctx, cs, *a);
                    }
                    menu(ctx, cs, *a);
                    ImGui::SetItemTooltip("%s\n%s, %s", a->id.c_str(), edit::assetKindName(a->kind), bytes(a->size).c_str());
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    if (const auto v = cs.thumbnails.get(ctx, *a))
                        dl->AddImage(v->texture, ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + tile - 2, p.y + tile - 2), v->uv0, v->uv1);
                    else
                        dl->AddText(ImVec2(p.x + 6, p.y + tile / 2 - 8), ImGui::GetColorU32(ImGuiCol_TextDisabled), edit::assetKindName(a->kind));
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + tile);
                    ImGui::TextUnformatted(a->name.c_str(), a->name.c_str() + std::min<size_t>(a->name.size(), size_t(tile / 6)));
                    ImGui::PopTextWrapPos();
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
        finishFrame(ctx, cs);
    }

    void list(EditorContext& ctx, ContentServices& cs) {
        if (ImGui::BeginTable("##list", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name"), ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 80), ImGui::TableSetupColumn("Folder");
            ImGui::TableSetupColumn("Source"), ImGui::TableHeadersRow();
            ImGuiListClipper clip;
            clip.Begin(int(items_.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    const Asset* a = cs.at(items_[size_t(i)]);
                    if (!a) continue;
                    ImGui::PushID(i);
                    ImGui::TableNextRow(), ImGui::TableNextColumn();
                    if (ImGui::Selectable(a->name.c_str(), cs.selected == a->id, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                        select(ctx, cs, *a);
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) activate(ctx, cs, *a);
                    }
                    menu(ctx, cs, *a);
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(edit::assetKindName(a->kind));
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(bytes(a->size).c_str());
                    ImGui::TableNextColumn(), ImGui::TextDisabled("%s", a->folder.c_str());
                    ImGui::TableNextColumn(), ImGui::TextDisabled("%s", a->source.c_str());
                    ImGui::PopID();
                }
            ImGui::EndTable();
        }
        finishFrame(ctx, cs);
    }

    void finishFrame(EditorContext& ctx, ContentServices& cs) {
        if (open_.empty()) return;
        if (const Asset* a = cs.catalog.find(open_)) {
            if (const std::string why = ContentServices::open(ctx, *a); !why.empty()) ctx.notify.warn(why);
            favouritesChanged_ = true;
        }
        open_.clear();
    }

    // The asset actions (context menu and details buttons): unavailable ones disabled with the reason.
    void actions(EditorContext& ctx, ContentServices& cs, const Asset& a, bool menu) {
        const auto item = [&](const char* label, const std::string& why) {
            const bool hit = menu ? ImGui::MenuItem(label, nullptr, false, why.empty()) : (ImGui::BeginDisabled(!why.empty()), ImGui::Button(label));
            if (!menu) ImGui::EndDisabled();
            if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
            if (!menu) ImGui::SameLine();
            return hit && why.empty();
        };
        if (item("Open", a.kind == AssetKind::Unit ? "" : "only level units open in the viewport")) open_ = a.id;
        const bool decodable = a.kind == AssetKind::Object || a.kind == AssetKind::Drm || a.kind == AssetKind::Mesh || a.kind == AssetKind::Texture;
        if (item("Inspect", decodable ? "" : "the inspector decodes objects, DRMs, meshes and textures")) {
            if (const std::string why = cs.inspect(ctx, a); !why.empty()) ctx.notify.warn("inspect: " + why);
            favouritesChanged_ = true;
        }
        if (item("Export...", decodable ? "" : "objects, DRMs and meshes export as glTF, textures as PNG")) {
            if (const std::string why = cs.inspect(ctx, a); !why.empty()) ctx.notify.warn("export: " + why);
            else if (Panel* p = ctx.panel("Import / Export")) p->visible = true, cs.imports.focus = true;
        }
        if (item("Place in level", a.objectId < 0 ? "only object assets (objectlist.txt) can be placed" : ctx.editBlocked())) {
            if (const std::string why = ContentServices::place(ctx, a); !why.empty()) ctx.notify.warn(why);
            favouritesChanged_ = true;
        }
        if (item("Copy path", "")) ImGui::SetClipboardText(a.id.c_str());
        if (item("Show references", a.objectId >= 0 || a.kind == AssetKind::File ? "" : "references are listed for objects (placed instances) and project files"))
            select(ctx, cs, a), showRefs_ = true;
        const bool fav = cs.favourite(ctx, a.id);
        if (item(fav ? "Remove from favourites" : "Add to favourites", "")) cs.setFavourite(ctx, a.id, !fav), favouritesChanged_ = true;
        const std::string ro = a.readOnly ? "original game data is read only (bigfile archives are never written)" : "";
        if (item("Rename...", ro)) renamePrompt(ctx, a);
        if (item("Delete", ro)) deletePrompt(ctx, cs, a);
        if (!menu) ImGui::NewLine();
    }

    void menu(EditorContext& ctx, ContentServices& cs, const Asset& a) {
        if (!ImGui::BeginPopupContextItem("##menu")) return;
        select(ctx, cs, a);
        actions(ctx, cs, a, true);
        ImGui::EndPopup();
    }

    static void renamePrompt(EditorContext& ctx, const Asset& a) {
        ctx.prompt = EditorContext::Prompt{"Rename asset", "New file name for " + a.id.substr(8) + ":", a.name, true, {"Rename", "Cancel"},
            [id = a.id](EditorContext& c, size_t b, const std::string& name) {
                if (b != 0) return;
                auto& cs = content(c);
                std::string why = cs.catalog.rename(id, name);
                if (why.starts_with("referenced by")) why += " (update those files first)";
                if (!why.empty()) c.notify.warn("rename: " + why);
                else cs.selected = "project:" + (std::filesystem::path(id.substr(8)).parent_path() / name).generic_string();
            }};
    }

    static void deletePrompt(EditorContext& ctx, ContentServices& cs, const Asset& a) {
        const auto refs = cs.catalog.references(a);
        std::string msg = "Delete " + a.id.substr(8) + " from the project?";
        if (!refs.empty()) {
            msg += "\nIt is referenced by:";
            for (const auto& r : refs) msg += "\n  " + r;
        }
        ctx.prompt = EditorContext::Prompt{"Delete asset", msg, "", false, {refs.empty() ? "Delete" : "Delete anyway", "Cancel"},
            [id = a.id, force = !refs.empty()](EditorContext& c, size_t b, const std::string&) {
                if (b != 0) return;
                if (const std::string why = content(c).catalog.remove(id, force); !why.empty()) c.notify.warn("delete: " + why);
            }};
    }

    void details(EditorContext& ctx, ContentServices& cs) {
        const Asset* a = cs.catalog.find(cs.selected);
        if (!a) return ImGui::TextDisabled("Select an asset.");
        ImGui::TextWrapped("%s", a->name.c_str());
        const float big = 192;
        if (const auto v = cs.thumbnails.get(ctx, *a)) ImGui::Image(v->texture, ImVec2(big, big), v->uv0, v->uv1);
        else if (const std::string why = Thumbnails::unsupported(cs.catalog, *a); !why.empty()) ImGui::TextDisabled("No thumbnail: %s", why.c_str());
        else if (const std::string e = cs.thumbnails.error(ctx, *a); !e.empty()) ImGui::TextDisabled("Thumbnail failed: %s", e.c_str());
        else ImGui::TextDisabled("Thumbnail being made...");
        actions(ctx, cs, *a, false);
        if (ImGui::BeginTable("##meta", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            textRow("Path / id", "%s", a->id.c_str());
            textRow("Kind", "%s%s%s", edit::assetKindName(a->kind), a->magic.empty() ? "" : ", ", a->magic.c_str());
            textRow("Folder", "%s", a->folder.c_str());
            textRow("Stored in", "%s%s", a->archive.c_str(), a->readOnly ? " (read only)" : "");
            textRow("Size", "%s", bytes(a->size).c_str());
            if (a->kind == AssetKind::File) textRow("Content hash", "0x%08x (FNV-1a)", a->hash);
            else if (a->parent != SIZE_MAX) textRow("Section id", "%u (index %u)", a->hash, a->section);
            else textRow("Path hash", "0x%08x", a->hash);
            if (a->kind != AssetKind::File && a->parent == SIZE_MAX) textRow("Spec mask / sector", "0x%08x / %u", a->specMask, a->sector);
            if (a->objectId >= 0) textRow("objectlist.txt id", "%d", a->objectId);
            if (a->parent != SIZE_MAX) textRow("Carried by", "%u DRM(s)", a->uses);
            textRow("Named by", "%s", a->source.c_str());
            ImGui::EndTable();
        }
        if (a->parent != SIZE_MAX) {
            const Asset& drm = cs.catalog.assets()[a->parent];
            ImGui::TextDisabled("First found in:");
            if (ImGui::Selectable(drm.id.c_str())) select(ctx, cs, drm);
        }
        drmDetails(ctx, cs, *a);
        references(ctx, cs, *a);
    }

    void drmDetails(EditorContext& ctx, ContentServices& cs, const Asset& a) {
        if (a.parent != SIZE_MAX || a.kind == AssetKind::File) return;
        const edit::DrmSummary* s = cs.catalog.summary(a.id);
        if (!s) {
            if (a.kind != AssetKind::Record || a.magic == "CDRM" || a.magic == "DRM") ImGui::TextDisabled("DRM header not read yet...");
            return;
        }
        if (!s->error.empty()) return ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "DRM header: %s", s->error.c_str());
        if (ImGui::CollapsingHeader("Sections", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("%zu sections, %s decompressed", s->sections.size(), bytes(s->bytes).c_str());
            for (size_t t = 0; t < s->counts.size(); ++t)
                if (s->counts[t]) ImGui::BulletText("%s: %u", std::string(cdc::sectionTypeName(cdc::SectionType(t))).c_str(), s->counts[t]);
        }
        if (ImGui::CollapsingHeader(("Dependencies (" + std::to_string(s->dependencies.size()) + ")").c_str())) {
            for (const auto& d : s->dependencies) {
                const Asset* dep = cs.catalog.find(edit::drmPath(d));
                if (!dep) ImGui::TextDisabled("%s (not in the bigfile)", d.c_str());
                else if (ImGui::Selectable(d.c_str())) select(ctx, cs, *dep);
            }
        }
        const auto users = cs.catalog.dependents(a.id);
        if (ImGui::CollapsingHeader(("Used by DRMs (" + std::to_string(users.size()) + ")").c_str()))
            for (const Asset* u : users)
                if (ImGui::Selectable(u->name.c_str())) select(ctx, cs, *u);
    }

    void references(EditorContext& ctx, ContentServices& cs, const Asset& a) {
        if (a.objectId < 0 && a.kind != AssetKind::File) return;
        const ImGuiTreeNodeFlags f = showRefs_ ? ImGuiTreeNodeFlags_DefaultOpen : 0;
        if (showRefs_) ImGui::SetNextItemOpen(true), showRefs_ = false;
        if (a.kind == AssetKind::File) {
            if (ImGui::CollapsingHeader("Referenced by project files", f)) { // reads the project's files: only while open
                const auto refs = cs.catalog.references(a);
                if (refs.empty()) ImGui::TextDisabled("none");
                for (const auto& r : refs) ImGui::BulletText("%s", r.c_str());
            }
            return;
        }
        if (!ImGui::CollapsingHeader("Instances in the loaded units", f)) return;
        const auto keys = ContentServices::references(ctx, a);
        if (keys.empty()) ImGui::TextDisabled("none");
        for (const auto& k : keys) {
            const std::string label = k.unit + "/" + k.local();
            if (ImGui::Selectable(label.c_str(), ctx.selection.contains(k))) ctx.selection.select(k), ctx.focusSelection();
        }
    }

    std::vector<AssetRef> items_;
    AssetQuery query_{"\x01"}; // never a real folder: the first draw lists
    Node tree_;
    uint64_t revision_ = UINT64_MAX;
    double built_ = 0;
    bool favouritesChanged_ = false, showRefs_ = false;
    std::string open_;
};

} // namespace

std::unique_ptr<Panel> makeContentBrowserPanel() { return std::make_unique<ContentBrowserPanel>(); }

} // namespace ou::editor
