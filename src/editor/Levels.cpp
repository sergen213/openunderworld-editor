#include "editor/Levels.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "edit/Arrange.hpp"
#include "edit/LevelFiles.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/RenderSettings.hpp"
#include "editor/Widgets.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;
constexpr int kPreviewW = 320, kPreviewH = 180;

struct Ppm {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
};

std::optional<Ppm> readPpm(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::string magic;
    Ppm out;
    int maxval = 0;
    if (!(in >> magic >> out.w >> out.h >> maxval) || magic != "P6" || maxval != 255 || out.w <= 0 || out.h <= 0) return std::nullopt;
    in.get();
    out.rgb.resize(size_t(out.w) * out.h * 3);
    if (!in.read(reinterpret_cast<char*>(out.rgb.data()), std::streamsize(out.rgb.size()))) return std::nullopt;
    return out;
}

bool writePpm(const fs::path& p, const Ppm& img) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    out << "P6\n" << img.w << " " << img.h << "\n255\n";
    out.write(reinterpret_cast<const char*>(img.rgb.data()), std::streamsize(img.rgb.size()));
    return bool(out);
}

fs::path previewFile(const EditorContext& ctx, const std::string& unit) { return ctx.project->dir() / ".cache" / "level-previews" / (unit + ".ppm"); }

json& levelSettings(EditorContext& ctx, const std::string& unit) { return ctx.project->settings()["levels"][unit]; }

std::string notes(EditorContext& ctx, const std::string& unit) {
    const json& s = ctx.project->settings();
    return s.contains("levels") && s["levels"].contains(unit) ? s["levels"][unit].value("notes", "") : "";
}

fs::path resolve(const EditorContext& ctx, const std::string& path) {
    const fs::path p(path);
    return p.is_absolute() || !ctx.project ? p : ctx.project->dir() / p;
}

// The box-filtered crop of `img` to the preview size.
Ppm scaled(const Ppm& img, std::array<int, 4> crop) {
    Ppm out{kPreviewW, kPreviewH, std::vector<uint8_t>(size_t(kPreviewW) * kPreviewH * 3)};
    const auto [cx, cy, cw, ch] = crop;
    for (int y = 0; y < kPreviewH; ++y)
        for (int x = 0; x < kPreviewW; ++x) {
            const int x0 = cx + x * cw / kPreviewW, x1 = std::max(x0 + 1, cx + (x + 1) * cw / kPreviewW);
            const int y0 = cy + y * ch / kPreviewH, y1 = std::max(y0 + 1, cy + (y + 1) * ch / kPreviewH);
            uint32_t sum[3] = {}, n = 0;
            for (int v = y0; v < y1; ++v)
                for (int u = x0; u < x1; ++u, ++n)
                    for (int c = 0; c < 3; ++c) sum[c] += img.rgb[(size_t(v) * img.w + u) * 3 + c];
            for (int c = 0; c < 3; ++c) out.rgb[(size_t(y) * kPreviewW + x) * 3 + c] = uint8_t(sum[c] / std::max(n, 1u));
        }
    return out;
}

void finishPreview(EditorContext& ctx, LevelServices& L) {
    auto& job = *L.preview;
    ctx.camera = job.camera, ctx.view = job.view, ctx.render.debugView = job.debugView;
    for (const auto& k : job.selection) ctx.selection.add(k);
    L.preview.reset();
}

