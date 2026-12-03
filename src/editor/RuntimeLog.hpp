// What the runtime panels (Player, Camera, Triggers & Events, Enemies, Runtime Stats; docs/runtime-panels.md) need beyond
// the World's last-tick accessors: the script events and tick costs of recent ticks, and the optional script call trace.
// Collected after every tick (EditorHooks::ticked), panel shown or not.
#pragma once

#include <cstdint>
#include <deque>
#include <utility>
#include <functional>

#include "game/Game.hpp"
#include "script/Script.hpp"

namespace ou::editor {

struct EditorContext;

class RuntimeLog {
public:
    static constexpr size_t kMaxEvents = 2000, kMaxCalls = 2000, kMaxSamples = 600;

    struct Call {
        uint64_t tick = 0;
        int32_t source = 0, target = 0;
        int16_t vt = 0;
    };
    struct Sample {
        uint64_t tick = 0;
        double scriptMs = 0, physicsMs = 0, playerMs = 0;
        uint32_t bodies = 0, activeBodies = 0;
    };

    // After each tick: its script events and cost. Another World, or one whose tick count went back (Stop, Restart, a
    // level opened), starts the history over; worldReplaced does the same for a new World that has not ticked yet.
    void ticked(const game::World& w);
    // Once a drawn frame (the Profiler): its wall time, the last drawFrame's CPU time and the sum of this frame's ticks.
    struct FrameSample {
        double frameMs = 0, drawMs = 0, scriptMs = 0, physicsMs = 0, playerMs = 0;
        uint32_t ticks = 0;
    };
    void frame(double frameMs, double drawMs);
    const std::deque<FrameSample>& frames() const { return frames_; }
    void worldReplaced(const game::World& w);
    const std::deque<script::Event>& events() const { return events_; }
    const std::deque<Call>& calls() const { return calls_; }
    const std::deque<Sample>& samples() const { return samples_; }
    void clear();

    // The call trace (script::Runtime::onCall, chained after what the host set): every script function call. Follows
    // the World through World::reloaded (it carries onCall over).
    bool tracing() const { return tracing_; }
    void setTracing(game::World& w, bool on);

private:
    std::deque<script::Event> events_;
    std::deque<Call> calls_;
    std::deque<Sample> samples_;
    std::deque<FrameSample> frames_;
    FrameSample pending_; // this frame's ticks so far
    uint64_t lastTick_ = 0;
    size_t callsSeen_ = 0; // calls_ entries made before the last tick ended (the rest belong to the tick running)
    const game::World* world_ = nullptr;
    bool tracing_ = false;
    std::function<void(int32_t, int32_t, int16_t)> previous_; // the onCall before the trace
};

// A runtime row clicked: the indexed instance with that intro uid becomes the selection (the Outliner and Details
// follow). false: no instance of the loaded units has it (notified).
bool selectRuntimeUid(EditorContext& ctx, int32_t uid);

// The process's resident memory (/proc/self/statm), bytes; 0 when unreadable.
uint64_t processRssBytes();

} // namespace ou::editor
