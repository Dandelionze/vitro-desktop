// Antigravity accounts (dev_docs/06): its credential, quota pools, the book's v1 -> v2 upgrade, backups.
#include "accounts/account_store.h"
#include "accounts/account_transfer.h"
#include "accounts/antigravity_auth.h"
#include "accounts/vault.h"

#include <gtest/gtest.h>
#include <winsqlite/winsqlite3.h>

#include <filesystem>

using namespace vitro;
using namespace vitro::accounts;
namespace fs = std::filesystem;

namespace {
JsonObject J(const std::string& text) { return ParseObject(text); }

// The gemini:antigravity-unified credential as Antigravity 2.40 writes it (tokens are placeholders).
JsonObject Credential(const char* email, const char* refresh, const char* expiry = "2026-12-16T01:28:50.5594148+08:00")
{
    return J(std::string(R"({"token":{"access_token":"ya29.a","token_type":"Bearer","refresh_token":")") + refresh + R"(","expiry":")" + expiry +
             R"("},"auth_method":"consumer","unified":true,"id_token_email":")" + email + R"(","writer_id":"w1"})");
}

struct TempDir {
    fs::path path;
    TempDir()
    {
        path = fs::temp_directory_path() / (L"vitro-antigravity-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

int64_t UserVersion(const fs::path& file)
{
    sqlite3* db = nullptr;
    sqlite3_open_v2(winrt::to_string(file.native()).c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &st, nullptr);
    const int64_t v = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int64(st, 0) : -1;
    sqlite3_finalize(st);
    sqlite3_close_v2(db);
    return v;
}
} // namespace

TEST(AntigravityAuthTest, IdentityExpiryAndRefreshToken)
{
    const auto c = Credential(" Alice@Example.com", "1//r1");
    const auto id = antigravity::IdentityOf(c);
    ASSERT_TRUE(id);
    EXPECT_EQ(id.value->key, L"alice@example.com");
    EXPECT_EQ(antigravity::RefreshToken(c), L"1//r1");
    EXPECT_EQ(antigravity::AccessExpiresAt(c), *ParseRfc3339(L"2026-12-15T17:28:50.559Z"));
    EXPECT_FALSE(antigravity::IdentityOf(J(R"({"token":{"refresh_token":"r"}})")));
}

TEST(AntigravityAuthTest, QuotaPoolsTakeTheBucketClosestToRunningOut)
{
    // Flash, Lite and image buckets are other pools; a spent bucket leaves out remainingFraction.
    const auto q = antigravity::ParseQuotaSummary(R"({"groups":[{"displayName":"All Models","buckets":[
        {"bucketId":"gemini-4-neon-high","remainingFraction":0.8,"resetTime":"2026-12-16T05:00:00Z"},
        {"bucketId":"gemini-4-argon-low","remainingFraction":0.6,"resetTime":"2026-12-16T04:00:00Z"},
        {"bucketId":"gemini-3.8-flash-high","remainingFraction":0.1},
        {"bucketId":"gemini-3.1-flash-lite","remainingFraction":0.0,"resetTime":"2026-12-16T01:00:00Z"},
        {"bucketId":"claude-opus-5-5-high","resetTime":"2026-12-20T00:00:00Z"},
        {"bucketId":"claude-sonnet-5-5-low","remainingFraction":1},
        {"bucketId":"gpt-oss-120b","remainingFraction":0.5}]}]})");
    ASSERT_TRUE(q);
    ASSERT_TRUE(q.value->fiveHour);
    EXPECT_NEAR(q.value->fiveHour->used, 40, 1e-9);
    EXPECT_EQ(q.value->fiveHour->resetsAt, *ParseRfc3339(L"2026-12-16T04:00:00Z"));
    ASSERT_TRUE(q.value->sevenDay);
    EXPECT_NEAR(q.value->sevenDay->used, 100, 1e-9);
    EXPECT_EQ(q.value->sevenDay->resetsAt, *ParseRfc3339(L"2026-12-20T00:00:00Z"));

    // A fresh account: every bucket full, no reset times.
    const auto fresh = antigravity::ParseQuotaSummary(R"({"groups":[{"buckets":[{"bucketId":"gemini-4-carbon-low","remainingFraction":1},
        {"bucketId":"claude-opus-5-5-max","remainingFraction":1}]}]})");
    ASSERT_TRUE(fresh);
    EXPECT_EQ(fresh.value->fiveHour, (QuotaWindow{0, 0}));
    EXPECT_EQ(fresh.value->sevenDay, (QuotaWindow{0, 0}));
    EXPECT_FALSE(antigravity::ParseQuotaSummary(R"({"groups":[]})").value->fiveHour);
    EXPECT_FALSE(antigravity::ParseQuotaSummary("not json"));
}

