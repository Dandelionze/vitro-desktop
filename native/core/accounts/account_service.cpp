// AccountService: its thread, polling, the card's view and the state the account book reads. The Claude,
// Codex and Antigravity halves are in account_service_claude.cpp, _codex.cpp and _antigravity.cpp.
#include "accounts/account_service.h"

#include "accounts/antigravity_auth.h"
#include "accounts/codex_auth.h"
#include "host_messages.h"
#include "localization.h"
#include "log.h"
#include "notice.h"
#include "posted.h"

#include <cmath>

namespace vitro::accounts {
namespace fs = std::filesystem;

namespace {
constexpr int64_t kManualCooldownMs = 30000;
constexpr int64_t kIdleMs = 10 * 60 * 1000;

std::wstring Env(const wchar_t* name)
{
    wchar_t buffer[4096];
    const DWORD n = GetEnvironmentVariableW(name, buffer, DWORD(std::size(buffer)));
    return n && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
}

// HTTPS_PROXY & co. from the CLI's settings.json env, else from this process's environment.
HttpProxy FromEnv(const fs::path& cliConfig)
{
    std::wstring url, bypass;
    std::string bytes;
    bool exists = false;
    if (ReadFileBytes(cliConfig / L"settings.json", bytes, exists) && exists) {
        const JsonObject env = Obj(ParseObject(bytes), L"env");
        for (const wchar_t* k : {L"HTTPS_PROXY", L"https_proxy", L"HTTP_PROXY", L"http_proxy"})
            if (url.empty())
                url = Str(env, k);
        for (const wchar_t* k : {L"NO_PROXY", L"no_proxy"})
            if (bypass.empty())
                bypass = Str(env, k);
    }
    for (const wchar_t* k : {L"HTTPS_PROXY", L"https_proxy", L"HTTP_PROXY", L"http_proxy"})
        if (url.empty())
            url = Env(k);
    HttpProxy proxy;
    std::wstring error;
    if (!url.empty() && !ParseProxyUrl(url, proxy, error))
        Log(L"accounts: CLI proxy ignored (%ls)", error.c_str());
    proxy.bypass = BypassList(bypass);
    return proxy;
}

HttpProxy Custom(const std::wstring& url)
{
    HttpProxy proxy;
    std::wstring error;
    if (!ParseProxyUrl(url, proxy, error))
        Log(L"accounts: custom proxy ignored (%ls)", error.c_str());
    return proxy;
}

JsonObject QuotaJson(const std::optional<Quota>& q)
{
    JsonObject o;
    auto window = [&](const wchar_t* key, const std::optional<QuotaWindow>& w) {
        if (!w)
            return;
        JsonObject e;
        SetNum(e, L"used", w->used);
        SetNum(e, L"resetsAt", double(w->resetsAt));
        o.SetNamedValue(key, e);
    };
    if (q) {
        window(L"fiveHour", q->fiveHour);
        window(L"sevenDay", q->sevenDay);
    }
    return o;
}

void StatusJson(JsonObject& o, const std::optional<Quota>& quota, const std::wstring& error, bool relogin, int64_t checkedAt)
{
    o.SetNamedValue(L"quota", QuotaJson(quota));
    SetStr(o, L"error", error);
    o.SetNamedValue(L"relogin", JsonValue::CreateBooleanValue(relogin));
    SetNum(o, L"checkedAt", double(checkedAt));
}

int FiveHourLeft(const std::optional<Quota>& q, int64_t now)
{
    if (!q || !q->fiveHour)
        return -1;
    return int(std::lround(100 - EffectiveUsed(q->fiveHour, now)));
}

// The vault items linked to an account: their ids and titles, for its card.
using LinkIndex = std::map<std::pair<std::wstring, std::wstring>, JsonArray>;
LinkIndex LinkedItems(const AccountStore& store)
{
    LinkIndex links;
    for (const VaultEntry& e : store.vault) {
        if (e.links.empty())
            continue;
        JsonObject x;
        SetStr(x, L"id", e.id);
        SetStr(x, L"title", e.title);
        x.SetNamedValue(L"hasPassword", JsonValue::CreateBooleanValue(!e.password.empty()));
        x.SetNamedValue(L"hasTotp", JsonValue::CreateBooleanValue(!e.totp.empty()));
        for (const auto& link : e.links)
            links[{link.service, link.id}].Append(x);
    }
    return links;
}

const wchar_t* ReasonName(Exhaustion r) { return r == Exhaustion::SevenDay ? L"sevenDay" : r == Exhaustion::FiveHour ? L"fiveHour" : L""; }
} // namespace

std::shared_ptr<AccountService> AccountService::Start(fs::path file, HWND host)
{
    auto service = std::make_shared<AccountService>(std::move(file), host);
    service->thread_ = std::thread([self = service] { self->Run(); });
    return service;
}

AccountService::AccountService(fs::path file, HWND host) : file_(std::move(file)), host_(host), cli_(claude::CliPaths::Resolve())
{
    store_.file = file_;
    std::wstring error;
    if (!store_.Load(error)) {
        storeReadable_ = false;
        lastError_ = L"The account book could not be read; it is left as it is.";
        Log(L"accounts: %ls", error.c_str());
    }
}

AccountService::~AccountService()
{
    if (thread_.joinable()) {
        if (thread_.get_id() == std::this_thread::get_id())
            thread_.detach();
        else
            thread_.join();
    }
}

void AccountService::Stop()
{
    {
        std::lock_guard g(queueLock_);
        quit_ = true;
    }
    wake_.notify_all();
    // A request in flight can take its full timeout; the thread keeps the service alive till it ends.
    if (thread_.joinable())
        thread_.detach();
}

void AccountService::Run()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    int64_t next = 0;
    for (;;) {
        std::deque<std::function<void(AccountService&)>> jobs;
        bool poll = false;
        {
            std::unique_lock g(queueLock_);
            int pollSecs;
            {
                std::lock_guard s(lock_);
                pollSecs = store_.options.pollSecs;
            }
            const int64_t wait = std::max<int64_t>(0, next - NowMs());
            wake_.wait_for(g, std::chrono::milliseconds(wait), [&] { return quit_ || pollRequested_ || !jobs_.empty(); });
            if (quit_)
                break;
            jobs.swap(jobs_);
            poll = pollRequested_ || NowMs() >= next;
            pollRequested_ = false;
            if (poll)
                next = NowMs() + int64_t(pollSecs) * 1000;
        }
        for (auto& job : jobs) {
            try {
                job(*this);
            } catch (const winrt::hresult_error& e) {
                Log(L"accounts: job failed (%08x)", unsigned(e.code().value));
            }
        }
        if (poll) {
            try {
                Poll();
            } catch (const winrt::hresult_error& e) {
                Log(L"accounts: poll failed (%08x)", unsigned(e.code().value));
            }
        }
    }
    winrt::uninit_apartment();
}

