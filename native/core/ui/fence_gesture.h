// Drawing a fence on the desktop, as Fences does: the right button pressed on the desktop's empty
// space and dragged draws an outline; released, a fence is made there. The press is kept from
// Explorer (KeyboardHook's WH_MOUSE_LL handlers) until it is known what it is: one on an icon, or
// one released without a drag, is given back as the press or click it was (SendInput), so Explorer's
// own menus and right-drags work as ever.
#pragma once

#include "ui/surface.h"

#include <windows.h>
#include <uiautomation.h>
#include <winrt/base.h>

#include <atomic>
#include <functional>
#include <memory>

namespace vitro {

class FenceDrawGesture {
public:
    explicit FenceDrawGesture(HINSTANCE instance);
    ~FenceDrawGesture();
    FenceDrawGesture(const FenceDrawGesture&) = delete;
    FenceDrawGesture& operator=(const FenceDrawGesture&) = delete;

    void SetActive(bool on);
    std::function<void(RECT)> onDrawn; // the outline let go, screen px

private:
    enum class State { Idle, Armed, Drawing };

    static bool HandleMouse(void* context, WPARAM wparam, POINT pt, bool injected); // the hook thread
    static LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
    void OnDown(POINT pt);
    void OnUp();
    void Tick();
    void Cancel();
    bool OnDesktopIcon(POINT pt);
    RECT Outline() const;

    HINSTANCE instance_;
    HWND host_ = nullptr;
    int hookToken_ = 0;
    std::atomic<bool> active_{false};
    std::atomic<bool> held_{false}; // the hook keeps this press's release from Explorer too
    State state_ = State::Idle;
    POINT down_{};
    ULONGLONG downMs_ = 0;
    std::unique_ptr<Surface> outline_;
    winrt::com_ptr<IUIAutomation> uia_;
};

} // namespace vitro
