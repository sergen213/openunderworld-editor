// Effects panel (docs/effects.md): the selected object's decoded effects (fx::Library) with their parameters, a preview
// at the selection in Edit mode (FxWorkbench), editor-local tweaks of particle definitions that only the preview uses,
// and the effect system's live counts.
#include <cstdio>
#include <utility>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <glm/gtc/type_ptr.hpp>

#include "app/game/EditorHooks.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {

namespace {

ImVec4 colour(uint32_t rgba) { // bytes R,G,B,A with 0x80 = 1.0 (fx::Key)
    auto c = [&](int s) { return std::min(1.0f, float(rgba >> s & 0xFF) / 128.0f); };
    return ImVec4(c(0), c(8), c(16), c(24));
}
uint32_t toRgba(const ImVec4& v) {
    auto b = [](float f) { return uint32_t(std::clamp(f, 0.0f, 1.99f) * 128.0f) & 0xFF; };
    return b(v.x) | b(v.y) << 8 | b(v.z) << 16 | b(v.w) << 24;
}

class EffectsPanel final : public Panel {
public:
    EffectsPanel() : Panel("Effects", Slot::Bottom) { visible = false; }

    void draw(EditorContext& ctx) override {
        FxWorkbench& f = ctx.effects;
        if (std::exchange(f.focus, false)) ImGui::SetNextWindowFocus();
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (ImGui::Button("From selection")) error_ = f.fromSelection(ctx);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220);
        if (ImGui::InputTextWithHint("##obj", "object name (pc-w\\<name>.drm)", &name_, ImGuiInputTextFlags_EnterReturnsTrue)) error_ = f.select(ctx, name_);
        ImGui::SameLine();
        counts(ctx);
        if (!error_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", error_.c_str());
        if (!f.original) {
            ImGui::TextDisabled("Select an object instance with effects (waterfalls, glares, bugs, weapons ...) and press From selection.");
            return ImGui::End();
        }
        const auto& o = *f.original;
        ImGui::Text("%s: %zu particle definitions, %zu glows, %zu ribbons, %zu bolts, %zu lights, %zu fades, %zu event records (%d birth)",
                    f.object.c_str(), o.particles.size(), o.glows.size(), o.ribbons.size(), o.bolts.size(), o.lights.size(), o.fades.size(),
                    o.events.size(), f.birthRecords());
        const bool edit = ctx.mode == Mode::Edit;
        const char* notEdit = "Previews run in Edit mode; in Play / Simulate the world runs the effects.";
        ImGui::BeginDisabled(!edit);
        if (ImGui::Button(f.previewing ? "Restart birth effects" : "Preview birth effects")) error_ = f.preview(ctx);
        ImGui::SetItemTooltip("%s", !edit ? notEdit : "Starts the object's birth effects (with the tweaks) at the selection or the camera pivot.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!f.previewing);
        if (ImGui::Button("Stop preview")) f.stopPreview(ctx);
        ImGui::SetItemTooltip("%s", !edit ? notEdit : !f.previewing ? "No preview is running." : "Stops the preview.");
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!f.tweaked);
        if (ImGui::Button("Reset tweaks")) f.resetTweaks();
        ImGui::SetItemTooltip("%s", f.tweaked ? "Back to the decoded definitions." : "Nothing is tweaked.");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        ImGui::SetItemTooltip("Tweaks change an editor-local copy of the decoded definitions: only the preview starts it. The game data and "
                              "what the world runs stay as decoded (there is no override path for effect data); tweaks are not saved.");
        if (f.previewing || f.live(ctx))
            ImGui::TextDisabled("preview at %s: started %d", f.at ? "the selection" : "the camera pivot", f.started);

        if (ImGui::BeginTabBar("##fx")) {
            if (ImGui::BeginTabItem("Particles")) particles(ctx, f), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Glows / ribbons / bolts / lights")) others(o), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Events")) events(o), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    std::string name_, error_;

    void counts(EditorContext& ctx) {
        const fx::System* s = ctx.host ? ctx.host->fx : nullptr;
        if (!s) return ImGui::TextDisabled("effects off");
        ImGui::TextDisabled("live: %zu particles, %zu emitters, %zu glows, %zu ribbons, %zu bolts", s->particleCount(), s->emitterCount(),
                            s->glowCount(), s->ribbonCount(), s->boltCount());
        ImGui::SetItemTooltip("The whole effect system (every instance's effects and the preview).");
    }

