#include "ui/fence_model.h"

#include <objbase.h>
#include <oleidl.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <utility>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace {

LONG Px(float dip, float scale) { return LONG(std::lround(dip * scale)); }

// ---- names of the enums in fences.json ----

template<typename E> struct EnumName {
    E value;
    const wchar_t* name;
};

constexpr std::array<EnumName<FenceDock>, 5> kDocks{
    {{FenceDock::None, L"none"}, {FenceDock::Left, L"left"}, {FenceDock::Top, L"top"}, {FenceDock::Right, L"right"}, {FenceDock::Bottom, L"bottom"}}};
constexpr std::array<EnumName<FenceView>, 2> kViews{{{FenceView::Icons, L"icons"}, {FenceView::List, L"list"}}};
constexpr std::array<EnumName<FenceSort>, 4> kSorts{
    {{FenceSort::Name, L"name"}, {FenceSort::Kind, L"kind"}, {FenceSort::Modified, L"modified"}, {FenceSort::Custom, L"custom"}}};

template<typename E, size_t N> E ParseEnum(const std::array<EnumName<E>, N>& names, const std::wstring& text)
{
    for (const auto& n : names)
        if (text == n.name)
            return n.value;
    return names.front().value;
}

template<typename E, size_t N> const wchar_t* EnumText(const std::array<EnumName<E>, N>& names, E value)
{
    for (const auto& n : names)
        if (n.value == value)
            return n.name;
    return names.front().name;
}

// Typed reads that take the fallback for a missing key or a value of another type (the Get*
// methods throw on a type mismatch).
std::wstring Str(const json::JsonObject& o, const wchar_t* key, const wchar_t* fallback = L"")
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : fallback;
}

float Num(const json::JsonObject& o, const wchar_t* key, float fallback)
{
    const auto v = o.TryLookup(key);
    if (!v || v.ValueType() != json::JsonValueType::Number)
        return fallback;
    const double d = v.GetNumber();
    return std::isfinite(d) ? float(d) : fallback;
}

bool Bool(const json::JsonObject& o, const wchar_t* key, bool fallback)
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::Boolean ? v.GetBoolean() : fallback;
}

bool ReservedDeviceName(const std::wstring& stem)
{
    static constexpr std::array<const wchar_t*, 4> kPlain{L"CON", L"PRN", L"AUX", L"NUL"};
    for (const wchar_t* r : kPlain)
        if (_wcsicmp(stem.c_str(), r) == 0)
            return true;
    if (stem.size() == 4 && (_wcsnicmp(stem.c_str(), L"COM", 3) == 0 || _wcsnicmp(stem.c_str(), L"LPT", 3) == 0))
        return stem[3] >= L'1' && stem[3] <= L'9';
    return false;
}

} // namespace

// ---- geometry ----

RECT FenceRect(const Fence& f, const RECT& work, float scale)
{
    const LONG workW = work.right - work.left, workH = work.bottom - work.top;
    LONG w = std::max(Px(std::max(f.w, kFenceMinW), scale), 1L);
    LONG h = f.rolledUp ? Px(kFenceTitleH, scale) : Px(std::max(f.h, kFenceMinH), scale);
    w = std::min(w, std::max(workW, 1L));
    h = std::min(h, std::max(workH, 1L));
    const float x = std::isfinite(f.x) ? f.x : 0, y = std::isfinite(f.y) ? f.y : 0;
    const LONG left = std::clamp(work.left + Px(x, scale), work.left, std::max(work.left, work.right - w));
    const LONG top = std::clamp(work.top + Px(y, scale), work.top, std::max(work.top, work.bottom - h));
    return {left, top, left + w, top + h};
}

void StoreFenceRect(Fence& f, const RECT& r, const RECT& work, float scale)
{
    if (!(scale > 0))
        return;
    f.x = float(r.left - work.left) / scale;
    f.y = float(r.top - work.top) / scale;
    f.w = std::max(kFenceMinW, float(r.right - r.left) / scale);
    if (!f.rolledUp) // a rolled-up fence keeps the height it opens to
        f.h = std::max(kFenceMinH, float(r.bottom - r.top) / scale);
}

