// Bytes as base64 (RFC 4648, with padding): pictures in the settings pipe's JSON replies.
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace vitro {

inline std::string Base64(std::span<const uint8_t> bytes)
{
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const uint32_t n = uint32_t(bytes[i]) << 16 | uint32_t(bytes[i + 1]) << 8 | bytes[i + 2];
        out += {kAlphabet[n >> 18 & 63], kAlphabet[n >> 12 & 63], kAlphabet[n >> 6 & 63], kAlphabet[n & 63]};
    }
    if (const size_t rest = bytes.size() - i; rest) {
        const uint32_t n = uint32_t(bytes[i]) << 16 | (rest == 2 ? uint32_t(bytes[i + 1]) << 8 : 0);
        out += {kAlphabet[n >> 18 & 63], kAlphabet[n >> 12 & 63], rest == 2 ? kAlphabet[n >> 6 & 63] : '=', '='};
    }
    return out;
}

} // namespace vitro
