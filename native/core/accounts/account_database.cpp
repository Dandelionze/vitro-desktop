// Account book v2 (v1, without Antigravity, is upgraded in place on load). One writer (AccountService), one
// transaction per edit. Structured rows for associations and lifetimes, opaque JSON only for provider
// documents, vault payloads and options.
#include "accounts/account_store.h"

#include <winsqlite/winsqlite3.h>
#include <memory>
#include <string>
#include <system_error>

namespace vitro::accounts {
namespace fs = std::filesystem;
namespace {
constexpr int64_t kVersion = 2;
constexpr const char* kAccountColumns = R"sql(
 service TEXT NOT NULL CHECK(service IN ('claude','codex','antigravity')), id TEXT NOT NULL, label TEXT NOT NULL, notes TEXT NOT NULL,
 mailbox TEXT NOT NULL, override_mail TEXT NOT NULL, added_at INTEGER NOT NULL, banned_at INTEGER NOT NULL,
 login_until INTEGER NOT NULL, independent INTEGER NOT NULL, edited_at INTEGER NOT NULL,
 identity_key TEXT NOT NULL, saved_at INTEGER NOT NULL, renewal INTEGER NOT NULL,
 provider TEXT NOT NULL, profile TEXT NOT NULL, PRIMARY KEY(service,id))sql";
constexpr const char* kSchemaRest = R"sql(
CREATE INDEX accounts_mailbox ON accounts(mailbox);
CREATE TABLE vault(id TEXT PRIMARY KEY NOT NULL, service TEXT NOT NULL, account_id TEXT NOT NULL, item TEXT NOT NULL);
CREATE INDEX vault_link ON vault(service,account_id);
CREATE TABLE options(id INTEGER PRIMARY KEY CHECK(id=1), settings TEXT NOT NULL);
CREATE TABLE history(position INTEGER PRIMARY KEY, at INTEGER NOT NULL, service TEXT NOT NULL, previous TEXT NOT NULL,
 target TEXT NOT NULL, trigger TEXT NOT NULL);
PRAGMA user_version=2;
)sql";
// v1 -> v2: SQLite cannot change a CHECK, so the accounts table is copied into one that allows Antigravity.
constexpr const char* kUpgradeRest = R"sql(
INSERT INTO accounts_v2 SELECT * FROM accounts;
DROP TABLE accounts;
ALTER TABLE accounts_v2 RENAME TO accounts;
CREATE INDEX accounts_mailbox ON accounts(mailbox);
PRAGMA user_version=2;
COMMIT;
)sql";

std::string AccountsTable(const char* name) { return std::string("CREATE TABLE ") + name + "(" + kAccountColumns + ");"; }
std::string Schema()
{
    return "CREATE TABLE mailboxes(address TEXT PRIMARY KEY NOT NULL, banned_at INTEGER NOT NULL, edited_at INTEGER NOT NULL);\n" + AccountsTable("accounts") +
           kSchemaRest;
}
std::string UpgradeFrom1() { return "BEGIN IMMEDIATE;\n" + AccountsTable("accounts_v2") + kUpgradeRest; }

void Check(bool ok)
{
    if (!ok)
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_INVALID_DATA), L"Account database operation failed");
}

bool Exists(const fs::path& path)
{
    std::error_code ec;
    const bool exists = fs::exists(path, ec);
    if (ec)
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ec.value()));
    return exists;
}

using Connection = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;
Connection Open(const fs::path& path, bool create)
{
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(winrt::to_string(path.native()).c_str(), &raw, SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0), nullptr);
    Connection db(raw, sqlite3_close_v2);
    Check(rc == SQLITE_OK);
    Check(sqlite3_busy_timeout(raw, 2000) == SQLITE_OK);
    return db;
}

void Run(sqlite3* db, const char* sql) { Check(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK); }

