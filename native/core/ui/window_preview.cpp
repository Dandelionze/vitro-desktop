#include "ui/window_preview.h"

#include "localization.h"

#include "clock.h"
#include "log.h"
#include "win32_path.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vitro {

namespace {

// DIP. A card: its title row, then the window's picture; cards side by side, inset from the glass.
constexpr float kRadius = 18, kPad = 8, kGap = 6, kCardPad = 8, kTitleH = 28, kImageH = 124, kMinImageW = 150, kMaxImageW = 228;
constexpr float kMemberRow = 28.f;
constexpr float kCardR = kRadius - kPad; // concentric with the glass
constexpr UINT_PTR kLeaveTimer = 0x5B01, kFadeTimer = 0x5B02, kPeekTimer = 0x5B03;
constexpr UINT kLeaveMs = 320, kFadeMs = 140, kPeekMs = 300; // the pointer rests a moment before a peek

D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

std::wstring TitleOf(HWND h)
{
    // Never GetWindowText: it sends a message to the window's thread, which may be hung.
    wchar_t buf[256] = {};
    int n = InternalGetWindowText(h, buf, 256);
    return std::wstring(buf, size_t(std::max(n, 0)));
}

void LogThumbFailure(std::unordered_set<HWND>& logged, HWND window, const wchar_t* op, HRESULT hr, SIZE source)
{
    if (logged.contains(window))
        return;
    if (logged.size() >= 256) {
        std::erase_if(logged, [](HWND h) { return !IsWindow(h); });
        if (logged.size() >= 256)
            logged.clear();
    }
    logged.insert(window);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const std::wstring exe = pid ? ProcessImagePath(pid) : L"";
    wchar_t cls[96] = {};
    GetClassNameW(window, cls, int(std::size(cls)));
    RECT win{};
    GetWindowRect(window, &win);
    Log(L"preview: %s failed for %p hr=0x%08X source=%ldx%ld exe=%s class=%s size=%ldx%ld", op, window, unsigned(hr), source.cx, source.cy,
        exe.empty() ? L"?" : exe.c_str(), cls[0] ? cls : L"?", win.right - win.left, win.bottom - win.top);
}

struct PreviewIconCache {
    std::wstring lastKey;
    uint64_t version = 0;
};

std::unordered_map<const WindowPreview*, PreviewIconCache>& PreviewCaches()
{
    static std::unordered_map<const WindowPreview*, PreviewIconCache> map;
    return map;
}

} // namespace

WindowPreview::WindowPreview(HINSTANCE instance, TaskModel& tasks) : tasks_(tasks), surface_(instance, L"Vitro Window Previews", false), peek_(instance)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] { Close(); };
    surface_.onReady = [this] {
        // The glass has popped out: the pictures fade in over it.
        fadeStart_ = ClockMs();
        SetTimer(surface_.Hwnd(), kFadeTimer, 15, nullptr);
    };
    surface_.SetRadius(kRadius);
}

WindowPreview::~WindowPreview()
{
    DropThumbs();
    if (const auto it = PreviewCaches().find(this); it != PreviewCaches().end()) {
        if (!it->second.lastKey.empty())
            surface_.ForgetImage(it->second.lastKey);
        PreviewCaches().erase(it);
    }
}

void WindowPreview::DropThumbs()
{
    for (Card& c : cards_)
        if (c.thumb) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
        }
}

