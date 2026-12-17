// AccountService, the Antigravity half (dev_docs/06 §2): the Antigravity desktop app and the agy CLI share
// one sign-in in the Credential Manager. The current account's tokens are Antigravity's (copied back to the
// book, never refreshed here); the others' are Vitro's. A switch quits the app, keeps the current sign-in,
// writes the other and starts the app again. Manual only.
#include "accounts/account_service.h"

#include "accounts/antigravity_auth.h"
#include "log.h"

namespace vitro::accounts {

namespace {
constexpr int64_t kRefreshMarginMs = 10 * 60 * 1000;
}

void AccountService::SyncAntigravity()
{
    const bool running = antigravity::AppRunning();
    const auto credential = antigravity::ReadCredential();
    std::lock_guard s(lock_);
    antigravityRunning_ = running;
    if (!credential || !*credential.value) {
        if (!credential)
            Log(L"accounts: %ls", credential.fail.message.c_str());
        antigravitySignedIn_ = false;
        antigravityKey_.clear();
        antigravityEmail_.clear();
        return;
    }
    antigravitySignedIn_ = true;
    const auto ident = antigravity::IdentityOf(*credential.value);
    antigravityKey_ = ident ? ident.value->key : std::wstring();
    antigravityEmail_ = ident ? ident.value->email : std::wstring();
    if (!antigravityKey_.empty() && store_.FindAntigravityByKey(antigravityKey_)) {
        Fail fail;
        bool changed = false;
        store_.UpsertAntigravity(*credential.value, NowMs(), fail, changed);
        if (changed)
            SaveStore();
    }
}

void AccountService::PollAntigravity()
{
    const auto current = antigravity::ReadCredential();
    const JsonObject live = current && *current.value ? *current.value : JsonObject(nullptr);
    const std::wstring liveToken = live ? antigravity::RefreshToken(live) : std::wstring();
    struct Job {
        std::wstring id;
        JsonObject auth{nullptr};
        bool live;
    };
    std::vector<Job> jobs;
    bool unmanaged;
    {
        std::lock_guard s(lock_);
        for (const AntigravityAccount& a : store_.antigravity) {
            if (!store_.AccessFor(a, false, NowMs()).CanSwitch())
                continue;
            const auto st = antigravityStatus_.find(a.id);
            // Refused before and not signed in again since: do not ask again.
            if (st != antigravityStatus_.end() && st->second.relogin && st->second.checkedAt >= a.savedAt)
                continue;
            const bool isLive =
                (!antigravityKey_.empty() && a.key == antigravityKey_) || (!liveToken.empty() && antigravity::RefreshToken(a.auth) == liveToken);
            jobs.push_back({a.id, Clone(a.auth), isLive});
        }
        unmanaged = antigravitySignedIn_ && (antigravityKey_.empty() || !store_.FindAntigravityByKey(antigravityKey_));
    }
    const antigravity::Client client(AntigravityProxy());
    for (Job& job : jobs) {
        Result<Quota> r;
        const int64_t expires = antigravity::AccessExpiresAt(job.auth);
        bool fresh = true;
        if (!job.live && (!expires || expires - NowMs() < kRefreshMarginMs)) {
            auto next = client.Refresh(job.auth);
            if (next) {
                job.auth = *next.value;
                std::lock_guard s(lock_);
                Fail fail;
                bool changed = false;
                store_.UpsertAntigravity(job.auth, NowMs(), fail, changed);
                if (changed)
                    SaveStore();
            } else {
                r = next.fail;
                fresh = false;
            }
        }
        if (fresh)
            r = client.FetchQuota(job.auth);
        std::lock_guard s(lock_);
        Status& st = antigravityStatus_[job.id];
        st.checkedAt = NowMs();
        if (r) {
            st.quota = *r.value;
            st.error.clear();
            st.relogin = false;
        } else if (r.fail.kind == FailKind::Auth && job.live) {
            st.error = L"The current token was refused; waiting for Antigravity to refresh it.";
        } else {
            Log(L"accounts: Antigravity quota failed (%ls)", r.fail.message.c_str());
            st.relogin = r.fail.kind == FailKind::Auth;
            st.error = r.fail.message;
        }
    }
    if (unmanaged && live) {
        const auto r = client.FetchQuota(live);
        std::lock_guard s(lock_);
        antigravityLive_.checkedAt = NowMs();
        if (r) {
            antigravityLive_.quota = *r.value;
            antigravityLive_.error.clear();
        } else {
            antigravityLive_.error = r.fail.message;
        }
    }
}

Result<std::wstring> AccountService::StashAntigravity()
{
    const auto credential = antigravity::ReadCredential();
    if (!credential)
        return credential.fail;
    if (!*credential.value)
        return std::wstring();
    std::lock_guard s(lock_);
    Fail fail;
    bool changed = false;
    const std::wstring id = store_.UpsertAntigravity(*credential.value, NowMs(), fail, changed);
    if (id.empty())
        return Failure(FailKind::Invalid, L"Antigravity's sign-in could not be read; it is left as it is so that it is not lost.");
    if (changed)
        SaveStore();
    return id;
}

Result<std::wstring> AccountService::AntigravityImport()
{
    std::lock_guard op(op_);
    const auto credential = antigravity::ReadCredential();
    if (!credential)
        return credential.fail;
    if (!*credential.value)
        return Failure(FailKind::Invalid, L"Antigravity is not signed in.");
    std::wstring label;
    {
        std::lock_guard s(lock_);
        Fail fail;
        bool changed = false;
        const std::wstring id = store_.UpsertAntigravity(*credential.value, NowMs(), fail, changed);
        if (id.empty())
            return fail;
        if (changed)
            SaveStore();
        antigravityStatus_.erase(id);
        label = store_.FindAntigravity(id)->label;
    }
    SyncAntigravity();
    Changed();
    Refresh(false);
    return label;
}

Fail AccountService::AntigravitySwitch(std::wstring_view id)
{
    std::lock_guard op(op_);
    JsonObject target{nullptr};
    std::wstring toLabel;
    {
        std::lock_guard s(lock_);
        const AntigravityAccount* a = store_.FindAntigravity(id);
        if (!a)
            return Failure(FailKind::Invalid, L"No such account.");
        if (!antigravityKey_.empty() && a->key == antigravityKey_)
            return Failure(FailKind::Invalid, L"This account is already in use.");
        if (!AccessOf(*a, NowMs()).CanSwitch())
            return Failure(FailKind::Invalid, L"This account is banned or needs a new sign-in.");
        target = Clone(a->auth);
        toLabel = a->label;
    }
    bool wasRunning = false;
    if (Fail f = antigravity::QuitApp(wasRunning); f.kind != FailKind::None)
        return f;
    const auto from = StashAntigravity();
    Fail result = from ? antigravity::WriteCredential(target) : from.fail;
    if (Fail launched = antigravity::LaunchApp(); launched.kind != FailKind::None)
        Log(L"accounts: %ls", launched.message.c_str());
    if (result.kind == FailKind::None) {
        std::lock_guard s(lock_);
        const AntigravityAccount* old = from.value->empty() ? nullptr : store_.FindAntigravity(*from.value);
        store_.PushHistory({NowMs(), L"antigravity", old ? old->label : std::wstring(), toLabel, L"manual"});
        SaveStore();
        Log(L"accounts: switched Antigravity");
    }
    SyncAntigravity();
    Changed();
    Refresh(false);
    return result;
}

Fail AccountService::AntigravityLoginNew()
{
    // Never sign out inside Antigravity: that would revoke the current account's tokens on the server.
    std::lock_guard op(op_);
    bool wasRunning = false;
    if (Fail f = antigravity::QuitApp(wasRunning); f.kind != FailKind::None)
        return f;
    const auto stashed = StashAntigravity();
    Fail result = stashed ? antigravity::RemoveCredential() : stashed.fail;
    const Fail launched = antigravity::LaunchApp();
    SyncAntigravity();
    Changed();
    return result.kind != FailKind::None ? result : launched;
}

} // namespace vitro::accounts
