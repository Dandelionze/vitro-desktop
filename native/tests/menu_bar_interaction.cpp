#include "ui/menu_bar.h"
#include "shell/tray_model.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace vitro {

struct MenuBarTestAccess {
    static void ConfigureHiddenLayout(MenuBar& bar, const std::vector<std::wstring>& items, const std::wstring& ime = L"")
    {
        bar.on_ = true;
        bar.scale_ = 1.0f;
        bar.rect_ = RECT{-4000, -4000, -2720, -3976};
        bar.shownItems_ = items;
        bar.ime_ = ime;
        bar.clock_ = L"12:00";
        bar.surface_.Move(bar.rect_, true);
        bar.Layout();
    }

    static HWND Hwnd(const MenuBar& bar) { return bar.surface_.Hwnd(); }

    // The app in front with `menus`, laid out: the keys of the left and right entries.
    static std::pair<std::vector<MenuBar::Item>, std::vector<MenuBar::Item>> FrontWithMenus(MenuBar& bar, std::vector<std::wstring> menus)
    {
        bar.front_ = MenuBarApp{L"app", L"App", {}, nullptr, std::move(menus)};
        bar.Layout();
        return {std::vector<MenuBar::Item>(bar.items_.begin(), bar.items_.begin() + std::ptrdiff_t(bar.titleCount_)),
                std::vector<MenuBar::Item>(bar.items_.begin() + std::ptrdiff_t(bar.titleCount_), bar.items_.end())};
    }
    static float IslandGap() { return MenuBar::kIslandGap; }
    static int Pressed(const MenuBar& bar) { return bar.pressed_; }
    static bool TrayWanted(const MenuBar& bar) { return bar.trayWanted_; }
    static size_t InlineVisible(const MenuBar& bar) { return bar.inlineVisible_; }
    static bool InlineOverflow(const MenuBar& bar) { return bar.inlineOverflow_; }
    static void SnapInlineTrayOpen(MenuBar& bar)
    {
        bar.trayOpen_.value = bar.trayWanted_ ? 1.f : 0.f;
        bar.trayOpen_.moving = false;
        bar.Layout();
    }
    static void SendOutsideTrayClick(MenuBar& bar, POINT screenPt) { bar.OnTrayOutsideClick(screenPt); }

    static POINT ItemCenterScreen(const MenuBar& bar, const std::wstring& key)
    {
        for (const MenuBar::Item& it : bar.items_) {
            if (it.key == key) {
                const float cxDip = (it.left + it.right) * 0.5f;
                const float cyDip = 12.0f;
                return POINT{bar.rect_.left + static_cast<LONG>(std::lround(cxDip * bar.scale_)),
                             bar.rect_.top + static_cast<LONG>(std::lround(cyDip * bar.scale_))};
            }
        }
        return POINT{bar.rect_.left - 10, bar.rect_.top - 10};
    }

    static LPARAM ScreenToClientLParam(const MenuBar& bar, POINT screenPt)
    {
        const LONG x = screenPt.x - bar.rect_.left;
        const LONG y = screenPt.y - bar.rect_.top;
        return MAKELPARAM(x, y);
    }

    static void SetImeAndRelayout(MenuBar& bar, const std::wstring& ime)
    {
        bar.ime_ = ime;
        bar.Layout();
    }

    static void SetShownItemsAndRelayout(MenuBar& bar, const std::vector<std::wstring>& items)
    {
        bar.shownItems_ = items;
        bar.Layout();
    }

