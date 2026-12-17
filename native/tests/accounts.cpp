// The account book's switching logic (dev_docs/06): JSON text edits, the Claude and Codex parsers,
// the switch policy and the account store. Cases follow Claude Auto's tests and recorded responses.
#include "accounts/account_server.h"
#include "accounts/account_store.h"
#include "accounts/account_transfer.h"
#include "accounts/backup_crypto.h"
#include "accounts/totp.h"
#include "accounts/vault.h"
#include "accounts/claude_api.h"
#include "accounts/claude_files.h"
#include "accounts/codex_auth.h"
#include "accounts/json_text.h"
#include "accounts/switch_policy.h"
#include "utf8_util.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace vitro;
using namespace vitro::accounts;
namespace fs = std::filesystem;

namespace {
JsonObject J(const char* text) { return ParseObject(text); }

struct TempDir {
    fs::path path;
    TempDir()
    {
        path = fs::temp_directory_path() / (L"vitro-accounts-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteFile(const fs::path& p, std::string_view text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string ReadFile(const fs::path& p)
{
    std::string bytes;
    bool exists = false;
    ReadFileBytes(p, bytes, exists);
    return bytes;
}

// An auth.json for Codex (the signature is meaningless).
JsonObject CodexAuth(const char* user, const char* account, const char* email, const char* refresh)
{
    const std::string payload = std::string(R"({"sub":"auth0|x","email":")") + email + R"(","https://api.openai.com/auth":{"chatgpt_user_id":")" + user +
                                R"(","chatgpt_account_id":")" + account +
                                R"(","chatgpt_plan_type":"plus","chatgpt_subscription_active_until":"2027-01-15T08:00:00+00:00"}})";
    const std::string jwt = "h." + Base64UrlEncode(payload.data(), payload.size()) + ".s";
    const std::string text = R"({"auth_mode":"chatgpt","OPENAI_API_KEY":null,"tokens":{"id_token":")" + jwt + R"(","access_token":"a","refresh_token":")" +
                             refresh + R"(","account_id":")" + account + R"("},"last_refresh":"2026-12-14T15:40:00Z"})";
    return J(text.c_str());
}

JsonObject Tokens(const char* rt) { return J((std::string(R"({"accessToken":"a","refreshToken":")") + rt + R"(","expiresAt":1})").c_str()); }
} // namespace

// JSON text --------------------------------------------------------------------------------------

TEST(AccountJsonTextTest, ReplacesOnlyTheMember)
{
    const std::string text = "{\n  \"mcpOAuth\": {\"x\": 1},\n  \"claudeAiOauth\": {\"accessToken\": \"old\"},\n  \"n\": 1.50\n}\n";
    const auto next = json_text::SetMember(text, "claudeAiOauth", R"({"accessToken":"new"})");
    ASSERT_TRUE(next);
    EXPECT_EQ(*next, "{\n  \"mcpOAuth\": {\"x\": 1},\n  \"claudeAiOauth\": {\"accessToken\":\"new\"},\n  \"n\": 1.50\n}\n");
}

TEST(AccountJsonTextTest, AppendsAndRemoves)
{
    const std::string text = "{\n  \"numStartups\": 3,\n  \"tips\": \"a}b\\\"c\"\n}";
    const auto added = json_text::SetMember(text, "oauthAccount", R"({"e":1})");
    ASSERT_TRUE(added);
    EXPECT_EQ(*added, "{\n  \"numStartups\": 3,\n  \"tips\": \"a}b\\\"c\",\n  \"oauthAccount\": {\"e\":1}\n}");
    const auto span = json_text::FindMember(*added, "oauthAccount");
    ASSERT_TRUE(span);
    EXPECT_EQ(added->substr(span->begin, span->end - span->begin), R"({"e":1})");
    EXPECT_EQ(*json_text::RemoveMember(*added, "oauthAccount"), text);
    EXPECT_EQ(*json_text::RemoveMember(text, "numStartups"), "{\n  \"tips\": \"a}b\\\"c\"\n}");
    EXPECT_EQ(*json_text::SetMember("", "k", "1"), "{\n  \"k\": 1\n}\n");
    EXPECT_EQ(*json_text::SetMember("{}", "k", "1"), "{\n  \"k\": 1\n}");
    EXPECT_FALSE(json_text::SetMember("[1]", "k", "1"));
    EXPECT_FALSE(json_text::SetMember("{\"a\":1", "k", "1"));
}

TEST(AccountJsonTextTest, LargeNumbersKeepTheirDigits)
{
    JsonObject o;
    SetNum(o, L"expiresAt", 1797274291000.0);
    EXPECT_EQ(ToUtf8(o), R"({"expiresAt":1797274291000})");
}

// Common -----------------------------------------------------------------------------------------

TEST(AccountCommonTest, Rfc3339)
{
    EXPECT_EQ(ParseRfc3339(L"1970-01-01T00:00:00Z"), 0);
    EXPECT_EQ(ParseRfc3339(L"2026-10-20T19:20:00.432190+00:00"), 1792524000432LL);
    EXPECT_EQ(ParseRfc3339(L"2026-10-21T03:20:00+08:00"), 1792524000000LL);
    EXPECT_FALSE(ParseRfc3339(L"yesterday"));
    EXPECT_FALSE(ParseRfc3339(L"2026-10-20T19:20:00"));
    EXPECT_EQ(FormatRfc3339(1792524000432LL), L"2026-10-20T19:20:00.432Z");
}

TEST(AccountHttpTest, BypassListAndProxyUrl)
{
    EXPECT_EQ(BypassList(L"localhost, 127.0.0.1,::1,0.0.0.0,10.0.0.0/8,.local"), L"localhost;127.0.0.1;0.0.0.0;*.local");
    HttpProxy p;
    std::wstring error;
    ASSERT_TRUE(ParseProxyUrl(L"http://u:p@10.1.2.3:8080/", p, error));
    EXPECT_EQ(p.server, L"10.1.2.3:8080");
    EXPECT_EQ(p.user, L"u");
    EXPECT_EQ(p.password, L"p");
    EXPECT_EQ(p.Label(), L"http://10.1.2.3:8080");
    EXPECT_FALSE(ParseProxyUrl(L"socks5://127.0.0.1:1080", p, error));
}

