// Moving the account book in and out (dev_docs/06 §7). Export writes the chosen parts as JSON (sealed with a
// password by the caller). Import reads Vitro backups and other password managers' exports, and merges
// them by identity: an account's tokens are replaced only by newer ones, a vault item only by a newer edit.
#pragma once

#include "accounts/account_store.h"

#include <optional>
#include <string>
#include <vector>

namespace vitro::accounts {

enum TransferScope : unsigned {
    kTransferVault = 1,
    kTransferClaude = 2,
    kTransferCodex = 4,
    kTransferOptions = 8,
    kTransferAntigravity = 16,
    kTransferAll = 31,
};

struct TransferSet {
    std::wstring format; // vitro, local-authenticator, bitwarden, csv, otpauth
    std::vector<VaultEntry> vault;
    std::vector<ClaudeAccount> claude;
    std::vector<CodexAccount> codex;
    std::vector<AntigravityAccount> antigravity;
    Mailboxes mailboxes;
    std::optional<AccountOptions> options;
};

struct MergeCounts {
    int vaultAdded = 0, vaultUpdated = 0, claude = 0, codex = 0, antigravity = 0;
    bool options = false;
};

// The parts in `scope` as a Vitro account book export (UTF-8 JSON, not yet sealed).
std::string BuildExport(const AccountStore& store, unsigned scope, int64_t now);
// Anything the import accepts, already opened (not a sealed backup): Vitro's export, a LocalAuthenticator
// backup, a Bitwarden JSON export (unencrypted), a CSV with a header row (browsers, Bitwarden, KeePass), or
// otpauth:// links one per line.
Result<TransferSet> ParseImport(std::string_view text, int64_t now);
// Merges the parts of `set` in `scope` into `store`. Links from vault items follow their accounts.
MergeCounts MergeImport(AccountStore& store, const TransferSet& set, unsigned scope, int64_t now);

// RFC 4180 CSV (quoted fields, doubled quotes, line breaks inside quotes). Tests.
std::vector<std::vector<std::wstring>> ParseCsv(std::wstring_view text);

} // namespace vitro::accounts
