// The settings' values beyond booleans, numbers and plain text: reading and writing them in JSON,
// and the normalizers a key names in schema/settings.schema.json ("normalize"). The generated code
// (settings_fields.g.cpp) and the hand-written keys (settings.cpp) both use them.
#pragma once

#include "pinned_app.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming): C++/WinRT's own namespace, declared ahead
namespace winrt::Windows::Data::Json {
struct JsonObject;
} // namespace winrt::Windows::Data::Json

namespace vitro {

using JsonObjectRef = const winrt::Windows::Data::Json::JsonObject&;

// A list of strings under `key`: its strings (other values skipped); false, and `out` kept, when it is no array.
bool ReadStringListJson(JsonObjectRef o, const wchar_t* key, std::vector<std::wstring>& out);
void WriteStringListJson(JsonObjectRef o, const wchar_t* key, const std::vector<std::wstring>& list);

// Pinned apps under `key` (pins, menuBarApps), those with neither a path nor an AUMID dropped; false, and
// `out` kept, when it is no array.
bool ReadPinsJson(JsonObjectRef o, const wchar_t* key, std::vector<PinnedApp>& out);
void WritePinsJson(JsonObjectRef o, const wchar_t* key, const std::vector<PinnedApp>& pins);

// A colour "#RRGGBB" under `key`; false, and `tint` kept, when it is not one.
bool ReadTintJson(JsonObjectRef o, const wchar_t* key, uint32_t& tint);
std::wstring TintText(uint32_t tint);

// The normalizers. Strings: each entry trimmed of ASCII white space, the empty ones dropped, at most
// `maxCount`. Folders, Files: the same, then each path once (case and slashes aside); Folders also
// drops trailing slashes (not a root's). Language: a locale tag, else auto; the old zh is zh-Hans.
void NormalizeStrings(std::vector<std::wstring>& list, size_t maxCount = SIZE_MAX);
void NormalizeFolders(std::vector<std::wstring>& list, size_t maxCount);
void NormalizeFiles(std::vector<std::wstring>& list, size_t maxCount);
void NormalizeLanguage(std::wstring& language);

} // namespace vitro