    void particles(EditorContext& ctx, FxWorkbench& f) {
        auto& defs = f.edited->particles;
        ImGui::BeginChild("##p", ImVec2(0, 0));
        for (size_t i = 0; i < defs.size(); ++i) {
            fx::ParticleDef& p = defs[i];
            ImGui::PushID(int(i));
            char head[128];
            std::snprintf(head, sizeof head, "Def %zu: rate %.2f, life %u, %s, %zu keys", i, p.rate, p.life,
                          p.duration < 0 ? "forever" : p.duration == 0 ? "burst" : (std::to_string(p.duration) + " frames").c_str(), p.keys.size());
            const bool open = ImGui::TreeNode(head);
            ImGui::SameLine();
            ImGui::BeginDisabled(ctx.mode != Mode::Edit);
            if (ImGui::SmallButton("Preview")) error_ = f.preview(ctx, int(i));
            ImGui::SetItemTooltip("%s", ctx.mode != Mode::Edit ? "Previews run in Edit mode." : "Previews this definition alone.");
            ImGui::EndDisabled();
            if (open) {
                bool t = false;
                t |= ImGui::DragFloat("Rate (per 30 Hz frame; < 0: one per -rate frames)", &p.rate, 0.05f);
                int life = p.life;
                if (ImGui::DragInt("Life (frames)", &life, 1, 1, 6000)) p.life = uint16_t(life), t = true;
                ImGui::Text("Life variance %u, emitter duration %d, mode %d, shape %u, blend keys", p.lifeVar, p.duration, p.mode, p.shape);
                t |= ImGui::DragFloat3("Velocity", glm::value_ptr(p.velocity), 0.1f);
                t |= ImGui::DragFloat3("Velocity random", glm::value_ptr(p.velocityRandom), 0.1f);
                t |= ImGui::DragFloat3("Acceleration", glm::value_ptr(p.accel), 0.01f);
                t |= ImGui::DragFloat("Radius min", &p.radiusMin, 1), t |= ImGui::DragFloat("Radius max", &p.radiusMax, 1);
                ImGui::Text("Texture %u (%zu), %zu materials, segment %d", p.texture, p.textures.size(), p.materials.size(), p.segment);
                for (size_t k = 0; k < p.keys.size(); ++k) {
                    ImGui::PushID(int(k));
                    auto& key = p.keys[k];
                    ImVec4 c = colour(key.rgba);
                    if (ImGui::ColorEdit4("##c", &c.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar)) key.rgba = toRgba(c), t = true;
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    if (key.size >= 0) t |= ImGui::DragFloat("size", &key.size, 0.5f, 0, 10000);
                    else ImGui::TextDisabled("size interpolated");
                    ImGui::SameLine();
                    ImGui::Text("t %.2f, blend %u, size var %d", key.time, key.blend, key.sizeVar);
                    ImGui::PopID();
                }
                if (t) f.tweaked = true;
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    static void others(const fx::ObjectFx& o) {
        for (size_t i = 0; i < o.glows.size(); ++i)
            ImGui::BulletText("Glow %zu: kind %d, segment %d, %zu colours, flags 0x%02X", i, o.glows[i].kind, o.glows[i].segment,
                              o.glows[i].colours.size(), o.glows[i].flags);
        for (size_t i = 0; i < o.ribbons.size(); ++i)
            ImGui::BulletText("Ribbon %zu: id %u, segments %d-%d, %s%s", i, o.ribbons[i].id, o.ribbons[i].segment, o.ribbons[i].segment2,
                              o.ribbons[i].alphaBlend ? "alpha" : "additive", o.ribbons[i].birth ? ", birth" : "");
        for (size_t i = 0; i < o.bolts.size(); ++i)
            ImGui::BulletText("Bolt %zu: kind %u, life %d, segments %d-%d%s", i, o.bolts[i].kind, o.bolts[i].life, o.bolts[i].segment,
                              o.bolts[i].segment2, o.bolts[i].birth ? ", birth" : "");
        for (size_t i = 0; i < o.lights.size(); ++i)
            ImGui::BulletText("Light %zu: kind %u, colour %.2f %.2f %.2f, radius %.0f-%.0f, life %d%s", i, o.lights[i].kind, o.lights[i].colour.r,
                              o.lights[i].colour.g, o.lights[i].colour.b, o.lights[i].radius, o.lights[i].radius2, o.lights[i].life,
                              o.lights[i].birth ? ", birth" : "");
        if (o.glows.empty() && o.ribbons.empty() && o.bolts.empty() && o.lights.empty()) ImGui::TextDisabled("none");
        ImGui::TextDisabled("Read-only: the preview starts these through the birth records and commands as decoded.");
    }

    static void events(const fx::ObjectFx& o) {
        if (!ImGui::BeginTable("##ev", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) return;
        ImGui::TableSetupColumn("Event"), ImGui::TableSetupColumn("Frame"), ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("Command"), ImGui::TableSetupColumn("Args");
        ImGui::TableHeadersRow();
        for (const auto& e : o.events) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(), ImGui::Text("%u%s", e.event, e.event == 0 ? " (birth)" : "");
            ImGui::TableNextColumn(), ImGui::Text("%u", e.frame);
            ImGui::TableNextColumn(), ImGui::Text("%s%s", e.isSound() ? "sound" : e.effect() ? "effect" : "other", e.info & 4 ? " (disabled)" : "");
            ImGui::TableNextColumn(), ImGui::Text("0x%02X", e.cmd.type);
            ImGui::TableNextColumn(), ImGui::Text("%u %u %u", e.cmd.a1, e.cmd.a2, e.cmd.a3);
        }
        ImGui::EndTable();
    }
};

} // namespace

OU_EDITOR_PANEL(EffectsPanel, 3000);

} // namespace ou::editor
