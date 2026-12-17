// A fence's name typed in place: a small field laid over its title (as Finder's rename field, an
// opaque one over the glass), with the system's edit control for the caret, selection and input
// method. Enter or a click elsewhere keeps the name, Esc puts it back.
#include "ui/fence_internal.h"

#include "log.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace vitro {

namespace {

constexpr const wchar_t* kRenameClass = L"VitroFenceRename";
constexpr UINT kMsgCommit = WM_APP + 1; // the focus went elsewhere: keep the name (after the change settles)
constexpr float kFieldInset = 6, kFieldTop = 4, kFieldH = 24, kFieldPad = 6, kFieldText = 13;

// To the field's own edit control, on this thread (never hung, but the rule holds everywhere).
void Send(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DWORD_PTR result = 0;
    SendMessageTimeoutW(h, m, w, l, SMTO_ABORTIFHUNG, 1000, &result);
}

} // namespace

LRESULT CALLBACK DesktopFences::RenameProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<DesktopFences*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (m) {
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, RGB(0x11, 0x13, 0x17));
        SetBkColor(dc, RGB(0xFF, 0xFF, 0xFF));
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    }
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        FillRect(reinterpret_cast<HDC>(w), &r, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        return 1;
    }
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE)
            PostMessageW(h, kMsgCommit, 0, 0);
        return 0;
    case kMsgCommit:
        if (self && self->renameWnd_ == h)
            self->EndRename(true);
        return 0;
    default: return DefWindowProcW(h, m, w, l);
    }
}

LRESULT CALLBACK DesktopFences::RenameEditProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<DesktopFences*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(h, m, w, l);
    const WNDPROC base = self->renameEditBase_;
    switch (m) {
    case WM_KEYDOWN:
        if (w == VK_RETURN || w == VK_ESCAPE) {
            self->EndRename(w == VK_RETURN); // destroys this window: nothing of it after this
            return 0;
        }
        break;
    case WM_CHAR:
        if (w == L'\r' || w == 27)
            return 0; // no beep
        break;
    case WM_KILLFOCUS:
        if (self->renameWnd_)
            PostMessageW(self->renameWnd_, kMsgCommit, 0, 0);
        break;
    default: break;
    }
    return CallWindowProcW(base, h, m, w, l);
}

void DesktopFences::StartRename(Box& b)
{
    if (renaming_)
        EndRename(true);
    if (!b.surface || !b.surface->Visible())
        return;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance = instance_;
        wc.lpfnWndProc = RenameProc;
        wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
        wc.lpszClassName = kRenameClass;
        registered = RegisterClassExW(&wc) != 0;
    }
    const float s = b.surface->Scale();
    const RECT fence = b.surface->Rect();
    auto px = [s](float dip) { return int(std::lround(dip * s)); };
    // Over the title bar; a fence on a side edge has only a narrow band there: the top of its body.
    const float fw = float(fence.right - fence.left) / s, fh = float(fence.bottom - fence.top) / s;
    const bool side = b.data.dock == FenceDock::Left || b.data.dock == FenceDock::Right;
    const D2D1_RECT_F over = side ? FenceBody(b.data.dock, fw, fh) : FenceTitleBand(b.data.dock, fw, fh);
    const int x = fence.left + px(over.left + kFieldInset), y = fence.top + px(over.top + kFieldTop);
    const int w = std::max(px(80), px(over.right - over.left - 2 * kFieldInset)), h = px(kFieldH);
    renameWnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kRenameClass, L"", WS_POPUP, x, y, w, h, nullptr, nullptr, instance_, nullptr);
    if (!renameWnd_) {
        Log(L"fences: no rename field (%lu)", GetLastError());
        return;
    }
    SetWindowLongPtrW(renameWnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(renameWnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));

    if (renameFont_)
        DeleteObject(renameFont_);
    renameFont_ = CreateFontW(-px(kFieldText), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    int lineH = px(kFieldText * 1.4f);
    if (HDC dc = GetDC(renameWnd_)) {
        const HGDIOBJ old = SelectObject(dc, renameFont_);
        TEXTMETRICW tm{};
        if (GetTextMetricsW(dc, &tm))
            lineH = tm.tmHeight;
        SelectObject(dc, old);
        ReleaseDC(renameWnd_, dc);
    }
    renameEdit_ = CreateWindowExW(0, L"EDIT", b.data.title.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, px(kFieldPad), std::max(0, (h - lineH) / 2),
                                  w - 2 * px(kFieldPad), lineH, renameWnd_, nullptr, instance_, nullptr);
    if (!renameEdit_) {
        DestroyWindow(std::exchange(renameWnd_, nullptr));
        return;
    }
    Send(renameEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(renameFont_), FALSE);
    Send(renameEdit_, EM_SETLIMITTEXT, 120, 0);
    SetWindowLongPtrW(renameEdit_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    renameEditBase_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(renameEdit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RenameEditProc)));
    renaming_ = &b;
    ShowWindow(renameWnd_, SW_SHOW);
    if (!SetForegroundWindow(renameWnd_))
        Log(L"fences: the rename field could not take the foreground");
    SetFocus(renameEdit_);
    Send(renameEdit_, EM_SETSEL, 0, -1);
}

void DesktopFences::EndRename(bool commit)
{
    if (!renameWnd_)
        return;
    Box* b = std::exchange(renaming_, nullptr);
    std::wstring text;
    if (renameEdit_) {
        const int n = GetWindowTextLengthW(renameEdit_);
        std::vector<wchar_t> buf(size_t(n) + 1);
        GetWindowTextW(renameEdit_, buf.data(), n + 1);
        text.assign(buf.data(), size_t(n));
    }
    const HWND w = std::exchange(renameWnd_, nullptr);
    renameEdit_ = nullptr;
    DestroyWindow(w);
    if (commit && b && Has(b))
        Rename(*b, text);
}

} // namespace vitro
