#include "accounts/account_common.h"

#include "utf8_util.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>

namespace vitro::accounts {
namespace json = winrt::Windows::Data::Json;

int64_t NowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring Str(const JsonObject& o, std::wstring_view key)
{
    if (!o)
        return {};
    const auto v = o.TryLookup(winrt::hstring(key));
    return v && v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}

std::optional<double> Num(const JsonObject& o, std::wstring_view key)
{
    if (!o)
        return std::nullopt;
    const auto v = o.TryLookup(winrt::hstring(key));
    return v && v.ValueType() == json::JsonValueType::Number ? std::optional<double>(v.GetNumber()) : std::nullopt;
}

JsonObject Obj(const JsonObject& o, std::wstring_view key)
{
    if (!o)
        return nullptr;
    const auto v = o.TryLookup(winrt::hstring(key));
    return v && v.ValueType() == json::JsonValueType::Object ? v.GetObject() : nullptr;
}

JsonObject ParseObject(std::string_view utf8)
{
    JsonObject o{nullptr};
    if (utf8.empty() || !JsonObject::TryParse(Utf8ToWide(utf8), o))
        return nullptr;
    return o;
}

JsonObject Clone(const JsonObject& o) { return o ? JsonObject::Parse(o.Stringify()) : JsonObject(); }

std::string ToUtf8(const JsonObject& o) { return WideToUtf8(std::wstring(o.Stringify())); }

// Copied into hstrings: a view need not end in a NUL, which winrt's by-reference strings require.
void SetStr(JsonObject& o, std::wstring_view key, std::wstring_view value)
{
    o.SetNamedValue(winrt::hstring(key), JsonValue::CreateStringValue(winrt::hstring(value)));
}

void SetNum(JsonObject& o, std::wstring_view key, double value) { o.SetNamedValue(winrt::hstring(key), JsonValue::CreateNumberValue(value)); }

namespace {
// Days since 1970-01-01 of a proleptic Gregorian date (Howard Hinnant's days_from_civil).
int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}
} // namespace

std::optional<int64_t> ParseRfc3339(std::wstring_view t)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0, used = 0;
    const std::wstring text(t);
    if (swscanf_s(text.c_str(), L"%4d-%2d-%2d%*1[Tt ]%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &s, &used) != 6 || used <= 0)
        return std::nullopt;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60)
        return std::nullopt;
    size_t i = size_t(used);
    int64_t ms = 0;
    if (i < text.size() && text[i] == L'.') {
        int digits = 0;
        for (++i; i < text.size() && iswdigit(text[i]); ++i, ++digits)
            if (digits < 3)
                ms = ms * 10 + (text[i] - L'0');
        for (; digits < 3; ++digits)
            ms *= 10;
    }
    int64_t offset = 0;
    if (i < text.size() && (text[i] == L'Z' || text[i] == L'z')) {
        ++i;
    } else if (i < text.size() && (text[i] == L'+' || text[i] == L'-')) {
        int oh = 0, om = 0;
        if (swscanf_s(text.c_str() + i + 1, L"%2d:%2d", &oh, &om) != 2)
            return std::nullopt;
        offset = (text[i] == L'+' ? 1 : -1) * (oh * 60 + om);
        i += 6;
    } else {
        return std::nullopt;
    }
    if (i != text.size())
        return std::nullopt;
    const int64_t secs = DaysFromCivil(y, unsigned(mo), unsigned(d)) * 86400 + h * 3600 + mi * 60 + s - offset * 60;
    return secs * 1000 + ms;
}

std::wstring FormatRfc3339(int64_t ms)
{
    int64_t days = ms / 86400000, rest = ms % 86400000;
    if (rest < 0) {
        rest += 86400000;
        --days;
    }
    // civil_from_days
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = unsigned(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = int64_t(yoe) + era * 400 + (m <= 2);
    wchar_t out[40];
    swprintf_s(out, L"%04lld-%02u-%02uT%02lld:%02lld:%02lld.%03lldZ", y, m, d, rest / 3600000, rest / 60000 % 60, rest / 1000 % 60, rest % 1000);
    return out;
}

std::wstring Excerpt(std::string_view body)
{
    std::wstring w = Utf8ToWide(body.substr(0, 1200));
    if (w.size() > 300)
        w.resize(300);
    return w;
}

std::string Base64UrlEncode(const void* data, size_t size)
{
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const auto* p = static_cast<const unsigned char*>(data);
    std::string out;
    for (size_t i = 0; i < size; i += 3) {
        const unsigned n = p[i] << 16 | (i + 1 < size ? p[i + 1] << 8 : 0) | (i + 2 < size ? p[i + 2] : 0);
        out += kAlphabet[n >> 18 & 63];
        out += kAlphabet[n >> 12 & 63];
        if (i + 1 < size)
            out += kAlphabet[n >> 6 & 63];
        if (i + 2 < size)
            out += kAlphabet[n & 63];
    }
    return out;
}

std::optional<std::string> Base64UrlDecode(std::string_view text)
{
    while (!text.empty() && text.back() == '=')
        text.remove_suffix(1);
    std::string out;
    unsigned buffer = 0;
    int bits = 0;
    for (const char c : text) {
        int v;
        if (c >= 'A' && c <= 'Z')
            v = c - 'A';
        else if (c >= 'a' && c <= 'z')
            v = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            v = c - '0' + 52;
        else if (c == '-' || c == '+')
            v = 62;
        else if (c == '_' || c == '/')
            v = 63;
        else
            return std::nullopt;
        buffer = buffer << 6 | unsigned(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char(buffer >> bits & 0xFF);
        }
    }
    return out;
}

bool ReadFileBytes(const std::filesystem::path& path, std::string& bytes, bool& exists)
{
    bytes.clear();
    exists = false;
    HANDLE file =
        CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    exists = true;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= 64 * 1024 * 1024;
    if (ok) {
        bytes.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = bytes.empty() || (ReadFile(file, bytes.data(), DWORD(bytes.size()), &got, nullptr) && got == bytes.size());
    }
    CloseHandle(file);
    if (bytes.starts_with("\xEF\xBB\xBF"))
        bytes.erase(0, 3);
    return ok;
}

bool WriteFileAtomic(const std::filesystem::path& path, const std::string& bytes)
{
    static std::atomic<uint64_t> seq{0};
    const std::filesystem::path tmp = path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(seq++) + L".tmp";
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size() && FlushFileBuffers(file);
    const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD e = ok ? GetLastError() : error;
        DeleteFileW(tmp.c_str());
        SetLastError(e);
        return false;
    }
    return true;
}

} // namespace vitro::accounts