// The preview capture, one step per frame: settle (streaming, LOD), screenshot, read it back, crop, cache.
void previewStep(EditorContext& ctx, LevelServices& L) {
    auto& job = *L.preview;
    const fs::path capture = previewFile(ctx, job.unit).replace_extension(".capture.ppm");
    if (job.stage == 0) {
        if (--job.frames > 0) return;
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        // the scene below the viewport's first text line
        job.crop = {ctx.viewportRect[0] * scale.x, (ctx.viewportRect[1] + 30) * scale.y, ctx.viewportRect[2] * scale.x, (ctx.viewportRect[3] - 30) * scale.y};
        std::error_code ec;
        fs::create_directories(capture.parent_path(), ec);
        fs::remove(capture, ec);
        ctx.host->screenshot(capture);
        job.stage = 1, job.frames = 60;
        return;
    }
    const auto img = fs::exists(capture) ? readPpm(capture) : std::nullopt;
    if (!img) {
        if (--job.frames <= 0) ctx.notify.warn("preview of " + job.unit + ": the screenshot did not arrive"), finishPreview(ctx, L);
        return;
    }
    const int x = std::clamp(int(job.crop[0]), 0, img->w - 1), y = std::clamp(int(job.crop[1]), 0, img->h - 1);
    const int w = std::clamp(int(job.crop[2]), 1, img->w - x), h = std::clamp(int(job.crop[3]), 1, img->h - y);
    if (!writePpm(previewFile(ctx, job.unit), scaled(*img, {x, y, w, h}))) ctx.notify.warn("preview of " + job.unit + ": could not write the cache");
    std::error_code ec;
    fs::remove(capture, ec);
    L.previewUnit.clear(); // reload the texture
    finishPreview(ctx, L);
}

// The selected level's preview as a texture (loaded from the cache when the unit changes); null when there is none.
ImTextureData* previewTexture(EditorContext& ctx, LevelServices& L, const std::string& unit) {
    if (!ctx.project) return nullptr;
    if (L.previewUnit != unit) {
        L.previewUnit = unit;
        const auto img = readPpm(previewFile(ctx, unit));
        if (!img || img->w != kPreviewW || img->h != kPreviewH) {
            L.previewUnit = unit + "\n"; // none: not looked for again until it changes
            return nullptr;
        }
        if (!L.previewTexture) {
            auto* t = IM_NEW(ImTextureData)();
            t->Create(ImTextureFormat_RGBA32, kPreviewW, kPreviewH);
            t->UseColors = true;
            ImGui::RegisterUserTexture(t);
            L.previewTexture.reset(t, [](ImTextureData* t) {
                if (ImGui::GetCurrentContext()) ImGui::UnregisterUserTexture(t);
                IM_DELETE(t);
            });
        }
        ImTextureData* t = L.previewTexture.get();
        for (int i = 0; i < kPreviewW * kPreviewH; ++i) {
            uint8_t* px = static_cast<uint8_t*>(t->GetPixelsAt(i % kPreviewW, i / kPreviewW));
            std::memcpy(px, &img->rgb[size_t(i) * 3], 3), px[3] = 255;
        }
        if (t->Status == ImTextureStatus_OK || t->Status == ImTextureStatus_WantUpdates) ImTextureDataQueueUpload(t, 0, 0, kPreviewW, kPreviewH);
    }
    return L.previewUnit == unit && L.previewTexture ? L.previewTexture.get() : nullptr;
}

std::string formatBytes(uint64_t b) {
    char buf[32];
    std::snprintf(buf, sizeof buf, b >= (1u << 20) ? "%.1f MB" : "%.0f KB", b >= (1u << 20) ? double(b) / (1 << 20) : double(b) / 1024);
    return buf;
}

void drawSegment(ImDrawList* dl, EditorContext& ctx, glm::vec3 a, glm::vec3 b, ImU32 col, float thick) {
    const auto p = ctx.toScreen(a), q = ctx.toScreen(b);
    if (p && q) dl->AddLine({p->x, p->y}, {q->x, q->y}, col, thick);
}

// The 12 edges of the world AABB; returns how many were drawn.
size_t drawBox(ImDrawList* dl, EditorContext& ctx, const std::array<glm::vec3, 2>& b, ImU32 col) {
    size_t n = 0;
    for (int e = 0; e < 12; ++e) { // edge e: along axis e / 4, the other two axes' corner bits e % 4
        const int axis = e / 4, o1 = (axis + 1) % 3, o2 = (axis + 2) % 3;
        glm::vec3 p = b[0], q;
        p[o1] = b[e & 1][o1], p[o2] = b[(e >> 1) & 1][o2];
        q = p, q[axis] = b[1][axis];
        const auto s = ctx.toScreen(p), t = ctx.toScreen(q);
        if (s && t) dl->AddLine({s->x, s->y}, {t->x, t->y}, col, 1.5f), ++n;
    }
    return n;
}

} // namespace

