#include "accounts/json_text.h"

#include <cstring>
#include <vector>

namespace vitro::json_text {
namespace {
constexpr size_t npos = std::string_view::npos;

bool Blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

size_t SkipBlank(std::string_view t, size_t i)
{
    while (i < t.size() && Blank(t[i]))
        ++i;
    return i;
}

// t[i] is the opening quote; returns the index after the closing one.
size_t SkipString(std::string_view t, size_t i)
{
    for (++i; i < t.size(); ++i) {
        if (t[i] == '\\')
            ++i;
        else if (t[i] == '"')
            return i + 1;
    }
    return npos;
}

size_t SkipValue(std::string_view t, size_t i)
{
    if (i >= t.size())
        return npos;
    if (t[i] == '"')
        return SkipString(t, i);
    if (t[i] == '{' || t[i] == '[') {
        int depth = 0;
        while (i < t.size()) {
            const char c = t[i];
            if (c == '"') {
                i = SkipString(t, i);
                if (i == npos)
                    return npos;
                continue;
            }
            if (c == '{' || c == '[')
                ++depth;
            else if ((c == '}' || c == ']') && --depth == 0)
                return i + 1;
            ++i;
        }
        return npos;
    }
    size_t j = i;
    while (j < t.size() && !Blank(t[j]) && !std::strchr(",}]", t[j]))
        ++j;
    return j == i ? npos : j;
}

struct Member {
    Span key, value; // key: with its quotes
};

struct Object {
    size_t open = 0, close = 0;
    std::vector<Member> members;
};

std::optional<Object> Parse(std::string_view t)
{
    Object o;
    size_t i = SkipBlank(t, 0);
    if (i >= t.size() || t[i] != '{')
        return std::nullopt;
    o.open = i;
    i = SkipBlank(t, i + 1);
    if (i < t.size() && t[i] == '}') {
        o.close = i;
    } else {
        for (;;) {
            if (i >= t.size() || t[i] != '"')
                return std::nullopt;
            Member m;
            m.key = {i, SkipString(t, i)};
            if (m.key.end == npos)
                return std::nullopt;
            i = SkipBlank(t, m.key.end);
            if (i >= t.size() || t[i] != ':')
                return std::nullopt;
            i = SkipBlank(t, i + 1);
            m.value = {i, SkipValue(t, i)};
            if (m.value.end == npos)
                return std::nullopt;
            o.members.push_back(m);
            i = SkipBlank(t, m.value.end);
            if (i < t.size() && t[i] == ',') {
                i = SkipBlank(t, i + 1);
                continue;
            }
            if (i < t.size() && t[i] == '}') {
                o.close = i;
                break;
            }
            return std::nullopt;
        }
    }
    if (SkipBlank(t, o.close + 1) != t.size())
        return std::nullopt;
    return o;
}

std::string Quoted(std::string_view key) { return "\"" + std::string(key) + "\""; }

const Member* Find(std::string_view t, const Object& o, std::string_view key)
{
    const std::string quoted = Quoted(key);
    for (const Member& m : o.members)
        if (t.substr(m.key.begin, m.key.end - m.key.begin) == quoted)
            return &m;
    return nullptr;
}
} // namespace

bool IsObject(std::string_view text) { return Parse(text).has_value(); }

std::optional<Span> FindMember(std::string_view text, std::string_view key)
{
    const auto o = Parse(text);
    if (!o)
        return std::nullopt;
    const Member* m = Find(text, *o, key);
    return m ? std::optional<Span>(m->value) : std::nullopt;
}

std::optional<std::string> SetMember(std::string_view text, std::string_view key, std::string_view value)
{
    if (SkipBlank(text, 0) == text.size())
        return "{\n  " + Quoted(key) + ": " + std::string(value) + "\n}\n";
    const auto o = Parse(text);
    if (!o)
        return std::nullopt;
    std::string out(text);
    if (const Member* m = Find(text, *o, key))
        return out.replace(m->value.begin, m->value.end - m->value.begin, value);
    if (o->members.empty())
        return out.replace(o->open, o->close + 1 - o->open, "{\n  " + Quoted(key) + ": " + std::string(value) + "\n}");
    // After the last member, on a line of its own indented like that member when the object is multi-line.
    const Member& last = o->members.back();
    const size_t lineStart = text.find_last_of('\n', last.key.begin);
    std::string separator = ", ";
    if (lineStart != npos && lineStart > o->open)
        separator = ",\n" + std::string(text.substr(lineStart + 1, last.key.begin - lineStart - 1));
    return out.insert(last.value.end, separator + Quoted(key) + ": " + std::string(value));
}

std::optional<std::string> RemoveMember(std::string_view text, std::string_view key)
{
    const auto o = Parse(text);
    if (!o)
        return std::nullopt;
    const Member* m = Find(text, *o, key);
    if (!m)
        return std::string(text);
    std::string out(text);
    const size_t index = size_t(m - o->members.data());
    if (index + 1 < o->members.size()) // up to the next member, taking the comma with it
        return out.erase(m->key.begin, o->members[index + 1].key.begin - m->key.begin);
    if (index > 0) // the last one: from the previous member's end
        return out.erase(o->members[index - 1].value.end, m->value.end - o->members[index - 1].value.end);
    return out.erase(o->open + 1, o->close - o->open - 1);
}

} // namespace vitro::json_text