class Statement {
public:
    Statement(sqlite3* db, const char* sql)
    {
        sqlite3_stmt* raw = nullptr;
        const int rc = sqlite3_prepare_v2(db, sql, -1, &raw, nullptr);
        stmt_.reset(raw);
        Check(rc == SQLITE_OK);
    }
    bool Next()
    {
        const int rc = sqlite3_step(stmt_.get());
        Check(rc == SQLITE_ROW || rc == SQLITE_DONE);
        return rc == SQLITE_ROW;
    }
    int64_t Number(int col) const { return sqlite3_column_int64(stmt_.get(), col); }
    std::wstring Text(int col) const
    {
        const auto* value = static_cast<const wchar_t*>(sqlite3_column_text16(stmt_.get(), col));
        Check(value != nullptr);
        return std::wstring(value, size_t(sqlite3_column_bytes16(stmt_.get(), col)) / sizeof(wchar_t));
    }
    JsonObject Object(int col) const
    {
        JsonObject result{nullptr};
        Check(JsonObject::TryParse(Text(col), result));
        return result;
    }
    template<class... Args> void Write(const Args&... args)
    {
        int i = 0;
        (Bind(++i, args), ...);
        Check(!Next());
        Check(sqlite3_reset(stmt_.get()) == SQLITE_OK);
    }

private:
    void Bind(int i, int64_t value) { Check(sqlite3_bind_int64(stmt_.get(), i, value) == SQLITE_OK); }
    void Bind(int i, std::wstring_view value)
    {
        Check(sqlite3_bind_text16(stmt_.get(), i, value.empty() ? L"" : value.data(), int(value.size() * sizeof(wchar_t)), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt_{nullptr, sqlite3_finalize};
};

int64_t VersionOf(sqlite3* db)
{
    Statement version(db, "PRAGMA user_version");
    Check(version.Next());
    return version.Number(0);
}

void Version(sqlite3* db) { Check(VersionOf(db) == kVersion); }

// A failed upgrade rolls back and leaves v1 as it was.
void Upgrade(sqlite3* db)
{
    const int64_t version = VersionOf(db);
    if (version == kVersion)
        return;
    Check(version == 1);
    if (sqlite3_exec(db, UpgradeFrom1().c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        Check(false);
    }
}

void Read(sqlite3* db, AccountStore& out)
{
    Version(db);
    Run(db, "BEGIN");
    Statement settings(db, "SELECT settings FROM options WHERE id=1");
    Check(settings.Next());
    out.options = OptionsFrom(settings.Object(0));
    Check(ValidateOptions(out.options).empty());
    Statement mail(db, "SELECT address,banned_at,edited_at FROM mailboxes");
    while (mail.Next())
        out.mailboxes.emplace(mail.Text(0), MailboxRecord{mail.Number(1), mail.Number(2)});
    Statement rows(
        db,
        "SELECT service,id,label,notes,override_mail,added_at,banned_at,login_until,independent,edited_at,identity_key,saved_at,renewal,provider,profile FROM accounts ORDER BY rowid");
    while (rows.Next()) {
        auto common = [&](auto& a) {
            a.id = rows.Text(1);
            a.label = rows.Text(2);
            a.notes = rows.Text(3);
            a.addedAt = rows.Number(5);
            a.life = {rows.Text(4), rows.Number(6), rows.Number(7), rows.Number(9), rows.Number(8) != 0};
            Check(!a.id.empty());
        };
        if (rows.Text(0) == L"claude") {
            auto& a = out.claude.emplace_back();
            common(a);
            a.expiresOverride = rows.Number(12);
            a.oauth = rows.Object(13);
            if (!rows.Text(14).empty())
                a.account = rows.Object(14);
        } else if (rows.Text(0) == L"codex") {
            auto& a = out.codex.emplace_back();
            common(a);
            a.key = rows.Text(10);
            a.savedAt = rows.Number(11);
            a.auth = rows.Object(13);
        } else {
            Check(rows.Text(0) == L"antigravity");
            auto& a = out.antigravity.emplace_back();
            common(a);
            a.key = rows.Text(10);
            a.savedAt = rows.Number(11);
            a.auth = rows.Object(13);
        }
    }
    Statement vault(db, "SELECT id,item FROM vault ORDER BY rowid");
    while (vault.Next()) {
        VaultEntry e = VaultEntryFrom(vault.Object(1));
        Check(!e.id.empty() && e.id == vault.Text(0) && ValidateVaultEntry(e).empty());
        out.vault.push_back(std::move(e));
    }
    Statement history(db, "SELECT at,service,previous,target,trigger FROM history ORDER BY position");
    while (history.Next())
        out.history.push_back({history.Number(0), history.Text(1), history.Text(2), history.Text(3), history.Text(4)});
    Run(db, "COMMIT");
}

void Write(sqlite3* db, const AccountStore& book, bool create)
{
    // Closing a failed transaction rolls it back. Do not rewrite unchanged provider/vault data.
    Run(db, "PRAGMA secure_delete=ON; BEGIN IMMEDIATE");
    if (create)
        Run(db, Schema().c_str());
    Version(db);
    Run(db, "CREATE TEMP TABLE seen(kind TEXT,id TEXT,PRIMARY KEY(kind,id)) WITHOUT ROWID");
    Statement seen(db, "INSERT INTO seen VALUES(?,?)");
    Statement row(db, R"sql(INSERT INTO accounts VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(service,id) DO UPDATE SET
        label=excluded.label,notes=excluded.notes,mailbox=excluded.mailbox,override_mail=excluded.override_mail,
        added_at=excluded.added_at,banned_at=excluded.banned_at,login_until=excluded.login_until,independent=excluded.independent,
        edited_at=excluded.edited_at,identity_key=excluded.identity_key,saved_at=excluded.saved_at,renewal=excluded.renewal,
        provider=excluded.provider,profile=excluded.profile
        WHERE (label,notes,mailbox,override_mail,added_at,banned_at,login_until,independent,edited_at,identity_key,saved_at,renewal,provider,profile)
          <> (excluded.label,excluded.notes,excluded.mailbox,excluded.override_mail,excluded.added_at,excluded.banned_at,excluded.login_until,
              excluded.independent,excluded.edited_at,excluded.identity_key,excluded.saved_at,excluded.renewal,excluded.provider,excluded.profile))sql");
    auto put = [&](const auto& a, const wchar_t* service, const std::wstring& key, int64_t saved, int64_t renewal, const JsonObject& doc,
                   const JsonObject& profile) {
        seen.Write(service, a.id);
        row.Write(service, a.id, a.label, a.notes, MailboxFor(a), a.life.mailbox, a.addedAt, a.life.bannedAt, a.life.loginUntil, a.life.independent,
                  a.life.editedAt, key, saved, renewal, doc.Stringify(), profile ? std::wstring(profile.Stringify()) : std::wstring());
    };
    for (const auto& a : book.claude)
        put(a, L"claude", L"", 0, a.expiresOverride, a.oauth, a.account);
    for (const auto& a : book.codex)
        put(a, L"codex", a.key, a.savedAt, 0, a.auth, nullptr);
    for (const auto& a : book.antigravity)
        put(a, L"antigravity", a.key, a.savedAt, 0, a.auth, nullptr);
    Statement vault(
        db,
        "INSERT INTO vault VALUES(?,?,?,?) ON CONFLICT(id) DO UPDATE SET service=excluded.service,account_id=excluded.account_id,item=excluded.item WHERE item<>excluded.item");
    for (const auto& e : book.vault) {
        seen.Write(L"vault", e.id);
        // The v1 columns retain a compatible primary link. The item carries the full set.
        const auto item = VaultEntryJson(e);
        vault.Write(e.id, Str(item, L"linkService"), Str(item, L"linkId"), item.Stringify());
    }
    Run(db, "DELETE FROM accounts WHERE NOT EXISTS(SELECT 1 FROM seen WHERE kind=accounts.service AND id=accounts.id);"
            "DELETE FROM vault WHERE NOT EXISTS(SELECT 1 FROM seen WHERE kind='vault' AND id=vault.id);"
            "DELETE FROM history;DELETE FROM mailboxes;");
    Statement mail(db, "INSERT INTO mailboxes VALUES(?,?,?)");
    for (const auto& [key, item] : book.mailboxes)
        mail.Write(key, item.bannedAt, item.editedAt);
    Statement history(db, "INSERT INTO history VALUES(?,?,?,?,?,?)");
    int64_t pos = 0;
    for (const auto& h : book.history)
        history.Write(pos++, h.at, h.service, h.from, h.to, h.trigger);
    Statement(db, "INSERT OR REPLACE INTO options VALUES(1,?)").Write(OptionsJson(book.options).Stringify());
    Run(db, "COMMIT");
}

bool DatabaseError(std::wstring& error)
{
    error = L"account database could not be read or written";
    return false;
}
} // namespace

bool AccountStore::Load(std::wstring& error)
{
    AccountStore next;
    next.file = file;
    try {
        if (Exists(file)) {
            const auto db = Open(file, false);
            Upgrade(db.get());
            Read(db.get(), next);
        } else {
            const auto legacy = fs::path(file).replace_extension(L".json");
            if (Exists(legacy) && !next.ReadLegacy(legacy, error))
                return false;
            if (!next.Save(error))
                return false;
        }
        *this = std::move(next);
        return true;
    } catch (const winrt::hresult_error&) {
        return DatabaseError(error);
    }
}

bool AccountStore::Save(std::wstring& error) const
{
    fs::path temp;
    try {
        if (Exists(file)) {
            Write(Open(file, false).get(), *this, false);
            return true;
        }
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        if (ec)
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ec.value()));
        temp = file;
        temp += L"." + NewVaultId() + L".tmp";
        Write(Open(temp, true).get(), *this, true);
        AccountStore check;
        Read(Open(temp, false).get(), check);
        Check(check.claude.size() == claude.size() && check.codex.size() == codex.size() && check.antigravity.size() == antigravity.size() &&
              check.vault == vault && check.history == history);
        Check(check.mailboxes == mailboxes && OptionsJson(check.options).Stringify() == OptionsJson(options).Stringify());
        for (size_t i = 0; i < claude.size(); ++i)
            Check(ClaudeAccountJson(check.claude[i]).Stringify() == ClaudeAccountJson(claude[i]).Stringify());
        for (size_t i = 0; i < codex.size(); ++i)
            Check(CodexAccountJson(check.codex[i]).Stringify() == CodexAccountJson(codex[i]).Stringify());
        for (size_t i = 0; i < antigravity.size(); ++i)
            Check(AntigravityAccountJson(check.antigravity[i]).Stringify() == AntigravityAccountJson(antigravity[i]).Stringify());
        Check(MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH) != 0);
        return true;
    } catch (const winrt::hresult_error&) {
        DatabaseError(error);
    }
    if (!temp.empty()) {
        std::error_code ec;
        fs::remove(temp, ec);
    }
    return false;
}
} // namespace vitro::accounts
