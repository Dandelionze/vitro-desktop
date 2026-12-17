#include "shell/folder_watch.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace vitro {

namespace {

struct TempWatchDir {
    std::filesystem::path root;

    explicit TempWatchDir(const wchar_t* tag)
    {
        root = std::filesystem::temp_directory_path() / (std::wstring(L"vitro-folder-watch-test-") + tag + L"-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root, ec);
    }

    ~TempWatchDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }

    TempWatchDir(const TempWatchDir&) = delete;
    TempWatchDir& operator=(const TempWatchDir&) = delete;
};

struct WatchNotifyWindow {
    HWND hwnd = nullptr;
    ATOM atom = 0;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    static constexpr UINT kMsg = WM_APP + 50;
    std::atomic<int> notifications{0};

    WatchNotifyWindow()
    {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = &Proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"VitroFolderWatchNotifyTest";
        atom = RegisterClassExW(&wc);
        hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
    }

    ~WatchNotifyWindow()
    {
        if (hwnd)
            DestroyWindow(hwnd);
        if (atom)
            UnregisterClassW(reinterpret_cast<LPCWSTR>(static_cast<ULONG_PTR>(atom)), instance);
    }

    WatchNotifyWindow(const WatchNotifyWindow&) = delete;
    WatchNotifyWindow& operator=(const WatchNotifyWindow&) = delete;

    void PumpFor(DWORD ms) const
    {
        const ULONGLONG deadline = GetTickCount64() + ms;
        for (;;) {
            MSG msg{};
            while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
                break;
            MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(std::min<ULONGLONG>(25, deadline - now)), QS_ALLINPUT);
        }
    }

private:
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        if (m == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(l);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<WatchNotifyWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self && m == kMsg) {
            self->notifications.fetch_add(1, std::memory_order_relaxed);
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
};

void WriteEmptyFile(const std::filesystem::path& p)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << "x";
}

} // namespace

TEST(FolderWatchTest, SortsItemsByKind)
{
    EXPECT_EQ(FolderItemKindOf(L"Steam.lnk", false), FolderItemKind::App);
    EXPECT_EQ(FolderItemKindOf(L"Site.URL", false), FolderItemKind::App);
    EXPECT_EQ(FolderItemKindOf(L"Report.docx", false), FolderItemKind::Document);
    EXPECT_EQ(FolderItemKindOf(L"Budget.et", false), FolderItemKind::Document);
    EXPECT_EQ(FolderItemKindOf(L"photo.HEIC", false), FolderItemKind::Picture);
    EXPECT_EQ(FolderItemKindOf(L"backup.7z", false), FolderItemKind::Archive);
    EXPECT_EQ(FolderItemKindOf(L"notes", false), FolderItemKind::Other);
    EXPECT_EQ(FolderItemKindOf(L"Projects.zip", true), FolderItemKind::Folder); // a folder whatever its name
}

TEST(FolderWatchTest, WorkerObservesTempDirectoryAndStopsCleanly)
{
    TempWatchDir tmp(L"worker");
    const std::filesystem::path dir1 = tmp.root / L"desk";
    std::filesystem::create_directories(dir1);
    WriteEmptyFile(dir1 / L"initial.txt");

    WatchNotifyWindow win;
    ASSERT_NE(win.hwnd, nullptr);
    {
        FolderWatch watch(win.hwnd, WatchNotifyWindow::kMsg, {dir1.wstring()});
        watch.SetActive(true, 32);

        const ULONGLONG readyDeadline = GetTickCount64() + 4000;
        while (!watch.Read() && GetTickCount64() < readyDeadline)
            win.PumpFor(20);
        ASSERT_TRUE(watch.Read());
        win.PumpFor(30);

        const int beforeNotes = win.notifications.load(std::memory_order_relaxed);
        WriteEmptyFile(dir1 / L"added.txt");
        const ULONGLONG changeDeadline = GetTickCount64() + 4000;
        bool foundAdded = false;
        while (GetTickCount64() < changeDeadline) {
            win.PumpFor(25);
            const std::vector<FolderItem> items = watch.Latest();
            if (std::ranges::any_of(items, [](const FolderItem& it) { return it.name == L"added.txt"; })) {
                foundAdded = true;
                break;
            }
        }
        EXPECT_TRUE(foundAdded);
        EXPECT_GT(win.notifications.load(std::memory_order_relaxed), beforeNotes);
        watch.SetActive(false, 32);
    }
}

TEST(FolderWatchTest, AnIconReadInTheMiddleIsAnnounced)
{
    // The owner reads the items only when told (WM_*): an icon read for an item in the middle of the
    // list, after the last one was already known, must still be announced, or it never shows.
    TempWatchDir tmp(L"announce");
    const std::filesystem::path dir = tmp.root / L"fence";
    std::filesystem::create_directories(dir);
    WriteEmptyFile(dir / L"a.txt");
    WriteEmptyFile(dir / L"c.txt");

    WatchNotifyWindow win;
    ASSERT_NE(win.hwnd, nullptr);
    FolderWatch watch(win.hwnd, WatchNotifyWindow::kMsg, {dir.wstring()});
    watch.SetActive(true, 32);
    auto seenAfterNotes = [&](DWORD ms) {
        // What the owner would have seen: the items as of the last notification in `ms`.
        std::vector<FolderItem> seen = watch.Latest();
        int notes = win.notifications.load();
        const ULONGLONG deadline = GetTickCount64() + ms;
        while (GetTickCount64() < deadline) {
            win.PumpFor(10);
            if (const int now = win.notifications.load(); now != notes) {
                notes = now;
                seen = watch.Latest();
            }
        }
        return seen;
    };
    std::vector<FolderItem> seen = seenAfterNotes(2500);
    ASSERT_EQ(seen.size(), 2u);
    ASSERT_TRUE(std::ranges::all_of(seen, [](const FolderItem& it) { return it.icon != nullptr; })) << "the first reading's icons";

    // Moved in whole, as a drop on a fence does: one change, in the middle of the list, after an item
    // whose icon is known already.
    WriteEmptyFile(tmp.root / L"b.txt");
    ASSERT_TRUE(MoveFileW((tmp.root / L"b.txt").c_str(), (dir / L"b.txt").c_str()));
    seen = seenAfterNotes(3000);
    const auto b = std::ranges::find_if(seen, [](const FolderItem& it) { return it.name == L"b.txt"; });
    ASSERT_NE(b, seen.end());
    EXPECT_NE(b->icon, nullptr) << "its icon was read but never announced";
    watch.SetActive(false, 32);
}

} // namespace vitro
