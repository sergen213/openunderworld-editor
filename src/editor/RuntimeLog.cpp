#include "editor/RuntimeLog.hpp"

#include <cstdio>

#include <unistd.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {

void RuntimeLog::clear() {
    events_.clear(), calls_.clear(), samples_.clear();
    lastTick_ = 0, callsSeen_ = 0;
}

void RuntimeLog::worldReplaced(const game::World& w) {
    if (&w != world_ || w.ticks() < lastTick_) clear(), world_ = &w, lastTick_ = w.ticks();
}

void RuntimeLog::ticked(const game::World& w) {
    const uint64_t now = w.ticks();
    if (&w != world_ || now <= lastTick_) { // a new World: keep only the calls its first tick made
        calls_.erase(calls_.begin(), calls_.begin() + std::ptrdiff_t(callsSeen_));
        for (auto& call : calls_) call.tick = now;
        events_.clear(), samples_.clear();
        world_ = &w;
    }
    lastTick_ = now;
    for (const auto& e : w.script().events()) events_.push_back(e);
    while (events_.size() > kMaxEvents) events_.pop_front();
    samples_.push_back({now, w.tickTimes.scriptMs, w.tickTimes.physicsMs, w.tickTimes.playerMs, w.physics().bodyCount(), w.physics().activeBodyCount()});
    while (samples_.size() > kMaxSamples) samples_.pop_front();
    while (calls_.size() > kMaxCalls) calls_.pop_front();
    pending_.scriptMs += w.tickTimes.scriptMs, pending_.physicsMs += w.tickTimes.physicsMs, pending_.playerMs += w.tickTimes.playerMs;
    ++pending_.ticks;
    callsSeen_ = calls_.size();
}

void RuntimeLog::frame(double frameMs, double drawMs) {
    pending_.frameMs = frameMs, pending_.drawMs = drawMs;
    frames_.push_back(std::exchange(pending_, {}));
    while (frames_.size() > kMaxSamples) frames_.pop_front();
}

void RuntimeLog::setTracing(game::World& w, bool on) {
    if (on == tracing_) return;
    tracing_ = on;
    auto& onCall = w.script().onCall;
    if (on) {
        previous_ = onCall;
        onCall = [this, prev = previous_](int32_t source, int32_t target, int16_t vt) {
            if (prev) prev(source, target, vt);
            calls_.push_back({lastTick_ + 1, source, target, vt}); // the tick running (ticked trims to kMaxCalls)
        };
    } else {
        onCall = std::exchange(previous_, {});
    }
}

uint64_t processRssBytes() {
    unsigned long long size = 0, resident = 0;
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    const int n = std::fscanf(f, "%llu %llu", &size, &resident);
    std::fclose(f);
    return n == 2 ? resident * uint64_t(sysconf(_SC_PAGESIZE)) : 0;
}

bool selectRuntimeUid(EditorContext& ctx, int32_t uid) {
    ctx.refreshInstances();
    const auto k = ctx.instances.keyForUid(uid);
    if (!k) {
        ctx.notify.warn("Intro " + std::to_string(uid) + " is not an instance of the loaded units (spawned at runtime?).");
        return false;
    }
    ctx.selection.select(*k);
    return true;
}

} // namespace ou::editor