void AccountService::Refresh(bool manual)
{
    {
        std::lock_guard s(lock_);
        if (manual) {
            if (checking_ || NowMs() < refreshAfter_)
                return;
            refreshAfter_ = NowMs() + kManualCooldownMs;
        }
    }
    {
        std::lock_guard g(queueLock_);
        pollRequested_ = true;
    }
    wake_.notify_all();
}

void AccountService::Post(std::function<void(AccountService&)> job)
{
    {
        std::lock_guard g(queueLock_);
        jobs_.push_back(std::move(job));
    }
    wake_.notify_all();
}

void AccountService::SwitchLater(std::wstring service, std::wstring id)
{
    Post([service = std::move(service), id = std::move(id)](AccountService& self) {
        const Fail f = service == L"codex" ? self.CodexSwitch(id) : service == L"antigravity" ? self.AntigravitySwitch(id) : self.ClaudeSwitch(id);
        if (f.kind != FailKind::None)
            self.Notify(Tr(L"Could not switch accounts"), Tr(f.message.c_str()));
    });
}

void AccountService::ApplySuggestionLater()
{
    Post([](AccountService& self) {
        if (const Fail f = self.ApplySuggestion(); f.kind != FailKind::None)
            self.Notify(Tr(L"Could not switch accounts"), Tr(f.message.c_str()));
    });
}

