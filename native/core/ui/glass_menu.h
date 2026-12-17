// Vitro's context menus (D41): a short list on a piece of the bar's glass,
// in place of the system's menus. One at a time; it pops out of the point it
// was opened at, closes on a pick, Esc or a click elsewhere, and reports the
// pick afterwards. Rows: text, an optional icon or check mark, disabled
// rows, a header (an app's name), separators, and rows that open a submenu
// beside them (their children; nested as deep as given).
#pragma once

#include "motion.h"
#include "ui/surface.h"

#include <dwrite.h>
#include <winrt/base.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vitro {

struct MenuEntry {
    std::wstring text; // empty: a separator
    int id = 0;
    bool checked = false;
    bool disabled = false;
    bool header = false; // a title row (not a choice)
    IconImage icon;
    std::vector<MenuEntry> children; // any: a row that opens them as a submenu (its id is not picked)
    std::wstring shortcut;           // its keys ("Ctrl+S"), right-aligned and dimmed (an app's own menu)
};

struct AppMenuExtra {
    std::wstring label;
    std::function<void()> run;
    bool separatorBefore = false;
    bool keepOpen = false;
};

// Where the menu goes relative to the point it opens at (screen px): below,
// above, right or left of it, or centred along the bar's axis. It stays on the work area.
enum class MenuPlace { Below, BelowCentered, Above, AboveCentered, Right, RightCentered, Left, LeftCentered };

class GlassMenu {
    struct SubmenuKey { // only a menu makes a submenu
        explicit SubmenuKey() = default;
    };

public:
    explicit GlassMenu(HINSTANCE instance);
    // A submenu: not activatable, so the menu it came from keeps the keyboard and its foreground.
    GlassMenu(HINSTANCE instance, GlassMenu* parent, SubmenuKey);
    ~GlassMenu();
    GlassMenu(const GlassMenu&) = delete;
    GlassMenu& operator=(const GlassMenu&) = delete;

    // onPick runs after the menu closed, with the chosen entry's id (a submenu's
    // entries' too); onClosed runs when it closes either way (after onPick).
    void Open(std::vector<MenuEntry> entries, POINT at, MenuPlace place, std::function<void(int)> onPick, std::function<void()> onClosed = nullptr);
    // Updates an open menu's entries in place without replaying the popup animation.
    // Returns false if closed, replaced, or while a button press is in flight.
    bool UpdateEntries(uint64_t expectedSessionGen, std::vector<MenuEntry> entries);
    void Close();
    bool Visible() const { return surface_.Visible(); }
    HWND Hwnd() const { return surface_.Hwnd(); }
    uint64_t SessionGen() const { return sessionGen_; }
    bool Pressed() const { return pressed_ >= 0; }

private:
    void Reset(std::vector<MenuEntry> entries); // a new list: no hover, no scroll
    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    int RowAtDip(float x, float y) const;
    int RowAt(POINT pt) const; // entry index, -1 for none
    void Move(int step);           // keyboard selection
    void Pick(int index);          // a choice, or a submenu row opened
    void Choose(int id);           // the chain of menus closed, then onPick
    bool Key(WPARAM key);          // the open submenu's while it has the keyboard
    void OpenChild(int index, bool keyboard);
    void CloseChild();
    void HideTree();               // this one and its submenus, no callbacks (a submenu's own close)
    void ScheduleChild();          // after a short rest of the pointer: the submenu under it, or none
    void SettleChild();
    void RebuildRows(float widthDip);
    RECT ComputeRect(POINT at, MenuPlace place, D2D1_SIZE_F size, float scale) const;
    D2D1_SIZE_F Size(float scale) const;

    HINSTANCE instance_;
    GlassMenu* parent_ = nullptr;      // a submenu's
    std::unique_ptr<GlassMenu> child_; // the open submenu (kept for reuse)
    int childRow_ = -1;                // the row it opened from
    bool childKeys_ = false;           // the keyboard goes to it
    Surface surface_;
    mutable winrt::com_ptr<IDWriteFactory> dwrite_;
    std::vector<MenuEntry> entries_;
    std::vector<D2D1_RECT_F> rows_; // DIP, by entry
    std::function<void(int)> onPick_;
    std::function<void()> onClosed_;
    POINT anchor_{};
    MenuPlace place_ = MenuPlace::Below;
    uint64_t sessionGen_ = 0;
    int hover_ = -1, pressed_ = -1;
    float scroll_ = 0, contentH_ = 0, viewH_ = 0; // DIP: a menu taller than the work area scrolls
    bool tracking_ = false, marks_ = false, chevrons_ = false;
    bool shortcuts_ = false; // a column of keys right of the text
    std::map<int, motion::Follow> hoverAnim_;
};

} // namespace vitro
