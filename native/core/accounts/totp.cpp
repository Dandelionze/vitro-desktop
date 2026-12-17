#include "accounts/totp.h"

#include <windows.h>
#include <bcrypt.h>

namespace vitro::accounts {
namespace {
std::wstring Upper(std::wstring s)
{
    for (auto& c : s)
        c = wchar_t(towupper(c));
    return s;
}

std::wstring UrlDecode(std::wstring_view s)
{
    std::string bytes;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'%' && i + 2 < s.size() && iswxdigit(s[i + 1]) && iswxdigit(s[i + 2])) {
            bytes += char(std::stoi(std::wstring(s.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        } else if (s[i] == L'+') {
            bytes += ' ';
        } else if (s[i] < 0x80) {
            bytes += char(s[i]);
        } else { // already decoded text: keep it as UTF-8
            char buf[8];
            const int n = WideCharToMultiByte(CP_UTF8, 0, &s[i], 1, buf, sizeof(buf), nullptr, nullptr);
            bytes.append(buf, size_t(n > 0 ? n : 0));
        }
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    std::wstring out(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), out.data(), n);
    return out;
}
} // namespace

std::optional<std::vector<uint8_t>> Base32Decode(std::wstring_view text)
{
    std::vector<uint8_t> out;
    uint32_t buffer = 0;
    int bits = 0;
    for (wchar_t c : text) {
        if (c == L' ' || c == L'-' || c == L'=')
            continue;
        c = wchar_t(towupper(c));
        int v;
        if (c >= L'A' && c <= L'Z')
            v = c - L'A';
        else if (c >= L'2' && c <= L'7')
            v = c - L'2' + 26;
        else
            return std::nullopt;
        buffer = buffer << 5 | uint32_t(v);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t(buffer >> bits & 0xFF));
        }
    }
    if (out.empty())
        return std::nullopt;
    return out;
}

std::optional<TotpSpec> ParseTotp(std::wstring_view text)
{
    while (!text.empty() && iswspace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && iswspace(text.back()))
        text.remove_suffix(1);
    TotpSpec spec;
    constexpr std::wstring_view kScheme = L"otpauth://totp/";
    if (text.size() > kScheme.size() && _wcsnicmp(text.data(), kScheme.data(), kScheme.size()) == 0) {
        std::wstring_view rest = text.substr(kScheme.size());
        const size_t q = rest.find(L'?');
        const std::wstring label = UrlDecode(rest.substr(0, q));
        if (const size_t colon = label.find(L':'); colon != label.npos) {
            spec.issuer = label.substr(0, colon);
            spec.account = label.substr(colon + 1);
            while (!spec.account.empty() && spec.account.front() == L' ')
                spec.account.erase(0, 1);
        } else {
            spec.account = label;
        }
        std::optional<std::vector<uint8_t>> key;
        std::wstring_view query = q == rest.npos ? std::wstring_view() : rest.substr(q + 1);
        while (!query.empty()) {
            const size_t amp = std::min(query.find(L'&'), query.size());
            const std::wstring_view pair = query.substr(0, amp);
            query.remove_prefix(std::min(amp + 1, query.size()));
            const size_t eq = pair.find(L'=');
            if (eq == pair.npos)
                continue;
            const std::wstring name = Upper(std::wstring(pair.substr(0, eq)));
            const std::wstring value = UrlDecode(pair.substr(eq + 1));
            if (name == L"SECRET")
                key = Base32Decode(value);
            else if (name == L"ISSUER")
                spec.issuer = value;
            else if (name == L"ALGORITHM")
                spec.algorithm = Upper(value);
            else if (name == L"DIGITS")
                spec.digits = _wtoi(value.c_str());
            else if (name == L"PERIOD")
                spec.period = _wtoi(value.c_str());
        }
        if (!key)
            return std::nullopt;
        spec.key = std::move(*key);
    } else {
        auto key = Base32Decode(text);
        if (!key)
            return std::nullopt;
        spec.key = std::move(*key);
    }
    if (spec.algorithm != L"SHA1" && spec.algorithm != L"SHA256" && spec.algorithm != L"SHA512")
        return std::nullopt;
    if (spec.digits < 6 || spec.digits > 8 || spec.period < 1 || spec.period > 3600)
        return std::nullopt;
    return spec;
}

std::wstring HotpCode(const std::vector<uint8_t>& key, uint64_t counter, int digits, const std::wstring& algorithm)
{
    const BCRYPT_ALG_HANDLE alg = algorithm == L"SHA512" ? BCRYPT_HMAC_SHA512_ALG_HANDLE :
                                  algorithm == L"SHA256" ? BCRYPT_HMAC_SHA256_ALG_HANDLE :
                                                           BCRYPT_HMAC_SHA1_ALG_HANDLE;
    uint8_t message[8];
    for (int i = 7; i >= 0; --i, counter >>= 8)
        message[i] = uint8_t(counter & 0xFF);
    uint8_t mac[64]{};
    const ULONG size = algorithm == L"SHA512" ? 64 : algorithm == L"SHA256" ? 32 : 20;
    if (key.empty() || !BCRYPT_SUCCESS(BCryptHash(alg, const_cast<PUCHAR>(key.data()), ULONG(key.size()), message, sizeof(message), mac, size)))
        return {};
    const int offset = mac[size - 1] & 0x0F;
    const uint32_t binary = uint32_t(mac[offset] & 0x7F) << 24 | uint32_t(mac[offset + 1]) << 16 | uint32_t(mac[offset + 2]) << 8 | mac[offset + 3];
    uint32_t mod = 1;
    for (int i = 0; i < digits; ++i)
        mod *= 10;
    std::wstring code = std::to_wstring(binary % mod);
    return std::wstring(size_t(digits) - code.size(), L'0') + code;
}

std::wstring TotpCode(const TotpSpec& spec, int64_t unixSeconds)
{
    if (unixSeconds < 0 || spec.period <= 0)
        return {};
    return HotpCode(spec.key, uint64_t(unixSeconds / spec.period), spec.digits, spec.algorithm);
}

} // namespace vitro::accounts
