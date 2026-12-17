#include "shell/update_checker.h"

#include "localization.h"
#include "log.h"
#include "settings.h"
#include "notice.h"
#include "win32_path.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Web.Http.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Security.Cryptography.Core.h>

#include <chrono>
#include <memory>
#include <optional>
#include <vector>
#include <cwctype>

namespace vitro {
namespace {
namespace json = winrt::Windows::Data::Json;
constexpr int64_t kIntervalSeconds = 6 * 60 * 60;
constexpr wchar_t kFeed[] = L"https://mind.11xy.cn/api/projects/vitro-desktop/update-check?current=";

std::wstring CurrentVersion()
{
    const std::wstring exe = ModulePath();
    DWORD unused = 0;
    std::vector<BYTE> data(GetFileVersionInfoSizeW(exe.c_str(), &unused));
    VS_FIXEDFILEINFO* info = nullptr;
    UINT size = 0;
    if (data.empty() || !GetFileVersionInfoW(exe.c_str(), 0, DWORD(data.size()), data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &size))
        throw winrt::hresult_error(E_FAIL, L"Missing application version");
    return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(info->dwFileVersionMS)) + L"." +
           std::to_wstring(HIWORD(info->dwFileVersionLS));
}

int64_t Now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

DWORD Delay(int64_t last, int64_t now)
{
    // A clock correction must not postpone checks indefinitely.
    return last > 0 && last <= now && now - last < kIntervalSeconds ? DWORD((kIntervalSeconds - (now - last)) * 1000) : 0;
}

std::wstring ExeDirectory()
{
    const std::wstring path = ModulePath();
    const size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

std::wstring UpdateCache()
{
    using namespace winrt::Windows::Security::Cryptography;
    const std::wstring directory = ExeDirectory();
    if (directory.empty())
        return {};
    int count = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, directory.data(), int(directory.size()), nullptr, 0, nullptr, nullptr, 0);
    std::wstring upper(size_t(count), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, directory.data(), int(directory.size()), upper.data(), count, nullptr, nullptr, 0);
    auto algorithm = Core::HashAlgorithmProvider::OpenAlgorithm(Core::HashAlgorithmNames::Sha256());
    std::wstring key =
        CryptographicBuffer::EncodeToHexString(algorithm.HashData(CryptographicBuffer::ConvertStringToBinary(upper, BinaryStringEncoding::Utf8))).c_str();
    key.resize(16);
    for (wchar_t& ch : key)
        ch = wchar_t(std::towupper(ch));
    std::wstring root = SettingsPath();
    root = root.substr(0, root.find_last_of(L'\\')) + L"\\Updates";
    CreateDirectoryW(root.c_str(), nullptr);
    root += L"\\" + key;
    CreateDirectoryW(root.c_str(), nullptr);
    return root;
}

// MindSet publishes browser download channels. Only the settings app resolves them, on demand.
bool CheckLatestRelease(HANDLE stop, const std::wstring& current, json::JsonObject& state)
{
    try {
        winrt::Windows::Web::Http::HttpClient http;
        http.DefaultRequestHeaders().UserAgent().TryParseAdd(L"Vitro-Desktop/1.0");
        http.DefaultRequestHeaders().Accept().TryParseAdd(L"application/json");
        auto request = http.GetStringAsync(winrt::Windows::Foundation::Uri(kFeed + current));
        const auto start = GetTickCount64();
        while (request.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
            if (WaitForSingleObject(stop, 100) == WAIT_OBJECT_0 || GetTickCount64() - start >= 15000) {
                request.Cancel();
                break;
            }
        }
        if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
            return false;
        auto release = json::JsonObject::Parse(request.GetResults());
        const bool available = release.GetNamedBoolean(L"has_update");
        const bool required = release.GetNamedBoolean(L"force");
        std::wstring tag;
        if (available || required) {
            tag = release.GetNamedString(L"latest_version", L"").c_str();
            if (tag.empty() && required)
                tag = release.GetNamedString(L"min_version", L"").c_str();
            if (tag.empty() || tag.size() > 50 ||
                tag.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-+") != std::wstring::npos)
                throw winrt::hresult_invalid_argument(L"Invalid MindSet release version");
        }
        state.SetNamedValue(L"latest", json::JsonValue::CreateStringValue(tag));
        state.SetNamedValue(L"required", json::JsonValue::CreateBooleanValue(required));
    } catch (const winrt::hresult_error& error) {
        // Keep the retry interval without extending the lifetime of an old download notice.
        state.SetNamedValue(L"latest", json::JsonValue::CreateStringValue(L""));
        Log(L"update: MindSet check failed (0x%08X); retry in 6 hours", unsigned(error.code().value));
    }
    return true;
}
} // namespace

UpdateChecker::UpdateChecker(HWND notify, UINT message, bool autoCheck)
    : notify_(notify),
      message_(message),
      stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
      cache_(UpdateCache()),
      autoCheck_(autoCheck)
{
    if (!stop_ || !wake_) {
        const DWORD err = GetLastError();
        if (wake_)
            CloseHandle(wake_);
        if (stop_)
            CloseHandle(stop_);
        winrt::throw_hresult(HRESULT_FROM_WIN32(err ? err : ERROR_OUTOFMEMORY));
    }
    PostMessageW(notify_, message_, 0, 0);
    worker_ = std::thread([this] { Run(); });
}

UpdateChecker::~UpdateChecker()
{
    if (stop_)
        SetEvent(stop_);
    if (worker_.joinable())
        worker_.join();
    if (wake_)
        CloseHandle(wake_);
    if (stop_)
        CloseHandle(stop_);
}

void UpdateChecker::SetAutoCheck(bool on)
{
    std::lock_guard lock(mutex_);
    if (autoCheck_ == on)
        return;
    autoCheck_ = on;
    PostMessageW(notify_, message_, 0, 0);
    SetEvent(wake_);
}

void UpdateChecker::OnPowerResume()
{
    std::lock_guard lock(mutex_);
    if (autoCheck_)
        SetEvent(wake_);
}

void UpdateChecker::Run()
{
    if (cache_.empty() || IsDevelopmentBuild())
        return;
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    try {
        const auto current = CurrentVersion();
        const std::wstring path = cache_ + L"\\mindset.json";
        json::JsonObject state;
        if (!json::JsonObject::TryParse(ReadTextFile(path), state) || state.GetNamedString(L"current", L"") != current)
            state = json::JsonObject();
        state.SetNamedValue(L"current", json::JsonValue::CreateStringValue(current));
        int64_t checked = int64_t(state.GetNamedNumber(L"checked", 0));
        const HANDLE handles[2] = {stop_, wake_};
        for (;;) {
            DWORD waitMs;
            {
                std::lock_guard lock(mutex_);
                waitMs = autoCheck_ ? Delay(checked, Now()) : INFINITE;
            }
            const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, waitMs);
            if (wait == WAIT_OBJECT_0 + 1)
                continue;
            if (wait != WAIT_TIMEOUT)
                break;
            {
                std::lock_guard lock(mutex_);
                if (!autoCheck_)
                    continue;
            }
            checked = Now();
            if (!CheckLatestRelease(stop_, current, state))
                break;
            state.SetNamedValue(L"checked", json::JsonValue::CreateNumberValue(double(checked)));
            if (!WriteTextFile(path, state.Stringify().c_str()))
                Log(L"update: could not save check state");
            PostMessageW(notify_, message_, 0, 0);
        }
    } catch (const winrt::hresult_error& error) {
        Log(L"update: checker stopped (0x%08X)", unsigned(error.code().value));
    }
    winrt::uninit_apartment();
}

