#include "ui/menu_bar.h"

#include "localization.h"
#include "log.h"
#include "render/ime_glyph_data.h"
#include "render/ui_font.h"
#include "shell/tray_model.h"
#include "ui/popup_theme.h"
#include "ui/widget_faces.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace vitro {

namespace {

constexpr UINT_PTR kTipTimer = 0x4D33;
constexpr UINT kTipDelayMs = 350;

D2D1_COLOR_F Rgba(uint32_t rgb, float a) { return D2D1::ColorF(rgb, a); }

bool SameTraySlotBinding(const TrayIcon* a, const TrayIcon* b)
{
    if (!a || !b)
        return a == b;
    return a->hostKey == b->hostKey && a->recordId == b->recordId && a->pid == b->pid;
}

std::wstring Degrees(float t) { return std::to_wstring(int(std::lround(t))) + L"°"; }

std::wstring Percent(const SystemStatus& s) { return s.batteryPercent < 0 ? std::wstring() : std::to_wstring(s.batteryPercent) + L"%"; }

std::wstring FormatNetRate(double bps)
{
    wchar_t b[24] = {};
    const double v = std::max(0.0, bps);
    if (v < 1024.0) {
        swprintf_s(b, L"%d B/s", int(std::lround(v)));
    } else if (v < 1024.0 * 1024.0) {
        const double kb = v / 1024.0;
        swprintf_s(b, kb >= 100.0 ? L"%.0f KB/s" : L"%.1f KB/s", kb);
    } else if (v < 1024.0 * 1024.0 * 1024.0) {
        const double mb = v / (1024.0 * 1024.0);
        swprintf_s(b, mb >= 100.0 ? L"%.0f MB/s" : L"%.1f MB/s", mb);
    } else {
        const double gb = v / (1024.0 * 1024.0 * 1024.0);
        swprintf_s(b, gb >= 100.0 ? L"%.0f GB/s" : L"%.1f GB/s", gb);
    }
    return b;
}

void PaintMiniArrow(Canvas& c, float cx, float cy, float r, bool down, D2D1_COLOR_F ink)
{
    const float w = 1.1f;
    const float tip = down ? cy + r : cy - r, tail = down ? cy - r : cy + r;
    const float head = down ? tip - r * 0.65f : tip + r * 0.65f;
    c.Capsule(cx, tail, cx, tip, ink, w);
    c.Capsule(cx, tip, cx - r * 0.65f, head, ink, w);
    c.Capsule(cx, tip, cx + r * 0.65f, head, ink, w);
}

std::wstring SlotKey(size_t slot) { return L"menubar-mask|" + std::to_wstring(slot); }

// FillOpacityMask samples linearly. Average larger sources first, or one-pixel strokes
// and gaps in small tray logos can disappear entirely at 100% scaling.
IconImage ReduceMask(const IconImage& mask, float sizePx)
{
    const int step = std::max(1, int(std::lround(std::max(mask.width, mask.height) / sizePx)));
    if (step == 1)
        return mask;
    const int w = (mask.width + step - 1) / step, h = (mask.height + step - 1) / step;
    std::vector<uint8_t> data(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int sum = 0;
            const int endY = std::min((y + 1) * step, mask.height), endX = std::min((x + 1) * step, mask.width);
            for (int j = y * step; j < endY; ++j)
                for (int i = x * step; i < endX; ++i)
                    sum += mask.Bytes()[(size_t(j) * mask.width + i) * 4 + 3];
            data[(size_t(y) * w + x) * 4 + 3] = uint8_t(sum / (step * step));
        }
    return IconImage(w, h, std::move(data));
}

// Measure the visible pixels and use the same bounds for painting, without losing RGB.
IconImage TrimColor(const IconImage& source)
{
    int l = source.width, t = source.height, r = 0, b = 0;
    for (int y = 0; y < source.height; ++y)
        for (int x = 0; x < source.width; ++x) {
            if (source.Bytes()[(size_t(y) * source.width + x) * 4 + 3] < 64)
                continue;
            l = std::min(l, x);
            t = std::min(t, y);
            r = std::max(r, x + 1);
            b = std::max(b, y + 1);
        }
    if (l >= r || t >= b || (r - l == source.width && b - t == source.height))
        return source;
    const size_t stride = size_t(r - l) * 4;
    std::vector<uint8_t> pixels(stride * (b - t));
    for (int y = t; y < b; ++y)
        std::copy_n(source.Data() + (size_t(y) * source.width + l) * 4, stride, pixels.data() + (y - t) * stride);
    return IconImage(r - l, b - t, std::move(pixels));
}
// Only adapt single-tone artwork in colour mode. Even a small coloured status mark matters.
bool IsPlainGlyph(const IconImage& icon)
{
    bool light = true, dark = true;
    const auto& pixels = icon.Bytes();
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        const int a = pixels[i + 3];
        if (a < 64)
            continue;
        const int lo = std::min({pixels[i], pixels[i + 1], pixels[i + 2]});
        const int hi = std::max({pixels[i], pixels[i + 1], pixels[i + 2]});
        light &= lo * 5 >= a * 4;
        dark &= hi * 5 <= a;
        if ((!light && !dark) || (hi - lo) * 8 > a)
            return false;
    }
    return true;
}

std::wstring TrimTipText(std::wstring_view s)
{
    const size_t first = s.find_first_not_of(L" \t\r\n");
    if (first == std::wstring_view::npos)
        return {};
    const size_t last = s.find_last_not_of(L" \t\r\n");
    return std::wstring(s.substr(first, last - first + 1));
}

// SetWindowCompositionAttribute's accent (user32, no header): the acrylic blur behind the window.
struct AccentPolicy {
    int state;
    int flags;
    DWORD color; // AABBGGRR
    int animation;
};
struct CompositionData {
    DWORD attribute;
    PVOID data;
    SIZE_T size;
};
constexpr DWORD kAccentPolicy = 19;
constexpr int kAccentDisabled = 0, kAccentAcrylic = 4;

void SetAccent(HWND hwnd, int state, DWORD color)
{
    using Fn = BOOL(WINAPI*)(HWND, CompositionData*);
    static auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn)
        return;
    AccentPolicy accent{state, 2, color, 0};
    CompositionData data{kAccentPolicy, &accent, sizeof(accent)};
    fn(hwnd, &data);
}

} // namespace

