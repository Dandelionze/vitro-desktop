#include "ui/glass_menu.h"

#include "log.h"
#include "render/ui_font.h"

#include <windowsx.h>

#include <algorithm>

namespace vitro {

namespace {

// Rows inset from the glass by kPad; their plates concentric with its corners.
constexpr float kRadius = 14, kPad = 6, kRowH = 32, kSepH = 11, kHeaderH = 28, kTextPx = 13.5f, kGutter = 24, kMinW = 200, kMaxW = 360, kChevron = 18;
// The keys' column (an app's own menu): its text size, the gap left of it, and a wider limit for it.
constexpr float kKeyPx = 12, kKeyGap = 28, kMaxKeyedW = 460;
// A submenu opens once the pointer rests on its row; an open one waits longer before another row takes
// its place, so the pointer can cross the rows between on its way to it.
constexpr UINT_PTR kChildTimer = 0x5A10;
constexpr UINT kChildOpenMs = 120, kChildSwitchMs = 320;

D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

bool Choosable(const MenuEntry& e) { return !e.text.empty() && !e.disabled && !e.header; }
bool Opens(const MenuEntry& e) { return !e.children.empty(); }

} // namespace

GlassMenu::GlassMenu(HINSTANCE instance) : instance_(instance), surface_(instance, L"Vitro Menu", true)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] { Close(); };
    surface_.SetRadius(kRadius);
}

GlassMenu::GlassMenu(HINSTANCE instance, GlassMenu* parent, SubmenuKey) : instance_(instance), parent_(parent), surface_(instance, L"Vitro Menu", false)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] {
        GlassMenu* root = this;
        while (root->parent_)
            root = root->parent_;
        root->Close();
    };
    surface_.SetRadius(kRadius);
}

GlassMenu::~GlassMenu() = default;

D2D1_SIZE_F GlassMenu::Size(float scale) const
{
    if (!dwrite_)
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    float text = 0, keys = 0, h = 2 * kPad;
    for (const MenuEntry& e : entries_) {
        h += e.text.empty() ? kSepH : e.header ? kHeaderH : kRowH;
        if (!e.text.empty())
            text =
                std::max(text, MeasureUiText(dwrite_.get(), e.text, kTextPx * scale, e.header ? DWRITE_FONT_WEIGHT_MEDIUM : DWRITE_FONT_WEIGHT_NORMAL) / scale);
        if (!e.shortcut.empty())
            keys = std::max(keys, MeasureUiText(dwrite_.get(), e.shortcut, kKeyPx * scale, DWRITE_FONT_WEIGHT_NORMAL) / scale);
    }
    const float keyColumn = shortcuts_ ? std::ceil(keys) + kKeyGap : 0;
    float w = std::clamp(std::ceil(text) + keyColumn + 2 * kPad + 2 * 12 + (marks_ ? kGutter : 0) + (chevrons_ ? kChevron : 0), kMinW,
                         shortcuts_ ? kMaxKeyedW : kMaxW);
    return D2D1::SizeF(w, h);
}

void GlassMenu::RebuildRows(float widthDip)
{
    rows_.assign(entries_.size(), D2D1::RectF(0, 0, 0, 0));
    float y = kPad - scroll_;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const MenuEntry& e = entries_[i];
        if (e.text.empty()) {
            y += kSepH;
            continue;
        }
        const float rowH = e.header ? kHeaderH : kRowH;
        rows_[i] = D2D1::RectF(kPad, y, widthDip - kPad, y + rowH);
        y += rowH;
    }
}