TEST(AccountCommonTest, Base64Url)
{
    const std::string data = "\xfb\xff hello";
    EXPECT_EQ(Base64UrlDecode(Base64UrlEncode(data.data(), data.size())), data);
    EXPECT_EQ(Base64UrlEncode("ab", 2), "YWI");
}

// Claude -----------------------------------------------------------------------------------------

TEST(ClaudeApiTest, ParsesRecordedUsage)
{
    const auto u = claude::ParseUsage(R"({"five_hour":{"utilization":12.0,"resets_at":"2026-10-20T19:20:00.432190+00:00","limit_dollars":null},
        "seven_day":{"utilization":2.0,"resets_at":"2026-10-21T13:00:00.432208+00:00"},"seven_day_opus":null,"extra_usage":{"is_enabled":false}})");
    ASSERT_TRUE(u);
    ASSERT_TRUE(u.value->fiveHour);
    EXPECT_EQ(u.value->fiveHour->used, 12.0);
    EXPECT_EQ(u.value->fiveHour->resetsAt, 1792524000432LL);
    EXPECT_EQ(u.value->sevenDay->used, 2.0);
    const auto empty = claude::ParseUsage(R"({"five_hour":null,"seven_day":{"utilization":null}})");
    ASSERT_TRUE(empty);
    EXPECT_EQ(*empty.value, Quota{});
}

TEST(ClaudeApiTest, RefreshMergesAndKeepsOtherFields)
{
    const auto cur = J(R"({"accessToken":"a","refreshToken":"r","expiresAt":1,"subscriptionType":"max","scopes":["x"],"refreshTokenExpiresAt":5})");
    const auto next =
        claude::ApplyRefresh(cur, J(R"({"access_token":"a2","refresh_token":"r2","expires_in":3600,"scope":"user:inference user:profile"})"), 1000);
    ASSERT_TRUE(next);
    const JsonObject& o = *next.value;
    EXPECT_EQ(claude::AccessToken(o), L"a2");
    EXPECT_EQ(claude::RefreshToken(o), L"r2");
    EXPECT_EQ(claude::ExpiresAt(o), 1000 + 3600000);
    EXPECT_EQ(claude::RefreshExpiresAt(o), 5);
    EXPECT_EQ(Str(o, L"subscriptionType"), L"max");
    EXPECT_EQ(o.GetNamedArray(L"scopes").Size(), 2u);
    const auto rotated = claude::ApplyRefresh(cur, J(R"({"access_token":"a2","refresh_token_expires_in":2592000})"), 1000);
    EXPECT_EQ(claude::RefreshToken(*rotated.value), L"r");
    EXPECT_EQ(claude::RefreshExpiresAt(*rotated.value), 1000 + 2592000000LL);
    EXPECT_FALSE(claude::ApplyRefresh(cur, J(R"({"refresh_token":"r2"})"), 0));
}

TEST(ClaudeApiTest, BuildsCliShapesFromSignIn)
{
    const auto profile = J(R"({"account":{"uuid":"acc-1","email":"a@x.com","display_name":"A","full_name":"A B","created_at":"2026-10-20T11:55:36Z"},
        "organization":{"uuid":"org-1","name":"A's Org","organization_type":"claude_pro","billing_type":"apple_subscription",
        "rate_limit_tier":"default_claude_ai","has_extra_usage_enabled":false}})");
    const auto oauth =
        claude::BuildOauth(J(R"({"access_token":"at","refresh_token":"rt","expires_in":28800,"scope":"user:inference user:profile"})"), profile, 1000);
    ASSERT_TRUE(oauth);
    EXPECT_EQ(claude::RefreshToken(*oauth.value), L"rt");
    EXPECT_EQ(claude::ExpiresAt(*oauth.value), 1000 + 28800000);
    EXPECT_EQ(Str(*oauth.value, L"subscriptionType"), L"pro");
    EXPECT_EQ(Str(*oauth.value, L"rateLimitTier"), L"default_claude_ai");
    const auto account = claude::BuildAccount(profile);
    EXPECT_EQ(claude::AccountUuid(account), L"acc-1");
    EXPECT_EQ(claude::AccountEmail(account), L"a@x.com");
    EXPECT_EQ(Str(account, L"organizationType"), L"claude_pro");
    EXPECT_FALSE(account.GetNamedBoolean(L"hasExtraUsageEnabled"));
    EXPECT_FALSE(claude::BuildOauth(J(R"({"access_token":"at"})"), profile, 0));
}

