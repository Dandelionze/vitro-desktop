#include "shell/app_menu_source.h"

#include "shell/process_integrity.h"

#include <algorithm>

namespace vitro {

namespace {

// What GetMenuItemInfo gives for item `pos`: its kind, state, command, submenu and text.
struct RawItem {
    UINT type = 0, state = 0, id = 0;
    HMENU sub = nullptr;
    std::wstring text;
};

std::optional<RawItem> ReadRaw(HMENU menu, int pos)
{
    MENUITEMINFOW mii{sizeof(mii)};
    mii.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
    if (!GetMenuItemInfoW(menu, UINT(pos), TRUE, &mii))
        return std::nullopt;
    RawItem raw{mii.fType, mii.fState, mii.wID, mii.hSubMenu, {}};
    if (mii.cch > 0 && mii.cch < 4096) {
        std::wstring text(size_t(mii.cch) + 1, L'\0');
        mii.dwTypeData = text.data();
        mii.cch += 1;
        if (GetMenuItemInfoW(menu, UINT(pos), TRUE, &mii)) {
            text.resize(mii.cch);
            raw.text = std::move(text);
        }
    }
    return raw;
}

// Told the menu opens, as the app's own bar tells it: it sets its items' state, or fills them in.
bool InitPopup(HWND window, HMENU popup, int index, UINT timeoutMs)
{
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(window, WM_INITMENUPOPUP, WPARAM(popup), MAKELPARAM(index, FALSE), SMTO_ABORTIFHUNG | SMTO_BLOCK, timeoutMs, &result) != 0;
}

void TrimSeparators(std::vector<AppMenuItem>& items)
{
    std::vector<AppMenuItem> kept;
    for (AppMenuItem& it : items) {
        const bool separator = it.text.empty();
        if (separator && (kept.empty() || kept.back().text.empty()))
            continue;
        kept.push_back(std::move(it));
    }
    while (!kept.empty() && kept.back().text.empty())
        kept.pop_back();
    items = std::move(kept);
}

std::vector<AppMenuItem> ReadItems(HWND window, HMENU menu, int depth, UINT timeoutMs)
{
    std::vector<AppMenuItem> items;
    const int count = GetMenuItemCount(menu);
    for (int pos = 0; pos < count; ++pos) {
        const std::optional<RawItem> raw = ReadRaw(menu, pos);
        if (!raw)
            continue;
        if (raw->type & MFT_SEPARATOR) {
            items.push_back({});
            continue;
        }
        if ((raw->type & MFT_BITMAP) || raw->text.empty())
            continue; // drawn by the app (owner-drawn, a bitmap): nothing to show for it
        const AppMenuText text = SplitAppMenuText(raw->text);
        if (text.label.empty())
            continue;
        AppMenuItem item{text.label, text.shortcut, raw->sub ? 0u : raw->id, (raw->state & MFS_CHECKED) != 0, (raw->state & MFS_DISABLED) != 0, {}};
        if (raw->sub) {
            if (depth <= 1)
                continue; // deeper than shown: left out rather than shown empty
            InitPopup(window, raw->sub, pos, timeoutMs);
            item.children = ReadItems(window, raw->sub, depth - 1, timeoutMs);
            if (item.children.empty())
                continue;
        }
        items.push_back(std::move(item));
    }
    TrimSeparators(items);
    return items;
}

} // namespace

AppMenuText SplitAppMenuText(const std::wstring& raw)
{
    AppMenuText out;
    const size_t tab = raw.find(L'\t');
    std::wstring label = raw.substr(0, tab);
    if (tab != std::wstring::npos) {
        out.shortcut = raw.substr(tab + 1);
        const size_t end = out.shortcut.find_last_not_of(L' ');
        out.shortcut.erase(end == std::wstring::npos ? 0 : end + 1);
    }
    // A mnemonic in brackets after the label, as East Asian menus write it: "保存(&S)" -> "保存",
    // "打开(&O)..." -> "打开...".
    if (const size_t open = label.rfind(L"(&"); open != std::wstring::npos && open + 3 < label.size() && label[open + 3] == L')') {
        const std::wstring rest = label.substr(open + 4);
        if (rest.find_first_not_of(L".\u2026") == std::wstring::npos) {
            size_t cut = open;
            while (cut > 0 && label[cut - 1] == L' ')
                --cut;
            label = label.substr(0, cut) + rest;
        }
    }
    for (size_t i = 0; i < label.size(); ++i) {
        if (label[i] != L'&')
            out.label += label[i];
        else if (i + 1 < label.size() && label[i + 1] == L'&')
            out.label += L'&', ++i; // "&&" is one "&"
    }
    return out;
}

std::vector<AppMenuTitle> ReadAppMenuTitles(HWND window, HMENU bar)
{
    std::vector<AppMenuTitle> titles;
    if (!window || !IsWindow(window) || (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD))
        return titles;
    if (WindowHasHigherIntegrity(window))
        return titles; // run as administrator: neither the menu's opening nor its commands would reach it (UIPI)
    if (!bar)
        bar = GetMenu(window);
    if (!bar || !IsMenu(bar))
        return titles;
    const int count = GetMenuItemCount(bar);
    for (int pos = 0; pos < count; ++pos) {
        const std::optional<RawItem> raw = ReadRaw(bar, pos);
        if (!raw || !raw->sub || (raw->type & (MFT_BITMAP | MFT_SEPARATOR)) || raw->text.empty())
            continue; // only titles that open a menu: not a maximized MDI child's icon or buttons
        const AppMenuText text = SplitAppMenuText(raw->text);
        if (!text.label.empty())
            titles.push_back({text.label, raw->sub, pos});
    }
    return titles;
}

std::optional<std::vector<AppMenuItem>> ReadAppMenuItems(HWND window, HMENU popup, int index, int depth, UINT timeoutMs)
{
    if (!window || !IsWindow(window) || !popup || !IsMenu(popup))
        return std::nullopt;
    if (!InitPopup(window, popup, index, timeoutMs))
        return std::nullopt; // hung, or out of reach (UIPI): its items' state would be a guess
    return ReadItems(window, popup, depth, timeoutMs);
}

bool RunAppMenuCommand(HWND window, UINT id)
{
    if (!window || !IsWindow(window) || id == 0)
        return false;
    SetForegroundWindow(window); // Vitro's menu had the foreground: the command's dialogs open over the app
    return PostMessageW(window, WM_COMMAND, MAKEWPARAM(id, 0), 0) != 0;
}

} // namespace vitro