void AccountService::Changed() { ++version_; }

void AccountService::Notify(const std::wstring& title, const std::wstring& body)
{
    auto n = std::make_unique<Notice>();
    n->source = L"vitro";
    n->app = Tr(L"AI Account Book");
    n->title = title;
    n->body = body;
    PostOwned(host_, WM_NOTICE, 0, std::move(n));
}

bool AccountService::SaveStore()
{
    if (!storeReadable_)
        return false;
    std::wstring error;
    if (store_.Save(error))
        return true;
    Log(L"accounts: %ls", error.c_str());
    lastError_ = L"Could not save the account book.";
    return false;
}

Fail AccountService::SaveEdit(AccountStore&& next)
{
    if (!storeReadable_)
        return Failure(FailKind::Invalid, L"The account book could not be read; it is left as it is.");
    std::wstring error;
    if (!next.Save(error)) {
        Log(L"accounts: %ls", error.c_str());
        return Failure(FailKind::Invalid, L"Could not save the account book.");
    }
    store_ = std::move(next);
    return {};
}

HttpProxy AccountService::ClaudeProxy()
{
    AccountOptions o;
    {
        std::lock_guard s(lock_);
        o = store_.options;
    }
    if (o.claudeProxy == L"none")
        return {};
    if (o.claudeProxy == L"custom")
        return Custom(o.claudeProxyUrl);
    return FromEnv(cli_.configDir);
}

HttpProxy AccountService::CodexProxy()
{
    AccountOptions o;
    {
        std::lock_guard s(lock_);
        o = store_.options;
    }
    if (o.codexProxy == L"none")
        return {};
    if (o.codexProxy == L"custom")
        return Custom(o.codexProxyUrl);
    HttpProxy system;
    system.mode = HttpProxy::Mode::System;
    return system;
}

HttpProxy AccountService::AntigravityProxy()
{
    AccountOptions o;
    {
        std::lock_guard s(lock_);
        o = store_.options;
    }
    if (o.antigravityProxy == L"none")
        return {};
    if (o.antigravityProxy == L"custom")
        return Custom(o.antigravityProxyUrl);
    HttpProxy system;
    system.mode = HttpProxy::Mode::System;
    return system;
}

void AccountService::Viewed()
{
    const int64_t now = NowMs();
    if (now - lastViewed_.exchange(now) > kIdleMs)
        Refresh(false); // nobody looked for a while, so nothing was checked
}

void AccountService::Poll()
{
    std::lock_guard op(op_);
    {
        std::lock_guard s(lock_);
        if (store_.claude.empty() && store_.codex.empty() && store_.antigravity.empty() && NowMs() - lastViewed_ > kIdleMs)
            return;
        checking_ = true;
    }
    Changed();
    PollClaude();
    SyncCodex();
    PollCodex();
    SyncAntigravity();
    PollAntigravity();
    {
        std::lock_guard s(lock_);
        checking_ = false;
        lastPoll_ = NowMs();
    }
    Changed();
}

AccountAccess AccountService::AccessOf(const ClaudeAccount& a, int64_t now) const
{
    const auto st = claudeStatus_.find(a.id);
    return store_.AccessFor(a, st != claudeStatus_.end() && st->second.relogin, now);
}

AccountAccess AccountService::AccessOf(const CodexAccount& a, int64_t now) const
{
    const auto st = codexStatus_.find(a.id);
    return store_.AccessFor(a, st != codexStatus_.end() && st->second.relogin && st->second.checkedAt >= a.savedAt, now);
}

AccountAccess AccountService::AccessOf(const AntigravityAccount& a, int64_t now) const
{
    const auto st = antigravityStatus_.find(a.id);
    return store_.AccessFor(a, st != antigravityStatus_.end() && st->second.relogin && st->second.checkedAt >= a.savedAt, now);
}

bool AccountService::SuggestionValid(int64_t now)
{
    if (!pending_ || pending_->from != activeId_)
        return false;
    const auto* target = store_.FindClaude(pending_->to);
    const auto* source = store_.FindClaude(pending_->from);
    return source && target && AccessOf(*source, now).CanSwitch() && AccessOf(*target, now).CanSwitch();
}

