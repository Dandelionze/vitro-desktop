#include "shell/windows_search_service.h"

#include "localization.h"

#include <windows.h>
#include <winsvc.h>
#include <winrt/base.h>
#include <vector>

namespace vitro::filesearch {
namespace {
struct Service {
    SC_HANDLE handle = nullptr;
    explicit Service(DWORD access)
    {
        if (auto manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)) {
            handle = OpenServiceW(manager, L"WSearch", access);
            const DWORD error = GetLastError();
            CloseServiceHandle(manager);
            if (!handle)
                SetLastError(error);
        }
    }
    ~Service()
    {
        if (handle)
            CloseServiceHandle(handle);
    }
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;
};

bool SetStartup(SC_HANDLE service, DWORD mode)
{
    return ChangeServiceConfigW(service, SERVICE_NO_CHANGE, mode, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != FALSE;
}

DWORD StartSearch()
{
    Service service(SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG | SERVICE_START);
    if (!service.handle)
        return GetLastError();
    SERVICE_STATUS status{};
    if (!QueryServiceStatus(service.handle, &status))
        return GetLastError();
    if (status.dwCurrentState == SERVICE_RUNNING)
        return ERROR_SUCCESS;
    if (status.dwCurrentState != SERVICE_STOPPED)
        return ERROR_SERVICE_CANNOT_ACCEPT_CTRL;
    DWORD required = 0;
    QueryServiceConfigW(service.handle, nullptr, 0, &required);
    if (!required)
        return GetLastError();
    std::vector<BYTE> bytes(required);
    auto config = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(bytes.data());
    if (!QueryServiceConfigW(service.handle, config, required, &required))
        return GetLastError();
    const winrt::handle timer{CreateWaitableTimerW(nullptr, FALSE, nullptr)};
    if (!timer)
        return GetLastError();
    LARGE_INTEGER due{};
    due.QuadPart = -200 * 10000LL;
    if (!SetWaitableTimer(timer.get(), &due, 200, nullptr, nullptr, FALSE))
        return GetLastError();
    const bool disabled = config->dwStartType == SERVICE_DISABLED;
    if (disabled) {
        Service change(SERVICE_CHANGE_CONFIG);
        if (!change.handle || !SetStartup(change.handle, SERVICE_DEMAND_START))
            return GetLastError();
    }
    DWORD error = ERROR_SUCCESS;
    if (!StartServiceW(service.handle, 0, nullptr)) {
        error = GetLastError();
        if (error == ERROR_SERVICE_ALREADY_RUNNING)
            return ERROR_SUCCESS;
    }
    const auto deadline = GetTickCount64() + 15000;
    for (;;) {
        if (!QueryServiceStatus(service.handle, &status))
            return GetLastError();
        if (status.dwCurrentState == SERVICE_RUNNING)
            return ERROR_SUCCESS;
        if (status.dwCurrentState == SERVICE_STOPPED) {
            if (disabled) {
                Service change(SERVICE_CHANGE_CONFIG);
                if (!change.handle || !SetStartup(change.handle, SERVICE_DISABLED))
                    return GetLastError();
            }
            if (error)
                return error;
            return status.dwWin32ExitCode ? status.dwWin32ExitCode : ERROR_SERVICE_NOT_ACTIVE;
        }
        if (GetTickCount64() >= deadline)
            return ERROR_TIMEOUT;
        const auto wait = WaitForSingleObject(timer.get(), 1000);
        if (wait != WAIT_OBJECT_0)
            return wait == WAIT_FAILED ? GetLastError() : ERROR_TIMEOUT;
    }
}
} // namespace

WindowsSearchState WindowsSearchStatus()
{
    Service service(SERVICE_QUERY_STATUS);
    SERVICE_STATUS status{};
    if (!service.handle || !QueryServiceStatus(service.handle, &status))
        return WindowsSearchState::Unavailable;
    if (status.dwCurrentState == SERVICE_STOPPED)
        return WindowsSearchState::Stopped;
    return status.dwCurrentState == SERVICE_RUNNING ? WindowsSearchState::Running : WindowsSearchState::Unavailable;
}

// Standalone action only. Never run on search or when changing engine.
int ConfirmEnableWindowsSearch()
{
    if (MessageBoxW(
            nullptr,
            Tr(L"Start Windows Search? If disabled, its startup type will change to Manual. Indexing may increase disk use. The service stays on after Vitro exits."),
            L"Windows Search", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES)
        return ERROR_CANCELLED;
    const DWORD error = StartSearch();
    if (error) {
        const auto message = TrMessage(L"Could not confirm Windows Search is running (error {0}). Check Windows Services.", std::to_wstring(error));
        MessageBoxW(nullptr, message.c_str(), L"Windows Search", MB_ICONWARNING | MB_SETFOREGROUND);
        return int(error);
    }
    MessageBoxW(nullptr, Tr(L"Windows Search is running. Indexing may take time. Reopen Spotlight to search."), L"Windows Search",
                MB_ICONINFORMATION | MB_SETFOREGROUND);
    return 0;
}
} // namespace vitro::filesearch