RECT GlassMenu::ComputeRect(POINT at, MenuPlace place, D2D1_SIZE_F size, float scale) const
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& work = mi.rcWork;
    // Taller than the work area (a long overflow list): it scrolls.
    const LONG w = LONG(std::lround(size.width * scale)), gap = LONG(std::lround(4 * scale));
    const LONG h = std::min(LONG(std::lround(size.height * scale)), LONG(work.bottom - work.top) - 2 * gap);
    LONG x = 0, y = 0;
    if (place == MenuPlace::Right || place == MenuPlace::RightCentered || place == MenuPlace::Left || place == MenuPlace::LeftCentered) {
        const bool right = place == MenuPlace::Right || place == MenuPlace::RightCentered;
        const bool centered = place == MenuPlace::RightCentered || place == MenuPlace::LeftCentered;
        x = right ? at.x + gap : at.x - gap - w;
        if (right && x + w > work.right)
            x = at.x - gap - w;
        if (!right && x < work.left)
            x = at.x + gap;
        y = centered ? at.y - h / 2 : at.y;
    } else {
        const bool below = place == MenuPlace::Below || place == MenuPlace::BelowCentered;
        const bool centered = place == MenuPlace::AboveCentered || place == MenuPlace::BelowCentered;
        x = centered ? at.x - w / 2 : at.x;
        y = below ? at.y + gap : at.y - gap - h;
        if (below && y + h > work.bottom)
            y = at.y - gap - h; // no room below: above the point
        if (!below && y < work.top)
            y = at.y + gap;
        if (x + w > work.right)
            x = centered ? work.right - w : at.x - w;
    }
    x = std::clamp(x, work.left, std::max(work.left, work.right - w));
    y = std::clamp(y, work.top, std::max(work.top, work.bottom - h));
    return RECT{x, y, x + w, y + h};
}

void GlassMenu::Reset(std::vector<MenuEntry> entries)
{
    for (size_t i = 0; i < entries_.size(); ++i)
        if (!entries_[i].icon.Empty())
            surface_.ForgetImage(L"menu|" + std::to_wstring(i));
    entries_ = std::move(entries);
    rows_.assign(entries_.size(), D2D1::RectF(0, 0, 0, 0));
    scroll_ = 0;
    hover_ = pressed_ = -1;
    hoverAnim_.clear();
    marks_ = std::ranges::any_of(entries_, [](const MenuEntry& e) { return e.checked || !e.icon.Empty(); });
    chevrons_ = std::ranges::any_of(entries_, Opens);
    shortcuts_ = std::ranges::any_of(entries_, [](const MenuEntry& e) { return !e.shortcut.empty(); });
}

void GlassMenu::Open(std::vector<MenuEntry> entries, POINT at, MenuPlace place, std::function<void(int)> onPick, std::function<void()> onClosed)
{
    ++sessionGen_;
    CloseChild();
    if (surface_.Visible()) {
        // Replaced by another menu: the old one closes as if dismissed (its owner hears of it).
        auto closed = std::move(onClosed_);
        onClosed_ = nullptr;
        onPick_ = nullptr;
        surface_.Hide(false);
        if (closed)
            closed();
    }
    Reset(std::move(entries));
    onPick_ = std::move(onPick);
    onClosed_ = std::move(onClosed);
    anchor_ = at;
    place_ = place;

    const RECT probe{at.x, at.y, at.x + 1, at.y + 1};
    const float s = PopupScale(probe);
    const D2D1_SIZE_F size = Size(s);
    contentH_ = size.height;
    const RECT rect = ComputeRect(at, place, size, s);
    surface_.Show(rect, true, at);
    Log(L"menu: opened (%zu rows)", entries_.size());
}

bool GlassMenu::UpdateEntries(uint64_t expectedSessionGen, std::vector<MenuEntry> entries)
{
    if (!surface_.Visible() || expectedSessionGen != sessionGen_ || pressed_ >= 0)
        return false;
    CloseChild();
    Reset(std::move(entries));

    const RECT probe{anchor_.x, anchor_.y, anchor_.x + 1, anchor_.y + 1};
    const float s = PopupScale(probe);
    const D2D1_SIZE_F size = Size(s);
    contentH_ = size.height;
    const RECT rect = ComputeRect(anchor_, place_, size, s);
    viewH_ = float(rect.bottom - rect.top) / s;
    RebuildRows(float(rect.right - rect.left) / s);
    POINT cursor{};
    if (GetCursorPos(&cursor) && PtInRect(&rect, cursor))
        hover_ = RowAtDip(float(cursor.x - rect.left) / s, float(cursor.y - rect.top) / s);
    surface_.Move(rect, true);
    surface_.Invalidate();
    return true;
}

