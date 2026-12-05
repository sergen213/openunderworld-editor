// Animation panel (docs/animation.md): pick Lara, an enemy or a script object with an anim set, browse its clips, play
// one on an off-screen preview (or on the selected script object in the viewport), with the timeline, bones, root
// motion, the clip's command events and anim patterns; while the world ticks, Lara's live anim layers and the
// per-tick log of her state / clip changes. Edit mode (AnimEditUi / AnimEditor) edits the clips: dope sheet, curves,
// pose handles, clip tools, events / patterns, import / export.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/AnimEditUi.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {

namespace {

class AnimationPanel final : public Panel {
public:
    AnimationPanel() : Panel("Animation", Slot::Bottom) { visible = false; }

    void draw(EditorContext& ctx) override {
        AnimWorkbench& a = ctx.anim;
        if (std::exchange(a.popOut, false)) { // undocked, 80% of the main window, centred
            const ImGuiViewport* vp = ImGui::GetMainViewport();
            ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.8f, vp->WorkSize.y * 0.8f), ImGuiCond_Always);
            ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.1f, vp->WorkPos.y + vp->WorkSize.y * 0.1f), ImGuiCond_Always);
        }
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        drawSubject(ctx, a);
        if (!a.data()) {
            ImGui::TextDisabled("Pick a subject: Lara, an enemy, or a script object with an anim set.");
            return ImGui::End();
        }
        const float listW = std::max(260.0f, ImGui::GetContentRegionAvail().x * 0.28f);
        ImGui::BeginChild("##clips", ImVec2(listW, 0), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
        drawClips(ctx, a);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##view", ImVec2(0, 0));
        const float side = std::clamp(std::min(ImGui::GetContentRegionAvail().x * 0.45f, ImGui::GetContentRegionAvail().y - 70), 160.0f, 512.0f);
        ImGui::BeginGroup();
        drawPreview(ctx, a, side);
        drawTimeline(ctx, a, side);
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginChild("##info", ImVec2(0, 0));
        drawInfo(ctx, a);
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::End();
    }

