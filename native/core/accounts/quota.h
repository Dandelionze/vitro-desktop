// A service's two quota windows (dev_docs/06): what the card and the switch policy read.
#pragma once

#include <cstdint>
#include <optional>

namespace vitro::accounts {

struct QuotaWindow {
    double used = 0;      // percent, 0–100
    int64_t resetsAt = 0; // ms since the epoch; 0 unknown
    bool operator==(const QuotaWindow&) const = default;
};

struct Quota {
    std::optional<QuotaWindow> fiveHour, sevenDay;
    bool operator==(const Quota&) const = default;
};

enum class Exhaustion { None, FiveHour, SevenDay };

} // namespace vitro::accounts
