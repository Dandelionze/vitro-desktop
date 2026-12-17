// Antigravity's sign-in (dev_docs/06 §2): the desktop app (Antigravity 2.x, per-user install) keeps one
// "unified" sign-in in the Windows Credential Manager, generic credential gemini:antigravity-unified, a JSON
// document {token:{access_token, token_type, refresh_token, expiry}, auth_method, unified, id_token_email,
// writer_id}. The agy CLI reads the same one. Private interfaces observed on Antigravity 2.40 (the Google
// OAuth clients and Cloud Code endpoints follow lbjlaq/Antigravity-Manager); they may change.
#pragma once

#include "accounts/account_common.h"
#include "accounts/account_http.h"

#include <filesystem>

namespace vitro::accounts::antigravity {

struct Identity {
    std::wstring key; // the Google account's email, lower case
    std::wstring email;
};

Result<Identity> IdentityOf(const JsonObject& credential);
int64_t AccessExpiresAt(const JsonObject& credential); // ms, from token.expiry; 0 unknown
std::wstring RefreshToken(const JsonObject& credential);
// retrieveUserQuotaSummary as the card's two bars: `fiveHour` holds the Gemini Pro pool and `sevenDay` the
// Claude / GPT pool, each the bucket closest to running out. Gemini Flash, Lite and image models are
// separate pools left out.
Result<Quota> ParseQuotaSummary(std::string_view body);
// Google's token response merged into `credential` (a copy): a new access token and its expiry.
Result<JsonObject> ApplyRefresh(const JsonObject& credential, const JsonObject& response, int64_t now);

Result<JsonObject> ReadCredential(); // nullptr when signed out
Fail WriteCredential(const JsonObject& credential);
Fail RemoveCredential();

class Client {
public:
    explicit Client(HttpProxy proxy) : proxy_(std::move(proxy)) {}
    Result<Quota> FetchQuota(const JsonObject& credential) const;
    // Tries the OAuth clients Antigravity signs in with until one accepts the refresh token.
    Result<JsonObject> Refresh(const JsonObject& credential) const;

private:
    HttpProxy proxy_;
};

// The desktop app's folder: where a running Antigravity.exe lives, else %LOCALAPPDATA%\Programs\antigravity.
// Never Antigravity IDE. Empty when it is not installed.
std::filesystem::path AppFolder();
// The desktop app's processes: everything started from its folder. Blocking.
bool AppRunning();
// Asks its windows to close, waits 5 s, then ends what is left. A Fail when some still run.
Fail QuitApp(bool& wasRunning);
Fail LaunchApp();

} // namespace vitro::accounts::antigravity