FenceDock DockFor(const RECT& r, const RECT& work, float scale)
{
    const LONG snap = Px(kFenceSnapDip, scale);
    const std::array<std::pair<FenceDock, LONG>, 4> gaps{{{FenceDock::Left, r.left - work.left},
                                                          {FenceDock::Right, work.right - r.right},
                                                          {FenceDock::Top, r.top - work.top},
                                                          {FenceDock::Bottom, work.bottom - r.bottom}}};
    FenceDock best = FenceDock::None;
    LONG bestGap = snap + 1;
    for (const auto& [dock, gap] : gaps) {
        const LONG g = std::max(gap, 0L); // past the edge counts as on it
        if (g <= snap && g < bestGap) {
            best = dock;
            bestGap = g;
        }
    }
    return best;
}

RECT FlushToEdge(const RECT& r, FenceDock dock, const RECT& work)
{
    RECT out = r;
    switch (dock) {
    case FenceDock::Left: OffsetRect(&out, work.left - r.left, 0); break;
    case FenceDock::Right: OffsetRect(&out, work.right - r.right, 0); break;
    case FenceDock::Top: OffsetRect(&out, 0, work.top - r.top); break;
    case FenceDock::Bottom: OffsetRect(&out, 0, work.bottom - r.bottom); break;
    case FenceDock::None: break;
    }
    return out;
}

D2D1_RECT_F FenceTitleBand(FenceDock dock, float w, float h)
{
    const float title = std::min(h, kFenceTitleH), side = std::min(w, kFenceSideBand);
    switch (dock) {
    case FenceDock::Bottom: return D2D1::RectF(0, h - title, w, h);
    case FenceDock::Left: return D2D1::RectF(0, 0, side, h);
    case FenceDock::Right: return D2D1::RectF(w - side, 0, w, h);
    case FenceDock::Top:
    case FenceDock::None: break;
    }
    return D2D1::RectF(0, 0, w, title);
}

D2D1_RECT_F FenceBody(FenceDock dock, float w, float h)
{
    const D2D1_RECT_F band = FenceTitleBand(dock, w, h);
    switch (dock) {
    case FenceDock::Bottom: return D2D1::RectF(0, 0, w, band.top);
    case FenceDock::Left: return D2D1::RectF(band.right, 0, w, h);
    case FenceDock::Right: return D2D1::RectF(0, 0, band.left, h);
    case FenceDock::Top:
    case FenceDock::None: break;
    }
    return D2D1::RectF(0, band.bottom, w, h);
}

D2D1_RECT_F FenceRevealed(FenceDock dock, float w, float h, float reveal)
{
    const float r = std::clamp(reveal, 0.f, 1.f);
    const D2D1_RECT_F band = FenceTitleBand(dock, w, h);
    switch (dock) {
    case FenceDock::Top: return D2D1::RectF(0, 0, w, band.bottom + (h - band.bottom) * r);
    case FenceDock::Bottom: return D2D1::RectF(0, band.top * (1 - r), w, h);
    case FenceDock::Left: return D2D1::RectF(0, 0, band.right + (w - band.right) * r, h);
    case FenceDock::Right: return D2D1::RectF(band.left * (1 - r), 0, w, h);
    case FenceDock::None: break;
    }
    return D2D1::RectF(0, 0, w, h);
}

RECT FenceBandRect(const RECT& r, FenceDock dock, float scale)
{
    const LONG title = std::min(Px(kFenceTitleH, scale), r.bottom - r.top), side = std::min(Px(kFenceSideBand, scale), r.right - r.left);
    switch (dock) {
    case FenceDock::Top: return {r.left, r.top, r.right, r.top + title};
    case FenceDock::Bottom: return {r.left, r.bottom - title, r.right, r.bottom};
    case FenceDock::Left: return {r.left, r.top, r.left + side, r.bottom};
    case FenceDock::Right: return {r.right - side, r.top, r.right, r.bottom};
    case FenceDock::None: break;
    }
    return r;
}

RECT EdgeTriggerRect(const RECT& r, FenceDock dock, const RECT& work, float scale)
{
    const LONG depth = std::max(2L, Px(kFenceTriggerDip, scale));
    switch (dock) {
    case FenceDock::Left: return {work.left, r.top, work.left + depth, r.bottom};
    case FenceDock::Right: return {work.right - depth, r.top, work.right, r.bottom};
    case FenceDock::Top: return {r.left, work.top, r.right, work.top + depth};
    case FenceDock::Bottom: return {r.left, work.bottom - depth, r.right, work.bottom};
    case FenceDock::None: break;
    }
    return {};
}

