#include "settings.h"
#include "ui/desktop_widgets.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace vitro {

struct DesktopWidgetsTestAccess {
    static bool Enabled(const DesktopWidgets& dw) { return dw.enabled_; }
    static size_t WidgetCount(const DesktopWidgets& dw) { return dw.widgets_.size(); }
    static bool HasHooks(const DesktopWidgets& dw) { return dw.hook_ || dw.minHook_ || dw.showHook_ || dw.uncloakHook_; }
    static HWND Host(const DesktopWidgets& dw) { return dw.host_; }
};

namespace {

void PumpBriefStaMessages(DWORD ms)
{
    const ULONGLONG deadline = GetTickCount64() + ms;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            break;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(std::min<ULONGLONG>(20, deadline - now)), QS_ALLINPUT);
    }
}

} // namespace

TEST(DesktopWidgetsLifecycleTest, SetEnabledFalseStopsSourcesAndDestroysCleanly)
{
    const std::wstring dir = DataDirectory();
    if (dir.find(L"desktop_widgets_lifecycle") == std::wstring::npos)
        GTEST_SKIP() << "Requires isolated --development --data-dir desktop_widgets_lifecycle";

    const std::filesystem::path widgetsPath = std::filesystem::path(dir) / L"widgets.json";
    {
        std::ofstream f(widgetsPath, std::ios::binary | std::ios::trunc);
        f << R"({"widgets":[{"kind":"digital","size":"medium","col":0,"row":0},{"kind":"notes","size":"small","col":2,"row":0}]})";
        ASSERT_TRUE(f.good());
    }

    DesktopWidgets widgets(GetModuleHandleW(nullptr));
    ASSERT_NE(DesktopWidgetsTestAccess::Host(widgets), nullptr);

    widgets.SetEnabled(true);
    PumpBriefStaMessages(120);
    EXPECT_TRUE(DesktopWidgetsTestAccess::Enabled(widgets));
    EXPECT_EQ(DesktopWidgetsTestAccess::WidgetCount(widgets), 2u);
    EXPECT_TRUE(DesktopWidgetsTestAccess::HasHooks(widgets));

    widgets.SetEnabled(false);
    EXPECT_FALSE(DesktopWidgetsTestAccess::Enabled(widgets));
    EXPECT_EQ(DesktopWidgetsTestAccess::WidgetCount(widgets), 0u);
    EXPECT_FALSE(DesktopWidgetsTestAccess::HasHooks(widgets));
    // Calling SetEnabled(false) a second time must remain an idempotent no-op.
    widgets.SetEnabled(false);
    PumpBriefStaMessages(40);
}

} // namespace vitro