bool levelViewportTools(EditorContext& ctx, glm::vec2 at, glm::vec2 size, bool hovered) {
    auto& L = level(ctx);
    if (L.preview) previewStep(ctx, L);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    L.boundsLines = 0;
    if (L.showBounds && !L.preview)
        for (const auto& k : ctx.selection.keys())
            if (const edit::Instance* in = ctx.instances.find(k); in && in->bounds) {
                const auto& b = *in->bounds;
                L.boundsLines += drawBox(dl, ctx, b, IM_COL32(120, 220, 255, 230));
                if (const auto top = ctx.toScreen({(b[0].x + b[1].x) / 2, (b[0].y + b[1].y) / 2, b[1].z})) {
                    const glm::vec3 d = b[1] - b[0];
                    char t[96];
                    std::snprintf(t, sizeof t, "%.0f x %.0f x %.0f", d.x, d.y, d.z);
                    dl->AddText({top->x + 4, top->y - 16}, IM_COL32(120, 220, 255, 255), t);
                }
            }
    if (!L.measuring) return false;
    const ImVec2 m = ImGui::GetMousePos();
    dl->AddText({at.x + 8, at.y + size.y - 22}, IM_COL32(160, 255, 160, 255), "Measure: click points on surfaces (3rd point: angle; again: restart). Esc / right click: stop");
    bool took = false;
    if (hovered) {
        took = true;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (const auto ray = ctx.rayAt({m.x, m.y}))
                if (const auto hit = ctx.pickRay(*ray)) {
                    if (L.measurePoints.size() >= 3) L.measurePoints.clear();
                    L.measurePoints.push_back(hit->point);
                }
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            L.measuring = false;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) L.measuring = false;
    const auto& P = L.measurePoints;
    for (size_t i = 0; i < P.size(); ++i) {
        if (const auto s = ctx.toScreen(P[i])) dl->AddCircleFilled({s->x, s->y}, 4, IM_COL32(160, 255, 160, 255));
        if (i == 0) continue;
        drawSegment(dl, ctx, P[i - 1], P[i], IM_COL32(160, 255, 160, 255), 2);
        drawSegment(dl, ctx, P[i - 1], {P[i].x, P[i].y, P[i - 1].z}, IM_COL32(160, 255, 160, 110), 1); // the run
        const glm::vec3 seg[2] = {P[i - 1], P[i]};
        const auto r = edit::measure(seg);
        if (const auto s = ctx.toScreen((P[i - 1] + P[i]) * 0.5f)) {
            char t[128];
            std::snprintf(t, sizeof t, "%.1f  (rise %.1f, run %.1f, slope %.1f deg)", r.distance, r.height, r.horizontal, r.slopeDeg);
            dl->AddText({s->x + 6, s->y}, IM_COL32(200, 255, 200, 255), t);
        }
    }
    if (const auto r = edit::measure(P); r.angleDeg)
        if (const auto s = ctx.toScreen(P[1])) {
            char t[48];
            std::snprintf(t, sizeof t, "%.1f deg", *r.angleDeg);
            dl->AddText({s->x + 6, s->y - 18}, IM_COL32(255, 255, 160, 255), t);
        }
    return took;
}

