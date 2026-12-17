#include "accounts/account_transfer.h"

#include "accounts/antigravity_auth.h"
#include "accounts/claude_api.h"
#include "accounts/codex_auth.h"
#include "accounts/totp.h"
#include "utf8_util.h"

#include <map>

namespace vitro::accounts {
namespace json = winrt::Windows::Data::Json;

namespace {
constexpr wchar_t kFormat[] = L"vitro-account-book";

std::wstring Lower(std::wstring s)
{
    for (auto& c : s)
        c = wchar_t(towlower(c));
    return s;
}

std::wstring Trim(std::wstring_view s)
{
    while (!s.empty() && iswspace(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && iswspace(s.back()))
        s.remove_suffix(1);
    return std::wstring(s);
}

JsonArray ArrayOf(const JsonObject& o, const wchar_t* key)
{
    if (!o)
        return nullptr;
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::Array ? v.GetArray() : nullptr;
}

bool Bool(const JsonObject& o, const wchar_t* key)
{
    const auto v = o ? o.TryLookup(key) : nullptr;
    return v && v.ValueType() == json::JsonValueType::Boolean && v.GetBoolean();
}

// Any JSON scalar as text (Bitwarden's boolean fields, numbers in other exports).
std::wstring Text(const JsonObject& o, const wchar_t* key)
{
    const auto v = o ? o.TryLookup(key) : nullptr;
    if (!v)
        return {};
    switch (v.ValueType()) {
    case json::JsonValueType::String: return std::wstring(v.GetString());
    case json::JsonValueType::Boolean: return v.GetBoolean() ? L"true" : L"false";
    case json::JsonValueType::Number: return std::wstring(v.Stringify());
    default: return {};
    }
}

std::wstring HostOf(const std::wstring& url)
{
    std::wstring_view u = url;
    if (const size_t scheme = u.find(L"://"); scheme != u.npos)
        u.remove_prefix(scheme + 3);
    return std::wstring(u.substr(0, u.find_first_of(L"/?#:")));
}

void Finish(VaultEntry& e, int64_t now)
{
    if (e.title.empty())
        e.title = !e.urls.empty() ? HostOf(e.urls.front()) : !e.username.empty() ? e.username : L"Imported item";
    if (e.title.size() > 200)
        e.title.resize(200);
    e.createdAt = e.createdAt ? e.createdAt : now;
}

Result<TransferSet> FromVitro(const JsonObject& root)
{
    TransferSet set;
    set.format = L"vitro";
    set.mailboxes = ReadMailboxes(root);
    if (const JsonArray list = ArrayOf(root, L"vault"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                set.vault.push_back(VaultEntryFrom(v.GetObject()));
    if (const JsonArray list = ArrayOf(root, L"claude"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (ClaudeAccount a = ClaudeAccountFrom(v.GetObject()); a.oauth)
                    set.claude.push_back(std::move(a));
    if (const JsonArray list = ArrayOf(root, L"codex"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (CodexAccount a = CodexAccountFrom(v.GetObject()); a.auth && codex::IdentityOf(a.auth))
                    set.codex.push_back(std::move(a));
    if (const JsonArray list = ArrayOf(root, L"antigravity"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (AntigravityAccount a = AntigravityAccountFrom(v.GetObject()); a.auth && antigravity::IdentityOf(a.auth))
                    set.antigravity.push_back(std::move(a));
    if (const JsonObject o = Obj(root, L"options"))
        if (const AccountOptions options = OptionsFrom(o); ValidateOptions(options).empty())
            set.options = options;
    return set;
}

// LocalAuthenticator's backup: [{name, username, password, secret, recoveryEmail}].
Result<TransferSet> FromLocalAuthenticator(const JsonArray& list, int64_t now)
{
    TransferSet set;
    set.format = L"local-authenticator";
    for (const auto& v : list) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        const JsonObject o = v.GetObject();
        VaultEntry e;
        e.title = Str(o, L"name");
        e.username = Str(o, L"username");
        e.password = Str(o, L"password");
        e.totp = Str(o, L"secret");
        if (const auto mail = Str(o, L"recoveryEmail"); !mail.empty())
            e.fields.push_back({L"Recovery email", mail, false});
        Finish(e, now);
        set.vault.push_back(std::move(e));
    }
    if (set.vault.empty())
        return Failure(FailKind::Invalid, L"The file has no items.");
    return set;
}

// Bitwarden's unencrypted JSON export: logins and secure notes; folders become tags.
Result<TransferSet> FromBitwarden(const JsonObject& root, int64_t now)
{
    if (Bool(root, L"encrypted"))
        return Failure(FailKind::Invalid, L"Export from Bitwarden without encryption (JSON) to import here.");
    std::map<std::wstring, std::wstring> folders;
    if (const JsonArray list = ArrayOf(root, L"folders"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                folders[Str(v.GetObject(), L"id")] = Str(v.GetObject(), L"name");
    TransferSet set;
    set.format = L"bitwarden";
    for (const auto& v : ArrayOf(root, L"items")) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        const JsonObject o = v.GetObject();
        const int type = int(Num(o, L"type").value_or(1));
        if (type != 1 && type != 2)
            continue; // cards and identities have no place here
        VaultEntry e;
        e.title = Str(o, L"name");
        e.notes = Str(o, L"notes");
        e.favorite = Bool(o, L"favorite");
        if (const JsonObject login = Obj(o, L"login")) {
            e.username = Str(login, L"username");
            e.password = Str(login, L"password");
            e.totp = Str(login, L"totp");
            if (const JsonArray uris = ArrayOf(login, L"uris"))
                for (const auto& u : uris)
                    if (u.ValueType() == json::JsonValueType::Object)
                        if (auto uri = Str(u.GetObject(), L"uri"); !uri.empty())
                            e.urls.push_back(uri);
        }
        if (const JsonArray fields = ArrayOf(o, L"fields"))
            for (const auto& f : fields)
                if (f.ValueType() == json::JsonValueType::Object) {
                    const JsonObject x = f.GetObject();
                    if (auto name = Str(x, L"name"); !name.empty())
                        e.fields.push_back({name, Text(x, L"value"), Num(x, L"type").value_or(0) == 1});
                }
        if (const auto folder = folders.find(Str(o, L"folderId")); folder != folders.end() && !folder->second.empty())
            e.tags.push_back(folder->second);
        Finish(e, now);
        set.vault.push_back(std::move(e));
    }
    if (set.vault.empty())
        return Failure(FailKind::Invalid, L"The file has no items.");
    return set;
}

Result<TransferSet> FromOtpauth(std::wstring_view text, int64_t now)
{
    TransferSet set;
    set.format = L"otpauth";
    while (!text.empty()) {
        const size_t end = std::min(text.find(L'\n'), text.size());
        const std::wstring line = Trim(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        const auto spec = line.empty() ? std::nullopt : ParseTotp(line);
        if (!spec)
            continue;
        VaultEntry e;
        e.title = spec->issuer.empty() ? spec->account : spec->issuer;
        e.username = spec->issuer.empty() ? L"" : spec->account;
        e.totp = line;
        Finish(e, now);
        set.vault.push_back(std::move(e));
    }
    if (set.vault.empty())
        return Failure(FailKind::Invalid, L"The file has no items.");
    return set;
}

// A CSV with a header row; columns are recognised by the names browsers, Bitwarden and KeePass use.
Result<TransferSet> FromCsv(std::wstring_view text, int64_t now)
{
    const auto rows = ParseCsv(text);
    if (rows.size() < 2)
        return Failure(FailKind::Invalid, L"This file is not a format Vitro can import.");
    const std::map<std::wstring, std::wstring> names = {
        {L"name", L"title"},          {L"title", L"title"},   {L"account", L"title"},  {L"url", L"url"},           {L"login_uri", L"url"},
        {L"website", L"url"},         {L"web site", L"url"},  {L"uri", L"url"},        {L"username", L"username"}, {L"login_username", L"username"},
        {L"login name", L"username"}, {L"user", L"username"}, {L"email", L"username"}, {L"password", L"password"}, {L"login_password", L"password"},
        {L"note", L"notes"},          {L"notes", L"notes"},   {L"comments", L"notes"}, {L"extra", L"notes"},       {L"totp", L"totp"},
        {L"login_totp", L"totp"},     {L"otpauth", L"totp"},  {L"otp", L"totp"},       {L"folder", L"tag"},        {L"group", L"tag"},
        {L"grouping", L"tag"},        {L"tags", L"tag"},      {L"category", L"tag"},   {L"favorite", L"favorite"},
    };
    std::vector<std::wstring> columns;
    bool known = false;
    for (const auto& h : rows.front()) {
        const auto it = names.find(Lower(Trim(h)));
        columns.push_back(it == names.end() ? L"" : it->second);
        known |= it != names.end() && (it->second == L"password" || it->second == L"totp" || it->second == L"username");
    }
    if (!known)
        return Failure(FailKind::Invalid, L"This file is not a format Vitro can import.");
    TransferSet set;
    set.format = L"csv";
    for (size_t r = 1; r < rows.size(); ++r) {
        VaultEntry e;
        bool any = false;
        for (size_t c = 0; c < rows[r].size() && c < columns.size(); ++c) {
            const std::wstring value = rows[r][c];
            if (value.empty() || columns[c].empty())
                continue;
            any = true;
            const std::wstring& col = columns[c];
            if (col == L"title")
                e.title = value;
            else if (col == L"url")
                e.urls.push_back(value);
            else if (col == L"username")
                e.username = value;
            else if (col == L"password")
                e.password = value;
            else if (col == L"notes")
                e.notes = value;
            else if (col == L"totp")
                e.totp = value;
            else if (col == L"tag")
                e.tags.push_back(value);
            else if (col == L"favorite")
                e.favorite = value == L"1" || Lower(value) == L"true";
        }
        if (!any)
            continue;
        Finish(e, now);
        set.vault.push_back(std::move(e));
    }
    if (set.vault.empty())
        return Failure(FailKind::Invalid, L"The file has no items.");
    return set;
}

// Where an imported account's id lands in the book.
std::wstring FreeId(const std::wstring& wanted, auto taken) { return !wanted.empty() && !taken(wanted) ? wanted : NewVaultId(); }
} // namespace

std::vector<std::vector<std::wstring>> ParseCsv(std::wstring_view text)
{
    std::vector<std::vector<std::wstring>> rows;
    std::vector<std::wstring> row;
    std::wstring field;
    bool quoted = false, started = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (quoted) {
            if (c == L'"' && i + 1 < text.size() && text[i + 1] == L'"') {
                field += L'"';
                ++i;
            } else if (c == L'"') {
                quoted = false;
            } else {
                field += c;
            }
            continue;
        }
        if (c == L'"' && field.empty()) {
            quoted = started = true;
        } else if (c == L',') {
            row.push_back(std::move(field));
            field.clear();
            started = true;
        } else if (c == L'\n' || c == L'\r') {
            if (c == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n')
                ++i;
            if (started || !field.empty()) {
                row.push_back(std::move(field));
                rows.push_back(std::move(row));
            }
            row.clear();
            field.clear();
            started = false;
        } else {
            field += c;
            started = true;
        }
    }
    if (started || !field.empty()) {
        row.push_back(std::move(field));
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string BuildExport(const AccountStore& store, unsigned scope, int64_t now)
{
    JsonObject root;
    SetStr(root, L"format", kFormat);
    SetNum(root, L"version", 1);
    SetStr(root, L"exportedAt", FormatRfc3339(now));
    if (scope & kTransferVault) {
        JsonArray a;
        for (const VaultEntry& e : store.vault)
            a.Append(VaultEntryJson(e));
        root.SetNamedValue(L"vault", a);
    }
    Mailboxes boxes;
    auto include = [&](const auto& a) {
        const auto it = store.mailboxes.find(MailboxFor(a));
        if (it != store.mailboxes.end())
            boxes.insert(*it);
    };
    if (scope & kTransferClaude) {
        JsonArray a;
        for (const ClaudeAccount& c : store.claude) {
            a.Append(ClaudeAccountJson(c));
            include(c);
        }
        root.SetNamedValue(L"claude", a);
    }
    if (scope & kTransferCodex) {
        JsonArray a;
        for (const CodexAccount& c : store.codex) {
            a.Append(CodexAccountJson(c));
            include(c);
        }
        root.SetNamedValue(L"codex", a);
    }
    if (scope & kTransferAntigravity) {
        JsonArray a;
        for (const AntigravityAccount& g : store.antigravity) {
            a.Append(AntigravityAccountJson(g));
            include(g);
        }
        root.SetNamedValue(L"antigravity", a);
    }
    if (!boxes.empty())
        root.SetNamedValue(L"mailboxes", WriteMailboxes(boxes));
    if (scope & kTransferOptions)
        root.SetNamedValue(L"options", OptionsJson(store.options));
    return ToUtf8(root);
}

Result<TransferSet> ParseImport(std::string_view text, int64_t now)
{
    const std::wstring wide = Utf8ToWide(text);
    const std::wstring trimmed = Trim(wide);
    if (trimmed.empty())
        return Failure(FailKind::Invalid, L"The file is empty.");
    if (trimmed.front() == L'[') {
        JsonArray list{nullptr};
        if (JsonArray::TryParse(trimmed, list))
            return FromLocalAuthenticator(list, now);
    }
    if (trimmed.front() == L'{') {
        JsonObject root{nullptr};
        if (JsonObject::TryParse(trimmed, root)) {
            const auto format = Str(root, L"format");
            if (format == kFormat || format == L"atrium-account-book")
                return FromVitro(root);
            if (ArrayOf(root, L"items") || Bool(root, L"encrypted"))
                return FromBitwarden(root, now);
        }
        return Failure(FailKind::Invalid, L"This file is not a format Vitro can import.");
    }
    if (_wcsnicmp(trimmed.c_str(), L"otpauth://", 10) == 0)
        return FromOtpauth(trimmed, now);
    return FromCsv(trimmed, now);
}

MergeCounts MergeImport(AccountStore& store, const TransferSet& set, unsigned scope, int64_t now)
{
    MergeCounts n;
    auto mergeLife = [&](const auto& in, auto* mine) {
        const auto key = MailboxFor(in);
        if (const auto it = set.mailboxes.find(key); it != set.mailboxes.end() && it->second.editedAt > store.mailboxes[key].editedAt)
            store.mailboxes[key] = it->second;
        if (mine && in.life.editedAt > mine->life.editedAt) {
            mine->life = in.life;
            return true;
        }
        return false;
    };
    std::map<std::wstring, std::wstring> claudeIds, codexIds, antigravityIds; // imported id -> the book's
    if (scope & kTransferClaude) {
        for (const ClaudeAccount& in : set.claude) {
            ClaudeAccount* mine = store.FindClaudeByUuid(claude::AccountUuid(in.account));
            if (!mine)
                for (ClaudeAccount& a : store.claude)
                    if (claude::RefreshToken(a.oauth) == claude::RefreshToken(in.oauth))
                        mine = &a;
            const bool lifeChanged = mergeLife(in, mine);
            if (mine) {
                // Only newer tokens: an older refresh token may already have been spent.
                if (claude::ExpiresAt(in.oauth) > claude::ExpiresAt(mine->oauth)) {
                    mine->oauth = Clone(in.oauth);
                    if (in.account)
                        mine->account = Clone(in.account);
                    ++n.claude;
                } else if (lifeChanged)
                    ++n.claude;
                claudeIds[in.id] = mine->id;
                continue;
            }
            ClaudeAccount a = in;
            a.id = FreeId(in.id, [&](const std::wstring& id) { return store.FindClaude(id) != nullptr; });
            a.oauth = Clone(in.oauth);
            a.account = in.account ? Clone(in.account) : JsonObject(nullptr);
            a.addedAt = a.addedAt ? a.addedAt : now;
            claudeIds[in.id] = a.id;
            store.claude.push_back(std::move(a));
            ++n.claude;
        }
    }
    if (scope & kTransferCodex) {
        for (const CodexAccount& in : set.codex) {
            const auto ident = codex::IdentityOf(in.auth);
            if (!ident)
                continue;
            auto* mine = store.FindCodexByKey(ident.value->key);
            const bool lifeChanged = mergeLife(in, mine);
            if (mine) {
                if (in.savedAt > mine->savedAt) {
                    mine->auth = Clone(in.auth);
                    mine->savedAt = in.savedAt;
                    ++n.codex;
                } else if (lifeChanged)
                    ++n.codex;
                codexIds[in.id] = mine->id;
                continue;
            }
            CodexAccount a = in;
            a.id = FreeId(in.id, [&](const std::wstring& id) { return store.FindCodex(id) != nullptr; });
            a.key = ident.value->key;
            a.auth = Clone(in.auth);
            a.addedAt = a.addedAt ? a.addedAt : now;
            codexIds[in.id] = a.id;
            store.codex.push_back(std::move(a));
            ++n.codex;
        }
    }
    if (scope & kTransferAntigravity) {
        for (const AntigravityAccount& in : set.antigravity) {
            const auto ident = antigravity::IdentityOf(in.auth);
            if (!ident)
                continue;
            auto* mine = store.FindAntigravityByKey(ident.value->key);
            const bool lifeChanged = mergeLife(in, mine);
            if (mine) {
                if (in.savedAt > mine->savedAt) {
                    mine->auth = Clone(in.auth);
                    mine->savedAt = in.savedAt;
                    ++n.antigravity;
                } else if (lifeChanged)
                    ++n.antigravity;
                antigravityIds[in.id] = mine->id;
                continue;
            }
            AntigravityAccount a = in;
            a.id = FreeId(in.id, [&](const std::wstring& id) { return store.FindAntigravity(id) != nullptr; });
            a.key = ident.value->key;
            a.auth = Clone(in.auth);
            a.addedAt = a.addedAt ? a.addedAt : now;
            antigravityIds[in.id] = a.id;
            store.antigravity.push_back(std::move(a));
            ++n.antigravity;
        }
    }
    if ((scope & kTransferOptions) && set.options) {
        store.options = *set.options;
        n.options = true;
    }
    if (scope & kTransferVault) {
        for (VaultEntry e : set.vault) {
            if (!ValidateVaultEntry(e).empty())
                continue;
            VaultLinks remapped;
            for (auto link : e.links) {
                const auto& ids = link.service == L"codex" ? codexIds : link.service == L"antigravity" ? antigravityIds : claudeIds;
                if (const auto it = ids.find(link.id); it != ids.end())
                    link.id = it->second;
                remapped.insert(std::move(link));
            }
            e.links = std::move(remapped);
            VaultEntry* mine = nullptr;
            for (VaultEntry& v : store.vault)
                if ((!e.id.empty() && v.id == e.id) || SameLogin(v, e))
                    mine = &v;
            if (mine) {
                if (e.updatedAt > mine->updatedAt) {
                    e.id = mine->id;
                    e.createdAt = mine->createdAt;
                    *mine = std::move(e);
                    ++n.vaultUpdated;
                }
                continue;
            }
            e.id = FreeId(e.id, [&](const std::wstring& id) { return std::ranges::any_of(store.vault, [&](const VaultEntry& v) { return v.id == id; }); });
            e.createdAt = e.createdAt ? e.createdAt : now;
            e.updatedAt = e.updatedAt ? e.updatedAt : now;
            store.vault.push_back(std::move(e));
            ++n.vaultAdded;
        }
    }
    return n;
}

} // namespace vitro::accounts
