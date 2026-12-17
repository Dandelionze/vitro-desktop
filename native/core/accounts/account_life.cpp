// Local bookkeeping only. An unavailable mailbox does not imply a platform ban.
#include "accounts/account_store.h"
#include "accounts/antigravity_auth.h"
#include "accounts/claude_api.h"
#include "accounts/codex_auth.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace vitro::accounts {
namespace {
constexpr double kMaxDate = 253402214400000.0;
int64_t Timestamp(const JsonObject& o, std::wstring_view key)
{
    const double value = Num(o, key).value_or(-1);
    return value >= 0 && value <= kMaxDate && std::floor(value) == value ? int64_t(value) : -1;
}

AccountAccess Resolve(const Mailboxes& boxes, const AccountLife& life, const std::wstring& key, int64_t expiry, bool relogin, int64_t now)
{
    const auto it = boxes.find(key);
    const int64_t ban = it == boxes.end() ? 0 : it->second.bannedAt;
    const int64_t until = life.loginUntil ? life.loginUntil : expiry;
    const bool needsMail = ban && !life.independent;
    const bool expired = relogin || (until > 0 && until <= now);
    Access state = needsMail ? Access::AtRisk : Access::Available;
    if (expired)
        state = needsMail ? Access::Blocked : Access::Expired;
    if (life.bannedAt)
        state = Access::Banned;
    return {key, ban, until, state};
}
} // namespace

std::wstring MailKey(std::wstring_view address)
{
    while (!address.empty() && iswspace(address.front()))
        address.remove_prefix(1);
    while (!address.empty() && iswspace(address.back()))
        address.remove_suffix(1);
    const size_t at = address.find(L'@');
    if (address.size() > 320 || at == 0 || at == address.npos || at + 1 == address.size() || address.rfind(L'@') != at)
        return {};
    std::wstring key(address);
    for (wchar_t& ch : key) {
        if (iswspace(ch) || iswcntrl(ch))
            return {};
        ch = wchar_t(towlower(ch));
    }
    return key;
}

std::wstring MailboxFor(const ClaudeAccount& a) { return a.life.mailbox.empty() ? MailKey(claude::AccountEmail(a.account)) : a.life.mailbox; }

std::wstring MailboxFor(const CodexAccount& a)
{
    if (!a.life.mailbox.empty())
        return a.life.mailbox;
    const auto identity = codex::IdentityOf(a.auth);
    return identity ? MailKey(identity.value->email) : std::wstring();
}

std::wstring MailboxFor(const AntigravityAccount& a)
{
    if (!a.life.mailbox.empty())
        return a.life.mailbox;
    const auto identity = antigravity::IdentityOf(a.auth);
    return identity ? identity.value->key : std::wstring();
}

Mailboxes ReadMailboxes(const JsonObject& root)
{
    Mailboxes boxes;
    const auto list = root.TryLookup(L"mailboxes");
    if (list && list.ValueType() == winrt::Windows::Data::Json::JsonValueType::Array)
        for (const auto& v : list.GetArray()) {
            if (v.ValueType() != winrt::Windows::Data::Json::JsonValueType::Object)
                continue;
            const auto item = v.GetObject();
            const auto key = MailKey(Str(item, L"address"));
            const int64_t ban = Timestamp(item, L"bannedAt"), edit = Timestamp(item, L"editedAt");
            if (!key.empty() && ban >= 0 && edit > 0 && ban <= edit)
                boxes[key] = {ban, edit};
        }
    return boxes;
}

JsonArray WriteMailboxes(const Mailboxes& mailboxes)
{
    JsonArray list;
    for (const auto& [key, box] : mailboxes) {
        JsonObject o;
        SetStr(o, L"address", key);
        SetNum(o, L"bannedAt", double(box.bannedAt));
        SetNum(o, L"editedAt", double(box.editedAt));
        list.Append(o);
    }
    return list;
}

AccountAccess AccountStore::AccessFor(const ClaudeAccount& a, bool relogin, int64_t now) const
{
    return Resolve(mailboxes, a.life, MailboxFor(a), claude::RefreshExpiresAt(a.oauth), relogin, now);
}

AccountAccess AccountStore::AccessFor(const CodexAccount& a, bool relogin, int64_t now) const
{
    // The short-lived access token and the subscription end are not the sign-in lifetime.
    return Resolve(mailboxes, a.life, MailboxFor(a), 0, relogin, now);
}

AccountAccess AccountStore::AccessFor(const AntigravityAccount& a, bool relogin, int64_t now) const
{
    return Resolve(mailboxes, a.life, MailboxFor(a), 0, relogin, now);
}

void WriteAccess(JsonObject& o, const AccountLife& life, const AccountAccess& access)
{
    SetStr(o, L"mailbox", access.mailbox);
    SetStr(o, L"mailOverride", life.mailbox);
    SetNum(o, L"mailBannedAt", double(access.mailBannedAt));
    SetNum(o, L"bannedAt", double(life.bannedAt));
    SetNum(o, L"loginUntil", double(life.loginUntil));
    SetNum(o, L"loginExpiresAt", double(access.loginExpiresAt));
    SetStr(o, L"verification", life.independent ? L"independent" : L"mail");
    const wchar_t* state = L"available";
    switch (access.state) {
    case Access::Available: break;
    case Access::AtRisk: state = L"risk"; break;
    case Access::Expired: state = L"expired"; break;
    case Access::Blocked: state = L"blocked"; break;
    case Access::Banned: state = L"banned"; break;
    }
    SetStr(o, L"access", state);
}

Fail AccountStore::EditLife(const JsonObject& request, int64_t now)
{
    const auto id = Str(request, L"id"), service = Str(request, L"service"), action = Str(request, L"action");
    ClaudeAccount* c = service == L"claude" ? FindClaude(id) : nullptr;
    CodexAccount* x = service == L"codex" ? FindCodex(id) : nullptr;
    AntigravityAccount* g = service == L"antigravity" ? FindAntigravity(id) : nullptr;
    if (!c && !x && !g)
        return Failure(FailKind::Invalid, L"No such account.");
    auto& life = c ? c->life : x ? x->life : g->life;
    const auto added = c ? c->addedAt : x ? x->addedAt : g->addedAt;
    if (action == L"access") {
        const auto raw = Str(request, L"mailbox"), key = MailKey(raw), method = Str(request, L"verification");
        const int64_t until = Timestamp(request, L"loginUntil");
        if ((!raw.empty() && key.empty()) || (method != L"independent" && method != L"mail") || until < 0 || (until && until < added))
            return Failure(FailKind::Invalid, L"Check the linked email and sign-in date.");
        life.mailbox = key;
        life.independent = method == L"independent";
        life.loginUntil = until;
        life.editedAt = now;
        return {};
    }
    const int64_t ban = Timestamp(request, L"bannedAt");
    if (ban < 0 || ban > now || (action == L"platform" && ban && ban < added))
        return Failure(FailKind::Invalid, L"Check the ban date.");
    if (action == L"platform") {
        life.bannedAt = ban;
        life.editedAt = now;
        return {};
    }
    const auto key = c ? MailboxFor(*c) : x ? MailboxFor(*x) : MailboxFor(*g);
    if (action != L"mail" || key.empty() || key != MailKey(Str(request, L"mailbox")))
        return Failure(FailKind::Invalid, L"Check the linked email and sign-in date.");
    mailboxes[key] = {ban, now};
    return {};
}
} // namespace vitro::accounts
