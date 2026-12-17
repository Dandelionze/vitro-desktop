// A Canvas that draws into a bitmap of its own, off screen, and hands the picture back as PNG: what
// the settings app shows of something Core draws (its widget previews, dev_docs/06-core-previews.md),
// so the app does not draw it a second time. A D3D11 device of its own (the GPU, else WARP), made on
// first use and kept; one thread at a time, with COM.
#pragma once

#include "ui/surface.h"

#include <windows.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace vitro {

class OffscreenCanvas {
public:
    OffscreenCanvas() = default;
    OffscreenCanvas(const OffscreenCanvas&) = delete;
    OffscreenCanvas& operator=(const OffscreenCanvas&) = delete;

    // `paint` draws `widthDip` × `heightDip` at `scale` px per DIP on a clear (transparent) bitmap; the
    // PNG of it (straight alpha), or nothing when it could not be drawn. Set the Canvas's theme in `paint`.
    std::vector<uint8_t> RenderPng(float widthDip, float heightDip, float scale, const std::function<void(Canvas&)>& paint);
    // Forces WARP (the tests; a machine whose GPU fails).
    void UseWarp() { warp_ = true; }

private:
    bool EnsureDevice();
    void ResetDevice();

    bool warp_ = false;
    winrt::com_ptr<ID3D11Device> d3d_;
    winrt::com_ptr<ID2D1Factory1> factory_;
    winrt::com_ptr<ID2D1DeviceContext> d2d_;
    CanvasResources resources_;
};

// Straight-alpha BGRA pixels (rows of width * 4 bytes) as a PNG; empty on failure. COM on this thread.
std::vector<uint8_t> EncodePng(const uint8_t* bgra, uint32_t width, uint32_t height);

} // namespace vitro
