// One-time codes for the password vault (dev_docs/06 §6): RFC 6238 TOTP from a Base32 secret or an
// otpauth:// link (algorithm SHA1/SHA256/SHA512, 6–8 digits, any period).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vitro::accounts {

struct TotpSpec {
    std::vector<uint8_t> key;
    std::wstring algorithm = L"SHA1"; // SHA1, SHA256 or SHA512
    int digits = 6;
    int period = 30;
    std::wstring issuer, account; // from an otpauth link's label and issuer
};

std::optional<std::vector<uint8_t>> Base32Decode(std::wstring_view text);
// A Base32 secret (spaces and dashes allowed) or an otpauth://totp/ link; nullopt when it is neither.
std::optional<TotpSpec> ParseTotp(std::wstring_view text);
// The code at `unixSeconds`; empty when the spec cannot make one.
std::wstring TotpCode(const TotpSpec& spec, int64_t unixSeconds);
// RFC 4226 with an explicit counter (tests).
std::wstring HotpCode(const std::vector<uint8_t>& key, uint64_t counter, int digits, const std::wstring& algorithm);

} // namespace vitro::accounts