TEST(ClaudeApiTest, PkceAndPastedCode)
{
    // RFC 7636, appendix B.
    EXPECT_EQ(claude::PkceChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"), L"E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
    const auto s = claude::NewLoginSession(0);
    EXPECT_NE(s.url.find(L"code_challenge=" + claude::PkceChallenge(WideToUtf8(s.verifier))), std::wstring::npos);
    EXPECT_NE(s.url.find(L"redirect_uri=https%3A%2F%2Fplatform.claude.com%2Foauth%2Fcode%2Fcallback"), std::wstring::npos);
    EXPECT_NE(s.url.find(L"scope=org%3Acreate_api_key%20user%3Aprofile"), std::wstring::npos);
    EXPECT_EQ(*claude::ParsePasted(L"  abc#" + s.state + L"\n", s, 10).value, L"abc");
    EXPECT_FALSE(claude::ParsePasted(L"abc", s, 10));
    EXPECT_FALSE(claude::ParsePasted(L"abc#wrong", s, 10));
    EXPECT_FALSE(claude::ParsePasted(L"abc#" + s.state, s, claude::kLoginTtlMs + 1));
}

TEST(ClaudeFilesTest, WritesKeepTheRestOfTheFiles)
{
    TempDir t;
    const auto p = claude::CliPaths::ForConfigDir(t.path);
    WriteFile(p.credentials, "{\n  \"mcpOAuth\": {\"x\": 1},\n  \"claudeAiOauth\": {\"accessToken\": \"old\"}\n}");
    EXPECT_EQ(p.WriteOauth(J(R"({"accessToken":"new"})")).kind, FailKind::None);
    EXPECT_EQ(ReadFile(p.credentials), "{\n  \"mcpOAuth\": {\"x\": 1},\n  \"claudeAiOauth\": {\"accessToken\":\"new\"}\n}");
    EXPECT_EQ(claude::AccessToken(*p.ReadOauth().value), L"new");
    WriteFile(p.globalConfig, R"({"numStartups":3,"oauthAccount":{"emailAddress":"a@x"}})");
    EXPECT_EQ(p.WriteAccount(J(R"({"emailAddress":"b@x"})")).kind, FailKind::None);
    EXPECT_EQ(claude::AccountEmail(*p.ReadAccount().value), L"b@x");
    EXPECT_EQ(p.WriteAccount(nullptr).kind, FailKind::None);
    EXPECT_EQ(ReadFile(p.globalConfig), R"({"numStartups":3})");
    const auto missing = claude::CliPaths::ForConfigDir(t.path / L"nope");
    EXPECT_TRUE(missing.ReadOauth());
    EXPECT_FALSE(*missing.ReadOauth().value);
    WriteFile(p.credentials, "not json");
    EXPECT_FALSE(p.ReadOauth());
    EXPECT_NE(p.WriteOauth(J("{}")).kind, FailKind::None);
    EXPECT_EQ(ReadFile(p.credentials), "not json");
}

// Codex ------------------------------------------------------------------------------------------

TEST(CodexAuthTest, IdentityFromIdToken)
{
    const auto id = codex::IdentityOf(CodexAuth("u1", "acc1", "a@x.com", "r"));
    ASSERT_TRUE(id);
    EXPECT_EQ(id.value->key, L"u1:acc1");
    EXPECT_EQ(id.value->email, L"a@x.com");
    EXPECT_EQ(id.value->plan, L"plus");
    EXPECT_EQ(id.value->subscriptionUntil, *ParseRfc3339(L"2027-01-15T08:00:00Z"));
    EXPECT_FALSE(codex::IdentityOf(J(R"({"auth_mode":"apikey","OPENAI_API_KEY":"sk-x","tokens":null})")));
}

TEST(CodexAuthTest, ParsesRecordedUsage)
{
    const auto u = codex::ParseUsage(R"({"plan_type":"team","rate_limit":{"allowed":true,"limit_reached":false,
        "primary_window":{"used_percent":75,"limit_window_seconds":18000,"reset_after_seconds":6734,"reset_at":1797274291},
        "secondary_window":{"used_percent":77,"limit_window_seconds":604800,"reset_after_seconds":401914,"reset_at":1797669471}},"credits":{"has_credits":false}})");
    ASSERT_TRUE(u);
    EXPECT_EQ(u.value->fiveHour->used, 75.0);
    EXPECT_EQ(u.value->fiveHour->resetsAt, 1797274291000LL);
    EXPECT_EQ(u.value->sevenDay->used, 77.0);
    EXPECT_EQ(*codex::ParseUsage(R"({"rate_limit":null})").value, Quota{});
}

TEST(CodexAuthTest, RefreshRotatesTokensAndKeepsTheRest)
{
    const auto auth =
        J(R"({"auth_mode":"chatgpt","tokens":{"id_token":"i1","access_token":"a1","refresh_token":"r1","account_id":"acc"},"last_refresh":"old"})");
    const auto next = codex::ApplyRefresh(auth, J(R"({"access_token":"a2","refresh_token":"r2"})"), 1792524000000LL);
    ASSERT_TRUE(next);
    const JsonObject tokens = Obj(*next.value, L"tokens");
    EXPECT_EQ(Str(tokens, L"access_token"), L"a2");
    EXPECT_EQ(Str(tokens, L"refresh_token"), L"r2");
    EXPECT_EQ(Str(tokens, L"id_token"), L"i1");
    EXPECT_EQ(Str(tokens, L"account_id"), L"acc");
    EXPECT_EQ(Str(*next.value, L"last_refresh"), L"2026-10-20T19:20:00.000Z");
    EXPECT_FALSE(codex::ApplyRefresh(auth, J(R"({"id_token":"x"})"), 0));
}

// Policy -----------------------------------------------------------------------------------------

namespace {
Quota Use(double five, double week) { return {QuotaWindow{five, 10000}, QuotaWindow{week, 20000}}; }
constexpr Thresholds kTh{95, 90};
} // namespace

TEST(SwitchPolicyTest, EachWindowAndTheWeeklyFirst)
{
    EXPECT_EQ(Exhausted(Use(50, 10), kTh, 0), Exhaustion::None);
    EXPECT_EQ(Exhausted(Use(95, 10), kTh, 0), Exhaustion::FiveHour);
    EXPECT_EQ(Exhausted(Use(10, 90), kTh, 0), Exhaustion::SevenDay);
    EXPECT_EQ(Exhausted(Use(100, 100), kTh, 0), Exhaustion::SevenDay);
    // Past the 5-hour reset, not the weekly one.
    EXPECT_EQ(Exhausted(Use(100, 10), kTh, 15000), Exhaustion::None);
    EXPECT_EQ(Exhausted(Use(10, 100), kTh, 15000), Exhaustion::SevenDay);
}

TEST(SwitchPolicyTest, PicksTheLeastUsed)
{
    const Quota a = Use(5, 92), b = Use(40, 10), c = Use(20, 50), d = Use(20, 30);
    const Candidate pick1[] = {{L"a", &a}, {L"b", &b}, {L"c", &c}, {L"x", nullptr}};
    EXPECT_EQ(PickTarget(pick1, kTh, 0), L"c");
    const Candidate pick2[] = {{L"c", &c}, {L"d", &d}};
    EXPECT_EQ(PickTarget(pick2, kTh, 0), L"d");
    const Quota e = Use(99, 10), f = Use(10, 99);
    const Candidate none[] = {{L"e", &e}, {L"f", &f}};
    EXPECT_TRUE(PickTarget(none, kTh, 0).empty());
}

