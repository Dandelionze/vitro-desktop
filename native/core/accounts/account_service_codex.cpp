// AccountService, the Codex half (dev_docs/06 §2): the Codex desktop app and CLI share auth.json. The
// current account's tokens are Codex's (copied back to the book, never refreshed here); the others' are
// Vitro's. A switch quits the app, keeps the current sign-in, writes the other and starts the app again.
// Codex keeps conversations per account, so nothing else moves. Manual only.
#include "accounts/account_service.h"

#include "accounts/codex_auth.h"
#include "log.h"

namespace vitro::accounts {

namespace {
constexpr int64_t kRefreshMarginMs = 10 * 60 * 1000;
}

void AccountService::SyncCodex()
{
    const bool running = codex::AppRunning();
    const auto auth = codex::ReadAuth();
    std::lock_guard s(lock_);
    codexRunning_ = running;
    if (!auth || !*auth.value) {
        if (!auth)
            Log(L"accounts: %ls", auth.fail.message.c_str());
        codexSignedIn_ = false;
        codexKey_.clear();
        codexEmail_.clear();
        return;
    }
    codexSignedIn_ = true;
    const auto ident = codex::IdentityOf(*auth.value);
    codexKey_ = ident ? ident.value->key : std::wstring();
    codexEmail_ = ident ? ident.value->email : std::wstring();
    if (!codexKey_.empty() && store_.FindCodexByKey(codexKey_)) {
        Fail fail;
        bool changed = false;
        store_.UpsertCodex(*auth.value, NowMs(), fail, changed);
        if (changed)
            SaveStore();
    }
}

void AccountService::PollCodex()
{
    const auto current = codex::ReadAuth();
    const JsonObject liveAuth = current && *current.value ? *current.value : JsonObject(nullptr);
    const std::wstring liveToken = liveAuth ? codex::RefreshToken(liveAuth) : std::wstring();
    struct Job {
        std::wstring id;
        JsonObject auth{nullptr};
        bool live;
    };
    std::vector<Job> jobs;
    bool unmanaged;
    {
        std::lock_guard s(lock_);
        for (const CodexAccount& a : store_.codex) {
            if (!store_.AccessFor(a, false, NowMs()).CanSwitch())
                continue;
            const auto st = codexStatus_.find(a.id);
            // Refused before and not signed in again since: do not ask again.
            if (st != codexStatus_.end() && st->second.relogin && st->second.checkedAt >= a.savedAt)
                continue;
            const bool live = (!codexKey_.empty() && a.key == codexKey_) || (!liveToken.empty() && codex::RefreshToken(a.auth) == liveToken);
            jobs.push_back({a.id, Clone(a.auth), live});
        }
        unmanaged = codexSignedIn_ && (codexKey_.empty() || !store_.FindCodexByKey(codexKey_));
    }
    const codex::Client client(CodexProxy());
    for (Job& job : jobs) {
        Result<Quota> r;
        const int64_t expires = codex::AccessExpiresAt(job.auth);
        bool fresh = true;
        if (!job.live && (!expires || expires - NowMs() < kRefreshMarginMs)) {
            auto next = client.Refresh(job.auth);
            if (next) {
                job.auth = *next.value;
                std::lock_guard s(lock_);
                Fail fail;
                bool changed = false;
                store_.UpsertCodex(job.auth, NowMs(), fail, changed);
                if (changed)
                    SaveStore();
            } else {
                r = next.fail;
                fresh = false;
            }
        }
        if (fresh)
            r = client.FetchUsage(job.auth);
        std::lock_guard s(lock_);
        Status& st = codexStatus_[job.id];
        st.checkedAt = NowMs();
        if (r) {
            st.quota = *r.value;
            st.error.clear();
            st.relogin = false;
        } else if (r.fail.kind == FailKind::Auth && job.live) {
            st.error = L"The current token was refused; waiting for Codex to refresh it.";
        } else {
            Log(L"accounts: Codex usage failed (%ls)", r.fail.message.c_str());
            st.relogin = r.fail.kind == FailKind::Auth;
            st.error = r.fail.message;
        }
    }
    if (unmanaged && liveAuth) {
        const auto r = client.FetchUsage(liveAuth);
        std::lock_guard s(lock_);
        codexLive_.checkedAt = NowMs();
        if (r) {
            codexLive_.quota = *r.value;
            codexLive_.error.clear();
        } else {
            codexLive_.error = r.fail.message;
        }
    }
}

Result<std::wstring> AccountService::StashCodex()
{
    const auto auth = codex::ReadAuth();
    if (!auth)
        return auth.fail;
    if (!*auth.value)
        return std::wstring();
    std::lock_guard s(lock_);
    Fail fail;
    bool changed = false;
    const std::wstring id = store_.UpsertCodex(*auth.value, NowMs(), fail, changed);
    if (id.empty())
        return Failure(FailKind::Invalid, L"Codex is signed in some other way than with ChatGPT; it is left as it is so that sign-in is not lost.");
    if (changed)
        SaveStore();
    return id;
}

Result<std::wstring> AccountService::CodexImport()
{
    std::lock_guard op(op_);
    const auto auth = codex::ReadAuth();
    if (!auth)
        return auth.fail;
    if (!*auth.value)
        return Failure(FailKind::Invalid, L"Codex is not signed in.");
    std::wstring label;
    {
        std::lock_guard s(lock_);
        Fail fail;
        bool changed = false;
        const std::wstring id = store_.UpsertCodex(*auth.value, NowMs(), fail, changed);
        if (id.empty())
            return fail;
        if (changed)
            SaveStore();
        codexStatus_.erase(id);
        label = store_.FindCodex(id)->label;
    }
    SyncCodex();
    Changed();
    Refresh(false);
    return label;
}

Fail AccountService::CodexSwitch(std::wstring_view id)
{
    std::lock_guard op(op_);
    JsonObject target{nullptr};
    std::wstring toLabel;
    {
        std::lock_guard s(lock_);
        const CodexAccount* a = store_.FindCodex(id);
        if (!a)
            return Failure(FailKind::Invalid, L"No such account.");
        if (!codexKey_.empty() && a->key == codexKey_)
            return Failure(FailKind::Invalid, L"This account is already in use.");
        if (!AccessOf(*a, NowMs()).CanSwitch())
            return Failure(FailKind::Invalid, L"This account is banned or needs a new sign-in.");
        target = Clone(a->auth);
        toLabel = a->label;
    }
    bool wasRunning = false;
    if (Fail f = codex::QuitApp(wasRunning); f.kind != FailKind::None)
        return f;
    const auto from = StashCodex();
    Fail result = from ? codex::WriteAuth(target) : from.fail;
    if (Fail launched = codex::LaunchApp(); launched.kind != FailKind::None)
        Log(L"accounts: %ls", launched.message.c_str());
    if (result.kind == FailKind::None) {
        std::lock_guard s(lock_);
        const CodexAccount* old = from.value->empty() ? nullptr : store_.FindCodex(*from.value);
        store_.PushHistory({NowMs(), L"codex", old ? old->label : std::wstring(), toLabel, L"manual"});
        SaveStore();
        Log(L"accounts: switched Codex");
    }
    SyncCodex();
    Changed();
    Refresh(false);
    return result;
}

Fail AccountService::CodexLoginNew()
{
    // Never sign out inside Codex: that would revoke the current account's tokens on the server.
    std::lock_guard op(op_);
    bool wasRunning = false;
    if (Fail f = codex::QuitApp(wasRunning); f.kind != FailKind::None)
        return f;
    const auto stashed = StashCodex();
    Fail result = stashed ? codex::RemoveAuth() : stashed.fail;
    const Fail launched = codex::LaunchApp();
    SyncCodex();
    Changed();
    return result.kind != FailKind::None ? result : launched;
}

} // namespace vitro::accounts
