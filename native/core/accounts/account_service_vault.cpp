// AccountService, the password vault and backups (dev_docs/06 §6–7). None of this touches the network, so
// it takes lock_ only and never waits behind a quota check.
#include "accounts/account_service.h"

#include "accounts/account_transfer.h"
#include "accounts/backup_crypto.h"
#include "accounts/secret_clipboard.h"
#include "accounts/totp.h"
#include "log.h"

#include <algorithm>
#include <set>

namespace vitro::accounts {
namespace fs = std::filesystem;

namespace {
bool KnownLinks(AccountStore& store, const VaultLinks& links)
{
    return std::ranges::all_of(links, [&](const VaultLink& link) {
        return (link.service == L"claude" && store.FindClaude(link.id)) || (link.service == L"codex" && store.FindCodex(link.id)) ||
               (link.service == L"antigravity" && store.FindAntigravity(link.id));
    });
}

constexpr size_t kMaxImportBytes = 32 * 1024 * 1024;

std::wstring Lower(std::wstring s)
{
    for (auto& c : s)
        c = wchar_t(towlower(c));
    return s;
}

bool Contains(const std::wstring& text, const std::wstring& lowered) { return Lower(text).find(lowered) != std::wstring::npos; }

bool Matches(const VaultEntry& e, const std::wstring& q)
{
    if (q.empty() || Contains(e.title, q) || Contains(e.username, q) || Contains(e.notes, q))
        return true;
    for (const auto& s : e.urls)
        if (Contains(s, q))
            return true;
    for (const auto& s : e.tags)
        if (Contains(s, q))
            return true;
    for (const auto& f : e.fields)
        if (Contains(f.name, q) || (!f.hidden && Contains(f.value, q)))
            return true;
    return false;
}

JsonArray Strings(const std::vector<std::wstring>& list)
{
    JsonArray a;
    for (const auto& s : list)
        a.Append(JsonValue::CreateStringValue(s));
    return a;
}
} // namespace

JsonObject AccountService::VaultList(std::wstring_view query, std::wstring_view filter)
{
    const std::wstring q = Lower(std::wstring(query));
    const std::wstring f(filter);
    const int64_t now = NowMs() / 1000;
    std::lock_guard s(lock_);
    std::map<VaultLink, std::wstring> labels;
    for (const auto& a : store_.claude)
        labels[{L"claude", a.id}] = L"Claude · " + a.label;
    for (const auto& a : store_.codex)
        labels[{L"codex", a.id}] = L"Codex · " + a.label;
    for (const auto& a : store_.antigravity)
        labels[{L"antigravity", a.id}] = L"Antigravity · " + a.label;
    std::vector<const VaultEntry*> shown;
    std::map<std::wstring, int> tags;
    for (const VaultEntry& e : store_.vault) {
        for (const auto& t : e.tags)
            ++tags[t];
        bool keep = f.empty() || f == L"all";
        if (f == L"favorites")
            keep = e.favorite;
        else if (f == L"totp")
            keep = !e.totp.empty();
        else if (f == L"claude" || f == L"codex" || f == L"antigravity")
            keep = std::ranges::any_of(e.links, [&](const VaultLink& link) { return link.service == f; });
        else if (f.starts_with(L"account:"))
            keep = std::ranges::any_of(e.links, [&](const VaultLink& link) { return L"account:" + link.service + L":" + link.id == f; });
        else if (f.starts_with(L"tag:"))
            keep = std::ranges::find(e.tags, f.substr(4)) != e.tags.end();
        if (keep && Matches(e, q))
            shown.push_back(&e);
    }
    std::ranges::sort(shown, [](const VaultEntry* a, const VaultEntry* b) {
        if (a->favorite != b->favorite)
            return a->favorite;
        return Lower(a->title) < Lower(b->title);
    });
    JsonObject root;
    SetStr(root, L"op", L"vault");
    SetNum(root, L"total", double(store_.vault.size()));
    JsonArray items;
    for (const VaultEntry* e : shown) {
        JsonObject o;
        SetStr(o, L"id", e->id);
        SetStr(o, L"title", e->title);
        SetStr(o, L"username", e->username);
        SetStr(o, L"notes", e->notes);
        o.SetNamedValue(L"urls", Strings(e->urls));
        o.SetNamedValue(L"tags", Strings(e->tags));
        o.SetNamedValue(L"favorite", JsonValue::CreateBooleanValue(e->favorite));
        o.SetNamedValue(L"hasPassword", JsonValue::CreateBooleanValue(!e->password.empty()));
        WriteVaultLinks(o, e->links);
        if (!e->links.empty()) {
            auto label = labels.find(*e->links.begin());
            SetStr(o, L"linkLabel", label == labels.end() ? L"?" : label->second);
        }
        SetNum(o, L"updatedAt", double(e->updatedAt));
        JsonArray fields;
        for (size_t i = 0; i < e->fields.size(); ++i) {
            JsonObject x;
            SetNum(x, L"index", double(i));
            SetStr(x, L"name", e->fields[i].name);
            x.SetNamedValue(L"hidden", JsonValue::CreateBooleanValue(e->fields[i].hidden));
            SetStr(x, L"value", e->fields[i].hidden ? L"" : e->fields[i].value);
            fields.Append(x);
        }
        o.SetNamedValue(L"fields", fields);
        if (const auto spec = e->totp.empty() ? std::nullopt : ParseTotp(e->totp)) {
            JsonObject t;
            SetStr(t, L"code", TotpCode(*spec, now));
            SetNum(t, L"period", spec->period);
            SetNum(t, L"remaining", double(spec->period - now % spec->period));
            o.SetNamedValue(L"totp", t);
        }
        items.Append(o);
    }
    root.SetNamedValue(L"items", items);
    JsonArray tagList;
    for (const auto& [name, count] : tags) {
        JsonObject t;
        SetStr(t, L"name", name);
        SetNum(t, L"count", count);
        tagList.Append(t);
    }
    root.SetNamedValue(L"tags", tagList);
    JsonArray accounts;
    auto account = [&](const wchar_t* service, const std::wstring& id, const std::wstring& label) {
        JsonObject a;
        SetStr(a, L"service", service);
        SetStr(a, L"id", id);
        SetStr(a, L"label", label);
        accounts.Append(a);
    };
    for (const ClaudeAccount& a : store_.claude)
        account(L"claude", a.id, a.label);
    for (const CodexAccount& a : store_.codex)
        account(L"codex", a.id, a.label);
    for (const AntigravityAccount& a : store_.antigravity)
        account(L"antigravity", a.id, a.label);
    root.SetNamedValue(L"accounts", accounts);
    return root;
}

Result<JsonObject> AccountService::VaultGet(std::wstring_view id)
{
    std::lock_guard s(lock_);
    for (const VaultEntry& e : store_.vault)
        if (e.id == id)
            return VaultEntryJson(e);
    return Failure(FailKind::Invalid, L"No such item.");
}

Result<std::wstring> AccountService::VaultPut(const JsonObject& entry)
{
    VaultEntry e = VaultEntryFrom(entry);
    auto trim = [](std::wstring& t) {
        while (!t.empty() && iswspace(t.back()))
            t.pop_back();
        while (!t.empty() && iswspace(t.front()))
            t.erase(0, 1);
    };
    trim(e.title);
    trim(e.username);
    trim(e.totp);
    std::erase_if(e.urls, [](const std::wstring& u) { return u.empty(); });
    std::set<std::wstring> seen;
    std::erase_if(e.tags, [&](std::wstring& t) {
        trim(t);
        return t.empty() || !seen.insert(t).second;
    });
    if (const auto error = ValidateVaultEntry(e); !error.empty())
        return Failure(FailKind::Invalid, error);
    {
        std::lock_guard s(lock_);
        if (!storeReadable_)
            return Failure(FailKind::Invalid, L"The account book could not be read; it is left as it is.");
        if (!KnownLinks(store_, e.links))
            return Failure(FailKind::Invalid, L"The linked account is no longer in the book.");
        e.updatedAt = NowMs();
        AccountStore next = store_;
        auto it = e.id.empty() ? next.vault.end() : std::ranges::find(next.vault, e.id, &VaultEntry::id);
        if (it == next.vault.end()) {
            e.id = NewVaultId();
            e.createdAt = e.updatedAt;
            next.vault.push_back(e);
        } else {
            e.createdAt = it->createdAt;
            *it = e;
        }
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    return e.id;
}

Fail AccountService::SetVaultLinks(const JsonObject& request)
{
    if (!request.HasKey(L"links"))
        return Failure(FailKind::Invalid, L"Unknown linked service.");
    auto patch = VaultEntryFrom(request);
    {
        std::lock_guard s(lock_);
        if (!KnownLinks(store_, patch.links))
            return Failure(FailKind::Invalid, L"The linked account is no longer in the book.");
        AccountStore next = store_;
        auto it = std::ranges::find(next.vault, patch.id, &VaultEntry::id);
        if (it == next.vault.end())
            return Failure(FailKind::Invalid, L"No such item.");
        if (it->links == patch.links)
            return {};
        it->links = std::move(patch.links);
        it->updatedAt = NowMs();
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    return {};
}

// A star changes one field. The window never needs the private fields to toggle it.
Fail AccountService::VaultFavorite(std::wstring_view id, bool favorite)
{
    {
        std::lock_guard s(lock_);
        AccountStore next = store_;
        auto it = std::ranges::find(next.vault, id, &VaultEntry::id);
        if (it == next.vault.end())
            return Failure(FailKind::Invalid, L"No such item.");
        if (it->favorite == favorite)
            return {};
        it->favorite = favorite;
        it->updatedAt = NowMs();
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    return {};
}

Fail AccountService::VaultDelete(std::wstring_view id)
{
    {
        std::lock_guard s(lock_);
        AccountStore next = store_;
        const auto before = next.vault.size();
        std::erase_if(next.vault, [&](const VaultEntry& e) { return e.id == id; });
        if (next.vault.size() == before)
            return Failure(FailKind::Invalid, L"No such item.");
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    return {};
}

Fail AccountService::VaultCopy(std::wstring_view id, std::wstring_view what)
{
    std::wstring value;
    {
        std::lock_guard s(lock_);
        const auto it = std::ranges::find(store_.vault, std::wstring(id), &VaultEntry::id);
        if (it == store_.vault.end())
            return Failure(FailKind::Invalid, L"No such item.");
        if (what == L"username")
            value = it->username;
        else if (what == L"password")
            value = it->password;
        else if (what == L"notes")
            value = it->notes;
        else if (what == L"url")
            value = it->urls.empty() ? L"" : it->urls.front();
        else if (what == L"totp") {
            if (const auto spec = ParseTotp(it->totp))
                value = TotpCode(*spec, NowMs() / 1000);
        } else if (what.starts_with(L"field:")) {
            const size_t i = size_t(_wtoi(std::wstring(what.substr(6)).c_str()));
            if (i < it->fields.size())
                value = it->fields[i].value;
        }
    }
    if (value.empty())
        return Failure(FailKind::Invalid, L"There is nothing to copy.");
    const bool ok = CopySecret(value);
    SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
    return ok ? Fail{} : Failure(FailKind::Invalid, L"The clipboard is busy. Try again.");
}

Fail AccountService::Export(const fs::path& file, std::wstring_view password, unsigned scope)
{
    if (!(scope & kTransferAll))
        return Failure(FailKind::Invalid, L"Choose what to export.");
    std::string plain;
    {
        std::lock_guard s(lock_);
        plain = BuildExport(store_, scope & kTransferAll, NowMs());
    }
    auto sealed = SealBackup(plain, password); // PBKDF2 takes a moment: outside the lock
    SecureZeroMemory(plain.data(), plain.size());
    if (!sealed)
        return sealed.fail;
    if (!WriteFileAtomic(file, *sealed.value))
        return Failure(FailKind::Invalid, L"Could not write the backup file.");
    Log(L"accounts: exported a backup (scope %u)", scope);
    return {};
}

Result<AccountService::ImportOutcome> AccountService::Import(const fs::path& file, std::wstring_view password, unsigned scope)
{
    std::string bytes;
    bool exists = false;
    if (!ReadFileBytes(file, bytes, exists) || !exists)
        return Failure(FailKind::Invalid, L"Could not read the file.");
    if (bytes.size() > kMaxImportBytes)
        return Failure(FailKind::Invalid, L"The file is too large.");
    std::lock_guard op(op_);
    ImportOutcome out;
    if (IsSealedBackup(bytes)) {
        if (password.empty()) {
            out.needsPassword = true;
            return out;
        }
        auto opened = OpenBackup(bytes, password);
        if (!opened)
            return opened.fail;
        bytes = std::move(*opened.value);
    }
    const auto set = ParseImport(bytes, NowMs());
    SecureZeroMemory(bytes.data(), bytes.size());
    if (!set)
        return set.fail;
    {
        std::lock_guard s(lock_);
        if (!storeReadable_)
            return Failure(FailKind::Invalid, L"The account book could not be read; it is left as it is.");
        AccountStore next = store_;
        const MergeCounts n = MergeImport(next, *set.value, scope & kTransferAll, NowMs());
        out.format = set.value->format;
        out.vaultAdded = n.vaultAdded;
        out.vaultUpdated = n.vaultUpdated;
        out.claude = n.claude;
        out.codex = n.codex;
        out.antigravity = n.antigravity;
        out.options = n.options;
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
        pending_.reset();
        notified_.reset();
        cliIdentified_ = false;
    }
    Log(L"accounts: imported %ls (%d new, %d updated items; %d Claude, %d Codex, %d Antigravity)", out.format.c_str(), out.vaultAdded, out.vaultUpdated,
        out.claude, out.codex, out.antigravity);
    Changed();
    Refresh(false);
    return out;
}

} // namespace vitro::accounts