void GlassMenu::Close()
{
    if (parent_) {
        parent_->CloseChild();
        return;
    }
    if (!surface_.Visible())
        return;
    ++sessionGen_;
    CloseChild();
    surface_.Hide();
    auto closed = std::move(onClosed_);
    onClosed_ = nullptr;
    onPick_ = nullptr;
    if (closed)
        closed();
}

void GlassMenu::Pick(int index)
{
    if (index < 0 || index >= int(entries_.size()) || !Choosable(entries_[size_t(index)]))
        return;
    if (Opens(entries_[size_t(index)])) {
        OpenChild(index, true);
        return;
    }
    Choose(entries_[size_t(index)].id);
}

void GlassMenu::Choose(int id)
{
    ++sessionGen_;
    CloseChild();
    auto pick = std::move(onPick_);
    auto closed = std::move(onClosed_);
    onPick_ = nullptr;
    onClosed_ = nullptr;
    surface_.Hide();
    if (!parent_)
        Log(L"menu: picked %d", id);
    if (pick)
        pick(id);
    if (closed)
        closed();
}

// ---- submenus ----

void GlassMenu::OpenChild(int index, bool keyboard)
{
    KillTimer(surface_.Hwnd(), kChildTimer);
    if (index < 0 || size_t(index) >= entries_.size() || size_t(index) >= rows_.size() || !Opens(entries_[size_t(index)]) ||
        !Choosable(entries_[size_t(index)]))
        return;
    if (childRow_ != index || !child_ || !child_->Visible()) {
        CloseChild();
        if (!child_)
            child_ = std::make_unique<GlassMenu>(instance_, this, SubmenuKey{});
        GlassMenu& c = *child_;
        ++c.sessionGen_;
        c.Reset(entries_[size_t(index)].children);
        c.onPick_ = [this](int id) { Choose(id); };
        c.onClosed_ = nullptr;
        // Beside this menu, its first row level with the row it opens from; on the left when the right has no room.
        const RECT r = surface_.Rect();
        const float s = surface_.Scale();
        const POINT at{r.right, r.top + LONG(std::lround((rows_[size_t(index)].top - kPad) * s))};
        const RECT probe{at.x, at.y, at.x + 1, at.y + 1};
        const float cs = PopupScale(probe);
        const D2D1_SIZE_F size = c.Size(cs);
        c.contentH_ = size.height;
        RECT rect = c.ComputeRect(at, MenuPlace::Right, size, cs);
        if (rect.left < r.right)
            rect = c.ComputeRect(POINT{r.left, at.y}, MenuPlace::Left, size, cs);
        c.anchor_ = at;
        c.place_ = MenuPlace::Right;
        c.surface_.Show(rect, false, at);
        childRow_ = index;
        surface_.Invalidate();
    }
    childKeys_ = keyboard;
    if (keyboard && child_->hover_ < 0)
        child_->Move(1);
}

void GlassMenu::CloseChild()
{
    KillTimer(surface_.Hwnd(), kChildTimer);
    if (childRow_ < 0 && !(child_ && child_->Visible()))
        return;
    if (child_)
        child_->HideTree();
    childRow_ = -1;
    childKeys_ = false;
    surface_.Invalidate();
}

void GlassMenu::HideTree()
{
    CloseChild();
    onPick_ = nullptr;
    onClosed_ = nullptr;
    if (!surface_.Visible())
        return;
    ++sessionGen_;
    surface_.Hide();
}

