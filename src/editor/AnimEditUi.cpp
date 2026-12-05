#include "editor/AnimEditUi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui_stdlib.h>

#include "editor/Themes.hpp"

namespace ou::editor {

namespace ae = edit::animedit;

namespace {

constexpr ImU32 kChannelColour[9] = {IM_COL32(230, 90, 90, 255),  IM_COL32(110, 210, 110, 255), IM_COL32(100, 150, 240, 255),
                                     IM_COL32(200, 150, 90, 255), IM_COL32(170, 190, 90, 255),  IM_COL32(150, 120, 200, 255),
                                     IM_COL32(240, 120, 120, 255), IM_COL32(130, 230, 130, 255), IM_COL32(120, 170, 250, 255)};

void diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 fill, ImU32 line = 0) {
    const ImVec2 p[4] = {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}};
    dl->AddConvexPolyFilled(p, 4, fill);
    if (line) dl->AddPolyline(p, 4, line, 1.0f, ImDrawFlags_Closed);
}

// Has the (segment, channel) track a key at `k`: non-empty, and the value changes there (or it is the first key).
bool keyed(const anim::Clip& c, size_t seg, int ch, uint32_t k) {
    if (seg >= c.tracks.size()) return false;
    const auto& t = c.tracks[seg][size_t(ch)];
    if (t.empty() || k >= t.size()) return false;
    return k == 0 || t[k] != t[k - 1];
}

std::string boneLabel(const scene::Skeleton* sk, size_t i) {
    char b[48];
    std::snprintf(b, sizeof b, "bone %zu%s", i, sk && sk->bones[i].parent < 0 ? " (root)" : "");
    return b;
}

} // namespace

// ---- toolbar ---------------------------------------------------------------------------------------------------------

void AnimEditUi::toolbar(EditorContext& ctx) {
    AnimEditor& ed = ctx.animEdit;
    const std::string why = ed.why(ctx);
    ImGui::Checkbox("Edit mode", &ed.editMode);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Edit the selected clip: dope sheet, curves, pose handles, clip tools, import / export.\n"
                          "Edits are saved with the project (animations/<object>.json), are undoable, and show at once on the\n"
                          "preview, on script objects and, from the next Play / Simulate, on Lara and the enemies.");
    if (!ed.editMode) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(!ctx.history.canUndo());
    if (ImGui::Button("Undo")) ctx.commands.execute("edit.undo", ctx);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!ctx.history.canRedo());
    if (ImGui::Button("Redo")) ctx.commands.execute("edit.redo", ctx);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!ctx.project || !ctx.dirty());
    if (ImGui::Button("Apply (save project)")) ctx.commands.execute("file.save", ctx);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const edit::ClipInfo* ci = ctx.anim.clip();
    ImGui::BeginDisabled(!ci || !ctx.anim.isEdited(*ci) || !why.empty());
    if (ImGui::Button("Revert clip")) run(ed.revertClip(ctx));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ctx.dirty()) ImGui::TextColored(themeColour(Tone::Warning), "unsaved changes");
    else if (ctx.project) ImGui::TextDisabled("saved");
    if (!why.empty()) ImGui::TextColored(themeColour(Tone::Warning), "Cannot edit: %s", why.c_str());
    if (!error.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", error.c_str());
}

// ---- dope sheet ------------------------------------------------------------------------------------------------------

