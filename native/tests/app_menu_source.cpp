#include "shell/app_menu_source.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace vitro {

namespace {

constexpr UINT kOpen = 101, kSave = 102, kWrap = 103, kRecent = 201;
UINT g_lastCommand = 0;
int g_inits = 0;

// The app: it greys out Save and checks Wrap only when their menus open, as many apps do.
LRESULT CALLBACK TestAppProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITMENUPOPUP) {
        ++g_inits;
        const HMENU popup = HMENU(w);
        EnableMenuItem(popup, kSave, MF_BYCOMMAND | MF_GRAYED);
        CheckMenuItem(popup, kWrap, MF_BYCOMMAND | MF_CHECKED);
        return 0;
    }
    if (m == WM_COMMAND) {
        g_lastCommand = LOWORD(w);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

struct TestApp {
    HWND window = nullptr;
    TestApp()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = TestAppProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VitroAppMenuSourceTest";
        RegisterClassW(&wc);
        const HMENU recent = CreatePopupMenu();
        AppendMenuW(recent, MF_STRING, kRecent, L"notes.md");
        const HMENU file = CreatePopupMenu();
        AppendMenuW(file, MF_STRING, kOpen, L"&Open...\tCtrl+O");
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr); // doubled: shown once
        AppendMenuW(file, MF_STRING, kSave, L"保存(&S)\tCtrl+S");
        AppendMenuW(file, MF_POPUP, UINT_PTR(recent), L"&Recent");
        AppendMenuW(file, MF_STRING | MF_OWNERDRAW, 300, nullptr); // drawn by the app: left out
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);                // trailing: trimmed
        const HMENU view = CreatePopupMenu();
        AppendMenuW(view, MF_STRING, kWrap, L"&Word Wrap");
        const HMENU bar = CreateMenu();
        AppendMenuW(bar, MF_POPUP, UINT_PTR(file), L"&File");
        AppendMenuW(bar, MF_STRING, 400, L"&Help"); // a title that opens nothing: not a title
        AppendMenuW(bar, MF_POPUP, UINT_PTR(view), L"&View");
        window = CreateWindowExW(0, wc.lpszClassName, L"app", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, nullptr, bar, wc.hInstance, nullptr);
    }
    ~TestApp() { DestroyWindow(window); }
};

} // namespace

TEST(AppMenuSourceTest, SplitsLabelsMnemonicsAndKeys)
{
    EXPECT_EQ(SplitAppMenuText(L"&Save\tCtrl+S").label, L"Save");
    EXPECT_EQ(SplitAppMenuText(L"&Save\tCtrl+S").shortcut, L"Ctrl+S");
    EXPECT_EQ(SplitAppMenuText(L"Save &As...").label, L"Save As...");
    EXPECT_EQ(SplitAppMenuText(L"Find && Replace").label, L"Find & Replace") << "a doubled & is one &";
    EXPECT_EQ(SplitAppMenuText(L"保存(&S)").label, L"保存") << "the bracketed mnemonic of East Asian menus";
    EXPECT_EQ(SplitAppMenuText(L"打开(&O)...\tCtrl+O").label, L"打开...");
    EXPECT_EQ(SplitAppMenuText(L"Zoom (&Z) in").label, L"Zoom (Z) in") << "brackets inside the label are text";
    EXPECT_EQ(SplitAppMenuText(L"Close\tAlt+F4  ").shortcut, L"Alt+F4");
    EXPECT_TRUE(SplitAppMenuText(L"Plain").shortcut.empty());
}

TEST(AppMenuSourceTest, ReadsTitlesThatOpenMenus)
{
    TestApp app;
    ASSERT_NE(app.window, nullptr);
    const std::vector<AppMenuTitle> titles = ReadAppMenuTitles(app.window);
    ASSERT_EQ(titles.size(), 2u);
    EXPECT_EQ(titles[0].text, L"File");
    EXPECT_EQ(titles[0].index, 0);
    EXPECT_EQ(titles[1].text, L"View");
    EXPECT_EQ(titles[1].index, 2);
    EXPECT_TRUE(ReadAppMenuTitles(nullptr).empty());
}

TEST(AppMenuSourceTest, ReadsItemsAfterTheAppPreparesThem)
{
    TestApp app;
    const std::vector<AppMenuTitle> titles = ReadAppMenuTitles(app.window);
    ASSERT_EQ(titles.size(), 2u);
    g_inits = 0;
    const auto items = ReadAppMenuItems(app.window, titles[0].popup, titles[0].index);
    ASSERT_TRUE(items.has_value());
    EXPECT_GE(g_inits, 2) << "the menu and its submenu were each told they open";
    ASSERT_EQ(items->size(), 4u) << "Open, one separator, Save, Recent: no doubled or trailing separator, no owner-drawn item";
    EXPECT_EQ((*items)[0].text, L"Open...");
    EXPECT_EQ((*items)[0].shortcut, L"Ctrl+O");
    EXPECT_EQ((*items)[0].id, kOpen);
    EXPECT_TRUE((*items)[1].text.empty());
    EXPECT_EQ((*items)[2].text, L"保存");
    EXPECT_TRUE((*items)[2].disabled) << "greyed out by the app as the menu opened";
    ASSERT_EQ((*items)[3].children.size(), 1u);
    EXPECT_EQ((*items)[3].id, 0u);
    EXPECT_EQ((*items)[3].children[0].id, kRecent);

    const auto view = ReadAppMenuItems(app.window, titles[1].popup, titles[1].index);
    ASSERT_TRUE(view.has_value());
    ASSERT_EQ(view->size(), 1u);
    EXPECT_TRUE((*view)[0].checked);
    EXPECT_FALSE(ReadAppMenuItems(app.window, nullptr, 0).has_value());
}

TEST(AppMenuSourceTest, RunsACommandAsTheAppsMenuWould)
{
    TestApp app;
    g_lastCommand = 0;
    ASSERT_TRUE(RunAppMenuCommand(app.window, kOpen));
    MSG msg;
    while (PeekMessageW(&msg, app.window, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);
    EXPECT_EQ(g_lastCommand, kOpen);
    EXPECT_FALSE(RunAppMenuCommand(app.window, 0));
    EXPECT_FALSE(RunAppMenuCommand(nullptr, kOpen));
}

} // namespace vitro
