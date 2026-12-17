#include "accounts/claude_api.h"

#include "utf8_util.h"

#include <bcrypt.h>

namespace vitro::accounts::claude {
namespace json = winrt::Windows::Data::Json;

namespace {
constexpr wchar_t kBeta[] = L"oauth-2025-04-20";

std::optional<QuotaWindow> Window(const JsonObject& usage, std::wstring_view key)
{
    const JsonObject w = Obj(usage, key);
    const auto used = Num(w, L"utilization");
    if (!used)
        return std::nullopt;
    return QuotaWindow{*used, ParseRfc3339(Str(w, L"resets_at")).value_or(0)};
}

JsonValue Copy(const json::IJsonValue& v) { return JsonValue::Parse(v.Stringify()); }

std::string Utf8(std::wstring_view w) { return WideToUtf8(w); }

std::wstring UrlEncode(std::wstring_view text)
{
    std::wstring out;
    for (const unsigned char c : Utf8(text)) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += wchar_t(c);
        } else {
            wchar_t hex[4];
            swprintf_s(hex, L"%%%02X", c);
            out += hex;
        }
    }
    return out;
}

std::string RandomToken()
{
    unsigned char bytes[32];
    BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return Base64UrlEncode(bytes, sizeof(bytes));
}

Fail HttpFail(const HttpResponse& r, const wchar_t* what)
{
    if (!r.status)
        return Failure(FailKind::Http, std::wstring(what) + L": " + r.error);
    return Failure(FailKind::Http, std::wstring(what) + L" " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
}

HttpHeaders Bearer(const std::wstring& token) { return {{L"Authorization", L"Bearer " + token}, {L"anthropic-beta", kBeta}}; }
} // namespace

std::wstring AccessToken(const JsonObject& oauth) { return Str(oauth, L"accessToken"); }
std::wstring RefreshToken(const JsonObject& oauth) { return Str(oauth, L"refreshToken"); }
int64_t ExpiresAt(const JsonObject& oauth) { return int64_t(Num(oauth, L"expiresAt").value_or(0)); }
int64_t RefreshExpiresAt(const JsonObject& oauth) { return int64_t(Num(oauth, L"refreshTokenExpiresAt").value_or(0)); }
std::wstring AccountUuid(const JsonObject& account) { return Str(account, L"accountUuid"); }
std::wstring AccountEmail(const JsonObject& account) { return Str(account, L"emailAddress"); }

Result<Quota> ParseUsage(std::string_view body)
{
    const JsonObject root = ParseObject(body);
    if (!root)
        return Failure(FailKind::Invalid, L"usage response is not JSON");
    return Quota{Window(root, L"five_hour"), Window(root, L"seven_day")};
}

Result<JsonObject> ApplyRefresh(const JsonObject& current, const JsonObject& response, int64_t now)
{
    const std::wstring access = Str(response, L"access_token");
    if (access.empty())
        return Failure(FailKind::Http, L"token response has no access_token");
    JsonObject next = Clone(current);
    SetStr(next, L"accessToken", access);
    if (const auto rt = Str(response, L"refresh_token"); !rt.empty())
        SetStr(next, L"refreshToken", rt);
    if (const auto secs = Num(response, L"expires_in"))
        SetNum(next, L"expiresAt", double(now + int64_t(*secs) * 1000));
    // The refresh token's own lifetime, under the CLI's name; once past, only signing in again helps.
    if (const auto secs = Num(response, L"refresh_token_expires_in"))
        SetNum(next, L"refreshTokenExpiresAt", double(now + int64_t(*secs) * 1000));
    if (const auto scope = Str(response, L"scope"); !scope.empty()) {
        JsonArray scopes;
        size_t at = 0;
        while (at < scope.size()) {
            const size_t end = std::min(scope.find(L' ', at), scope.size());
            if (end > at)
                scopes.Append(JsonValue::CreateStringValue(scope.substr(at, end - at)));
            at = end + 1;
        }
        next.SetNamedValue(L"scopes", scopes);
    }
    return next;
}

