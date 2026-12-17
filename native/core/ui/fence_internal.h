// What the fences' modules (fences, fence_input, fence_paint) share: a fence on screen.
#pragma once

#include "ui/fences.h"

#include <oleidl.h>
#include <winrt/base.h>

#include <optional>
#include <string>
#include <vector>

namespace vitro {

struct DesktopFences::Box {
    Fence data;
    std::unique_ptr<Surface> surface;
    std::unique_ptr<FolderWatch> watch;  // the folder's items, read on its own thread
    std::vector<FolderItem> items;       // as last read
    std::vector<size_t> order;           // the items shown, in the fence's order (indices into items)
    bool read = false;                   // the first reading is in
    bool missing = false;                // the folder is not there
    float scroll = 0;                    // DIP the items are scrolled by
    std::optional<D2D1_POINT_2F> pointer; // over the fence, content DIP
    bool tracking = false;               // TrackMouseEvent asked for WM_MOUSELEAVE
    std::wstring selected;               // the item clicked last (its path)
    winrt::com_ptr<IDropTarget> dropTarget; // files dragged onto the fence (fence_drop.cpp)
    bool dropHover = false;                 // files that it would take are over it

    // Docked on an edge (fence_drawer.cpp): while out, the fence is a popup over every window;
    // while it hides, a strip of glass stays on the desktop at the edge.
    bool popup = false;            // `surface` is the drawer's popup, not a desktop layer
    std::unique_ptr<Surface> peek; // the strip
    FenceDrawer drawer;
    float reveal = 0, revealV = 0; // 0 hidden, 1 out; the spring's velocity
    double slideMs = 0;            // the slide's last frame (Canvas::now), 0 while still

    Press press = Press::None;
    int grips = 0;      // Press::Grip: the borders being dragged
    int pressItem = -1; // Press::Item
    bool moving = false; // the press became a move or a resize
    POINT downScreen{};
    RECT downRect{};
    DWORD lastClickMs = 0; // a double click: the same target again in time, near
    POINT lastClickAt{};
    int lastClickTarget = -2;
};

namespace fence_detail {

inline constexpr UINT WM_FENCE_FOLDER = WM_APP + 1;  // a folder's items changed (FolderWatch::Latest)
inline constexpr UINT WM_FENCE_REBUILD = WM_APP + 2; // lParam Box*: docked or undocked, its windows made again
inline constexpr UINT_PTR kDrawerTimer = 1;
inline constexpr UINT kDrawerIdleMs = 50; // the pointer watched at the edges
inline constexpr float kFenceRadius = 14;
inline constexpr float kFenceShadow = 14; // the surface's margin for its shadow
inline constexpr int kTitleTarget = -1, kBlankTarget = -3;

// The items of `b` in its order: folders first by name, or as its sort says.
void OrderItems(DesktopFences::Box& b);

} // namespace fence_detail

} // namespace vitro