void GlassMenu::ScheduleChild()
{
    if (hover_ == childRow_ && childRow_ >= 0) {
        KillTimer(surface_.Hwnd(), kChildTimer);
        return;
    }
    const bool opens = hover_ >= 0 && size_t(hover_) < entries_.size() && Opens(entries_[size_t(hover_)]);
    const bool open = child_ && child_->Visible();
    if (!opens && !open) {
        KillTimer(surface_.Hwnd(), kChildTimer);
        return;
    }
    SetTimer(surface_.Hwnd(), kChildTimer, open ? kChildSwitchMs : kChildOpenMs, nullptr);
}

void GlassMenu::SettleChild()
{
    KillTimer(surface_.Hwnd(), kChildTimer);
    POINT cursor{};
    if (child_ && child_->Visible() && GetCursorPos(&cursor)) {
        const RECT cr = child_->surface_.Rect();
        if (PtInRect(&cr, cursor))
            return; // the pointer made it to the submenu
    }
    const int target = hover_ >= 0 && size_t(hover_) < entries_.size() && Opens(entries_[size_t(hover_)]) ? hover_ : -1;
    if (target == childRow_)
        return;
    if (target < 0)
        CloseChild();
    else
        OpenChild(target, false);
}

bool GlassMenu::Key(WPARAM key)
{
    if (child_ && child_->Visible() && childKeys_)
        return child_->Key(key);
    switch (key) {
    case VK_ESCAPE: Close(); return true; // a submenu: back to the menu it came from
    case VK_LEFT:
        if (!parent_)
            return false;
        parent_->CloseChild();
        return true;
    case VK_RIGHT:
        if (hover_ >= 0 && size_t(hover_) < entries_.size() && Opens(entries_[size_t(hover_)]))
            OpenChild(hover_, true);
        return true;
    case VK_DOWN:
    case VK_UP: Move(key == VK_DOWN ? 1 : -1); return true;
    case VK_RETURN:
    case VK_SPACE: Pick(hover_); return true;
    default: return false;
    }
}

void GlassMenu::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    RECT rr = surface_.Rect();
    const float w = float(rr.right - rr.left) / c.scale, h = float(rr.bottom - rr.top) / c.scale;
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, w, h), kRadius, t.panel);
    rows_.assign(entries_.size(), D2D1::RectF(0, 0, 0, 0));
    const float plateR = kRadius - kPad;
    viewH_ = h;
    scroll_ = std::clamp(scroll_, 0.f, std::max(0.f, contentH_ - h));
    c.Clip(D2D1::RectF(0, kPad / 2, w, h - kPad / 2));
    float y = kPad - scroll_;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const MenuEntry& e = entries_[i];
        if (e.text.empty()) {
            c.Line(kPad + 12, y + kSepH / 2, w - kPad - 12, y + kSepH / 2, t.divider);
            y += kSepH;
            continue;
        }
        const float rowH = e.header ? kHeaderH : kRowH;
        D2D1_RECT_F row = D2D1::RectF(kPad, y, w - kPad, y + rowH);
        rows_[i] = row;
        y += rowH;
        float textLeft = row.left + 12 + (marks_ ? kGutter : 0);
        if (e.header) {
            c.Text(e.text, D2D1::RectF(textLeft, row.top, row.right - 12, row.bottom), 12, t.subtext, DWRITE_FONT_WEIGHT_MEDIUM);
            continue;
        }
        auto& f = hoverAnim_[int(i)];
        float hv = f.Step((int(i) == hover_ || int(i) == childRow_) && !e.disabled, c.now);
        if (f.moving)
            c.Continue();
        if (hv > 0.001f)
            c.Fill(row, plateR, Alpha(t.hover, hv));
        if (int(i) == pressed_ && !e.disabled)
            c.Fill(row, plateR, t.press);
        const D2D1_COLOR_F ink = e.disabled ? t.faint : t.text;
        float cy = (row.top + row.bottom) / 2;
        if (!e.icon.Empty())
            c.Image(L"menu|" + std::to_wstring(i), e.icon, D2D1::RectF(row.left + 10, cy - 8, row.left + 26, cy + 8), e.disabled ? 0.45f : 1);
        else if (e.checked)
            c.Glyph(L"\uE73E", D2D1::RectF(row.left + 8, cy - 9, row.left + 26, cy + 9), 12, ink);
        float textRight = row.right - 12 - (chevrons_ ? kChevron : 0);
        if (!e.shortcut.empty()) { // the keys, right-aligned: the text stops before them
            const float keysW = std::ceil(c.TextWidth(e.shortcut, kKeyPx));
            c.Text(e.shortcut, D2D1::RectF(textRight - keysW - 2, row.top, textRight, row.bottom), kKeyPx, e.disabled ? t.faint : t.subtext,
                   DWRITE_FONT_WEIGHT_NORMAL, 2);
            textRight -= keysW + kKeyGap;
        }
        c.Text(e.text, D2D1::RectF(textLeft, row.top, textRight, row.bottom), kTextPx, ink);
        if (Opens(e))
            c.Glyph(L"\uE76C", D2D1::RectF(row.right - 8 - kChevron, cy - 9, row.right - 8, cy + 9), 10, e.disabled ? t.faint : t.subtext);
    }
    c.Unclip();
}

