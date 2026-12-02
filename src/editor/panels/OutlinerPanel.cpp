// Outliner: the loaded units and their placed intros (the instance index). Click selects, Ctrl+click toggles, Shift+click
// selects the range from the primary; double-click focuses the camera on it; a unit row selects the unit.
#include <map>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

class OutlinerPanel final : public Panel {
public:
    OutlinerPanel() : Panel("Outliner", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", "Search units and objects", &filter_);
        regroup(ctx);
        const auto& w = *ctx.host->world;
        if (ImGui::BeginChild("##tree")) {
            for (const auto& u : w.units()) {
                const std::string& name = u.data.name;
                const bool current = &u == &w.currentUnit();
                const auto rows = byUnit_.find(name);
                const size_t count = rows == byUnit_.end() ? 0 : rows->second.size();
                ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | (current ? ImGuiTreeNodeFlags_DefaultOpen : 0);
                if (ctx.selection.unit() == name) f |= ImGuiTreeNodeFlags_Selected;
                const bool open = ImGui::TreeNodeEx(name.c_str(), f, "%s  (%zu)%s", name.c_str(), count, current ? "  Lara" : "");
                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) ctx.selection.selectUnit(name);
                if (!open) continue;
                if (count) rowsOf(ctx, rows->second);
                ImGui::TreePop();
            }
        }
        ImGui::EndChild();
        ImGui::End();
    }

private:
    // The index's intros per unit, re-grouped when it rebuilt.
    void regroup(const EditorContext& ctx) {
        if (revision_ == ctx.instancesRevision) return;
        revision_ = ctx.instancesRevision;
        byUnit_.clear();
        for (const auto& in : ctx.instances.all())
            if (in.key.kind == edit::Kind::Intro) byUnit_[in.key.unit].push_back(&in);
    }

    // A unit's filtered rows through a clipper: a unit has up to a few thousand intros.
    void rowsOf(EditorContext& ctx, const std::vector<const edit::Instance*>& all) {
        shown_.clear();
        for (const edit::Instance* in : all)
            if (matches(in->typeName + " " + std::to_string(in->key.id), filter_)) shown_.push_back(in->key);
        ImGuiListClipper clip;
        clip.Begin(int(shown_.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const edit::Key& k = shown_[size_t(i)];
                const edit::Instance* in = ctx.instances.find(k);
                ImGui::PushID(int(k.id));
                const std::string label = in->typeName + "  [" + std::to_string(k.id) + "]";
                if (ImGui::Selectable(label.c_str(), ctx.selection.contains(k))) {
                    const ImGuiIO& io = ImGui::GetIO();
                    if (io.KeyCtrl) ctx.selection.toggle(k);
                    else if (io.KeyShift) ctx.selection.range(shown_, k);
                    else ctx.selection.select(k);
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ctx.selection.select(k), ctx.focusSelection();
                ImGui::PopID();
            }
    }

    std::string filter_;
    uint64_t revision_ = UINT64_MAX;
    std::map<std::string, std::vector<const edit::Instance*>> byUnit_;
    std::vector<edit::Key> shown_;
};

} // namespace

std::unique_ptr<Panel> makeOutlinerPanel() { return std::make_unique<OutlinerPanel>(); }

} // namespace ou::editor
