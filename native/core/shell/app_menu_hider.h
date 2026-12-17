// Takes an app's own Win32 menu bar off its window while Vitro's menu bar shows it
// (menuBarHideAppMenus, experimental; dev_docs/05-menu-bar-islands.md §10), and puts it back.
// What is taken off is noted in a file (DataDirectory\hidden-menus.txt) until it is back, so the
// guard puts it back when Vitro ends without doing so (RestoreLeftoverAppMenus).
#pragma once

#include <windows.h>

#include <map>
#include <string>

namespace vitro {

class AppMenuHider {
public:
    explicit AppMenuHider(std::wstring statePath) : path_(std::move(statePath)) {}

    // `window`'s menu bar: the one taken off it, else the one it has (GetMenu).
    HMENU MenuOf(HWND window) const;
    // Takes `window`'s menu bar off it (again, if the app put one back); false if it has none or it
    // could not be taken off.
    bool Hide(HWND window);
    // Every menu bar taken off back on its window (those of windows still there without another one).
    void RestoreAll();
    bool Empty() const { return hidden_.empty(); }

private:
    void Save() const;
    std::wstring path_;
    std::map<HWND, HMENU> hidden_;
};

// The file's menus back on their windows: those a Vitro that ended without putting them back left.
// Returns how many went back; the file is removed.
int RestoreLeftoverAppMenus(const std::wstring& statePath);
std::wstring HiddenMenusPath(); // DataDirectory\hidden-menus.txt

} // namespace vitro