// Islands: two pieces of the bar's glass (the taskbar's material), the ink following what is behind
// them region by region (WM_GLASS_INK). Light and dark: the system's acrylic, tinted as macOS's bar;
// transparent: nothing behind the ink, but an invisible piece of the bar's glass, through which its
// render thread measures what is behind it region by region, as for the popups: the ink follows it.
void MenuBar::ApplyBackdrop()
{
    const MenuBarStyle look = Look();
    const bool transparent = look == MenuBarStyle::Transparent;
    surface_.SetGlassless(!transparent && !Islands());
    surface_.SetMaterial(Islands() ? MaterialSurface::Taskbar : MaterialSurface::Global);
    if (transparent) {
        ShapeDip measure{D2D1::RectF(0, 0, float(rect_.right - rect_.left) / scale_, height_), 0};
        measure.fade = 1;
        surface_.SetShapes({measure});
    }
    if (Islands())
        UpdateIslands();
    switch (look) {
    case MenuBarStyle::Island:
    case MenuBarStyle::Transparent: SetAccent(surface_.Hwnd(), kAccentDisabled, 0); break;
    case MenuBarStyle::Light:
    case MenuBarStyle::System: SetAccent(surface_.Hwnd(), kAccentAcrylic, 0x80F0F0F0); break;
    case MenuBarStyle::Dark: SetAccent(surface_.Hwnd(), kAccentAcrylic, 0x70201E1E); break;
    }
}

// The islands: from the first entry of each group to its last, IslandPad() beyond them (their plates
// concentric with them), kIslandMargin from the screen's sides. Published to the glass when they change.
void MenuBar::UpdateIslands()
{
    const float top = Top(), bottom = top + height_, pad = IslandPad();
    auto span = [&](size_t begin, size_t end) {
        if (begin >= end)
            return D2D1_RECT_F{};
        float l = items_[begin].left, r = items_[begin].right;
        for (size_t i = begin; i < end; ++i)
            l = std::min(l, items_[i].left), r = std::max(r, items_[i].right);
        return D2D1::RectF(l - pad, top, r + pad, bottom);
    };
    islands_[0] = span(0, titleCount_);
    islands_[1] = span(titleCount_, items_.size());
    NotifyRow();
    if (!Islands())
        return;
    std::vector<ShapeDip> shapes;
    for (const D2D1_RECT_F& r : islands_)
        if (r.right > r.left)
            shapes.push_back(ShapeDip{r, height_ / 2});
    surface_.SetShapes(shapes);
}

MenuBar::Row MenuBar::RowOnScreen() const
{
    Row out;
    if (!on_ || !monitor_)
        return out;
    auto px = [&](float dip) { return LONG(std::lround(dip * scale_)); };
    const LONG top = rect_.top + px(Top()), bottom = top + px(height_);
    out.row = RECT{rect_.left, top, rect_.right, bottom};
    for (const D2D1_RECT_F& r : islands_)
        if (r.right > r.left)
            out.taken.push_back(RECT{rect_.left + px(r.left), top, rect_.left + px(r.right), bottom});
    out.clear = Islands() || Look() == MenuBarStyle::Transparent;
    return out;
}

void MenuBar::NotifyRow()
{
    Row now = RowOnScreen();
    auto same = [](const RECT& a, const RECT& b) { return EqualRect(&a, &b) != FALSE; };
    const bool changed = !same(now.row, lastRow_.row) || now.clear != lastRow_.clear || !std::ranges::equal(now.taken, lastRow_.taken, same);
    if (!changed)
        return;
    lastRow_ = std::move(now);
    if (onRowChanged)
        onRowChanged();
}

float MenuBar::TextWidth(const std::wstring& s, bool bold) const
{
    if (!dwrite_ || s.empty())
        return 0;
    return MeasureUiText(dwrite_.get(), s, TextPx() * scale_, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL) / scale_;
}

std::wstring MenuBar::Clock() const
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t date[64]{}, time[32]{};
    if (LanguageIsEnglish()) {
        GetDateFormatEx(L"en-US", 0, &st, L"ddd MMM d", date, int(std::size(date)), nullptr);
        // English words, but the user's own clock: 24-hour when their short time format is.
        wchar_t pattern[80]{};
        const bool hours24 =
            GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTTIME, pattern, int(std::size(pattern))) > 0 && wcschr(pattern, L'H') != nullptr;
        GetTimeFormatEx(L"en-US", TIME_NOSECONDS, &st, hours24 ? L"HH:mm" : nullptr, time, int(std::size(time)));
    } else {
        GetDateFormatEx(L"zh-CN", 0, &st, L"M月d日 ddd", date, int(std::size(date)), nullptr);
        GetTimeFormatEx(L"zh-CN", 0, &st, L"HH:mm", time, int(std::size(time)));
    }
    return std::wstring(date) + L"  " + time;
}

RECT MenuBar::EntryRect(const std::wstring& key) const
{
    for (const Item& it : items_)
        if (it.key == key)
            return RECT{rect_.left + LONG(std::lround(it.left * scale_)), rect_.top, rect_.left + LONG(std::lround(it.right * scale_)), rect_.bottom};
    return RECT{};
}

int MenuBar::ItemAt(POINT px) const
{
    // The whole height of the window answers, the margins round the islands too: the pointer thrown
    // against the screen's top edge still hits the entry below it.
    const float x = float(px.x) / scale_, y = float(px.y) / scale_;
    if (y < 0 || y > WindowHeight())
        return -1;
    if (Islands() && std::ranges::none_of(islands_, [&](const D2D1_RECT_F& r) { return x >= r.left && x < r.right; }))
        return -1; // between the islands
    for (size_t i = 0; i < items_.size(); ++i)
        if (x >= items_[i].left && x < items_[i].right) {
            const auto& k = items_[i].key;
            return (k == L"#battery" || k == L"#netspeed" || k == L"#sysmon") ? -1 : int(i); // display-only status entries
        }
    return -1;
}

bool MenuBar::SyncAppSlots()
{
    std::vector<AppSlot> next;
    next.reserve(apps_.size());
    for (size_t i = 0; i < apps_.size(); ++i) {
        std::vector<std::shared_ptr<const TrayIcon>> icons;
        if (i < appIds_.size() && trayIconsFor)
            icons = trayIconsFor(appIds_[i].first, appIds_[i].second);
        else if (i < appIds_.size() && trayIconFor) {
            if (auto one = trayIconFor(appIds_[i].first, appIds_[i].second))
                icons.push_back(std::move(one));
        }
        if (icons.empty()) {
            next.push_back({i, nullptr});
        } else {
            for (auto& icon : icons)
                next.push_back({i, std::move(icon)});
        }
    }
    const bool changed = next.size() != appSlots_.size() || !std::equal(next.begin(), next.end(), appSlots_.begin(), [](const AppSlot& a, const AppSlot& b) {
                             return a.appIndex == b.appIndex && SameTraySlotBinding(a.tray.get(), b.tray.get());
                         });
    appSlots_ = std::move(next);
    for (size_t i = appSlots_.size(); i < slotBitmapCache_.size(); ++i)
        surface_.ForgetImage(SlotKey(i));
    slotBitmapCache_.resize(appSlots_.size());
    return changed;
}