// Store ------------------------------------------------------------------------------------------

TEST(AccountStoreTest, ClaudeDedupsByUuidThenRefreshToken)
{
    AccountStore s;
    Fail f;
    const auto acc = J(R"({"accountUuid":"u1","emailAddress":"a@x"})");
    const auto id1 = s.UpsertClaude(Tokens("r1"), acc, f, 1);
    const auto id2 = s.UpsertClaude(Tokens("r2"), acc, f, 2); // the CLI rotated its token
    EXPECT_EQ(id1, id2);
    ASSERT_EQ(s.claude.size(), 1u);
    EXPECT_EQ(claude::RefreshToken(s.claude[0].oauth), L"r2");
    EXPECT_EQ(s.claude[0].label, L"a");
    EXPECT_EQ(claude::AccountEmail(s.claude[0].account), L"a@x");
    const auto bare = s.UpsertClaude(Tokens("r9"), nullptr, f, 3);
    EXPECT_EQ(s.UpsertClaude(Tokens("r9"), nullptr, f, 4), bare);
    EXPECT_TRUE(s.UpsertClaude(J(R"({"accessToken":"a"})"), nullptr, f, 5).empty());
    EXPECT_EQ(f.kind, FailKind::Invalid);
}

TEST(AccountStoreTest, DetectsSharedRefreshTokens)
{
    AccountStore s;
    Fail f;
    const auto a = s.UpsertClaude(Tokens("r1"), J(R"({"accountUuid":"u1"})"), f, 1);
    const auto b = s.UpsertClaude(Tokens("r2"), J(R"({"accountUuid":"u2"})"), f, 1);
    EXPECT_FALSE(s.SharesRefreshToken(b));
    s.FindClaude(b)->oauth = Tokens("r1"); // b was overwritten with a's tokens
    EXPECT_TRUE(s.SharesRefreshToken(a));
    EXPECT_TRUE(s.SharesRefreshToken(b));
    EXPECT_EQ(s.FindClaudeByUuid(L"u2")->id, b);
}

TEST(AccountStoreTest, CodexTracksRotationAndWorkspaces)
{
    AccountStore s;
    Fail f;
    bool changed = false;
    const auto a = s.UpsertCodex(CodexAuth("u1", "w1", "alice@x.com", "r1"), 1, f, changed);
    EXPECT_TRUE(changed);
    EXPECT_EQ(s.FindCodex(a)->label, L"alice");
    EXPECT_EQ(s.UpsertCodex(CodexAuth("u1", "w1", "alice@x.com", "r2"), 2, f, changed), a);
    EXPECT_TRUE(changed);
    EXPECT_EQ(codex::RefreshToken(s.FindCodex(a)->auth), L"r2");
    EXPECT_EQ(s.FindCodex(a)->savedAt, 2);
    s.UpsertCodex(CodexAuth("u1", "w1", "alice@x.com", "r2"), 3, f, changed);
    EXPECT_FALSE(changed);
    EXPECT_NE(s.UpsertCodex(CodexAuth("u1", "w2", "alice@x.com", "r3"), 3, f, changed), a);
    EXPECT_EQ(s.codex.size(), 2u);
}

TEST(AccountStoreTest, SavesAndLoads)
{
    TempDir t;
    AccountStore s;
    s.file = t.path / L"accounts.sqlite3";
    Fail f;
    bool changed = false;
    s.UpsertClaude(Tokens("r1"), J(R"({"accountUuid":"u1","emailAddress":"a@x"})"), f, 1);
    s.claude[0].notes = L"main";
    s.UpsertCodex(CodexAuth("u1", "w1", "alice@x.com", "r1"), 1, f, changed);
    s.options.mode = SwitchMode::Auto;
    s.options.pollSecs = 600;
    s.PushHistory({5, L"claude", L"a", L"b", L"auto"});
    std::wstring error;
    ASSERT_TRUE(s.Save(error)) << error;
    AccountStore r;
    r.file = s.file;
    ASSERT_TRUE(r.Load(error)) << error;
    ASSERT_EQ(r.claude.size(), 1u);
    EXPECT_EQ(r.claude[0].notes, L"main");
    EXPECT_EQ(claude::AccountUuid(r.claude[0].account), L"u1");
    EXPECT_EQ(r.codex.size(), 1u);
    EXPECT_EQ(r.options.mode, SwitchMode::Auto);
    EXPECT_EQ(r.options.pollSecs, 600);
    ASSERT_EQ(r.history.size(), 1u);
    EXPECT_EQ(r.history[0].trigger, L"auto");
    WriteFile(s.file, "{broken");
    EXPECT_FALSE(r.Load(error));
}