std::string capturePreview(EditorContext& ctx) {
    if (!ctx.project) return "previews are cached in the project: open one";
    if (ctx.mode != Mode::Edit) return "Stop Play / Simulate first.";
    auto& L = level(ctx);
    if (L.preview) return "a preview is being captured";
    const auto& u = ctx.host->world->currentUnit();
    std::array<std::vector<float>, 3> axes; // instance origins per axis: the middle 80 % is framed (far markers aside)
    for (const auto& in : ctx.instances.all())
        if (in.key.unit == u.data.name)
            for (int a = 0; a < 3; ++a) axes[a].push_back(in.world[3][a]);
    if (axes[0].empty()) return u.data.name + " has no placed instances to frame";
    glm::vec3 lo, hi;
    for (int a = 0; a < 3; ++a) {
        auto& v = axes[a];
        std::ranges::sort(v);
        lo[a] = v[v.size() / 10], hi[a] = v[v.size() - 1 - v.size() / 10];
    }
    const glm::vec3 c = (lo + hi) * 0.5f;
    const float extent = std::max({hi.x - lo.x, hi.y - lo.y, 1500.0f});
    L.preview = LevelServices::PreviewJob{u.data.name, 0, 20, ctx.camera, ctx.selection.keys(), {}, ctx.view};
    ctx.selection.clear();
    L.preview->debugView = ctx.render.debugView;
    if (debugViewUnavailable(ctx, render::DebugView::Albedo).empty()) ctx.render.debugView = render::DebugView::Albedo; // a map: fog would hide it
    auto& v = ctx.view; // no editor overlays in the picture
    v.showMarkers = v.showTriggers = v.showLights = v.showWater = v.showPortals = false;
    ctx.camera.lookAt(c + glm::vec3(0, -0.3f * extent, 0.7f * extent), c); // from above, slightly from the south
    return "";
}

