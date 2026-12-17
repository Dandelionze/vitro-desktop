// A widget's face off screen, for the settings app (dev_docs/06-core-previews.md): the same paint as
// on the desktop (DesktopWidgets::Paint), over clear glass, with Core's data now, or what the settings
// app gives in its place (WidgetFaceExample); what a person writes into a widget (notes, reminders) is
// an example, as the gallery has no widget of its own.
#include "ui/widget_internal.h"

#include "localization.h"
#include "ui/offscreen_canvas.h"

#include <ctime>

namespace vitro {

using namespace widget_detail;

namespace {

// What the gallery shows of the kinds that hold what a person wrote (the settings app's examples).
WidgetContent ExampleContent(WidgetKind kind)
{
    WidgetContent c;
    if (kind == WidgetKind::Notes)
        c.text = std::wstring(Tr(L"Design review by Friday")) + L"\n" + Tr(L"Change the wallpaper") + L"\n" + Tr(L"Try the frosted preset");
    if (kind == WidgetKind::Reminders)
        c.items = {{Tr(L"Take desktop screenshots"), false}, {Tr(L"Tidy this week's meeting notes"), false}, {Tr(L"Book weekend movie tickets"), true}};
    return c;
}

} // namespace

std::vector<uint8_t> DesktopWidgets::RenderFacePng(WidgetKind kind, WidgetSpan span, bool darkInk, float scale, const WidgetFaceExample& example)
{
    if (!WidgetSupports(kind, span))
        span = NormalizeWidgetSpan(kind, span);
    if (!preview_)
        preview_ = std::make_unique<OffscreenCanvas>();
    WidgetContent content = ExampleContent(kind);
    std::vector<WidgetHit> hits;
    const float width = WidgetWidth(span), height = WidgetHeight(span);
    // Core's readings, but what the settings app gives in their place.
    WidgetWorld world = world_;
    if (kind == WidgetKind::AiUsage) {
        // Keep account labels and real quotas out of the settings app's preview images.
        world.accounts = {};
        const int64_t now = std::time(nullptr) * 1000;
        const auto sample = [now](double used) {
            return accounts::Quota{accounts::QuotaWindow{used, now + 135 * 60000}, accounts::QuotaWindow{used + 20, now + 80 * 3600000}};
        };
        world.accounts.codex.quota = sample(22);
        world.accounts.claude.quota = sample(36);
        world.accounts.antigravity.quota = sample(14);
    }
    if (example.bluetooth) {
        world.bluetooth = *example.bluetooth;
        world.bluetoothRead = true;
    }
    if (example.drives) {
        world.drives = *example.drives;
        SortDrives(world.drives);
        world.storageRead = true;
    }
    if (example.bin) {
        world.bin = *example.bin;
        world.storageRead = true;
    }
    content.cities = example.cities;
    return preview_->RenderPng(width, height, scale, [&](Canvas& c) {
        c.theme = Theme::For(darkInk);
        c.inkDark = darkInk ? 1.f : 0.f;
        const auto bounds = D2D1::RectF(0, 0, width, height);
        c.Clip(bounds);
        if (WidgetReads(kind, WidgetFeed::ZoneTime))
            world.now = ResolveWidgetClockTime();
        else
            GetLocalTime(&world.now);
        world.city = ResolveWidgetCity();
        PaintWidget(c, kind, LegacySize(span), material_, content, world, hits);
        c.Unclip();
        c.MaskRounded(bounds, kWidgetRadius);
    });
}

} // namespace vitro