TEST(AccountStoreTest, ImportsLegacyOnceAndKeepsRollbackSnapshot)
{
    TempDir t;
    const auto old = t.path / L"accounts.json";
    const std::string legacy =
        R"({"version":1,"claude":[{"id":"a","label":"A","addedAt":10,"oauth":{"test":1},"oauthAccount":{"emailAddress":"A@x"}}],)"
        R"("codex":[{"id":"b","key":"k","auth":{"test":2}}],"options":{"mode":"auto"},)"
        R"("vault":[{"id":"v","title":"Example","linkService":"claude","linkId":"a"}],"history":[{"at":1,"service":"claude","to":"A"}]})";
    WriteFile(old, legacy);
    AccountStore s;
    s.file = t.path / L"accounts.sqlite3";
    std::wstring error;
    ASSERT_TRUE(s.Load(error)) << error;
    EXPECT_EQ(ReadFile(old), legacy);
    ASSERT_EQ(s.vault.size(), 1u);
    EXPECT_TRUE(s.vault.front().links.contains({L"claude", L"a"}));
    EXPECT_EQ(s.history.size(), 1u);
    EXPECT_EQ(s.options.mode, SwitchMode::Auto);
    EXPECT_EQ(s.claude.front().addedAt, 10);
    EXPECT_EQ(ClaudeAccountFrom(J(R"({"label":"Alice@example.com","oauthAccount":{"emailAddress":"alice@example.com"}})")).label, L"Alice");
    EXPECT_EQ(ClaudeAccountFrom(J(R"({"label":"Work","oauthAccount":{"emailAddress":"alice@example.com"}})")).label, L"Work");
    s.claude.front().label = L"New";
    s.codex.clear();
    ASSERT_TRUE(s.Save(error));
    s.claude.push_back(s.claude.front());
    EXPECT_FALSE(s.Save(error)); // duplicate id rolls back the whole write
    ASSERT_TRUE(s.Load(error));
    EXPECT_EQ(s.claude.size(), 1u);
    EXPECT_EQ(s.claude.front().label, L"New");
    EXPECT_TRUE(s.codex.empty());
    EXPECT_EQ(ReadFile(old), legacy);
    WriteFile(s.file, "not SQLite");
    EXPECT_FALSE(s.Load(error)); // never replay stale JSON after migration
}

TEST(AccountServiceTest, LocalEditsSurviveReopeningAndFailedWritesDoNotLeakIntoState)
{
    TempDir t;
    const auto db = t.path / L"accounts.sqlite3";
    WriteFile(t.path / L"accounts.json",
              R"({"version":1,"claude":[{"id":"a","label":"office@example.com","oauth":{},"oauthAccount":{"emailAddress":"office@example.com"}}],)"
              R"("codex":[],"options":{}})");
    // No worker, requests use the same dispatch as the account window.
    auto state = [](AccountService& service) {
        JsonObject reply = ParseObject(HandleAccountRequest(service, R"({"op":"state"})"));
        return Obj(reply, L"claude").GetNamedArray(L"accounts").GetObjectAt(0);
    };
    {
        AccountService service(db, nullptr);
        EXPECT_EQ(Str(state(service), L"label"), L"office");
        auto request = [&](const char* text) { return Str(ParseObject(HandleAccountRequest(service, text)), L"op"); };
        EXPECT_EQ(request(R"({"op":"account-update","service":"claude","id":"a","label":"Studio"})"), L"ok");
        EXPECT_EQ(request(R"({"op":"account-life","service":"claude","id":"a","action":"mail","mailbox":"office@example.com","bannedAt":42})"), L"ok");
        EXPECT_EQ(Str(state(service), L"access"), L"risk");
        EXPECT_EQ(request(R"({"op":"account-life","service":"claude","id":"a","action":"access","mailbox":"","verification":"mail","loginUntil":100})"), L"ok");
    }
    AccountService service(db, nullptr);
    EXPECT_EQ(Str(state(service), L"label"), L"Studio");
    EXPECT_EQ(Str(state(service), L"access"), L"blocked");
    WriteFile(db, "unreadable");
    EXPECT_NE(service.Update(L"claude", L"a", L"discarded", L"", 0).kind, FailKind::None);
    EXPECT_NE(service.Remove(L"claude", L"a").kind, FailKind::None);
    EXPECT_EQ(Str(state(service), L"label"), L"Studio");
}

TEST(AccountServiceTest, SharedVaultItemLinksBothWaysAndUnlinksIndependently)
{
    TempDir t;
    const auto db = t.path / L"accounts.sqlite3";
    WriteFile(t.path / L"accounts.json", R"({"version":1,"claude":[{"id":"a","oauth":{}}],"codex":[{"id":"b","auth":{}}],"options":{},)"
                                         R"("vault":[{"id":"v","title":"Mail","linkService":"claude","linkId":"a"}]})");
    {
        AccountService service(db, nullptr);
        auto result = [&](const char* patch) { return Str(ParseObject(HandleAccountRequest(service, patch)), L"op"); };
        EXPECT_EQ(result(R"({"op":"vault-links","id":"v","links":[{"service":"claude","id":"a"},{"service":"codex","id":"b"}]})"), L"ok");
        EXPECT_EQ(result(R"({"op":"vault-links","id":"v","links":[{"service":"codex","id":"missing"}]})"), L"error");
        EXPECT_EQ(result(R"({"op":"vault-links","id":"v","links":false})"), L"error");
    }
    AccountService service(db, nullptr);
    auto count = [&](const wchar_t* filter) { return service.VaultList(L"", filter).GetNamedArray(L"items").Size(); };
    EXPECT_EQ(count(L"account:claude:a"), 1u);
    EXPECT_EQ(count(L"account:codex:b"), 1u);
    auto state = service.State();
    for (const auto* provider : {L"claude", L"codex"})
        EXPECT_EQ(Obj(state, provider).GetNamedArray(L"accounts").GetObjectAt(0).GetNamedArray(L"vault").Size(), 1u);
    auto item = service.VaultGet(L"v");
    ASSERT_TRUE(item);
    EXPECT_EQ(item.value->GetNamedArray(L"links").Size(), 2u);
    EXPECT_TRUE(service.VaultPut(*item.value));
    EXPECT_EQ(service.SetVaultLinks(J(R"({"id":"v","links":[{"service":"codex","id":"b"}]})")).kind, FailKind::None);
    EXPECT_EQ(count(L"claude"), 0u);
    EXPECT_EQ(count(L"codex"), 1u);
    EXPECT_EQ(service.SetVaultLinks(J(R"({"id":"v","links":[]})")).kind, FailKind::None);
    EXPECT_EQ(count(L"codex"), 0u);
    EXPECT_EQ(count(L"all"), 1u);
}

