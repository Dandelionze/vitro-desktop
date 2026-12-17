// Standalone test host for the real listener and the installer's sparse identity.
#include "notice.h"
#include "posted.h"
#include "shell/notification_listener.h"
#include <appmodel.h>
#include <shobjidl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>

#include <cstdio>
#include <cstdarg>
#include <string>

namespace vitro {
void Log(const wchar_t* format, ...)
{
    va_list args;
    va_start(args, format);
    vfwprintf(stderr, format, args);
    va_end(args);
    fputwc(L'\n', stderr);
}
} // namespace vitro

int main()
{
    using namespace winrt::Windows::UI::Notifications;
    using namespace vitro;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    wchar_t appId[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
    UINT32 size = ARRAYSIZE(appId);
    if (GetCurrentApplicationUserModelId(&size, appId) != ERROR_SUCCESS)
        return 10;
    SetCurrentProcessExplicitAppUserModelID(L"shiyi0x7f.Vitro.Desktop");
    auto window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!window)
        return 11;
    constexpr UINT notice = WM_APP + 5, access = WM_APP + 27;
    NotificationListener listener(window, notice, access, {.notifyListener = true});
    const auto start = GetTickCount64();
    ULONGLONG sent = 0, removed = 0;
    uint32_t seen = 0;
    MSG msg{};
    try {
        while (GetTickCount64() - start < 12000) {
            if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
                continue;
            }
            if (msg.hwnd == window && msg.message == access && msg.wParam && !sent) {
                winrt::Windows::Data::Xml::Dom::XmlDocument xml;
                xml.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text>Vitro event test</text></binding></visual></toast>");
                ToastNotification toast(xml);
                toast.Tag(L"VitroSync");
                toast.Group(L"VitroTest");
                toast.ExpirationTime(winrt::clock::now() + std::chrono::seconds(20));
                auto notifier = ToastNotificationManager::CreateToastNotifier(appId);
                sent = GetTickCount64();
                notifier.Show(toast);
            } else if (msg.hwnd == window && msg.message == notice) {
                auto item = TakePosted<Notice>(msg.lParam);
                if (!listener.Owns(msg.wParam))
                    return 12;
                if (item->unread && item->appId == appId && item->title == L"Vitro event test") {
                    seen = item->externalId;
                    removed = GetTickCount64();
                    printf("WM_NOTICE added in %llu ms\n", removed - sent);
                    ToastNotificationManager::History().Remove(L"VitroSync", L"VitroTest", appId);
                } else if (seen && !item->unread && item->externalId == seen) {
                    printf("WM_NOTICE removed in %llu ms\n", GetTickCount64() - removed);
                    return 0;
                }
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    } catch (const winrt::hresult_error& e) {
        printf("Notification smoke HRESULT 0x%08X\n", unsigned(e.code()));
        return 13;
    }
    printf("Timed out. Ready=%d sent=%d received=%d\n", listener.AccessAllowed(), sent != 0, seen != 0);
    return 14;
}
