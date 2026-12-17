// AccountService, the Claude CLI half (dev_docs/06 §2): whose sign-in the CLI holds, every account's
// quota, the switch policy and the switch itself.
//
// Token ownership: the CLI's current account's tokens are the CLI's. Vitro only reads them and copies
// them back to the book, and never refreshes them, since a refresh token works once and the CLI would be
// signed out. Every other account's tokens are Vitro's, refreshed here shortly before they expire.
#include "accounts/account_service.h"

#include "localization.h"
#include "log.h"

namespace vitro::accounts {

namespace {
constexpr int64_t kRefreshMarginMs = 10 * 60 * 1000;

const wchar_t* TriggerName(int trigger) { return trigger == 1 ? L"auto" : trigger == 2 ? L"confirmed" : L"manual"; }
} // namespace

Result<std::wstring> AccountService::IdentifyCli(const JsonObject& oauth)
{
    const std::wstring rt = claude::RefreshToken(oauth);
    {
        std::lock_guard s(lock_);
        if (cliIdentified_ && !rt.empty() && rt == cliIdentityToken_)
            return cliIdentityId_;
    }
    // By the token's own profile, never by .claude.json: an old CLI still running can write another
    // account there, and the book's copies of tokens can be wrong in the same way.
    const auto profile = claude::Client(ClaudeProxy()).FetchProfile(claude::AccessToken(oauth));
    if (!profile)
        return profile.fail;
    const JsonObject account = claude::BuildAccount(*profile.value);
    const std::wstring uuid = claude::AccountUuid(account);
    if (uuid.empty())
        return Failure(FailKind::Invalid, L"profile has no account uuid");
    std::lock_guard s(lock_);
    const ClaudeAccount* a = store_.FindClaudeByUuid(uuid);
    cliEmail_ = claude::AccountEmail(account);
    cliIdentified_ = true;
    cliIdentityToken_ = rt;
    cliIdentityId_ = a ? a->id : std::wstring();
    return cliIdentityId_;
}

void AccountService::SyncFromCli()
{
    const auto oauth = cli_.ReadOauth();
    if (!oauth) {
        Log(L"accounts: %ls", oauth.fail.message.c_str());
        return;
    }
    if (!*oauth.value) {
        std::lock_guard s(lock_);
        cliSignedIn_ = false;
        activeId_.clear();
        cliEmail_.clear();
        return;
    }
    {
        std::lock_guard s(lock_);
        cliSignedIn_ = true;
    }
    const auto id = IdentifyCli(*oauth.value);
    if (!id) {
        Log(L"accounts: could not identify the CLI's account, not syncing (%ls)", id.fail.message.c_str());
        return;
    }
    const auto account = cli_.ReadAccount();
    std::lock_guard s(lock_);
    activeId_ = *id.value;
    ClaudeAccount* a = store_.FindClaude(activeId_);
    if (!a)
        return;
    bool changed = false;
    if (a->oauth.Stringify() != oauth.value->Stringify()) {
        a->oauth = Clone(*oauth.value);
        changed = true;
    }
    // oauthAccount only when it is this account's.
    const std::wstring mine = claude::AccountUuid(a->account);
    if (account && *account.value && !mine.empty() && claude::AccountUuid(*account.value) == mine && a->account.Stringify() != account.value->Stringify()) {
        a->account = Clone(*account.value);
        changed = true;
    }
    if (changed && SaveStore())
        Log(L"accounts: copied the CLI's refreshed sign-in to the book");
}

Result<JsonObject> AccountService::EnsureFresh(const std::wstring& id, const JsonObject& oauth)
{
    if (claude::ExpiresAt(oauth) - NowMs() > kRefreshMarginMs)
        return oauth;
    auto next = claude::Client(ClaudeProxy()).Refresh(oauth);
    if (!next)
        return next;
    std::lock_guard s(lock_);
    if (ClaudeAccount* a = store_.FindClaude(id)) {
        a->oauth = Clone(*next.value);
        SaveStore();
    }
    return next;
}

void AccountService::PollClaude()
{
    SyncFromCli();
    const auto cli = cli_.ReadOauth();
    const std::wstring cliToken = cli && *cli.value ? claude::RefreshToken(*cli.value) : std::wstring();
    struct Job {
        std::wstring id;
        JsonObject oauth{nullptr};
        bool active, duplicated, cliOwned;
    };
    std::vector<Job> jobs;
    bool live;
    {
        std::lock_guard s(lock_);
        for (const ClaudeAccount& a : store_.claude) {
            if (!store_.AccessFor(a, false, NowMs()).CanSwitch())
                continue;
            jobs.push_back(
                {a.id, Clone(a.oauth), a.id == activeId_, store_.SharesRefreshToken(a.id), !cliToken.empty() && claude::RefreshToken(a.oauth) == cliToken});
        }
        live = cliSignedIn_ && activeId_.empty();
    }
    const claude::Client client(ClaudeProxy());
    for (const Job& job : jobs) {
        Result<Quota> r;
        if (job.duplicated && !job.active) {
            // Its tokens were overwritten with another account's: the quota would be that account's, and
            // refreshing would sign the other one out.
            r = Failure(FailKind::Auth, L"These sign-in details match another account's. Sign in again.");
        } else {
            // A token the CLI holds is the CLI's, whatever the identity check said.
            const auto fresh = job.active || job.cliOwned ? Result<JsonObject>(job.oauth) : EnsureFresh(job.id, job.oauth);
            r = fresh ? client.FetchUsage(claude::AccessToken(*fresh.value)) : Result<Quota>(fresh.fail);
        }
        std::lock_guard s(lock_);
        Status& st = claudeStatus_[job.id];
        st.checkedAt = NowMs();
        if (r) {
            st.quota = *r.value;
            st.error.clear();
            st.relogin = false;
        } else {
            Log(L"accounts: Claude usage failed (%ls)", r.fail.message.c_str());
            st.relogin = r.fail.kind == FailKind::Auth && !job.active;
            st.error = r.fail.message; // the last quota stays, marked as such
        }
    }
    if (live && cli && *cli.value) {
        const auto r = client.FetchUsage(claude::AccessToken(*cli.value));
        std::lock_guard s(lock_);
        claudeLive_.checkedAt = NowMs();
        if (r) {
            claudeLive_.quota = *r.value;
            claudeLive_.error.clear();
        } else {
            claudeLive_.error = r.fail.message;
        }
    }
    Evaluate();
}

void AccountService::Evaluate()
{
    const int64_t now = NowMs();
    Suggestion sugg;
    SwitchMode mode;
    std::wstring fromLabel, toLabel;
    {
        std::lock_guard s(lock_);
        mode = store_.options.mode;
        const Thresholds th{store_.options.fiveHour, store_.options.sevenDay};
        const auto it = claudeStatus_.find(activeId_);
        const auto* source = store_.FindClaude(activeId_);
        if (source && AccessOf(*source, now).CanSwitch() && mode != SwitchMode::Manual && it != claudeStatus_.end() && it->second.quota)
            sugg.reason = Exhausted(*it->second.quota, th, now);
        if (sugg.reason == Exhaustion::None) {
            pending_.reset();
            notified_.reset();
            return;
        }
        std::vector<Candidate> candidates;
        for (const ClaudeAccount& a : store_.claude) {
            const auto st = claudeStatus_.find(a.id);
            if (a.id != activeId_ && AccessOf(a, now).CanSwitch() && st != claudeStatus_.end() && !st->second.relogin && st->second.error.empty() &&
                st->second.quota)
                candidates.push_back({a.id, &*st->second.quota});
        }
        sugg.from = activeId_;
        sugg.to = std::wstring(PickTarget(candidates, th, now));
        for (const ClaudeAccount& a : store_.claude) {
            if (a.id == sugg.from)
                fromLabel = a.label;
            if (a.id == sugg.to)
                toLabel = a.label;
        }
        if (!(mode == SwitchMode::Auto && !sugg.to.empty())) {
            pending_ = sugg;
            if (notified_ == sugg)
                return;
            notified_ = sugg;
        }
    }
    if (mode == SwitchMode::Auto && !sugg.to.empty()) {
        if (const Fail f = SwitchClaude(sugg.to, Trigger::Auto, sugg.reason); f.kind != FailKind::None)
            Log(L"accounts: automatic switch failed (%ls)", f.message.c_str());
        return;
    }
    Changed();
    const std::wstring title =
        sugg.reason == Exhaustion::SevenDay ? TrMessage(L"{0} reached its weekly limit", fromLabel) : TrMessage(L"{0} reached its 5-hour limit", fromLabel);
    Notify(title, sugg.to.empty() ? std::wstring(Tr(L"Every account is out of quota. Waiting for a reset.")) :
                                    TrMessage(L"Switch to {0} from the AI Account Book card.", toLabel));
}

Fail AccountService::SwitchClaude(const std::wstring& to, Trigger trigger, Exhaustion)
{
    // The CLI may have just refreshed the current account's tokens: take them back first.
    SyncFromCli();
    ClaudeAccount target;
    std::wstring fromLabel;
    {
        std::lock_guard s(lock_);
        if (activeId_ == to)
            return Failure(FailKind::Invalid, L"This account is already in use.");
        const ClaudeAccount* a = store_.FindClaude(to);
        if (!a)
            return Failure(FailKind::Invalid, L"No such account.");
        if (!AccessOf(*a, NowMs()).CanSwitch())
            return Failure(FailKind::Invalid, L"This account is banned or needs a new sign-in.");
        if (trigger == Trigger::Confirmed && !SuggestionValid(NowMs()))
            return Failure(FailKind::Invalid, L"There is no switch to confirm.");
        target = *a;
        target.oauth = Clone(a->oauth);
        if (const ClaudeAccount* from = store_.FindClaude(activeId_))
            fromLabel = from->label;
        else
            fromLabel = cliEmail_.substr(0, cliEmail_.find(L'@'));
    }
    const auto fresh = EnsureFresh(to, target.oauth);
    if (!fresh)
        return fresh.fail;
    if (Fail f = cli_.WriteOauth(*fresh.value); f.kind != FailKind::None)
        return f;
    if (Fail f = cli_.WriteAccount(target.account); f.kind != FailKind::None)
        return f;
    {
        std::lock_guard s(lock_);
        activeId_ = to;
        cliIdentified_ = true;
        cliIdentityToken_ = claude::RefreshToken(*fresh.value);
        cliIdentityId_ = to;
        cliEmail_ = claude::AccountEmail(target.account);
        pending_.reset();
        notified_.reset();
        store_.PushHistory({NowMs(), L"claude", fromLabel, target.label, TriggerName(int(trigger))});
        SaveStore();
    }
    Changed();
    Log(L"accounts: switched the Claude CLI (%ls)", TriggerName(int(trigger)));
    if (trigger != Trigger::Manual)
        Notify(Tr(L"Switched Claude account"), fromLabel + L" → " + target.label);
    return {};
}

Result<std::wstring> AccountService::ClaudeLoginStart()
{
    std::wstring url;
    {
        std::lock_guard s(lock_);
        login_ = claude::NewLoginSession(NowMs());
        url = login_->url;
    }
    Changed();
    return url;
}

void AccountService::ClaudeLoginCancel()
{
    {
        std::lock_guard s(lock_);
        login_.reset();
    }
    Changed();
}

Result<std::wstring> AccountService::ClaudeLoginComplete(std::wstring_view pasted)
{
    std::optional<claude::LoginSession> session;
    {
        std::lock_guard s(lock_);
        session = login_;
    }
    if (!session)
        return Failure(FailKind::Invalid, L"No sign-in in progress. Create a sign-in link first.");
    const auto signedIn = claude::Client(ClaudeProxy()).CompleteLogin(*session, pasted);
    if (!signedIn)
        return signedIn.fail;
    std::wstring label;
    {
        std::lock_guard op(op_);
        std::lock_guard s(lock_);
        Fail fail;
        const std::wstring id = store_.UpsertClaude(signedIn.value->first, signedIn.value->second, fail, NowMs());
        if (id.empty())
            return fail;
        SaveStore();
        login_.reset();
        cliIdentified_ = false;
        claudeStatus_.erase(id);
        label = store_.FindClaude(id)->label;
    }
    Changed();
    Refresh(false);
    return label;
}

Result<std::wstring> AccountService::ClaudeImport()
{
    std::lock_guard op(op_);
    const auto oauth = cli_.ReadOauth();
    if (!oauth)
        return oauth.fail;
    if (!*oauth.value)
        return Failure(FailKind::Invalid, L"The Claude CLI is not signed in with a subscription.");
    const auto profile = claude::Client(ClaudeProxy()).FetchProfile(claude::AccessToken(*oauth.value));
    if (!profile)
        return profile.fail;
    std::wstring label;
    {
        std::lock_guard s(lock_);
        Fail fail;
        const std::wstring id = store_.UpsertClaude(*oauth.value, claude::BuildAccount(*profile.value), fail, NowMs());
        if (id.empty())
            return fail;
        SaveStore();
        cliIdentified_ = false;
        claudeStatus_.erase(id);
        label = store_.FindClaude(id)->label;
    }
    SyncFromCli();
    Changed();
    Refresh(false);
    return label;
}

Fail AccountService::ClaudeSwitch(std::wstring_view id)
{
    std::lock_guard op(op_);
    return SwitchClaude(std::wstring(id), Trigger::Manual, Exhaustion::None);
}

Fail AccountService::ApplySuggestion()
{
    std::lock_guard op(op_);
    std::optional<Suggestion> p;
    {
        std::lock_guard s(lock_);
        p = pending_;
    }
    if (!p || p->to.empty())
        return Failure(FailKind::Invalid, L"There is no switch to confirm.");
    return SwitchClaude(p->to, Trigger::Confirmed, p->reason);
}

void AccountService::DismissSuggestion()
{
    {
        // notified_ stays: the same suggestion does not come back until things change.
        std::lock_guard s(lock_);
        pending_.reset();
    }
    Changed();
}

} // namespace vitro::accounts