Fail AccountService::EditLife(const JsonObject& request)
{
    {
        std::lock_guard op(op_);
        std::lock_guard s(lock_);
        if (!storeReadable_)
            return Failure(FailKind::Invalid, L"The account book could not be read; it is left as it is.");
        AccountStore next = store_;
        if (auto fail = next.EditLife(request, NowMs()); fail.kind != FailKind::None)
            return fail;
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
        pending_.reset();
        notified_.reset();
    }
    Changed();
    Refresh(false);
    return {};
}

CardView AccountService::View()
{
    Viewed();
    std::lock_guard s(lock_);
    const int64_t now = NowMs();
    CardView v;
    v.checking = checking_;
    v.refreshAfter = refreshAfter_;
    auto fill = [&](CardService& out, const Status& st) {
        out.quota = st.quota;
        out.checkedAt = st.checkedAt;
        if (!st.quota)
            out.status = st.error.empty() ? std::wstring(L"Checking…") : std::wstring(L"Usage unavailable");
        else if (!st.error.empty() || now - st.checkedAt > 15 * 60 * 1000)
            out.status = L"Last known";
    };
    v.claude.signedIn = cliSignedIn_;
    for (const ClaudeAccount& a : store_.claude) {
        const auto it = claudeStatus_.find(a.id);
        const bool current = a.id == activeId_;
        const auto access = AccessOf(a, now);
        if (access.CanSwitch())
            v.claude.accounts.push_back({a.id, a.label, FiveHourLeft(it == claudeStatus_.end() ? std::nullopt : it->second.quota, now), current});
        if (current) {
            v.claude.managed = true;
            v.claude.label = a.label;
            if (!access.CanSwitch())
                v.claude.status = access.state == Access::Banned ? L"Platform banned" : L"Sign-in expired";
            else
                fill(v.claude, it == claudeStatus_.end() ? Status{} : it->second);
        }
    }
    if (!v.claude.managed) {
        v.claude.label = cliEmail_.substr(0, cliEmail_.find(L'@'));
        if (cliSignedIn_)
            fill(v.claude, claudeLive_);
        else
            v.claude.status = L"Not signed in";
    }
    v.codex.signedIn = codexSignedIn_;
    for (const CodexAccount& a : store_.codex) {
        const auto it = codexStatus_.find(a.id);
        const bool current = !codexKey_.empty() && a.key == codexKey_;
        const auto access = AccessOf(a, now);
        if (access.CanSwitch())
            v.codex.accounts.push_back({a.id, a.label, FiveHourLeft(it == codexStatus_.end() ? std::nullopt : it->second.quota, now), current});
        if (current) {
            v.codex.managed = true;
            v.codex.label = a.label;
            if (!access.CanSwitch())
                v.codex.status = access.state == Access::Banned ? L"Platform banned" : L"Sign-in expired";
            else
                fill(v.codex, it == codexStatus_.end() ? Status{} : it->second);
        }
    }
    if (!v.codex.managed) {
        v.codex.label = codexEmail_.substr(0, codexEmail_.find(L'@'));
        if (codexSignedIn_)
            fill(v.codex, codexLive_);
        else
            v.codex.status = L"Not signed in";
    }
    v.antigravity.signedIn = antigravitySignedIn_;
    for (const AntigravityAccount& a : store_.antigravity) {
        const auto it = antigravityStatus_.find(a.id);
        const bool current = !antigravityKey_.empty() && a.key == antigravityKey_;
        const auto access = AccessOf(a, now);
        if (access.CanSwitch())
            v.antigravity.accounts.push_back({a.id, a.label, FiveHourLeft(it == antigravityStatus_.end() ? std::nullopt : it->second.quota, now), current});
        if (current) {
            v.antigravity.managed = true;
            v.antigravity.label = a.label;
            if (!access.CanSwitch())
                v.antigravity.status = access.state == Access::Banned ? L"Platform banned" : L"Sign-in expired";
            else
                fill(v.antigravity, it == antigravityStatus_.end() ? Status{} : it->second);
        }
    }
    if (!v.antigravity.managed) {
        v.antigravity.label = antigravityEmail_.substr(0, antigravityEmail_.find(L'@'));
        if (antigravitySignedIn_)
            fill(v.antigravity, antigravityLive_);
        else
            v.antigravity.status = L"Not signed in";
    }
    if (SuggestionValid(now)) {
        v.suggestTo = pending_->to;
        v.suggestReason = pending_->reason;
        for (const ClaudeAccount& a : store_.claude)
            if (a.id == pending_->to)
                v.suggestLabel = a.label;
    }
    return v;
}