    static void CheckStatusSpacing(MenuBar& bar, float scale)
    {
        bar.rect_ = {0, 0, 1440, LONG(24 * scale)};
        bar.scale_ = scale;
        bar.shownItems_ = {L"ime", L"bluetooth", L"control"};
        bar.ime_ = L"a";
        bar.btPresent_ = true;
        // Equal canvases with different transparent insets and different aspect ratios.
        for (int width : {12, 6}) {
            std::vector<uint8_t> pixels(24 * 24 * 4);
            for (int y = 8; y < 16; ++y) {
                for (int x = 4; x < 4 + width; ++x) {
                    const int offset = (y * 24 + x) * 4;
                    pixels[offset + 2] = pixels[offset + 3] = 255;
                }
            }
            bar.apps_.emplace_back();
            bar.appIcons_.emplace_back(24, 24, std::move(pixels));
        }
        bar.SyncAppSlots();
        bar.Layout();
        ASSERT_EQ(bar.items_.size(), 5u);
        ASSERT_EQ(bar.slotBitmapCache_.size(), 2u);
        for (const auto& cache : bar.slotBitmapCache_) {
            EXPECT_FLOAT_EQ(cache.height, 13.5f);
            EXPECT_FALSE(cache.mask.Empty());
        }
        EXPECT_FLOAT_EQ(bar.slotBitmapCache_[0].width, 20.25f);
        EXPECT_FLOAT_EQ(bar.slotBitmapCache_[1].width, 10.125f);
        const float widths[] = {15, 7, 12, 10.125f, 20.25f};
        for (size_t i = 0; i < bar.items_.size(); ++i) {
            const auto& item = bar.items_[i];
            EXPECT_NEAR(item.right - item.left - widths[i], 16, 0.001f);
            if (i > 0)
                EXPECT_FLOAT_EQ(item.right, bar.items_[i - 1].left);
        }
        const auto initial = bar.items_;
        for (const auto* glyph : {L"\u4E2D", L"A", L"a", L"\u3042", L"\uAC00"}) {
            SetImeAndRelayout(bar, glyph);
            ASSERT_EQ(bar.items_.size(), initial.size());
            for (size_t i = 0; i < initial.size(); ++i) {
                EXPECT_EQ(bar.items_[i].key, initial[i].key);
                EXPECT_FLOAT_EQ(bar.items_[i].left, initial[i].left);
                EXPECT_FLOAT_EQ(bar.items_[i].right, initial[i].right);
            }
        }

        bar.shownItems_.emplace_back(L"clock");
        bar.clock_ = L"12:01";
        bar.Layout();
        const float start = bar.items_.back().left;
        bar.clock_ = L"12:08";
        bar.Layout();
        EXPECT_FLOAT_EQ(bar.items_.back().left, start);

        bar.shownItems_ = {L"clock", L"battery", L"weather"};
        bar.status_.battery = true;
        bar.status_.batteryPercent = 100;
        bar.weather_.ok = true;
        bar.weather_.temp = 11;
        bar.Layout();
        size_t labels = 0;
        for (const auto& item : bar.items_) {
            if (item.key == L"#clock" || item.key == L"#battery" || item.key == L"#weather") {
                EXPECT_FLOAT_EQ(item.label.size, 12);
                ++labels;
            }
        }
        EXPECT_EQ(labels, 3u);
    }

    static void SetHeightAndRelayout(MenuBar& bar, float height)
    {
        bar.height_ = height;
        bar.rect_ = RECT{bar.rect_.left, bar.rect_.top, bar.rect_.right, bar.rect_.top + LONG(std::lround(bar.WindowHeight() * bar.scale_))};
        for (auto& cache : bar.slotBitmapCache_)
            cache = {};
        bar.Layout();
    }

    static float TextPx(const MenuBar& bar) { return bar.TextPx(); }
    static float StatusTextPx(const MenuBar& bar) { return bar.StatusTextPx(); }
    static float MarkH(const MenuBar& bar) { return bar.MarkH(); }
    static float AppH(const MenuBar& bar) { return bar.AppH(); }

    static bool HasWeatherSource(const MenuBar& bar) { return bar.weatherSource_ != nullptr; }
    static bool HasRadioThread(const MenuBar& bar) { return bar.radioThread_.joinable(); }
    static void CallUpdateSources(MenuBar& bar) { bar.UpdateSources(); }
};

namespace {

struct CaptureStealerWindow {
    HWND hwnd = nullptr;
    ATOM atom = 0;
    HINSTANCE instance = GetModuleHandleW(nullptr);

    CaptureStealerWindow()
    {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = instance;
        wc.lpszClassName = L"VitroCaptureStealerTest";
        atom = RegisterClassExW(&wc);
        hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    }

    ~CaptureStealerWindow()
    {
        if (hwnd)
            DestroyWindow(hwnd);
        if (atom)
            UnregisterClassW(reinterpret_cast<LPCWSTR>(static_cast<ULONG_PTR>(atom)), instance);
    }

    CaptureStealerWindow(const CaptureStealerWindow&) = delete;
    CaptureStealerWindow& operator=(const CaptureStealerWindow&) = delete;
};

} // namespace

