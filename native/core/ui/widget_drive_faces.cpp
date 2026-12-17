// The disks and Recycle Bin widgets' faces.
#include "ui/widget_faces_internal.h"
#include "ui/widget_registry.h"

#include "localization.h"

#include <algorithm>
#include <cstdio>

namespace vitro {

namespace {

constexpr float kPad = 14, kTitleH = 18, kEject = 24;

// "512 MB", "86.4 GB", "931 GB", "1.82 TB": three figures at most.
std::wstring SizeText(uint64_t bytes)
{
    const double kb = 1024.0, v = double(bytes);
    const wchar_t* unit = L"KB";
    double n = v / kb;
    if (v >= kb * kb * kb * kb) {
        n = v / (kb * kb * kb * kb);
        unit = L"TB";
    } else if (v >= kb * kb * kb) {
        n = v / (kb * kb * kb);
        unit = L"GB";
    } else if (v >= kb * kb) {
        n = v / (kb * kb);
        unit = L"MB";
    }
    wchar_t b[32] = {};
    swprintf_s(b, n >= 100 ? L"%.0f %s" : n >= 10 ? L"%.1f %s" : L"%.2f %s", n, unit);
    return b;
}

float Used(const DriveSpace& d) { return d.total ? std::clamp(1.f - float(double(d.free) / double(d.total)), 0.f, 1.f) : 0.f; }
// Blue as macOS's storage bar, orange from 80 % used, red from 90 %.
D2D1_COLOR_F UsedColour(const WidgetPal& p, float used) { return used >= 0.9f ? p.red : used >= 0.8f ? p.orange : p.blue; }
const wchar_t* DriveGlyph(const DriveSpace& d) { return d.removable ? L"" : L""; }

std::vector<DriveSpace> ShownDrives(const WidgetFaceArgs& a)
{
    std::vector<DriveSpace> drives = a.world.drives;
    if (!WidgetOptionOn(WidgetKind::Disks, a.content, L"removable"))
        std::erase_if(drives, [](const DriveSpace& d) { return d.removable; });
    return drives;
}

// The eject symbol (a triangle over a bar) in a round button; its hit ejects the drive.
void EjectButton(const WidgetFaceArgs& a, const DriveSpace& d, D2D1_RECT_F r)
{
    a.c.Fill(r, (r.bottom - r.top) / 2, a.p.track);
    a.c.Text(L"⏏", r, 12, a.p.text, DWRITE_FONT_WEIGHT_NORMAL, 1);
    a.hits.push_back({r, L"eject:" + std::wstring(1, d.letter)});
}

// The system drive as a ring of what is used, its free space under it; a removable drive's eject at the top right.
void PaintDisksSmall(const WidgetFaceArgs& a, const std::vector<DriveSpace>& drives)
{
    const DriveSpace& d = drives.front();
    const float cx = a.fw / 2, cy = a.fh / 2 - 12, rad = 44, used = Used(d);
    a.c.Arc(cx, cy, rad, -90, 270, a.p.track, 9);
    if (used > 0.005f)
        a.c.Arc(cx, cy, rad, -90, -90 + 360.f * used, UsedColour(a.p, used), 9);
    a.c.Glyph(DriveGlyph(d), D2D1::RectF(cx - 14, cy - 24, cx + 14, cy + 4), 18, a.p.text);
    a.c.Text(std::wstring(1, d.letter) + L":", D2D1::RectF(cx - rad, cy + 2, cx + rad, cy + 20), 13, a.p.sub, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    a.c.Text(TrMessage(L"{0} free", SizeText(d.free).c_str()), D2D1::RectF(4, cy + rad + 10, a.fw - 4, cy + rad + 34), 15, a.p.text,
             DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    a.hits.push_back({D2D1::RectF(cx - rad, cy - rad, cx + rad, cy + rad), L"drive:" + std::wstring(1, d.letter)});
    const auto removable = std::ranges::find_if(drives, [](const DriveSpace& x) { return x.removable; });
    if (removable != drives.end())
        EjectButton(a, *removable, D2D1::RectF(a.fw - 10 - kEject, 10, a.fw - 10, 10 + kEject));
}

// A row per drive: its symbol and name, its free space, the bar of what is used; an eject button on a removable one.
void PaintDisksRows(const WidgetFaceArgs& a, const std::vector<DriveSpace>& drives)
{
    a.c.Text(Tr(L"Disks"), D2D1::RectF(kPad + 2, kPad - 2, a.fw - kPad, kPad + 16), 12.5f, a.p.sub, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const float top = kPad + kTitleH + 4, avail = a.fh - top - kPad;
    const int fit = std::max(1, int(avail / 36.f));
    const size_t count = std::min(drives.size(), size_t(fit));
    const float rowH = std::min(avail / float(count), 46.f);
    for (size_t i = 0; i < count; ++i) {
        const DriveSpace& d = drives[i];
        const float y = top + rowH * float(i), used = Used(d);
        const float right = a.fw - kPad - (d.removable ? kEject + 8 : 0);
        a.c.Glyph(DriveGlyph(d), D2D1::RectF(kPad, y, kPad + 20, y + 20), 14, a.p.text);
        a.c.Text(DriveName(d), D2D1::RectF(kPad + 24, y, right - 92, y + 20), 13, a.p.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        a.c.Text(TrMessage(L"{0} free", SizeText(d.free).c_str()), D2D1::RectF(right - 92, y, right, y + 20), 11.5f, a.p.sub, DWRITE_FONT_WEIGHT_NORMAL, 2);
        const D2D1_RECT_F track = D2D1::RectF(kPad + 24, y + 24, right, y + 29);
        a.c.Fill(track, 2.5f, a.p.track);
        if (used > 0.005f)
            a.c.Fill(D2D1::RectF(track.left, track.top, track.left + std::max(5.f, (track.right - track.left) * used), track.bottom), 2.5f,
                     UsedColour(a.p, used));
        if (d.removable)
            EjectButton(a, d, D2D1::RectF(a.fw - kPad - kEject, y + 2, a.fw - kPad, y + 2 + kEject));
        a.hits.push_back({D2D1::RectF(kPad, y - 2, right, y + rowH - 2), L"drive:" + std::wstring(1, d.letter)});
    }
}

} // namespace

void PaintDisksFace(const WidgetFaceArgs& a)
{
    const std::vector<DriveSpace> drives = ShownDrives(a);
    if (drives.empty()) {
        a.c.Glyph(L"", D2D1::RectF(0, a.fh / 2 - 40, a.fw, a.fh / 2 - 8), 24, a.p.sub);
        a.c.Text(Tr(a.world.storageRead ? L"No drives" : L"Reading drives…"), D2D1::RectF(kPad, a.fh / 2 + 2, a.fw - kPad, a.fh / 2 + 22), 13, a.p.sub,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        return;
    }
    if (a.size == WidgetSize::Small)
        PaintDisksSmall(a, drives);
    else
        PaintDisksRows(a, drives);
}

// The bin, full or empty; how many items and how much space. The wide one has an "Empty" button.
// Files dragged over it light it up: let go, and they go to the bin.
void PaintRecycleBinFace(const WidgetFaceArgs& a)
{
    const RecycleBinSize& bin = a.world.bin;
    const bool full = bin.items > 0;
    const std::wstring detail = full ? TrMessage(L"{0, plural, one {# item} other {# items}}", bin.items) : Tr(L"Empty");
    const D2D1_COLOR_F ink = full ? a.p.text : a.p.sub;
    if (a.content.dropHover)
        a.c.Fill(D2D1::RectF(0, 0, a.fw, a.fh), kWidgetRadius, WidgetAlpha(a.p.blue, 0.22f));
    if (a.size == WidgetSize::Small) {
        const float cx = a.fw / 2;
        a.c.Glyph(L"", D2D1::RectF(cx - 30, 22, cx + 30, 82), 44, ink);
        a.c.Text(Tr(L"Recycle Bin"), D2D1::RectF(kPad, 94, a.fw - kPad, 114), 14, a.p.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        a.c.Text(a.content.dropHover ? Tr(L"Drop to delete") : detail, D2D1::RectF(kPad, 116, a.fw - kPad, 134), 12, a.p.sub, DWRITE_FONT_WEIGHT_NORMAL, 1);
        if (full)
            a.c.Text(SizeText(bin.bytes), D2D1::RectF(kPad, 134, a.fw - kPad, 152), 12, a.p.sub, DWRITE_FONT_WEIGHT_NORMAL, 1);
        return;
    }
    const float cx = kPad + 54, cy = a.fh / 2;
    a.c.Glyph(L"", D2D1::RectF(cx - 40, cy - 40, cx + 40, cy + 40), 58, ink);
    const float x0 = kPad + 124;
    a.c.Text(Tr(L"Recycle Bin"), D2D1::RectF(x0, kPad + 6, a.fw - kPad, kPad + 28), 15, a.p.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    a.c.Text(a.content.dropHover ? Tr(L"Drop to delete") : detail, D2D1::RectF(x0, kPad + 32, a.fw - kPad, kPad + 50), 12.5f, a.p.sub);
    if (full)
        a.c.Text(SizeText(bin.bytes), D2D1::RectF(x0, kPad + 50, a.fw - kPad, kPad + 68), 12.5f, a.p.sub);
    const D2D1_RECT_F button = D2D1::RectF(x0, a.fh - kPad - 32, x0 + 96, a.fh - kPad);
    a.c.Fill(button, 16, full ? a.p.track : WidgetAlpha(a.p.track, 0.5f));
    a.c.Text(Tr(L"Empty", L"verb"), button, 13, full ? a.p.text : a.p.faint, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    if (full)
        a.hits.push_back({button, L"empty"});
}

} // namespace vitro
