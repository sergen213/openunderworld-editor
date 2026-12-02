// Stable identity of a placed thing in a unit (docs/ARCHITECTURE.md §4 "Instance identity").
#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ou::edit {

enum class Kind : uint8_t {
    Intro,  // formats::Intro, id = uniqueId (retail, or an editor uid: formats::isEditorUid)
    Imf,    // formats::Unit::imfs index
    Light,  // formats::Unit::environment.lights index
    Portal, // formats::Unit::portals index (read only)
};

struct Key {
    std::string unit;
    Kind kind = Kind::Intro;
    int64_t id = 0;
    auto operator<=>(const Key&) const = default;
    // "intro:123", "imf:4", "light:0", "portal:2": the key within its unit (document metadata keys).
    std::string local() const;
    static std::optional<Key> parseLocal(std::string unit, std::string_view local);
};

const char* kindName(Kind k);

} // namespace ou::edit
