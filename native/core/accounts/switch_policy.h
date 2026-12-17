// When to switch the Claude CLI's account and to which one (dev_docs/06 §2). Pure functions.
#pragma once

#include "accounts/account_common.h"

#include <span>

namespace vitro::accounts {

struct Thresholds {
    double fiveHour = 95, sevenDay = 95; // percent used
};

// A window past its reset counts as unused, so an account switched away from recovers on time.
double EffectiveUsed(const std::optional<QuotaWindow>& w, int64_t now);
// The weekly limit wins when both are reached: it takes longer to recover.
Exhaustion Exhausted(const Quota& q, const Thresholds& t, int64_t now);

struct Candidate {
    std::wstring_view id;
    const Quota* quota; // nullptr: unknown, never picked
};
// The account with the least 5-hour use, then the least weekly use, among those not exhausted; empty when none.
std::wstring_view PickTarget(std::span<const Candidate> candidates, const Thresholds& t, int64_t now);

} // namespace vitro::accounts
