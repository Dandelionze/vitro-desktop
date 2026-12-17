#include "ui/offscreen_canvas.h"

#include "clock.h"
#include "log.h"

#include <d2d1_1helper.h>
#include <dxgi.h>
#include <objidl.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>

namespace vitro {

namespace {

constexpr uint32_t kMaxSidePx = 4096; // a preview, not a poster

} // namespace

bool OffscreenCanvas::EnsureDevice()
{
    if (d2d_)
        return true;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    auto make = [&](D3D_DRIVER_TYPE type) {
        d3d_ = nullptr;
        return SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, UINT(std::size(levels)), D3D11_SDK_VERSION,
                                           d3d_.put(), nullptr, nullptr));
    };
    if (!(!warp_ && make(D3D_DRIVER_TYPE_HARDWARE)) && !make(D3D_DRIVER_TYPE_WARP)) {
        Log(L"offscreen: no D3D11 device");
        return false;
    }
    winrt::com_ptr<IDXGIDevice> dxgi = d3d_.try_as<IDXGIDevice>();
    winrt::com_ptr<ID2D1Device> device;
    if (!dxgi || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.put())) || FAILED(factory_->CreateDevice(dxgi.get(), device.put())) ||
        FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d_.put()))) {
        Log(L"offscreen: no D2D device context");
        ResetDevice();
        return false;
    }
    if (!resources_.EnsureDirectWrite()) {
        Log(L"offscreen: DWriteCreateFactory failed");
        ResetDevice();
        return false;
    }
    return true;
}

void OffscreenCanvas::ResetDevice()
{
    resources_.ReleaseDeviceResources();
    d2d_ = nullptr;
    factory_ = nullptr;
    d3d_ = nullptr;
}

std::vector<uint8_t> OffscreenCanvas::RenderPng(float widthDip, float heightDip, float scale, const std::function<void(Canvas&)>& paint)
{
    const auto w = uint32_t(std::lround(widthDip * scale)), h = uint32_t(std::lround(heightDip * scale));
    if (w == 0 || h == 0 || w > kMaxSidePx || h > kMaxSidePx || !EnsureDevice())
        return {};
    const D2D1_BITMAP_PROPERTIES1 targetProps = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    const D2D1_BITMAP_PROPERTIES1 readProps = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                                      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    winrt::com_ptr<ID2D1Bitmap1> target, readback;
    if (FAILED(d2d_->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, &targetProps, target.put())) ||
        FAILED(d2d_->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, &readProps, readback.put()))) {
        Log(L"offscreen: could not make a %ux%u bitmap", w, h);
        ResetDevice();
        return {};
    }
    d2d_->SetTarget(target.get());
    d2d_->BeginDraw();
    d2d_->Clear(D2D1::ColorF(0, 0, 0, 0));
    d2d_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    d2d_->SetTransform(D2D1::Matrix3x2F::Identity());
    {
        Canvas c(resources_, d2d_.get(), scale);
        c.now = ClockMs();
        paint(c);
    }
    const HRESULT drawn = d2d_->EndDraw();
    d2d_->SetTarget(nullptr);
    resources_.frameWanted_ = false; // one picture: an animation stops where it is
    if (FAILED(drawn) || FAILED(readback->CopyFromBitmap(nullptr, target.get(), nullptr))) {
        Log(L"offscreen: drawing failed 0x%08X", unsigned(drawn));
        ResetDevice();
        return {};
    }
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(readback->Map(D2D1_MAP_OPTIONS_READ, &mapped)))
        return {};
    // Premultiplied to straight alpha, as PNG keeps it.
    std::vector<uint8_t> pixels(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* src = mapped.bits + size_t(y) * mapped.pitch;
        uint8_t* dst = pixels.data() + size_t(y) * w * 4;
        for (uint32_t x = 0; x < w * 4; x += 4) {
            const uint8_t a = src[x + 3];
            for (int k = 0; k < 3; ++k)
                dst[x + k] = a ? uint8_t(std::min(255u, (unsigned(src[x + k]) * 255u + a / 2) / a)) : 0;
            dst[x + 3] = a;
        }
    }
    readback->Unmap();
    return EncodePng(pixels.data(), w, h);
}

std::vector<uint8_t> EncodePng(const uint8_t* bgra, uint32_t width, uint32_t height)
{
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IStream> stream;
    winrt::com_ptr<IWICBitmapEncoder> encoder;
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) ||
        FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put())) || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) ||
        FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(frame.put(), nullptr)) ||
        FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(width, height)))
        return {};
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat32bppBGRA ||
        FAILED(frame->WritePixels(height, width * 4, width * 4 * height, const_cast<BYTE*>(bgra))) || FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return {};
    HGLOBAL memory = nullptr;
    STATSTG stat{};
    if (FAILED(GetHGlobalFromStream(stream.get(), &memory)) || FAILED(stream->Stat(&stat, STATFLAG_NONAME)))
        return {};
    const auto* bytes = static_cast<const uint8_t*>(GlobalLock(memory));
    if (!bytes)
        return {};
    std::vector<uint8_t> png(bytes, bytes + size_t(stat.cbSize.QuadPart));
    GlobalUnlock(memory);
    return png;
}

} // namespace vitro