void UpdateChecker::NotifyPrepared(const std::function<bool(std::optional<Notice> card, bool silent)>& show)
{
    bool enabled;
    {
        std::lock_guard lock(mutex_);
        enabled = autoCheck_;
    }
    if (!enabled || cache_.empty()) {
        (void)show(std::nullopt, false);
        return;
    }
    try {
        json::JsonObject state;
        if (!json::JsonObject::TryParse(ReadTextFile(cache_ + L"\\mindset.json"), state) || state.GetNamedString(L"current", L"") != CurrentVersion() ||
            state.GetNamedString(L"latest", L"").empty() || Delay(int64_t(state.GetNamedNumber(L"checked", 0)), Now()) == 0) {
            (void)show(std::nullopt, false);
            return;
        }
        const std::wstring tag = state.GetNamedString(L"latest").c_str();
        const bool silent = ReadTextFile(cache_ + L"\\mindset-notified.txt") == tag;
        pendingNotifiedTag_ = silent ? std::wstring{} : tag;
        Notice notice;
        notice.source = L"vitro-update";
        notice.externalId = 1; // one current update card, independent of ordinary notices
        notice.app = Tr(L"Vitro");
        notice.title = state.GetNamedBoolean(L"required", false) ? Tr(L"Update required") : Tr(L"Update available");
        notice.body = TrMessage(L"Version {0} is available. Open About for downloads.", tag.c_str());
        notice.action = state.GetNamedBoolean(L"required", false) ? L"settings:required-update" : L"settings:updates";
        (void)show(std::move(notice), silent);
    } catch (const winrt::hresult_error& error) {
        Log(L"update: could not read MindSet update (0x%08X)", unsigned(error.code().value));
    }
}

void UpdateChecker::AcknowledgePreparedUpdate()
{
    if (cache_.empty() || pendingNotifiedTag_.empty())
        return;
    const std::wstring tag = std::exchange(pendingNotifiedTag_, {});
    if (!WriteTextFile(cache_ + L"\\mindset-notified.txt", tag))
        Log(L"update: could not save the banner acknowledgement");
}
} // namespace vitro
