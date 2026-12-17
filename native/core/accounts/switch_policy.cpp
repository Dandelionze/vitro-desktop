#include "accounts/switch_policy.h"

namespace vitro::accounts {

double EffectiveUsed(const std::optional<QuotaWindow>& w, int64_t now)
{
    if (!w || (w->resetsAt && w->resetsAt <= now))
        return 0;
    return w->used;
}

Exhaustion Exhausted(const Quota& q, const Thresholds& t, int64_t now)
{
    if (EffectiveUsed(q.sevenDay, now) >= t.sevenDay)
        return Exhaustion::SevenDay;
    if (EffectiveUsed(q.fiveHour, now) >= t.fiveHour)
        return Exhaustion::FiveHour;
    return Exhaustion::None;
}

std::wstring_view PickTarget(std::span<const Candidate> candidates, const Thresholds& t, int64_t now)
{
    std::wstring_view best;
    double bestFive = 0, bestWeek = 0;
    for (const Candidate& c : candidates) {
        if (!c.quota || Exhausted(*c.quota, t, now) != Exhaustion::None)
            continue;
        const double five = EffectiveUsed(c.quota->fiveHour, now), week = EffectiveUsed(c.quota->sevenDay, now);
        if (best.empty() || five < bestFive || (five == bestFive && week < bestWeek)) {
            best = c.id;
            bestFive = five;
            bestWeek = week;
        }
    }
    return best;
}

} // namespace vitro::accounts