std::shared_ptr<const TrayIcon> MenuBar::TrayForSlot(size_t slot) const { return slot < appSlots_.size() ? appSlots_[slot].tray : nullptr; }

void MenuBar::TrayChanged()
{
    RefreshInlineTray();
    if (apps_.empty())
        return;
    const bool slotsChanged = SyncAppSlots();
    if (!on_)
        return;
    bool resized = false;
    for (size_t i = 0; i < appSlots_.size() && !slotsChanged && !resized; ++i) {
        const float old = slotBitmapCache_[i].width;
        resized = PrepareSlot(i) != old;
    }
    if (slotsChanged || resized) {
        hover_ = pressed_ = -1;
        HideHoverTip();
        Layout();
        if (onTrayHover)
            onTrayHover(nullptr, {});
    }
    UpdateHoverTip();
    surface_.Invalidate();
}

// DirectWrite includes side bearings in the advance and extra leading in the line box.
// Measure the same tabular text and weight as Canvas::Text, once per layout.
MenuBar::Label MenuBar::MeasureLabel(const std::wstring& text, float size) const
{
    if (text.empty())
        return {};
    winrt::com_ptr<IDWriteTextFormat> format;
    winrt::com_ptr<IDWriteTextLayout> layout;
    DWRITE_OVERHANG_METRICS over{};
    constexpr float kWidth = 2048;
    if (SUCCEEDED(UiTextFormat(dwrite_.get(), size * scale_, DWRITE_FONT_WEIGHT_MEDIUM, format.put()))) {
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (SUCCEEDED(UiTextLayout(dwrite_.get(), text, format.get(), kWidth, height_ * scale_, layout.put())) &&
            SUCCEEDED(layout->GetOverhangMetrics(&over)) && kWidth + over.left + over.right > 0) {
            return {(kWidth + over.left + over.right) / scale_, size, over.left / scale_, (over.top - over.bottom) / (2 * scale_)};
        }
    }
    return {MeasureUiText(dwrite_.get(), text, size * scale_, DWRITE_FONT_WEIGHT_MEDIUM) / scale_, size};
}

float MenuBar::ImeSize() const
{
    // The generated IME paths are centred in em units. Lowercase a has a much smaller
    // x-height than the other marks. Size by the path while preserving its case and aspect.
    if (const auto* glyph = ime_glyph::Find(ime_)) {
        float y = 0;
        for (const auto& p : glyph->cmds)
            y = std::max({y, std::abs(p.y1), std::abs(p.y2), std::abs(p.y3)});
        if (y > 0)
            return MarkH() / (2 * y);
    }
    return 13 * ContentScale();
}

MenuBar::Label MenuBar::MeasureClock(float size) const
{
        // Tabular digits advance equally, but the trailing ink of 1 and 0 differs.
        // Keep the whole row stationary when the minute changes.
    auto sample = clock_;
    if (!sample.empty() && sample.back() >= L'0' && sample.back() <= L'9')
        sample.back() = L'0';
    return MeasureLabel(sample, size);
}

// The titles from the left, the entries from the right (DIP).
void MenuBar::Layout()
{
    const std::wstring hoverKey = (hover_ >= 0 && size_t(hover_) < items_.size()) ? items_[size_t(hover_)].key : std::wstring{};
    const std::wstring pressedKey = (pressed_ >= 0 && size_t(pressed_) < items_.size()) ? items_[size_t(pressed_)].key : std::wstring{};
    const std::wstring tipKey = (hoverTipItem_ >= 0 && size_t(hoverTipItem_) < items_.size()) ? items_[size_t(hoverTipItem_)].key : std::wstring{};

    items_.clear();
    const float w = float(rect_.right - rect_.left) / scale_;
    const float edge = Islands() ? kIslandMargin + IslandPad() : kEdge;
    const float statusGap = StatusGap(), statusText = StatusTextPx(), markH = MarkH(), pairGap = PairGap();
    const float contentScale = ContentScale(), gapScale = GapScale();
    float x = edge;
    x = LayoutLeftIsland(x);
    // The entries from the right end leftwards: the reverse of kMenuBarItems' order, then the kept apps.
    float r = w - edge;
    auto place = [&](std::wstring key, float markWidth, Label label = {}) {
        const float left = r - markWidth - statusGap;
        items_.push_back({std::move(key), left, r, label});
        r = left;
    };
    if (Shows(L"clock")) {
        const Label time = MeasureClock(statusText);
        place(L"#clock", time.width + ClockBadgeWidth(), time);
    }
    if (Shows(L"notify") && !notifyInClock_) // the bell, left of the clock as on the taskbar
        place(L"#notify", markH + 2 * contentScale);
    if (musicShown_ && Shows(L"nowplaying"))
        place(L"#nowplaying", NowPlayingW());
    if (statusCapsule_) { // the network, the volume and the battery as one, where the control centre's entry was
        Label level;
        const float wide = StatusCapsuleWidth(level);
        place(L"#status", wide, level);
    } else if (Shows(L"control")) {
        place(L"#control", ControlW());
    }
    if (Shows(L"spotlight"))
        place(L"#spotlight", markH);
    if (!statusCapsule_ && Shows(L"network"))
        place(L"#network", NetworkMarkWidth());
    if (!statusCapsule_ && status_.battery && Shows(L"battery")) {
        const Label level = MeasureLabel(Percent(status_), statusText);
        place(L"#battery", BatteryW() + (level.width > 0 ? pairGap + level.width : 0), level);
    }
    if (btPresent_ && Shows(L"bluetooth"))
        place(L"#bluetooth", BluetoothW());
    if (weather_.ok && Shows(L"weather")) {
        const Label temp = MeasureLabel(Degrees(weather_.temp), statusText);
        place(L"#weather", markH + pairGap + temp.width, temp);
    }
    // The IME glyph is centred in a fixed cell so changing case or language never moves the tray.
    if (!ime_.empty() && Shows(L"ime"))
        place(L"#ime", markH, {markH, ImeSize()});
    // Measure entries that sit left of `#tray` so inline expansion never collides with the left island.
    float netTextW = 0.f, netFont = 0.f, netArrowW = 0.f, leftOfTrayW = 0.f;
    if (Shows(L"netspeed")) {
        netFont = 9.5f * contentScale;
        netArrowW = 8.f * contentScale;
        netTextW = std::ceil(MeasureLabel(L"99.9 MB/s", netFont).width);
        leftOfTrayW += netArrowW + netTextW + statusGap;
    }
    Label sysVal{};
    float sysTotalW = 0.f;
    if (Shows(L"sysmon")) {
        const float sysCapSize = 11.f * contentScale, sysPairGap = 3.5f * gapScale, sysItemGap = 6.f * gapScale;
        sysVal = MeasureLabel(L"100%", statusText);
        const float valW = std::ceil(sysVal.width);
        const float cpuW = std::ceil(MeasureLabel(L"CPU", sysCapSize).width);
        const float gpuW = std::ceil(MeasureLabel(L"GPU", sysCapSize).width);
        const float ramW = std::ceil(MeasureLabel(L"RAM", sysCapSize).width);
        sysTotalW = cpuW + sysPairGap + valW + sysItemGap + ramW + sysPairGap + valW;
        if (sysMon_.gpu >= 0)
            sysTotalW += gpuW + sysPairGap + valW + sysItemGap;
        sysVal.width = valW;
        leftOfTrayW += sysTotalW + statusGap;
    }
    std::vector<float> slotWidths(appSlots_.size());
    for (size_t i = 0; i < appSlots_.size(); ++i) {
        slotWidths[i] = PrepareSlot(i);
        leftOfTrayW += slotWidths[i] + statusGap;
    }
    if (Shows(L"tray")) {
        const float availInlineW = std::max(0.f, (r - markH - statusGap) - (x + kIslandGap + leftOfTrayW));
        const auto budget = trayStyle_ == MenuBarTrayStyle::Inline ? ComputeInlineTrayBudget(inlineTray_.size(), availInlineW, InlinePitch()) : InlineTrayBudget{};
        inlineVisible_ = budget.visible;
        inlineOverflow_ = budget.overflow;
        place(L"#tray", markH + InlineTrayWidth() * trayOpen_.value);
    }
    if (Shows(L"netspeed"))
        place(L"#netspeed", netArrowW + netTextW, {netTextW, netFont});
    if (Shows(L"sysmon"))
        place(L"#sysmon", sysTotalW, {sysVal.width, statusText, sysVal.dx, sysVal.dy});
    for (size_t i = appSlots_.size(); i-- > 0;)
        place(L"#app:" + std::to_wstring(i), slotWidths[i]);
    LayoutAppMenus(x, (items_.size() > titleCount_ ? r : w - edge) - kIslandGap);
    UpdateIslands();

    auto findIndex = [&](const std::wstring& key) -> int {
        if (key.empty())
            return -1;
        for (size_t i = 0; i < items_.size(); ++i)
            if (items_[i].key == key)
                return int(i);
        return -1;
    };
    hover_ = findIndex(hoverKey);
    pressed_ = findIndex(pressedKey);
    hoverTipItem_ = findIndex(tipKey);
    if (hoverTipItem_ < 0 && tooltip_ && tooltip_->Visible())
        HideHoverTip();
}