TEST(MenuBarInteractionTest, StatusSpacingFollowsVisibleBoundsAcrossScales)
{
    for (float scale : {1.f, 2.25f, 3.f}) {
        MenuBar bar(GetModuleHandleW(nullptr), {}, false);
        MenuBarTestAccess::CheckStatusSpacing(bar, scale);
    }
}

TEST(MenuBarInteractionTest, TemplateRemovesTileKeepsInteriorAndSource)
{
    // White ring on a green tile. Its middle must still show the glass.
    std::vector<uint8_t> pixels(16 * 16 * 4, 255);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            if (x < 3 || y < 4 || x >= 13 || y >= 12 || (x >= 6 && x < 10 && y >= 6 && y < 10))
                pixels[(y * 16 + x) * 4] = pixels[(y * 16 + x) * 4 + 2] = 0;
    const IconImage source(16, 16, pixels);
    const IconImage mask = MenuBarMask(source);
    EXPECT_EQ(source.Bytes(), pixels);
    ASSERT_EQ(mask.width, 10);
    ASSERT_EQ(mask.height, 8);
    EXPECT_EQ(mask.Bytes()[3], 255);
    EXPECT_EQ(mask.Bytes()[(4 * 10 + 5) * 4 + 3], 0);
}

TEST(MenuBarInteractionTest, TemplatePreservesSilhouettesAndTrimsPadding)
{
    EXPECT_TRUE(MenuBarMask({}).Empty());
    EXPECT_TRUE(MenuBarMask(IconImage(16, 16, std::vector<uint8_t>(16 * 16 * 4))).Empty());
    const IconImage white(8, 8, std::vector<uint8_t>(8 * 8 * 4, 255));
    const auto solid = MenuBarMask(white);
    ASSERT_FALSE(solid.Empty());
    EXPECT_EQ(solid.Bytes()[3], 255);
    std::vector<uint8_t> p(16 * 16 * 4);
    for (int i = 4; i < 12; ++i)
        p[(i * 16 + i) * 4 + 3] = 255;
    const auto diagonal = MenuBarMask(IconImage(16, 16, std::move(p)));
    ASSERT_EQ(diagonal.width, 8);
    ASSERT_EQ(diagonal.height, 8);
    EXPECT_EQ(diagonal.Bytes()[3], 255);
    EXPECT_EQ(diagonal.Bytes()[7], 0);
}

TEST(MenuBarInteractionTest, LeftClickSurvivesReleaseCaptureSynchronously)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    ASSERT_NE(MenuBarTestAccess::Hwnd(bar), nullptr);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"settings", L"clock"});

    int clockClicks = 0;
    bar.onClock = [&](RECT, RECT) { ++clockClicks; };

    const POINT clockPt = MenuBarTestAccess::ItemCenterScreen(bar, L"#clock");
    const LPARAM lp = MenuBarTestAccess::ScreenToClientLParam(bar, clockPt);
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONDOWN, MK_LBUTTON, lp);
    EXPECT_EQ(GetCapture(), MenuBarTestAccess::Hwnd(bar));
    EXPECT_GE(MenuBarTestAccess::Pressed(bar), 0);

    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONUP, 0, lp);
    EXPECT_EQ(clockClicks, 1);
    EXPECT_EQ(GetCapture(), nullptr);
    EXPECT_EQ(MenuBarTestAccess::Pressed(bar), -1);
}

TEST(MenuBarInteractionTest, ExternalCaptureLossCancelsPendingClick)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    ASSERT_NE(MenuBarTestAccess::Hwnd(bar), nullptr);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"settings", L"clock"});

    int clockClicks = 0;
    bar.onClock = [&](RECT, RECT) { ++clockClicks; };

    const POINT clockPt = MenuBarTestAccess::ItemCenterScreen(bar, L"#clock");
    const LPARAM lp = MenuBarTestAccess::ScreenToClientLParam(bar, clockPt);
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONDOWN, MK_LBUTTON, lp);
    ASSERT_EQ(GetCapture(), MenuBarTestAccess::Hwnd(bar));

    CaptureStealerWindow stealer;
    ASSERT_NE(stealer.hwnd, nullptr);
    SetCapture(stealer.hwnd);
    EXPECT_EQ(MenuBarTestAccess::Pressed(bar), -1);

    ReleaseCapture();
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONUP, 0, lp);
    EXPECT_EQ(clockClicks, 0);
}

