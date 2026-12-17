#include "accounts/account_store.h"

#include "accounts/antigravity_auth.h"
#include "accounts/claude_api.h"
#include "accounts/codex_auth.h"
#include "utf8_util.h"

#include <objbase.h>

namespace vitro::accounts {
namespace json = winrt::Windows::Data::Json;
namespace fs = std::filesystem;

namespace {
constexpr size_t kHistoryMax = 50;

std::wstring NewId()
{
    GUID g{};
    CoCreateGuid(&g);
    wchar_t text[40];
    swprintf_s(text, L"%08lx-%04hx-%04hx-%02x%02x-%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
               g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return text;
}

int64_t Int(const JsonObject& o, std::wstring_view key)
{
    const double value = Num(o, key).value_or(0);
    return value > 0 && value <= 253402214400000.0 ? int64_t(value) : 0;
}

AccountLife ReadLife(const JsonObject& o)
{
    return {MailKey(Str(o, L"mailbox")), Int(o, L"bannedAt"), Int(o, L"loginUntil"), Int(o, L"lifeEditedAt"), Str(o, L"verification") == L"independent"};
}

void WriteLife(JsonObject& o, const AccountLife& life)
{
    SetStr(o, L"mailbox", life.mailbox);
    SetNum(o, L"bannedAt", double(life.bannedAt));
    SetNum(o, L"loginUntil", double(life.loginUntil));
    SetNum(o, L"lifeEditedAt", double(life.editedAt));
    SetStr(o, L"verification", life.independent ? L"independent" : L"mail");
}

void SetOptional(JsonObject& o, std::wstring_view key, const JsonObject& value)
{
    o.SetNamedValue(winrt::hstring(key), value ? json::IJsonValue(Clone(value)) : json::IJsonValue(JsonValue::CreateNullValue()));
}

JsonArray Array(const JsonObject& o, std::wstring_view key)
{
    if (!o)
        return nullptr;
    const auto v = o.TryLookup(winrt::hstring(key));
    return v && v.ValueType() == json::JsonValueType::Array ? v.GetArray() : nullptr;
}

std::wstring LocalPart(const std::wstring& email)
{
    const size_t at = email.find(L'@');
    return at == email.npos ? email : email.substr(0, at);
}

JsonObject ReadJsonFile(const fs::path& path, bool& exists, std::wstring& error)
{
    std::string bytes;
    if (!ReadFileBytes(path, bytes, exists)) {
        error = L"cannot read " + path.wstring();
        return nullptr;
    }
    if (!exists)
        return nullptr;
    JsonObject root = ParseObject(bytes);
    if (!root)
        error = path.filename().wstring() + L" is not valid JSON";
    return root;
}
} // namespace

ClaudeAccount ClaudeAccountFrom(const JsonObject& o)
{
    ClaudeAccount a;
    a.id = Str(o, L"id");
    a.label = Str(o, L"label");
    a.notes = Str(o, L"notes");
    a.oauth = Obj(o, L"oauth");
    a.account = Obj(o, L"oauthAccount");
    if (!a.label.empty() && MailKey(a.label) == MailKey(claude::AccountEmail(a.account)) && !MailKey(a.label).empty())
        a.label = LocalPart(a.label);
    a.addedAt = Int(o, L"addedAt");
    a.life = ReadLife(o);
    a.expiresOverride = Int(o, L"expiresOverride");
    return a;
}

CodexAccount CodexAccountFrom(const JsonObject& o)
{
    CodexAccount a;
    a.id = Str(o, L"id");
    a.label = Str(o, L"label");
    a.notes = Str(o, L"notes");
    a.key = Str(o, L"key");
    a.auth = Obj(o, L"auth");
    if (!MailKey(a.label).empty()) {
        if (const auto identity = codex::IdentityOf(a.auth); identity && MailKey(a.label) == MailKey(identity.value->email))
            a.label = LocalPart(a.label);
    }
    a.addedAt = Int(o, L"addedAt");
    a.life = ReadLife(o);
    a.savedAt = Int(o, L"savedAt");
    return a;
}

AntigravityAccount AntigravityAccountFrom(const JsonObject& o)
{
    AntigravityAccount a;
    a.id = Str(o, L"id");
    a.label = Str(o, L"label");
    a.notes = Str(o, L"notes");
    a.key = Str(o, L"key");
    a.auth = Obj(o, L"auth");
    a.addedAt = Int(o, L"addedAt");
    a.life = ReadLife(o);
    a.savedAt = Int(o, L"savedAt");
    return a;
}

JsonObject ClaudeAccountJson(const ClaudeAccount& a)
{
    JsonObject o;
    SetStr(o, L"id", a.id);
    SetStr(o, L"label", a.label);
    SetStr(o, L"notes", a.notes);
    SetOptional(o, L"oauth", a.oauth);
    SetOptional(o, L"oauthAccount", a.account);
    SetNum(o, L"addedAt", double(a.addedAt));
    WriteLife(o, a.life);
    SetNum(o, L"expiresOverride", double(a.expiresOverride));
    return o;
}

JsonObject CodexAccountJson(const CodexAccount& a)
{
    JsonObject o;
    SetStr(o, L"id", a.id);
    SetStr(o, L"label", a.label);
    SetStr(o, L"notes", a.notes);
    SetStr(o, L"key", a.key);
    SetOptional(o, L"auth", a.auth);
    SetNum(o, L"addedAt", double(a.addedAt));
    WriteLife(o, a.life);
    SetNum(o, L"savedAt", double(a.savedAt));
    return o;
}

JsonObject AntigravityAccountJson(const AntigravityAccount& a)
{
    JsonObject o;
    SetStr(o, L"id", a.id);
    SetStr(o, L"label", a.label);
    SetStr(o, L"notes", a.notes);
    SetStr(o, L"key", a.key);
    SetOptional(o, L"auth", a.auth);
    SetNum(o, L"addedAt", double(a.addedAt));
    WriteLife(o, a.life);
    SetNum(o, L"savedAt", double(a.savedAt));
    return o;
}

AccountOptions OptionsFrom(const JsonObject& o)
{
    AccountOptions next;
    const std::wstring mode = Str(o, L"mode");
    next.mode = mode == L"auto" ? SwitchMode::Auto : mode == L"manual" ? SwitchMode::Manual : SwitchMode::Semi;
    next.fiveHour = Num(o, L"fiveHour").value_or(next.fiveHour);
    next.sevenDay = Num(o, L"sevenDay").value_or(next.sevenDay);
    next.pollSecs = int(Num(o, L"pollSecs").value_or(next.pollSecs));
    if (auto v = Str(o, L"claudeProxy"); !v.empty())
        next.claudeProxy = v;
    next.claudeProxyUrl = Str(o, L"claudeProxyUrl");
    if (auto v = Str(o, L"codexProxy"); !v.empty())
        next.codexProxy = v;
    next.codexProxyUrl = Str(o, L"codexProxyUrl");
    if (auto v = Str(o, L"antigravityProxy"); !v.empty())
        next.antigravityProxy = v;
    next.antigravityProxyUrl = Str(o, L"antigravityProxyUrl");
    return next;
}

JsonObject OptionsJson(const AccountOptions& options)
{
    JsonObject o;
    SetStr(o, L"mode", ModeName(options.mode));
    SetNum(o, L"fiveHour", options.fiveHour);
    SetNum(o, L"sevenDay", options.sevenDay);
    SetNum(o, L"pollSecs", options.pollSecs);
    SetStr(o, L"claudeProxy", options.claudeProxy);
    SetStr(o, L"claudeProxyUrl", options.claudeProxyUrl);
    SetStr(o, L"codexProxy", options.codexProxy);
    SetStr(o, L"codexProxyUrl", options.codexProxyUrl);
    SetStr(o, L"antigravityProxy", options.antigravityProxy);
    SetStr(o, L"antigravityProxyUrl", options.antigravityProxyUrl);
    return o;
}

const wchar_t* ModeName(SwitchMode m) { return m == SwitchMode::Auto ? L"auto" : m == SwitchMode::Manual ? L"manual" : L"semi"; }

std::wstring ValidateOptions(const AccountOptions& o)
{
    if (!(o.fiveHour >= 1 && o.fiveHour <= 100) || !(o.sevenDay >= 1 && o.sevenDay <= 100))
        return L"Thresholds must be between 1 and 100.";
    if (o.pollSecs < 60 || o.pollSecs > 3600)
        return L"The check interval must be between 60 and 3600 seconds.";
    if (o.claudeProxy != L"cli" && o.claudeProxy != L"custom" && o.claudeProxy != L"none")
        return L"Unknown proxy mode.";
    for (const auto* mode : {&o.codexProxy, &o.antigravityProxy})
        if (*mode != L"system" && *mode != L"custom" && *mode != L"none")
            return L"Unknown proxy mode.";
    return {};
}

bool AccountStore::ReadLegacy(const fs::path& legacy, std::wstring& error)
{
    bool exists = false;
    const JsonObject root = ReadJsonFile(legacy, exists, error);
    if (!exists || !root || Int(root, L"version") != 1 || !Array(root, L"claude") || !Array(root, L"codex") || !Obj(root, L"options") ||
        (root.HasKey(L"vault") && !Array(root, L"vault")) || (root.HasKey(L"history") && !Array(root, L"history"))) {
        error = L"invalid legacy account book";
        return false;
    }
    claude.clear();
    codex.clear();
    antigravity.clear();
    history.clear();
    mailboxes = ReadMailboxes(root);
    if (const JsonArray list = Array(root, L"claude"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (ClaudeAccount a = ClaudeAccountFrom(v.GetObject()); !a.id.empty() && a.oauth)
                    claude.push_back(std::move(a));
    if (const JsonArray list = Array(root, L"codex"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (CodexAccount a = CodexAccountFrom(v.GetObject()); !a.id.empty() && a.auth)
                    codex.push_back(std::move(a));
    if (const JsonObject o = Obj(root, L"options")) {
        options = OptionsFrom(o);
        if (!ValidateOptions(options).empty()) {
            error = L"invalid legacy options";
            return false;
        }
    }
    vault.clear();
    if (const JsonArray list = Array(root, L"vault"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object)
                if (VaultEntry e = VaultEntryFrom(v.GetObject()); !e.id.empty() && ValidateVaultEntry(e).empty())
                    vault.push_back(std::move(e));
    if (const JsonArray list = Array(root, L"history"))
        for (const auto& v : list)
            if (v.ValueType() == json::JsonValueType::Object && history.size() < kHistoryMax) {
                const JsonObject h = v.GetObject();
                history.push_back({Int(h, L"at"), Str(h, L"service"), Str(h, L"from"), Str(h, L"to"), Str(h, L"trigger")});
            }
    const auto count = [&](const wchar_t* key) {
        const auto arr = Array(root, key);
        return arr ? arr.Size() : 0u;
    };
    if (claude.size() != count(L"claude") || codex.size() != count(L"codex") || vault.size() != count(L"vault") || history.size() != count(L"history")) {
        error = L"incomplete legacy account book";
        return false;
    }
    return true;
}

ClaudeAccount* AccountStore::FindClaude(std::wstring_view id)
{
    for (auto& a : claude)
        if (a.id == id)
            return &a;
    return nullptr;
}

ClaudeAccount* AccountStore::FindClaudeByUuid(std::wstring_view uuid)
{
    if (uuid.empty())
        return nullptr;
    for (auto& a : claude)
        if (claude::AccountUuid(a.account) == uuid)
            return &a;
    return nullptr;
}

CodexAccount* AccountStore::FindCodex(std::wstring_view id)
{
    for (auto& a : codex)
        if (a.id == id)
            return &a;
    return nullptr;
}

CodexAccount* AccountStore::FindCodexByKey(std::wstring_view key)
{
    for (auto& a : codex)
        if (a.key == key)
            return &a;
    return nullptr;
}

AntigravityAccount* AccountStore::FindAntigravity(std::wstring_view id)
{
    for (auto& a : antigravity)
        if (a.id == id)
            return &a;
    return nullptr;
}

AntigravityAccount* AccountStore::FindAntigravityByKey(std::wstring_view key)
{
    for (auto& a : antigravity)
        if (a.key == key)
            return &a;
    return nullptr;
}

std::wstring AccountStore::UpsertClaude(const JsonObject& oauth, const JsonObject& account, Fail& fail, int64_t now)
{
    if (!oauth || claude::AccessToken(oauth).empty() || claude::RefreshToken(oauth).empty()) {
        fail = Failure(FailKind::Invalid, L"The sign-in has no access or refresh token.");
        return {};
    }
    const std::wstring uuid = claude::AccountUuid(account), rt = claude::RefreshToken(oauth);
    for (ClaudeAccount& a : claude) {
        const std::wstring mine = claude::AccountUuid(a.account);
        const bool same = !mine.empty() && !uuid.empty() ? mine == uuid : claude::RefreshToken(a.oauth) == rt;
        if (same) {
            a.oauth = Clone(oauth);
            if (account)
                a.account = Clone(account);
            return a.id;
        }
    }
    ClaudeAccount a;
    a.id = NewId();
    a.label = LocalPart(claude::AccountEmail(account));
    if (a.label.empty())
        a.label = L"Claude " + std::to_wstring(claude.size() + 1);
    a.oauth = Clone(oauth);
    a.account = account ? Clone(account) : JsonObject(nullptr);
    a.addedAt = now;
    claude.push_back(a);
    return a.id;
}

bool AccountStore::SharesRefreshToken(std::wstring_view id) const
{
    std::wstring rt;
    for (const auto& a : claude)
        if (a.id == id)
            rt = claude::RefreshToken(a.oauth);
    if (rt.empty())
        return false;
    for (const auto& a : claude)
        if (a.id != id && claude::RefreshToken(a.oauth) == rt)
            return true;
    return false;
}

std::wstring AccountStore::UpsertCodex(const JsonObject& auth, int64_t now, Fail& fail, bool& changed)
{
    changed = false;
    const auto ident = codex::IdentityOf(auth);
    if (!ident) {
        fail = ident.fail;
        return {};
    }
    if (CodexAccount* a = FindCodexByKey(ident.value->key)) {
        if (a->auth.Stringify() != auth.Stringify()) {
            a->auth = Clone(auth);
            a->savedAt = now;
            changed = true;
        }
        return a->id;
    }
    CodexAccount a;
    a.id = NewId();
    a.key = ident.value->key;
    a.label = LocalPart(ident.value->email);
    if (a.label.empty())
        a.label = L"Codex " + std::to_wstring(codex.size() + 1);
    a.auth = Clone(auth);
    a.addedAt = a.savedAt = now;
    codex.push_back(a);
    changed = true;
    return a.id;
}

std::wstring AccountStore::UpsertAntigravity(const JsonObject& auth, int64_t now, Fail& fail, bool& changed)
{
    changed = false;
    const auto ident = antigravity::IdentityOf(auth);
    if (!ident) {
        fail = ident.fail;
        return {};
    }
    if (antigravity::RefreshToken(auth).empty()) {
        fail = Failure(FailKind::Invalid, L"The sign-in has no access or refresh token.");
        return {};
    }
    if (AntigravityAccount* a = FindAntigravityByKey(ident.value->key)) {
        if (a->auth.Stringify() != auth.Stringify()) {
            a->auth = Clone(auth);
            a->savedAt = now;
            changed = true;
        }
        return a->id;
    }
    AntigravityAccount a;
    a.id = NewId();
    a.key = ident.value->key;
    a.label = LocalPart(ident.value->email);
    a.auth = Clone(auth);
    a.addedAt = a.savedAt = now;
    antigravity.push_back(a);
    changed = true;
    return a.id;
}

void AccountStore::PushHistory(SwitchRecord record)
{
    history.push_front(std::move(record));
    while (history.size() > kHistoryMax)
        history.pop_back();
}

} // namespace vitro::accounts
