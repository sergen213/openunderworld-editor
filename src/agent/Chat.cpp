#include "agent/Chat.hpp"

#include <algorithm>

namespace ou::agent {

using Json = nlohmann::json;

namespace {
const char* const kKinds[] = {"user", "agent", "tool", "note", "error"};
const char* const kStates[] = {"running", "ok", "error", "denied"};

// UTF-8 safe cut to at most n bytes.
std::string cut(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    size_t k = n;
    while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
    return s.substr(0, k) + " ...";
}
} // namespace

ChatItem& Chat::add(ChatItem item) {
    item.serial = ++serial_;
    items.push_back(std::move(item));
    return items.back();
}

ChatItem& Chat::add(ChatItem::Kind kind, std::string text) {
    ChatItem i;
    i.kind = kind, i.text = std::move(text);
    return add(std::move(i));
}

void Chat::appendAgentText(const std::string& delta) {
    if (items.empty() || items.back().kind != ChatItem::Kind::Agent || !items.back().streaming) {
        ChatItem i;
        i.kind = ChatItem::Kind::Agent, i.streaming = true;
        add(std::move(i));
    }
    items.back().text += delta;
}

void Chat::finishAgentText(const std::string& full) {
    if (items.empty() || items.back().kind != ChatItem::Kind::Agent || !items.back().streaming) {
        if (full.empty()) return;
        ChatItem i;
        i.kind = ChatItem::Kind::Agent;
        add(std::move(i));
    }
    items.back().text = full, items.back().streaming = false;
}

void Chat::closeStreaming() {
    for (auto it = items.rbegin(); it != items.rend() && it->kind == ChatItem::Kind::Agent; ++it) it->streaming = false;
}

ChatItem* Chat::tool(const std::string& id) {
    for (auto it = items.rbegin(); it != items.rend(); ++it)
        if (it->kind == ChatItem::Kind::Tool && it->id == id) return &*it;
    return nullptr;
}

Json Chat::toJson(size_t maxItems, size_t maxText) const {
    Json out = {{"version", 1}, {"sessionId", sessionId}, {"items", Json::array()}};
    const size_t from = items.size() > maxItems ? items.size() - maxItems : 0;
    for (size_t i = from; i < items.size(); ++i) {
        const ChatItem& it = items[i];
        Json j = {{"kind", kKinds[int(it.kind)]}, {"text", cut(it.text, maxText)}};
        if (it.kind == ChatItem::Kind::Tool) j["tool"] = it.tool, j["args"] = cut(it.args, 600), j["state"] = kStates[int(it.state == ChatItem::State::Running ? ChatItem::State::Error : it.state)];
        if (!it.attachment.empty()) j["attachment"] = it.attachment;
        out["items"].push_back(std::move(j));
    }
    return out;
}

std::string Chat::fromJson(const Json& j) {
    if (!j.is_object() || j.value("version", 0) != 1 || !j.contains("items") || !j["items"].is_array()) return "not an agent chat file (version 1)";
    std::deque<ChatItem> loaded;
    uint64_t serial = 0;
    for (const Json& e : j["items"]) {
        if (!e.is_object() || !e.value("text", Json()).is_string()) return "an item has no text";
        ChatItem it;
        const std::string kind = e.value("kind", "");
        const auto k = std::find(std::begin(kKinds), std::end(kKinds), kind);
        if (k == std::end(kKinds)) return "unknown item kind '" + kind + "'";
        it.kind = ChatItem::Kind(k - std::begin(kKinds));
        it.text = e["text"].get<std::string>();
        it.tool = e.value("tool", ""), it.args = e.value("args", ""), it.attachment = e.value("attachment", "");
        const auto s = std::find(std::begin(kStates), std::end(kStates), e.value("state", "ok"));
        it.state = s == std::end(kStates) ? ChatItem::State::Ok : ChatItem::State(s - std::begin(kStates));
        it.serial = ++serial;
        loaded.push_back(std::move(it));
    }
    items = std::move(loaded), serial_ = serial;
    sessionId = j.value("sessionId", "");
    return "";
}

} // namespace ou::agent