std::string saveVariant(EditorContext& ctx, const std::string& unit, const std::string& name) {
    if (!ctx.project || !ctx.edits) return "Open a project first.";
    if (name.empty() || name.find_first_of("/\\.") != std::string::npos) return "a variant name without / \\ or .";
    const json j = edit::levelFile(*ctx.edits, *ctx.project, unit, name);
    try {
        std::filesystem::create_directories(edit::variantPath(*ctx.project, name).parent_path());
        edit::writeAtomic(edit::variantPath(*ctx.project, name), j.dump(1));
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

std::string loadVariant(EditorContext& ctx, const std::string& name) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    return importLevelFile(ctx, edit::variantPath(*ctx.project, name).string());
}

std::string exportLevel(EditorContext& ctx, const std::string& unit, const std::string& path) {
    if (!ctx.project || !ctx.edits) return "Open a project first.";
    const fs::path p = resolve(ctx, path);
    try {
        if (p.has_parent_path()) fs::create_directories(p.parent_path());
        edit::writeAtomic(p, edit::levelFile(*ctx.edits, *ctx.project, unit, p.stem().stem().string()).dump(1));
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

std::string importLevelFile(EditorContext& ctx, const std::string& path) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    std::ifstream f(resolve(ctx, path));
    if (!f) return "cannot read " + resolve(ctx, path).string();
    const std::string text{std::istreambuf_iterator<char>(f), {}};
    const auto r = edit::importLevel(*ctx.edits, *ctx.project, text);
    return ctx.report(r) ? "" : r.error;
}

void levelsPanel(EditorContext& ctx) {
    auto& L = level(ctx, true);
    L.palette.poll();
    if (ImGui::Checkbox("Measure", &L.measuring)) L.measurePoints.clear();
    ImGui::SetItemTooltip("Click points in the viewport: distance, rise, run and slope per segment; three points: the angle.");
    ImGui::SameLine();
    ImGui::Checkbox("Bounds", &L.showBounds);
    ImGui::SetItemTooltip("The selected objects' bounds (collision, else render meshes) with their size.");
    if (const auto r = edit::measure(L.measurePoints); L.measurePoints.size() >= 2) {
        ImGui::SameLine();
        ImGui::Text("%.1f  rise %.1f  run %.1f  %.1f deg", r.distance, r.height, r.horizontal, r.slopeDeg);
        if (r.angleDeg) ImGui::SameLine(), ImGui::Text("angle %.1f deg", *r.angleDeg);
    }
    if (!L.palette.ready()) {
        ImGui::ProgressBar(L.palette.unitsTotal() ? float(L.palette.unitsDone()) / float(L.palette.unitsTotal()) : 0, {-1, 0}, "Scanning units");
        return;
    }
    static std::string search;
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "Search units", &search);
    const std::string current = ctx.host && ctx.host->world ? ctx.host->world->currentUnit().data.name : "";
    const float listH = ImGui::GetContentRegionAvail().y * 0.5f;
    if (ImGui::BeginTable("##levels", 9, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable, {0, listH})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* h : {"Unit", "Ch", "Size", "Intros", "IMFs", "Lights", "Portals", "Types", "Edited"}) ImGui::TableSetupColumn(h);
        ImGui::TableHeadersRow();
        for (const auto& u : L.palette.unitInfos()) {
            if (!matches(u.name, search)) continue;
            const edit::Document* d = ctx.project ? ctx.project->find(u.name) : nullptr;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string label = u.name + (u.name == current ? "  (open)" : "");
            if (ImGui::Selectable(label.c_str(), L.selectedLevel == u.name, ImGuiSelectableFlags_SpanAllColumns)) L.selectedLevel = u.name;
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ctx.mode == Mode::Edit) ctx.openLevel(u.name);
            ImGui::TableNextColumn(), ImGui::Text(u.chapter < 0 ? "-" : u.chapterStart ? "%d*" : "%d", u.chapter);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(formatBytes(u.bytes).c_str());
            for (const uint32_t v : {u.intros, u.imfs, u.lights, u.portals, u.objectTypes}) ImGui::TableNextColumn(), ImGui::Text("%u", v);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(d && !d->empty() ? "yes" : "");
        }
        ImGui::EndTable();
    }
    const edit::UnitInfo* u = L.palette.unitInfo(L.selectedLevel);
    if (!u) return ImGui::TextDisabled("Select a unit (double click opens it).");
    ImGui::SeparatorText(u->name.c_str());
    ImGui::BeginDisabled(ctx.mode != Mode::Edit);
    if (ImGui::Button("Open")) ctx.openLevel(u->name);
    ImGui::SetItemTooltip("%s", ctx.mode != Mode::Edit ? "Stop Play / Simulate first." : "Loads this unit as the current one.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(u->name != current || !ctx.project || L.preview.has_value());
    if (ImGui::Button("Capture preview"))
        if (const std::string why = capturePreview(ctx); !why.empty()) ctx.notify.warn(why);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", u->name != current ? "Open the unit first: the preview is a viewport capture." : !ctx.project ? "Previews are cached in the project: open one."
                                : L.preview ? "A preview capture is in progress."
                                            : "The open unit seen from above, cached in the project (.cache/level-previews).");
    if (ImTextureData* t = previewTexture(ctx, L, u->name)) ImGui::Image(t->GetTexRef(), {float(kPreviewW), float(kPreviewH)});
    else ImGui::TextDisabled("No preview yet.");
    ImGui::Text("Chapter %s%s, %s, %u intros, %u IMF placements, %u lights, %u object types", u->chapter < 0 ? "-" : std::to_string(u->chapter).c_str(),
                u->chapterStart ? " (starts here)" : "", formatBytes(u->bytes).c_str(), u->intros, u->imfs, u->lights, u->objectTypes);
    std::string next;
    for (const auto& n : u->neighbours) next += (next.empty() ? "" : ", ") + n;
    ImGui::TextWrapped("Portals to: %s", next.empty() ? "none" : next.c_str());
    if (!ctx.project) return ImGui::TextDisabled("Notes, variants, export and import need a project.");
    std::string text = notes(ctx, u->name);
    if (ImGui::InputTextMultiline("Notes", &text, {-1, 50})) levelSettings(ctx, u->name)["notes"] = text, ctx.settingsDirty = true;
    static std::string variant, path;
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("##variant", "variant name", &variant);
    ImGui::SameLine();
    ImGui::BeginDisabled(variant.empty());
    if (ImGui::Button("Save as variant"))
        if (const std::string why = saveVariant(ctx, u->name, variant); !why.empty()) ctx.notify.warn(why);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", variant.empty() ? "Type a variant name first."
                                                : "This unit's override set under a name (variants/<name>.ou-level.json): a duplicate of the level to load later.");
    for (const auto& v : edit::variants(*ctx.project, u->name)) {
        ImGui::PushID(v.c_str());
        ImGui::BulletText("%s", v.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Load"))
            if (const std::string why = loadVariant(ctx, v); !why.empty()) ctx.notify.warn(why);
        ImGui::SetItemTooltip("Replaces the unit's edits with the variant's (one undo step).");
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) std::filesystem::remove(edit::variantPath(*ctx.project, v));
        ImGui::PopID();
    }
    if (path.empty()) path = "exports/" + u->name + ".ou-level.json";
    ImGui::SetNextItemWidth(-160);
    ImGui::InputText("##path", &path);
    ImGui::SetItemTooltip("Project-relative or absolute.");
    ImGui::SameLine();
    if (ImGui::Button("Export"))
        if (const std::string why = exportLevel(ctx, u->name, path); !why.empty()) ctx.notify.warn(why);
    ImGui::SetItemTooltip("Writes the unit's override set and its resolved intros (JSON; the game data is not written).");
    ImGui::SameLine();
    if (ImGui::Button("Import"))
        if (const std::string why = importLevelFile(ctx, path); !why.empty()) ctx.notify.warn(why);
    ImGui::SetItemTooltip("Replaces that file's unit's edits in this project with the file's (one undo step).");
}

