// The menu bar's right island additions (dev_docs/05-menu-bar-islands.md §10): the status capsule
// (menuBarStatusCapsule: the network, the volume and the battery as one entry opening the control
// centre), and the tray entry opening out to its icons under the pointer.
#include "ui/menu_bar.h"

#include "render/wifi_glyph.h"
#include "shell/keyboard_hook.h"
#include "shell/tray_model.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace vitro {

namespace {

// Segoe Fluent Icons' speaker: muted, or its waves by the volume.
const wchar_t* SpeakerGlyph(const SystemStatus& s)
{
    if (s.muted || s.volume <= 0)
        return L"";
    return s.volume < 34 ? L"" : s.volume < 67 ? L"" : L"";
}

std::wstring BatteryPercent(const SystemStatus& s) { return s.batteryPercent < 0 ? std::wstring() : std::to_wstring(s.batteryPercent) + L"%"; }

} // namespace

void MenuBar::SetStatusCapsule(bool on)
{
    if (on == statusCapsule_)
        return;
    statusCapsule_ = on;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

// The fan, the speaker (where there is a playback device) and the battery with its percentage (where
// there is one), CapsuleGap() apart; `label` measures the percentage.
float MenuBar::StatusCapsuleWidth(Label& label) const
{
    float w = NetworkMarkWidth();
    if (status_.audio)
        w += CapsuleGap() + MarkH() + 2 * ContentScale();
    if (status_.battery) {
        label = MeasureLabel(BatteryPercent(status_), StatusTextPx());
        w += CapsuleGap() + BatteryW() + (label.width > 0 ? PairGap() + label.width : 0);
    }
    return w;
}

float MenuBar::NetworkMarkWidth() const { return !status_.airplane && (!status_.connected || status_.wifi) ? FanR() * 1.33f : MarkH(); }

void MenuBar::PaintNetworkMark(Canvas& c, float cx, float mid, D2D1_COLOR_F ink) const
{
    const float markH = MarkH(), fanR = FanR();
    const D2D1_RECT_F glyph = GlyphBox(cx, mid);
    if (status_.airplane)
        c.Glyph(L"", glyph, markH, ink);
    else if (status_.connected && !status_.wifi)
        c.Glyph(L"", glyph, markH, ink);
    else
        c.WifiFan(cx, mid - 0.01425f * fanR, fanR, status_.connected ? WifiSteps(status_.signal) : 0, ink);
}

void MenuBar::PaintStatusCapsule(Canvas& c, const Item& it, D2D1_COLOR_F ink)
{
    const float mid = height_ / 2, markH = MarkH(), gap = StatusGap(), capGap = CapsuleGap();
    float x = it.left + gap / 2;
    const float fan = NetworkMarkWidth();
    PaintNetworkMark(c, x + fan / 2, mid, ink);
    x += fan;
    if (status_.audio) {
        x += capGap;
        const float w = markH + 2 * ContentScale();
        c.Glyph(SpeakerGlyph(status_), GlyphBox(x + w / 2, mid), markH, ink);
        x += w;
    }
    if (status_.battery) { // as the battery entry: the percentage, then the symbol
        x += capGap;
        const Label& m = it.label;
        if (m.width > 0) {
            c.Text(BatteryPercent(status_), D2D1::RectF(x + m.dx, m.dy, x + m.width + gap / 2, height_ + m.dy), m.size, ink, DWRITE_FONT_WEIGHT_MEDIUM);
            x += m.width + PairGap();
        }
        c.Battery(D2D1::RectF(x, mid - markH / 2, x + BatteryW(), mid + markH / 2), status_.batteryPercent, status_.charging, ink);
    }
}

// ---- the unread count on the clock ----

void MenuBar::SetNotifyInClock(bool on)
{
    if (on == notifyInClock_)
        return;
    notifyInClock_ = on;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

namespace {
std::wstring BadgeCount(int unread) { return unread > 99 ? L"99+" : std::to_wstring(unread); }
} // namespace

float MenuBar::ClockBadgeWidth() const
{
    if (!notifyInClock_ || unread_ <= 0)
        return 0;
    const float badgeH = BadgeH(), badgeText = BadgeTextPx();
    const float text = std::ceil(TextWidth(BadgeCount(unread_), true) * badgeText / TextPx());
    return BadgeGap() + std::max(badgeH, text + 7 * ContentScale());
}

// A red capsule with the count at the clock's right end (MenuBar::Layout made room for it).
void MenuBar::PaintClockBadge(Canvas& c, const Item& it)
{
    const float wide = ClockBadgeWidth();
    if (wide <= 0)
        return;
    const float badgeH = BadgeH(), w = wide - BadgeGap(), mid = height_ / 2, right = it.right - StatusGap() / 2;
    const D2D1_RECT_F badge = D2D1::RectF(right - w, mid - badgeH / 2, right, mid + badgeH / 2);
    c.Fill(badge, badgeH / 2, D2D1::ColorF(1.0f, 0.27f, 0.23f));
    const bool halo = c.halo;
    c.halo = false;
    c.Text(BadgeCount(unread_), badge, BadgeTextPx(), D2D1::ColorF(D2D1::ColorF::White), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    c.halo = halo;
}

// ---- the tray entry (dropdown `•••` or click-locked inline `‹` / `›`) ----

void MenuBar::SetTrayStyle(MenuBarTrayStyle style)
{
    if (style == trayStyle_)
        return;
    trayStyle_ = style;
    if (trayStyle_ != MenuBarTrayStyle::Inline) {
        CloseInlineTray();
        trayOpen_ = {};
        inlineTray_.clear();
        inlineVisible_ = 0;
        inlineOverflow_ = false;
    }
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

float MenuBar::InlineTrayWidth() const
{
    if (trayStyle_ != MenuBarTrayStyle::Inline)
        return 0.f;
    return float(inlineVisible_ + (inlineOverflow_ ? 1u : 0u)) * InlinePitch();
}

void MenuBar::RemoveTrayWatcher()
{
    if (trayWatcherToken_ > 0) {
        KeyboardHook::Instance().RemoveMouseDownWatcher(trayWatcherToken_);
        trayWatcherToken_ = 0;
    }
}

void MenuBar::RefreshInlineTray()
{
    if (trayStyle_ != MenuBarTrayStyle::Inline)
        return;
    if (!trayWanted_ && trayOpen_.value <= 0.01f)
        return; // read when opened
    auto icons = inlineTrayIcons ? inlineTrayIcons() : decltype(inlineTray_){};
    const bool same = icons.size() == inlineTray_.size() && std::ranges::equal(icons, inlineTray_, [](const auto& a, const auto& b) {
                          return a->recordId == b->recordId && a->imageVersion == b->imageVersion;
                      });
    if (same)
        return;
    inlineTray_ = std::move(icons);
    if (inlineTray_.empty())
        CloseInlineTray();
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::ToggleInlineTray(RECT anchor)
{
    if (trayStyle_ != MenuBarTrayStyle::Inline) {
        if (onTray)
            onTray(anchor, rect_);
        return;
    }
    if (trayWanted_) {
        CloseInlineTray();
        return;
    }
    inlineTray_ = inlineTrayIcons ? inlineTrayIcons() : decltype(inlineTray_){};
    if (inlineTray_.empty()) {
        if (onTray)
            onTray(anchor, rect_);
        return;
    }
    trayWanted_ = true;
    Layout();
    if (inlineVisible_ == 0) {
        // Too narrow to expand even one icon inline: fall back directly to the dropdown glass panel.
        trayWanted_ = false;
        inlineTray_.clear();
        inlineOverflow_ = false;
        Layout();
        if (onTray)
            onTray(anchor, rect_);
        return;
    }
    if (!trayWatcherToken_)
        if (HWND hwnd = surface_.Hwnd())
            trayWatcherToken_ = KeyboardHook::Instance().AddMouseDownWatcher(hwnd, kTrayOutsideClickMsg);
    surface_.Invalidate();
}

void MenuBar::CloseInlineTray()
{
    RemoveTrayWatcher();
    inlineHoverPart_ = InlineTrayPart::None;
    inlineHoverIcon_ = 0;
    if (!trayWanted_ && trayOpen_.value <= 0.01f)
        return;
    trayWanted_ = false;
    if (onTrayHover)
        onTrayHover(nullptr, {});
    surface_.Invalidate();
}

void MenuBar::OnTrayOutsideClick(POINT screen)
{
    if (!trayWanted_ || trayStyle_ != MenuBarTrayStyle::Inline)
        return;
    if (PtInRect(&rect_, screen))
        return;
    if (trayPopupVisible && trayPopupVisible())
        return; // user is interacting with a tray icon's context menu or the overflow panel
    CloseInlineTray();
}

bool MenuBar::StepInlineTray(double nowMs)
{
    const float before = trayOpen_.value;
    const bool wantOpen = trayStyle_ == MenuBarTrayStyle::Inline && trayWanted_ && (inlineVisible_ > 0 || inlineOverflow_);
    trayOpen_.Step(wantOpen, nowMs);
    if (trayOpen_.value != before)
        Layout(); // the entries left of it move with it
    if (!trayOpen_.moving && trayOpen_.value <= 0.001f && !inlineTray_.empty() && !trayWanted_) {
        inlineTray_.clear(); // closed: read fresh next time
        inlineVisible_ = 0;
        inlineOverflow_ = false;
        Layout();
    }
    return trayOpen_.moving;
}

void MenuBar::PaintTrayDots(Canvas& c, float cx, float cy, D2D1_COLOR_F ink) const
{
    const float s = ContentScale();
    const float r = 1.45f * s;
    const float step = 4.4f * s;
    c.Circle(cx - step, cy, r, ink);
    c.Circle(cx, cy, r, ink);
    c.Circle(cx + step, cy, r, ink);
}

// Popup mode: macOS-style `•••` trigger (fixed width, opens centered dropdown panel).
// Inline mode: `‹` (collapsed) / `›` (expanded & locked) with icons expanding leftwards and optional `•••` overflow.
void MenuBar::PaintTrayEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink, D2D1_COLOR_F plate)
{
    const float mid = height_ / 2, gap = StatusGap(), markH = MarkH(), right = it.right - gap / 2;
    const float triggerCx = right - markH / 2;
    if (trayStyle_ == MenuBarTrayStyle::Popup) {
        PaintTrayDots(c, triggerCx, mid, ink);
        return;
    }
    const float open = trayOpen_.value;
    const bool expanded = trayWanted_ || open >= 0.5f;
    const float pitch = InlinePitch(), iconSize = InlineIcon();
    if (open > 0.01f && hover_ >= 0 && size_t(hover_) < items_.size() && items_[size_t(hover_)].key == L"#tray" &&
        inlineHoverPart_ != InlineTrayPart::None) {
        const auto hit = InlineTrayHitAt(pointer_);
        if (hit.part == inlineHoverPart_ && hit.dipRect.right > hit.dipRect.left) {
            D2D1_COLOR_F p = plate;
            p.a *= pressed_ >= 0 && items_[size_t(pressed_)].key == L"#tray" ? 1.f : 0.65f;
            c.Fill(D2D1::RectF(hit.dipRect.left, PlateInset(), hit.dipRect.right, height_ - PlateInset()), PlateRadius(), p);
        }
    }
    c.Glyph(expanded ? L"\uE76C" : L"\uE76B", GlyphBox(triggerCx, mid), markH * 0.85f, ink);
    if (open <= 0.01f)
        return;
    float x = it.left + gap / 2;
    if (inlineOverflow_) {
        D2D1_COLOR_F dotInk = ink;
        dotInk.a *= open;
        PaintTrayDots(c, x + pitch * 0.5f, mid, dotInk);
        x += pitch;
    }
    const size_t shown = std::min(inlineVisible_, inlineTray_.size());
    for (size_t idx = 0; idx < shown; ++idx) {
        const auto& icon = inlineTray_[idx];
        if (icon->image && !icon->image->Empty()) {
            const D2D1_RECT_F r = D2D1::RectF(x + (pitch - iconSize) / 2, mid - iconSize / 2, x + (pitch + iconSize) / 2, mid + iconSize / 2);
            const std::wstring key = L"inline:" + icon->recordId + L":" + std::to_wstring(icon->imageVersion) + (monochrome_ ? L":m" : L"");
            if (monochrome_) {
                D2D1_COLOR_F faded = ink;
                faded.a *= open;
                if (!c.Cached(key))
                    c.ImageMask(key, MenuBarMask(*icon->image), r, faded);
                else
                    c.ImageMask(key, IconImage{}, r, faded); // cached: the image is not read again
            } else {
                c.Image(key, *icon->image, r, open);
            }
        }
        x += pitch;
    }
}

MenuBar::InlineTrayHit MenuBar::InlineTrayHitAt(POINT pt) const
{
    InlineTrayHit out;
    if (trayStyle_ != MenuBarTrayStyle::Inline || trayOpen_.value < 0.85f || pt.x < 0)
        return out;
    const int i = ItemAt(pt);
    if (i < 0 || items_[size_t(i)].key != L"#tray")
        return out;
    const Item& it = items_[size_t(i)];
    const float gap = StatusGap(), pitch = InlinePitch(), markH = MarkH();
    const float pxDip = float(pt.x) / scale_;
    auto screenFor = [&](float l, float r) {
        return RECT{rect_.left + LONG(std::lround(l * scale_)), rect_.top, rect_.left + LONG(std::lround(r * scale_)), rect_.bottom};
    };
    const float chevronLeft = it.right - gap - markH;
    if (pxDip >= chevronLeft) {
        out.part = InlineTrayPart::Chevron;
        out.dipRect = D2D1::RectF(chevronLeft, 0.f, it.right, height_);
        out.screenRect = screenFor(chevronLeft, it.right);
        return out;
    }
    const float rel = pxDip - (it.left + gap / 2);
    if (rel < 0.f)
        return out;
    const size_t rawSlot = size_t(rel / pitch);
    const size_t shown = std::min(inlineVisible_, inlineTray_.size());
    const size_t totalSlots = shown + (inlineOverflow_ ? 1u : 0u);
    if (rawSlot >= totalSlots) {
        out.part = InlineTrayPart::Chevron;
        out.dipRect = D2D1::RectF(chevronLeft, 0.f, it.right, height_);
        out.screenRect = screenFor(chevronLeft, it.right);
        return out;
    }
    const float l = it.left + gap / 2 + float(rawSlot) * pitch;
    const float r = l + pitch;
    out.dipRect = D2D1::RectF(l, 0.f, r, height_);
    out.screenRect = screenFor(l, r);
    if (inlineOverflow_ && rawSlot == 0) {
        out.part = InlineTrayPart::Overflow;
        return out;
    }
    out.part = InlineTrayPart::Icon;
    out.iconIndex = inlineOverflow_ ? rawSlot - 1 : rawSlot;
    return out;
}

std::shared_ptr<const TrayIcon> MenuBar::InlineTrayAt(POINT pt, RECT* cell) const
{
    const auto hit = InlineTrayHitAt(pt);
    if (hit.part != InlineTrayPart::Icon || hit.iconIndex >= inlineTray_.size())
        return nullptr;
    if (cell)
        *cell = hit.screenRect;
    return inlineTray_[hit.iconIndex];
}

} // namespace vitro