TEST(MenuBarInteractionTest, RelayoutDuringCaptureRevalidatesShiftedAndRemovedItems)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    ASSERT_NE(MenuBarTestAccess::Hwnd(bar), nullptr);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"ime", L"clock"}, L"EN");

    int imeClicks = 0;
    bar.onIme = [&] { ++imeClicks; };

    const int beforePressed = MenuBarTestAccess::Pressed(bar);
    EXPECT_EQ(beforePressed, -1);
    const POINT oldImePt = MenuBarTestAccess::ItemCenterScreen(bar, L"#ime");
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONDOWN, MK_LBUTTON, MenuBarTestAccess::ScreenToClientLParam(bar, oldImePt));
    const int pressedBeforeShift = MenuBarTestAccess::Pressed(bar);
    ASSERT_GE(pressedBeforeShift, 0);

    // Insert a left-side item ("settings") and a right-side item ("control") so #ime changes both index and x-coordinate mid-press.
    MenuBarTestAccess::SetShownItemsAndRelayout(bar, {L"settings", L"control", L"ime", L"clock"});
    const int pressedAfterShift = MenuBarTestAccess::Pressed(bar);
    const POINT newImePt = MenuBarTestAccess::ItemCenterScreen(bar, L"#ime");
    EXPECT_NE(pressedAfterShift, pressedBeforeShift);
    EXPECT_NE(newImePt.x, oldImePt.x);

    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONUP, 0, MenuBarTestAccess::ScreenToClientLParam(bar, newImePt));
    EXPECT_EQ(imeClicks, 1);

    // Press #ime, then remove #ime during capture before releasing.
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONDOWN, MK_LBUTTON, MenuBarTestAccess::ScreenToClientLParam(bar, newImePt));
    EXPECT_GE(MenuBarTestAccess::Pressed(bar), 0);
    MenuBarTestAccess::SetImeAndRelayout(bar, L"");
    EXPECT_EQ(MenuBarTestAccess::Pressed(bar), -1);
    SendMessageW(MenuBarTestAccess::Hwnd(bar), WM_LBUTTONUP, 0, MenuBarTestAccess::ScreenToClientLParam(bar, newImePt));
    EXPECT_EQ(imeClicks, 1);
}

