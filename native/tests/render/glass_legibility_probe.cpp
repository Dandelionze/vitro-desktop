// Side-by-side pictures of the glass's legibility (docs/DESIGN.md §5.2), not run by ctest:
//   glass_legibility_probe.exe <out.png> [extra wallpaper paths...]
// Each backdrop (the sample wallpapers, the hard cases, any given) gets a capsule of the default
// taskbar glass with a line of text: left the old rule (ink voted on luma 0.50 / 0.42, the glass as
// is), middle one ink with the bounds alone, right one ink with the appearance's tone and the bounds.
#include "warp_harness.h"

#include "render/glass_renderer.h"
#include "render/panel_glass_host.h"
#include "settings.h"

#include <wincodec.h>
#include <dwrite.h>

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace vitro;
using vitro::render_test::MakeBgraTexture;
using vitro::render_test::ReadbackBgra;

namespace {

constexpr int kW = 560, kH = 112, kInset = 14, kFrameW = 1600, kFrameH = 900;

struct Picture {
    std::wstring name;
    int w = 0, h = 0;
    std::vector<uint8_t> bgra;
};

winrt::com_ptr<IWICImagingFactory> Wic()
{
    winrt::com_ptr<IWICImagingFactory> f;
    winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put())));
    return f;
}

// A file scaled to cover kFrameW x kFrameH, as a wallpaper fills the screen.
bool Load(const std::wstring& path, Picture& out)
{
    auto wic = Wic();
    winrt::com_ptr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put())))
        return false;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    dec->GetFrame(0, frame.put());
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    const double k = std::max(double(kFrameW) / w, double(kFrameH) / h);
    winrt::com_ptr<IWICBitmapScaler> scaler;
    wic->CreateBitmapScaler(scaler.put());
    scaler->Initialize(frame.get(), UINT(std::ceil(w * k)), UINT(std::ceil(h * k)), WICBitmapInterpolationModeFant);
    winrt::com_ptr<IWICFormatConverter> conv;
    wic->CreateFormatConverter(conv.put());
    conv->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    out.w = kFrameW, out.h = kFrameH;
    out.bgra.resize(size_t(kFrameW) * kFrameH * 4);
    const WICRect rect{0, 0, kFrameW, kFrameH};
    return SUCCEEDED(conv->CopyPixels(&rect, kFrameW * 4, UINT(out.bgra.size()), out.bgra.data()));
}

template<class F> Picture Synthetic(const wchar_t* name, F colour)
{
    Picture p{name, kFrameW, kFrameH, std::vector<uint8_t>(size_t(kFrameW) * kFrameH * 4)};
    for (int y = 0; y < kFrameH; ++y)
        for (int x = 0; x < kFrameW; ++x) {
            const uint32_t c = colour(x, y);
            uint8_t* px = &p.bgra[(size_t(y) * kFrameW + x) * 4];
            px[0] = uint8_t(c), px[1] = uint8_t(c >> 8), px[2] = uint8_t(c >> 16), px[3] = 255;
        }
    return p;
}

float MeanLuma(const Picture& p, int x0, int y0, int x1, int y1)
{
    double sum = 0;
    int n = 0;
    for (int y = y0; y < y1; y += 2)
        for (int x = x0; x < x1; x += 2) {
            const uint8_t* px = &p.bgra[(size_t(y) * p.w + x) * 4];
            sum += (0.0722 * px[0] + 0.7152 * px[1] + 0.2126 * px[2]) / 255.0, ++n;
        }
    return n ? float(sum / n) : 0.f;
}

void SavePng(const std::wstring& path, int w, int h, const std::vector<uint8_t>& bgra)
{
    auto wic = Wic();
    winrt::com_ptr<IWICStream> stream;
    wic->CreateStream(stream.put());
    winrt::check_hresult(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    winrt::com_ptr<IWICBitmapEncoder> enc;
    wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.put());
    enc->Initialize(stream.get(), WICBitmapEncoderNoCache);
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    enc->CreateNewFrame(frame.put(), nullptr);
    frame->Initialize(nullptr);
    frame->SetSize(UINT(w), UINT(h));
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&fmt);
    frame->WritePixels(UINT(h), UINT(w * 4), UINT(bgra.size()), const_cast<uint8_t*>(bgra.data()));
    frame->Commit();
    enc->Commit();
}

} // namespace

