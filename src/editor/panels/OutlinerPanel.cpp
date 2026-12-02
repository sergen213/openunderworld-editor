// Outliner: every placed thing of the loaded units (edit::InstanceIndex) as unit -> group (editor metadata) / category ->
// instance. Search, category and layer filters; click selects, Ctrl+click toggles, Shift+click selects the range from the
// primary; double-click focuses; Visible / Locked columns (editor metadata, saved in the project); context menu; drag rows
// onto a group to move them there (onto a unit or category row: out of their group).
#include <bit>
#include <map>
#include <set>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

constexpr int kCategories = int(edit::Category::Portal) + 1;
constexpr const char* kPayload = "OU_KEYS"; // the selection is what is dragged

class OutlinerPanel final : public Panel {
public:
    OutlinerPanel() : Panel("Outliner", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        filters(ctx);
        rebuild(ctx);
        const std::string blocked = ctx.editBlocked();
        const ImGuiTableFlags tf = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
        if (ImGui::BeginTable("##outliner", 4, tf)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 72);
            ImGui::TableSetupColumn("Vis", ImGuiTableColumnFlags_WidthFixed, 24);
            ImGui::TableSetupColumn("Lock", ImGuiTableColumnFlags_WidthFixed, 32);
            ImGui::TableHeadersRow();
            ImGuiListClipper clip;
            clip.Begin(int(rows_.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) row(ctx, rows_[size_t(i)], blocked);
            ImGui::EndTable();
        }
        ImGui::End();
    }

private:
    enum class RowType : uint8_t { Unit, Group, Category, Instance };
    struct Row {
        RowType type;
        int depth = 0;
        std::string node; // folder rows: the open-state id
        std::string label, kind;
        edit::Key key;     // instances
        std::string unit;  // unit / group / category rows: their unit
        std::string group; // group rows: the group (drop target value)
        bool hidden = false, locked = false;
    };