void AnimEditUi::dopeSheet(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = a.clip();
    if (!ci || !ci->clip) return ImGui::TextDisabled("No clip.");
    const anim::Clip& clip = *ci->clip;
    const scene::Skeleton* sk = a.data()->skel();
    const size_t segs = sk ? sk->bones.size() : clip.tracks.size();
    ImGui::SetNextItemWidth(120);
    ImGui::SliderFloat("##dz", &dopeZoom_, 3.0f, 30.0f, "%.0f px / key");
    ImGui::SameLine();
    if (ImGui::SmallButton("Expand all")) for (size_t s = 0; s < segs; ++s) expanded_.insert(int(s));
    ImGui::SameLine();
    if (ImGui::SmallButton("Collapse")) expanded_.clear();
    ImGui::SameLine();
    const auto [f, l] = ed.range(ctx);
    ImGui::TextDisabled("keys %u..%u of %u, current %u (click: select, shift: extend, drag: box select, drag a selection: move)", f, l, clip.keyCount, ed.currentKey(ctx));

    struct Row { int seg, ch; }; // ch -1: the bone's summary row
    std::vector<Row> rows;
    for (size_t s = 0; s < segs; ++s) {
        rows.push_back({int(s), -1});
        if (expanded_.contains(int(s))) for (int ch = 0; ch < 9; ++ch) rows.push_back({int(s), ch});
    }
    const float rowH = 16, labelW = 140, rulerH = 18, cell = dopeZoom_;
    ImGui::BeginChild("##dope", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float gridX = origin.x + labelW, gridY = origin.y + rulerH;
    const ImVec2 size(labelW + float(clip.keyCount) * cell + 24, rulerH + float(rows.size()) * rowH);
    ImGui::InvisibleButton("##grid", size, ImGuiButtonFlags_MouseButtonLeft);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 clipMin = ImGui::GetWindowPos(), clipMax(clipMin.x + ImGui::GetWindowWidth(), clipMin.y + ImGui::GetWindowHeight());
    const float scrollX = ImGui::GetScrollX();
    const ImGuiIO& io = ImGui::GetIO();
    const auto keyAt = [&](float x) { return int(std::floor((x - gridX) / cell)); };
    const auto rowAt = [&](float y) { return int(std::floor((y - gridY) / rowH)); };
    const int firstRow = std::max(0, int((clipMin.y - gridY) / rowH) - 1), lastRow = std::min(int(rows.size()) - 1, int((clipMax.y - gridY) / rowH) + 1);
    const int firstKey = std::max(0, keyAt(clipMin.x + labelW + scrollX) - 1), lastKey = std::min(int(clip.keyCount) - 1, keyAt(clipMax.x) + 1);
    const auto selectedRow = [&](const Row& r) { return ed.rows.empty() || ed.rows.contains({r.seg, r.ch}) || ed.rows.contains({r.seg, -1}); };

    // selection band, rows, keys
    for (int i = firstRow; i <= lastRow; ++i) {
        const float y = gridY + float(i) * rowH;
        const Row& r = rows[size_t(i)];
        dl->AddRectFilled({gridX, y}, {origin.x + size.x, y + rowH}, r.ch < 0 ? IM_COL32(60, 60, 70, 110) : IM_COL32(35, 35, 40, 70));
        if (ed.hasRange && selectedRow(r))
            dl->AddRectFilled({gridX + float(f) * cell, y}, {gridX + float(l + 1) * cell, y + rowH}, IM_COL32(90, 140, 255, 60));
        for (int k = firstKey; k <= lastKey; ++k) {
            bool has = false;
            ImU32 col = IM_COL32(220, 220, 220, 255);
            if (r.ch < 0) {
                for (int ch = 0; ch < 9 && !has; ++ch) has = keyed(clip, size_t(r.seg), ch, uint32_t(k));
            } else {
                has = keyed(clip, size_t(r.seg), r.ch, uint32_t(k)), col = kChannelColour[r.ch];
            }
            if (!has) continue;
            const bool sel = ed.hasRange && uint32_t(k) >= f && uint32_t(k) <= l && selectedRow(r);
            diamond(dl, {gridX + (float(k) + 0.5f) * cell, y + rowH * 0.5f}, std::min(rowH * 0.32f, cell * 0.45f), sel ? IM_COL32(255, 210, 60, 255) : col, IM_COL32(0, 0, 0, 160));
        }
    }
    // ruler, playhead
    dl->AddRectFilled({gridX, origin.y}, {origin.x + size.x, gridY}, IM_COL32(45, 45, 52, 255));
    const int every = cell >= 20 ? 1 : cell >= 10 ? 5 : 10;
    for (int k = firstKey; k <= lastKey; ++k) {
        const float x = gridX + float(k) * cell;
        dl->AddLine({x, gridY - (k % every == 0 ? 8.0f : 3.0f)}, {x, gridY}, IM_COL32(160, 160, 160, 255));
        if (k % every == 0) {
            char b[16];
            std::snprintf(b, sizeof b, "%d", k);
            dl->AddText({x + 2, origin.y}, IM_COL32(190, 190, 190, 255), b);
        }
    }
    const float playX = gridX + (float(ed.currentKey(ctx)) + 0.5f) * cell;
    dl->AddLine({playX, origin.y}, {playX, gridY + float(rows.size()) * rowH}, IM_COL32(255, 70, 70, 220), 1.5f);
    // labels pinned to the left edge
    dl->AddRectFilled({origin.x + scrollX, origin.y}, {origin.x + scrollX + labelW, origin.y + size.y}, IM_COL32(30, 30, 34, 255));
    for (int i = firstRow; i <= lastRow; ++i) {
        const Row& r = rows[size_t(i)];
        const float y = gridY + float(i) * rowH;
        char b[64];
        if (r.ch < 0) std::snprintf(b, sizeof b, "%s %s", expanded_.contains(r.seg) ? "v" : ">", boneLabel(sk, size_t(r.seg)).c_str());
        else std::snprintf(b, sizeof b, "    %s", ae::channelName(r.ch));
        dl->AddText({origin.x + scrollX + 4, y + 1}, r.ch < 0 ? (r.seg == ed.bone ? IM_COL32(255, 120, 120, 255) : IM_COL32(230, 230, 230, 255)) : kChannelColour[r.ch], b);
    }

    // interaction
    const ImVec2 mouse = io.MousePos;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const int row = rowAt(mouse.y);
        if (mouse.x < gridX + scrollX && row >= 0 && row < int(rows.size())) { // a label: select the bone, the arrow toggles the rows
            ed.bone = rows[size_t(row)].seg;
            if (rows[size_t(row)].ch < 0 && mouse.x < origin.x + scrollX + 16 && !expanded_.erase(rows[size_t(row)].seg)) expanded_.insert(rows[size_t(row)].seg);
        } else if (mouse.y < gridY) { // the ruler scrubs
            a.playing = false;
            a.setTime(double(std::clamp(keyAt(mouse.x), 0, int(clip.keyCount) - 1)) * a.frameStep());
        } else if (mouse.x >= gridX && row >= 0 && row < int(rows.size())) {
            const int k = std::clamp(keyAt(mouse.x), 0, int(clip.keyCount) - 1);
            const bool onSelection = ed.hasRange && uint32_t(k) >= f && uint32_t(k) <= l && selectedRow(rows[size_t(row)]);
            if (io.KeyShift && ed.hasRange) ed.selectKeys(uint32_t(k), uint32_t(k), true);
            else if (onSelection) moving_ = true, moveAnchor_ = k, moveDelta_ = 0;
            else boxing_ = true, boxStart_ = mouse;
            if (!io.KeyShift && !onSelection) ed.hasRange = false;
            ed.bone = rows[size_t(row)].seg;
            a.playing = false, a.setTime(double(k) * a.frameStep());
        }
    }
    if (active && boxing_) {
        dl->AddRect(boxStart_, mouse, IM_COL32(120, 170, 255, 255));
        dl->AddRectFilled(boxStart_, mouse, IM_COL32(120, 170, 255, 40));
    }
    if (active && moving_) {
        moveDelta_ = keyAt(mouse.x) - moveAnchor_;
        dl->AddRect({gridX + float(int(f) + moveDelta_) * cell, gridY}, {gridX + float(int(l) + 1 + moveDelta_) * cell, gridY + float(rows.size()) * rowH}, IM_COL32(255, 210, 60, 255));
    }
    if (!active && (boxing_ || moving_)) {
        if (boxing_) {
            const int k0 = std::clamp(keyAt(std::min(boxStart_.x, mouse.x)), 0, int(clip.keyCount) - 1), k1 = std::clamp(keyAt(std::max(boxStart_.x, mouse.x)), 0, int(clip.keyCount) - 1);
            const int r0 = std::clamp(rowAt(std::min(boxStart_.y, mouse.y)), 0, int(rows.size()) - 1), r1 = std::clamp(rowAt(std::max(boxStart_.y, mouse.y)), 0, int(rows.size()) - 1);
            ed.selectKeys(uint32_t(k0), uint32_t(k1), io.KeyShift);
            ed.rows.clear();
            if (r0 != 0 || r1 != int(rows.size()) - 1)
                for (int i = r0; i <= r1; ++i) ed.rows.insert({rows[size_t(i)].seg, rows[size_t(i)].ch});
        } else if (moveDelta_ != 0) {
            run(ed.moveKeys(ctx, moveDelta_));
        }
        boxing_ = moving_ = false;
    }
    ImGui::EndChild();
}

