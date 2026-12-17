// What the AI Account Book card shows (dev_docs/06 §3), as AccountService::View() makes it.
#pragma once

#include "accounts/quota.h"

#include <string>
#include <vector>

namespace vitro::accounts {

// One service's line on the card.
struct CardService {
    bool signedIn = false;   // the CLI / Codex / Antigravity has a sign-in
    bool managed = false;    // ... and it is in the book
    std::wstring label;      // the current account's name (its email when not in the book)
    std::optional<Quota> quota; // Antigravity: fiveHour is the Gemini pool, sevenDay the Claude pool
    int64_t checkedAt = 0;
    std::wstring status;     // English: why there is no quota, or that it may be stale
    struct Item {
        std::wstring id, label;
        int fiveHourLeft = -1; // percent; -1 unknown
        bool current = false;
    };
    std::vector<Item> accounts;
};

struct CardView {
    CardService claude, codex, antigravity;
    std::wstring suggestTo, suggestLabel; // a switch waiting for confirmation (semi-automatic)
    Exhaustion suggestReason = Exhaustion::None;
    bool checking = false;
    int64_t refreshAfter = 0; // ms; a manual refresh before this does nothing
};

} // namespace vitro::accounts