int GlassMenu::RowAtDip(float x, float y) const
{
    for (size_t i = 0; i < rows_.size() && i < entries_.size(); ++i) {
        const D2D1_RECT_F& r = rows_[i];
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom && Choosable(entries_[i]))
            return int(i);
    }
    return -1;
}

int GlassMenu::RowAt(POINT pt) const
{
    const float s = surface_.Scale();
    return RowAtDip(float(pt.x) / s, float(pt.y) / s);
}

void GlassMenu::Move(int step)
{
    const int n = int(entries_.size());
    if (n == 0)
        return;
    int i = hover_;
    for (int tries = 0; tries < n; ++tries) {
        i = i < 0 ? (step > 0 ? 0 : n - 1) : (i + step + n) % n;
        if (Choosable(entries_[size_t(i)])) {
            hover_ = i;
            // Keep it in view (rows_ are where the last frame drew them).
            if (size_t(i) < rows_.size()) {
                const D2D1_RECT_F& r = rows_[size_t(i)];
                if (r.bottom > r.top) {
                    if (r.top < kPad)
                        scroll_ -= kPad - r.top;
                    else if (r.bottom > viewH_ - kPad)
                        scroll_ += r.bottom - (viewH_ - kPad);
                }
            }
            surface_.Invalidate();
            return;
        }
    }
}

bool GlassMenu::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && surface_.Visible())
            Close();
        return false;
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        int h = RowAt(pt);
        if (parent_)
            parent_->childKeys_ = true; // the pointer in a submenu: so are the keys
        else if (h != childRow_)
            childKeys_ = false;
        if (h != hover_) {
            hover_ = h;
            surface_.Invalidate();
            ScheduleChild();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover_ = pressed_ = -1;
        surface_.Invalidate();
        return true;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        pressed_ = RowAt(pt);
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        int h = RowAt(pt);
        bool same = h >= 0 && h == pressed_;
        pressed_ = -1;
        surface_.Invalidate();
        if (same && Opens(entries_[size_t(h)]))
            OpenChild(h, false);
        else if (same)
            Pick(h);
        return true;
    }
    case WM_TIMER:
        if (w != kChildTimer)
            return false;
        SettleChild();
        return true;
    case WM_MOUSEWHEEL:
        scroll_ -= float(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA * kRowH * 3;
        surface_.Invalidate();
        return true;
    case WM_KEYDOWN: return Key(w);
    default: break;
    }
    (void)result;
    return false;
}

} // namespace vitro