TEST(MenuBarInteractionTest, DestructorReleasesActiveCapture)
{
    HWND hwnd = nullptr;
    {
        MenuBar bar(GetModuleHandleW(nullptr));
        hwnd = MenuBarTestAccess::Hwnd(bar);
        ASSERT_NE(hwnd, nullptr);
        MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"clock"});
        const POINT clockPt = MenuBarTestAccess::ItemCenterScreen(bar, L"#clock");
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MenuBarTestAccess::ScreenToClientLParam(bar, clockPt));
        ASSERT_EQ(GetCapture(), hwnd);
    }
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(MenuBarInteractionTest, ResolveMenuBarDisplaysMatchesDockDisplayMode)
{
    auto* m1 = reinterpret_cast<HMONITOR>(uintptr_t(1));
    auto* m2 = reinterpret_cast<HMONITOR>(uintptr_t(2));
    auto* m3 = reinterpret_cast<HMONITOR>(uintptr_t(3));
    const std::vector<DisplayInfo> displays = {
        {m2, L"sec-left", RECT{-1920, 0, 0, 1080}, RECT{-1920, 0, 0, 1040}, false},
        {m1, L"primary", RECT{0, 0, 1920, 1080}, RECT{0, 0, 1920, 1040}, true},
        {m3, L"sec-right", RECT{1920, 0, 3840, 1080}, RECT{1920, 0, 3840, 1040}, false},
    };

    EXPECT_TRUE(ResolveMenuBarDisplays(false, displays, L"all", L"").empty());
    EXPECT_TRUE(ResolveMenuBarDisplays(true, {}, L"all", L"").empty());
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"primary", L"sec-left"), (std::vector<std::wstring>{L"primary"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"fixed", L"sec-left"), (std::vector<std::wstring>{L"sec-left"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"fixed", L"unplugged"), (std::vector<std::wstring>{L"primary"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"fixed", L""), (std::vector<std::wstring>{L"primary"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"all", L""), (std::vector<std::wstring>{L"primary", L"sec-left", L"sec-right"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, displays, L"follow", L""), (std::vector<std::wstring>{L"primary", L"sec-left", L"sec-right"}));

    const std::vector<DisplayInfo> single = {displays[1]};
    EXPECT_EQ(ResolveMenuBarDisplays(true, single, L"all", L""), (std::vector<std::wstring>{L"primary"}));
    EXPECT_EQ(ResolveMenuBarDisplays(true, single, L"follow", L""), (std::vector<std::wstring>{L"primary"}));
}

TEST(MenuBarInteractionTest, SecondaryMenuBarSkipsSourcesAndAcceptsPushedReadings)
{
    MenuBar secondary(GetModuleHandleW(nullptr), L"sec-display", false);
    EXPECT_EQ(secondary.DisplayOverride(), L"sec-display");
    EXPECT_FALSE(secondary.OwnsSources());
    MenuBarTestAccess::ConfigureHiddenLayout(secondary, {L"weather", L"bluetooth", L"clock"});
    MenuBarTestAccess::CallUpdateSources(secondary);
    EXPECT_FALSE(MenuBarTestAccess::HasWeatherSource(secondary));
    EXPECT_FALSE(MenuBarTestAccess::HasRadioThread(secondary));

    Weather w;
    w.ok = true;
    w.temp = 23.5f;
    w.code = 1;
    secondary.SetWeather(w);
    EXPECT_TRUE(secondary.CurrentWeather().ok);
    EXPECT_FLOAT_EQ(secondary.CurrentWeather().temp, 23.5f);

    secondary.SetRadio(true, true);
    EXPECT_TRUE(secondary.BtPresent());
    EXPECT_TRUE(secondary.BtOn());
}

TEST(MenuBarInkTest, VotesOnlyAcrossTheOccupiedRangeIncludingPartialCells)
{
    InkField field;
    EXPECT_FLOAT_EQ(field.DarkFraction(0, 10, 0.7f), 0.7f);
    field.w = 4;
    field.h = 2;
    field.cellX = 10;
    field.dark = {1, 1, 0, 0, 1, 0, 0, 0};
    EXPECT_FLOAT_EQ(field.DarkFraction(-5, 10, 0), 1);
    EXPECT_FLOAT_EQ(field.DarkFraction(5, 20, 0), 2.f / 3);
    EXPECT_FLOAT_EQ(field.DarkFraction(20, 48, 1), 0);
    EXPECT_FLOAT_EQ(field.DarkFraction(40, 48, 1), 1);
}

TEST(MenuBarInkTest, ReversingStatusFadeKeepsCurrentValueWithoutChangingPanelTiming)
{
    InkFade status{.durationMs = kStatusInkFadeMs};
    InkFade panel;
    for (auto* fade : {&status, &panel}) {
        fade->Target(0, 0);
        fade->Target(1, 10);
    }
    const float mid = status.Value(60);
    EXPECT_GT(mid, 0);
    EXPECT_LT(mid, 1);
    status.Target(0, 60);
    EXPECT_FLOAT_EQ(status.Value(60), mid);
    EXPECT_FALSE(status.Moving(60 + kStatusInkFadeMs));
    EXPECT_FLOAT_EQ(status.Value(60 + kStatusInkFadeMs), 0);
    EXPECT_TRUE(panel.Moving(60 + kStatusInkFadeMs));
}

TEST(MenuBarInteractionTest, AppMenusFitBeforeTheRightEntriesTheRestUnderMore)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    ASSERT_NE(MenuBarTestAccess::Hwnd(bar), nullptr);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"clock"}); // 1280 DIP wide
    auto [left, right] = MenuBarTestAccess::FrontWithMenus(bar, {L"File", L"Edit", L"View"});
    ASSERT_EQ(left.size(), 4u) << "the app's name, then its three menus";
    EXPECT_EQ(left[0].key, L"#front");
    EXPECT_EQ(left[1].key, L"#menu:0");
    EXPECT_EQ(left[3].key, L"#menu:2");
    EXPECT_FLOAT_EQ(left[1].left, left[0].right);

    std::vector<std::wstring> many;
    for (int i = 0; i < 60; ++i)
        many.push_back(L"Menu " + std::to_wstring(i));
    std::tie(left, right) = MenuBarTestAccess::FrontWithMenus(bar, many);
    ASSERT_FALSE(right.empty());
    ASSERT_GT(left.size(), 2u);
    EXPECT_EQ(left.back().key, L"#menu:more") << "what does not fit goes under »";
    EXPECT_LT(left.size(), many.size() + 2);
    float rightEdge = right.front().left;
    for (const auto& it : right)
        rightEdge = std::min(rightEdge, it.left);
    EXPECT_LE(left.back().right, rightEdge - MenuBarTestAccess::IslandGap()) << "never into the right island";

    std::tie(left, right) = MenuBarTestAccess::FrontWithMenus(bar, {});
    EXPECT_EQ(left.size(), 1u) << "no menus: the name alone";
}

