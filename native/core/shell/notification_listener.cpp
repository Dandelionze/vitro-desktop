#include "shell/notification_listener.h"

#include "log.h"
#include "notice.h"
#include "../posted.h"
#include "../win32_path.h"

#include <appmodel.h>
#include <atomic>
#include <mutex>
#include <map>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>

#include <algorithm>
#include <cwctype>

namespace vitro {

namespace wun = winrt::Windows::UI::Notifications;
namespace wunm = winrt::Windows::UI::Notifications::Management;

namespace {

wun::NotificationBinding FindBinding(const wun::NotificationVisual& visual)
{
    if (auto generic = visual.GetBinding(wun::KnownNotificationBindings::ToastGeneric()))
        return generic;
    auto bindings = visual.Bindings();
    return bindings.Size() > 0 ? bindings.GetAt(0) : nullptr;
}

Notice SenderOf(const wun::UserNotification& un)
{
    Notice n;
    n.source = L"windows";
    n.externalId = un.Id();
    try {
        auto info = un.AppInfo();
        n.appId = std::wstring(info.AppUserModelId());
        n.app = StripInvisibleUiChars(info.DisplayInfo().DisplayName());
    } catch (const winrt::hresult_error&) {
        n.app.clear(); // unpackaged senders have no AppInfo
    }
    if (!n.appId.empty())
        n.action = L"app:" + n.appId;
    return n;
}

void ReadText(const wun::UserNotification& un, Notice& n)
{
    const bool isAutoPlay = FoldCase(n.appId).find(L"autoplay") != std::wstring::npos;
    try {
        if (auto binding = FindBinding(un.Notification().Visual())) {
            for (const auto& text : binding.GetTextElements()) {
                std::wstring s = StripInvisibleUiChars(text.Text());
                if (std::ranges::all_of(s, [](wchar_t c) { return std::iswspace(static_cast<wint_t>(c)) != 0; }))
                    continue;
                const bool hasDriveTag = s.size() >= 5 && s[s.size() - 4] == L'(' && iswalpha(s[s.size() - 3]) && s[s.size() - 2] == L':' && s.back() == L')';
                if (isAutoPlay || hasDriveTag)
                    s = SanitizeAutoPlayText(s);
                if (n.title.empty())
                    n.title = std::move(s);
                else
                    n.body += (n.body.empty() ? L"" : L"\n") + s;
            }
        }
    } catch (const winrt::hresult_error&) {
        Log(L"listener: notification dismissed during text read");
    }
}

std::atomic<WPARAM> nextGeneration{1};
} // namespace

struct NotificationListener::State : std::enable_shared_from_this<State> {
    using Access = wunm::UserNotificationListenerAccessStatus;
    using Listener = wunm::UserNotificationListener;
    const WPARAM generation = nextGeneration++;
    HWND host;
    UINT message, accessMessage;
    std::atomic<bool> active{false};
    std::mutex mutex;
    NoticeSourceSettings sources;
    ToastRequests requests;
    std::map<uint32_t, Messenger> posted;
    Listener listener{nullptr};
    Listener::NotificationChanged_revoker subscription;

    State(HWND hwnd, UINT msg, UINT accessMsg, NoticeSourceSettings settings) : host(hwnd), message(msg), accessMessage(accessMsg), sources(settings) {}

    void Withdraw(uint32_t id)
    {
        requests.Cancel(id);
        if (posted.erase(id))
            PostOwned(host, message, generation, std::make_unique<Notice>(Notice{.source = L"windows", .externalId = id, .unread = false}));
    }

    void Stop()
    {
        std::lock_guard lock(mutex);
        if (!active.exchange(false))
            return;
        while (!posted.empty())
            Withdraw(posted.begin()->first);
        PostMessageW(host, accessMessage, 0, generation);
    }

    void CheckAccess()
    {
        if (!active)
            return;
        try {
            if (Listener::Current().GetAccessStatus() != Access::Allowed)
                Stop();
        } catch (const winrt::hresult_error& e) {
            Log(L"listener: permission check failed 0x%08X", unsigned(e.code()));
            Stop();
        }
    }

