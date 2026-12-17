#include "settings_values.h"

#include "win32_path.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <string_view>
#include <unordered_set>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace {

bool IsFolderSlash(wchar_t ch) { return ch == L'\\' || ch == L'/'; }

bool IsFolderRootSlash(const std::wstring& path)
{
    if (path.size() == 1)
        return IsFolderSlash(path[0]);
    if (path.size() == 2)
        return path[0] == L'\\' && path[1] == L'\\';
    if (path.size() == 3)
        return std::iswalpha(static_cast<wint_t>(path[0])) != 0 && path[1] == L':' && IsFolderSlash(path[2]);
    if (path.size() == 7 && (path.starts_with(L"\\\\?\\") || path.starts_with(L"\\\\.\\")))
        return std::iswalpha(static_cast<wint_t>(path[4])) != 0 && path[5] == L':' && IsFolderSlash(path[6]);
    return false;
}

std::wstring PathDedupeKey(std::wstring path)
{
    for (wchar_t& ch : path) {
        if (ch == L'/')
            ch = L'\\';
    }
    return FoldCase(path);
}

void NormalizePaths(std::vector<std::wstring>& list, size_t maxCount, bool stripTrailingSlashes)
{
    NormalizeStrings(list);
    std::vector<std::wstring> deduped;
    deduped.reserve(std::min(list.size(), maxCount));
    std::unordered_set<std::wstring> seen;
    for (auto& entry : list) {
        if (stripTrailingSlashes)
            while (!entry.empty() && IsFolderSlash(entry.back()) && !IsFolderRootSlash(entry))
                entry.pop_back();
        if (entry.empty())
            continue;
        if (seen.insert(PathDedupeKey(entry)).second) {
            deduped.push_back(std::move(entry));
            if (deduped.size() >= maxCount)
                break;
        }
    }
    list = std::move(deduped);
}

} // namespace

bool ReadStringListJson(JsonObjectRef o, const wchar_t* key, std::vector<std::wstring>& out)
{
    if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::Array)
        return false;
    std::vector<std::wstring> items;
    for (const auto& v : o.GetNamedArray(key))
        if (v.ValueType() == json::JsonValueType::String)
            items.emplace_back(v.GetString());
    out = std::move(items);
    return true;
}

void WriteStringListJson(JsonObjectRef o, const wchar_t* key, const std::vector<std::wstring>& list)
{
    json::JsonArray a;
    for (const std::wstring& item : list)
        a.Append(json::JsonValue::CreateStringValue(item));
    o.SetNamedValue(key, a);
}

bool ReadPinsJson(JsonObjectRef o, const wchar_t* key, std::vector<PinnedApp>& out)
{
    if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::Array)
        return false;
    std::vector<PinnedApp> pins;
    for (const auto& v : o.GetNamedArray(key)) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        auto e = v.GetObject();
        auto str = [&](const wchar_t* k) {
            return e.HasKey(k) && e.GetNamedValue(k).ValueType() == json::JsonValueType::String ? std::wstring(e.GetNamedString(k)) : std::wstring();
        };
        PinnedApp p{str(L"name"), str(L"path"), str(L"args"), str(L"aumid")};
        if (e.HasKey(L"multipleWindows") && e.GetNamedValue(L"multipleWindows").ValueType() == json::JsonValueType::Boolean)
            p.multipleWindows = e.GetNamedBoolean(L"multipleWindows");
        if (!p.path.empty() || !p.aumid.empty())
            pins.push_back(std::move(p));
    }
    out = std::move(pins);
    return true;
}

void WritePinsJson(JsonObjectRef o, const wchar_t* key, const std::vector<PinnedApp>& pins)
{
    json::JsonArray a;
    for (const auto& p : pins) {
        json::JsonObject e;
        e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(p.name));
        e.SetNamedValue(L"path", json::JsonValue::CreateStringValue(p.path));
        e.SetNamedValue(L"args", json::JsonValue::CreateStringValue(p.args));
        e.SetNamedValue(L"aumid", json::JsonValue::CreateStringValue(p.aumid));
        if (p.multipleWindows)
            e.SetNamedValue(L"multipleWindows", json::JsonValue::CreateBooleanValue(*p.multipleWindows));
        a.Append(e);
    }
    o.SetNamedValue(key, a);
}

bool ReadTintJson(JsonObjectRef o, const wchar_t* key, uint32_t& tint)
{
    if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::String)
        return false;
    std::wstring t(o.GetNamedString(key));
    auto hex = [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'); };
    if (t.size() != 7 || t[0] != L'#' || !std::all_of(t.begin() + 1, t.end(), hex))
        return false;
    tint = static_cast<uint32_t>(wcstoul(t.c_str() + 1, nullptr, 16));
    return true;
}

std::wstring TintText(uint32_t tint)
{
    wchar_t text[8];
    swprintf_s(text, L"#%06X", tint & 0xFFFFFF);
    return text;
}

void NormalizeStrings(std::vector<std::wstring>& list, size_t maxCount)
{
    constexpr std::wstring_view kAsciiWs = L" \t\r\n\v\f";
    for (auto& entry : list) {
        const size_t first = entry.find_first_not_of(kAsciiWs);
        if (first == std::wstring::npos) {
            entry.clear();
            continue;
        }
        entry = entry.substr(first, entry.find_last_not_of(kAsciiWs) - first + 1);
    }
    std::erase_if(list, [](const std::wstring& entry) { return entry.empty(); });
    if (list.size() > maxCount)
        list.resize(maxCount);
}

void NormalizeFolders(std::vector<std::wstring>& list, size_t maxCount) { NormalizePaths(list, maxCount, true); }

void NormalizeFiles(std::vector<std::wstring>& list, size_t maxCount) { NormalizePaths(list, maxCount, false); }

// Only the interface languages Vitro ships (locales/manifest.json): any other value, a language
// dropped since (ru, tr), follows Windows again. The old "zh" reads as zh-Hans.
void NormalizeLanguage(std::wstring& language)
{
    if (language == L"zh")
        language = L"zh-Hans";
    else if (language != L"en" && language != L"zh-Hans")
        language = L"auto";
}

} // namespace vitro
