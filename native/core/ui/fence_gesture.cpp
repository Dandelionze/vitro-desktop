#include "ui/fence_gesture.h"

#include "log.h"
#include "shell/keyboard_hook.h"

#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <utility>

namespace vitro {

namespace {

constexpr const wchar_t* kHostClass = L"VitroFenceGestureHost";
constexpr UINT kMsgDown = WM_APP + 1, kMsgUp = WM_APP + 2; // lParam: the point (signed x, y)
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 16;
constexpr ULONGLONG kGiveUpMs = 60000; // a release never heard of (the hook dropped): let go
constexpr float kOutlineRadius = 14;

// The desktop's own window under `pt`: its icons' list, its view, or the window holding them (on the
// hook thread: no cross-process messages, only reads of window data).
bool DesktopAt(POINT pt)
{
    HWND h = WindowFromPoint(pt);
    wchar_t cls[32]{};
    for (int depth = 0; h && depth < 4; ++depth, h = GetParent(h)) {
        if (!GetClassNameW(h, cls, int(std::size(cls))))
            return false;
        if (std::wcscmp(cls, L"SysListView32") == 0 || std::wcscmp(cls, L"SHELLDLL_DefView") == 0)
            continue;
        return std::wcscmp(cls, L"Progman") == 0 || std::wcscmp(cls, L"WorkerW") == 0;
    }
    return false;
}

void SendRightButton(bool down, bool up)
{
    INPUT in[2]{};
    UINT n = 0;
    for (DWORD flag : {down ? DWORD(MOUSEEVENTF_RIGHTDOWN) : 0u, up ? DWORD(MOUSEEVENTF_RIGHTUP) : 0u}) {
        if (!flag)
            continue;
        in[n].type = INPUT_MOUSE;
        in[n].mi.dwFlags = flag;
        in[n].mi.dwExtraInfo = kVitroSyntheticKey; // the hook lets Vitro's own input through
        ++n;
    }
    if (n && SendInput(n, in, sizeof(INPUT)) != n)
        Log(L"fences: could not give a right click back (%lu)", GetLastError());
}

} // namespace

FenceDrawGesture::FenceDrawGesture(HINSTANCE instance) : instance_(instance)
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance;
    wc.lpfnWndProc = HostProc;
    wc.lpszClassName = kHostClass;
    RegisterClassExW(&wc);
    host_ = CreateWindowExW(0, kHostClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (host_)
        SetWindowLongPtrW(host_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

FenceDrawGesture::~FenceDrawGesture()
{
    SetActive(false);
    if (host_)
        DestroyWindow(host_);
}

void FenceDrawGesture::SetActive(bool on)
{
    if (on == active_.load())
        return;
    active_ = on;
    if (on) {
        hookToken_ = KeyboardHook::Instance().AddMouseHandler(&FenceDrawGesture::HandleMouse, this);
        return;
    }
    KeyboardHook::Instance().RemoveMouseHandler(std::exchange(hookToken_, 0)); // waits for a call in flight
    if (state_ == State::Armed)
        SendRightButton(true, false); // the button is still down: Explorer has it from here
    Cancel();
}

bool FenceDrawGesture::HandleMouse(void* context, WPARAM wparam, POINT pt, bool injected)
{
    auto* self = static_cast<FenceDrawGesture*>(context);
    if (injected)
        return false;
    if (wparam == WM_RBUTTONDOWN) {
        if (!self->active_.load() || !DesktopAt(pt))
            return false;
        self->held_ = true;
        PostMessageW(self->host_, kMsgDown, 0, MAKELPARAM(pt.x, pt.y));
        return true;
    }
    if (wparam == WM_RBUTTONUP && self->held_.exchange(false)) {
        PostMessageW(self->host_, kMsgUp, 0, MAKELPARAM(pt.x, pt.y));
        return true;
    }
    return false;
}

LRESULT CALLBACK FenceDrawGesture::HostProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<FenceDrawGesture*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(h, m, w, l);
    switch (m) {
    case kMsgDown: self->OnDown(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}); return 0;
    case kMsgUp: self->OnUp(); return 0;
    case WM_TIMER:
        if (w == kTickTimer)
            self->Tick();
        return 0;
    default: return DefWindowProcW(h, m, w, l);
    }
}

bool FenceDrawGesture::OnDesktopIcon(POINT pt)
{
    if (!uia_ && FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia_.put()))))
        return false;
    winrt::com_ptr<IUIAutomationElement> element;
    CONTROLTYPEID type = 0;
    return SUCCEEDED(uia_->ElementFromPoint(pt, element.put())) && element && SUCCEEDED(element->get_CurrentControlType(&type)) &&
           type == UIA_ListItemControlTypeId;
}

void FenceDrawGesture::OnDown(POINT pt)
{
    if (state_ != State::Idle)
        Cancel();
    if (OnDesktopIcon(pt)) {
        // An icon's press: Explorer's from the start (its menu, a right-drag of the file).
        if (held_.exchange(false))
            SendRightButton(true, false);
        else
            SendRightButton(true, true); // already released while we looked
        return;
    }
    if (!held_.load()) { // released before this was read: a plain click
        SendRightButton(true, true);
        return;
    }
    state_ = State::Armed;
    down_ = pt;
    downMs_ = GetTickCount64();
    SetTimer(host_, kTickTimer, kTickMs, nullptr);
}

RECT FenceDrawGesture::Outline() const
{
    POINT p;
    GetCursorPos(&p);
    return {std::min(down_.x, p.x), std::min(down_.y, p.y), std::max(down_.x, p.x), std::max(down_.y, p.y)};
}

void FenceDrawGesture::Tick()
{
    if (state_ == State::Idle || GetTickCount64() - downMs_ > kGiveUpMs) {
        Cancel();
        return;
    }
    const RECT r = Outline();
    if (state_ == State::Armed) {
        if (r.right - r.left <= 2 * GetSystemMetrics(SM_CXDRAG) && r.bottom - r.top <= 2 * GetSystemMetrics(SM_CYDRAG))
            return;
        state_ = State::Drawing;
        if (!outline_) {
            outline_ = std::make_unique<Surface>(instance_, L"Vitro Fence Outline", false, 0.f, false, true);
            outline_->SetGlassless(true);
            outline_->paint = [this](Canvas& c) {
                const RECT o = outline_->Rect();
                const D2D1_RECT_F all = D2D1::RectF(0, 0, float(o.right - o.left) / c.scale, float(o.bottom - o.top) / c.scale);
                c.Fill(all, kOutlineRadius, D2D1::ColorF(0x0A84FF, 0.16f));
                c.Stroke(D2D1::RectF(all.left + 0.75f, all.top + 0.75f, all.right - 0.75f, all.bottom - 0.75f), kOutlineRadius, D2D1::ColorF(0x0A84FF, 0.85f),
                         1.5f);
            };
        }
        outline_->Show(r, false, down_, false);
        return;
    }
    outline_->Move(r);
}

void FenceDrawGesture::OnUp()
{
    const State was = std::exchange(state_, State::Idle);
    KillTimer(host_, kTickTimer);
    if (was == State::Drawing) {
        const RECT r = Outline();
        if (outline_)
            outline_->Hide(false);
        if (onDrawn)
            onDrawn(r);
    } else if (was == State::Armed) {
        SendRightButton(true, true); // a click on the empty desktop: its menu
    }
}

void FenceDrawGesture::Cancel()
{
    state_ = State::Idle;
    held_ = false;
    KillTimer(host_, kTickTimer);
    if (outline_ && outline_->Visible())
        outline_->Hide(false);
}

} // namespace vitro