    // Do not block the host or serialize independent toasts behind a slow AppInfo lookup.
    static winrt::fire_and_forget Read(std::weak_ptr<State> weak, uint32_t id, uint64_t ticket)
    {
        co_await winrt::resume_background();
        auto self = weak.lock();
        if (!self || !self->active)
            co_return;
        std::unique_ptr<Notice> notice;
        try {
            // The UI apartment owns the subscription. Obtain a separate WinRT instance in the worker apartment.
            auto current = Listener::Current();
            if (current.GetAccessStatus() != Access::Allowed) {
                self->Stop();
                co_return;
            }
            if (auto un = current.GetNotification(id)) {
                Notice n = SenderOf(un);
                bool enabled;
                {
                    std::lock_guard lock(self->mutex);
                    enabled = self->active && NoticeSourceEnabled(n.source, MessengerOfNotice(n.source, n.app, n.appId), self->sources);
                }
                if (enabled) {
                    ReadText(un, n);
                    if (!n.title.empty() || !n.body.empty())
                        notice = std::make_unique<Notice>(std::move(n));
                }
            }
        } catch (const winrt::hresult_error& e) {
            Log(L"listener: notification unavailable 0x%08X", unsigned(e.code()));
            self->CheckAccess();
        }
        std::lock_guard lock(self->mutex);
        if (!self->active || !self->requests.Finish(id, ticket) || !notice)
            co_return;
        const auto messenger = MessengerOfNotice(notice->source, notice->app, notice->appId);
        if (NoticeSourceEnabled(notice->source, messenger, self->sources) && PostOwned(self->host, self->message, self->generation, std::move(notice)))
            self->posted[id] = messenger;
    }

    void Changed(const wun::UserNotificationChangedEventArgs& args)
    {
        try {
            const auto id = args.UserNotificationId();
            if (!id)
                return;
            std::lock_guard lock(mutex);
            if (!active)
                return;
            if (args.ChangeKind() == wun::UserNotificationChangedKind::Removed)
                Withdraw(id);
            else
                Read(weak_from_this(), id, requests.Begin(id));
        } catch (const winrt::hresult_error& e) {
            Log(L"listener: change failed 0x%08X", unsigned(e.code()));
            CheckAccess();
        }
    }

    // Started on the host STA. Permission prompts must run on that thread.
    static winrt::fire_and_forget Start(std::weak_ptr<State> weak)
    {
        try {
            UINT32 length = 0;
            if (GetCurrentPackageFullName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER) {
                Log(L"listener: real-time notifications require the optional installer identity");
                co_return;
            }
            auto current = Listener::Current();
            auto access = current.GetAccessStatus();
            if (access == Access::Unspecified)
                access = co_await current.RequestAccessAsync();
            auto self = weak.lock();
            if (!self || access != Access::Allowed)
                co_return;
            self->listener = current;
            self->subscription = current.NotificationChanged(winrt::auto_revoke, [weak](auto const&, const wun::UserNotificationChangedEventArgs& args) {
                if (auto state = weak.lock())
                    state->Changed(args);
            });
            self->active = true;
            PostMessageW(self->host, self->accessMessage, 1, self->generation);
        } catch (const winrt::hresult_error& e) {
            Log(L"listener: event subscription unavailable 0x%08X", unsigned(e.code()));
        }
    }
};

NotificationListener::NotificationListener(HWND host, UINT msg, UINT accessMsg, NoticeSourceSettings sources)
    : state_(std::make_shared<State>(host, msg, accessMsg, sources))
{
    State::Start(state_);
}

NotificationListener::~NotificationListener()
{
    state_->Stop();
    state_->subscription.revoke();
    state_->listener = nullptr;
}

void NotificationListener::SetSources(NoticeSourceSettings sources)
{
    std::lock_guard lock(state_->mutex);
    state_->sources = sources;
    for (auto it = state_->posted.begin(); it != state_->posted.end();) {
        const auto [id, messenger] = *it++;
        if (!NoticeSourceEnabled(L"windows", messenger, sources))
            state_->Withdraw(id);
    }
}

bool NotificationListener::AccessAllowed() const { return state_->active; }
bool NotificationListener::Owns(WPARAM generation) const { return generation == state_->generation; }
void NotificationListener::CheckAccess() { state_->CheckAccess(); }

} // namespace vitro