// ---- curves ----------------------------------------------------------------------------------------------------------

void AnimEditUi::curves(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = a.clip();
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    if (!ci || !ci->clip || !sk) return ImGui::TextDisabled("No clip.");
    if (ed.bone < 0 || size_t(ed.bone) >= sk->bones.size()) return ImGui::TextDisabled("Pick a bone: the dope sheet's labels, the Bones tab or a bone in the preview.");
    const anim::Clip& clip = *ci->clip;
    const size_t seg = size_t(ed.bone);
    ImGui::Text("%s", boneLabel(sk, seg).c_str());
    ImGui::SameLine();
    ImGui::RadioButton("Rotation (Euler degrees)", &curveGroup_, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Translation", &curveGroup_, 1);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderFloat("##zy", &curveZoomY_, 0.2f, 5.0f, "y x%.1f");
    // the curves: rotations as Euler degrees unwrapped across keys (axis-angle stays what the clip stores)
    const uint32_t n = clip.keyCount;
    std::array<std::vector<float>, 3> v;
    glm::vec3 prevE(0);
    for (uint32_t k = 0; k < n; ++k) {
        glm::vec3 e = curveGroup_ == 0 ? ae::eulerDeg(ae::rotationAt(clip, sk, seg, k)) : ae::translationAt(clip, sk, seg, k);
        if (curveGroup_ == 0 && k > 0)
            for (int i = 0; i < 3; ++i) e[i] += 360.0f * std::round((prevE[i] - e[i]) / 360.0f);
        prevE = e;
        for (int i = 0; i < 3; ++i) v[size_t(i)].push_back(e[i]);
    }
    float lo = 1e30f, hi = -1e30f;
    for (const auto& c : v)
        for (const float x : c) lo = std::min(lo, x), hi = std::max(hi, x);
    if (!(hi > lo)) lo -= 1, hi += 1;
    const float mid = 0.5f * (lo + hi), half = 0.55f * (hi - lo) / curveZoomY_;
    lo = mid - half, hi = mid + half;
    ImGui::BeginChild("##curves", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    const float cellW = std::max(dopeZoom_, 4.0f), plotH = std::max(ImGui::GetContentRegionAvail().y - 14, 120.0f), x0 = 40;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##plot", ImVec2(x0 + float(n) * cellW + 20, plotH));
    const bool active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto sx = [&](uint32_t k) { return origin.x + x0 + (float(k) + 0.5f) * cellW; };
    const auto sy = [&](float val) { return origin.y + plotH - (val - lo) / (hi - lo) * plotH; };
    dl->AddRectFilled({origin.x + x0, origin.y}, {origin.x + x0 + float(n) * cellW, origin.y + plotH}, IM_COL32(25, 25, 30, 255));
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", hi);
    dl->AddText({origin.x + ImGui::GetScrollX() + 2, origin.y}, IM_COL32(180, 180, 180, 255), b);
    std::snprintf(b, sizeof b, "%.1f", lo);
    dl->AddText({origin.x + ImGui::GetScrollX() + 2, origin.y + plotH - 14}, IM_COL32(180, 180, 180, 255), b);
    if (lo < 0 && hi > 0) dl->AddLine({origin.x + x0, sy(0)}, {origin.x + x0 + float(n) * cellW, sy(0)}, IM_COL32(90, 90, 90, 255));
    const auto [f, l] = ed.range(ctx);
    if (ed.hasRange) dl->AddRectFilled({sx(f) - cellW * 0.5f, origin.y}, {sx(l) + cellW * 0.5f, origin.y + plotH}, IM_COL32(90, 140, 255, 40));
    const float playX = sx(ed.currentKey(ctx));
    dl->AddLine({playX, origin.y}, {playX, origin.y + plotH}, IM_COL32(255, 70, 70, 200));
    const ImGuiIO& io = ImGui::GetIO();
    int hoverKey = -1, hoverAxis = -1;
    float best = 8.0f;
    for (int i = 0; i < 3; ++i) {
        const ImU32 col = kChannelColour[(curveGroup_ == 0 ? 0 : 6) + i];
        for (uint32_t k = 0; k < n; ++k) {
            if (k > 0) dl->AddLine({sx(k - 1), sy(v[size_t(i)][k - 1])}, {sx(k), sy(v[size_t(i)][k])}, col, 1.5f);
            const float d = std::hypot(io.MousePos.x - sx(k), io.MousePos.y - sy(v[size_t(i)][k]));
            if (d < best) best = d, hoverKey = int(k), hoverAxis = i;
        }
    }
    for (int i = 0; i < 3; ++i)
        for (uint32_t k = 0; k < n; ++k) {
            const bool hot = int(k) == hoverKey && i == hoverAxis;
            if (cellW >= 6 || hot) dl->AddCircleFilled({sx(k), sy(v[size_t(i)][k])}, hot ? 5.0f : 2.5f, kChannelColour[(curveGroup_ == 0 ? 0 : 6) + i]);
        }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hoverKey >= 0) {
            curveDragKey_ = hoverKey, curveDragAxis_ = hoverAxis;
            a.playing = false, a.setTime(double(hoverKey) * a.frameStep());
            if (!(ed.hasRange && uint32_t(hoverKey) >= f && uint32_t(hoverKey) <= l)) ed.selectKeys(uint32_t(hoverKey), uint32_t(hoverKey));
            ed.beginDrag(ctx);
        } else {
            const int k = std::clamp(int(std::floor((io.MousePos.x - origin.x - x0) / cellW)), 0, int(n) - 1);
            a.playing = false, a.setTime(double(k) * a.frameStep());
        }
    }
    if (active && curveDragKey_ >= 0) {
        const float want = lo + (origin.y + plotH - io.MousePos.y) / plotH * (hi - lo);
        const float delta = want - v[size_t(curveDragAxis_)][size_t(curveDragKey_)];
        if (std::abs(delta) > 1e-4f) {
            const auto [fs, ls] = ed.hasRange ? std::pair(f, l) : std::pair(uint32_t(curveDragKey_), uint32_t(curveDragKey_));
            for (uint32_t k = fs; k <= ls && k < n; ++k) { // the selection moves together
                const float target = v[size_t(curveDragAxis_)][k] + delta;
                if (curveGroup_ == 0) {
                    glm::vec3 e(v[0][k], v[1][k], v[2][k]);
                    e[curveDragAxis_] = target;
                    run(ed.setBoneEuler(ctx, seg, k, e, ed.dragKey()));
                } else {
                    run(ed.setValue(ctx, seg, 6 + curveDragAxis_, k, target, ed.dragKey()));
                }
            }
        }
    }
    if (!active && curveDragKey_ >= 0) curveDragKey_ = -1, ed.endDrag(ctx);
    ImGui::EndChild();
}