TEST(AntigravityAuthTest, RefreshReplacesTheAccessTokenAndKeepsTheRest)
{
    const auto c = Credential("a@example.com", "1//r1");
    const auto next = antigravity::ApplyRefresh(c, J(R"({"access_token":"ya29.b","expires_in":3599,"id_token":"x"})"), 1'000'000);
    ASSERT_TRUE(next);
    EXPECT_EQ(Str(Obj(*next.value, L"token"), L"access_token"), L"ya29.b");
    EXPECT_EQ(antigravity::RefreshToken(*next.value), L"1//r1");
    EXPECT_EQ(antigravity::AccessExpiresAt(*next.value), 1'000'000 + 3'599'000);
    EXPECT_EQ(Str(*next.value, L"writer_id"), L"w1");
    EXPECT_TRUE(next.value->GetNamedBoolean(L"unified"));
    EXPECT_EQ(Str(Obj(c, L"token"), L"access_token"), L"ya29.a"); // the original is untouched
    EXPECT_FALSE(antigravity::ApplyRefresh(c, J(R"({"error":"invalid_grant"})"), 1));
}

TEST(AccountStoreTest, AntigravityMatchesByEmail)
{
    AccountStore s;
    Fail f;
    bool changed = false;
    const auto a = s.UpsertAntigravity(Credential("alice@example.com", "1//r1"), 1, f, changed);
    ASSERT_FALSE(a.empty());
    EXPECT_TRUE(changed);
    EXPECT_EQ(s.FindAntigravity(a)->label, L"alice");
    EXPECT_EQ(s.UpsertAntigravity(Credential("ALICE@example.com", "1//r2"), 2, f, changed), a);
    EXPECT_TRUE(changed);
    EXPECT_EQ(antigravity::RefreshToken(s.FindAntigravity(a)->auth), L"1//r2");
    EXPECT_EQ(s.FindAntigravity(a)->savedAt, 2);
    s.UpsertAntigravity(Credential("ALICE@example.com", "1//r2"), 3, f, changed); // the same document again
    EXPECT_FALSE(changed);
    EXPECT_NE(s.UpsertAntigravity(Credential("bob@example.com", "1//r3"), 3, f, changed), a);
    EXPECT_EQ(s.antigravity.size(), 2u);
    EXPECT_TRUE(s.UpsertAntigravity(J(R"({"token":{"refresh_token":"r"},"id_token_email":"nobody"})"), 4, f, changed).empty());
    EXPECT_EQ(MailboxFor(*s.FindAntigravity(a)), L"alice@example.com");
}