void MenuBar::PruneSlotBitmaps()
{
    for (size_t i = appSlots_.size(); i < slotBitmapCache_.size(); ++i)
        surface_.ForgetImage(SlotKey(i));
    slotBitmapCache_.resize(appSlots_.size());
}

namespace {
// Compare premultiplied colours to the tile at the pixel's own opacity, avoiding a rim.
int TileDistance(const uint8_t* p, const uint8_t* bg)
{
    int d = 0;
    for (int k = 0; k < 3; ++k)
        d = std::max(d, std::abs(p[k] - (bg[k] * p[3] + 127) / 255));
    return d;
}

IconImage MakeMenuBarMask(const IconImage& image, bool separate, const uint8_t* tile, bool cutWhite)
{
    const int w = image.width, h = image.height;
    const auto pixel = [&](int x, int y) { return image.Data() + 4 * (size_t(y) * w + x); };
    int l = w, t = h, r = -1, b = -1;
    std::vector<uint8_t> alpha(size_t(w) * h);
    size_t visible = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixel(x, y);
            int a = p[3];
            if (separate && tile)
                a = std::clamp((TileDistance(p, tile) - 32) * 5 / 4, 0, a);
            else if (separate && cutWhite)
                a -= std::min({p[0], p[1], p[2]}) * 4 / 5;
            alpha[size_t(y) * w + x] = uint8_t(a);
            if (a < 64)
                continue;
            ++visible;
            l = std::min(l, x);
            r = std::max(r, x);
            t = std::min(t, y);
            b = std::max(b, y);
        }
        // Never discard a flat glyph or turn a faint interior highlight into the entire icon.
    if (!visible || (separate && visible * 16 < alpha.size()))
        return {};
    const int width = r - l + 1, height = b - t + 1;
    std::vector<uint8_t> out(size_t(width) * height * 4);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            out[(size_t(y) * width + x) * 4 + 3] = alpha[size_t(y + t) * w + x + l];
    return IconImage(width, height, std::move(out));
}
} // namespace

IconImage MenuBarMask(const IconImage& image)
{
    if (image.Empty())
        return {};
    const int w = image.width, h = image.height;
    const auto pixel = [&](int x, int y) { return image.Data() + 4 * (size_t(y) * w + x); };
    // Sample inside the straight edges, away from rounded corners and the mark in the middle.
    std::array<const uint8_t*, 12> edge{};
    size_t count = 0;
    const int dx = w / 16, dy = h / 16;
    for (int i = 1; i <= 3; ++i) {
        edge[count++] = pixel(w * i / 4, dy);
        edge[count++] = pixel(w * i / 4, h - 1 - dy);
        edge[count++] = pixel(dx, h * i / 4);
        edge[count++] = pixel(w - 1 - dx, h * i / 4);
    }
    const uint8_t* tile = nullptr;
    for (const auto* sample : edge) {
        if (sample[3] >= 250 && std::ranges::count_if(edge, [&](const auto* p) { return p[3] >= 232 && TileDistance(p, sample) < 40; }) >= 9) {
            tile = sample;
            break;
        }
    }

    // Keep coloured detail in transparent silhouettes too (e.g. a white belly on a dark bird).
    int light = 0, other = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixel(x, y);
            if (p[3] >= 192)
                (std::min({p[0], p[1], p[2]}) * 10 > 9 * p[3] ? light : other)++;
        }
    const bool cutWhite = !tile && light && other > light / 3;
    if (tile || cutWhite)
        if (auto mark = MakeMenuBarMask(image, true, tile, cutWhite); !mark.Empty())
            return mark;
    return MakeMenuBarMask(image, false, tile, cutWhite);
}

