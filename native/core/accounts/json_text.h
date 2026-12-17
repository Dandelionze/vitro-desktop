// Edits a JSON object's text by one top-level member, keeping every other byte as it was (dev_docs/06).
// For files another program owns (the Claude CLI's .credentials.json and .claude.json): a round trip
// through a parser would reorder their keys and reformat their numbers.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace vitro::json_text {

struct Span {
    size_t begin = 0, end = 0;
};

// The value of `key` in the top-level object `text`; nullopt when absent or when `text` is not an object.
std::optional<Span> FindMember(std::string_view text, std::string_view key);
// Whether `text` is one JSON object (blank text is not).
bool IsObject(std::string_view text);
// `text` with `key` set to `value` (JSON text): replaced in place, or appended. Blank `text` becomes a new
// object. nullopt when `text` is not blank and not an object.
std::optional<std::string> SetMember(std::string_view text, std::string_view key, std::string_view value);
// `text` without `key`; nullopt when `text` is not an object.
std::optional<std::string> RemoveMember(std::string_view text, std::string_view key);

} // namespace vitro::json_text