void WindowPreview::SetWindows(const std::vector<HWND>& windows)
{
    const HWND hovered = hover_ >= 0 && size_t(hover_) < cards_.size() ? cards_[size_t(hover_)].window : nullptr;
    const HWND pressed = pressed_ >= 0 && size_t(pressed_) < cards_.size() ? cards_[size_t(pressed_)].window : nullptr;
    // Keep the cards (and their thumbnails) of windows still there, in the group's order.
    std::vector<Card> next;
    for (HWND h : windows) {
        if (!IsWindow(h) || !IsWindowVisible(h))
            continue;
        auto old = std::ranges::find_if(cards_, [&](const Card& c) { return c.window == h; });
        Card c;
        if (old != cards_.end()) {
            c = std::move(*old);
            old->thumb = nullptr;
        }
        c.window = h;
        c.title = TitleOf(h);
        next.push_back(std::move(c));
    }
    DropThumbs();
    cards_ = std::move(next);
    auto indexOf = [&](HWND window) {
        auto item = std::ranges::find_if(cards_, [&](const Card& c) { return c.window == window; });
        return item != cards_.end() ? int(item - cards_.begin()) : -1;
    };
    hover_ = indexOf(hovered);
    pressed_ = indexOf(pressed);
    if (hover_ < 0)
        overClose_ = false;
    if (peek_.Window() && indexOf(peek_.Window()) < 0)
        peek_.Hide(); // its window closed or went
    if (cards_.empty()) {
        Close();
        return;
    }
    for (Card& c : cards_) {
        if (!c.thumb) {
            if (const HRESULT hr = DwmRegisterThumbnail(surface_.Hwnd(), c.window, &c.thumb); FAILED(hr)) {
                c.thumb = nullptr;
                LogThumbFailure(loggedFailures_, c.window, L"DwmRegisterThumbnail", hr, {});
            }
        }
        c.source = SIZE{1, 1};
        if (c.thumb) {
            SIZE source{};
            const HRESULT hr = DwmQueryThumbnailSourceSize(c.thumb, &source);
            if (ValidThumbnailSource(hr, source)) {
                c.source = source;
            } else {
                DwmUnregisterThumbnail(c.thumb);
                c.thumb = nullptr;
                LogThumbFailure(loggedFailures_, c.window, L"DwmQueryThumbnailSourceSize", hr, source);
            }
        }
        // The window as it looks: without the invisible resize borders around it.
        RECT win{}, frame{};
        GetWindowRect(c.window, &win);
        c.sourceRect = RECT{0, 0, c.source.cx, c.source.cy};
        if (!IsIconic(c.window) && SUCCEEDED(DwmGetWindowAttribute(c.window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) && win.right > win.left &&
            win.bottom > win.top) {
            // The source size is in the window's own (physical) px; scale (frame - win) to match when DPI differs.
            const double sx = double(c.source.cx) / double(win.right - win.left);
            const double sy = double(c.source.cy) / double(win.bottom - win.top);
            RECT r{std::clamp<LONG>(LONG(std::lround(double(frame.left - win.left) * sx)), 0, c.source.cx),
                   std::clamp<LONG>(LONG(std::lround(double(frame.top - win.top) * sy)), 0, c.source.cy),
                   std::clamp<LONG>(LONG(std::lround(double(frame.right - win.left) * sx)), 0, c.source.cx),
                   std::clamp<LONG>(LONG(std::lround(double(frame.bottom - win.top) * sy)), 0, c.source.cy)};
            if (r.right > r.left && r.bottom > r.top)
                c.sourceRect = r;
        }
    }
}

bool WindowPreview::SelectGroups(const std::vector<StageGroup>& groups)
{
    std::vector<StageGroup> selected;
    for (const auto& group : groups)
        if (group.color && group.Contains(key_))
            selected.push_back(group);
    if (selected == groups_)
        return false;
    for (const auto& group : groups_)
        for (const auto& app : group.apps)
            surface_.ForgetImage(L"member|" + app.key);
    groups_ = std::move(selected);
    groupScroll_ = 0;
    return true;
}

void WindowPreview::UpdateGroups(const std::vector<StageGroup>& groups)
{
    if (surface_.Visible() && !cards_.empty() && SelectGroups(groups))
        Place();
}

void WindowPreview::Show(const std::wstring& key, const std::vector<HWND>& windows, POINT anchor, RECT bar, const IconImage& icon,
                         const std::vector<StageGroup>& groups)
{
    KillTimer(surface_.Hwnd(), kLeaveTimer);
    const bool visible = surface_.Visible();
    const bool same = visible && key == key_;
    if (key != key_ || icon.pixels != icon_.pixels || icon.width != icon_.width || icon.height != icon_.height) {
        auto& cache = PreviewCaches()[this];
        ++cache.version;
        if (!cache.lastKey.empty()) {
            surface_.ForgetImage(cache.lastKey);
            cache.lastKey.clear();
        }
    }
    key_ = key;
    SelectGroups(groups);
    anchor_ = anchor;
    edge_ = EdgeOf(bar);
    icon_ = icon;
    SetWindows(windows);
    if (cards_.empty())
        return;
    if (!same) {
        hover_ = pressed_ = -1;
        // Reusing the open surface does not send onReady again. Keep its fade
        // progress when switching apps instead of leaving the new picture invisible.
        if (!visible)
            thumbAlpha_ = 0;
    }
    Place();
    if (!same)
        Log(L"preview: %zu window(s) of %s", cards_.size(), key_.c_str());
}

void WindowPreview::Refresh(const std::vector<TaskItem>& items)
{
    if (!surface_.Visible())
        return;
    auto item = std::ranges::find_if(items, [&](const TaskItem& task) { return task.key == key_; });
    if (item == items.end()) {
        Close();
        return;
    }
    SetWindows(item->windows);
    if (!cards_.empty())
        Place();
}

void WindowPreview::Layout(float scale, float maxSpanDip, bool vertical)
{
    (void)scale;
    // Each picture keeps its window's proportions at one height; a long strip shrinks to fit the screen.
    float imageH = kImageH;
    auto widthOf = [&](const Card& c, float h) {
        float w = float(std::max<LONG>(1, c.sourceRect.right - c.sourceRect.left)), hh = float(std::max<LONG>(1, c.sourceRect.bottom - c.sourceRect.top));
        return std::clamp(h * w / hh, kMinImageW * h / kImageH, kMaxImageW * h / kImageH);
    };
    if (vertical) {
        auto total = [&](float h) { return 2 * kPad + float(cards_.size()) * (2 * kCardPad + kTitleH + h) + float(cards_.size() - 1) * kGap; };
        while (imageH > 48 && total(imageH) > maxSpanDip)
            imageH -= 4;
        float cardW = 0, cardH = 2 * kCardPad + kTitleH + imageH, y = kPad;
        for (const Card& c : cards_)
            cardW = std::max(cardW, widthOf(c, imageH) + 2 * kCardPad);
        for (Card& c : cards_) {
            c.rect = D2D1::RectF(kPad, y, kPad + cardW, y + cardH);
            c.image = D2D1::RectF(c.rect.left + kCardPad, c.rect.top + kCardPad + kTitleH, c.rect.right - kCardPad, c.rect.bottom - kCardPad);
            c.close = D2D1::RectF(c.rect.right - kCardPad - 24, c.rect.top + kCardPad + 1, c.rect.right - kCardPad, c.rect.top + kCardPad + 25);
            y += cardH + kGap;
        }
        size_ = D2D1::SizeF(cardW + 2 * kPad, y - kGap + kPad);
        return;
    }
    auto total = [&](float h) {
        float sum = 2 * kPad + float(cards_.size() - 1) * kGap;
        for (const Card& c : cards_)
            sum += widthOf(c, h) + 2 * kCardPad;
        return sum;
    };
    while (imageH > 48 && total(imageH) > maxSpanDip)
        imageH -= 4;
    float x = kPad;
    for (Card& c : cards_) {
        float w = widthOf(c, imageH) + 2 * kCardPad;
        c.rect = D2D1::RectF(x, kPad, x + w, kPad + kCardPad + kTitleH + imageH + kCardPad);
        c.image = D2D1::RectF(c.rect.left + kCardPad, c.rect.top + kCardPad + kTitleH, c.rect.right - kCardPad, c.rect.bottom - kCardPad);
        c.close = D2D1::RectF(c.rect.right - kCardPad - 24, c.rect.top + kCardPad + 1, c.rect.right - kCardPad, c.rect.top + kCardPad + 25);
        x += w + kGap;
    }
    size_ = D2D1::SizeF(x - kGap + kPad, kPad + kCardPad + kTitleH + imageH + kCardPad + kPad);
}

void WindowPreview::Place()
{
    RECT probe{anchor_.x, anchor_.y, anchor_.x + 1, anchor_.y + 1};
    const float s = PopupScale(probe);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& work = mi.rcWork;
    const bool vertical = Vertical(edge_);
    const float maxWidth = float(work.right - work.left) / s - 24;
    const float maxHeight = float(work.bottom - work.top) / s - 24;
    float heightLimit = maxHeight;
    if (!vertical) {
        const LONG room = edge_ == BarEdge::Top ? work.bottom - anchor_.y : anchor_.y - work.top;
        heightLimit = std::min(maxHeight, float(room) / s - kPopupGapDip - kPad);
    }
    Layout(s, vertical ? maxHeight : maxWidth, vertical);
    groupRows_ = visibleRows_ = 0;
    if (!groups_.empty()) {
        const float cardWidth = size_.width;
        size_.width = std::max(cardWidth, std::min(maxWidth, vertical ? 240.f : 312.f));
        columns_ = std::clamp(int((size_.width - 2 * kPad) / 144.f), 1, 4);
        for (const auto& group : groups_)
            groupRows_ += 1 + (int(group.apps.size()) + columns_ - 1) / columns_;
        if (vertical) {
            const float reserve = std::min(maxHeight * 0.4f, float(groupRows_) * kMemberRow + kPad);
            const float width = size_.width;
            Layout(s, maxHeight - reserve, true);
            size_.width = width;
        }
        const float shift = (size_.width - (cards_.back().rect.right + kPad)) * 0.5f;
        for (auto& card : cards_)
            for (auto* rect : {&card.rect, &card.image, &card.close}) {
                rect->left += shift;
                rect->right += shift;
            }
        groupTop_ = size_.height;
        visibleRows_ = std::clamp(int((heightLimit - groupTop_ - kPad) / kMemberRow), 0, groupRows_);
        groupScroll_ = std::clamp(groupScroll_, 0, groupRows_ - visibleRows_);
        size_.height += float(visibleRows_) * kMemberRow + kPad;
    }
    LONG w = LONG(std::lround(size_.width * s)), h = LONG(std::lround(size_.height * s));
    LONG gap = LONG(std::lround(kPopupGapDip * s));
    LONG x = std::clamp<LONG>(anchor_.x - w / 2, work.left + gap, std::max<LONG>(work.left + gap, work.right - gap - w));
    LONG y = std::clamp<LONG>(anchor_.y - h / 2, work.top + gap, std::max<LONG>(work.top + gap, work.bottom - gap - h));
    switch (edge_) {
    case BarEdge::Top: y = std::min<LONG>(std::max<LONG>(work.top, work.bottom - h), anchor_.y + gap); break;
    case BarEdge::Left: x = std::min<LONG>(std::max<LONG>(work.left, work.right - w), anchor_.x + gap); break;
    case BarEdge::Right: x = std::max<LONG>(work.left, anchor_.x - gap - w); break;
    case BarEdge::Bottom: y = std::max<LONG>(work.top, anchor_.y - gap - h); break;
    }
    RECT r{x, y, x + w, y + h};
    if (surface_.Visible())
        surface_.Move(r);
    else
        surface_.Show(r, false, POINT{anchor_.x, anchor_.y});
    surface_.Invalidate();
}

void WindowPreview::SetPeek(bool on)
{
    peekOn_ = on;
    if (!on) {
        KillTimer(surface_.Hwnd(), kPeekTimer);
        peek_.Hide();
    }
}

void WindowPreview::Leave()
{
    if (surface_.Visible())
        SetTimer(surface_.Hwnd(), kLeaveTimer, kLeaveMs, nullptr);
}

void WindowPreview::Close()
{
    KillTimer(surface_.Hwnd(), kLeaveTimer);
    KillTimer(surface_.Hwnd(), kFadeTimer);
    KillTimer(surface_.Hwnd(), kPeekTimer);
    peek_.Hide();
    DropThumbs();
    if (const auto it = PreviewCaches().find(this); it != PreviewCaches().end() && !it->second.lastKey.empty()) {
        surface_.ForgetImage(it->second.lastKey);
        it->second.lastKey.clear();
    }
    cards_.clear();
    SelectGroups({});
    key_.clear();
    hover_ = pressed_ = -1;
    overClose_ = false;
    inside_ = false;
    if (surface_.Visible())
        surface_.Hide();
}

void WindowPreview::UpdateThumbs()
{
    const float s = surface_.Scale();
    for (Card& c : cards_) {
        if (!c.thumb)
            continue;
        // Fitted into the picture's place, centred, in the window's client px.
        float sw = float(std::max<LONG>(1, c.sourceRect.right - c.sourceRect.left)), sh = float(std::max<LONG>(1, c.sourceRect.bottom - c.sourceRect.top));
        float bw = c.image.right - c.image.left, bh = c.image.bottom - c.image.top;
        float k = std::min(bw / sw, bh / sh), dw = sw * k, dh = sh * k;
        float l = c.image.left + (bw - dw) / 2, t = c.image.top + (bh - dh) / 2;
        POINT tl = surface_.ContentToScreen(POINT{LONG(std::lround(l * s)), LONG(std::lround(t * s))});
        ScreenToClient(surface_.Hwnd(), &tl);
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = RECT{tl.x, tl.y, tl.x + LONG(std::lround(dw * s)), tl.y + LONG(std::lround(dh * s))};
        p.rcSource = c.sourceRect;
        p.fVisible = thumbAlpha_ > 0.01f; // DWM can also show the last frame of a minimized window
        p.opacity = BYTE(std::lround(255 * thumbAlpha_));
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(c.thumb, &p);
    }
}

void WindowPreview::PaintGroups(Canvas& c)
{
    if (groups_.empty() || !visibleRows_)
        return;
    const auto& t = c.theme;
    const float right = size_.width - 16.f;
    const float cell = (right - 16.f) / float(columns_);
    c.Line(16.f, groupTop_, right, groupTop_, Alpha(t.text, 0.15f));
    int row = -groupScroll_;
    for (const auto& group : groups_) {
        const float header = groupTop_ + float(row) * kMemberRow;
        if (row >= 0 && row < visibleRows_) {
            c.Circle(21.f, header + 14.f, 4.f, D2D1::ColorF(group.color));
            c.Text(Tr(L"Grouped apps"), D2D1::RectF(32, header, right, header + kMemberRow), 12, t.subtext, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        ++row;
        int column = 0;
        for (const auto& app : group.apps) {
            if (row >= 0 && row < visibleRows_) {
                const float x = 16.f + float(column) * cell, y = groupTop_ + float(row) * kMemberRow;
                const auto icon = tasks_.Icon(app.key, 32);
                const auto rect = D2D1::RectF(x, y + 4, x + 20, y + 24);
                if (!icon.Empty())
                    c.Image(L"member|" + app.key, icon, rect);
                else
                    c.Glyph(L"\uECAA", rect, 16, t.subtext);
                c.Text(app.name, D2D1::RectF(x + 26, y, x + cell - 5, y + kMemberRow), 12.5f, t.text,
                       app.key == key_ ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
            }
            if (++column == columns_) {
                ++row;
                column = 0;
            }
        }
        if (column)
            ++row;
    }
    if (groupRows_ > visibleRows_) {
        const float step = kMemberRow * float(visibleRows_) / float(groupRows_);
        const float top = groupTop_ + step * float(groupScroll_);
        c.Fill(D2D1::RectF(right + 6, top, right + 9, top + step * float(visibleRows_)), 1.5f, Alpha(t.text, 0.45f));
    }
}

void WindowPreview::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    RECT rr = surface_.Rect();
    const float w = float(rr.right - rr.left) / c.scale, h = float(rr.bottom - rr.top) / c.scale;
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, w, h), kRadius, t.panel);
    auto& cache = PreviewCaches()[this];
    const int scalePct = int(std::lround(c.scale * 100.f));
    const std::wstring iconKey = L"preview|" + key_ + L"|" + std::to_wstring(scalePct) + L"|" + std::to_wstring(icon_.width) + L"x" +
                                 std::to_wstring(icon_.height) + L"|" + std::to_wstring(cache.version);
    if (!icon_.Empty() && cache.lastKey != iconKey) {
        if (!cache.lastKey.empty())
            surface_.ForgetImage(cache.lastKey);
        cache.lastKey = iconKey;
    }
    for (size_t i = 0; i < cards_.size(); ++i) {
        Card& card = cards_[i];
        float hv = card.hover.Step(int(i) == hover_, c.now);
        if (card.hover.moving)
            c.Continue();
        if (hv > 0.001f)
            c.Fill(card.rect, kCardR, Alpha(t.hover, hv));
        if (int(i) == pressed_)
            c.Fill(card.rect, kCardR, t.press);
        // The title row: the app's icon, the window's title, the close button with the pointer on the card.
        float ty = card.rect.top + kCardPad, cy = ty + kTitleH / 2 - 2;
        float textLeft = card.rect.left + kCardPad + 2;
        if (!icon_.Empty()) {
            c.Image(iconKey, icon_, D2D1::RectF(textLeft, cy - 8, textLeft + 16, cy + 8));
            textLeft += 22;
        }
        float textRight = card.rect.right - kCardPad - (hv > 0.01f ? 28 : 2);
        c.Text(card.title.empty() ? Tr(L"Windows") : card.title, D2D1::RectF(textLeft, ty - 2, textRight, ty + kTitleH - 2), 12.5f, t.text,
               DWRITE_FONT_WEIGHT_MEDIUM);
        if (hv > 0.01f) {
            D2D1_COLOR_F plate = int(i) == hover_ && overClose_ ? D2D1::ColorF(0.91f, 0.27f, 0.23f, 0.95f * hv) : Alpha(t.hover, hv);
            c.Fill(card.close, 12, plate);
            c.Glyph(L"", card.close, 10, int(i) == hover_ && overClose_ ? D2D1::ColorF(1, 1, 1, hv) : Alpha(t.text, hv));
        }
        // Use the app's icon only when DWM could not provide a thumbnail.
        if (!card.thumb) {
            c.Fill(card.image, kCardR - 4, t.card);
            float ic = std::min(48.f, (card.image.bottom - card.image.top) * 0.5f), mx = (card.image.left + card.image.right) / 2,
                  my = (card.image.top + card.image.bottom) / 2;
            if (!icon_.Empty())
                c.Image(iconKey, icon_, D2D1::RectF(mx - ic / 2, my - ic / 2, mx + ic / 2, my + ic / 2), 0.9f);
        }
    }
    PaintGroups(c);
    UpdateThumbs();
}

int WindowPreview::CardAt(POINT pt) const
{
    float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    for (size_t i = 0; i < cards_.size(); ++i) {
        const D2D1_RECT_F& r = cards_[i].rect;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return int(i);
    }
    return -1;
}

bool WindowPreview::InClose(int index, POINT pt) const
{
    if (index < 0)
        return false;
    const float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    const D2D1_RECT_F& r = cards_[size_t(index)].close;
    return x >= r.left - 2 && x < r.right + 2 && y >= r.top - 2 && y < r.bottom + 2;
}

bool WindowPreview::OnTimer(WPARAM timerId)
{
    if (timerId == kLeaveTimer) {
        KillTimer(surface_.Hwnd(), kLeaveTimer);
        if (!inside_)
            Close();
        return true;
    }
    if (timerId == kFadeTimer) {
        thumbAlpha_ = float(std::clamp((ClockMs() - fadeStart_) / kFadeMs, 0.0, 1.0));
        thumbAlpha_ = 1 - (1 - thumbAlpha_) * (1 - thumbAlpha_) * (1 - thumbAlpha_); // ease out
        UpdateThumbs();
        if (thumbAlpha_ >= 0.999f)
            KillTimer(surface_.Hwnd(), kFadeTimer);
        return true;
    }
    if (timerId == kPeekTimer) {
        KillTimer(surface_.Hwnd(), kPeekTimer);
        if (hover_ >= 0)
            peek_.Show(cards_[size_t(hover_)].window);
        return true;
    }
    return false;
}

void WindowPreview::OnMouseMove(POINT pt)
{
    if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
    }
    inside_ = true;
    KillTimer(surface_.Hwnd(), kLeaveTimer);
    const int i = CardAt(pt);
    const bool c = InClose(i, pt);
    if (i != hover_ && peekOn_) {
        // Onto another picture: a peek at it once the pointer rests; off the pictures: none.
        if (i < 0)
            peek_.Hide();
        SetTimer(surface_.Hwnd(), kPeekTimer, peek_.Window() ? 0 : kPeekMs, nullptr);
    }
    if (i != hover_ || c != overClose_) {
        hover_ = i;
        overClose_ = c;
        surface_.Invalidate();
    }
}