void registerLevelCommands(CommandRegistry& r) {
    r.add({"tools.measure", "Measure", "Tools", ImGuiKey_None, "Click points in the viewport: distance, height, slope, angle.", nullptr,
           [](EditorContext& c) { level(c).measuring = !level(c).measuring, level(c).measurePoints.clear(); }, [](EditorContext& c) { return level(c).measuring; }});
    r.add({"view.bounds", "Show Selection Bounds", "View", ImGuiKey_None, "The selected objects' bounding boxes and sizes.", nullptr,
           [](EditorContext& c) { level(c).showBounds = !level(c).showBounds; }, [](EditorContext& c) { return level(c).showBounds; }});
}

static std::optional<std::string> levelsTestStep(EditorContext& ctx, const std::string& d, const json& s) {
    const auto res = [](const std::string& why) { return std::optional(why); };
    auto& L = level(ctx, true);
    if (d == "measure") { // {"on"?, "clear"?, "point"? [world]}
        if (s.contains("on")) L.measuring = s["on"], L.measurePoints.clear();
        if (s.value("clear", false)) L.measurePoints.clear();
        if (s.contains("point")) L.measurePoints.push_back({s["point"][0].get<float>(), s["point"][1].get<float>(), s["point"][2].get<float>()});
        return res("");
    }
    if (d == "bounds") return L.showBounds = s.value("on", true), res("");
    if (d == "level-preview") return res(capturePreview(ctx));
    if (d == "level-select") return L.selectedLevel = s.at("unit"), res("");
    if (d == "level-variant") {
        if (s.contains("save")) return res(saveVariant(ctx, s.value("unit", ctx.host->world->currentUnit().data.name), s["save"]));
        if (s.contains("load")) return res(loadVariant(ctx, s["load"]));
        if (!ctx.project) return res("no project");
        return std::filesystem::remove(edit::variantPath(*ctx.project, s.at("remove"))) ? res("") : res("no variant");
    }
    if (d == "level-export") return res(exportLevel(ctx, s.value("unit", ctx.host->world->currentUnit().data.name), s.at("path")));
    if (d == "level-import") return res(importLevelFile(ctx, s.at("path")));
    if (d == "level-notes") {
        if (!ctx.project) return res("no project");
        levelSettings(ctx, s.at("unit"))["notes"] = s.at("text"), ctx.settingsDirty = true;
        return res("");
    }
    return std::nullopt;
}

