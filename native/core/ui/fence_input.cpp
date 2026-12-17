#include "ui/fence_internal.h"

#include "shell/shell_launch.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace vitro {

using namespace fence_detail;

namespace {

D2D1_POINT_2F Dip(const Surface& s, POINT content) { return D2D1::Point2F(float(content.x) / s.Scale(), float(content.y) / s.Scale()); }

D2D1_SIZE_F SizeDip(const Surface& s)
{
    const RECT r = s.Rect();
    return D2D1::SizeF(float(r.right - r.left) / s.Scale(), float(r.bottom - r.top) / s.Scale());
}

LPCWSTR GripCursor(int grips)
{
    const bool h = grips & (kGripLeft | kGripRight), v = grips & (kGripTop | kGripBottom);
    if (h && v)
        return ((grips & kGripLeft) != 0) == ((grips & kGripTop) != 0) ? IDC_SIZENWSE : IDC_SIZENESW;
    return h ? IDC_SIZEWE : IDC_SIZENS;
}

} // namespace

bool DesktopFences::Message(Box& b, UINT m, WPARAM wp, LPARAM lp, LRESULT& r)
{
    switch (m) {
    case WM_MOUSEACTIVATE: r = MA_NOACTIVATE; return true; // as the widgets: never the foreground
    case WM_WINDOWPOSCHANGING: return OnWindowPosChanging(b, reinterpret_cast<WINDOWPOS*>(lp));
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) { // Win+D and friends: the layer puts it back
            LayerChanged();
            r = 0;
            return true;
        }
        return false;
    case WM_SHOWWINDOW:
    case WM_SIZE:
        if (m == WM_SHOWWINDOW ? !wp : wp == SIZE_MINIMIZED)
            LayerChanged();
        return false;
    case WM_SETCURSOR: return OnSetCursor(b);
    case WM_LBUTTONDOWN: OnButtonDown(b, POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return true;
    case WM_MOUSEMOVE: OnMouseMove(b, POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return true;
    case WM_LBUTTONUP: OnButtonUp(b); return true;
    case WM_CAPTURECHANGED:
        if (b.press != Press::None)
            OnButtonUp(b); // capture taken away mid-press: end it where it is
        return false;
    case WM_MOUSEWHEEL: OnWheel(b, GET_WHEEL_DELTA_WPARAM(wp)); return true;
    case WM_MOUSELEAVE:
        b.tracking = false;
        if (b.pointer) {
            b.pointer.reset();
            b.surface->Invalidate();
        }
        return true;
    case WM_RBUTTONDOWN:
    case WM_LBUTTONDBLCLK: return true;
    case WM_RBUTTONUP: {
        POINT p;
        GetCursorPos(&p);
        Menu(b, p);
        return true;
    }
    default: return false;
    }
}

bool DesktopFences::OnWindowPosChanging(Box& b, WINDOWPOS* pos)
{
    if (!pos)
        return false;
    if (enabled_ && b.surface && b.surface->Visible() && (pos->flags & SWP_HIDEWINDOW)) {
        pos->flags &= ~SWP_HIDEWINDOW; // Show Desktop and the like hide what they should not
        LayerChanged();
    }
    // Only the layer's restack moves a fence of the desktop's layer in the z-order (a docked fence's
    // drawer floats over all windows instead).
    if (!b.popup && layer && !layer->Restacking()) {
        if (!(pos->flags & SWP_NOZORDER))
            LayerChanged();
        pos->flags |= SWP_NOZORDER;
    }
    return false;
}

bool DesktopFences::OnSetCursor(Box& b)
{
    int grips = b.press == Press::Grip ? b.grips : 0;
    if (b.press == Press::None) {
        POINT p;
        GetCursorPos(&p);
        const D2D1_POINT_2F at = Dip(*b.surface, b.surface->ScreenToContent(p));
        const D2D1_SIZE_F size = SizeDip(*b.surface);
        grips = FenceGripAt(at.x, at.y, size.width, size.height, b.data.rolledUp);
    }
    if (!grips)
        return false;
    SetCursor(LoadCursorW(nullptr, GripCursor(grips)));
    return true;
}

void DesktopFences::OnButtonDown(Box& b, POINT content)
{
    const D2D1_POINT_2F at = Dip(*b.surface, content);
    const D2D1_SIZE_F size = SizeDip(*b.surface);
    b.grips = FenceGripAt(at.x, at.y, size.width, size.height, b.data.rolledUp);
    b.pressItem = -1;
    if (b.grips) {
        b.press = Press::Grip;
    } else if (const D2D1_RECT_F band = FenceTitleBand(b.data.dock, size.width, size.height);
               at.x >= band.left && at.x < band.right && at.y >= band.top && at.y < band.bottom) {
        b.press = Press::Title; // the title bar, or a docked fence's band: it moves the fence
    } else {
        const FenceLayout l = LayoutFence(b.data.view, FenceBody(b.data.dock, size.width, size.height), b.order.size());
        b.pressItem = FenceItemAt(l, at.x, at.y, b.scroll, b.order.size());
        b.press = b.pressItem >= 0 ? Press::Item : Press::Blank;
    }
    b.moving = false;
    GetCursorPos(&b.downScreen);
    b.downRect = b.surface->Rect();
    SetCapture(b.surface->Hwnd());
}

void DesktopFences::OnMouseMove(Box& b, POINT content)
{
    if (!b.tracking) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, b.surface->Hwnd(), 0};
        b.tracking = TrackMouseEvent(&t) != FALSE;
    }
    const D2D1_POINT_2F at = Dip(*b.surface, content);
    if (b.press == Press::None) {
        b.pointer = at;
        b.surface->Invalidate();
        return;
    }
    POINT p;
    GetCursorPos(&p);
    const LONG dx = p.x - b.downScreen.x, dy = p.y - b.downScreen.y;
    if (b.press == Press::Grip) {
        b.moving = true;
        const float s = b.surface->Scale();
        const LONG minW = LONG(std::lround(kFenceMinW * s));
        const LONG minH = b.data.rolledUp ? b.downRect.bottom - b.downRect.top : LONG(std::lround(kFenceMinH * s));
        b.surface->Move(ResizeFence(b.downRect, b.grips, dx, dy, minW, minH));
        return;
    }
    if (b.press != Press::Title && b.press != Press::Item)
        return;
    if (!b.moving && std::abs(dx) <= GetSystemMetrics(SM_CXDRAG) && std::abs(dy) <= GetSystemMetrics(SM_CYDRAG))
        return;
    if (b.press == Press::Item) {
        // An item dragged: the shell's drag from here on (onto the desktop, a folder, another fence).
        const int item = b.pressItem;
        b.press = Press::None;
        b.lastClickTarget = -2;
        if (GetCapture() == b.surface->Hwnd())
            ReleaseCapture();
        if (item >= 0)
            DragOut(b, size_t(item));
        return;
    }
    b.moving = true;
    RECT r = b.downRect;
    OffsetRect(&r, dx, dy);
    b.surface->Move(r);
}

