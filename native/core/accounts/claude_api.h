// Claude's OAuth endpoints as Claude Code uses them (dev_docs/06). Private interfaces reverse-engineered
// from CLI 2.1.304 by Claude Auto (its dev_docs/architecture.md, "外部接口"); they may change with the CLI.
#pragma once

#include "accounts/account_common.h"
#include "accounts/account_http.h"

#include <string>

namespace vitro::accounts::claude {

inline constexpr wchar_t kUsageUrl[] = L"https://api.anthropic.com/api/oauth/usage";
inline constexpr wchar_t kProfileUrl[] = L"https://api.anthropic.com/api/oauth/profile";
inline constexpr wchar_t kTokenUrl[] = L"https://platform.claude.com/v1/oauth/token";
inline constexpr wchar_t kAuthorizeUrl[] = L"https://claude.com/cai/oauth/authorize";
// The callback page shows `code#state` for the user to paste back.
inline constexpr wchar_t kRedirectUrl[] = L"https://platform.claude.com/oauth/code/callback";
inline constexpr wchar_t kClientId[] = L"9d1c250a-e61b-44d9-88ed-5944d1962f5e";
inline constexpr wchar_t kScopes[] = L"org:create_api_key user:profile user:inference user:sessions:claude_code user:mcp_servers user:file_upload user:plugins";

// claudeAiOauth (.credentials.json), kept as the CLI wrote it so fields it adds survive.
std::wstring AccessToken(const JsonObject& oauth);
std::wstring RefreshToken(const JsonObject& oauth);
int64_t ExpiresAt(const JsonObject& oauth);        // ms; 0 unknown
int64_t RefreshExpiresAt(const JsonObject& oauth); // ms; 0 unknown
// oauthAccount (.claude.json).
std::wstring AccountUuid(const JsonObject& account);
std::wstring AccountEmail(const JsonObject& account);

Result<Quota> ParseUsage(std::string_view body);
// A token response merged into `current` (a copy); the other fields stay.
Result<JsonObject> ApplyRefresh(const JsonObject& current, const JsonObject& response, int64_t now);
// A sign-in's token response and profile as the CLI's claudeAiOauth and oauthAccount.
Result<JsonObject> BuildOauth(const JsonObject& response, const JsonObject& profile, int64_t now);
JsonObject BuildAccount(const JsonObject& profile);

struct LoginSession {
    std::wstring verifier, state, url;
    int64_t startedAt = 0;
};
inline constexpr int64_t kLoginTtlMs = 15 * 60 * 1000;
std::wstring PkceChallenge(std::string_view verifier);
LoginSession NewLoginSession(int64_t now);
// The code from what the user pasted (`code#state`), checked against the session.
Result<std::wstring> ParsePasted(std::wstring_view input, const LoginSession& session, int64_t now);

class Client {
public:
    explicit Client(HttpProxy proxy) : proxy_(std::move(proxy)) {}
    Result<Quota> FetchUsage(const std::wstring& accessToken) const;
    Result<JsonObject> FetchProfile(const std::wstring& accessToken) const;
    Result<JsonObject> Refresh(const JsonObject& oauth) const;
    // A sign-in, finished: claudeAiOauth and oauthAccount.
    Result<std::pair<JsonObject, JsonObject>> CompleteLogin(const LoginSession& session, std::wstring_view pasted) const;

private:
    HttpProxy proxy_;
};

} // namespace vitro::accounts::claude