    void filters(EditorContext& ctx) {
        ImGui::SetNextItemWidth(-200);
        ImGui::InputTextWithHint("##filter", "Search names, types, ids", &filter_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(95);
        const int shown = std::popcount(categories_);
        const std::string preview = shown == kCategories ? "All kinds" : std::to_string(shown) + " kinds";
        if (ImGui::BeginCombo("##cats", preview.c_str())) {
            if (ImGui::SmallButton("All")) categories_ = (1u << kCategories) - 1;
            ImGui::SameLine();
            if (ImGui::SmallButton("None")) categories_ = 0;
            for (int c = 0; c < kCategories; ++c) {
                bool on = categories_ >> c & 1;
                if (ImGui::Checkbox(edit::categoryName(edit::Category(c)), &on)) categories_ ^= 1u << c;
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Which categories are listed.");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(95);
        if (ImGui::BeginCombo("##layer", layer_.empty() ? "All layers" : layer_.c_str())) {
            if (ImGui::Selectable("All layers", layer_.empty())) layer_.clear();
            for (const auto& l : layers(ctx))
                if (ImGui::Selectable(l.c_str(), l == layer_)) layer_ = l;
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip(ctx.project ? "Only instances of this layer (Details > Editor > Layer)." : "Layers are project metadata: open a project.");
    }

    static std::set<std::string> layers(const EditorContext& ctx) {
        std::set<std::string> out;
        if (ctx.project)
            for (const auto& [unit, doc] : ctx.project->documents())
                for (const auto& [k, m] : doc.section("editor").items())
                    if (m.is_object() && m.contains("layer") && m["layer"].is_string()) out.insert(m["layer"].get<std::string>());
        return out;
    }

    bool isOpen(const std::string& node, bool fallback) const {
        const auto it = open_.find(node);
        return !filter_.empty() || (it == open_.end() ? fallback : it->second); // a search shows every match
    }

    // The flat row list, re-made when anything it shows changed.
    void rebuild(EditorContext& ctx) {
        const auto& w = *ctx.host->world;
        const std::tuple sig{ctx.instancesRevision, ctx.historyRevision, filter_, categories_, layer_, openVersion_,
                             w.unitsVersion(), ctx.project.has_value()};
        if (sig_ && *sig_ == sig) return;
        sig_ = sig;
        rows_.clear(), order_.clear();
        std::map<std::string, std::vector<const edit::Instance*>> byUnit;
        for (const auto& in : ctx.instances.all()) byUnit[in.key.unit].push_back(&in);
        for (const auto& u : w.units()) {
            const std::string& unit = u.data.name;
            const bool current = &u == &w.currentUnit();
            std::map<std::string, std::vector<Row>> groups;
            std::array<std::vector<Row>, kCategories> cats;
            size_t count = 0;
            for (const edit::Instance* in : byUnit[unit]) {
                if (!(categories_ >> int(in->category) & 1)) continue;
                const nlohmann::json m = ctx.meta(in->key);
                if (!layer_.empty() && m.value("layer", "") != layer_) continue;
                Row r{RowType::Instance};
                r.key = in->key;
                const std::string id = in->key.kind == edit::Kind::Intro ? std::to_string(in->key.id) : in->key.local();
                const std::string base = in->key.kind == edit::Kind::Intro ? in->typeName : in->name;
                r.label = m.contains("label") && m["label"].is_string() ? m["label"].get<std::string>() + "  (" + base + ")" : base;
                r.label += "  [" + id + "]";
                r.kind = in->key.kind == edit::Kind::Intro ? edit::categoryName(in->category) : edit::kindName(in->key.kind);
                if (!matches(r.label + " " + r.kind, filter_)) continue;
                r.hidden = m.value("hidden", false), r.locked = m.value("locked", false);
                ++count;
                const std::string g = m.contains("group") && m["group"].is_string() ? m["group"].get<std::string>() : "";
                (g.empty() ? cats[size_t(in->category)] : groups[g]).push_back(std::move(r));
            }
            Row ur{RowType::Unit, 0, "u:" + unit, unit + "  (" + std::to_string(count) + ")" + (current ? "  Lara" : "")};
            ur.unit = unit;
            rows_.push_back(ur);
            if (!isOpen(ur.node, current)) continue;
            const auto folder = [&](Row f, std::vector<Row>& items, bool fallback) {
                f.depth = 1, f.unit = unit;
                f.label += "  (" + std::to_string(items.size()) + ")";
                rows_.push_back(f);
                if (!isOpen(f.node, fallback)) return;
                for (auto& r : items) r.depth = 2, order_.push_back(r.key), rows_.push_back(std::move(r));
            };
            for (auto& [g, items] : groups) {
                Row gr{RowType::Group, 1, "g:" + unit + "/" + g, g, "group"};
                gr.group = g;
                folder(std::move(gr), items, true);
            }
            for (int c = 0; c < kCategories; ++c)
                if (!cats[size_t(c)].empty()) folder(Row{RowType::Category, 1, "c:" + unit + "/" + std::to_string(c), edit::categoryName(edit::Category(c))}, cats[size_t(c)], false);
        }
    }

    void row(EditorContext& ctx, const Row& r, const std::string& blocked) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(r.type == RowType::Instance ? (r.key.unit + "/" + r.key.local()).c_str() : r.node.c_str());
        const float indent = float(r.depth) * ImGui::GetStyle().IndentSpacing;
        if (indent > 0) ImGui::Indent(indent);
        if (r.type == RowType::Instance) instanceRow(ctx, r, blocked);
        else folderRow(ctx, r);
        if (indent > 0) ImGui::Unindent(indent);
        ImGui::PopID();
    }

    void folderRow(EditorContext& ctx, const Row& r) {
        const bool open = isOpen(r.node, r.type == RowType::Unit ? r.label.find("  Lara") != std::string::npos : r.type == RowType::Group);
        ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (r.type == RowType::Unit && ctx.selection.unit() == r.unit) f |= ImGuiTreeNodeFlags_Selected;
        ImGui::SetNextItemOpen(open);
        ImGui::TreeNodeEx("##node", f, "%s", r.label.c_str());
        if (ImGui::IsItemToggledOpen()) open_[r.node] = !open, ++openVersion_;
        else if (r.type == RowType::Unit && ImGui::IsItemClicked()) ctx.selection.selectUnit(r.unit);
        if (ctx.edits && ImGui::BeginDragDropTarget()) { // into this group, or out of any (unit / category rows)
            if (ImGui::AcceptDragDropPayload(kPayload))
                ctx.report(ctx.edits->setMeta(ctx.selection.keys(), "group", r.group.empty() ? nlohmann::json() : nlohmann::json(r.group)));
            ImGui::EndDragDropTarget();
        }
        ImGui::TableNextColumn(), ImGui::TextDisabled("%s", r.type == RowType::Group ? "group" : "");
    }

    void instanceRow(EditorContext& ctx, const Row& r, const std::string& blocked) {
        const bool selected = ctx.selection.contains(r.key);
        if (ImGui::Selectable(r.label.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
            const ImGuiIO& io = ImGui::GetIO();
            if (io.KeyCtrl) ctx.selection.toggle(r.key);
            else if (io.KeyShift) ctx.selection.range(order_, r.key);
            else ctx.selection.select(r.key);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ctx.selection.select(r.key), ctx.focusSelection();
        if (ImGui::BeginPopupContextItem("##context")) {
            if (!selected) ctx.selection.select(r.key);
            if (ImGui::MenuItem("Focus")) ctx.focusSelection();
            for (const char* id : {"edit.duplicate", "edit.delete", "edit.rename", "edit.group", "edit.ungroup", "edit.copy-key", "edit.select-same-type"})
                ctx.commands.menuItem(id, ctx);
            ImGui::EndPopup();
        }
        if (ctx.edits && ImGui::BeginDragDropSource()) {
            if (!selected) ctx.selection.select(r.key);
            const char one = 1;
            ImGui::SetDragDropPayload(kPayload, &one, 1);
            ImGui::Text("%zu instance(s): drop on a group", ctx.selection.keys().size());
            ImGui::EndDragDropSource();
        }
        ImGui::TableNextColumn(), ImGui::TextDisabled("%s", r.kind.c_str());
        ImGui::BeginDisabled(!blocked.empty());
        bool shown = !r.hidden, locked = r.locked;
        ImGui::TableNextColumn();
        if (ImGui::Checkbox("##vis", &shown)) ctx.report(ctx.edits->setMeta(std::span(&r.key, 1), "hidden", shown ? nlohmann::json() : nlohmann::json(true)));
        tip(blocked, "Shown in the editor viewport (editor-only: the game always shows it).");
        ImGui::TableNextColumn();
        if (ImGui::Checkbox("##lock", &locked)) ctx.report(ctx.edits->setMeta(std::span(&r.key, 1), "locked", locked ? nlohmann::json(true) : nlohmann::json()));
        tip(blocked, "Locked: moves, property edits and deletion are refused.");
        ImGui::EndDisabled();
    }

    static void tip(const std::string& blocked, const char* what) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", blocked.empty() ? what : blocked.c_str());
    }

    std::string filter_, layer_;
    uint32_t categories_ = (1u << kCategories) - 1;
    std::map<std::string, bool> open_;
    uint64_t openVersion_ = 0;
    std::optional<std::tuple<uint64_t, uint64_t, std::string, uint32_t, std::string, uint64_t, uint64_t, bool>> sig_;
    std::vector<Row> rows_;
    std::vector<edit::Key> order_; // the instance rows' keys, as shown (Shift+click ranges)
};

} // namespace

std::unique_ptr<Panel> makeOutlinerPanel() { return std::make_unique<OutlinerPanel>(); }

} // namespace ou::editor
