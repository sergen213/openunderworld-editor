#include "agent/Bridge.hpp"

#include <algorithm>

#include "agent/Mcp.hpp"

namespace ou::agent {

Bridge::Bridge() = default;
Bridge::~Bridge() { stop(); }

void Bridge::addTool(ToolDef t) { tools_.push_back(std::move(t)); }

const ToolDef* Bridge::find(const std::string& name) const {
    const auto it = std::ranges::find(tools_, name, &ToolDef::name);
    return it == tools_.end() ? nullptr : &*it;
}

Json Bridge::listTools() const {
    Json out = Json::array();
    for (const auto& t : tools_)
        out.push_back({{"name", t.name},
                       {"title", t.title.empty() ? t.name : t.title},
                       {"description", t.description},
                       {"inputSchema", t.inputSchema},
                       {"annotations", {{"readOnlyHint", t.readOnlyHint}, {"destructiveHint", t.destructiveHint}, {"openWorldHint", false}}}});
    return out;
}

std::string Bridge::start(Session& out, const std::string& runtimeDir) {
    if (listener_.running()) return "the agent bridge is already running";
    closed_ = false;
    const std::string token = randomToken();
    const std::string why = listener_.start(
        token,
        [this](int fd) {
            McpConnection c(*this, fd);
            c.serve();
        },
        runtimeDir);
    if (!why.empty()) return why;
    out.socketPath = listener_.path(), out.token = token;
    grants_.clear();
    return "";
}

void Bridge::stop() {
    if (!listener_.running()) return;
    closed_ = true;
    // Calls waiting for the main thread end now (their connection threads are blocked on them), then the connections.
    std::deque<std::shared_ptr<Request>> drop;
    {
        std::lock_guard lock(mutex_);
        drop.swap(inbox_);
        live_.clear();
    }
    for (auto& r : drop) r->done.set_value(ToolResult::error("the agent session ended"));
    if (running_) {
        running_->req->done.set_value(ToolResult::error("the agent session ended"));
        running_.reset();
        if (hooks.cancelAsk) hooks.cancelAsk();
    }
    listener_.stop();
}

std::string Bridge::labelOf(const std::string& msg) {
    std::string out;
    size_t words = 0;
    bool inWord = false;
    for (const unsigned char c : msg) {
        const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
        if (space) {
            if (inWord && ++words >= 6) break;
            inWord = false;
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            inWord = true;
            if (c >= 0x20) out += char(c);
        }
        if (out.size() >= 48) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // a multi-byte character cut at the end: drop its lead bytes
    while (!out.empty() && (uint8_t(out.back()) & 0xC0) == 0x80) out.pop_back();
    if (!out.empty() && uint8_t(out.back()) >= 0xC0) out.pop_back();
    return "Agent: " + (out.empty() ? std::string("(no message)") : out);
}

void Bridge::beginTurn(const std::string& userMessage) {
    turn_ = ++turnCounter_;
    turnLabel_ = labelOf(userMessage);
    turnCalls_ = turnMutations_ = 0;
    cancelled_ = false;
}

void Bridge::endTurn() { turn_ = 0; }

size_t Bridge::pendingCalls() const {
    std::lock_guard lock(mutex_);
    return inbox_.size() + (running_ ? 1 : 0);
}

std::shared_ptr<Bridge::Request> Bridge::submit(std::string tool, Json args, std::future<ToolResult>& result) {
    auto r = std::make_shared<Request>();
    r->tool = std::move(tool), r->args = std::move(args);
    result = r->done.get_future();
    std::lock_guard lock(mutex_);
    if (closed_) {
        r->done.set_value(ToolResult::error("the agent session ended"));
        return r;
    }
    r->id = nextId_++;
    inbox_.push_back(r);
    live_[r->id] = r;
    return r;
}

void Bridge::abandon(uint64_t id) {
    std::lock_guard lock(mutex_);
    if (const auto it = live_.find(id); it != live_.end())
        if (auto r = it->second.lock()) r->abandoned = true;
}

void Bridge::record(uint64_t, CallRecord rec) {
    transcript_.push_back(std::move(rec));
    while (transcript_.size() > 1000) transcript_.pop_front();
}

void Bridge::finish(std::shared_ptr<Request>& req, ToolResult r, CallRecord::Status st, const Classified* how, Class cls, const std::string& tool, double ms) {
    CallRecord rec;
    rec.id = req->id, rec.turn = turn_, rec.tool = tool, rec.describe = how ? how->describe : "", rec.cls = cls, rec.status = st, rec.ms = ms;
    rec.summary = r.summary;
    // the transcript's row of this call: updated in place when it was queued as Running / Asking
    const auto it = std::ranges::find(transcript_, req->id, &CallRecord::id);
    if (it != transcript_.end()) {
        rec.describe = it->describe.empty() ? rec.describe : it->describe;
        *it = rec;
    } else {
        record(req->id, rec);
    }
    if (hooks.finished) hooks.finished(rec);
    {
        std::lock_guard lock(mutex_);
        live_.erase(req->id);
    }
    req->done.set_value(std::move(r));
}

void Bridge::cancel(const std::string& why) {
    cancelled_ = true;
    paused_ = false; // Stop ends a pause too: what comes next is refused, not held
    std::deque<std::shared_ptr<Request>> drop;
    {
        std::lock_guard lock(mutex_);
        drop.swap(inbox_);
    }
    for (auto& r : drop) finish(r, ToolResult::error("cancelled: " + why + ". Do not call more tools; end your turn."), CallRecord::Status::Cancelled, nullptr, Class::Read, r->tool, 0);
    if (running_) {
        auto r = std::move(*running_);
        running_.reset();
        if (hooks.cancelAsk) hooks.cancelAsk();
        finish(r.req, ToolResult::error("cancelled: " + why + ". Do not call more tools; end your turn."), CallRecord::Status::Cancelled, &r.how, r.cls, r.call.tool, 0);
    }
    if (hooks.stopped) hooks.stopped();
}

void Bridge::admit(std::shared_ptr<Request> req) {
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now();
    const ToolDef* def = find(req->tool);
    if (req->abandoned) return finish(req, ToolResult::error("cancelled by the client"), CallRecord::Status::Cancelled, nullptr, Class::Read, req->tool, 0);
    if (!def) return finish(req, ToolResult::error("unknown tool " + req->tool), CallRecord::Status::Error, nullptr, Class::Read, req->tool, 0);
    if (cancelled_)
        return finish(req, ToolResult::error("the user stopped this turn. Do not call more tools; end your turn."), CallRecord::Status::Cancelled, nullptr, Class::Read, req->tool, 0);
    Classified how = def->classify ? def->classify(req->args) : Classified{};
    if (how.describe.empty()) how.describe = req->args.is_null() ? std::string() : req->args.dump().substr(0, 120);
    if (!how.refuse.empty()) return finish(req, ToolResult::error(how.refuse), CallRecord::Status::Error, &how, how.cls, req->tool, 0);
    if (!turn_) beginTurn("(session)"); // calls outside a user turn (another MCP client): one implicit turn
    const bool mutating = how.cls == Class::Mutate || how.cls == Class::Destructive;
    while (!recent_.empty() && now - recent_.front() > std::chrono::minutes(1)) recent_.pop_front();
    auto refuse = [&](const std::string& why) {
        finish(req, ToolResult::error(why), CallRecord::Status::Denied, &how, how.cls, req->tool, 0);
    };
    if (turnCalls_ >= limits.maxCallsPerTurn)
        return refuse("this turn reached its limit of " + std::to_string(limits.maxCallsPerTurn) + " tool calls. Stop and tell the user what is done and what remains; the user can ask you to continue.");
    if (mutating && turnMutations_ >= limits.maxMutationsPerTurn)
        return refuse("this turn reached its limit of " + std::to_string(limits.maxMutationsPerTurn) + " changes. Stop and tell the user what is done and what remains.");
    if (int(recent_.size()) >= limits.maxCallsPerMinute) return refuse("too many tool calls in the last minute (" + std::to_string(limits.maxCallsPerMinute) + "): wait a moment, then continue");
    const Verdict v = decide(mode_, how.cls, grants_, how.grantKey);
    if (v.kind == Verdict::Kind::Deny) return refuse("refused: " + v.why);
    ++turnCalls_, ++totalCalls_;
    recent_.push_back(now);
    if (mutating) ++turnMutations_;
    Running r;
    r.req = req, r.call.id = req->id, r.call.turn = turn_, r.call.tool = req->tool, r.call.args = req->args, r.how = how, r.cls = how.cls, r.def = def, r.started = now;
    CallRecord rec;
    rec.id = req->id, rec.turn = turn_, rec.tool = req->tool, rec.describe = how.describe, rec.cls = how.cls;
    if (v.kind == Verdict::Kind::Ask) {
        r.phase = Running::Phase::Asking;
        rec.status = CallRecord::Status::Asking;
        record(req->id, rec);
        running_ = std::move(r);
        if (!hooks.ask) { // nobody to ask: refused
            auto rr = std::move(*running_);
            running_.reset();
            return finish(rr.req, ToolResult::error("refused: the user cannot be asked"), CallRecord::Status::Denied, &rr.how, rr.cls, rr.call.tool, 0);
        }
        const uint64_t id = req->id;
        hooks.ask({id, req->tool, how.describe, how.cls, turnLabel_}, [this, id](Answer a) {
            if (running_ && running_->req->id == id) running_->answer = a;
        });
        return;
    }
    rec.status = CallRecord::Status::Running;
    record(req->id, rec);
    running_ = std::move(r);
}

void Bridge::step(Running& r) {
    if (r.phase == Running::Phase::Asking) {
        if (!r.answer) return;
        if (*r.answer == Answer::Deny) {
            auto rr = std::move(*running_);
            running_.reset();
            return finish(rr.req, ToolResult::error("the user denied this call (" + rr.how.describe + "). Do not retry it; ask the user how to proceed."),
                          CallRecord::Status::Denied, &rr.how, rr.cls, rr.call.tool, 0);
        }
        if (*r.answer == Answer::AllowChat) grants_.keys.insert(grantFor(r.cls, r.how.grantKey));
        r.phase = Running::Phase::Running;
        for (auto& rec : transcript_)
            if (rec.id == r.req->id) rec.status = CallRecord::Status::Running;
    }
    if (r.call.frames == 0 && hooks.beforeRun && (r.cls == Class::Mutate || r.cls == Class::Destructive)) hooks.beforeRun(r.call, r.cls);
    ToolResult res = r.def->run(r.call);
    ++r.call.frames;
    if (res.pending) return;
    auto rr = std::move(*running_);
    running_.reset();
    if (hooks.afterRun && (rr.cls == Class::Mutate || rr.cls == Class::Destructive)) hooks.afterRun(rr.call, rr.cls);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rr.started).count();
    const bool err = res.isError;
    finish(rr.req, std::move(res), err ? CallRecord::Status::Error : CallRecord::Status::Ok, &rr.how, rr.cls, rr.call.tool, ms);
}

void Bridge::pump() {
    for (int guard = 0; guard < 16; ++guard) {
        if (running_) {
            if (running_->req->abandoned && running_->phase == Running::Phase::Asking) {
                if (hooks.cancelAsk) hooks.cancelAsk();
                auto rr = std::move(*running_);
                running_.reset();
                finish(rr.req, ToolResult::error("cancelled by the client"), CallRecord::Status::Cancelled, &rr.how, rr.cls, rr.call.tool, 0);
                continue;
            }
            if (paused_ && running_->phase == Running::Phase::Running && running_->call.frames == 0) return; // not started: held
            const bool wasRunning = running_.has_value();
            step(*running_);
            if (running_ || !wasRunning) return; // pending (or asking): the next frame
            continue;
        }
        if (paused_) return;
        std::shared_ptr<Request> next;
        {
            std::lock_guard lock(mutex_);
            if (inbox_.empty()) return;
            next = std::move(inbox_.front());
            inbox_.pop_front();
        }
        admit(std::move(next));
    }
}

} // namespace ou::agent
