// A fence docked on an edge of the screen (docs/FENCES.md, 贴边自动收起). It rolls up into its title
// band against the edge (FenceTitleBand: its title bar on the top or bottom edge, a narrow strip with
// its glyph and count on a side one); the pointer resting at the edge where it is, or on the band
// (FenceDrawer), grows the body out from behind the band, over every window; it goes back once the
// pointer has gone.
//
// While hidden, the band is a window of the desktop's layer (`peek`: under windows, as the widgets,
// never over a maximized window's title bar). While out or moving, the fence is a popup over all
// windows that stands still where it is out: each frame (the compositor's, Canvas::Continue) cuts
// its glass and content to the part shown, so they move together and no window moves per frame. At
// 0 the popup shows exactly the band, so the two hand over without a seam.
#include "ui/fence_internal.h"

#include "motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>

namespace vitro {

using namespace fence_detail;

namespace {

constexpr motion::Spring kSlide{0.32f, 1.f}; // out and back without overshoot
constexpr float kRevealEpsilon = 0.002f;

double NowMs() { return double(GetTickCount64()); }

// Whether the pointer at `p` is on what a hidden fence shows there: the desktop, or one of Vitro's
// own windows (its band, the menu bar above a tucked fence). Not when another app's window covers
// the spot: the fence stays in while the pointer works in that window.
bool PointerReachesFence(POINT p)
{
    const HWND under = WindowFromPoint(p);
    const HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
    if (!root)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    if (pid == GetCurrentProcessId())
        return true;
    wchar_t cls[32]{};
    GetClassNameW(root, cls, int(std::size(cls)));
    return std::wcscmp(cls, L"Progman") == 0 || std::wcscmp(cls, L"WorkerW") == 0;
}

} // namespace

void DesktopFences::Rebuild(Box& b)
{
    if (renaming_ == &b)
        EndRename(false);
    DetachDrop(b);
    if (b.surface)
        b.surface->Hide(false);
    if (b.peek)
        b.peek->Hide(false);
    b.surface.reset();
    b.peek.reset();
    b.press = Press::None;
    b.pointer.reset();
    b.tracking = false;
    b.dropHover = false;
    b.drawer.Reset();
    b.reveal = b.revealV = 0;
    b.slideMs = 0;
    if (b.data.dock != FenceDock::None) {
        b.data.rolledUp = false; // a docked fence rolls up into its band by itself
        b.drawer.Open(NowMs());  // just docked, under the pointer: out until the pointer leaves
        b.reveal = 1;
    }
    Build(b);
    LayerChanged();
}

bool DesktopFences::OuterEdge(const WidgetDisplay& d, const RECT& r, FenceDock dock) const
{
    const RECT m = d.bounds;
    std::array<POINT, 3> beyond{};
    const LONG midY = (r.top + r.bottom) / 2, midX = (r.left + r.right) / 2;
    switch (dock) {
    case FenceDock::Left: beyond = {{{m.left - 1, r.top}, {m.left - 1, midY}, {m.left - 1, r.bottom - 1}}}; break;
    case FenceDock::Right: beyond = {{{m.right, r.top}, {m.right, midY}, {m.right, r.bottom - 1}}}; break;
    case FenceDock::Top: beyond = {{{r.left, m.top - 1}, {midX, m.top - 1}, {r.right - 1, m.top - 1}}}; break;
    case FenceDock::Bottom: beyond = {{{r.left, m.bottom}, {midX, m.bottom}, {r.right - 1, m.bottom}}}; break;
    case FenceDock::None: return true;
    }
    return std::ranges::none_of(beyond, [](POINT p) { return MonitorFromPoint(p, MONITOR_DEFAULTTONULL) != nullptr; });
}

void DesktopFences::PlaceDrawer(Box& b)
{
    const WidgetDisplay* d = DisplayOf(b.data.display);
    if (!d || !b.surface)
        return;
    const float s = ScaleOf(*d);
    const RECT r = FlushToEdge(FenceRect(b.data, d->work, s), b.data.dock, d->work);
    const POINT mid{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    const bool showing = b.drawer.Out() || b.reveal > kRevealEpsilon;
    if (showing) {
        // The popup first, then the band goes: never a frame with neither.
        if (!b.surface->Visible())
            b.surface->Show(r, false, mid, false);
        else
            b.surface->Move(r);
        b.surface->Invalidate();
        if (b.peek && b.peek->Visible())
            b.peek->Hide(false);
        return;
    }
    const FenceEdge edge = FenceEdgeOf(r, b.data.dock, d->work, d->bounds, BarRowOf(*d), s);
    if (b.peek && IsRectEmpty(&edge.band)) {
        if (b.peek->Visible()) // hidden behind the menu bar: no band on the desktop below it
            b.peek->Hide(false);
    } else if (b.peek) {
        const RECT& band = edge.band;
        // In the bar's row a capsule, as the bar's islands; elsewhere the fence's own corners.
        b.peek->SetRadius(edge.inRow ? float(band.bottom - band.top) / s / 2 : kFenceRadius);
        if (!b.peek->Visible()) {
            b.peek->Show(band, false, mid, false);
            LayerChanged();
        } else {
            b.peek->Move(band);
            b.peek->Invalidate(); // its name or count may have changed
        }
    }
    if (b.surface->Visible()) {
        b.surface->Hide(false);
        b.pointer.reset();
        b.tracking = false;
    }
}

void DesktopFences::SetMenuBars(std::vector<FenceBarRow> rows)
{
    menuBars_ = std::move(rows);
    // The islands moved (the app in front renamed the left one), or a bar came or went: the top bands follow.
    for (auto& bp : boxes_)
        if (bp->popup && bp->data.dock == FenceDock::Top)
            PlaceDrawer(*bp);
}

const FenceBarRow* DesktopFences::BarRowOf(const WidgetDisplay& d) const
{
    const auto it = std::ranges::find(menuBars_, d.monitor, &FenceBarRow::monitor);
    return it != menuBars_.end() && d.monitor ? &*it : nullptr;
}

void DesktopFences::StepReveal(Box& b, Canvas& c)
{
    // A frame of the slide: the spring towards out or in.
    const float target = b.drawer.Out() ? 1.f : 0.f;
    const double dt = b.slideMs > 0 ? std::clamp(c.now - b.slideMs, 0.0, 50.0) : 16.0;
    b.slideMs = c.now;
    kSlide.Step(b.reveal, b.revealV, target, float(dt / 1000.0));
    if (std::fabs(b.reveal - target) < kRevealEpsilon && std::fabs(b.revealV) < 0.01f) {
        b.reveal = target;
        b.revealV = 0;
        b.slideMs = 0;
    } else {
        c.Continue();
    }
}

void DesktopFences::DrawerTick()
{
    const double now = NowMs();
    POINT p{};
    GetCursorPos(&p);
    for (auto& bp : boxes_) {
        Box& b = *bp;
        const WidgetDisplay* d = b.popup ? DisplayOf(b.data.display) : nullptr;
        if (!d || !b.surface)
            continue;
        const float s = ScaleOf(*d);
        const RECT r = FlushToEdge(FenceRect(b.data, d->work, s), b.data.dock, d->work);
        // Under the menu bar: its band in the bar's row, below it, or none (FenceEdgeOf).
        const FenceEdge edge = FenceEdgeOf(r, b.data.dock, d->work, d->bounds, BarRowOf(*d), s);
        const RECT shown = b.surface->Rect();
        FenceDrawer::Input in;
        in.nowMs = now;
        in.onTrigger = (PtInRect(&edge.trigger, p) || PtInRect(&edge.band, p)) && PointerReachesFence(p);
        in.overFence = b.surface->Visible() && b.reveal > 0.5f && PtInRect(&shown, p);
        in.held = b.press != Press::None || renaming_ == &b || menuBox_ == &b || b.dropHover;
        const bool was = b.drawer.Out();
        const bool out = b.drawer.Update(in);
        if (out != was)
            PlaceDrawer(b); // the popup at once, to grow out; the frames take it from there
        else if (!out && b.reveal <= kRevealEpsilon && b.surface->Visible())
            PlaceDrawer(b); // back in: the band on the desktop again
    }
}

void DesktopFences::UpdateDrawerTimer()
{
    // The pointer looked at now and then (a cheap GetCursorPos); the slides run on frames of their own.
    const bool any = enabled_ && std::ranges::any_of(boxes_, [](const auto& b) { return b->popup; });
    if (any == drawerTimer_)
        return;
    drawerTimer_ = any;
    if (any)
        SetTimer(host_, kDrawerTimer, kDrawerIdleMs, nullptr);
    else
        KillTimer(host_, kDrawerTimer);
}

bool DesktopFences::OnPeekMessage(Box& b, UINT m, WPARAM, LPARAM lp, LRESULT& r)
{
    switch (m) {
    case WM_MOUSEACTIVATE: r = MA_NOACTIVATE; return true;
    case WM_WINDOWPOSCHANGING:
        if (auto* pos = reinterpret_cast<WINDOWPOS*>(lp)) {
            if (enabled_ && b.peek && b.peek->Visible() && (pos->flags & SWP_HIDEWINDOW)) {
                pos->flags &= ~SWP_HIDEWINDOW;
                LayerChanged();
            }
            if (layer && !layer->Restacking()) { // the band is of the widgets' layer
                if (!(pos->flags & SWP_NOZORDER))
                    LayerChanged();
                pos->flags |= SWP_NOZORDER;
            }
        }
        return false;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: // the band clicked: out at once
        if (!b.drawer.Out()) {
            b.drawer.Open(NowMs());
            PlaceDrawer(b);
        }
        return true;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: return true;
    default: return false;
    }
}

void DesktopFences::PaintPeek(Box& b, Canvas& c)
{
    const RECT rect = b.peek->Rect();
    PaintBand(b, c, D2D1::RectF(0, 0, float(rect.right - rect.left) / c.scale, float(rect.bottom - rect.top) / c.scale), false);
}

} // namespace vitro
