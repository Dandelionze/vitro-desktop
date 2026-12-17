// An app's own Win32 menu bar (GetMenu), read across processes for the menu bar's left island
// (dev_docs/05-menu-bar-islands.md §7): its top-level titles at once, a title's items when it opens
// (after WM_INITMENUPOPUP, so the app has set what is checked, greyed out or there), and an item
// run as the app's menu would run it (WM_COMMAND). Apps without one (UWP, WinUI, Electron, Chrome,
// Office's ribbon) give nothing; the app's own menu stays where it is.
#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

namespace vitro {

struct AppMenuItem {
    std::wstring text;     // empty: a separator
    std::wstring shortcut; // what follows the tab ("Ctrl+S"), empty if none
    UINT id = 0;           // the command (WM_COMMAND), 0 for a submenu
    bool checked = false;
    bool disabled = false;
    std::vector<AppMenuItem> children; // a submenu's items
};

struct AppMenuTitle {
    std::wstring text;
    HMENU popup = nullptr; // its items: ReadAppMenuItems
    int index = 0;         // its position in the menu bar (WM_INITMENUPOPUP's)
};

// A menu item's text as the app wrote it: the label without its mnemonic ("&Save", "保存(&S)") and
// the keys after its tab. "&&" stays one "&".
struct AppMenuText {
    std::wstring label, shortcut;
};
AppMenuText SplitAppMenuText(const std::wstring& raw);

// The top-level titles of `window`'s menu bar (the window owning it: a top-level window, not a
// child): empty when it has none, or none that is text (an MDI child's icon and buttons are left out),
// or when the window runs at a higher integrity level tha Vitro (as administrator): its menu could
// neither be prepared nor run from here.
// `bar`: the window's menu bar if not its own now (one AppMenuHider took off it).
std::vector<AppMenuTitle> ReadAppMenuTitles(HWND window, HMENU bar = nullptr);

// The items under `popup` (a title's, at `index` in the bar), submenus `depth` deep. The app is first
// told the menu opens (WM_INITMENUPOPUP, `timeoutMs` at most): nullopt when it does not answer in time
// or the message cannot reach it (a window of a higher integrity level). Separators are trimmed and
// never doubled; items drawn by the app with no text of their own are left out.
std::optional<std::vector<AppMenuItem>> ReadAppMenuItems(HWND window, HMENU popup, int index, int depth = 3, UINT timeoutMs = 250);

// Runs command `id` of `window`'s menu: the window is brought back to the front, then sent the
// command as its own menu sends it. False if the window is gone or the command cannot be posted.
bool RunAppMenuCommand(HWND window, UINT id);

} // namespace vitro