TEST(AccountServiceTest, FavoriteIsAnIdempotentMetadataEdit)
{
    TempDir t;
    const auto db = t.path / L"accounts.sqlite3";
    WriteFile(t.path / L"accounts.json",
              R"({"version":1,"claude":[],"codex":[],"options":{},"vault":[{"id":"v","title":"Sample","username":"test","notes":"note"}]})");
    {
        AccountService service(db, nullptr);
        auto op = [&](const char* request) { return Str(ParseObject(HandleAccountRequest(service, request)), L"op"); };
        EXPECT_EQ(op(R"({"op":"vault-favorite","id":"missing","favorite":true})"), L"error");
        EXPECT_EQ(op(R"({"op":"vault-favorite","id":"v","favorite":"true"})"), L"error");
        EXPECT_EQ(op(R"({"op":"vault-favorite","id":"v","favorite":true})"), L"ok");
        EXPECT_EQ(op(R"({"op":"vault-favorite","id":"v","favorite":true})"), L"ok");
    }
    AccountService service(db, nullptr);
    auto entries = service.VaultList(L"", L"favorites").GetNamedArray(L"items");
    ASSERT_EQ(entries.Size(), 1u);
    EXPECT_EQ(Str(entries.GetObjectAt(0), L"notes"), L"note");
    EXPECT_EQ(service.VaultFavorite(L"v", false).kind, FailKind::None);
    EXPECT_EQ(service.VaultList(L"", L"favorites").GetNamedArray(L"items").Size(), 0u);
}

TEST(AccountStoreTest, InvalidLegacyCannotPublishAnEmptyDatabase)
{
    TempDir t;
    AccountStore s;
    s.file = t.path / L"accounts.sqlite3";
    std::wstring error;
    for (auto text : {"{broken", R"({"version":1,"claude":[{}],"codex":[],"options":{}})", R"({"version":9})"}) {
        WriteFile(t.path / L"accounts.json", text);
        EXPECT_FALSE(s.Load(error));
        EXPECT_FALSE(fs::exists(s.file));
    }
}

TEST(AccountStoreTest, MailboxAndPlatformBansAreIndependent)
{
    TempDir t;
    AccountStore s;
    s.file = t.path / L"accounts.sqlite3";
    Fail fail;
    bool changed = false;
    s.UpsertClaude(Tokens("demo"), J(R"({"accountUuid":"u1","emailAddress":" ALICE@example.com "})"), fail, 10);
    s.UpsertCodex(CodexAuth("u1", "w1", "alice@example.com", "demo"), 20, fail, changed);
    auto edit = [&](const char* json, int64_t now) {
        auto request = J(json);
        SetStr(request, L"id", s.claude.front().id);
        SetStr(request, L"service", L"claude");
        return s.EditLife(request, now).kind;
    };
    EXPECT_EQ(edit(R"({"action":"mail","mailbox":"wrong@example.com","bannedAt":50})", 100), FailKind::Invalid);
    EXPECT_EQ(edit(R"({"action":"platform","bannedAt":101})", 100), FailKind::Invalid);
    EXPECT_EQ(edit(R"({"action":"mail","mailbox":"alice@example.com","bannedAt":50})", 100), FailKind::None);
    EXPECT_EQ(edit(R"({"action":"platform","bannedAt":75})", 101), FailKind::None);
    EXPECT_EQ(s.AccessFor(s.claude.front(), false, 110).state, Access::Banned);
    EXPECT_EQ(s.AccessFor(s.codex.front(), false, 110).state, Access::AtRisk);
    EXPECT_EQ(s.AccessFor(s.codex.front(), true, 110).state, Access::Blocked);
    s.codex.front().life.loginUntil = 120;
    EXPECT_TRUE(s.AccessFor(s.codex.front(), false, 119).CanSwitch());
    EXPECT_FALSE(s.AccessFor(s.codex.front(), false, 120).CanSwitch());
    EXPECT_EQ(edit(R"({"action":"platform","bannedAt":0})", 125), FailKind::None);
    EXPECT_EQ(edit(R"({"action":"access","mailbox":"","verification":"independent","loginUntil":160})", 126), FailKind::None);
    std::wstring error;
    ASSERT_TRUE(s.Save(error));
    ASSERT_TRUE(s.Load(error));
    EXPECT_EQ(s.AccessFor(s.claude.front(), false, 150).state, Access::Available);
    EXPECT_EQ(s.AccessFor(s.claude.front(), false, 160).state, Access::Expired);
    EXPECT_EQ(s.AccessFor(s.codex.front(), false, 160).state, Access::Blocked);
    AccountStore imported;
    const auto backup = ParseImport(BuildExport(s, kTransferAll, 200), 200);
    ASSERT_TRUE(backup);
    MergeImport(imported, *backup.value, kTransferAll, 200);
    EXPECT_EQ(imported.AccessFor(imported.codex.front(), false, 160).state, Access::Blocked);
    EXPECT_EQ(imported.AccessFor(imported.claude.front(), false, 160).state, Access::Expired);
    EXPECT_EQ(edit(R"({"action":"mail","mailbox":"alice@example.com","bannedAt":0})", 210), FailKind::None);
    EXPECT_EQ(s.AccessFor(s.codex.front(), false, 220).state, Access::Expired);
    EXPECT_EQ(edit(R"({"action":"access","mailbox":"alias@example.com","verification":"mail","loginUntil":0})", 230), FailKind::None);
    EXPECT_EQ(MailboxFor(s.claude.front()), L"alias@example.com");
}

// TOTP ------------------------------------------------------------------------------------------

namespace {
std::vector<uint8_t> Ascii(const char* s) { return std::vector<uint8_t>(s, s + strlen(s)); }
} // namespace

TEST(TotpTest, Rfc6238Vectors)
{
    const auto sha1 = Ascii("12345678901234567890");
    const auto sha256 = Ascii("12345678901234567890123456789012");
    const auto sha512 = Ascii("1234567890123456789012345678901234567890123456789012345678901234");
    EXPECT_EQ(TotpCode({sha1, L"SHA1", 8, 30}, 59), L"94287082");
    EXPECT_EQ(TotpCode({sha1, L"SHA1", 8, 30}, 1111111109), L"07081804");
    EXPECT_EQ(TotpCode({sha256, L"SHA256", 8, 30}, 59), L"46119246");
    EXPECT_EQ(TotpCode({sha512, L"SHA512", 8, 30}, 59), L"90693936");
    EXPECT_EQ(TotpCode({sha1, L"SHA1", 6, 30}, 59), L"287082");
}