JsonObject AccountService::State()
{
    Viewed();
    std::lock_guard s(lock_);
    JsonObject root;
    const int64_t now = NowMs();
    auto links = LinkedItems(store_);
    SetStr(root, L"op", L"state");
    JsonObject c;
    JsonArray list;
    for (const ClaudeAccount& a : store_.claude) {
        JsonObject o;
        SetStr(o, L"id", a.id);
        SetStr(o, L"label", a.label);
        SetStr(o, L"notes", a.notes);
        SetStr(o, L"email", claude::AccountEmail(a.account));
        SetStr(o, L"plan", Str(a.oauth, L"subscriptionType"));
        SetStr(o, L"subscriptionCreatedAt", Str(a.account, L"subscriptionCreatedAt"));
        SetNum(o, L"expiresOverride", double(a.expiresOverride));
        SetNum(o, L"addedAt", double(a.addedAt));
        o.SetNamedValue(L"current", JsonValue::CreateBooleanValue(a.id == activeId_));
        const auto it = claudeStatus_.find(a.id);
        const Status st = it == claudeStatus_.end() ? Status{} : it->second;
        StatusJson(o, st.quota, st.error, st.relogin, st.checkedAt);
        WriteAccess(o, a.life, AccessOf(a, now));
        o.SetNamedValue(L"vault", links[{L"claude", a.id}]);
        list.Append(o);
    }
    c.SetNamedValue(L"accounts", list);
    SetStr(c, L"activeId", activeId_);
    c.SetNamedValue(L"signedIn", JsonValue::CreateBooleanValue(cliSignedIn_));
    SetStr(c, L"liveEmail", activeId_.empty() ? cliEmail_ : L"");
    JsonObject live;
    StatusJson(live, claudeLive_.quota, claudeLive_.error, false, claudeLive_.checkedAt);
    c.SetNamedValue(L"live", live);
    if (login_)
        SetStr(c, L"loginUrl", login_->url);
    SetStr(c, L"configDir", cli_.configDir.wstring());
    root.SetNamedValue(L"claude", c);

    JsonObject x;
    JsonArray xs;
    std::wstring currentId;
    for (const CodexAccount& a : store_.codex) {
        JsonObject o;
        const auto ident = codex::IdentityOf(a.auth);
        SetStr(o, L"id", a.id);
        SetStr(o, L"label", a.label);
        SetStr(o, L"notes", a.notes);
        SetStr(o, L"email", ident ? ident.value->email : L"");
        SetStr(o, L"plan", ident ? ident.value->plan : L"");
        SetNum(o, L"subscriptionUntil", ident ? double(ident.value->subscriptionUntil) : 0);
        SetNum(o, L"addedAt", double(a.addedAt));
        SetNum(o, L"savedAt", double(a.savedAt));
        const bool current = !codexKey_.empty() && a.key == codexKey_;
        if (current)
            currentId = a.id;
        o.SetNamedValue(L"current", JsonValue::CreateBooleanValue(current));
        const auto it = codexStatus_.find(a.id);
        const Status st = it == codexStatus_.end() ? Status{} : it->second;
        StatusJson(o, st.quota, st.error, st.relogin, st.checkedAt);
        WriteAccess(o, a.life, AccessOf(a, now));
        o.SetNamedValue(L"vault", links[{L"codex", a.id}]);
        xs.Append(o);
    }
    x.SetNamedValue(L"accounts", xs);
    SetStr(x, L"currentId", currentId);
    x.SetNamedValue(L"signedIn", JsonValue::CreateBooleanValue(codexSignedIn_));
    x.SetNamedValue(L"running", JsonValue::CreateBooleanValue(codexRunning_));
    SetStr(x, L"liveEmail", currentId.empty() ? codexEmail_ : L"");
    JsonObject xlive;
    StatusJson(xlive, codexLive_.quota, codexLive_.error, false, codexLive_.checkedAt);
    x.SetNamedValue(L"live", xlive);
    SetStr(x, L"home", codex::AuthPath().parent_path().wstring());
    root.SetNamedValue(L"codex", x);

    JsonObject g;
    JsonArray gs;
    std::wstring antigravityId;
    for (const AntigravityAccount& a : store_.antigravity) {
        JsonObject o;
        const auto ident = antigravity::IdentityOf(a.auth);
        SetStr(o, L"id", a.id);
        SetStr(o, L"label", a.label);
        SetStr(o, L"notes", a.notes);
        SetStr(o, L"email", ident ? ident.value->email : L"");
        SetNum(o, L"addedAt", double(a.addedAt));
        SetNum(o, L"savedAt", double(a.savedAt));
        const bool current = !antigravityKey_.empty() && a.key == antigravityKey_;
        if (current)
            antigravityId = a.id;
        o.SetNamedValue(L"current", JsonValue::CreateBooleanValue(current));
        const auto it = antigravityStatus_.find(a.id);
        const Status st = it == antigravityStatus_.end() ? Status{} : it->second;
        StatusJson(o, st.quota, st.error, st.relogin, st.checkedAt);
        WriteAccess(o, a.life, AccessOf(a, now));
        o.SetNamedValue(L"vault", links[{L"antigravity", a.id}]);
        gs.Append(o);
    }
    g.SetNamedValue(L"accounts", gs);
    SetStr(g, L"currentId", antigravityId);
    g.SetNamedValue(L"signedIn", JsonValue::CreateBooleanValue(antigravitySignedIn_));
    g.SetNamedValue(L"running", JsonValue::CreateBooleanValue(antigravityRunning_));
    SetStr(g, L"liveEmail", antigravityId.empty() ? antigravityEmail_ : L"");
    JsonObject glive;
    StatusJson(glive, antigravityLive_.quota, antigravityLive_.error, false, antigravityLive_.checkedAt);
    g.SetNamedValue(L"live", glive);
    SetStr(g, L"home", antigravity::AppFolder().wstring());
    root.SetNamedValue(L"antigravity", g);

    if (SuggestionValid(now)) {
        JsonObject p;
        SetStr(p, L"from", pending_->from);
        SetStr(p, L"to", pending_->to);
        SetStr(p, L"reason", ReasonName(pending_->reason));
        root.SetNamedValue(L"pending", p);
    }
    const AccountOptions& op = store_.options;
    JsonObject o;
    SetStr(o, L"mode", ModeName(op.mode));
    SetNum(o, L"fiveHour", op.fiveHour);
    SetNum(o, L"sevenDay", op.sevenDay);
    SetNum(o, L"pollSecs", op.pollSecs);
    SetStr(o, L"claudeProxy", op.claudeProxy);
    SetStr(o, L"claudeProxyUrl", op.claudeProxyUrl);
    SetStr(o, L"codexProxy", op.codexProxy);
    SetStr(o, L"codexProxyUrl", op.codexProxyUrl);
    SetStr(o, L"antigravityProxy", op.antigravityProxy);
    SetStr(o, L"antigravityProxyUrl", op.antigravityProxyUrl);
    root.SetNamedValue(L"options", o);
    JsonArray h;
    for (const SwitchRecord& r : store_.history) {
        JsonObject e;
        SetNum(e, L"at", double(r.at));
        SetStr(e, L"service", r.service);
        SetStr(e, L"from", r.from);
        SetStr(e, L"to", r.to);
        SetStr(e, L"trigger", r.trigger);
        h.Append(e);
    }
    root.SetNamedValue(L"history", h);
    SetNum(root, L"lastPoll", double(lastPoll_));
    root.SetNamedValue(L"checking", JsonValue::CreateBooleanValue(checking_));
    SetStr(root, L"error", lastError_);
    return root;
}