bool FenceTuckedUnderBar(FenceDock dock, const RECT& work, const RECT& bounds) { return dock == FenceDock::Top && work.top > bounds.top; }

RECT TuckedTriggerRect(const RECT& r, const RECT& bounds, float scale)
{
    const LONG depth = std::max(2L, Px(kFenceTriggerDip, scale));
    return {r.left, bounds.top, r.right, bounds.top + depth};
}

FenceEdge FenceEdgeOf(const RECT& r, FenceDock dock, const RECT& work, const RECT& bounds, const FenceBarRow* bar, float scale)
{
    const FenceEdge open{FenceBandRect(r, dock, scale), EdgeTriggerRect(r, dock, work, scale), false};
    if (!FenceTuckedUnderBar(dock, work, bounds))
        return open;
    const RECT top = TuckedTriggerRect(r, bounds, scale);
    if (!bar || !bar->clear || bar->row.bottom <= bar->row.top)
        return {RECT{}, top, false};
    const LONG gap = Px(kFenceBarGapDip, scale);
    const bool covered = std::ranges::any_of(bar->taken, [&](const RECT& t) { return t.left - gap < r.right && t.right + gap > r.left; });
    if (covered)
        return open;
    return {RECT{r.left, bar->row.top, r.right, bar->row.bottom}, top, true};
}

int FenceGripAt(float x, float y, float w, float h, bool rolledUp)
{
    if (x < 0 || y < 0 || x >= w || y >= h)
        return 0;
    int grips = 0;
    if (x < kFenceGripDip)
        grips |= kGripLeft;
    else if (x >= w - kFenceGripDip)
        grips |= kGripRight;
    if (!rolledUp) {
        if (y < kFenceGripDip)
            grips |= kGripTop;
        else if (y >= h - kFenceGripDip)
            grips |= kGripBottom;
    }
    return grips;
}

RECT ResizeFence(const RECT& down, int grips, LONG dx, LONG dy, LONG minW, LONG minH)
{
    RECT r = down;
    if (grips & kGripLeft)
        r.left = std::min(down.left + dx, down.right - minW);
    if (grips & kGripRight)
        r.right = std::max(down.right + dx, down.left + minW);
    if (grips & kGripTop)
        r.top = std::min(down.top + dy, down.bottom - minH);
    if (grips & kGripBottom)
        r.bottom = std::max(down.bottom + dy, down.top + minH);
    return r;
}

// ---- the items ----

namespace {

bool NameBefore(const std::wstring& a, const std::wstring& b)
{
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0) ==
           CSTR_LESS_THAN;
}

bool ExplorerBefore(const FenceEntry& a, const FenceEntry& b)
{
    if (a.folder != b.folder)
        return a.folder;
    return NameBefore(a.name, b.name);
}

} // namespace