void DesktopFences::OnButtonUp(Box& b)
{
    const Press press = std::exchange(b.press, Press::None);
    if (press == Press::None)
        return;
    if (GetCapture() == b.surface->Hwnd())
        ReleaseCapture(); // WM_CAPTURECHANGED: the press is already over
    if (b.moving) {
        b.moving = false;
        b.lastClickTarget = -2;
        Finish(b, press == Press::Title);
        return;
    }
    if (press == Press::Grip)
        return;
    // A click: the second of a double click when the same target comes again in time, nearby.
    const int targetId = press == Press::Title ? kTitleTarget : press == Press::Item ? b.pressItem : kBlankTarget;
    const DWORD now = DWORD(GetMessageTime());
    POINT p;
    GetCursorPos(&p);
    const bool twice = targetId == b.lastClickTarget && now - b.lastClickMs <= GetDoubleClickTime() &&
                       std::abs(p.x - b.lastClickAt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                       std::abs(p.y - b.lastClickAt.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
    b.lastClickTarget = twice ? -2 : targetId; // a third click starts again
    b.lastClickMs = now;
    b.lastClickAt = p;
    switch (press) {
    case Press::Title:
        if (twice && b.data.dock == FenceDock::None) { // a docked fence rolls up into its band by itself
            b.data.rolledUp = !b.data.rolledUp;
            Place(b);
            Save();
        }
        break;
    case Press::Item:
        if (b.pressItem >= 0 && size_t(b.pressItem) < b.order.size()) {
            b.selected = b.items[b.order[size_t(b.pressItem)]].path;
            if (twice)
                Open(b, size_t(b.pressItem));
        }
        break;
    default: b.selected.clear(); break;
    }
    b.surface->Invalidate();
}

void DesktopFences::Finish(Box& b, bool moved)
{
    const RECT r = b.surface->Rect();
    const WidgetDisplay* d = DisplayAt(r);
    if (!d)
        return;
    const float s = ScaleOf(*d);
    if (moved) {
        b.data.dock = DockFor(r, d->work, s);
        if (b.data.dock != FenceDock::None && !OuterEdge(*d, r, b.data.dock))
            b.data.dock = FenceDock::None; // hidden there, it would show on the display beyond
    }
    b.data.display = d->id;
    StoreFenceRect(b.data, r, d->work, s);
    StoreFenceRect(b.data, FenceRect(b.data, d->work, s), d->work, s); // kept inside the work area
    Save();
    if ((b.data.dock != FenceDock::None) != b.popup) {
        // Docked or undocked: its windows change kind, after this message of theirs is done.
        PostMessageW(host_, WM_FENCE_REBUILD, 0, reinterpret_cast<LPARAM>(&b));
        return;
    }
    Place(b);
}

void DesktopFences::OnWheel(Box& b, int delta)
{
    if (b.data.rolledUp)
        return;
    const D2D1_SIZE_F size = SizeDip(*b.surface);
    const FenceLayout l = LayoutFence(b.data.view, FenceBody(b.data.dock, size.width, size.height), b.order.size());
    const float scroll = ClampFenceScroll(l, b.scroll - float(delta) / WHEEL_DELTA * 3 * (b.data.view == FenceView::List ? kFenceListRowH : 32.f));
    if (scroll != b.scroll) {
        b.scroll = scroll;
        b.surface->Invalidate();
    }
}

void DesktopFences::Open(Box& b, size_t item)
{
    const FolderItem& it = b.items[b.order[item]];
    LaunchRequest req;
    req.target = it.path;
    req.verb = L"open";
    req.kind = it.kind == FolderItemKind::Folder ? LaunchTargetKind::Folder : LaunchTargetKind::Document;
    req.privilege = LaunchPrivilege::ShellDefault;
    ShellLaunchAsync(std::move(req));
    if (b.pointer)
        b.surface->Ripple(b.pointer->x, b.pointer->y);
}

} // namespace vitro