TEST(AccountStoreTest, UpgradesAVersion1BookAndKeepsItsAccounts)
{
    TempDir t;
    const fs::path file = t.path / L"accounts.sqlite3";
    {
        // Version 1: its accounts table refuses any service but Claude and Codex.
        sqlite3* db = nullptr;
        ASSERT_EQ(sqlite3_open_v2(winrt::to_string(file.native()).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr), SQLITE_OK);
        const char* v1 = R"sql(
CREATE TABLE mailboxes(address TEXT PRIMARY KEY NOT NULL, banned_at INTEGER NOT NULL, edited_at INTEGER NOT NULL);
CREATE TABLE accounts(
 service TEXT NOT NULL CHECK(service IN ('claude','codex')), id TEXT NOT NULL, label TEXT NOT NULL, notes TEXT NOT NULL,
 mailbox TEXT NOT NULL, override_mail TEXT NOT NULL, added_at INTEGER NOT NULL, banned_at INTEGER NOT NULL,
 login_until INTEGER NOT NULL, independent INTEGER NOT NULL, edited_at INTEGER NOT NULL,
 identity_key TEXT NOT NULL, saved_at INTEGER NOT NULL, renewal INTEGER NOT NULL,
 provider TEXT NOT NULL, profile TEXT NOT NULL, PRIMARY KEY(service,id));
CREATE INDEX accounts_mailbox ON accounts(mailbox);
CREATE TABLE vault(id TEXT PRIMARY KEY NOT NULL, service TEXT NOT NULL, account_id TEXT NOT NULL, item TEXT NOT NULL);
CREATE INDEX vault_link ON vault(service,account_id);
CREATE TABLE options(id INTEGER PRIMARY KEY CHECK(id=1), settings TEXT NOT NULL);
CREATE TABLE history(position INTEGER PRIMARY KEY, at INTEGER NOT NULL, service TEXT NOT NULL, previous TEXT NOT NULL,
 target TEXT NOT NULL, trigger TEXT NOT NULL);
INSERT INTO options VALUES(1,'{"mode":"manual","fiveHour":90,"sevenDay":95,"pollSecs":300}');
INSERT INTO accounts VALUES('claude','c1','Main','n','a@x.com','',1,0,0,0,0,'',0,0,
 '{"accessToken":"a","refreshToken":"r1","expiresAt":1}','{"accountUuid":"u1","emailAddress":"a@x.com"}');
PRAGMA user_version=1;
)sql";
        ASSERT_EQ(sqlite3_exec(db, v1, nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close_v2(db);
    }
    AccountStore s;
    s.file = file;
    std::wstring error;
    ASSERT_TRUE(s.Load(error)) << error;
    EXPECT_EQ(UserVersion(file), 2);
    ASSERT_EQ(s.claude.size(), 1u);
    EXPECT_EQ(s.claude[0].notes, L"n");
    EXPECT_EQ(s.options.mode, SwitchMode::Manual);
    EXPECT_EQ(s.options.antigravityProxy, L"system");

    Fail f;
    bool changed = false;
    s.UpsertAntigravity(Credential("g@example.com", "1//g"), 5, f, changed);
    s.antigravity[0].notes = L"spare";
    s.options.antigravityProxy = L"none";
    ASSERT_TRUE(s.Save(error)) << error;
    AccountStore r;
    r.file = file;
    ASSERT_TRUE(r.Load(error)) << error;
    ASSERT_EQ(r.antigravity.size(), 1u);
    EXPECT_EQ(r.antigravity[0].notes, L"spare");
    EXPECT_EQ(r.antigravity[0].key, L"g@example.com");
    EXPECT_EQ(antigravity::RefreshToken(r.antigravity[0].auth), L"1//g");
    EXPECT_EQ(r.options.antigravityProxy, L"none");
    EXPECT_EQ(r.claude.size(), 1u);
}

TEST(AccountStoreTest, NewBooksAreVersion2)
{
    TempDir t;
    AccountStore s;
    s.file = t.path / L"accounts.sqlite3";
    Fail f;
    bool changed = false;
    s.UpsertAntigravity(Credential("g@example.com", "1//g"), 1, f, changed);
    std::wstring error;
    ASSERT_TRUE(s.Save(error)) << error;
    EXPECT_EQ(UserVersion(s.file), 2);
    AccountStore r;
    r.file = s.file;
    ASSERT_TRUE(r.Load(error)) << error;
    EXPECT_EQ(r.antigravity.size(), 1u);
}

TEST(AccountTransferTest, AntigravityRoundTripsAndKeepsVaultLinks)
{
    AccountStore from;
    Fail f;
    bool changed = false;
    const auto id = from.UpsertAntigravity(Credential("g@example.com", "1//new"), 20, f, changed);
    VaultEntry e;
    e.id = L"v1";
    e.title = L"Google";
    e.password = L"pw";
    e.links = {{L"antigravity", id}};
    e.updatedAt = 10;
    EXPECT_TRUE(ValidateVaultEntry(e).empty());
    from.vault.push_back(e);

    const std::string text = BuildExport(from, kTransferAntigravity | kTransferVault, 99);
    EXPECT_NE(text.find("\"antigravity\":["), std::string::npos);
    EXPECT_EQ(BuildExport(from, kTransferVault, 99).find("\"antigravity\":["), std::string::npos);
    const auto set = ParseImport(text, 100);
    ASSERT_TRUE(set);
    ASSERT_EQ(set.value->antigravity.size(), 1u);

    // The other book has the same Google account under another id, with an older sign-in.
    AccountStore to;
    const auto mine = to.UpsertAntigravity(Credential("g@example.com", "1//old"), 10, f, changed);
    auto n = MergeImport(to, *set.value, kTransferAll, 100);
    EXPECT_EQ(n.antigravity, 1);
    ASSERT_EQ(to.antigravity.size(), 1u);
    EXPECT_EQ(antigravity::RefreshToken(to.antigravity[0].auth), L"1//new");
    ASSERT_EQ(to.vault.size(), 1u);
    EXPECT_EQ(to.vault[0].links, (VaultLinks{{L"antigravity", mine}}));
    n = MergeImport(to, *set.value, kTransferAll, 101);
    EXPECT_EQ(n.antigravity, 0);
    // Left out of the scope: nothing is added.
    AccountStore none;
    n = MergeImport(none, *set.value, kTransferVault, 100);
    EXPECT_TRUE(none.antigravity.empty());
}