std::vector<size_t> FenceOrder(const std::vector<FenceEntry>& entries, FenceSort sort, const std::vector<std::wstring>& custom)
{
    std::vector<size_t> order(entries.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    auto by = [&](auto before) { std::ranges::stable_sort(order, [&](size_t a, size_t b) { return before(entries[a], entries[b]); }); };
    switch (sort) {
    case FenceSort::Name: by(ExplorerBefore); break;
    case FenceSort::Kind: by([](const FenceEntry& a, const FenceEntry& b) { return a.kind != b.kind ? a.kind < b.kind : NameBefore(a.name, b.name); }); break;
    case FenceSort::Modified:
        by([](const FenceEntry& a, const FenceEntry& b) { return a.modified != b.modified ? a.modified > b.modified : NameBefore(a.name, b.name); });
        break;
    case FenceSort::Custom: {
        auto place = [&](const FenceEntry& e) {
            const auto it = std::ranges::find(custom, e.name);
            return it == custom.end() ? custom.size() : size_t(it - custom.begin());
        };
        by([&](const FenceEntry& a, const FenceEntry& b) {
            const size_t pa = place(a), pb = place(b);
            return pa != pb ? pa < pb : pa == custom.size() && ExplorerBefore(a, b);
        });
        break;
    }
    }
    return order;
}

FenceLayout LayoutFence(FenceView view, const D2D1_RECT_F& body, size_t count)
{
    FenceLayout l;
    l.left = body.left;
    l.top = body.top;
    const float avail = std::max(1.f, body.right - body.left - 2 * l.padX);
    if (view == FenceView::Icons) {
        l.cols = std::max(1, int(avail / kFenceIconCellW));
        l.cellW = avail / float(l.cols);
        l.cellH = kFenceIconCellH;
    } else {
        l.cols = 1;
        l.cellW = avail;
        l.cellH = kFenceListRowH;
    }
    const size_t rows = (count + size_t(l.cols) - 1) / size_t(l.cols);
    l.contentH = 2 * l.padY + float(rows) * l.cellH;
    l.viewH = std::max(0.f, body.bottom - body.top);
    return l;
}

D2D1_RECT_F FenceCell(const FenceLayout& l, size_t i, float scroll)
{
    const float x = l.left + l.padX + float(i % size_t(l.cols)) * l.cellW;
    const float y = l.top + l.padY + float(i / size_t(l.cols)) * l.cellH - scroll;
    return D2D1::RectF(x, y, x + l.cellW, y + l.cellH);
}

int FenceItemAt(const FenceLayout& l, float x, float y, float scroll, size_t count)
{
    if (y < l.top || y >= l.top + l.viewH || x < l.left + l.padX || l.cellW <= 0 || l.cellH <= 0)
        return -1;
    const float cx = (x - l.left - l.padX) / l.cellW, cy = (y - l.top - l.padY + scroll) / l.cellH;
    if (cx >= float(l.cols) || cy < 0)
        return -1;
    const size_t i = size_t(cy) * size_t(l.cols) + size_t(cx);
    return i < count ? int(i) : -1;
}

float ClampFenceScroll(const FenceLayout& l, float scroll) { return std::clamp(scroll, 0.f, std::max(0.f, l.contentH - l.viewH)); }

DWORD FenceDropEffect(DWORD keyState, bool sameVolume, bool alreadyThere, DWORD allowed)
{
    if (alreadyThere)
        return DROPEFFECT_NONE;
    const DWORD want = (keyState & MK_CONTROL) ? DROPEFFECT_COPY : (keyState & MK_SHIFT) ? DROPEFFECT_MOVE : sameVolume ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    const DWORD other = want == DROPEFFECT_MOVE ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
    return (allowed & want) ? want : (allowed & other) ? other : DROPEFFECT_NONE;
}

// ---- the drawer ----

bool FenceDrawer::Update(const Input& in)
{
    if (in.held) {
        leftAt_ = -1;
        return out_;
    }
    if (!out_) {
        if (!in.onTrigger) {
            triggerSince_ = -1;
            return false;
        }
        if (triggerSince_ < 0)
            triggerSince_ = in.nowMs;
        if (in.dragging || in.nowMs - triggerSince_ >= kFenceDwellMs) {
            out_ = true;
            triggerSince_ = -1;
            leftAt_ = -1;
        }
        return out_;
    }
    if (in.overFence || in.onTrigger) {
        leftAt_ = -1;
        return true;
    }
    if (leftAt_ < 0)
        leftAt_ = in.nowMs;
    if (in.nowMs - leftAt_ >= kFenceLeaveMs)
        Reset();
    return out_;
}

void FenceDrawer::Open(double nowMs)
{
    out_ = true;
    triggerSince_ = -1;
    leftAt_ = nowMs;
}

void FenceDrawer::Reset()
{
    out_ = false;
    triggerSince_ = -1;
    leftAt_ = -1;
}

// ---- folders ----

std::wstring FenceFolderName(const std::wstring& title, const std::wstring& fallback)
{
    constexpr size_t kMaxName = 120;
    std::wstring name;
    name.reserve(title.size());
    for (wchar_t ch : title) {
        if (ch < 32 || std::wcschr(L"<>:\"/\\|?*", ch))
            continue;
        name.push_back(ch);
    }
    auto trim = [&] {
        while (!name.empty() && (name.back() == L' ' || name.back() == L'.'))
            name.pop_back();
        const size_t first = name.find_first_not_of(L' ');
        name.erase(0, first == std::wstring::npos ? name.size() : first);
    };
    trim();
    if (name.size() > kMaxName) {
        name.resize(kMaxName);
        if (IS_HIGH_SURROGATE(name.back())) // half of a character
            name.pop_back();
        trim();
    }
    if (name.empty())
        return fallback;
    const size_t dot = name.find(L'.');
    if (ReservedDeviceName(name.substr(0, dot)))
        name.insert(dot == std::wstring::npos ? name.size() : dot, L"_");
    return name;
}

std::wstring UniqueFolderName(const std::wstring& name, const std::function<bool(const std::wstring&)>& taken)
{
    if (!taken(name))
        return name;
    for (int n = 2; n < 10000; ++n) {
        std::wstring candidate = name + L" (" + std::to_wstring(n) + L")";
        if (!taken(candidate))
            return candidate;
    }
    return name + L" (" + NewFenceId().substr(0, 8) + L")";
}

// ---- fences.json ----

bool ParseFencesJson(const std::wstring& text, std::vector<Fence>& out)
{
    out.clear();
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o) || !o.HasKey(L"fences") || o.GetNamedValue(L"fences").ValueType() != json::JsonValueType::Array)
        return false;
    for (const auto& v : o.GetNamedArray(L"fences")) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        const json::JsonObject e = v.GetObject();
        Fence f;
        f.id = Str(e, L"id");
        f.folder = Str(e, L"folder");
        if (f.id.empty() || f.folder.empty())
            continue;
        if (std::ranges::any_of(out, [&](const Fence& g) { return g.id == f.id; }))
            continue; // the first of two with one id
        f.title = Str(e, L"title");
        f.managed = Bool(e, L"managed", false);
        f.display = Str(e, L"display");
        f.x = std::max(0.f, Num(e, L"x", 40));
        f.y = std::max(0.f, Num(e, L"y", 40));
        f.w = std::max(kFenceMinW, Num(e, L"w", kFenceDefaultW));
        f.h = std::max(kFenceMinH, Num(e, L"h", kFenceDefaultH));
        f.rolledUp = Bool(e, L"rolledUp", false);
        f.dock = ParseEnum(kDocks, Str(e, L"dock"));
        f.view = ParseEnum(kViews, Str(e, L"view"));
        f.sort = ParseEnum(kSorts, Str(e, L"sort"));
        const auto order = e.TryLookup(L"order");
        if (order && order.ValueType() == json::JsonValueType::Array)
            for (const auto& name : order.GetArray())
                if (name.ValueType() == json::JsonValueType::String && !name.GetString().empty())
                    f.order.emplace_back(name.GetString());
        out.push_back(std::move(f));
    }
    return true;
}

