// A standalone sparse-package experiment. No directory watch or notification database access.
#include <windows.h>
#include <appmodel.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

using namespace winrt::Windows::UI::Notifications;
using namespace winrt::Windows::UI::Notifications::Management;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr int count = 6;
struct Sample {
    Clock::time_point sent{}, event{}, ready{}, clearing{}, removed{};
    uint32_t id = 0;
};
struct Run {
    std::mutex mutex;
    std::array<Sample, count> samples{};
    std::wstring aumid;

    void OnChange(const UserNotificationListener& listener, const UserNotificationChangedEventArgs& args)
    {
        auto now = Clock::now();
        const auto id = args.UserNotificationId();
        if (args.ChangeKind() == UserNotificationChangedKind::Removed) {
            std::lock_guard lock(mutex);
            for (auto& s : samples)
                if (s.ready != Clock::time_point{} && s.id == id && s.removed == Clock::time_point{})
                    s.removed = now;
            return;
        }
        auto toast = listener.GetNotification(id);
        if (!toast || !toast.AppInfo() || toast.AppInfo().AppUserModelId() != aumid)
            return;
        auto binding = toast.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric());
        if (!binding)
            return;
        auto lines = binding.GetTextElements();
        if (!lines.Size())
            return;
        auto title = lines.GetAt(0).Text();
        std::lock_guard lock(mutex);
        for (int i = 0; i < count; ++i) {
            auto& s = samples[i];
            if (title == Title(i) && s.ready == Clock::time_point{}) {
                s.id = id;
                s.event = now;
                s.ready = Clock::now();
            }
        }
    }

    static std::wstring Title(int i) { return L"Vitro latency test " + std::to_wstring(i + 1); }
};

double Ms(Clock::time_point a, Clock::time_point b)
{
    return a == Clock::time_point{} || b == Clock::time_point{} || b < a ? -1 : std::chrono::duration<double, std::milli>(b - a).count();
}

int Send()
{
    std::array<Sample, count> samples{};
    auto notifier = ToastNotificationManager::CreateToastNotifier();
    printf("Notifier setting=%d\n", int(notifier.Setting()));
    if (notifier.Setting() != NotificationSetting::Enabled)
        return 12;
    auto history = ToastNotificationManager::History();
    const winrt::hstring group{L"VitroLatency"};
    auto cleanup = [&] { history.RemoveGroup(group); };
    try {
        for (int i = 0; i < count; ++i) {
            winrt::Windows::Data::Xml::Dom::XmlDocument doc;
            doc.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text>" + Run::Title(i) + L"</text></binding></visual></toast>");
            ToastNotification toast(doc);
            toast.Tag(winrt::to_hstring(i + 1));
            toast.Group(group);
            toast.ExpirationTime(winrt::clock::now() + 60s);
            samples[i].sent = Clock::now();
            notifier.Show(toast);
            std::this_thread::sleep_for(i == 0 ? 1500ms : 150ms);
        }
        std::this_thread::sleep_for(2s);
        for (int i = 0; i < count; ++i) {
            samples[i].clearing = Clock::now();
            history.Remove(winrt::to_hstring(i + 1), group);
            std::this_thread::sleep_for(150ms);
        }
        std::this_thread::sleep_for(2s);
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
    std::ofstream times("timing.txt");
    for (auto& s : samples)
        times << s.sent.time_since_epoch().count() << ' ' << s.clearing.time_since_epoch().count() << '\n';
    times.close();
    return times ? 0 : 14;
}

int Measure(const wchar_t* senderId)
{
    wchar_t appId[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
    UINT32 size = ARRAYSIZE(appId);
    LONG result = GetCurrentApplicationUserModelId(&size, appId);
    printf("GetCurrentApplicationUserModelId=%ld\n", result);
    if (result != ERROR_SUCCESS)
        return 10;
    if (std::wstring_view(appId).ends_with(L"!Sender"))
        return Send();
    if (!senderId || !std::wstring_view(senderId).ends_with(L"!Sender"))
        return 15;
    auto run = std::make_shared<Run>();
    run->aumid = senderId;
    auto listener = UserNotificationListener::Current();
    auto access = listener.GetAccessStatus();
    if (access == UserNotificationListenerAccessStatus::Unspecified) {
        puts("Waiting for Windows notification access");
        access = listener.RequestAccessAsync().get();
    }
    if (access != UserNotificationListenerAccessStatus::Allowed) {
        puts("Notification access not granted");
        return 11;
    }
    puts("Access allowed");
    auto events = listener.NotificationChanged(winrt::auto_revoke, [run](const UserNotificationListener& sender, const UserNotificationChangedEventArgs& e) {
        try {
            run->OnChange(sender, e);
        } catch (const winrt::hresult_error& err) {
            printf("Event lookup HRESULT 0x%08X\n", unsigned(err.code()));
        }
    });
    puts("NotificationChanged subscribed");
    STARTUPINFOW startup{sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(L".\\Sender\\Sender.exe", nullptr, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child)) {
        printf("Sender launch failed: %lu\n", GetLastError());
        return 16;
    }
    winrt::handle process{child.hProcess}, thread{child.hThread};
    DWORD exitCode = 0;
    if (WaitForSingleObject(process.get(), 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(), &exitCode) || exitCode != 0) {
        printf("Sender failed or timed out: %lu\n", exitCode);
        return 17;
    }
    // MSVC steady_clock uses the same system-wide performance counter for both processes.
    std::ifstream times("timing.txt");
    events.revoke();
    std::lock_guard lock(run->mutex);
    int received = 0, removed = 0;
    puts("sample,arrival_ms,content_ready_ms,removal_ms");
    for (int i = 0; i < count; ++i) {
        auto& s = run->samples[i];
        Clock::rep sent, clearing;
        if (!(times >> sent >> clearing))
            return 18;
        s.sent = Clock::time_point{Clock::duration{sent}};
        s.clearing = Clock::time_point{Clock::duration{clearing}};
        auto add = Ms(s.sent, s.event), ready = Ms(s.sent, s.ready), gone = Ms(s.clearing, s.removed);
        printf("%d,%.2f,%.2f,%.2f\n", i + 1, add, ready, gone);
        received += ready >= 0;
        removed += gone >= 0;
    }
    printf("Received %d/%d, removed %d/%d\n", received, count, removed, count);
    return received == count && removed == count ? 0 : 13;
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    try {
        return Measure(argc > 1 ? argv[1] : nullptr);
    } catch (const winrt::hresult_error& err) {
        printf("Probe HRESULT 0x%08X\n", unsigned(err.code()));
        return 1;
    }
}
