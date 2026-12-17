// What the account modules share (dev_docs/06): quota windows, failures, and JSON helpers over
// Windows.Data.Json.
#pragma once

#include "accounts/quota.h"

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace vitro::accounts {

using winrt::Windows::Data::Json::JsonArray;
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValue;

// Auth: the service refused the token (sign in again); Http: anything else on the way; Invalid: bad input or data.
enum class FailKind { None, Auth, Http, Invalid };

struct Fail {
    FailKind kind = FailKind::None;
    std::wstring message;
};

template<class T> struct Result {
    std::optional<T> value;
    Fail fail;
    Result() = default;
    Result(T v) : value(std::move(v)) {}
    Result(Fail f) : fail(std::move(f)) {}
    explicit operator bool() const { return value.has_value(); }
};

inline Fail Failure(FailKind kind, std::wstring message) { return {kind, std::move(message)}; }

int64_t NowMs();

// JSON: a missing or mistyped member reads as empty.
std::wstring Str(const JsonObject& o, std::wstring_view key);
std::optional<double> Num(const JsonObject& o, std::wstring_view key);
JsonObject Obj(const JsonObject& o, std::wstring_view key); // nullptr when absent
JsonObject ParseObject(std::string_view utf8);            // nullptr when not an object
JsonObject Clone(const JsonObject& o);
std::string ToUtf8(const JsonObject& o);
void SetStr(JsonObject& o, std::wstring_view key, std::wstring_view value);
void SetNum(JsonObject& o, std::wstring_view key, double value);

// ms since the epoch of an RFC 3339 time; nullopt when it is not one.
std::optional<int64_t> ParseRfc3339(std::wstring_view text);
std::wstring FormatRfc3339(int64_t ms);
// A response body for an error message: at most 300 characters.
std::wstring Excerpt(std::string_view body);
std::string Base64UrlEncode(const void* data, size_t size);
std::optional<std::string> Base64UrlDecode(std::string_view text);

// The whole file as bytes; empty when it does not exist (`exists` false).
bool ReadFileBytes(const std::filesystem::path& path, std::string& bytes, bool& exists);
// Write through a temporary file and a rename.
bool WriteFileAtomic(const std::filesystem::path& path, const std::string& bytes);

} // namespace vitro::accounts
