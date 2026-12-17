// OffscreenCanvas on WARP: what a Canvas draws comes back as a PNG of the right size and pixels.
#include "ui/desktop_widgets.h"
#include "ui/offscreen_canvas.h"
#include "ui/widget_faces.h"

#include <gtest/gtest.h>
#include <wincodec.h>
#include <winrt/base.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace vitro;

namespace {

struct Decoded {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> bgra; // straight alpha
    const uint8_t* At(uint32_t x, uint32_t y) const { return bgra.data() + (size_t(y) * width + x) * 4; }
};

Decoded DecodePng(const std::vector<uint8_t>& png)
{
    Decoded out;
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IWICStream> stream;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICFormatConverter> converter;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) || FAILED(wic->CreateStream(stream.put())) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(png.data()), DWORD(png.size()))) ||
        FAILED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put())) ||
        FAILED(decoder->GetFrame(0, frame.put())) || FAILED(wic->CreateFormatConverter(converter.put())) ||
        FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&out.width, &out.height)))
        return {};
    out.bgra.resize(size_t(out.width) * out.height * 4);
    if (FAILED(converter->CopyPixels(nullptr, out.width * 4, UINT(out.bgra.size()), out.bgra.data())))
        return {};
    return out;
}

} // namespace

TEST(OffscreenCanvasRenderTest, DrawsAtTheScaleIntoAClearPng)
{
    OffscreenCanvas canvas;
    canvas.UseWarp();
    const std::vector<uint8_t> png = canvas.RenderPng(40, 20, 2.f, [](Canvas& c) {
        c.theme = Theme::For(false);
        c.Fill(D2D1::RectF(0, 0, 20, 20), 0, D2D1::ColorF(1, 0, 0, 1)); // the left half red
    });
    ASSERT_FALSE(png.empty());
    const Decoded image = DecodePng(png);
    ASSERT_EQ(image.width, 80u) << "40 DIP at 2 px per DIP";
    ASSERT_EQ(image.height, 40u);
    const uint8_t* red = image.At(10, 20);
    EXPECT_EQ(red[2], 255);
    EXPECT_EQ(red[1], 0);
    EXPECT_EQ(red[3], 255);
    EXPECT_EQ(image.At(70, 20)[3], 0) << "nothing drawn: clear";
}

TEST(OffscreenCanvasRenderTest, DrawsTextAndKeepsDrawingAfterwards)
{
    OffscreenCanvas canvas;
    canvas.UseWarp();
    auto text = [](Canvas& c) {
        c.theme = Theme::For(true);
        c.halo = false;
        c.Text(L"2 × 1", D2D1::RectF(0, 0, 80, 24), 16, D2D1::ColorF(0, 0, 0, 1), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    };
    for (int i = 0; i < 2; ++i) { // the device and the caches are kept for the next picture
        const Decoded image = DecodePng(canvas.RenderPng(80, 24, 1.f, text));
        ASSERT_EQ(image.width, 80u);
        size_t inked = 0;
        for (size_t p = 3; p < image.bgra.size(); p += 4)
            inked += image.bgra[p] > 128 ? 1 : 0;
        EXPECT_GT(inked, 20u) << "the text is there";
    }
}

TEST(OffscreenCanvasRenderTest, RefusesNothingAndTooLarge)
{
    OffscreenCanvas canvas;
    canvas.UseWarp();
    EXPECT_TRUE(canvas.RenderPng(0, 10, 1.f, [](Canvas&) {}).empty());
    EXPECT_TRUE(canvas.RenderPng(5000, 10, 1.f, [](Canvas&) {}).empty());
}

TEST(OffscreenCanvasRenderTest, AccountBookPreviewShowsSampleQuotaWithoutAccounts)
{
    DesktopWidgets widgets(GetModuleHandleW(nullptr));
    for (const WidgetSize size : {WidgetSize::Small, WidgetSize::Medium, WidgetSize::Large}) {
        const WidgetSpan span = SpanOf(size);
        const auto image = DecodePng(widgets.RenderFacePng(WidgetKind::AiUsage, span, true, 1.f));
        ASSERT_EQ(image.width, uint32_t(WidgetWidth(span)));
        ASSERT_EQ(image.height, uint32_t(WidgetHeight(span)));
        // The first quota bar is filled even with no account service. Large shows both providers.
        EXPECT_GT(image.At(32, size == WidgetSize::Small ? 76 : 99)[3], 128);
        if (size == WidgetSize::Large)
            EXPECT_GT(image.At(32, 273)[3], 128);
    }
}

// Every kind's face, off screen, as the settings app gets it (widget-face): something drawn, no
// failure. With VITRO_RENDER_OUT set, the pictures are written there to look at.
TEST(OffscreenCanvasRenderTest, PaintsEveryWidgetFace)
{
    OffscreenCanvas canvas;
    canvas.UseWarp();
    wchar_t outBuf[MAX_PATH]{};
    const bool dump = GetEnvironmentVariableW(L"VITRO_RENDER_OUT", outBuf, MAX_PATH) > 0;
    const std::filesystem::path out = outBuf;
    WidgetWorld world;
    GetLocalTime(&world.now);
    // The readings the settings app sends as examples (WidgetFaceExample).
    world.bluetooth = {{L"Headphones", BluetoothKind::Headset, 82}, {L"Mouse", BluetoothKind::Mouse, 18}};
    world.bluetoothRead = true;
    world.drives = {{.letter = L'C', .label = L"Windows", .total = 512ull << 30, .free = 182ull << 30, .system = true}};
    world.bin = {340ull << 20, 12};
    world.storageRead = true;
    for (size_t k = 0; k < kWidgetKindCount; ++k) {
        const auto kind = WidgetKind(k);
        for (const WidgetSize size : {WidgetSize::Small, WidgetSize::Medium, WidgetSize::Large}) {
            const WidgetSpan span = SpanOf(size);
            if (!WidgetSupports(kind, span))
                continue;
            WidgetContent content;
            std::vector<WidgetHit> hits;
            for (const bool dark : {false, true}) {
                const std::vector<uint8_t> png = canvas.RenderPng(WidgetWidth(span), WidgetHeight(span), 1.f, [&](Canvas& c) {
                    c.theme = Theme::For(dark);
                    c.inkDark = dark ? 1.f : 0.f;
                    PaintWidget(c, kind, size, WidgetMaterial::Glass, content, world, hits);
                });
                ASSERT_FALSE(png.empty()) << "kind " << k << " span " << span.cols << "x" << span.rows;
                const Decoded image = DecodePng(png);
                size_t inked = 0;
                for (size_t p = 3; p < image.bgra.size(); p += 4)
                    inked += image.bgra[p] > 0 ? 1 : 0;
                EXPECT_GT(inked, 0u) << "kind " << k << " drew nothing";
                if (dump && !dark) {
                    std::ofstream(out / ("face-" + std::to_string(k) + "-" + std::to_string(span.cols) + "x" + std::to_string(span.rows) + ".png"),
                                  std::ios::binary)
                        .write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
                }
            }
        }
    }
}
