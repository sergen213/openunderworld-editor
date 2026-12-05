// Project Settings (File > Project Settings; docs/projects.md): the project's name, details and start level, the game
// directory it is bound to, its format version and last save, and its contents (level documents with their override
// counts, unsaved state and validation problems; event graphs; imported meshes; layers) with the actions on them.
// Name / details / start level / binding apply to the project at once and are written by Save (settingsDirty); level
// reverts go through the undo history; deleting unused meshes asks first and cannot be undone.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <sstream>
#include <tuple>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "edit/Import.hpp"
#include "edit/Organization.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ImportExport.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;

std::string fileText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// One text field bound to a project string: applied (settingsDirty) as typed.
void textField(EditorContext& ctx, const char* label, const std::string& now, void (*set)(edit::Project&, std::string), bool multiline = false) {
    std::string v = now;
    const bool changed = multiline ? ImGui::InputTextMultiline(label, &v, {-FLT_MIN, ImGui::GetTextLineHeight() * 4})
                                   : (ImGui::SetNextItemWidth(-FLT_MIN), ImGui::InputText(label, &v));
    if (changed) ctx.editProjectSettings([&](edit::Project& p) { set(p, std::move(v)); });
}

class ProjectSettingsPanel final : public Panel {
public:
    ProjectSettingsPanel() : Panel("Project Settings", Slot::Floating) {}

    void draw(EditorContext& ctx) override {
        ImGui::SetNextWindowSize({640, 720}, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (!ctx.project) {
            ImGui::TextDisabled("No project open (File > New Project / Open Project).");
            return ImGui::End();
        }
        edit::Project& p = *ctx.project;
        if (ImGui::CollapsingHeader("Settings", ImGuiTreeNodeFlags_DefaultOpen)) settings(ctx, p);
        if (ImGui::CollapsingHeader("Contents", ImGuiTreeNodeFlags_DefaultOpen)) contents(ctx, p);
        ImGui::End();
    }

private:
    struct Level {
        std::string unit;
        size_t records = 0;
        bool unsaved = false;
        std::vector<std::string> problems;
    };
    struct Cache {
        std::optional<std::tuple<fs::path, size_t, size_t, bool, uint64_t, uint64_t, size_t>> key; // project, history, dirty, graphs, registry
        std::vector<Level> levels;
        std::vector<std::string> models, unused;
    } cache_;
    std::string startProblem_, startChecked_;

    void settings(EditorContext& ctx, edit::Project& p) {
        ImGui::TextDisabled("Applied now, written by File > Save%s", ctx.settingsDirty ? " (unsaved)" : "");
        ImGui::TextUnformatted("Name");
        textField(ctx, "##name", p.name(), [](edit::Project& q, std::string s) { q.setName(std::move(s)); });
        ImGui::TextUnformatted("Description");
        textField(ctx, "##description", p.details().description, [](edit::Project& q, std::string s) { q.details().description = std::move(s); }, true);
        ImGui::TextUnformatted("Author");
        textField(ctx, "##author", p.details().author, [](edit::Project& q, std::string s) { q.details().author = std::move(s); });
        ImGui::TextUnformatted("Version");
        ImGui::SetItemTooltip("Shown by the game launcher's Projects page and kept in a package (free text, e.g. 1.2).");
        {
            std::string ver = p.settings().value("version", std::string());
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##version", &ver))
                ctx.editProjectSettings([&](edit::Project& q) {
                    if (ver.empty()) q.settings().erase("version");
                    else q.settings()["version"] = ver;
                });
        }
        ImGui::TextUnformatted("Notes");
        textField(ctx, "##notes", p.details().notes, [](edit::Project& q, std::string s) { q.details().notes = std::move(s); }, true);

        ImGui::TextUnformatted("Start level");
        ImGui::SetItemTooltip("The unit ou-editor --project and the launcher's Open open (empty: the game's first level).");
        std::string start = p.settings().value("startLevel", std::string());
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##start", "unit name, e.g. thailand_a (empty: the game's first level)", &start))
            ctx.editProjectSettings([&](edit::Project& q) {
                if (start.empty()) q.settings().erase("startLevel");
                else q.settings()["startLevel"] = start;
            });
        if (start != startChecked_) // the game data lookup once per value, not every frame
            startChecked_ = start, startProblem_ = start.empty() || !ctx.originals || ctx.originals(start) ? "" : start + " is not a unit of the game data";
        if (!startProblem_.empty()) ImGui::TextColored(themeColour(Tone::Warning), "%s", startProblem_.c_str());

        ImGui::SeparatorText("Project");
        ImGui::Text("Directory: %s", p.dir().c_str());
        ctx.commands.button("file.install-to-game", ctx), ImGui::SameLine();
        ctx.commands.button("file.update-installed", ctx), ImGui::SameLine();
        ctx.commands.button("file.export-package", ctx);
        if (p.openedVersion() < edit::Project::kVersion)
            ImGui::Text("Format: version %d, upgraded to %d by the next Save", p.openedVersion(), edit::Project::kVersion);
        else
            ImGui::Text("Format: version %d", edit::Project::kVersion);
        std::error_code ec;
        if (const auto t = fs::last_write_time(p.dir() / "project.json", ec); !ec) {
            const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
            ImGui::Text("Last saved: %s%s", std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::floor<std::chrono::seconds>(sys)).c_str(),
                        ctx.dirty() ? " (unsaved changes since)" : "");
        } else {
            ImGui::TextUnformatted("Last saved: never");
        }
        ImGui::Text("Game directory: %s", p.gameDir().empty() ? "(not recorded)" : p.gameDir().c_str());
        if (ctx.gameDir.empty()) {
            ImGui::TextColored(themeColour(Tone::Warning), "The editor's game directory is unknown: the binding cannot be checked.");
        } else if (fs::path(p.gameDir()) == ctx.gameDir) {
            ImGui::TextColored(themeColour(Tone::Success), "Matches the game the editor runs.");
        } else {
            ImGui::TextColored(themeColour(Tone::Warning), "The editor runs %s, not this project's game.", ctx.gameDir.c_str());
            if (ImGui::Button("Bind to the editor's game directory"))
                ctx.editProjectSettings([&](edit::Project& q) { q.setGameDir(ctx.gameDir); });
            ImGui::SetItemTooltip("Records %s as the project's game (written by the next Save).", ctx.gameDir.c_str());
        }
    }

