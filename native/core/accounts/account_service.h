// The account book's resident half (dev_docs/06): one worker thread keeps the Claude CLI's, Codex's and
// Antigravity's sign-ins in the book, checks every account's quota, and switches the CLI when its account runs out.
// The account book window commands it over its pipe (account_server), the AI Account Book card reads
// View(). Commands block their caller (the pipe's thread); Post runs one on the worker instead.
//
// Locks: op_ serialises everything that reads or writes the sign-in files or the book, network included;
// lock_ guards the fields for the short reads View() and State() make, never across a request.
#pragma once

#include "accounts/account_common.h"
#include "accounts/account_http.h"
#include "accounts/account_store.h"
#include "accounts/card_view.h"
#include "accounts/claude_api.h"
#include "accounts/claude_files.h"
#include "accounts/switch_policy.h"

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace vitro::accounts {

class AccountService : public std::enable_shared_from_this<AccountService> {
public:
    // `file`: the book; `host`: the window that takes Vitro notices (WM_NOTICE).
    static std::shared_ptr<AccountService> Start(std::filesystem::path file, HWND host);
    // Ends the worker; one still waiting on the network is let go and ends on its own.
    void Stop();

    // Bumped whenever View() would change.
    uint64_t Version() const { return version_.load(); }
    CardView View();
    // Wakes the worker for a check (manual: at most once per 30 s, as the card's "Refresh").
    void Refresh(bool manual);
    // Runs `job` on the worker (the card's menu: never block the UI thread).
    void Post(std::function<void(AccountService&)> job);
    // The card's menu: a switch on the worker; a failure shows as a Vitro notice.
    void SwitchLater(std::wstring service, std::wstring id);
    void ApplySuggestionLater();

    // For the pipe (account_server): the whole state as JSON.
    JsonObject State();
    Result<std::wstring> ClaudeLoginStart();
    void ClaudeLoginCancel();
    Result<std::wstring> ClaudeLoginComplete(std::wstring_view pasted); // the account's name
    Result<std::wstring> ClaudeImport();
    Fail ClaudeSwitch(std::wstring_view id);
    Fail ApplySuggestion();
    void DismissSuggestion();
    Result<std::wstring> CodexImport();
    Fail CodexSwitch(std::wstring_view id);
    Fail CodexLoginNew();
    Result<std::wstring> AntigravityImport();
    Fail AntigravitySwitch(std::wstring_view id);
    Fail AntigravityLoginNew();
    Fail Update(std::wstring_view service, std::wstring_view id, std::wstring_view label, std::wstring_view notes, int64_t expires);
    Fail Remove(std::wstring_view service, std::wstring_view id);
    Fail EditLife(const JsonObject& request);
    Fail SetOptions(const AccountOptions& options);

    // The password vault (account_service_vault.cpp). The list leaves secrets out; copying goes through
    // the clipboard here, so passwords reach the window only to be edited.
    JsonObject VaultList(std::wstring_view query, std::wstring_view filter);
    Result<JsonObject> VaultGet(std::wstring_view id);
    Result<std::wstring> VaultPut(const JsonObject& entry); // the item's id
    Fail SetVaultLinks(const JsonObject& request);
    Fail VaultFavorite(std::wstring_view id, bool favorite);
    Fail VaultDelete(std::wstring_view id);
    Fail VaultCopy(std::wstring_view id, std::wstring_view what); // username, password, totp, url, notes, field:<n>
    // Backups (account_transfer, backup_crypto): the chosen parts, sealed with `password`.
    Fail Export(const std::filesystem::path& file, std::wstring_view password, unsigned scope);
    struct ImportOutcome {
        bool needsPassword = false;
        std::wstring format;
        int vaultAdded = 0, vaultUpdated = 0, claude = 0, codex = 0, antigravity = 0;
        bool options = false;
    };
    Result<ImportOutcome> Import(const std::filesystem::path& file, std::wstring_view password, unsigned scope);

    AccountService(std::filesystem::path file, HWND host);
    ~AccountService();
    AccountService(const AccountService&) = delete;
    AccountService& operator=(const AccountService&) = delete;

private:
    enum class Trigger { Manual, Auto, Confirmed };
    struct Status {
        std::optional<Quota> quota;
        std::wstring error;
        bool relogin = false;
        int64_t checkedAt = 0;
    };
    struct Suggestion {
        std::wstring from, to; // to: empty when every account is out
        Exhaustion reason = Exhaustion::None;
        bool operator==(const Suggestion&) const = default;
    };

    void Run();
    void Poll();
    void Changed();
    void Notify(const std::wstring& title, const std::wstring& body);
    bool SaveStore(); // under lock_; logs a failure
    Fail SaveEdit(AccountStore&& next); // publish local edits only after the transaction succeeds, under lock_
    HttpProxy ClaudeProxy();
    HttpProxy CodexProxy();
    HttpProxy AntigravityProxy();

    // account_service_claude.cpp (op_ held)
    void SyncFromCli();
    Result<std::wstring> IdentifyCli(const JsonObject& oauth); // the book's id; empty when not in it
    Result<JsonObject> EnsureFresh(const std::wstring& id, const JsonObject& oauth);
    void PollClaude();
    void Evaluate();
    Fail SwitchClaude(const std::wstring& to, Trigger trigger, Exhaustion reason);

    // account_service_codex.cpp (op_ held)
    void SyncCodex();
    void PollCodex();
    Result<std::wstring> StashCodex(); // the current auth.json into the book; its id (empty when signed out)

    // account_service_antigravity.cpp (op_ held)
    void SyncAntigravity();
    void PollAntigravity();
    Result<std::wstring> StashAntigravity(); // the current credential into the book; its id (empty when signed out)

    std::filesystem::path file_;
    HWND host_;
    claude::CliPaths cli_;

    std::mutex op_;
    std::mutex lock_;
    AccountStore store_;
    bool storeReadable_ = true; // false: the book could not be read; it is never overwritten
    std::map<std::wstring, Status> claudeStatus_, codexStatus_, antigravityStatus_;
    Status claudeLive_, codexLive_, antigravityLive_; // the current sign-in when it is not in the book (read-only)
    std::wstring activeId_, cliEmail_;
    bool cliSignedIn_ = false;
    std::wstring cliIdentityToken_, cliIdentityId_; // the last identified refresh token and its account
    bool cliIdentified_ = false;
    std::wstring codexKey_, codexEmail_;
    bool codexSignedIn_ = false, codexRunning_ = false;
    std::wstring antigravityKey_, antigravityEmail_;
    bool antigravitySignedIn_ = false, antigravityRunning_ = false;
    std::optional<Suggestion> pending_, notified_;
    std::optional<claude::LoginSession> login_;
    int64_t lastPoll_ = 0, refreshAfter_ = 0;
    std::wstring lastError_;
    bool checking_ = false;
    std::atomic<uint64_t> version_ = 1;
    // When the card or the book last looked: with no accounts in the book, nothing is checked for nobody.
    std::atomic<int64_t> lastViewed_ = 0;
    void Viewed();
    AccountAccess AccessOf(const ClaudeAccount& a, int64_t now) const;
    AccountAccess AccessOf(const CodexAccount& a, int64_t now) const;
    AccountAccess AccessOf(const AntigravityAccount& a, int64_t now) const;
    bool SuggestionValid(int64_t now);

    std::mutex queueLock_;
    std::condition_variable wake_;
    std::deque<std::function<void(AccountService&)>> jobs_;
    bool pollRequested_ = true, quit_ = false;
    std::thread thread_;
};

} // namespace vitro::accounts
