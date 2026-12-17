#include "shell/folder_watch.h"

#include "shell/shell_icon.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cwctype>
#include <map>

namespace vitro {

namespace {

constexpr auto kLookMs = std::chrono::milliseconds(3000); // fallback when directory change watches fail
constexpr DWORD kDirSettleMs = 250;
// An icon that could not be read (a folder still being moved in) is tried again a few times.
constexpr DWORD kIconRetryMs = 1000;
constexpr int kIconRetries = 4;

DWORD WaitAndPumpSta(DWORD count, const HANDLE* handles, DWORD timeoutMs)
{
    auto pump = [] {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    };
    pump();
    const ULONGLONG deadline = timeoutMs == INFINITE ? 0 : (GetTickCount64() + timeoutMs);
    for (;;) {
        DWORD waitMs = INFINITE;
        if (timeoutMs != INFINITE) {
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
                return WAIT_TIMEOUT;
            waitMs = static_cast<DWORD>(deadline - now);
        }
        const DWORD r = MsgWaitForMultipleObjects(count, handles, FALSE, waitMs, QS_ALLINPUT);
        if (r != WAIT_OBJECT_0 + count)
            return r;
        pump();
    }
}

std::wstring Lower(std::wstring s)
{
    for (wchar_t& ch : s)
        ch = wchar_t(std::towlower(ch));
    return s;
}

// The folders' entries, by name as Explorer would show them: no hidden or system files (desktop.ini),
// earlier entries taking precedence for the same name.
std::vector<FolderItem> EnumerateDirs(const std::vector<std::wstring>& dirs)
{
    std::vector<FolderItem> out;
    std::map<std::wstring, bool> seen;
    for (const std::wstring& dir : dirs) {
        if (dir.empty())
            continue;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L".." || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                continue;
            const bool folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            FolderItem it;
            it.path = dir + L"\\" + name;
            it.kind = FolderItemKindOf(name, folder);
            it.name = name;
            const std::wstring lower = Lower(name);
            if (!folder && (lower.ends_with(L".lnk") || lower.ends_with(L".url")))
                it.name = name.substr(0, name.size() - 4);
            it.modified = (int64_t(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
            if (seen.emplace(Lower(it.name) + (folder ? L"/" : L""), true).second)
                out.push_back(std::move(it));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::ranges::sort(out, [](const FolderItem& a, const FolderItem& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) ==
               CSTR_LESS_THAN;
    });
    return out;
}

bool SameEntries(const std::vector<FolderItem>& a, const std::vector<FolderItem>& b)
{
    return std::ranges::equal(a, b, [](const FolderItem& x, const FolderItem& y) { return x.path == y.path && x.modified == y.modified; });
}

} // namespace

FolderItemKind FolderItemKindOf(const std::wstring& name, bool folder)
{
    if (folder)
        return FolderItemKind::Folder;
    const std::wstring lower = Lower(name);
    const size_t dot = lower.find_last_of(L'.');
    const std::wstring ext = dot == std::wstring::npos ? L"" : lower.substr(dot + 1);
    static constexpr std::array<const wchar_t*, 6> kApps{L"lnk", L"url", L"exe", L"appref-ms", L"website", L"msc"};
    static constexpr std::array<const wchar_t*, 14> kPictures{L"jpg",  L"jpeg", L"png",  L"gif", L"bmp", L"webp", L"heic",
                                                              L"heif", L"tif",  L"tiff", L"svg", L"ico", L"raw",  L"avif"};
    static constexpr std::array<const wchar_t*, 9> kArchives{L"zip", L"rar", L"7z", L"tar", L"gz", L"bz2", L"xz", L"iso", L"cab"};
    static constexpr std::array<const wchar_t*, 22> kDocuments{L"doc", L"docx",  L"xls",     L"xlsx", L"ppt",  L"pptx", L"pdf", L"txt",
                                                               L"md",  L"rtf",   L"csv",     L"wps",  L"et",   L"dps",  L"odt", L"ods",
                                                               L"odp", L"pages", L"numbers", L"key",  L"epub", L"xmind"};
    auto in = [&](const auto& list) { return std::ranges::any_of(list, [&](const wchar_t* e) { return ext == e; }); };
    if (in(kApps))
        return FolderItemKind::App;
    if (in(kPictures))
        return FolderItemKind::Picture;
    if (in(kArchives))
        return FolderItemKind::Archive;
    if (in(kDocuments))
        return FolderItemKind::Document;
    return FolderItemKind::Other;
}

FolderWatch::FolderWatch(HWND notify, UINT msg, std::vector<std::wstring> dirs)
    : notify_(notify),
      msg_(msg),
      dirs_(std::move(dirs)),
      wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
      thread_([this] { Run(); })
{
}

FolderWatch::~FolderWatch()
{
    {
        std::lock_guard g(mu_);
        stop_ = true;
    }
    if (wake_)
        SetEvent(wake_);
    if (thread_.joinable())
        thread_.join();
    if (wake_)
        CloseHandle(wake_);
}

void FolderWatch::SetActive(bool on, int px)
{
    {
        std::lock_guard g(mu_);
        if (active_ == on && px_ == px)
            return;
        active_ = on;
        if (px_ != px) {
            px_ = px;
            items_.clear(); // the icons again, at the new size
            read_ = false;
        }
    }
    if (wake_)
        SetEvent(wake_);
}

std::vector<FolderItem> FolderWatch::Latest() const
{
    std::lock_guard g(mu_);
    return items_;
}

bool FolderWatch::Read() const
{
    std::lock_guard g(mu_);
    return read_;
}

// Each item's icon, read here (the ones of an unchanged item kept from the last reading), shown as they come.
bool FolderWatch::ReadIcons(std::vector<FolderItem>& now, int px, std::map<std::wstring, std::shared_ptr<const IconImage>>& icons)
{
    bool complete = true;
    auto key = [px](const FolderItem& it) { return it.path + L"|" + std::to_wstring(it.modified) + L"|" + std::to_wstring(px); };
    for (FolderItem& it : now)
        if (auto found = icons.find(key(it)); found != icons.end())
            it.icon = found->second;
    {
        std::lock_guard g(mu_);
        items_ = now; // the names first: the widget lays itself out
        read_ = true;
    }
    PostMessageW(notify_, msg_, 0, 0);
    std::map<std::wstring, std::shared_ptr<const IconImage>> kept;
    bool unannounced = false; // icons read since the owner was last told
    for (size_t i = 0; i < now.size(); ++i) {
        FolderItem& it = now[i];
        const bool missing = !it.icon;
        if (missing) {
            IconImage image;
            if (LoadShellImage(it.path, px, image, it.kind == FolderItemKind::Picture))
                it.icon = std::make_shared<const IconImage>(std::move(image));
            else
                complete = false;
        }
        if (it.icon)
            kept[key(it)] = it.icon;
        {
            std::lock_guard g(mu_);
            if (stop_ || px_ != px)
                return true; // read again from the start

            if (i < items_.size() && items_[i].path == it.path)
                items_[i].icon = it.icon;
        }
        unannounced = unannounced || (missing && it.icon);
        if (unannounced && i % 6 == 5) {
            PostMessageW(notify_, msg_, 0, 0); // a few at a time while many are read
            unannounced = false;
        }
    }
    // The last of them, wherever they are in the list (one dropped in the middle, the last item's
    // icon known already, was never told of).
    if (unannounced)
        PostMessageW(notify_, msg_, 0, 0);
    icons = std::move(kept);
    return complete;
}

void FolderWatch::Run()
{
    if (!wake_)
        return;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const std::vector<std::wstring>& dirs = dirs_;
    std::map<std::wstring, std::shared_ptr<const IconImage>> icons; // by path, time and size: read once
    std::vector<HANDLE> watches;
    int iconTries = 0; // the readings since some icon could not be read
    constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
    for (;;) {
        int px = 0;
        bool active = false;
        {
            std::lock_guard lock(mu_);
            if (stop_)
                break;
            active = active_;
            px = px_;
        }
        if (!active) {
            std::ranges::for_each(watches, FindCloseChangeNotification);
            watches.clear();
            if (WaitAndPumpSta(1, &wake_, INFINITE) == WAIT_FAILED)
                break;
            continue;
        }
        if (watches.empty()) {
            for (const std::wstring& dir : dirs)
                watches.push_back(FindFirstChangeNotificationW(dir.c_str(), FALSE, kFilter));
            std::erase(watches, INVALID_HANDLE_VALUE);
        }
        std::vector<FolderItem> now = EnumerateDirs(dirs);
        bool changed = false;
        {
            std::lock_guard g(mu_);
            changed = !stop_ && (!read_ || !SameEntries(now, items_));
        }
        if (changed || (iconTries > 0 && iconTries <= kIconRetries)) {
            if (changed)
                iconTries = 0;
            iconTries = ReadIcons(now, px, icons) ? 0 : iconTries + 1;
        }
        {
            std::lock_guard g(mu_);
            if (stop_)
                break;
            if (!active_)
                continue;
        }
        std::vector<HANDLE> waits{wake_};
        waits.insert(waits.end(), watches.begin(), watches.end());
        DWORD timeoutMs = (!watches.empty() && watches.size() == dirs.size()) ? INFINITE : static_cast<DWORD>(kLookMs.count());
        if (iconTries > 0 && iconTries <= kIconRetries)
            timeoutMs = std::min(timeoutMs, kIconRetryMs);
        const DWORD r = WaitAndPumpSta(static_cast<DWORD>(waits.size()), waits.data(), timeoutMs);
        if (r == WAIT_FAILED)
            break;
        if (r == WAIT_OBJECT_0 || r == WAIT_TIMEOUT)
            continue;
        WaitAndPumpSta(1, &wake_, kDirSettleMs);
        std::erase_if(watches, [](HANDLE h) {
            bool broken = false;
            while (!broken && WaitForSingleObject(h, 0) == WAIT_OBJECT_0)
                broken = !FindNextChangeNotification(h);
            return broken && (FindCloseChangeNotification(h), true);
        });
    }
    std::ranges::for_each(watches, FindCloseChangeNotification);
    if (SUCCEEDED(com))
        CoUninitialize();
}

} // namespace vitro
