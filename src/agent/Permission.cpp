#include "agent/Permission.hpp"

namespace ou::agent {

const char* modeName(Mode m) { return m == Mode::ReadOnly ? "read-only" : m == Mode::Ask ? "ask" : "auto"; }

const char* className(Class c) {
    switch (c) {
    case Class::Read: return "read";
    case Class::View: return "view";
    case Class::Mutate: return "mutate";
    case Class::Destructive: return "destructive";
    case Class::Forbidden: return "forbidden";
    }
    return "?";
}

bool parseMode(const std::string& s, Mode& out) {
    if (s == "read-only" || s == "readonly") out = Mode::ReadOnly;
    else if (s == "ask") out = Mode::Ask;
    else if (s == "auto") out = Mode::Auto;
    else return false;
    return true;
}

Verdict decide(Mode mode, Class cls, const Grants& grants, const std::string& grantKey) {
    using K = Verdict::Kind;
    switch (cls) {
    case Class::Forbidden: return {K::Deny, "this is not available to the agent"};
    case Class::Read:
    case Class::View: return {K::Allow, ""};
    case Class::Mutate:
        if (mode == Mode::ReadOnly) return {K::Deny, "the editor is in Read only mode: the user has not allowed changes (probes, screenshots and the log still work)"};
        if (mode == Mode::Auto || grants.keys.contains("mutate")) return {K::Allow, ""};
        return {K::Ask, ""};
    case Class::Destructive:
        if (mode == Mode::ReadOnly) return {K::Deny, "the editor is in Read only mode: the user has not allowed changes"};
        if (grants.keys.contains(grantKey)) return {K::Allow, ""};
        return {K::Ask, ""};
    }
    return {K::Deny, "unknown class"};
}

} // namespace ou::agent