static std::optional<json> levelsTestProbe(EditorContext& ctx, const std::string& n) {
    auto& L = level(ctx, true);
    if (n == "measure.points") return L.measurePoints.size();
    if (n == "measure.on") return L.measuring;
    if (n.starts_with("measure.")) {
        const auto r = edit::measure(L.measurePoints);
        const std::string f = n.substr(8);
        if (f == "distance") return r.distance;
        if (f == "height") return r.height;
        if (f == "horizontal") return r.horizontal;
        if (f == "slope") return r.slopeDeg;
        if (f == "angle") return r.angleDeg ? json(*r.angleDeg) : json();
    }
    if (n == "bounds.lines") return L.boundsLines;
    if (n.starts_with("bounds.size.")) { // the primary's world AABB size on axis 0..2
        const edit::Instance* in = ctx.selection.primary() ? ctx.instances.find(*ctx.selection.primary()) : nullptr;
        if (!in || !in->bounds) return json();
        const int a = n.back() - '0';
        return (*in->bounds)[1][a] - (*in->bounds)[0][a];
    }
    if (n == "levels.count") return L.palette.unitInfos().size();
    if (n.starts_with("levels.")) { // levels.<unit>.<field>
        const std::string rest = n.substr(7);
        const size_t dot = rest.rfind('.');
        const edit::UnitInfo* u = dot == std::string::npos ? nullptr : L.palette.unitInfo(rest.substr(0, dot));
        if (!u) return json();
        const std::string f = rest.substr(dot + 1);
        if (f == "bytes") return u->bytes;
        if (f == "chapter") return u->chapter;
        if (f == "chapterStart") return u->chapterStart;
        if (f == "intros") return u->intros;
        if (f == "imfs") return u->imfs;
        if (f == "lights") return u->lights;
        if (f == "portals") return u->portals;
        if (f == "types") return u->objectTypes;
        if (f == "neighbours") return u->neighbours.size();
        if (f == "notes") return ctx.project ? json(notes(ctx, u->name)) : json();
        return json();
    }
    if (n == "preview.busy") return L.preview.has_value();
    if (n == "preview.texture") return L.previewTexture && L.previewUnit == L.selectedLevel;
    if (n.starts_with("preview.") && ctx.project) { // preview.<unit>.exists|width|lit (pixels unlike the first)
        const std::string rest = n.substr(8);
        const size_t dot = rest.rfind('.');
        if (dot == std::string::npos) return json();
        const auto img = readPpm(previewFile(ctx, rest.substr(0, dot)));
        const std::string f = rest.substr(dot + 1);
        if (f == "exists") return img.has_value();
        if (!img) return json();
        if (f == "width") return img->w;
        if (f == "height") return img->h;
        if (f == "lit") {
            size_t lit = 0;
            for (size_t i = 3; i < img->rgb.size(); i += 3)
                lit += std::abs(int(img->rgb[i]) - img->rgb[0]) + std::abs(int(img->rgb[i + 1]) - img->rgb[1]) + std::abs(int(img->rgb[i + 2]) - img->rgb[2]) > 24;
            return lit;
        }
        return json();
    }
    if (n == "variants.count") return ctx.project ? json(edit::variants(*ctx.project).size()) : json();
    if (n.starts_with("levelfile:")) { // levelfile:<path>:<json pointer>[:size]
        const std::string rest = n.substr(10);
        const size_t c = rest.find(':');
        std::ifstream f(resolve(ctx, rest.substr(0, c)));
        const json j = json::parse(f, nullptr, false);
        if (j.is_discarded() || c == std::string::npos) return json();
        std::string ptr = rest.substr(c + 1);
        const bool size = ptr.ends_with(":size");
        if (size) ptr.resize(ptr.size() - 5);
        try {
            const json& v = j.at(json::json_pointer(ptr));
            return size ? json(v.size()) : json(v);
        } catch (const json::exception&) {
            return json();
        }
    }
    return std::nullopt;
}

const TestModuleRegistration kLevelsTests{{.name = "levels",
                                           .order = 900,
                                           .steps = {"measure", "bounds", "level-preview", "level-select", "level-variant",
                                                     "level-export", "level-import", "level-notes"},
                                           .step = levelsTestStep,
                                           .probe = levelsTestProbe}};

} // namespace ou::editor