void MenuBar::Paint(Canvas& c)
{
    if (StepInlineTray(c.now)) // the tray opening out or closing: the entries move with it
        c.Continue();
    const MenuBarStyle look = Look();
    const bool adaptiveLook = look == MenuBarStyle::Transparent || look == MenuBarStyle::Island;
    c.halo = adaptiveLook;
    if (musicShown_ && musicFeed_ && Shows(L"nowplaying")) { // the bars move while the music plays
        const double dt = musicMs_ > 0 ? c.now - musicMs_ : 0;
        musicMs_ = c.now;
        if (musicBars_.Step(musicFeed_->EffectivePeak(), musicFeed_->playing.load(std::memory_order_relaxed),
                            musicFeed_->intensity.load(std::memory_order_relaxed), dt))
            c.Continue();
        else
            musicMs_ = 0; // settled: the next frame starts afresh (WakeMusic)
    }
    const float w = float(rect_.right - rect_.left) / scale_;
    if (!adaptiveLook) // a hairline under the strip, as macOS draws it
        c.Fill(D2D1::RectF(0, height_ - 0.5f, w, height_), 0, look == MenuBarStyle::Light ? Rgba(0x000000, 0.08f) : Rgba(0x000000, 0.35f));
    // Use the grid for voting and background correction only. Primitives and one-colour tray
    // bitmaps must both see the same group colour, including during a transition.
    InkField field;
    std::swap(field, c.ink);
    if (!adaptiveLook || c.panel) {
        c.inkDark = look == MenuBarStyle::Light ? 1.f : 0.f;
        field.dark.clear();
        titleInk_.set = statusInk_.set = false;
    }
    const float fallback = c.inkDark;
    const float top = Top(); // the islands' row: entries are laid out from its top
    if (top > 0)
        c.BeginGroup(1, 1, 0, 0, 0, top);
    PaintGroup(c, field, 0, titleCount_, titleInk_);
    c.inkDark = fallback;
    PaintGroup(c, field, titleCount_, items_.size(), statusInk_);
    if (top > 0)
        c.EndGroup();
}

namespace {

// Feather the opposite colour into conflicting parts of the backdrop. No brush on an even field.
void BalanceStrip(Canvas& c, const InkField& field, float left, float right, float height)
{
    if (field.dark.empty() || field.w <= 0 || field.h <= 0 || right <= left || field.cellX <= 0)
        return;
    const float step = field.cellX / c.scale;
    const float tone = c.inkDark;
    const auto color = [tone](float alpha) { return D2D1::ColorF(tone, tone, tone, alpha); };
    std::vector<D2D1_GRADIENT_STOP> stops;
    const float pad = step * 1.5f;
    const float width = right - left + 2 * pad;
    stops.push_back({0, color(0)});
    float maxAlpha = 0;
    for (int x = std::max(0, int(left / step)); x < field.w && float(x) * step < right; ++x) {
        const float pos = std::clamp((float(x) + 0.5f) * step, left, right);
        const float mismatch = std::abs(tone - field.Column(x));
        const float alpha = 0.48f * mismatch * std::abs(2 * tone - 1);
        maxAlpha = std::max(maxAlpha, alpha);
        stops.push_back({(pos - left + pad) / width, color(alpha)});
    }
    stops.push_back({1, color(0)});
    if (maxAlpha <= 0.01f)
        return;
    // Smooth one-cell changes so the sampling grid does not show up as vertical bands.
    float previous = 0;
    for (size_t i = 1; i + 1 < stops.size(); ++i) {
        const float current = stops[i].color.a;
        stops[i].color.a = (previous + 2 * current + stops[i + 1].color.a) * 0.25f;
        previous = current;
    }
    c.Gradient(D2D1::RectF(left - pad, 0, right + pad, height), 0, stops, false);
}

} // namespace

void MenuBar::PaintGroup(Canvas& c, const InkField& field, size_t begin, size_t end, InkFade& fade)
{
    if (begin == end)
        return;
    const bool adaptive = (Look() == MenuBarStyle::Transparent || Islands()) && !c.panel;
    if (adaptive) {
        const float left = std::min(items_[begin].left, items_[end - 1].left);
        const float right = std::max(items_[begin].right, items_[end - 1].right);
        const float share = field.DarkFraction(left * c.scale, right * c.scale, c.inkDark);
        // Keep the previous choice until a clear majority wants the other one.
        const bool dark = !fade.set ? share >= 0.5f : fade.to > 0 ? share >= 0.4f : share > 0.6f;
        fade.Target(dark ? 1.f : 0.f, c.now);
        c.inkDark = fade.Value(c.now);
        if (fade.Moving(c.now))
            c.Continue();
        if (!Islands()) // the glass of the islands evens out the backdrop itself
            BalanceStrip(c, field, left, right, height_);
    }
    c.theme = Theme::Mix(c.inkDark);
    const bool light = c.inkDark > 0.5f;
    const D2D1_COLOR_F ink = adaptive ? c.theme.text : light ? Rgba(0x000000, 0.86f) : Rgba(0xFFFFFF, 0.94f);
    D2D1_COLOR_F plate = adaptive ? c.theme.hover : light ? Rgba(0x000000, 0.14f) : Rgba(0xFFFFFF, 0.40f);
    if (adaptive)
        plate.a = std::min(1.f, plate.a * 2.f);
    const auto isTelemetry = [](const std::wstring& k) { return k == L"#netspeed" || k == L"#sysmon"; };
    for (size_t i = begin; i < end; ++i) {
        const Item& it = items_[i];
        const bool inlineOpen = it.key == L"#tray" && trayStyle_ == MenuBarTrayStyle::Inline && trayOpen_.value > 0.01f;
        const bool trayPopupActive = it.key == L"#tray" && trayStyle_ == MenuBarTrayStyle::Popup && trayPopupVisible && trayPopupVisible();
        const bool open =
            trayPopupActive || (openMenu_ != -1 && it.key == (openMenu_ == kMenuMore ? std::wstring(L"#menu:more") : L"#menu:" + std::to_wstring(openMenu_)));
        const float hot = inlineOpen ? 0.f : (int(i) == pressed_ || open ? 1.f : int(i) == hover_ ? 0.6f : 0.f);
        if (hot > 0) { // grey under the pointer, deeper while pressed
            D2D1_COLOR_F p = plate;
            p.a *= hot;
            c.Fill(D2D1::RectF(it.left, PlateInset(), it.right, height_ - PlateInset()), PlateRadius(), p);
        }
        if (it.key == L"#tray")
            PaintTrayEntry(c, it, ink, plate);
        else
            PaintEntry(c, it, ink);
        // Subtle hairline between optional telemetry (netspeed/sysmon) and the rest of the right island.
        if (i > begin && begin >= titleCount_ && isTelemetry(it.key) && !isTelemetry(items_[i - 1].key)) {
            D2D1_COLOR_F sep = ink;
            sep.a *= 0.18f;
            const float sh = height_ * 0.42f, sy = (height_ - sh) * 0.5f;
            c.Fill(D2D1::RectF(it.right - 0.5f, sy, it.right + 0.5f, sy + sh), 0.5f, sep);
        }
    }
}

