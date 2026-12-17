#include "shell/app_menu_hider.h"

#include "log.h"
#include "settings.h"

#include <cstdint>
#include <fstream>

namespace vitro {

namespace {

// Back on its window if both are still there and the app has not set another menu meanwhile.
bool PutBack(HWND window, HMENU menu)
{
    if (!IsWindow(window) || !IsMenu(menu) || GetMenu(window))
        return false;
    return SetMenu(window, menu) != FALSE;
}

} // namespace

std::wstring HiddenMenusPath() { return DataDirectory() + L"\\hidden-menus.txt"; }

HMENU AppMenuHider::MenuOf(HWND window) const
{
    if (const auto it = hidden_.find(window); it != hidden_.end() && IsMenu(it->second))
        return it->second;
    return GetMenu(window);
}

bool AppMenuHider::Hide(HWND window)
{
    std::erase_if(hidden_, [](const auto& entry) { return !IsWindow(entry.first) || !IsMenu(entry.second); });
    const HMENU menu = GetMenu(window);
    if (!menu)
        return hidden_.contains(window); // already off
    if (!SetMenu(window, nullptr)) {
        Log(L"menubar: could not take the menu off window %p (error %lu)", static_cast<void*>(window), GetLastError());
        return false;
    }
    hidden_[window] = menu; // the app's new one, if it set one after we took the last off
    Save();
    return true;
}

void AppMenuHider::RestoreAll()
{
    if (hidden_.empty())
        return;
    int back = 0;
    for (const auto& [window, menu] : hidden_)
        back += PutBack(window, menu) ? 1 : 0;
    Log(L"menubar: %d of %zu app menu bar(s) put back", back, hidden_.size());
    hidden_.clear();
    Save();
}

void AppMenuHider::Save() const
{
    if (hidden_.empty()) {
        DeleteFileW(path_.c_str());
        return;
    }
    std::wofstream out(path_, std::ios::trunc);
    for (const auto& [window, menu] : hidden_)
        out << reinterpret_cast<uintptr_t>(window) << L' ' << reinterpret_cast<uintptr_t>(menu) << L'\n';
}

int RestoreLeftoverAppMenus(const std::wstring& statePath)
{
    std::wifstream in(statePath);
    if (!in)
        return 0;
    int back = 0;
    uintptr_t window = 0, menu = 0;
    while (in >> window >> menu)
        back += PutBack(reinterpret_cast<HWND>(window), reinterpret_cast<HMENU>(menu)) ? 1 : 0;
    in.close();
    DeleteFileW(statePath.c_str());
    if (back > 0)
        Log(L"menubar: %d app menu bar(s) left off by an earlier Vitro put back", back);
    return back;
}

} // namespace vitro