// One desktop: the pieces of glass where they stand on screen (the menu bar's islands, fences' bands, a
// panel, the taskbar), each with its own ink, over `pic`; `readable`: glassStyle "readable".
std::vector<uint8_t> Scene(const Gpu& gpu, IDWriteTextFormat* format, const Picture& pic, bool readable)
{
    struct Piece {
        int x, y, w, h;
        float radius;
        const wchar_t* text;
    };
    const Piece pieces[] = {
        {8, 6, 230, 32, 16, L"\u25A0  终端   文件   编辑"},
        {330, 6, 380, 32, 16, L"系统工具"},
        {740, 6, 380, 32, 16, L"常用工具"},
        {1200, 6, 392, 32, 16, L"中   ▮87%   12月15日 周二 10:12"},
        {1230, 50, 362, 250, 22, L"控制中心"},
        {470, 826, 660, 64, 32, L"开始   终端   浏览器   设置   文件"},
    };
    std::vector<uint8_t> out = pic.bgra;
    const auto tex = MakeBgraTexture(gpu, pic.w, pic.h, pic.bgra);
    Settings settings;
    for (const Piece& piece : pieces) {
        const int w = piece.w + 2 * kInset, h = piece.h + 2 * kInset, ox = piece.x - kInset, oy = piece.y - kInset;
        const float luma = GlassLuma(settings, MeanLuma(pic, piece.x, piece.y, piece.x + piece.w, piece.y + piece.h), MaterialSurface::Taskbar);
        const bool dark = GlassInkDark(luma, luma > kGlassFirstInkAt);
        GlassParams p = ParamsFor(settings, 1.f, float(kInset), MaterialSurface::Taskbar);
        p.radius = piece.radius;
        SetGlassLegibility(p, dark, readable);
        GlassRenderer glass(GlassRenderer::Offscreen{}, gpu, w, h);
        glass.UpdateBackdrop(tex.get(), std::max(0, ox), std::max(0, oy));
        glass.Present(p, [&](ID2D1DeviceContext2* d2d) {
            winrt::com_ptr<ID2D1SolidColorBrush> ink;
            d2d->CreateSolidColorBrush(dark ? D2D1::ColorF(0x1D1D1F, 0.88f) : D2D1::ColorF(0xFFFFFF, 0.95f), ink.put());
            const std::wstring text = piece.text;
            d2d->DrawText(text.c_str(), UINT32(text.size()), format,
                          D2D1::RectF(float(kInset + 14), float(kInset), float(w - kInset), float(kInset + std::min(piece.h, 32))), ink.get());
        });
        const auto img = ReadbackBgra(gpu, glass.OffscreenTarget());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int sx = ox + x, sy = oy + y;
                if (sx < 0 || sy < 0 || sx >= pic.w || sy >= pic.h)
                    continue;
                const uint8_t* g = &img.pixels[(size_t(y) * w + x) * 4];
                uint8_t* o = &out[(size_t(sy) * pic.w + sx) * 4];
                const float a = g[3] / 255.f;
                for (int c = 0; c < 3; ++c)
                    o[c] = uint8_t(std::min(255.f, g[c] + o[c] * (1 - a)));
            }
    }
    return out;
}