TEST(TotpTest, SecretsAndLinks)
{
    // "12345678901234567890" in Base32, with the spaces some sites show.
    const auto plain = ParseTotp(L"GEZD GNBV GY3T QOJQ GEZD GNBV GY3T QOJQ");
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain->key, Ascii("12345678901234567890"));
    EXPECT_FALSE(ParseTotp(L"not base32!"));
    const auto link = ParseTotp(L"otpauth://totp/GitHub:me%40x.com?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&issuer=GitHub&digits=8&period=60&algorithm=sha256");
    ASSERT_TRUE(link);
    EXPECT_EQ(link->issuer, L"GitHub");
    EXPECT_EQ(link->account, L"me@x.com");
    EXPECT_EQ(link->digits, 8);
    EXPECT_EQ(link->period, 60);
    EXPECT_EQ(link->algorithm, L"SHA256");
    EXPECT_FALSE(ParseTotp(L"otpauth://totp/x?issuer=y"));
    EXPECT_FALSE(ParseTotp(L"otpauth://totp/x?secret=GEZD&digits=12"));
}

// Vault -----------------------------------------------------------------------------------------

TEST(VaultTest, RoundTripAndValidation)
{
    VaultEntry e;
    e.id = L"v1";
    e.title = L"GitHub";
    e.username = L"me";
    e.password = L"pw";
    e.urls = {L"https://github.com"};
    e.tags = {L"work"};
    e.fields = {{L"Recovery codes", L"a b c", true}};
    e.totp = L"GEZDGNBVGY3TQOJQ";
    e.favorite = true;
    e.links = {{L"claude", L"c1"}, {L"codex", L"x1"}};
    e.createdAt = 1;
    e.updatedAt = 2;
    EXPECT_EQ(VaultEntryFrom(VaultEntryJson(e)), e);
    EXPECT_TRUE(ValidateVaultEntry(e).empty());
    VaultEntry bad = e;
    bad.totp = L"nope!";
    EXPECT_FALSE(ValidateVaultEntry(bad).empty());
    bad = e;
    bad.title.clear();
    EXPECT_FALSE(ValidateVaultEntry(bad).empty());
    bad = e;
    bad.fields = {{L"", L"x", false}};
    EXPECT_FALSE(ValidateVaultEntry(bad).empty());
}

TEST(VaultTest, GeneratedPasswords)
{
    PasswordRecipe r;
    r.length = 32;
    for (int i = 0; i < 50; ++i) {
        const auto p = GeneratePassword(r);
        ASSERT_EQ(p.size(), 32u);
        EXPECT_TRUE(std::ranges::any_of(p, iswlower) && std::ranges::any_of(p, iswupper) && std::ranges::any_of(p, iswdigit));
        EXPECT_EQ(p.find_first_of(L"0O1lI|"), std::wstring::npos);
    }
    r = {};
    r.length = 12;
    r.lower = r.upper = r.symbols = false;
    const auto digits = GeneratePassword(r);
    EXPECT_TRUE(std::ranges::all_of(digits, iswdigit));
    r.digits = false;
    EXPECT_TRUE(GeneratePassword(r).empty());
}

// Backups ---------------------------------------------------------------------------------------

TEST(BackupCryptoTest, SealsAndOpens)
{
    const std::string plain = R"({"format":"vitro-account-book","vault":[]})";
    const auto sealed = SealBackup(plain, L"correct horse", 1000);
    ASSERT_TRUE(sealed);
    EXPECT_TRUE(IsSealedBackup(*sealed.value));
    EXPECT_EQ(sealed.value->find("vitro-account-book\",\"vault"), std::string::npos);
    EXPECT_EQ(*OpenBackup(*sealed.value, L"correct horse").value, plain);
    const auto wrong = OpenBackup(*sealed.value, L"wrong horse");
    EXPECT_FALSE(wrong);
    EXPECT_EQ(wrong.fail.kind, FailKind::Auth);
    EXPECT_FALSE(SealBackup(plain, L"short", 1000));
    // A changed byte fails the tag.
    std::string tampered = *sealed.value;
    const size_t data = tampered.find("\"data\":\"") + 9;
    tampered[data] = tampered[data] == 'A' ? 'B' : 'A';
    EXPECT_FALSE(OpenBackup(tampered, L"correct horse"));
}

TEST(BackupCryptoTest, ImportsLegacyAccountBookOnlyOnRequest)
{
    auto sealed = SealBackup(R"({"format":"atrium-account-book","vault":[]})", L"correct horse", 1000);
    ASSERT_TRUE(sealed);
    auto& envelope = *sealed.value;
    const auto pos = envelope.find("vitro-account-backup");
    ASSERT_NE(pos, std::string::npos);
    envelope.replace(pos, 5, "atrium");
    ASSERT_TRUE(IsSealedBackup(envelope));
    EXPECT_FALSE(OpenBackup(envelope, L"wrong horse"));
    const auto plain = OpenBackup(envelope, L"correct horse");
    ASSERT_TRUE(plain);
    const auto imported = ParseImport(*plain.value, 200);
    ASSERT_TRUE(imported);
    EXPECT_EQ(imported.value->format, L"vitro");
}