Result<JsonObject> BuildOauth(const JsonObject& response, const JsonObject& profile, int64_t now)
{
    JsonObject skeleton;
    SetStr(skeleton, L"accessToken", L"");
    skeleton.SetNamedValue(L"refreshToken", JsonValue::CreateNullValue());
    skeleton.SetNamedValue(L"expiresAt", JsonValue::CreateNullValue());
    JsonArray scopes;
    std::wstring_view all = kScopes;
    while (!all.empty()) {
        const size_t end = std::min(all.find(L' '), all.size());
        scopes.Append(JsonValue::CreateStringValue(winrt::hstring(all.substr(0, end))));
        all.remove_prefix(std::min(end + 1, all.size()));
    }
    skeleton.SetNamedValue(L"scopes", scopes);
    const JsonObject org = Obj(profile, L"organization");
    std::wstring type = Str(org, L"organization_type");
    if (type.starts_with(L"claude_"))
        type.erase(0, 7);
    if (type.empty())
        skeleton.SetNamedValue(L"subscriptionType", JsonValue::CreateNullValue());
    else
        SetStr(skeleton, L"subscriptionType", type);
    if (const auto tier = Str(org, L"rate_limit_tier"); !tier.empty())
        SetStr(skeleton, L"rateLimitTier", tier);
    else
        skeleton.SetNamedValue(L"rateLimitTier", JsonValue::CreateNullValue());
    auto merged = ApplyRefresh(skeleton, response, now);
    if (merged && RefreshToken(*merged.value).empty())
        return Failure(FailKind::Auth, L"token response has no refresh_token");
    return merged;
}

JsonObject BuildAccount(const JsonObject& profile)
{
    JsonObject out;
    const JsonObject account = Obj(profile, L"account"), org = Obj(profile, L"organization");
    auto put = [&](const wchar_t* to, const JsonObject& from, const wchar_t* key) {
        if (!from)
            return;
        if (const auto v = from.TryLookup(key))
            out.SetNamedValue(to, Copy(v));
    };
    put(L"accountUuid", account, L"uuid");
    put(L"emailAddress", account, L"email");
    put(L"organizationUuid", org, L"uuid");
    put(L"hasExtraUsageEnabled", org, L"has_extra_usage_enabled");
    put(L"billingType", org, L"billing_type");
    put(L"accountCreatedAt", account, L"created_at");
    put(L"subscriptionCreatedAt", org, L"subscription_created_at");
    put(L"displayName", account, L"display_name");
    put(L"fullName", account, L"full_name");
    put(L"organizationName", org, L"name");
    put(L"organizationType", org, L"organization_type");
    put(L"organizationRateLimitTier", org, L"rate_limit_tier");
    return out;
}

std::wstring PkceChallenge(std::string_view verifier)
{
    unsigned char hash[32]{};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(verifier.data())), ULONG(verifier.size()), hash, sizeof(hash));
    return Utf8ToWide(Base64UrlEncode(hash, sizeof(hash)));
}

LoginSession NewLoginSession(int64_t now)
{
    LoginSession s;
    const std::string verifier = RandomToken();
    s.verifier = Utf8ToWide(verifier);
    s.state = Utf8ToWide(RandomToken());
    s.startedAt = now;
    s.url = std::wstring(kAuthorizeUrl) + L"?code=true&client_id=" + kClientId + L"&response_type=code&redirect_uri=" + UrlEncode(kRedirectUrl) + L"&scope=" +
            UrlEncode(kScopes) + L"&code_challenge=" + PkceChallenge(verifier) + L"&code_challenge_method=S256&state=" + s.state;
    return s;
}

