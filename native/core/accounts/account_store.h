// The account book's data (dev_docs/06 §5): the Claude, Codex and Antigravity accounts with their tokens, the switching
// options, the switch history and the password vault, in <data>/accounts.sqlite3. Not thread-safe: the service guards it.
#pragma once

#include "accounts/account_common.h"
#include "accounts/vault.h"

#include <deque>
#include <filesystem>
#include <map>
#include <vector>

namespace vitro::accounts {

// Book-only metadata. Never written to either platform's sign-in files.
struct AccountLife {
    std::wstring mailbox; // optional association override, defaults to the profile email
    int64_t bannedAt = 0, loginUntil = 0, editedAt = 0;
    bool independent = false;
};

struct MailboxRecord {
    bool operator==(const MailboxRecord&) const = default;
    int64_t bannedAt = 0, editedAt = 0; // keep a dated correction when a ban was entered in error
};
using Mailboxes = std::map<std::wstring, MailboxRecord>;
std::wstring MailKey(std::wstring_view address);
Mailboxes ReadMailboxes(const JsonObject& root);
JsonArray WriteMailboxes(const Mailboxes& mailboxes);

struct ClaudeAccount {
    std::wstring id, label, notes;
    JsonObject oauth{nullptr};   // claudeAiOauth as the CLI wrote it
    JsonObject account{nullptr}; // oauthAccount; nullptr when unknown
    int64_t addedAt = 0;
    AccountLife life;
    int64_t expiresOverride = 0; // the subscription's end set by hand (ms); 0: worked out from its start
};

struct CodexAccount {
    std::wstring id, label, notes, key;
    JsonObject auth{nullptr}; // auth.json as Codex wrote it
    int64_t addedAt = 0, savedAt = 0;
    AccountLife life;
};

struct AntigravityAccount {
    std::wstring id, label, notes, key; // key: the Google account's email, lower case
    JsonObject auth{nullptr};           // the gemini:antigravity-unified credential as Antigravity wrote it
    int64_t addedAt = 0, savedAt = 0;
    AccountLife life;
};

std::wstring MailboxFor(const ClaudeAccount& a);
std::wstring MailboxFor(const CodexAccount& a);
std::wstring MailboxFor(const AntigravityAccount& a);

enum class Access { Available, AtRisk, Expired, Blocked, Banned };
struct AccountAccess {
    std::wstring mailbox;
    int64_t mailBannedAt, loginExpiresAt;
    Access state;
    bool CanSwitch() const { return state == Access::Available || state == Access::AtRisk; }
};
void WriteAccess(JsonObject& o, const AccountLife& life, const AccountAccess& access);

enum class SwitchMode { Manual, Semi, Auto };

struct AccountOptions {
    SwitchMode mode = SwitchMode::Semi;
    double fiveHour = 95, sevenDay = 95; // percent used that counts as exhausted, 1–100
    int pollSecs = 180;                  // 60–3600
    std::wstring claudeProxy = L"cli";   // cli (the CLI's settings.json env), custom, none
    std::wstring claudeProxyUrl;
    std::wstring codexProxy = L"system"; // system, custom, none
    std::wstring codexProxyUrl;
    std::wstring antigravityProxy = L"system"; // system, custom, none
    std::wstring antigravityProxyUrl;
};
// Empty when valid; otherwise what is wrong.
std::wstring ValidateOptions(const AccountOptions& o);
const wchar_t* ModeName(SwitchMode m);

struct SwitchRecord {
    bool operator==(const SwitchRecord&) const = default;
    int64_t at = 0;
    std::wstring service, from, to, trigger; // service: claude, codex or antigravity; trigger: manual, auto, confirmed
};

// The book's parts as JSON (the file and backups share them).
JsonObject ClaudeAccountJson(const ClaudeAccount& a);
ClaudeAccount ClaudeAccountFrom(const JsonObject& o);
JsonObject CodexAccountJson(const CodexAccount& a);
CodexAccount CodexAccountFrom(const JsonObject& o);
JsonObject AntigravityAccountJson(const AntigravityAccount& a);
AntigravityAccount AntigravityAccountFrom(const JsonObject& o);
JsonObject OptionsJson(const AccountOptions& o);
AccountOptions OptionsFrom(const JsonObject& o);

struct AccountStore {
    std::filesystem::path file;
    std::vector<ClaudeAccount> claude;
    std::vector<CodexAccount> codex;
    std::vector<AntigravityAccount> antigravity;
    Mailboxes mailboxes;
    AccountOptions options;
    AccountAccess AccessFor(const ClaudeAccount& a, bool relogin, int64_t now) const;
    AccountAccess AccessFor(const CodexAccount& a, bool relogin, int64_t now) const;
    AccountAccess AccessFor(const AntigravityAccount& a, bool relogin, int64_t now) const;
    Fail EditLife(const JsonObject& request, int64_t now);
    std::deque<SwitchRecord> history; // newest first, at most 50
    std::vector<VaultEntry> vault;     // the password vault

    // A missing database imports its sibling legacy JSON once.
    bool Load(std::wstring& error);
    bool Save(std::wstring& error) const;
    bool ReadLegacy(const std::filesystem::path& legacy, std::wstring& error);

    ClaudeAccount* FindClaude(std::wstring_view id);
    ClaudeAccount* FindClaudeByUuid(std::wstring_view uuid);
    CodexAccount* FindCodex(std::wstring_view id);
    CodexAccount* FindCodexByKey(std::wstring_view key);
    AntigravityAccount* FindAntigravity(std::wstring_view id);
    AntigravityAccount* FindAntigravityByKey(std::wstring_view key);
    // Adds the account, or updates the one it matches (same accountUuid, else same refresh token). Its id;
    // empty with `fail` set when the tokens are incomplete.
    std::wstring UpsertClaude(const JsonObject& oauth, const JsonObject& account, Fail& fail, int64_t now);
    // Whether another account holds the same refresh token: one of them was overwritten, so neither is
    // known to be right.
    bool SharesRefreshToken(std::wstring_view id) const;
    // Adds the account, or updates its copy; its id (empty with `fail` set without an identity).
    // `changed`: the book needs saving.
    std::wstring UpsertCodex(const JsonObject& auth, int64_t now, Fail& fail, bool& changed);
    // The same for an Antigravity sign-in, matched by its email.
    std::wstring UpsertAntigravity(const JsonObject& auth, int64_t now, Fail& fail, bool& changed);
    void PushHistory(SwitchRecord record);
};

} // namespace vitro::accounts