std::wstring SerializeFencesJson(const std::vector<Fence>& fences)
{
    json::JsonArray list;
    for (const Fence& f : fences) {
        json::JsonObject e;
        e.SetNamedValue(L"id", json::JsonValue::CreateStringValue(f.id));
        e.SetNamedValue(L"title", json::JsonValue::CreateStringValue(f.title));
        e.SetNamedValue(L"folder", json::JsonValue::CreateStringValue(f.folder));
        e.SetNamedValue(L"managed", json::JsonValue::CreateBooleanValue(f.managed));
        e.SetNamedValue(L"display", json::JsonValue::CreateStringValue(f.display));
        e.SetNamedValue(L"x", json::JsonValue::CreateNumberValue(std::round(double(f.x) * 10) / 10));
        e.SetNamedValue(L"y", json::JsonValue::CreateNumberValue(std::round(double(f.y) * 10) / 10));
        e.SetNamedValue(L"w", json::JsonValue::CreateNumberValue(std::round(double(f.w) * 10) / 10));
        e.SetNamedValue(L"h", json::JsonValue::CreateNumberValue(std::round(double(f.h) * 10) / 10));
        e.SetNamedValue(L"rolledUp", json::JsonValue::CreateBooleanValue(f.rolledUp));
        e.SetNamedValue(L"dock", json::JsonValue::CreateStringValue(EnumText(kDocks, f.dock)));
        e.SetNamedValue(L"view", json::JsonValue::CreateStringValue(EnumText(kViews, f.view)));
        e.SetNamedValue(L"sort", json::JsonValue::CreateStringValue(EnumText(kSorts, f.sort)));
        json::JsonArray order;
        for (const std::wstring& name : f.order)
            order.Append(json::JsonValue::CreateStringValue(name));
        e.SetNamedValue(L"order", order);
        list.Append(e);
    }
    json::JsonObject o;
    o.SetNamedValue(L"version", json::JsonValue::CreateNumberValue(1));
    o.SetNamedValue(L"fences", list);
    return std::wstring(o.Stringify());
}

std::wstring NewFenceId()
{
    GUID g{};
    if (FAILED(CoCreateGuid(&g)))
        return L"";
    wchar_t buf[33];
    swprintf_s(buf, L"%08lx%04hx%04hx%02x%02x%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4],
               g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

} // namespace vitro
