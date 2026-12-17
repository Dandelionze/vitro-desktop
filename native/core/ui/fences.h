// Desktop fences (docs/FENCES.md): free boxes of glass on the desktop, each showing the folder it is
// bound to. A fence is made by drawing it on the desktop with the right button (fence_gesture), from
// the desktop's menu (shell/desktop_verb) or the bar's. They share the widgets' layer (DesktopWidgets::SetCompanions): just above the desktop,
// below normal windows, on the desktop during Show Desktop. Drag one by its title to move it (near
// a work area edge it docks there), by its border to resize it; a double click on the title rolls
// it up, on an item opens it; right-click the title for its menu. The layout is saved in
// %LOCALAPPDATA%\Vitro\fences.json (ui/fence_model). While the fences are off (Vitro quit, or
// turned off) the managed fences' items stand on the Desktop (shell/fence_return).
#pragma once

#include "shell/folder_watch.h"
#include "shell/fence_files.h"
#include "ui/desktop_widgets.h"
#include "ui/fence_gesture.h"
#include "ui/fence_model.h"
#include "ui/surface.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vitro {

class GlassMenu;

class DesktopFences {
public:
    explicit DesktopFences(HINSTANCE instance);
    ~DesktopFences();
    DesktopFences(const DesktopFences&) = delete;
    DesktopFences& operator=(const DesktopFences&) = delete;

    void SetEnabled(bool on);
    bool Enabled() const { return enabled_; }
    // fences.json was replaced (a snapshot restored): the fences as it says, their items left in their folders.
    void ReloadLayout();
    // The connected displays (their work areas and scales), as the widgets get them.
    void SetDisplays(std::vector<WidgetDisplay> displays);
    // The menu bars on screen now, one per display at most: a top fence's band stands in its row where
    // the bar is clear above the fence, else below it (FenceEdgeOf).
    void SetMenuBars(std::vector<FenceBarRow> rows);
    // A new fence with a folder of its own under %USERPROFILE%\Vitro Fences, near `at` (screen px),
    // or filling `r` (screen px; at least the smallest fence).
    void NewFence(POINT at);
    void NewFence(const RECT& r);
    // The fences' windows on screen now (the widgets' layer restacks them).
    std::vector<HWND> Windows() const;

    GlassMenu* menu = nullptr;          // a fence's menu (main's)
    DesktopWidgets* layer = nullptr;    // keeps the fences in the widgets' layer

    // A fence on screen (fence_internal.h), for the fences' own modules.
    struct Box;
    enum class Press { None, Title, Item, Blank, Grip };

private:
    static LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
    void Load();
    void Save() const;
    void Build(Box& b);
    void Place(Box& b);
    void PlaceAll();
    void Remove(Box& b);
    void HideAll(); // every fence's windows away, before they go
    // Remove Fence: a fence with a folder of its own that holds items asks what becomes of them
    // (put back on the Desktop, or to the Recycle Bin); its folder goes too. A mapped one just goes.
    void AskRemove(Box& b);
    bool Has(const Box* b) const;
    void ReadFolders(); // WM_FENCE_FOLDER: what a folder holds changed
    void SetFolder(Box& b, const std::wstring& folder, bool managed);
    void LayerChanged();

    const WidgetDisplay* DisplayOf(const std::wstring& id) const;
    const WidgetDisplay* DisplayAt(const RECT& r) const;
    float ScaleOf(const WidgetDisplay& d) const;

    // Input (fence_input.cpp).
    bool Message(Box& b, UINT m, WPARAM wp, LPARAM lp, LRESULT& r);
    bool OnWindowPosChanging(Box& b, WINDOWPOS* pos);
    void OnButtonDown(Box& b, POINT content);
    void OnMouseMove(Box& b, POINT content);
    void OnButtonUp(Box& b);
    void OnWheel(Box& b, int delta);
    bool OnSetCursor(Box& b);
    void Finish(Box& b, bool moved); // a move (docks near an edge) or a resize ends: clamp, save
    void Open(Box& b, size_t item);
    void Menu(Box& b, POINT screen);
    void PickFolder(Box& b);

    // Renaming (fence_rename.cpp): a field over the title; a fence with a folder of its own renames it too.
    static LRESULT CALLBACK RenameProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK RenameEditProc(HWND, UINT, WPARAM, LPARAM);
    void StartRename(Box& b);
    void EndRename(bool commit);
    void Rename(Box& b, const std::wstring& title);

    // Files in and out (fence_drop.cpp): dropped in, they move into the folder (shell/fence_files);
    // an item dragged out is the shell's to move.
    void AttachDrop(Box& b);
    void DetachDrop(Box& b);
    void DragOut(Box& b, size_t item);

    // Docked on an edge (fence_drawer.cpp).
    void Rebuild(Box& b);   // its windows again, of the kind its dock asks for (not from inside their own messages)
    void PlaceDrawer(Box& b); // the popup where its reveal puts it, the strip at the edge
    void DrawerTick();        // kDrawerTimer: the pointer at the edges
    void UpdateDrawerTimer();
    bool OuterEdge(const WidgetDisplay& d, const RECT& r, FenceDock dock) const; // no display beyond it
    const FenceBarRow* BarRowOf(const WidgetDisplay& d) const; // the menu bar on that display, or nullptr
    bool OnPeekMessage(Box& b, UINT m, WPARAM wp, LPARAM lp, LRESULT& r);
    void PaintPeek(Box& b, Canvas& c);
    // A frame of a docked fence's slide (from its Paint): its reveal stepped towards out or in.
    void StepReveal(Box& b, Canvas& c);

    // Painting (fence_paint.cpp).
    void Paint(Box& b, Canvas& c);
    void PaintBody(Box& b, Canvas& c, float w, float h); // the title band and the items, content DIP
    void PaintBand(Box& b, Canvas& c, const D2D1_RECT_F& band, bool divider);

    HINSTANCE instance_;
    bool oleReady_ = false; // drag and drop
    HWND host_ = nullptr; // timers, the folders' messages, the dialogs' owner
    bool enabled_ = false;
    std::vector<WidgetDisplay> displays_;
    std::vector<FenceBarRow> menuBars_;
    std::vector<std::unique_ptr<Box>> boxes_;
    FenceDrawGesture gesture_;
    FileTransfers transfers_; // files dropped in, moving
    HWND renameWnd_ = nullptr, renameEdit_ = nullptr;
    WNDPROC renameEditBase_ = nullptr;
    HFONT renameFont_ = nullptr;
    Box* renaming_ = nullptr;
    Box* menuBox_ = nullptr; // the fence whose menu is open (it stays out)
    bool drawerTimer_ = false;
};

// Fences that hold items while nothing shows them (Vitro ended without returning them, shell/fence_return):
// their managed fences' items go out to the Desktop. For the guard, and for fences turned off. COM on this thread.
void ReturnLeftoverFenceItems();

} // namespace vitro