// Cache the trimmed image until the source, appearance or pixel density changes.
float MenuBar::PrepareSlot(size_t slot)
{
    const auto& [app, tray] = appSlots_[slot];
    const bool live = tray && tray->image && !tray->image->Empty();
    const IconImage* source = app < appIcons_.size() ? &appIcons_[app] : nullptr;
    if (live)
        source = tray->image.get();
    auto& cache = slotBitmapCache_[slot];
    const uint64_t version = live ? tray->imageVersion : 0;
    if (cache.source.pixels == (source ? source->pixels : nullptr) && cache.version == version)
        return cache.width;
    surface_.ForgetImage(SlotKey(slot));
    cache = {};
    if (!source || source->Empty())
        return cache.width;
    cache.source = *source;
    cache.version = version;
    const bool useMask = monochrome_ || IsPlainGlyph(*source);
    const IconImage trimmed = useMask ? MenuBarMask(*source) : TrimColor(*source);
    if (!trimmed.Empty()) {
        const float appH = AppH();
        const float fit = std::min(appH / trimmed.height, 1.5f * appH / trimmed.width);
        cache.width = trimmed.width * fit;
        cache.height = trimmed.height * fit;
        if (useMask)
            cache.mask = ReduceMask(trimmed, std::max(cache.width, cache.height) * scale_);
        else
            cache.color = trimmed;
    }
    return cache.width;
}

void MenuBar::PaintApp(Canvas& c, size_t slot, float cx, float mid, D2D1_COLOR_F ink)
{
    if (slot >= appSlots_.size())
        return;
    PrepareSlot(slot);
    const auto& tray = appSlots_[slot].tray;
    const auto& cache = slotBitmapCache_[slot];
    const float x = cache.width / 2, y = cache.height / 2;
    const auto rect = D2D1::RectF(cx - x, mid - y, cx + x, mid + y);
    if (!cache.mask.Empty())
        c.ImageMask(SlotKey(slot), cache.mask, rect, ink);
    else if (!cache.color.Empty())
        c.Image(SlotKey(slot), cache.color, rect);
    if (tray && trayAttention && trayAttention(*tray)) {
        const float pulse = 0.72f + 0.28f * float(std::sin(c.now * 0.006));
        c.Circle(cx + x, mid - y, 2.5f, D2D1::ColorF(0.96f, 0.22f, 0.25f, pulse));
        c.Continue();
    }
}