int wmain(int argc, wchar_t** argv)
{
    // --scene <out.png> <wallpaper>: glassStyle "transparent" above, "readable" below.
    if (argc >= 4 && std::wstring(argv[1]) == L"--scene") {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        Picture pic;
        if (!Load(argv[3], pic))
            return 1;
        const Gpu gpu = Gpu::ForWarp();
        winrt::com_ptr<IDWriteFactory> dwrite;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite.put()));
        winrt::com_ptr<IDWriteTextFormat> format;
        dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15.f,
                                 L"zh-CN", format.put());
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const auto before = Scene(gpu, format.get(), pic, false), after = Scene(gpu, format.get(), pic, true);
        constexpr int kGap = 24;
        std::vector<uint8_t> out(size_t(pic.w) * (2 * pic.h + kGap) * 4, 255);
        std::copy(before.begin(), before.end(), out.begin());
        std::copy(after.begin(), after.end(), out.begin() + std::ptrdiff_t(size_t(pic.w) * (pic.h + kGap) * 4));
        SavePng(argv[2], pic.w, 2 * pic.h + kGap, out);
        std::fwprintf(stdout, L"wrote %ls: above see-through, below readable\n", argv[2]);
        return 0;
    }
    if (argc < 2) {
        std::fwprintf(stderr, L"usage: glass_legibility_probe <out.png> [wallpapers...]\n");
        return 2;
    }
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    std::vector<Picture> pictures;
    for (int i = 2; i < argc; ++i) {
        Picture p;
        p.name = argv[i];
        if (Load(argv[i], p))
            pictures.push_back(std::move(p));
        else
            std::fwprintf(stderr, L"skipped %ls\n", argv[i]);
    }
    pictures.push_back(Synthetic(L"mid grey", [](int, int) { return 0x808080u; }));
    pictures.push_back(Synthetic(L"stripes", [](int x, int) { return (x / 6) % 2 ? 0xF0F0F0u : 0x202020u; }));
    pictures.push_back(Synthetic(L"white", [](int, int) { return 0xF4F4F4u; }));
    pictures.push_back(Synthetic(L"black", [](int, int) { return 0x101014u; }));

    const Gpu gpu = Gpu::ForWarp();
    winrt::com_ptr<IDWriteFactory> dwrite;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite.put()));
    winrt::com_ptr<IDWriteTextFormat> format;
    dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 22.f, L"zh-CN",
                             format.put());
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    const std::wstring line = L"WindowsTerminal   文件   编辑   视图      14:32";

    Settings settings; // the default glass and material
    const int cols = 3, gap = 16;
    const int outW = cols * kW + (cols + 1) * gap;
    // Each picture: a glass at a few places across it (the bright and the dark parts), old and new.
    const int spots = 3;
    const int outH = int(pictures.size()) * spots * (kH + gap) + gap;
    std::vector<uint8_t> out(size_t(outW) * outH * 4, 255);
    int row = 0;
    for (const Picture& pic : pictures) {
        const auto tex = MakeBgraTexture(gpu, pic.w, pic.h, pic.bgra);
        for (int s = 0; s < spots; ++s, ++row) {
            const int ox = 80 + s * (pic.w - kW - 160) / std::max(1, spots - 1), oy = 40 + s * (pic.h - kH - 80) / std::max(1, spots - 1);
            const float behind = MeanLuma(pic, ox + kInset, oy + kInset, ox + kW - kInset, oy + kH - kInset);
            const float luma = GlassLuma(settings, behind, MaterialSurface::Taskbar);
            for (int col = 0; col < cols; ++col) {
                const bool fresh = col >= 1;
                const bool dark = fresh ? GlassInkDark(luma, luma > kGlassFirstInkAt) : luma > 0.46f;
                GlassParams p = ParamsFor(settings, 1.f, float(kInset), MaterialSurface::Taskbar);
                p.radius = float(kH - 2 * kInset) / 2;
                if (fresh)
                    SetGlassLegibility(p, dark);
                if (col == 1)
                    p.appearance = 0; // the bounds alone
                GlassRenderer glass(GlassRenderer::Offscreen{}, gpu, kW, kH);
                glass.UpdateBackdrop(tex.get(), ox, oy);
                glass.Present(p, [&](ID2D1DeviceContext2* d2d) {
                    winrt::com_ptr<ID2D1SolidColorBrush> ink;
                    d2d->CreateSolidColorBrush(dark ? D2D1::ColorF(0x1D1D1F, 0.88f) : D2D1::ColorF(0xFFFFFF, 0.95f), ink.put());
                    d2d->DrawText(line.c_str(), UINT32(line.size()), format.get(),
                                  D2D1::RectF(kInset + 24.f, float(kInset), float(kW - kInset), float(kH - kInset)), ink.get());
                });
                const auto img = ReadbackBgra(gpu, glass.OffscreenTarget());
                const int dx = gap + col * (kW + gap), dy = gap + row * (kH + gap);
                for (int y = 0; y < kH; ++y)
                    for (int x = 0; x < kW; ++x) {
                        const uint8_t* g = &img.pixels[(size_t(y) * kW + x) * 4];
                        const uint8_t* b = &pic.bgra[(size_t(oy + y) * pic.w + ox + x) * 4];
                        uint8_t* o = &out[(size_t(dy + y) * outW + dx + x) * 4];
                        const float a = g[3] / 255.f;
                        for (int c = 0; c < 3; ++c)
                            o[c] = uint8_t(std::min(255.f, g[c] + b[c] * (1 - a)));
                        o[3] = 255;
                    }
            }
        }
        std::fwprintf(stdout, L"%ls\n", pic.name.c_str());
    }
    SavePng(argv[1], outW, outH, out);
    std::fwprintf(stdout, L"wrote %ls (%d x %d): old | bounds only | appearance + bounds\n", argv[1], outW, outH);
    return 0;
}