TEST(AccountTransferTest, Csv)
{
    const auto rows = ParseCsv(L"a,\"b,c\",\"d \"\"q\"\"\"\r\n\"multi\nline\",,x\n");
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0][1], L"b,c");
    EXPECT_EQ(rows[0][2], L"d \"q\"");
    EXPECT_EQ(rows[1][0], L"multi\nline");
    EXPECT_EQ(rows[1][1], L"");
    // Chrome / Edge.
    const auto chrome = ParseImport("name,url,username,password,note\ngithub.com,https://github.com/login,me,pw,hi\n,https://x.org/a,u2,p2,\n", 5);
    ASSERT_TRUE(chrome);
    ASSERT_EQ(chrome.value->vault.size(), 2u);
    EXPECT_EQ(chrome.value->vault[0].title, L"github.com");
    EXPECT_EQ(chrome.value->vault[0].notes, L"hi");
    EXPECT_EQ(chrome.value->vault[1].title, L"x.org");
    // Bitwarden CSV, with a BOM-less header in its own order.
    const auto bw = ParseImport("folder,favorite,type,name,notes,fields,reprompt,login_uri,login_username,login_password,login_totp\n"
                                "Work,1,login,Mail,,,0,https://mail.x,me,pw,GEZDGNBVGY3TQOJQ\n",
                                5);
    ASSERT_TRUE(bw);
    EXPECT_EQ(bw.value->vault[0].tags, std::vector<std::wstring>{L"Work"});
    EXPECT_TRUE(bw.value->vault[0].favorite);
    EXPECT_EQ(bw.value->vault[0].totp, L"GEZDGNBVGY3TQOJQ");
    EXPECT_FALSE(ParseImport("just,some,columns\n1,2,3\n", 5));
}

TEST(AccountTransferTest, OtherManagers)
{
    const auto la = ParseImport(R"([{"id":"acc-1","name":"Site","username":"me","password":"pw","secret":"GEZDGNBVGY3TQOJQ","recoveryEmail":"r@x"}])", 5);
    ASSERT_TRUE(la);
    EXPECT_EQ(la.value->format, L"local-authenticator");
    EXPECT_EQ(la.value->vault[0].totp, L"GEZDGNBVGY3TQOJQ");
    EXPECT_EQ(la.value->vault[0].fields[0].value, L"r@x");
    const auto bw = ParseImport(R"({"encrypted":false,"folders":[{"id":"f","name":"Dev"}],"items":[
        {"type":1,"name":"Git","notes":"n","favorite":true,"folderId":"f","login":{"username":"u","password":"p","totp":null,"uris":[{"uri":"https://git"}]},
         "fields":[{"name":"PIN","value":"1234","type":1},{"name":"Flag","value":true,"type":2}]},
        {"type":3,"name":"Card"}]})",
                                5);
    ASSERT_TRUE(bw);
    ASSERT_EQ(bw.value->vault.size(), 1u);
    const VaultEntry& g = bw.value->vault[0];
    EXPECT_EQ(g.tags, std::vector<std::wstring>{L"Dev"});
    EXPECT_TRUE(g.fields[0].hidden);
    EXPECT_EQ(g.fields[1].value, L"true");
    EXPECT_FALSE(ParseImport(R"({"encrypted":true,"data":"x"})", 5));
    const auto links = ParseImport("otpauth://totp/GitHub:me?secret=GEZDGNBVGY3TQOJQ&issuer=GitHub\n\notpauth://totp/solo?secret=GEZDGNBV\n", 5);
    ASSERT_TRUE(links);
    ASSERT_EQ(links.value->vault.size(), 2u);
    EXPECT_EQ(links.value->vault[0].title, L"GitHub");
    EXPECT_EQ(links.value->vault[0].username, L"me");
    EXPECT_EQ(links.value->vault[1].title, L"solo");
}

TEST(AccountTransferTest, ExportImportMergesByIdentity)
{
    AccountStore from;
    Fail f;
    const auto claudeId = from.UpsertClaude(J(R"({"accessToken":"a","refreshToken":"r1","expiresAt":500})"), J(R"({"accountUuid":"u1"})"), f, 1);
    VaultEntry e;
    e.id = L"v1";
    e.title = L"Claude login";
    e.password = L"pw";
    bool changed = false;
    const auto codexId = from.UpsertCodex(CodexAuth("u1", "w1", "a@example.com", "demo"), 1, f, changed);
    e.links = {{L"claude", claudeId}, {L"codex", codexId}};
    e.updatedAt = 10;
    from.vault.push_back(e);
    from.options.mode = SwitchMode::Auto;
    const std::string text = BuildExport(from, kTransferAll, 99);
    const auto set = ParseImport(text, 100);
    ASSERT_TRUE(set);
    EXPECT_EQ(set.value->format, L"vitro");

    // The other book knows the same Claude account under another id, with older tokens.
    AccountStore to;
    const auto mine = to.UpsertClaude(J(R"({"accessToken":"a","refreshToken":"r0","expiresAt":100})"), J(R"({"accountUuid":"u1"})"), f, 1);
    const auto myCodex = to.UpsertCodex(CodexAuth("u1", "w1", "a@example.com", "demo"), 2, f, changed);
    auto n = MergeImport(to, *set.value, kTransferAll, 100);
    EXPECT_EQ(n.claude, 1);
    EXPECT_EQ(n.vaultAdded, 1);
    EXPECT_TRUE(n.options);
    ASSERT_EQ(to.claude.size(), 1u);
    EXPECT_EQ(claude::RefreshToken(to.claude[0].oauth), L"r1");
    EXPECT_EQ(to.vault[0].links, (VaultLinks{{L"claude", mine}, {L"codex", myCodex}}));
    EXPECT_EQ(to.options.mode, SwitchMode::Auto);
    // Again: nothing newer, nothing changes.
    n = MergeImport(to, *set.value, kTransferAll, 101);
    EXPECT_EQ(n.claude + n.vaultAdded + n.vaultUpdated, 0);
    // Only the vault.
    AccountStore vaultOnly;
    n = MergeImport(vaultOnly, *set.value, kTransferVault, 100);
    EXPECT_EQ(n.vaultAdded, 1);
    EXPECT_TRUE(vaultOnly.claude.empty());
    EXPECT_EQ(BuildExport(from, kTransferVault, 1).find("\"claude\":["), std::string::npos);
}
