// The agent chat's transcript (docs/agent.md "The Agent panel"): what the user typed, what the agent said, its tool calls.
// Plain data, no UI. Saved per project as text only (no images, no tokens, bounded) and restored when the project opens.
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ou::agent {

// A screenshot a tool returned (or the user attached): kept in memory for the panel's thumbnails, never saved.
struct ChatImage {
    std::string mime = "image/png";
    std::string base64;
};

struct ChatItem {
    enum class Kind : uint8_t { User, Agent, Tool, Note, Error };
    enum class State : uint8_t { Running, Ok, Error, Denied };
    Kind kind = Kind::Note;
    State state = State::Running; // Tool
    std::string text;             // the words; for a Tool its result text
    std::string id, tool, args;   // Tool: the call's id, name (without the server prefix) and arguments as compact JSON
    std::string attachment;       // User: what was sent along ("viewport screenshot, selection: ...")
    std::vector<ChatImage> images;
    bool streaming = false;       // Agent: more text may come
    uint64_t serial = 0;          // unique in a chat (ImGui ids)
};

class Chat {
public:
    std::deque<ChatItem> items;
    std::string sessionId; // the agent CLI's own conversation id (resume), "" none

    ChatItem& add(ChatItem item);
    ChatItem& add(ChatItem::Kind kind, std::string text);
    void appendAgentText(const std::string& delta);   // into the open streaming Agent item, else a new one
    void finishAgentText(const std::string& full);    // the complete text of that message: the item closes
    void closeStreaming();                            // a tool call or the end of the turn: no more text for it
    ChatItem* tool(const std::string& id);            // the latest Tool item with that id
    void clear() { items.clear(), sessionId.clear(); }

    // Text only: {version, sessionId, items: [{kind, text, tool?, args?, state?, attachment?}]}; at most the last
    // `maxItems` items, each text cut to `maxText` characters.
    nlohmann::json toJson(size_t maxItems = 400, size_t maxText = 4000) const;
    // "" = restored (replacing the items), else why not (nothing changed).
    std::string fromJson(const nlohmann::json& j);

private:
    uint64_t serial_ = 0;
};

} // namespace ou::agent