TEST(MenuBarInteractionTest, HeightAdaptiveScalingGrowsTextAndIconsWithoutOverflow)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    ASSERT_NE(MenuBarTestAccess::Hwnd(bar), nullptr);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"clock", L"weather", L"sysmon", L"netspeed"});
    EXPECT_FLOAT_EQ(MenuBarTestAccess::TextPx(bar), 13.f);
    EXPECT_FLOAT_EQ(MenuBarTestAccess::StatusTextPx(bar), 12.f);
    EXPECT_FLOAT_EQ(MenuBarTestAccess::MarkH(bar), 12.f);

    MenuBarTestAccess::SetHeightAndRelayout(bar, 32.f);
    EXPECT_GT(MenuBarTestAccess::TextPx(bar), 14.f);
    EXPECT_LT(MenuBarTestAccess::TextPx(bar), 16.f);
    EXPECT_GT(MenuBarTestAccess::StatusTextPx(bar), 13.f);
    EXPECT_GT(MenuBarTestAccess::AppH(bar), 14.5f);

    MenuBarTestAccess::SetHeightAndRelayout(bar, 48.f);
    EXPECT_GT(MenuBarTestAccess::TextPx(bar), 17.5f);
    EXPECT_LE(MenuBarTestAccess::TextPx(bar), 19.f);
    EXPECT_GT(MenuBarTestAccess::MarkH(bar), 16.f);

    std::vector<std::wstring> many;
    for (int i = 0; i < 40; ++i)
        many.push_back(L"Menu " + std::to_wstring(i));
    auto [left, right] = MenuBarTestAccess::FrontWithMenus(bar, many);
    ASSERT_FALSE(right.empty());
    ASSERT_GT(left.size(), 1u);
    float rightEdge = right.front().left;
    for (const auto& it : right)
        rightEdge = std::min(rightEdge, it.left);
    EXPECT_LE(left.back().right, rightEdge - MenuBarTestAccess::IslandGap()) << "scaled menus still stay clear of the right island";
}

TEST(MenuBarStyleTest, IslandsAreTheDefaultLook)
{
    EXPECT_EQ(ParseMenuBarStyle(L"island"), MenuBarStyle::Island);
    EXPECT_EQ(ParseMenuBarStyle(L"light"), MenuBarStyle::Light);
    EXPECT_EQ(ParseMenuBarStyle(L"dark"), MenuBarStyle::Dark);
    EXPECT_EQ(ParseMenuBarStyle(L"transparent"), MenuBarStyle::Transparent);
    EXPECT_EQ(ParseMenuBarStyle(L"system"), MenuBarStyle::System);
    EXPECT_EQ(ParseMenuBarStyle(L""), MenuBarStyle::Island);
    EXPECT_EQ(ParseMenuBarStyle(L"bogus"), MenuBarStyle::Island);
}

TEST(MenuBarStyleTest, TrayStyleDefaultsToPopupAndComputesInlineBudget)
{
    EXPECT_EQ(ParseMenuBarTrayStyle(L"popup"), MenuBarTrayStyle::Popup);
    EXPECT_EQ(ParseMenuBarTrayStyle(L"inline"), MenuBarTrayStyle::Inline);
    EXPECT_EQ(ParseMenuBarTrayStyle(L""), MenuBarTrayStyle::Popup);
    EXPECT_EQ(ParseMenuBarTrayStyle(L"bogus"), MenuBarTrayStyle::Popup);

    const auto empty = ComputeInlineTrayBudget(0, 200.f, 26.f);
    EXPECT_EQ(empty.visible, 0u);
    EXPECT_FALSE(empty.overflow);

    const auto fits = ComputeInlineTrayBudget(4, 120.f, 26.f);
    EXPECT_EQ(fits.visible, 4u);
    EXPECT_FALSE(fits.overflow);

    const auto overflows = ComputeInlineTrayBudget(8, 120.f, 26.f); // floor(120/26)=4 slots -> 3 icons + 1 overflow `•••`
    EXPECT_EQ(overflows.visible, 3u);
    EXPECT_TRUE(overflows.overflow);

    const auto narrow = ComputeInlineTrayBudget(5, 20.f, 26.f);
    EXPECT_EQ(narrow.visible, 0u);
    EXPECT_TRUE(narrow.overflow);
}

