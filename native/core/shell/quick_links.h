// Windows Win+X quick link menu items and their launch actions for the start logo right-click.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace vitro {

struct QuickLink {
    int id = 0; // 0 for separators and headers
    std::wstring text;
    bool header = false;
};

std::vector<QuickLink> QuickLinks();
void RunQuickLink(int id, HWND notifyHost = nullptr, UINT noticeMsg = 0);

// The quick links the menu bar's system menu offers, run as RunQuickLink runs them.
enum class SystemAction { WindowsSettings, Sleep, Restart, ShutDown, SignOut };
void RunSystemAction(SystemAction action, HWND notifyHost = nullptr, UINT noticeMsg = 0);

} // namespace vitro
