#pragma once

#include <cstdint>

namespace vitro {

// Sample at most one active minute per interval, even after sleep or a stalled timer.
struct FeedbackReminder {
    static constexpr unsigned kTargetMinutes = 60;
    uint64_t lastSample;
    unsigned minutes;
    bool finished = false;

    bool SampleDue(uint64_t now)
    {
        if (finished || now - lastSample < 60000)
            return false;
        lastSample = now;
        return true;
    }

    bool Advance(bool visited, bool active)
    {
        finished = finished || visited;
        if (finished || !active)
            return false;
        if (minutes < kTargetMinutes)
            ++minutes;
        return minutes >= kTargetMinutes;
    }
};

} // namespace vitro