// ---- pose fields -----------------------------------------------------------------------------------------------------

void AnimEditUi::pose(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = a.clip();
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    if (!ci || !ci->clip || !sk) return ImGui::TextDisabled("No clip.");
    ImGui::SetNextItemWidth(100);
    int bone = ed.bone;
    if (ImGui::InputInt("Bone", &bone)) ed.bone = std::clamp(bone, -1, int(sk->bones.size()) - 1);
    ImGui::SameLine();
    ImGui::TextDisabled("(click a bone in the preview, the dope sheet or the Bones tab)");
    if (ed.bone < 0) return ImGui::TextDisabled("No bone is selected.");
    const size_t seg = size_t(ed.bone);
    const uint32_t key = ed.currentKey(ctx);
    ImGui::Text("%s at key %u (%.3f s)", boneLabel(sk, seg).c_str(), key, double(key) * a.frameStep());
    const glm::vec3 eul = ae::eulerDeg(ae::rotationAt(*ci->clip, sk, seg, key)), trans = ae::translationAt(*ci->clip, sk, seg, key);
    glm::vec3 e = eul, t = trans;
    ImGui::SetNextItemWidth(-60);
    const bool re = ImGui::DragFloat3("Rotation (deg)", &e.x, 0.25f, -360.0f, 360.0f, "%.2f");
    if (ImGui::IsItemActivated()) ed.beginDrag(ctx);
    if (re) run(ed.setBoneEuler(ctx, seg, key, e, ed.dragKey()));
    if (ImGui::IsItemDeactivated()) ed.endDrag(ctx);
    ImGui::SetNextItemWidth(-60);
    const bool te = ImGui::DragFloat3("Translation", &t.x, 0.5f, -1e6f, 1e6f, "%.2f");
    if (ImGui::IsItemActivated()) ed.beginDrag(ctx);
    if (te) run(ed.setBoneTranslation(ctx, seg, key, t, ed.dragKey()));
    if (ImGui::IsItemDeactivated()) ed.endDrag(ctx);
    const glm::vec3 av = ae::rotationAt(*ci->clip, sk, seg, key);
    ImGui::TextDisabled("stored as axis-angle (%.4f, %.4f, %.4f), %.1f degrees", av.x, av.y, av.z, glm::degrees(glm::length(av)));
    ImGui::SeparatorText("Pose handles (in the preview)");
    int h = int(ed.handle);
    ImGui::RadioButton("Off", &h, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Rotate", &h, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Move", &h, 2);
    ed.handle = AnimEditor::Handle(h);
    ImGui::SameLine();
    ImGui::Checkbox("Model axes", &ed.worldAxes);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: the handles' axes follow the bone's parent");
    ImGui::SeparatorText("Onion skin");
    ImGui::Checkbox("Ghost the neighbouring keys in the preview", &ed.onion);
    ImGui::BeginDisabled(!ed.onion);
    ImGui::SetNextItemWidth(80);
    ImGui::InputInt("keys before", &ed.onionBefore);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::InputInt("keys after", &ed.onionAfter);
    ed.onionBefore = std::clamp(ed.onionBefore, 0, 30), ed.onionAfter = std::clamp(ed.onionAfter, 0, 30);
    ImGui::EndDisabled();
}

// ---- clip tools ------------------------------------------------------------------------------------------------------