Fail AccountService::Update(std::wstring_view service, std::wstring_view id, std::wstring_view label, std::wstring_view notes, int64_t expires)
{
    std::wstring name(label);
    while (!name.empty() && iswspace(name.back()))
        name.pop_back();
    while (!name.empty() && iswspace(name.front()))
        name.erase(0, 1);
    if (name.empty() || name.size() > 60 || notes.size() > 500 || expires < 0)
        return Failure(FailKind::Invalid, L"Names are 1 to 60 characters and notes at most 500.");
    std::lock_guard op(op_);
    {
        std::lock_guard s(lock_);
        if (service != L"claude" && service != L"codex" && service != L"antigravity")
            return Failure(FailKind::Invalid, L"No such account.");
        AccountStore next = store_;
        if (service == L"claude") {
            ClaudeAccount* a = next.FindClaude(id);
            if (!a)
                return Failure(FailKind::Invalid, L"No such account.");
            a->label = name;
            a->notes = notes;
            a->expiresOverride = expires;
        } else if (service == L"codex") {
            CodexAccount* a = next.FindCodex(id);
            if (!a)
                return Failure(FailKind::Invalid, L"No such account.");
            a->label = name;
            a->notes = notes;
        } else {
            AntigravityAccount* a = next.FindAntigravity(id);
            if (!a)
                return Failure(FailKind::Invalid, L"No such account.");
            a->label = name;
            a->notes = notes;
        }
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    return {};
}

Fail AccountService::Remove(std::wstring_view service, std::wstring_view id)
{
    std::lock_guard op(op_);
    {
        std::lock_guard s(lock_);
        if (service != L"claude" && service != L"codex" && service != L"antigravity")
            return Failure(FailKind::Invalid, L"No such account.");
        AccountStore next = store_;
        if (service == L"claude") {
            const auto before = next.claude.size();
            std::erase_if(next.claude, [&](const ClaudeAccount& a) { return a.id == id; });
            if (next.claude.size() == before)
                return Failure(FailKind::Invalid, L"No such account.");
            if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
                return fail;
            claudeStatus_.erase(std::wstring(id));
            if (activeId_ == id)
                activeId_.clear();
            if (pending_ && (pending_->from == id || pending_->to == id))
                pending_.reset();
            cliIdentified_ = false;
        } else if (service == L"codex") {
            const auto before = next.codex.size();
            std::erase_if(next.codex, [&](const CodexAccount& a) { return a.id == id; });
            if (next.codex.size() == before)
                return Failure(FailKind::Invalid, L"No such account.");
            if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
                return fail;
            codexStatus_.erase(std::wstring(id));
        } else {
            const auto before = next.antigravity.size();
            std::erase_if(next.antigravity, [&](const AntigravityAccount& a) { return a.id == id; });
            if (next.antigravity.size() == before)
                return Failure(FailKind::Invalid, L"No such account.");
            if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
                return fail;
            antigravityStatus_.erase(std::wstring(id));
        }
    }
    Changed();
    return {};
}

Fail AccountService::SetOptions(const AccountOptions& options)
{
    if (const auto error = ValidateOptions(options); !error.empty())
        return Failure(FailKind::Invalid, error);
    for (const auto& [mode, url] : {std::pair{options.claudeProxy, options.claudeProxyUrl}, std::pair{options.codexProxy, options.codexProxyUrl},
                                    std::pair{options.antigravityProxy, options.antigravityProxyUrl}}) {
        HttpProxy probe;
        std::wstring error;
        if (mode == L"custom" && !ParseProxyUrl(url, probe, error))
            return Failure(FailKind::Invalid, L"Enter a proxy as http://host:port.");
    }
    {
        std::lock_guard op(op_);
        std::lock_guard s(lock_);
        AccountStore next = store_;
        next.options = options;
        if (auto fail = SaveEdit(std::move(next)); fail.kind != FailKind::None)
            return fail;
    }
    Changed();
    Refresh(false);
    return {};
}

} // namespace vitro::accounts
