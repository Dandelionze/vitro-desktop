#include "shell/search_providers.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <string_view>

namespace vitro::filesearch {
using namespace winrt::Windows::Data::Json;

Reply ParseArke(std::string_view json)
{
    try {
        JsonObject response{nullptr};
        if (!JsonObject::TryParse(winrt::to_hstring(json), response) || response.GetNamedNumber(L"v", 0) != 1)
            return {};
        const auto hits = response.GetNamedArray(L"hits", nullptr);
        if (!hits || hits.Size() > kLimit)
            return {};
        Reply reply{Source::Arke};
        for (const auto& entry : hits) {
            const auto hit = entry.GetObject();
            const auto path = hit.GetNamedString(L"path");
            if (LocalPath(path))
                reply.items.push_back({std::wstring(path), hit.GetNamedBoolean(L"is_dir")});
        }
        reply.total = reply.items.size();
        return reply;
    } catch (const winrt::hresult_error&) {
        return {}; // Invalid or incompatible JSON, including a mismatched field type.
    }
}

namespace {
std::wstring RunningArke()
{
    // Arke's documented top-level window. Never search PATH or launch a new file manager.
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(FindWindowW(L"ArkeWindow", nullptr), &pid) || !pid)
        return {};
    winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    std::wstring exe(32768, L'\0');
    DWORD length = DWORD(exe.size());
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, exe.data(), &length))
        return {};
    exe.resize(length);
    const auto slash = exe.rfind(L'\\');
    if (slash == std::wstring::npos || _wcsicmp(exe.c_str() + slash + 1, L"arke.exe") != 0)
        return {};
    return exe;
}

struct Attributes {
    std::vector<std::byte> bytes;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    ~Attributes()
    {
        if (list)
            DeleteProcThreadAttributeList(list);
    }
    bool Set(HANDLE (&handles)[3])
    {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        bytes.resize(size);
        auto storage = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(bytes.data());
        if (!size || !InitializeProcThreadAttributeList(storage, 1, 0, &size))
            return false;
        list = storage;
        return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) != FALSE;
    }
};

Reply RunSearch(const std::wstring& exe, const std::string& input, const Cancelled& cancelled)
{
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    winrt::handle inRead, inWrite, outRead, outWrite;
    winrt::handle errors{CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr)};
    if (!errors || input.size() > 8192 || !CreatePipe(inRead.put(), inWrite.put(), &sa, 8192) || !CreatePipe(outRead.put(), outWrite.put(), &sa, 0))
        return {};
    HANDLE handles[] = {inRead.get(), outWrite.get(), errors.get()};
    Attributes attributes;
    if (!attributes.Set(handles))
        return {};
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.StartupInfo.wShowWindow = SW_HIDE;
    si.StartupInfo.hStdInput = inRead.get();
    si.StartupInfo.hStdOutput = outWrite.get();
    si.StartupInfo.hStdError = errors.get();
    si.lpAttributeList = attributes.list;
    // --api - keeps the search text out of the process command line.
    std::wstring command = L"\"" + exe + L"\" --api -";
    DWORD written = 0;
    if (!WriteFile(inWrite.get(), input.data(), DWORD(input.size()), &written, nullptr) || written != input.size())
        return {};
    inWrite.close();
    PROCESS_INFORMATION pi{};
    if (cancelled() || !CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr,
                                       &si.StartupInfo, &pi))
        return {};
    winrt::handle process{pi.hProcess}, thread{pi.hThread};
    outWrite.close();
    const ULONGLONG deadline = GetTickCount64() + 1200;
    std::string output;
    while (!cancelled() && GetTickCount64() < deadline && output.size() < 2 * 1024 * 1024) {
        DWORD available = 0;
        if (!PeekNamedPipe(outRead.get(), nullptr, 0, nullptr, &available, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE)
                return ParseArke(output);
            break;
        }
        if (available) {
            char chunk[8192];
            DWORD read = 0;
            if (!ReadFile(outRead.get(), chunk, std::min<DWORD>(available, sizeof(chunk)), &read, nullptr))
                break;
            output.append(chunk, read);
        } else {
            WaitForSingleObject(process.get(), 8);
        }
    }
    // Only the short-lived CLI child created above, never the user's Arke window.
    TerminateProcess(process.get(), ERROR_CANCELLED);
    return {};
}
} // namespace

Reply QueryArke(const std::wstring& text, const Cancelled& cancelled)
{
    // The CLI starts a process even when Arke's index is disabled. Back off only
    // after an unavailable response, never on zero hits or superseded input.
    static thread_local ULONGLONG retryAfter = 0;
    if (GetTickCount64() < retryAfter)
        return {};
    const auto exe = RunningArke();
    if (exe.empty() || cancelled())
        return {};
    JsonObject request;
    request.Insert(L"v", JsonValue::CreateNumberValue(1));
    request.Insert(L"cmd", JsonValue::CreateStringValue(L"search"));
    request.Insert(L"query", JsonValue::CreateStringValue(text));
    request.Insert(L"limit", JsonValue::CreateNumberValue(kLimit));
    auto result = RunSearch(exe, winrt::to_string(request.Stringify()) + "\n", cancelled);
    if (result.source == Source::Unavailable && !cancelled())
        retryAfter = GetTickCount64() + 3000;
    return result;
}
} // namespace vitro::filesearch