    void refresh(EditorContext& ctx, const edit::Project& p) {
        edit::AssetRegistry* r = registry(ctx);
        auto key = std::make_tuple(p.dir(), ctx.history.size(), ctx.history.position(), ctx.dirty(), p.graphsVersion(), p.animsVersion(), r ? r->entries.size() : 0);
        if (key == cache_.key) return;
        cache_ = {std::move(key), {}, {}, {}};
        for (const auto& [unit, d] : p.documents()) {
            Level l{unit, d.records(), false, {}};
            const fs::path file = p.dir() / "levels" / (unit + ".json");
            l.unsaved = fs::exists(file) ? fileText(file) != d.toJson() : !d.empty();
            if (ctx.originals)
                if (const auto u = ctx.originals(unit)) l.problems = d.validate(*u);
            cache_.levels.push_back(std::move(l));
        }
        if (r) {
            for (const auto& [k, e] : r->entries)
                if (e.kind == "model") cache_.models.push_back(k);
            cache_.unused = edit::unusedModels(*r, p);
        }
    }

    void contents(EditorContext& ctx, edit::Project& p) {
        refresh(ctx, p);
        const std::string blocked = ctx.editBlocked();
        ImGui::SeparatorText("Level documents");
        if (cache_.levels.empty()) ImGui::TextDisabled("None yet: an edit in a level makes its document.");
        else if (ImGui::BeginTable("##levels", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Unit");
            ImGui::TableSetupColumn("Overrides");
            ImGui::TableSetupColumn("State");
            ImGui::TableSetupColumn("Problems");
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();
            for (const Level& l : cache_.levels) {
                ImGui::PushID(l.unit.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::TextUnformatted(l.unit.c_str());
                ImGui::TableNextColumn(), ImGui::Text("%zu", l.records);
                ImGui::TableNextColumn(), ImGui::TextUnformatted(l.unsaved ? "unsaved" : "saved");
                ImGui::TableNextColumn();
                if (l.problems.empty()) ImGui::TextDisabled("none");
                else {
                    ImGui::TextColored(themeColour(Tone::Error), "%zu", l.problems.size());
                    std::string all;
                    for (const auto& pr : l.problems) all += pr + "\n";
                    ImGui::SetItemTooltip("%s", all.c_str());
                }
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(ctx.mode != Mode::Edit);
                if (ImGui::SmallButton("Open")) ctx.openLevel(l.unit);
                ImGui::EndDisabled();
                if (ctx.mode != Mode::Edit) ImGui::SetItemTooltip("Stop Play / Simulate first.");
                ImGui::SameLine();
                const std::string why = !blocked.empty() ? blocked : l.records == 0 ? "No overrides to revert." : "";
                ImGui::BeginDisabled(!why.empty());
                if (ImGui::SmallButton("Revert")) ctx.confirmRevertLevel(l.unit);
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("%s", why.empty() ? "Removes every override of this level (asks first; undoable)." : why.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        ImGui::SeparatorText("Event graphs");
        if (p.graphs().empty()) ImGui::TextDisabled("None (Event Graph panel).");
        for (const auto& [unit, g] : p.graphs()) ImGui::BulletText("%s", unit.c_str());

        ImGui::SeparatorText("Animation edits");
        if (p.animations().empty()) ImGui::TextDisabled("None (Animation panel, Edit mode).");
        for (const auto& [object, d] : p.animations())
            ImGui::BulletText("%s: %zu clip(s), %zu pattern edit(s)", object.c_str(), d.value("clips", nlohmann::json::array()).size(), d.value("patterns", nlohmann::json::array()).size());

        ImGui::SeparatorText("Imported meshes");
        if (cache_.models.empty()) ImGui::TextDisabled("None (Import / Export panel).");
        for (const auto& k : cache_.models) {
            const bool unused = std::ranges::find(cache_.unused, k) != cache_.unused.end();
            ImGui::BulletText("%s%s", k.c_str(), unused ? "  (placed nowhere)" : "");
        }
        const std::string why = ctx.mode != Mode::Edit ? "Stop Play / Simulate first." : cache_.unused.empty() ? "Every imported mesh is placed somewhere." : "";
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::Button("Delete Unused Meshes...")) ctx.confirmDeleteUnusedMeshes();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", why.empty() ? "Deletes the imported meshes no level places (asks first; cannot be undone)." : why.c_str());

        ImGui::SeparatorText("Layers");
        const auto layers = edit::layers(p.settings(), &p);
        if (layers.empty()) ImGui::TextDisabled("None (Organize panel).");
        for (const auto& l : layers) ImGui::BulletText("%s%s%s", l.name.c_str(), l.hidden ? "  hidden" : "", l.locked ? "  locked" : "");
    }
};

} // namespace

OU_EDITOR_PANEL(ProjectSettingsPanel, 3200);

} // namespace ou::editor