void MenuBar::PaintEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink)
{
    const float mid = height_ / 2, cx = (it.left + it.right) / 2;
    const float gap = StatusGap(), markH = MarkH(), pairGap = PairGap();
    const float contentScale = ContentScale(), gapScale = GapScale();
    const D2D1_RECT_F all = D2D1::RectF(it.left, 0, it.right, height_), glyph = GlyphBox(cx, mid);
    const float left = it.left + gap / 2;
    auto label = [&](const std::wstring& text, float x) {
        const auto& m = it.label;
        if (m.width > 0)
            c.Text(text, D2D1::RectF(x + m.dx, m.dy, x + m.width + gap / 2, height_ + m.dy), m.size, ink, DWRITE_FONT_WEIGHT_MEDIUM);
    };
    D2D1_COLOR_F faint = ink;
    faint.a *= 0.45f;
    if (it.key.starts_with(L"#app:"))
        PaintApp(c, std::stoul(it.key.substr(5)), cx, mid, ink);
    else if (it.key == L"#vitro" || it.key == L"#front" || it.key.starts_with(L"#menu:"))
        PaintLeftEntry(c, it, ink);
    else if (it.key == L"#status")
        PaintStatusCapsule(c, it, ink);
    else if (it.key == L"#clock") {
        label(clock_, left);
        PaintClockBadge(c, it);
    } else if (it.key == L"#ime")
        c.ImeGlyph(ime_, all, it.label.size, ink, DWRITE_FONT_WEIGHT_MEDIUM);
    else if (it.key == L"#bluetooth")
        c.Glyph(L"\uE702", glyph, markH, btOn_ ? ink : faint);
    else if (it.key == L"#weather") {
        PaintWeatherSymbol(c, weather_.code, weather_.day, left + markH / 2, mid, markH, ink);
        label(Degrees(weather_.temp), left + markH + pairGap);
    } else if (it.key == L"#network") {
        PaintNetworkMark(c, cx, mid, ink);
    } else if (it.key == L"#battery") {
        // As macOS with its percentage shown: "68%", then the symbol.
        const float right = it.right - gap / 2;
        c.Battery(D2D1::RectF(right - BatteryW(), mid - markH / 2, right, mid + markH / 2), status_.batteryPercent, status_.charging, ink);
        label(Percent(status_), left);
    } else if (it.key == L"#tray") {
        // Painted directly from PaintGroup so inline expanded mode can highlight per sub-cell.
    } else if (it.key == L"#netspeed") {
        const float right = it.right - gap / 2;
        const D2D1_COLOR_F rowInk = netSpeed_.linked ? ink : faint;
        D2D1_COLOR_F upInk = rowInk;
        upInk.a *= 0.82f;
        const float rowSpan = std::min(height_ - 2.f, 24.f * contentScale);
        const float dy = mid - rowSpan * 0.5f;
        const float arrowX = left + 2.5f * contentScale, arrowR = 2.4f * contentScale;
        PaintMiniArrow(c, arrowX, dy + rowSpan * 0.28f, arrowR, false, upInk);
        PaintMiniArrow(c, arrowX, dy + rowSpan * 0.72f, arrowR, true, rowInk);
        const float textLeft = left + 7.f * contentScale;
        c.Text(FormatNetRate(netSpeed_.linked ? netSpeed_.upBps : 0.0), D2D1::RectF(textLeft, dy, right, dy + rowSpan * 0.52f), it.label.size, upInk,
               DWRITE_FONT_WEIGHT_MEDIUM, 2);
        c.Text(FormatNetRate(netSpeed_.linked ? netSpeed_.downBps : 0.0), D2D1::RectF(textLeft, dy + rowSpan * 0.48f, right, dy + rowSpan), it.label.size,
               rowInk, DWRITE_FONT_WEIGHT_MEDIUM, 2);
    } else if (it.key == L"#sysmon") {
        const float sysCapSize = 11.f * contentScale, sysPairGap = 3.5f * gapScale, sysItemGap = 6.f * gapScale;
        const float valW = it.label.width;
        D2D1_COLOR_F capInk = ink;
        capInk.a *= 0.78f;
        float x = left;
        auto metric = [&](const wchar_t* name, int pct) {
            const Label cap = MeasureLabel(name, sysCapSize);
            const float capW = std::ceil(cap.width);
            const float capDy = it.label.dy + 0.35f * contentScale;
            c.Text(name, D2D1::RectF(x + cap.dx, capDy, x + capW + gap / 2, height_ + capDy), sysCapSize, capInk, DWRITE_FONT_WEIGHT_MEDIUM);
            x += capW + sysPairGap;
            label(std::to_wstring(std::clamp(pct, 0, 100)) + L"%", x);
            x += valW + sysItemGap;
        };
        metric(L"CPU", sysMon_.cpu);
        if (sysMon_.gpu >= 0)
            metric(L"GPU", sysMon_.gpu);
        metric(L"RAM", sysMon_.ram);
    } else if (it.key == L"#nowplaying") { // the bar's five bars (BarExtrasPainter::DrawMusic), in the menu bar's ink
        const float side = markH, bar = side * 0.11f, barGap = side * 0.0925f;
        float x = cx - (float(MusicBars::kCount) * bar + float(MusicBars::kCount - 1) * barGap) / 2;
        for (size_t i = 0; i < MusicBars::kCount; ++i, x += bar + barGap) {
            const float h = std::max(bar, side * musicBars_.Height(i));
            c.Fill(D2D1::RectF(x, mid - h / 2, x + bar, mid + h / 2), bar / 2, ink);
        }
    } else if (it.key == L"#notify") { // the taskbar's bell, its unread count on a red badge
        c.Glyph(dnd_ ? L"\uE7ED" : L"\uEA8F", glyph, markH, ink);
        if (unread_ > 0) {
            const std::wstring count = unread_ > 99 ? L"99+" : std::to_wstring(unread_);
            const float fontPx = 8.f * contentScale;
            const float h = 11.f * contentScale, w = std::max(h, c.TextWidth(count, fontPx, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 5 * contentScale);
            const D2D1_RECT_F badge =
                D2D1::RectF(cx + 2 * contentScale, mid - markH / 2 - 4 * contentScale, cx + 2 * contentScale + w, mid - markH / 2 - 4 * contentScale + h);
            c.Fill(badge, h / 2, D2D1::ColorF(1.0f, 0.27f, 0.23f));
            const bool halo = c.halo;
            c.halo = false;
            c.Text(count, badge, fontPx, D2D1::ColorF(D2D1::ColorF::White), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
            c.halo = halo;
        }
    } else if (it.key == L"#spotlight") { // a magnifier, as macOS's
        c.Glyph(L"\uE721", glyph, markH, ink);
    } else if (it.key == L"#control") { // the control centre's two switches: light outlines, as macOS's
        // Scale the original 14 x 11.2 glyph as a unit, matching ControlGlyph in Settings.
        const float kScale = ControlW() / 14.f;
        const float kRadius = 2.35f * kScale, kKnob = 1.5f * kScale, kStroke = 1.1f * kScale;
        const float l = cx - ControlW() / 2, r = cx + ControlW() / 2;
        const float top = mid - 5.6f * kScale, bottom = mid + 5.6f * kScale;
        c.Stroke(D2D1::RectF(l, top, r, top + 2 * kRadius), kRadius, ink, kStroke);
        c.Stroke(D2D1::RectF(l, bottom - 2 * kRadius, r, bottom), kRadius, ink, kStroke);
        c.Circle(l + kRadius, top + kRadius, kKnob, ink);
        c.Circle(r - kRadius, bottom - kRadius, kKnob, ink);
    }
}

std::wstring MenuBar::HoverTipTextFor(size_t itemIndex) const
{
    if (itemIndex < items_.size() && items_[itemIndex].key == L"#nowplaying")
        return TrimTipText(musicTip_); // the track, as on the bar
    if (itemIndex < items_.size() && items_[itemIndex].key == L"#tray") {
        if (inlineHoverPart_ == InlineTrayPart::Icon && inlineHoverIcon_ < inlineTray_.size())
            return TrimTipText(inlineTray_[inlineHoverIcon_]->tip);
        return {};
    }
    if (itemIndex >= items_.size() || !items_[itemIndex].key.starts_with(L"#app:"))
        return {};
    const size_t slot = std::stoul(items_[itemIndex].key.substr(5));
    if (const auto tray = TrayForSlot(slot)) {
        if (const std::wstring tip = TrimTipText(tray->tip); !tip.empty())
            return tip;
    }
    const size_t appIdx = slot < appSlots_.size() ? appSlots_[slot].appIndex : slot;
    return appIdx < apps_.size() ? TrimTipText(apps_[appIdx].name) : std::wstring{};
}

void MenuBar::ArmHoverTip()
{
    KillTimer(surface_.Hwnd(), kTipTimer);
    if (!on_ || !shown_ || hover_ < 0 || HoverTipTextFor(size_t(hover_)).empty()) {
        HideHoverTip();
        return;
    }
    if (tooltip_ && tooltip_->Visible()) {
        ShowHoverTip();
        return;
    }
    SetTimer(surface_.Hwnd(), kTipTimer, kTipDelayMs, nullptr);
}

void MenuBar::ShowHoverTip()
{
    if (!tooltip_ || !on_ || !shown_ || hover_ < 0 || size_t(hover_) >= items_.size()) {
        HideHoverTip();
        return;
    }
    const std::wstring text = HoverTipTextFor(size_t(hover_));
    if (text.empty()) {
        HideHoverTip();
        return;
    }
    hoverTipText_ = text;
    hoverTipItem_ = hover_;
    const float wDip =
        dwrite_ ?
            std::clamp(std::ceil(MeasureUiText(dwrite_.get(), text, kTipFontPx * scale_, DWRITE_FONT_WEIGHT_NORMAL) / scale_) + 2 * kTipPadX, 40.f, 340.f) :
            120.f;
    const float hDip = std::max(kTipMinH, std::ceil(kTipFontPx * 1.4f) + 2 * kTipPadY);
    hoverTipSize_ = D2D1::SizeF(wDip, hDip);
    RECT anchor = EntryRect(items_[size_t(hover_)].key);
    if (items_[size_t(hover_)].key == L"#tray" && inlineHoverPart_ == InlineTrayPart::Icon)
        if (const auto hit = InlineTrayHitAt(pointer_); hit.part == InlineTrayPart::Icon && !IsRectEmpty(&hit.screenRect))
            anchor = hit.screenRect;
    const int tipW = std::max(1, int(std::lround(wDip * scale_)));
    const int tipH = std::max(1, int(std::lround(hDip * scale_)));
    const int cx = (anchor.left + anchor.right) / 2;
    const int gap = std::max(4, int(std::lround(4 * scale_)));
    const int left = std::clamp(cx - tipW / 2, int(rect_.left + 4), std::max(int(rect_.left + 4), int(rect_.right - tipW - 4)));
    const int top = rect_.bottom + gap;
    tooltip_->Show(RECT{left, top, left + tipW, top + tipH}, false, POINT{cx, anchor.bottom}, false, true);
    tooltip_->Invalidate();
}

void MenuBar::HideHoverTip()
{
    KillTimer(surface_.Hwnd(), kTipTimer);
    hoverTipItem_ = -1;
    hoverTipText_.clear();
    if (tooltip_ && tooltip_->Visible())
        tooltip_->Hide(false);
}

void MenuBar::UpdateHoverTip()
{
    if (hoverTipItem_ < 0 || !tooltip_ || !tooltip_->Visible())
        return;
    if (hover_ < 0 || HoverTipTextFor(size_t(hover_)).empty()) {
        HideHoverTip();
        return;
    }
    ShowHoverTip();
}

void MenuBar::SetStatus(const SystemStatus& status)
{
    if (status == status_)
        return;
    status_ = status;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::SetIme(const std::wstring& glyph)
{
    if (glyph == ime_)
        return;
    ime_ = glyph;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::SetMusic(std::shared_ptr<MusicFeed> feed, bool shown, std::wstring tip)
{
    const bool relayout = shown != musicShown_;
    musicFeed_ = std::move(feed);
    musicShown_ = shown;
    musicTip_ = std::move(tip);
    if (!on_)
        return;
    if (relayout)
        Layout();
    UpdateHoverTip();
    surface_.Invalidate();
}

void MenuBar::SetUnread(int unread)
{
    if (unread == unread_)
        return;
    const bool badgeChanged = notifyInClock_ && (unread == 0) != (unread_ == 0);
    unread_ = unread;
    if (on_ && badgeChanged) // the clock makes room for its badge, or gives it back
        Layout();
    if (on_)
        surface_.Invalidate();
}

void MenuBar::SetDoNotDisturb(bool on)
{
    if (on == dnd_)
        return;
    dnd_ = on;
    if (on_ && Shows(L"notify"))
        surface_.Invalidate();
}

void MenuBar::WakeMusic()
{
    if (on_ && musicShown_ && Shows(L"nowplaying"))
        surface_.Invalidate();
}

bool MenuBar::Shows(const wchar_t* id) const { return std::ranges::find(shownItems_, id) != shownItems_.end(); }

void MenuBar::SetWeather(const Weather& weather)
{
    weather_ = weather;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::SetRadio(bool btPresent, bool btOn)
{
    if (btPresent_ == btPresent && btOn_ == btOn)
        return;
    btPresent_ = btPresent;
    btOn_ = btOn;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::SetNetSpeed(const MenuBarNetSpeed& speed)
{
    if (netSpeed_ == speed)
        return;
    netSpeed_ = speed;
    if (on_ && Shows(L"netspeed"))
        surface_.Invalidate();
}

void MenuBar::SetSysMon(const MenuBarSysMon& usage)
{
    if (sysMon_ == usage)
        return;
    const bool gpuVisChanged = (usage.gpu >= 0) != (sysMon_.gpu >= 0);
    sysMon_ = usage;
    if (on_ && Shows(L"sysmon")) {
        if (gpuVisChanged)
            Layout();
        surface_.Invalidate();
    }
}

// A right-hand entry: its panel opens below it.
void MenuBar::Press(int index)
{
    if (index < 0 || size_t(index) >= items_.size())
        return;
    const std::wstring key = items_[size_t(index)].key;
    const RECT anchor = EntryRect(key);
    if (key.starts_with(L"#app:")) { // its tray icon's click when it has one, as in the tray; else the app
        const size_t slot = std::stoul(key.substr(5));
        if (const auto tray = TrayForSlot(slot); tray && onTrayClick) {
            onTrayClick(*tray, anchor, false);
            return;
        }
        const size_t appIdx = slot < appSlots_.size() ? appSlots_[slot].appIndex : slot;
        if (appIdx < apps_.size() && onApp)
            onApp(apps_[appIdx]);
    } else if (key.starts_with(L"#menu:")) { // the app's own menu: a press on the one just closed only closed it
        const int which = key == L"#menu:more" ? kMenuMore : int(std::stoul(key.substr(6)));
        if (which != closedMenu_ || GetTickCount64() - closedMenuAt_ > 400)
            OpenAppMenu(which);
    } else if (key == L"#vitro" || key == L"#front") { // their menus, below the island
        const POINT at{anchor.left, rect_.top + LONG(std::lround((Top() + height_ + 4) * scale_))};
        if (key == L"#vitro" && onSystemMenu)
            onSystemMenu(at);
        else if (key == L"#front" && front_ && onAppMenu)
            onAppMenu(front_->key, at);
    } else if (key == L"#clock" && onClock)
        onClock(anchor, rect_);
    else if (key == L"#notify" && onNotify)
        onNotify(anchor, rect_);
    else if (key == L"#network" && onWifi)
        onWifi(anchor, rect_);
    else if (key == L"#bluetooth" && onBluetooth)
        onBluetooth(anchor, rect_);
    else if ((key == L"#control" || key == L"#status") && onControl)
        onControl(anchor, rect_);
    else if (key == L"#tray") {
        if (trayStyle_ == MenuBarTrayStyle::Inline) {
            const auto hit = InlineTrayHitAt(pointer_);
            if (hit.part == InlineTrayPart::Icon && hit.iconIndex < inlineTray_.size() && onTrayClick)
                onTrayClick(*inlineTray_[hit.iconIndex], hit.screenRect, false);
            else if (hit.part == InlineTrayPart::Overflow && onTray)
                onTray(hit.screenRect, rect_);
            else
                ToggleInlineTray(anchor);
        } else if (onTray) {
            onTray(anchor, rect_);
        }
    } else if (key == L"#nowplaying" && onNowPlaying)
        onNowPlaying(anchor, rect_);
    else if (key == L"#spotlight" && onSpotlight)
        onSpotlight();
    else if (key == L"#weather" && onWeather)
        onWeather(anchor, rect_);
    else if (key == L"#ime" && onIme)
        onIme();
}

} // namespace vitro