TEST(MenuBarInteractionTest, TrayModesPopupFixedAndInlineClickLocked)
{
    MenuBar bar(GetModuleHandleW(nullptr));
    HWND hwnd = MenuBarTestAccess::Hwnd(bar);
    ASSERT_NE(hwnd, nullptr);

    std::vector<std::shared_ptr<const TrayIcon>> fakeIcons;
    for (int i = 0; i < 3; ++i) {
        auto icon = std::make_shared<TrayIcon>();
        icon->recordId = L"icon:" + std::to_wstring(i);
        icon->tip = L"App " + std::to_wstring(i);
        fakeIcons.push_back(icon);
    }
    int popupOpens = 0, menuOpens = 0;
    bool popupActive = false;
    bar.inlineTrayIcons = [&] { return fakeIcons; };
    bar.onTray = [&](RECT, RECT) { ++popupOpens; };
    bar.onTrayMenu = [&](POINT) { ++menuOpens; };
    bar.trayPopupVisible = [&] { return popupActive; };

    // Popup mode (default): hovering does not expand `#tray`; left click opens dropdown; right click opens mode menu.
    bar.SetTrayStyle(MenuBarTrayStyle::Popup);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"tray", L"clock"});
    const POINT trayPt = MenuBarTestAccess::ItemCenterScreen(bar, L"#tray");
    const LPARAM trayLParam = MenuBarTestAccess::ScreenToClientLParam(bar, trayPt);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, trayLParam);
    EXPECT_FALSE(MenuBarTestAccess::TrayWanted(bar));
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, trayLParam);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, trayLParam);
    EXPECT_EQ(popupOpens, 1);
    SendMessageW(hwnd, WM_RBUTTONUP, 0, trayLParam);
    EXPECT_EQ(menuOpens, 1);

    // Inline mode: hovering does NOT expand; clicking locks open; mouse leave keeps open; outside click collapses unless a tray menu is active.
    bar.SetTrayStyle(MenuBarTrayStyle::Inline);
    MenuBarTestAccess::ConfigureHiddenLayout(bar, {L"tray", L"clock"});
    const POINT inlinePt = MenuBarTestAccess::ItemCenterScreen(bar, L"#tray");
    const LPARAM inlineLParam = MenuBarTestAccess::ScreenToClientLParam(bar, inlinePt);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, inlineLParam);
    EXPECT_FALSE(MenuBarTestAccess::TrayWanted(bar)) << "hovering must not auto-expand inline tray";

    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, inlineLParam);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, inlineLParam);
    EXPECT_TRUE(MenuBarTestAccess::TrayWanted(bar)) << "clicking chevron locks inline tray open";
    EXPECT_EQ(MenuBarTestAccess::InlineVisible(bar), 3u);
    EXPECT_FALSE(MenuBarTestAccess::InlineOverflow(bar));
    MenuBarTestAccess::SnapInlineTrayOpen(bar);

    SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
    EXPECT_TRUE(MenuBarTestAccess::TrayWanted(bar)) << "leaving menu bar must not auto-collapse locked inline tray";

    popupActive = true;
    MenuBarTestAccess::SendOutsideTrayClick(bar, POINT{0, 0});
    EXPECT_TRUE(MenuBarTestAccess::TrayWanted(bar)) << "active tray context menu prevents outside-click collapse";

    popupActive = false;
    MenuBarTestAccess::SendOutsideTrayClick(bar, POINT{0, 0});
    EXPECT_FALSE(MenuBarTestAccess::TrayWanted(bar)) << "clicking outside collapses locked inline tray";
}

} // namespace vitro
