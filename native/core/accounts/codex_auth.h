// Codex's sign-in (dev_docs/06): $CODEX_HOME/auth.json (default ~/.codex), shared by the Codex CLI and
// the Codex desktop app (MSIX package OpenAI.Codex). Private interfaces reverse-engineered by Claude Auto
// from Codex 26.1209; they may change.
#pragma once

#include "accounts/account_common.h"
#include "accounts/account_http.h"

#include <filesystem>

namespace vitro::accounts::codex {

struct Identity {
    std::wstring key; // chatgpt_user_id:account_id; another workspace of the same user is another account
    std::wstring email, plan;
    int64_t subscriptionUntil = 0; // ms; 0 unknown
};

// ChatGPT sign-ins only: an API key sign-in has no identity.
Result<Identity> IdentityOf(const JsonObject& auth);
int64_t AccessExpiresAt(const JsonObject& auth); // ms, from the access token's exp; 0 unknown
std::wstring RefreshToken(const JsonObject& auth);
Result<Quota> ParseUsage(std::string_view body);
// The refreshed tokens merged into `auth` (a copy), with last_refresh set to `now`.
Result<JsonObject> ApplyRefresh(const JsonObject& auth, const JsonObject& response, int64_t now);

std::filesystem::path AuthPath();
Result<JsonObject> ReadAuth(); // nullptr when signed out
Fail WriteAuth(const JsonObject& auth);
Fail RemoveAuth();

class Client {
public:
    explicit Client(HttpProxy proxy) : proxy_(std::move(proxy)) {}
    Result<Quota> FetchUsage(const JsonObject& auth) const;
    Result<JsonObject> Refresh(const JsonObject& auth) const;

private:
    HttpProxy proxy_;
};

// The desktop app's processes, matched by their path in the OpenAI.Codex package (never a Codex CLI
// the user installed). Blocking.
bool AppRunning();
// Asks its windows to close, waits 5 s, then ends what is left of the package. A Fail when the app or
// its app-server (the processes that write auth.json) still run. `wasRunning`: the app was open.
Fail QuitApp(bool& wasRunning);
Fail LaunchApp();

} // namespace vitro::accounts::codex