void AnimEditUi::tools(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = a.clip();
    if (!ci || !ci->clip) return ImGui::TextDisabled("No clip.");
    const auto [f, l] = ed.range(ctx);
    ImGui::Text("%s: %u keys x %u units (%.3f s). Selection: keys %u..%u%s", ci->name.c_str(), ci->clip->keyCount, ci->clip->timePerKey, ci->clip->durationSeconds(), f, l, ed.hasRange ? "" : " (the current key)");
    ImGui::SeparatorText("Keys");
    ImGui::SetNextItemWidth(60);
    ImGui::InputInt("##ic", &insertCount_, 0);
    ImGui::SameLine();
    if (ImGui::Button("Insert keys after current")) run(ed.insertKeys(ctx, uint32_t(std::max(insertCount_, 1))));
    if (ImGui::Button("Delete selected")) run(ed.deleteKeys(ctx));
    ImGui::SameLine();
    if (ImGui::Button("Duplicate selected")) run(ed.duplicateKeys(ctx));
    ImGui::SameLine();
    if (ImGui::Button("Move earlier")) run(ed.moveKeys(ctx, -1));
    ImGui::SameLine();
    if (ImGui::Button("Move later")) run(ed.moveKeys(ctx, 1));
    ImGui::SetNextItemWidth(60);
    ImGui::InputInt("##nk", &newKeyCount_, 0);
    ImGui::SameLine();
    if (ImGui::Button("Stretch selection to N keys")) run(ed.scaleKeys(ctx, uint32_t(std::max(newKeyCount_, 1))));
    ImGui::SameLine();
    if (ImGui::Button("Resample clip to N keys")) run(ed.retime(ctx, uint32_t(std::max(newKeyCount_, 2))));
    if (ImGui::Button("Trim to selection")) run(ed.trim(ctx));
    ImGui::SameLine();
    if (ImGui::Button("Copy keys")) run(ed.copyKeys(ctx));
    ImGui::SameLine();
    ImGui::BeginDisabled(!ed.hasKeyClipboard());
    if (ImGui::Button("Paste at current")) run(ed.pasteKeys(ctx, false));
    ImGui::SameLine();
    if (ImGui::Button("Paste (insert)")) run(ed.pasteKeys(ctx, true));
    ImGui::EndDisabled();
    ImGui::SeparatorText("Whole clip");
    ImGui::SetNextItemWidth(80);
    speedUnits_ = ci->clip->timePerKey ? speedUnits_ : 100;
    ImGui::InputInt("units per key", &speedUnits_, 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("1/3000 s per key: 100 = one 30 Hz frame, 200 = half speed");
    ImGui::SameLine();
    if (ImGui::Button("Set speed")) run(ed.setSpeed(ctx, uint16_t(std::clamp(speedUnits_, 1, 65535))));
    if (ImGui::Button("Reverse")) run(ed.reverse(ctx));
    ImGui::SameLine();
    if (ImGui::Button("Mirror left / right")) run(ed.mirror(ctx));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(50);
    ImGui::InputInt("##lb", &blendKeys_, 0);
    ImGui::SameLine();
    if (ImGui::Button("Loop-blend (make cyclic)")) run(ed.loopBlend(ctx, uint32_t(std::max(blendKeys_, 1))));
    ImGui::SeparatorText("Root motion");
    ImGui::SetNextItemWidth(70);
    ImGui::DragFloat("x", &rootFactor_, 0.01f, -10.0f, 10.0f, "%.2f");
    for (int i = 0; i < 3; ++i) {
        ImGui::SameLine();
        ImGui::Checkbox(i == 0 ? "X" : i == 1 ? "Y" : "Z", &rootAxes_[i]);
    }
    const unsigned axes = (rootAxes_[0] ? 1u : 0u) | (rootAxes_[1] ? 2u : 0u) | (rootAxes_[2] ? 4u : 0u);
    ImGui::SameLine();
    if (ImGui::Button("Scale")) run(ed.rootMotionScale(ctx, rootFactor_, axes));
    ImGui::SameLine();
    if (ImGui::Button("Zero")) run(ed.rootMotionZero(ctx, axes));
    ImGui::SeparatorText("Clips");
    ImGui::SetNextItemWidth(160);
    ImGui::InputText("##nn", &newName_);
    ImGui::SameLine();
    if (ImGui::Button("Duplicate clip as")) run(ed.duplicateClip(ctx, newName_));
    ImGui::SameLine();
    if (ImGui::Button("Copy clip")) run(ed.copyClip(ctx));
    ImGui::SameLine();
    ImGui::BeginDisabled(!ed.hasClipClipboard());
    if (ImGui::Button("Paste clip as new")) run(ed.pasteClip(ctx, newName_));
    ImGui::EndDisabled();
    const bool added = a.isAdded(*ci);
    ImGui::BeginDisabled(!added);
    ImGui::SetNextItemWidth(160);
    ImGui::InputText("##rn", &renameTo_);
    ImGui::SameLine();
    if (ImGui::Button("Rename")) run(ed.renameClip(ctx, renameTo_));
    ImGui::SameLine();
    if (ImGui::Button("Delete clip")) run(ed.deleteClip(ctx));
    ImGui::EndDisabled();
    if (!added && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Only clips this project added: retail clips are reverted, not deleted.");
    ImGui::BeginDisabled(!a.isEdited(*ci) || added);
    if (ImGui::Button("Revert this clip to the game's")) run(ed.revertClip(ctx));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(a.edits().empty());
    if (ImGui::Button("Revert every edit of this object")) run(ed.revertObject(ctx));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%zu edited clip(s), %zu pattern edit(s) in %s", a.edits().clips.size(), a.edits().patterns.size(), a.data()->object.c_str());
    ImGui::SeparatorText("Play it");
    const bool playing = ctx.mode != Mode::Edit;
    ImGui::BeginDisabled(!playing || !a.subject() || a.subject()->kind != AnimWorkbench::Kind::Lara);
    if (ImGui::Button("Play on Lara now")) {
        if (!ctx.host->world->playLaraClip(ci->name, false)) error = "Lara's library has no clip '" + ci->name + "'";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled(playing ? "Lara plays the clip (the Play / Simulate world loaded the edit)." : "Play or Simulate loads the edits into the world; Lara's clip can then be played here.");
}

// ---- events and patterns ---------------------------------------------------------------------------------------------

void AnimEditUi::eventsAndPatterns(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = a.clip();
    if (!ci || !ci->clip) return ImGui::TextDisabled("No clip.");
    ImGui::SeparatorText("Command events (frame, command, parameter)");
    auto events = ci->events;
    bool changed = false;
    int remove = -1;
    for (size_t i = 0; i < events.size(); ++i) {
        ImGui::PushID(int(i));
        ImGui::SetNextItemWidth(70);
        changed |= ImGui::InputInt("frame", &events[i][2], 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        changed |= ImGui::InputInt("command", &events[i][0], 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        changed |= ImGui::InputInt("param", &events[i][1], 0);
        ImGui::SameLine();
        if (ImGui::SmallButton("go")) a.playing = false, a.setTime(events[i][2] / 30.0);
        ImGui::SameLine();
        if (ImGui::SmallButton("remove")) remove = int(i);
        ImGui::PopID();
    }
    if (ImGui::Button("Add event at the current frame")) {
        events.push_back({0, 0, int(std::lround(a.time * 30.0))});
        changed = true;
    }
    if (remove >= 0) events.erase(events.begin() + remove), changed = true;
    if (changed && ImGui::GetIO().WantTextInput == false) {
        // text fields commit on Enter / focus loss: InputInt fires per edit, which is one undo step per keystroke at worst
        run(ed.setEvents(ctx, events));
    } else if (changed) {
        run(ed.setEvents(ctx, events));
    }
    ImGui::TextDisabled("Records the game reads at those frames (tru.exe 0x716F30); effect and sound records stay as they are.");
    ImGui::SeparatorText("Anim patterns naming this clip");
    const auto& patterns = a.data()->patterns;
    for (const size_t p : ci->patterns) {
        const auto& ap = patterns[p];
        ImGui::PushID(int(p));
        const bool open = patternIndex_ == int(p);
        if (ImGui::Selectable(("pattern #" + std::to_string(p) + (open ? " (editing)" : "")).c_str(), open)) patternIndex_ = int(p), patternFor_ = -2;
        ImGui::SameLine();
        ImGui::TextDisabled("rate %.3f, %s, blend %u", ap.rate, ap.mode == 2 ? "loop" : "once", ap.blend);
        ImGui::PopID();
    }
    if (ci->patterns.empty()) ImGui::TextDisabled("none");
    if (ImGui::Button("New pattern with this clip")) {
        anim::AnimPattern np;
        np.anims = {uint16_t(std::max(ci->listIndex, 0))};
        np.rate = 1.0f, np.mode = 2, np.nextBlend = 0xFF;
        run(ed.setPattern(ctx, uint32_t(patterns.size()), np));
        patternIndex_ = int(patterns.size()) - 1, patternFor_ = -2;
    }
    if (patternIndex_ >= 0 && size_t(patternIndex_) < patterns.size()) {
        anim::AnimPattern ap = patterns[size_t(patternIndex_)];
        if (patternFor_ != patternIndex_) {
            animsText_.clear();
            for (const uint16_t i : ap.anims) animsText_ += (animsText_.empty() ? "" : ", ") + std::to_string(i);
            patternFor_ = patternIndex_;
        }
        ImGui::SeparatorText(("Pattern #" + std::to_string(patternIndex_)).c_str());
        bool pc = false;
        ImGui::SetNextItemWidth(260);
        if (ImGui::InputText("clips (list indices)", &animsText_, ImGuiInputTextFlags_EnterReturnsTrue)) {
            ap.anims.clear();
            for (size_t at = 0; at < animsText_.size();) {
                size_t used = 0;
                try {
                    const int v = std::stoi(animsText_.substr(at), &used);
                    if (v >= 0 && v < 65536) ap.anims.push_back(uint16_t(v));
                } catch (...) {
                }
                at += std::max<size_t>(used, 1);
            }
            pc = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The clip list indices (the Clip tab's \"list #\"), comma separated; Enter applies");
        int mode = ap.mode, blend = ap.blend, start = ap.start, next = ap.nextBlend == 0xFF ? -1 : ap.nextBlend, btype = ap.blendType;
        ImGui::SetNextItemWidth(90);
        pc |= ImGui::DragFloat("rate", &ap.rate, 0.01f, 0.01f, 10.0f, "%.3f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        pc |= ImGui::InputInt("mode", &mode, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        pc |= ImGui::InputInt("blend", &blend, 0);
        ImGui::SetNextItemWidth(70);
        pc |= ImGui::InputInt("start", &start, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        pc |= ImGui::InputInt("next blend", &next, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        pc |= ImGui::InputInt("blend type", &btype, 0);
        ImGui::SameLine();
        pc |= ImGui::Checkbox("mirror", &ap.mirror);
        if (pc) {
            ap.mode = uint8_t(std::clamp(mode, 0, 255)), ap.blend = uint8_t(std::clamp(blend, 0, 255)), ap.start = uint8_t(std::clamp(start, 0, 255));
            ap.nextBlend = next < 0 ? uint8_t(0xFF) : uint8_t(std::clamp(next, 0, 254)), ap.blendType = uint8_t(std::clamp(btype, 0, 255));
            run(ed.setPattern(ctx, uint32_t(patternIndex_), ap));
            patternFor_ = -2;
        }
    }
}

// ---- import / export -------------------------------------------------------------------------------------------------

void AnimEditUi::importExport(EditorContext& ctx) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    if (!sk) return ImGui::TextDisabled("The subject has no skeleton.");
    ImGui::SeparatorText("Import an animation (glTF / GLB with a skin, BVH)");
    ImGui::SetNextItemWidth(-90);
    ImGui::InputTextWithHint("##ip", "path to a .gltf, .glb or .bvh", &importPath_);
    ImGui::SameLine();
    if (ImGui::Button("Read")) run(ed.openImport(ctx, importPath_));
    if (!ed.import_) return exportSection(ctx);
    auto& im = *ed.import_;
    ImGui::TextDisabled("%s: %zu joints, %zu animation(s)", im.source.format.c_str(), im.source.joints.size(), im.source.clips.size());
    if (!im.source.clips.empty()) {
        ImGui::SetNextItemWidth(240);
        if (ImGui::BeginCombo("Animation", im.source.clips[im.clip].name.c_str())) {
            for (size_t i = 0; i < im.source.clips.size(); ++i)
                if (ImGui::Selectable((im.source.clips[i].name + "  (" + std::to_string(im.source.clips[i].duration).substr(0, 5) + " s)").c_str(), i == im.clip)) im.clip = i, im.name = im.source.clips[i].name;
            ImGui::EndCombo();
        }
    }
    bool remap = false;
    ImGui::SetNextItemWidth(100);
    ImGui::DragFloat("units per file unit", &im.options.frame.scale, 0.5f, 0.001f, 10000.0f, "%.3f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("glTF is in metres: 280 game units each; BVH usually centimetres: 2.8");
    remap |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine();
    remap |= ImGui::Checkbox("Y-up file", &im.options.frame.yUp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::DragFloat("facing (deg)", &im.options.yawDeg, 1.0f, -360.0f, 360.0f, "%.0f");
    ImGui::SameLine();
    ImGui::Checkbox("root in place", &im.options.inPlace);
    int units = im.options.timePerKey;
    ImGui::SetNextItemWidth(80);
    if (ImGui::InputInt("units per key", &units, 0)) im.options.timePerKey = uint16_t(std::clamp(units, 1, 65535));
    ImGui::SameLine();
    if (ImGui::Button("Auto-map bones") || remap) im.map = edit::autoMap(*sk, im.source, im.options), ed.remap(ctx);
    ImGui::TextDisabled("%zu of %zu bones mapped. Pick a joint per bone to adjust:", im.mapped, sk->bones.size());
    if (ImGui::BeginChild("##map", ImVec2(0, 150), ImGuiChildFlags_Borders)) {
        for (size_t b = 0; b < sk->bones.size(); ++b) {
            ImGui::PushID(int(b));
            const int cur = im.map.joint[b];
            ImGui::SetNextItemWidth(260);
            char label[64];
            std::snprintf(label, sizeof label, "bone %zu (%s)", b, im.map.how[b].empty() ? (cur >= 0 ? "manual" : "unmapped") : im.map.how[b].c_str());
            if (ImGui::BeginCombo(label, cur >= 0 ? im.source.joints[size_t(cur)].name.c_str() : "(none: follows its parent)")) {
                if (ImGui::Selectable("(none: follows its parent)", cur < 0)) im.map.joint[b] = -1, im.map.how[b] = "", ed.remap(ctx);
                for (size_t j = 0; j < im.source.joints.size(); ++j)
                    if (ImGui::Selectable(im.source.joints[j].name.c_str(), int(j) == cur)) im.map.joint[b] = int(j), im.map.how[b] = "manual", ed.remap(ctx);
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    if (ImGui::TreeNode("Mapping report")) {
        for (const auto& line : im.report) ImGui::TextUnformatted(line.c_str());
        ImGui::TreePop();
    }
    for (const auto& w : im.warnings) ImGui::TextColored(themeColour(Tone::Warning), "%s", w.c_str());
    ImGui::SetNextItemWidth(220);
    ImGui::InputText("New clip name", &im.name);
    ImGui::SameLine();
    ImGui::Checkbox("Replace the selected clip", &im.replace);
    if (ImGui::Button("Import")) {
        run(ed.applyImport(ctx));
        if (error.empty()) ed.import_->name = im.name;
    }
    exportSection(ctx);
}

void AnimEditUi::exportSection(EditorContext& ctx) {
    AnimEditor& ed = ctx.animEdit;
    const edit::ClipInfo* ci = ctx.anim.clip();
    ImGui::SeparatorText("Export the selected clip (glTF: the model with its skin and the clip as an animation)");
    ImGui::SetNextItemWidth(260);
    ImGui::InputText("Folder", &exportDir_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("File name", ci ? ci->name.c_str() : "", &exportName_);
    ImGui::SameLine();
    if (ImGui::Button("Export")) run(ed.exportClip(ctx, exportDir_, exportName_));
    for (const auto& f : ed.exportedFiles) ImGui::TextDisabled("%s", f.c_str());
}

// ---- the preview's overlay: ghosts, picking, handles -----------------------------------------------------------------

bool AnimEditUi::previewOverlay(EditorContext& ctx, ImVec2 p0, float side) {
    AnimWorkbench& a = ctx.anim;
    AnimEditor& ed = ctx.animEdit;
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    const edit::ClipInfo* ci = a.clip();
    if (!ed.editMode || !sk || !ci || !ci->clip || a.bones.empty()) return false;
    const render::Camera& cam = a.camera();
    const glm::mat4 vp = cam.projection(1.0f) * cam.view();
    const auto toScreen = [&](glm::vec3 p, ImVec2& out) {
        const glm::vec4 c = vp * glm::vec4(p, 1.0f);
        if (c.w <= 0) return false;
        out = ImVec2(p0.x + (c.x / c.w * 0.5f + 0.5f) * side, p0.y + (0.5f - c.y / c.w * 0.5f) * side);
        return true;
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(p0, ImVec2(p0.x + side, p0.y + side), true);
    // onion skin: the neighbouring keys' bones, faded
    if (ed.onion) {
        const uint32_t key = ed.currentKey(ctx);
        const auto ghost = [&](int k, ImU32 col) {
            if (k < 0 || k >= int(ci->clip->keyCount) || uint32_t(k) == key) return;
            std::vector<anim::LocalTransform> local(sk->bones.size());
            for (size_t s = 0; s < local.size(); ++s)
                local[s] = {ae::rotationAt(*ci->clip, sk, s, uint32_t(k)), {1, 1, 1}, ae::translationAt(*ci->clip, sk, s, uint32_t(k))};
            if (a.inPlace && !local.empty()) local[0].trans = anim::bindPose(*sk)[0].trans;
            const auto w = anim::worldMatrices(*sk, local);
            for (size_t i = 0; i < sk->bones.size(); ++i) {
                const int p = sk->bones[i].parent;
                ImVec2 s0, s1;
                if (p >= 0 && toScreen(glm::vec3(w[size_t(p)][3]), s0) && toScreen(glm::vec3(w[i][3]), s1)) dl->AddLine(s0, s1, col, 2.0f);
            }
        };
        for (int d = 1; d <= ed.onionBefore; ++d) ghost(int(key) - d, IM_COL32(255, 120, 120, std::max(40, 150 - 30 * d)));
        for (int d = 1; d <= ed.onionAfter; ++d) ghost(int(key) + d, IM_COL32(120, 160, 255, std::max(40, 150 - 30 * d)));
    }
    bool used = false;
    const ImGuiIO& io = ImGui::GetIO();
    const bool inside = io.MousePos.x >= p0.x && io.MousePos.x < p0.x + side && io.MousePos.y >= p0.y && io.MousePos.y < p0.y + side;
    // picking: a click (not a drag) near a bone joint
    if (inside && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && handleAxis_ < 0 && std::hypot(io.MouseDelta.x, io.MouseDelta.y) < 3 && ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0).x == 0) {
        float best = 10.0f;
        for (size_t i = 0; i < sk->bones.size() && i < a.bones.size(); ++i) {
            ImVec2 s;
            if (toScreen(glm::vec3(a.bones[i][3]), s)) {
                const float d = std::hypot(io.MousePos.x - s.x, io.MousePos.y - s.y);
                if (d < best) best = d, ed.bone = int(i);
            }
        }
    }
    // the handles of the selected bone
    if (ed.bone >= 0 && size_t(ed.bone) < a.bones.size() && ed.handle != AnimEditor::Handle::None) {
        const size_t seg = size_t(ed.bone);
        const auto axes = ed.axesOf(ctx, seg);
        ImVec2 c;
        if (toScreen(axes.origin, c)) {
            const float dist = glm::length(cam.position - axes.origin);
            const float len = dist * std::tan(glm::radians(cam.verticalFovDeg) * 0.5f) * 0.28f; // world size of a handle
            const glm::vec3 dirs[3] = {axes.x, axes.y, axes.z};
            const ImU32 cols[3] = {IM_COL32(235, 80, 80, 255), IM_COL32(90, 220, 90, 255), IM_COL32(90, 140, 255, 255)};
            const glm::vec3 fwd = cam.forward();
            int hover = -1;
            std::array<std::array<ImVec2, 49>, 3> ring{};
            std::array<bool, 3> ok{};
            float bestD = 7.0f;
            for (int i = 0; i < 3; ++i) {
                if (ed.handle == AnimEditor::Handle::Rotate) {
                    const glm::vec3 u = dirs[(i + 1) % 3], v = dirs[(i + 2) % 3];
                    ok[size_t(i)] = true;
                    for (int s = 0; s <= 48; ++s) {
                        const float t = float(s) / 48.0f * 6.2831853f;
                        ok[size_t(i)] &= toScreen(axes.origin + (std::cos(t) * u + std::sin(t) * v) * len, ring[size_t(i)][size_t(s)]);
                    }
                    if (!ok[size_t(i)]) continue;
                    for (int s = 0; s < 48; ++s) {
                        const ImVec2 &p = ring[size_t(i)][size_t(s)], &q = ring[size_t(i)][size_t(s + 1)];
                        const ImVec2 pq(q.x - p.x, q.y - p.y), pm(io.MousePos.x - p.x, io.MousePos.y - p.y);
                        const float t = std::clamp((pm.x * pq.x + pm.y * pq.y) / std::max(pq.x * pq.x + pq.y * pq.y, 1e-6f), 0.0f, 1.0f);
                        const float d = std::hypot(pm.x - t * pq.x, pm.y - t * pq.y);
                        if (d < bestD) bestD = d, hover = i;
                    }
                } else {
                    ImVec2 e;
                    ok[size_t(i)] = toScreen(axes.origin + dirs[i] * len, e);
                    ring[size_t(i)][0] = e;
                    if (!ok[size_t(i)]) continue;
                    const ImVec2 pq(e.x - c.x, e.y - c.y), pm(io.MousePos.x - c.x, io.MousePos.y - c.y);
                    const float t = std::clamp((pm.x * pq.x + pm.y * pq.y) / std::max(pq.x * pq.x + pq.y * pq.y, 1e-6f), 0.0f, 1.0f);
                    const float d = std::hypot(pm.x - t * pq.x, pm.y - t * pq.y);
                    if (d < bestD) bestD = d, hover = i;
                }
            }
            if (handleAxis_ >= 0) hover = handleAxis_;
            for (int i = 0; i < 3; ++i) {
                if (!ok[size_t(i)]) continue;
                const float w = i == hover ? 3.5f : 1.8f;
                if (ed.handle == AnimEditor::Handle::Rotate) dl->AddPolyline(ring[size_t(i)].data(), 49, cols[i], w, 0);
                else dl->AddLine(c, ring[size_t(i)][0], cols[i], w), dl->AddCircleFilled(ring[size_t(i)][0], 4.0f, cols[i]);
            }
            dl->AddCircleFilled(c, 3.0f, IM_COL32(255, 255, 255, 255));
            if (inside && hover >= 0 && handleAxis_ < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                handleAxis_ = hover, handleStartMouse_ = io.MousePos;
                handleStartAngle_ = std::atan2(io.MousePos.y - c.y, io.MousePos.x - c.x);
                ed.beginDrag(ctx);
            }
            if (handleAxis_ >= 0) {
                used = true;
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (ed.handle == AnimEditor::Handle::Rotate) {
                        float d = std::atan2(io.MousePos.y - c.y, io.MousePos.x - c.x) - handleStartAngle_;
                        d = std::remainder(d, 6.2831853f);
                        const float sign = glm::dot(dirs[handleAxis_], fwd) > 0 ? 1.0f : -1.0f; // clockwise on screen is positive about an axis pointing away
                        error = ed.dragRotate(ctx, seg, handleAxis_, glm::degrees(d) * sign);
                    } else if (ok[size_t(handleAxis_)]) {
                        const ImVec2 axisPx(ring[size_t(handleAxis_)][0].x - c.x, ring[size_t(handleAxis_)][0].y - c.y);
                        const float pxPerUnit = std::max(std::hypot(axisPx.x, axisPx.y) / len, 1e-4f);
                        const ImVec2 m(io.MousePos.x - handleStartMouse_.x, io.MousePos.y - handleStartMouse_.y);
                        const float along = (m.x * axisPx.x + m.y * axisPx.y) / std::max(std::hypot(axisPx.x, axisPx.y), 1e-4f) / pxPerUnit;
                        error = ed.dragTranslate(ctx, seg, dirs[handleAxis_] * along);
                    }
                } else {
                    handleAxis_ = -1;
                    ed.endDrag(ctx);
                }
            }
        }
    }
    dl->PopClipRect();
    return used;
}

} // namespace ou::editor