void WindowPreview::OnButtonUp(UINT message, POINT pt)
{
    const int i = CardAt(pt);
    const bool same = i >= 0 && i == pressed_;
    pressed_ = -1;
    surface_.Invalidate();
    if (!same)
        return;
    HWND target = cards_[size_t(i)].window;
    if (message == WM_MBUTTONUP || InClose(i, pt)) {
        // Queue the same command as a native close button. The task model
        // retires the card only after the window actually closes or hides.
        if (TaskModel::CloseWindow(target))
            Log(L"preview: requested window close for %s (%p)", key_.c_str(), target);
        return;
    }
    Close();
    TaskModel::ActivateWindow(target);
}

bool WindowPreview::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_TIMER: return OnTimer(w);
    case WM_MOUSEMOVE: OnMouseMove(pt); return true;
    case WM_MOUSEWHEEL:
        if (visibleRows_ && groupRows_ > visibleRows_) {
            groupScroll_ = std::clamp(groupScroll_ + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1), 0, groupRows_ - visibleRows_);
            surface_.Invalidate();
            return true;
        }
        return false;
    case WM_MOUSELEAVE:
        KillTimer(surface_.Hwnd(), kPeekTimer);
        peek_.Hide();
        tracking_ = false;
        inside_ = false;
        hover_ = pressed_ = -1;
        overClose_ = false;
        surface_.Invalidate();
        Leave();
        return true;
    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN:
        pressed_ = CardAt(pt);
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP: OnButtonUp(m, pt); return true;
    default: break;
    }
    (void)result;
    return false;
}

} // namespace vitro
