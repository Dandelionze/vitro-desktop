#include "ui/fence_internal.h"

#include "localization.h"

#include <algorithm>
#include <string>

namespace vitro {

using namespace fence_detail;

namespace {

constexpr float kTitlePad = 14, kTitleSize = 13, kNameSize = 11, kListNameSize = 12;
constexpr float kNameH = 30; // two short lines under an icon would crowd: one, trimmed

std::wstring FenceIconKey(const FolderItem& it) { return L"fence:" + it.path + L"|" + std::to_wstring(it.modified); }

} // namespace

void DesktopFences::Paint(Box& b, Canvas& c)
{
    const RECT rect = b.surface->Rect();
    const float w = float(rect.right - rect.left) / c.scale, h = float(rect.bottom - rect.top) / c.scale;
    if (!b.popup) {
        PaintBody(b, c, w, h);
        return;
    }
    // A docked fence's drawer: its band against the edge stays, the body grows out from behind it;
    // the glass and what is drawn are cut to the part shown, never in the shadow's margin around it.
    StepReveal(b, c);
    const D2D1_RECT_F shown = FenceRevealed(b.data.dock, w, h, b.reveal);
    b.surface->SetShapes({ShapeDip{shown, kFenceRadius}}, b.slideMs > 0);
    c.Clip(shown);
    PaintBody(b, c, w, h);
    c.Unclip();
}

void DesktopFences::PaintBand(Box& b, Canvas& c, const D2D1_RECT_F& band, bool divider)
{
    // The name and how many items it holds; on a side edge, a folder's glyph above the count.
    const Theme& t = c.theme;
    const std::wstring count = b.read && !b.missing ? std::to_wstring(b.order.size()) : std::wstring();
    const FenceDock dock = b.data.dock;
    if (dock == FenceDock::Left || dock == FenceDock::Right) {
        const float cx = (band.left + band.right) / 2;
        c.Glyph(L"\uE8B7", D2D1::RectF(band.left, band.top + 10, band.right, band.top + 34), 16, t.text); // Segoe Fluent: Folder
        if (!count.empty())
            c.Text(count, D2D1::RectF(cx - 16, band.top + 36, cx + 16, band.top + 52), 11, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
        if (divider) {
            const float x = dock == FenceDock::Left ? band.right - 0.5f : band.left + 0.5f;
            c.Line(x, band.top + 12, x, band.bottom - 12, t.divider);
        }
        return;
    }
    const float countW = count.empty() ? 0.f : c.TextWidth(count, 12) + 8;
    c.Text(b.data.title, D2D1::RectF(band.left + kTitlePad, band.top, band.right - kTitlePad - countW, band.bottom), kTitleSize, t.text,
           DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (!count.empty())
        c.Text(count, D2D1::RectF(band.right - kTitlePad - countW, band.top, band.right - kTitlePad, band.bottom), 12, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 2);
    if (divider) {
        const float y = dock == FenceDock::Bottom ? band.top + 0.5f : band.bottom - 0.5f;
        c.Line(band.left + 12, y, band.right - 12, y, t.divider);
    }
}

void DesktopFences::PaintBody(Box& b, Canvas& c, float w, float h)
{
    const Theme& t = c.theme;
    PaintBand(b, c, FenceTitleBand(b.data.dock, w, h), !b.data.rolledUp);
    if (b.dropHover) // files it would take are over it
        c.Stroke(D2D1::RectF(1, 1, w - 1, h - 1), kFenceRadius - 1, D2D1::ColorF(0x0A84FF, 0.9f), 2);
    if (b.data.rolledUp)
        return;

    const D2D1_RECT_F body = FenceBody(b.data.dock, w, h);
    if (b.missing || (b.read && b.order.empty())) {
        c.Text(Tr(b.missing ? L"Folder not found" : L"This folder is empty"), body, 12, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
        return;
    }
    if (!b.read)
        return;

    const FenceLayout l = LayoutFence(b.data.view, body, b.order.size());
    b.scroll = ClampFenceScroll(l, b.scroll);
    const int hot = b.pointer && b.press == Press::None ? FenceItemAt(l, b.pointer->x, b.pointer->y, b.scroll, b.order.size()) : -1;
    const bool icons = b.data.view == FenceView::Icons;
    c.Clip(body);
    for (size_t i = 0; i < b.order.size(); ++i) {
        const D2D1_RECT_F cell = FenceCell(l, i, b.scroll);
        if (cell.bottom < body.top || cell.top > body.bottom)
            continue;
        const FolderItem& it = b.items[b.order[i]];
        const D2D1_RECT_F plate = D2D1::RectF(cell.left + 2, cell.top + 2, cell.right - 2, cell.bottom - 2);
        if (it.path == b.selected)
            c.Fill(plate, icons ? 12.f : 8.f, t.cardHot);
        else if (int(i) == hot)
            c.Fill(plate, icons ? 12.f : 8.f, t.hover);
        D2D1_RECT_F icon, name;
        if (icons) {
            const float cx = (cell.left + cell.right) / 2, top = cell.top + (cell.bottom - cell.top - kFenceIcon - kNameH) / 2 + 4;
            icon = D2D1::RectF(cx - kFenceIcon / 2, top, cx + kFenceIcon / 2, top + kFenceIcon);
            name = D2D1::RectF(cell.left + 4, icon.bottom + 4, cell.right - 4, icon.bottom + 4 + kNameH / 2 + 4);
        } else {
            const float cy = (cell.top + cell.bottom) / 2;
            icon = D2D1::RectF(cell.left + 8, cy - kFenceListIcon / 2, cell.left + 8 + kFenceListIcon, cy + kFenceListIcon / 2);
            name = D2D1::RectF(icon.right + 8, cell.top, cell.right - 8, cell.bottom);
        }
        if (it.icon) {
            c.BeginInkArea(icon);
            c.Image(FenceIconKey(it), *it.icon, icon);
            c.EndInkArea();
        } else if (b.read) { // not readable (yet): the kind's glyph (Segoe Fluent: Folder, Page)
            c.Glyph(it.kind == FolderItemKind::Folder ? L"\uE8B7" : L"\uE7C3", icon, (icon.right - icon.left) * 0.8f, t.subtext);
        }
        c.Text(it.name, name, icons ? kNameSize : kListNameSize, t.text, DWRITE_FONT_WEIGHT_NORMAL, icons ? 1 : 0);
    }
    c.Unclip();

    // A thin bar on the right while the items go past the view.
    if (l.contentH > l.viewH + 0.5f && l.viewH > 0) {
        const float track = l.viewH - 8, thumb = std::max(24.f, track * l.viewH / l.contentH);
        const float y = body.top + 4 + (track - thumb) * (b.scroll / (l.contentH - l.viewH));
        c.Fill(D2D1::RectF(body.right - 6, y, body.right - 3, y + thumb), 1.5f, t.faint);
    }
}

} // namespace vitro