Result<std::wstring> ParsePasted(std::wstring_view input, const LoginSession& session, int64_t now)
{
    while (!input.empty() && iswspace(input.front()))
        input.remove_prefix(1);
    while (!input.empty() && iswspace(input.back()))
        input.remove_suffix(1);
    const size_t hash = input.find(L'#');
    if (hash == input.npos || hash == 0 || hash + 1 == input.size())
        return Failure(FailKind::Invalid, L"Paste the whole code from the page, including #.");
    if (input.substr(hash + 1) != session.state)
        return Failure(FailKind::Invalid, L"This code is for another sign-in link. Open the latest link and try again.");
    if (now - session.startedAt > kLoginTtlMs)
        return Failure(FailKind::Invalid, L"The sign-in link has expired. Create a new one.");
    return std::wstring(input.substr(0, hash));
}

Result<Quota> Client::FetchUsage(const std::wstring& accessToken) const
{
    const HttpResponse r = HttpSend(proxy_, L"GET", kUsageUrl, Bearer(accessToken));
    if (r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"usage " + std::to_wstring(r.status));
    if (r.status / 100 != 2)
        return HttpFail(r, L"usage");
    return ParseUsage(r.body);
}

Result<JsonObject> Client::FetchProfile(const std::wstring& accessToken) const
{
    const HttpResponse r = HttpSend(proxy_, L"GET", kProfileUrl, Bearer(accessToken));
    if (r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"profile " + std::to_wstring(r.status));
    if (r.status / 100 != 2)
        return HttpFail(r, L"profile");
    JsonObject profile = ParseObject(r.body);
    if (!profile)
        return Failure(FailKind::Http, L"profile response is not JSON");
    return profile;
}

Result<JsonObject> Client::Refresh(const JsonObject& oauth) const
{
    const std::wstring rt = RefreshToken(oauth);
    if (rt.empty())
        return Failure(FailKind::Auth, L"no refresh token");
    std::wstring scopes;
    if (const auto v = oauth.TryLookup(L"scopes"); v && v.ValueType() == json::JsonValueType::Array)
        for (const auto& s : v.GetArray())
            if (s.ValueType() == json::JsonValueType::String)
                scopes += (scopes.empty() ? L"" : L" ") + std::wstring(s.GetString());
    JsonObject body;
    SetStr(body, L"grant_type", L"refresh_token");
    SetStr(body, L"refresh_token", rt);
    SetStr(body, L"client_id", kClientId);
    SetStr(body, L"scope", scopes);
    const HttpResponse r = HttpSend(proxy_, L"POST", kTokenUrl, {}, ToUtf8(body));
    if (r.status == 400 || r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"refresh refused " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
    if (r.status / 100 != 2)
        return HttpFail(r, L"refresh");
    const JsonObject response = ParseObject(r.body);
    if (!response)
        return Failure(FailKind::Http, L"refresh response is not JSON");
    return ApplyRefresh(oauth, response, NowMs());
}

Result<std::pair<JsonObject, JsonObject>> Client::CompleteLogin(const LoginSession& session, std::wstring_view pasted) const
{
    const auto code = ParsePasted(pasted, session, NowMs());
    if (!code)
        return code.fail;
    JsonObject body;
    SetStr(body, L"grant_type", L"authorization_code");
    SetStr(body, L"code", *code.value);
    SetStr(body, L"redirect_uri", kRedirectUrl);
    SetStr(body, L"client_id", kClientId);
    SetStr(body, L"code_verifier", session.verifier);
    SetStr(body, L"state", session.state);
    const HttpResponse r = HttpSend(proxy_, L"POST", kTokenUrl, {}, ToUtf8(body));
    if (r.status / 100 != 2) {
        Fail f = HttpFail(r, L"sign-in");
        f.kind = r.status ? FailKind::Auth : FailKind::Http;
        return f;
    }
    const JsonObject response = ParseObject(r.body);
    if (!response)
        return Failure(FailKind::Http, L"sign-in response is not JSON");
    const auto profile = FetchProfile(Str(response, L"access_token"));
    if (!profile)
        return profile.fail;
    auto oauth = BuildOauth(response, *profile.value, NowMs());
    if (!oauth)
        return oauth.fail;
    return std::pair{*oauth.value, BuildAccount(*profile.value)};
}

} // namespace vitro::accounts::claude