private:
    std::string filter_, logFilter_, error_;
    std::vector<size_t> shown_;
    AnimEditUi ui_;

    void drawSubject(EditorContext& ctx, AnimWorkbench& a) {
        const auto& cur = a.subject();
        ImGui::SetNextItemWidth(320);
        if (ImGui::BeginCombo("Subject", cur ? cur->label.c_str() : "(none)")) {
            for (const auto& s : a.subjects(ctx))
                if (ImGui::Selectable(s.label.c_str(), cur && *cur == s)) error_ = a.select(ctx, s);
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const edit::Key* k = ctx.selection.primary();
        const int32_t uid = k && k->kind == edit::Kind::Intro ? int32_t(k->id) : 0;
        const auto subjects = uid ? a.subjects(ctx) : std::vector<AnimWorkbench::Subject>{};
        const auto it = std::ranges::find(subjects, uid, &AnimWorkbench::Subject::uid);
        ImGui::BeginDisabled(it == subjects.end());
        if (ImGui::Button("From selection")) error_ = a.select(ctx, *it);
        ImGui::EndDisabled();
        if (it == subjects.end() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("The primary selection is not an enemy or a script object with an anim set.");
        ImGui::SameLine();
        if (ImGui::Button("Pop out")) a.popOut = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Undock this panel into a large floating window (drag its tab back to dock it)");
        if (a.data()) {
            ImGui::SameLine();
            ImGui::TextDisabled("clips: pc-w\\%s.drm  model: pc-w\\%s.drm  %zu clips, %zu patterns", a.data()->object.c_str(),
                                a.data()->modelObject.c_str(), a.data()->clips.size(), a.data()->patterns.size());
        }
        const bool wasEdit = ctx.animEdit.editMode;
        ui_.toolbar(ctx);
        if (ctx.animEdit.editMode && !wasEdit) a.tab = "Dope sheet";
        if (!error_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", error_.c_str());
    }

    void drawClips(EditorContext& ctx, AnimWorkbench& a) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##filter", "filter clips", &filter_);
        if (!ImGui::BeginTable("##cl", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Clip");
        ImGui::TableSetupColumn("s", ImGuiTableColumnFlags_WidthFixed, 40);
        ImGui::TableSetupColumn("Ev", ImGuiTableColumnFlags_WidthFixed, 24);
        ImGui::TableSetupColumn("Pat", ImGuiTableColumnFlags_WidthFixed, 28);
        ImGui::TableHeadersRow();
        const auto& clips = a.data()->clips;
        shown_.clear();
        if (!filter_.empty())
            for (size_t i = 0; i < clips.size(); ++i)
                if (clips[i].name.find(filter_) != std::string::npos) shown_.push_back(i);
        // only the rows in view are built: Lara has 1700+ clips and the table redraws every frame
        ImGuiListClipper clipper;
        clipper.Begin(int(filter_.empty() ? clips.size() : shown_.size()));
        while (clipper.Step())
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const size_t i = filter_.empty() ? size_t(row) : shown_[size_t(row)];
            const auto& c = clips[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(int(i));
            ImGui::BeginDisabled(!c.clip);
            const std::string label = (a.isAdded(c) ? "+ " : a.isEdited(c) ? "* " : "") + c.name;
            if (ImGui::Selectable(label.c_str(), a.clipIndex == int(i), ImGuiSelectableFlags_SpanAllColumns)) a.clipIndex = int(i), a.time = 0, ctx.animEdit.clearKeys();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("anim %u, list #%d%s%s%s", c.animId, c.listIndex, a.isAdded(c) ? " (added by the project)" : a.isEdited(c) ? " (edited by the project)" : "", c.error.empty() ? "" : "\n", c.error.c_str());
            ImGui::PopID();
            ImGui::TableNextColumn();
            if (c.clip) ImGui::Text("%.2f", c.clip->durationSeconds());
            ImGui::TableNextColumn();
            if (!c.events.empty()) ImGui::Text("%zu", c.events.size());
            ImGui::TableNextColumn();
            if (!c.patterns.empty()) ImGui::Text("%zu", c.patterns.size());
            }
        ImGui::EndTable();
    }

    void drawPreview(EditorContext& ctx, AnimWorkbench& a, float side) {
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        if (a.image().empty()) ImGui::Dummy(ImVec2(side, side));
        else ImGui::Image(a.image().ref(), ImVec2(side, side));
        const bool handleUsed = ui_.previewOverlay(ctx, p0, side);
        if (ImGui::IsItemHovered()) {
            const ImGuiIO& io = ImGui::GetIO();
            if (!handleUsed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) a.orbitYaw -= io.MouseDelta.x * 0.01f, a.orbitPitch -= io.MouseDelta.y * 0.01f;
            if (io.MouseWheel != 0) a.zoom = std::clamp(a.zoom * std::pow(1.15f, io.MouseWheel), 0.2f, 8.0f);
            ImGui::SetTooltip(ctx.animEdit.editMode ? "Drag: orbit, wheel: zoom, click a bone: select it, drag a ring / arrow: pose it" : "Drag: orbit, wheel: zoom");
        }
        if (!a.showBones || a.bones.empty() || !a.data()->skel()) return;
        // The pose's bones over the image, projected with the preview's camera (the model sits at the origin).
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
        const auto& bones = a.data()->skel()->bones;
        for (size_t i = 0; i < bones.size() && i < a.bones.size(); ++i) {
            ImVec2 s, e;
            const bool hi = int(i) == a.highlightBone || (ctx.animEdit.editMode && int(i) == ctx.animEdit.bone);
            if (!toScreen(glm::vec3(a.bones[i][3]), e)) continue;
            dl->AddCircleFilled(e, hi ? 4.0f : 1.5f, hi ? IM_COL32(255, 80, 80, 255) : IM_COL32(255, 220, 60, 140));
            if (bones[i].parent >= 0 && size_t(bones[i].parent) < a.bones.size() && toScreen(glm::vec3(a.bones[size_t(bones[i].parent)][3]), s))
                dl->AddLine(s, e, hi ? IM_COL32(255, 80, 80, 255) : IM_COL32(80, 255, 120, 130), hi ? 2.5f : 1.0f);
        }
        dl->PopClipRect();
    }

    void drawTimeline(EditorContext& ctx, AnimWorkbench& a, float side) {
        const double d = a.duration(), step = a.frameStep();
        ImGui::PushItemWidth(side);
        float t = float(a.time);
        if (ImGui::SliderFloat("##time", &t, 0.0f, float(std::max(d, 1e-3)), "%.3f s")) a.playing = false, a.setTime(t);
        ImGui::PopItemWidth();
        if (ImGui::Button("|<")) a.setTime(0);
        ImGui::SameLine();
        if (ImGui::Button("<")) a.playing = false, a.setTime(a.time - step);
        ImGui::SameLine();
        if (ImGui::Button(a.playing ? "Pause" : "Play")) a.playing = !a.playing;
        ImGui::SameLine();
        if (ImGui::Button(">")) a.playing = false, a.setTime(a.time + step);
        ImGui::SameLine();
        if (ImGui::Button(">|")) a.playing = false, a.setTime(a.loop ? d - 1e-6 : d);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        ImGui::DragFloat("##speed", &a.speed, 0.01f, -4.0f, 4.0f, "x%.2f");
        ImGui::Checkbox("Loop", &a.loop);
        ImGui::SameLine();
        ImGui::Checkbox("In place", &a.inPlace);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The root segment kept at its bind position (root motion shown in Root motion).");
        ImGui::SameLine();
        ImGui::Checkbox("Bones", &a.showBones);
        ImGui::SameLine();
        const std::string why = a.instanceWhyNot(ctx);
        ImGui::BeginDisabled(!why.empty());
        bool on = a.onInstance && why.empty();
        if (ImGui::Checkbox("On instance", &on)) a.onInstance = on;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", why.empty() ? "Pose the script object's own meshes in the viewport (restored when off)" : why.c_str());
        ImGui::Text("frame %d / %d  (%.4f s per key)", int(std::floor(a.time / step + 1e-6)), int(std::round(d / step)), step);
    }

    void drawInfo(EditorContext& ctx, AnimWorkbench& a) {
        if (!ImGui::BeginTabBar("##info")) return;
        const bool live = ctx.mode != Mode::Edit;
        const auto want = [&](const char* t) { return a.tab == t ? ImGuiTabItemFlags_SetSelected : 0; };
        const ImGuiTabItemFlags f[] = {want("Clip"), want("Root motion"), want("Bones"), want("Lara live"), want("Dope sheet"), want("Curves"), want("Pose"), want("Clip tools"), want("Events & patterns"), want("Import / Export")};
        a.tab.clear();
        if (ctx.animEdit.editMode) {
            if (ImGui::BeginTabItem("Dope sheet", nullptr, f[4])) ui_.dopeSheet(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Curves", nullptr, f[5])) ui_.curves(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Pose", nullptr, f[6])) ui_.pose(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Clip tools", nullptr, f[7])) ui_.tools(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Events & patterns", nullptr, f[8])) ui_.eventsAndPatterns(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Import / Export", nullptr, f[9])) ui_.importExport(ctx), ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Clip", nullptr, f[0])) drawClip(a), ImGui::EndTabItem();
        if (ImGui::BeginTabItem("Root motion", nullptr, f[1])) drawRoot(a), ImGui::EndTabItem();
        if (ImGui::BeginTabItem("Bones", nullptr, f[2])) drawBones(ctx, a), ImGui::EndTabItem();
        if (ImGui::BeginTabItem(live ? "Lara live###live" : "Lara live (Play)###live", nullptr, f[3])) drawLive(ctx, a), ImGui::EndTabItem();
        ImGui::EndTabBar();
    }

    void drawClip(AnimWorkbench& a) {
        const edit::ClipInfo* c = a.clip();
        if (!c || !c->clip) return ImGui::TextDisabled("No clip.");
        ImGui::Text("%s", c->name.c_str());
        ImGui::TextDisabled("anim id %u, list #%d, %u keys x %u units (%.3f s), %zu segments", c->animId, c->listIndex, c->clip->keyCount,
                            c->clip->timePerKey, c->clip->durationSeconds(), c->clip->tracks.size());
        ImGui::SeparatorText("Command events (frame, command, parameter)");
        if (c->events.empty()) ImGui::TextDisabled("none decoded for this clip");
        for (const auto& e : c->events) {
            const double at = e[2] / 30.0;
            ImGui::PushID(&e);
            if (ImGui::SmallButton("go")) a.playing = false, a.setTime(at);
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::Text("frame %d (%.2f s): command %d, parameter %d", e[2], at, e[0], e[1]);
        }
        ImGui::SeparatorText("Anim patterns naming it");
        if (c->patterns.empty()) ImGui::TextDisabled("none");
        for (const size_t p : c->patterns) {
            const auto& ap = a.data()->patterns[p];
            std::string anims;
            for (const uint16_t i : ap.anims)
                anims += (anims.empty() ? "" : ", ") + (i < a.data()->clips.size() ? a.data()->clips[i].name : "#" + std::to_string(i));
            ImGui::Text("#%zu: %s, rate %.3f, %s, blend %u, start %u, next blend %s%s, blend type %u", p, anims.c_str(), ap.rate,
                        ap.mode == 2 ? "loop" : "once", ap.blend, ap.start, ap.nextBlend == 0xFF ? "-" : std::to_string(ap.nextBlend).c_str(),
                        ap.mirror ? ", mirrored" : "", ap.blendType);
        }
    }

    void drawRoot(AnimWorkbench& a) {
        const edit::ClipInfo* c = a.clip();
        const scene::Skeleton* sk = a.data()->skel();
        if (!c || !c->clip || !sk) return ImGui::TextDisabled("No clip.");
        if (rootFor_ != std::pair(a.data(), a.clipIndex)) rootFor_ = {a.data(), a.clipIndex}, root_ = edit::rootMotion(*c->clip, *sk, 64);
        if (root_.empty()) return;
        const glm::vec3 end = root_.back();
        ImGui::Text("Root moves (%.1f, %.1f, %.1f) over the clip: %.1f units horizontally", end.x, end.y, end.z, glm::length(glm::vec2(end)));
        float xs[64], ys[64], zs[64];
        for (size_t i = 0; i < root_.size(); ++i) xs[i] = root_[i].x, ys[i] = root_[i].y, zs[i] = root_[i].z;
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::PlotLines("x", xs, int(root_.size()), 0, nullptr, FLT_MAX, FLT_MAX, ImVec2(w - 30, 50));
        ImGui::PlotLines("y", ys, int(root_.size()), 0, nullptr, FLT_MAX, FLT_MAX, ImVec2(w - 30, 50));
        ImGui::PlotLines("z", zs, int(root_.size()), 0, nullptr, FLT_MAX, FLT_MAX, ImVec2(w - 30, 50));
        // Top-down path (model X right, Y up) with the current time marked.
        const float box = std::min(w - 30, 160.0f);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(box, box));
        float r = 1;
        for (const auto& p : root_) r = std::max(r, std::max(std::abs(p.x), std::abs(p.y)));
        const auto at = [&](glm::vec3 p) { return ImVec2(p0.x + box * 0.5f + p.x / r * box * 0.45f, p0.y + box * 0.5f - p.y / r * box * 0.45f); };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRect(p0, ImVec2(p0.x + box, p0.y + box), IM_COL32(90, 90, 90, 255));
        for (size_t i = 1; i < root_.size(); ++i) dl->AddLine(at(root_[i - 1]), at(root_[i]), IM_COL32(80, 200, 255, 255), 1.5f);
        const double d = c->clip->durationSeconds();
        const size_t k = d > 0 ? std::min(root_.size() - 1, size_t(std::lround(a.time / d * double(root_.size() - 1)))) : 0;
        dl->AddCircleFilled(at(root_[k]), 4, IM_COL32(255, 80, 80, 255));
    }

    void drawBones(EditorContext& ctx, AnimWorkbench& a) {
        const scene::Skeleton* sk = a.data()->skel();
        if (!sk) return ImGui::TextDisabled("The model has no skeleton.");
        ImGui::TextDisabled("%zu segments; hover a row to mark it in the preview", sk->bones.size());
        a.highlightBone = -1;
        if (!ImGui::BeginTable("##bones", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Segment");
        ImGui::TableSetupColumn("Parent");
        ImGui::TableSetupColumn("Pivot");
        ImGui::TableSetupColumn("Model position (pose)");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < sk->bones.size(); ++i) {
            const auto& b = sk->bones[i];
            int depth = 0;
            for (int p = b.parent; p >= 0 && depth < 64; p = sk->bones[size_t(p)].parent) ++depth;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%*s%zu", depth, "", i);
            if (ImGui::IsItemHovered()) a.highlightBone = int(i);
            if (ImGui::IsItemClicked()) ctx.animEdit.bone = int(i);
            ImGui::TableNextColumn();
            ImGui::Text("%d", b.parent);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f %.1f %.1f", b.pivot[0], b.pivot[1], b.pivot[2]);
            ImGui::TableNextColumn();
            if (i < a.bones.size()) ImGui::Text("%.1f %.1f %.1f", a.bones[i][3].x, a.bones[i][3].y, a.bones[i][3].z);
        }
        ImGui::EndTable();
    }

    void drawLive(EditorContext& ctx, AnimWorkbench& a) {
        const game::World& w = *ctx.host->world;
        const auto& s = w.player().state();
        if (ctx.mode == Mode::Edit) ImGui::TextDisabled("Edit mode: the world does not tick; Play or Simulate shows her live state. The log keeps the last run.");
        ImGui::Text("tick %llu  state %s  clip %s  t %.3f s  rate %.2f  %s", (unsigned long long)w.ticks(), std::string(game::stateName(s.state)).c_str(),
                    s.clip.c_str(), s.clipTime, s.clipRate, s.loop ? "loop" : "once");
        if (!s.clipMix.empty()) ImGui::Text("blend space: %s x %.2f", s.clipMix.c_str(), s.mix);
        for (size_t i = 0; i < s.blendClips.size(); ++i) ImGui::Text("sub-layer %zu: %s", i + 1, s.blendClips[i].c_str());
        if (a.subject() && a.subject()->kind == AnimWorkbench::Kind::Lara) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Preview her clip")) a.selectClip(s.clip), a.setTime(s.clipTime);
        }
        ImGui::SeparatorText("Crossfade layers (oldest first)");
        if (ImGui::BeginTable("##layers", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            for (const char* h : {"Clip", "Time", "Rate", "Weight", "Fade", "Flags"}) ImGui::TableSetupColumn(h);
            ImGui::TableHeadersRow();
            for (const auto& l : w.laraAnim().layerStates()) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s", a.laraClipName(w, l.clip).c_str());
                if (l.mixClip) ImGui::Text("+ %s x %.2f", a.laraClipName(w, l.mixClip).c_str(), l.mix);
                for (size_t i = 0; i < l.partners.size(); ++i)
                    ImGui::Text("+ %s x %.2f", a.laraClipName(w, l.partners[i]).c_str(), i + 1 < l.weights.size() ? l.weights[i + 1] : 0.0f);
                ImGui::TableNextColumn();
                ImGui::Text("%.3f", l.time);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", l.rate);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", l.weight());
                ImGui::TableNextColumn();
                ImGui::Text("%.2f / %.2f s", l.elapsed, l.fade);
                ImGui::TableNextColumn();
                ImGui::Text("%s%s%s", l.loop ? "loop " : "", l.additive ? "additive " : "", l.mirror ? "mirror" : "");
            }
            ImGui::EndTable();
        }
        if (w.flinch().playing) ImGui::Text("Flinch overlay: pattern %u, weight %.2f", w.flinch().playingPattern, w.flinch().weight);
        ImGui::SeparatorText("Transitions (per tick: state / clip changes, clip restarts)");
        ImGui::SetNextItemWidth(200);
        ImGui::InputTextWithHint("##lf", "filter state / clip", &logFilter_);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) a.log.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("%zu entries", a.log.size());
        if (!ImGui::BeginTable("##log", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit, ImVec2(0, 220))) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        for (const char* h : {"Tick", "State", "Clip", "Clip t", "Layers"}) ImGui::TableSetupColumn(h);
        ImGui::TableHeadersRow();
        for (auto it = a.log.rbegin(); it != a.log.rend(); ++it) {
            const auto& e = *it;
            if (!logFilter_.empty() && (e.toState + e.fromState + e.toClip + e.fromClip).find(logFilter_) == std::string::npos) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%llu", (unsigned long long)e.tick);
            ImGui::TableNextColumn();
            if (e.fromState == e.toState) ImGui::TextDisabled("%s", e.toState.c_str());
            else ImGui::Text("%s -> %s", e.fromState.c_str(), e.toState.c_str());
            ImGui::TableNextColumn();
            if (e.fromClip == e.toClip) ImGui::Text("%s (restart)", e.toClip.c_str());
            else ImGui::Text("%s -> %s", e.fromClip.c_str(), e.toClip.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", e.clipTime);
            ImGui::TableNextColumn();
            ImGui::Text("%zu", e.layers);
        }
        ImGui::EndTable();
    }

    std::pair<const edit::AnimSubject*, int> rootFor_{nullptr, -1}; // root_ is this subject's clip's
    std::vector<glm::vec3> root_;
};

} // namespace

OU_EDITOR_PANEL(AnimationPanel, 2800);

} // namespace ou::editor
