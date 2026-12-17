#include "shell/app_menu_hider.h"
#include "shell/app_menu_source.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace vitro {

namespace {

struct MenuWindow {
    HWND window = nullptr;
    HMENU bar = nullptr;
    MenuWindow()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VitroAppMenuHiderTest";
        RegisterClassW(&wc);
        const HMENU file = CreatePopupMenu();
        AppendMenuW(file, MF_STRING, 1, L"&Open");
        bar = CreateMenu();
        AppendMenuW(bar, MF_POPUP, UINT_PTR(file), L"&File");
        window = CreateWindowExW(0, wc.lpszClassName, L"app", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, nullptr, bar, wc.hInstance, nullptr);
    }
    ~MenuWindow() { DestroyWindow(window); }
};

std::wstring TempState()
{
    const auto path = std::filesystem::temp_directory_path() / (L"vitro-hidden-menus-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
    std::filesystem::remove(path);
    return path.wstring();
}

} // namespace

TEST(AppMenuHiderTest, TakesTheMenuOffAndPutsItBack)
{
    MenuWindow app;
    const std::wstring state = TempState();
    AppMenuHider hider(state);
    ASSERT_TRUE(hider.Hide(app.window));
    EXPECT_EQ(GetMenu(app.window), nullptr) << "off the window";
    EXPECT_EQ(hider.MenuOf(app.window), app.bar) << "still read from where it was kept";
    ASSERT_EQ(ReadAppMenuTitles(app.window, hider.MenuOf(app.window)).size(), 1u);
    EXPECT_TRUE(ReadAppMenuTitles(app.window).empty()) << "the window itself has none now";
    EXPECT_TRUE(std::filesystem::exists(state)) << "noted until it is back";
    EXPECT_TRUE(hider.Hide(app.window)) << "already off: nothing to do";

    hider.RestoreAll();
    EXPECT_EQ(GetMenu(app.window), app.bar);
    EXPECT_TRUE(hider.Empty());
    EXPECT_FALSE(std::filesystem::exists(state));
}

TEST(AppMenuHiderTest, AnVitroThatEndedLeavesThemForTheGuard)
{
    MenuWindow app;
    const std::wstring state = TempState();
    {
        AppMenuHider hider(state);
        ASSERT_TRUE(hider.Hide(app.window));
    } // it ends without RestoreAll
    EXPECT_EQ(GetMenu(app.window), nullptr);
    EXPECT_EQ(RestoreLeftoverAppMenus(state), 1);
    EXPECT_EQ(GetMenu(app.window), app.bar);
    EXPECT_FALSE(std::filesystem::exists(state));
    EXPECT_EQ(RestoreLeftoverAppMenus(state), 0) << "no file: nothing";
}

TEST(AppMenuHiderTest, NeverOverAMenuTheAppSetMeanwhile)
{
    MenuWindow app;
    const std::wstring state = TempState();
    AppMenuHider hider(state);
    ASSERT_TRUE(hider.Hide(app.window));
    const HMENU fresh = CreateMenu();
    SetMenu(app.window, fresh); // the app built a new one (a language change)
    hider.RestoreAll();
    EXPECT_EQ(GetMenu(app.window), fresh) << "the app's own new menu stays";
    EXPECT_FALSE(hider.Hide(nullptr));
}

} // namespace vitro
