#include "ui/widget_internal.h"
#include "ui/stage_merge.h"

#include "localization.h"
#include "log.h"
#include "settings.h"
#include "shell/displays.h"
#include "../posted.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <cmath>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace widget_detail {

const wchar_t* NameOf(WidgetKind kind) { return DescribeWidget(kind).name; }

bool ParseKind(const std::wstring& name, WidgetKind& kind)
{
    const WidgetDescriptor* d = FindWidgetKind(name);
    return d ? (kind = d->kind, true) : false;
}

std::wstring ClampText(std::wstring text, size_t max)
{
    if (text.size() <= max)
        return text;
    return text.substr(0, max - (max && IS_HIGH_SURROGATE(text[max - 1]) ? 1 : 0));
}

// The first city of the local time zone's name: "(UTC+08:00) 北京，重庆，…" -> "北京".
std::wstring LocalCity()
{
    DYNAMIC_TIME_ZONE_INFORMATION tz{};
    if (GetDynamicTimeZoneInformation(&tz) == TIME_ZONE_ID_INVALID)
        return {};
    std::wstring key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\" + std::wstring(tz.TimeZoneKeyName);
    wchar_t display[256] = {};
    DWORD size = sizeof(display);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"Display", RRF_RT_REG_SZ, nullptr, display, &size) != ERROR_SUCCESS)
        return {};
    std::wstring d = display;
    size_t open = d.find(L") ");
    if (open != std::wstring::npos)
        d = d.substr(open + 2);
    size_t end = d.find_first_of(L"，,");
    return CanonicalCity(end == std::wstring::npos ? d : d.substr(0, end));
}

} // namespace widget_detail

using namespace widget_detail;

namespace {

std::wstring LayoutPath()
{
    std::wstring p = SettingsPath();
    return p.substr(0, p.find_last_of(L'\\')) + L"\\widgets.json";
}

std::vector<std::wstring> ParseCityList(const json::JsonObject& e)
{
    std::vector<std::wstring> cities;
    if (!e.HasKey(widgets_file::kCities) || e.GetNamedValue(widgets_file::kCities).ValueType() != json::JsonValueType::Array)
        return cities;
    for (const auto& cv : e.GetNamedArray(widgets_file::kCities))
        if (cv.ValueType() == json::JsonValueType::String)
            cities.emplace_back(CanonicalCity(std::wstring(cv.GetString())));
    return cities;
}

std::vector<Reminder> ParseReminderItems(const json::JsonObject& e)
{
    std::vector<Reminder> items;
    if (!e.HasKey(L"items") || e.GetNamedValue(L"items").ValueType() != json::JsonValueType::Array)
        return items;
    for (const auto& iv : e.GetNamedArray(L"items")) {
        if (iv.ValueType() != json::JsonValueType::Object)
            continue;
        json::JsonObject io = iv.GetObject();
        items.push_back({ClampText(std::wstring(io.GetNamedString(L"text", L"")), kMaxReminderText), io.GetNamedBoolean(L"done", false)});
    }
    return items;
}

WidgetContent ParseWidgetContent(const json::JsonObject& e)
{
    WidgetContent content;
    content.text = ClampText(std::wstring(e.GetNamedString(L"text", L"")), kMaxNoteText);
    content.cities = ParseCityList(e);
    content.items = ParseReminderItems(e);
    // Its own settings: short strings by key, checked against its kind's options where read (WidgetOptionValue).
    if (e.HasKey(L"options") && e.GetNamedValue(L"options").ValueType() == json::JsonValueType::Object)
        for (const auto& kv : e.GetNamedObject(L"options")) {
            if (content.options.size() >= kMaxWidgetOptions || kv.Value().ValueType() != json::JsonValueType::String)
                continue;
            std::wstring key(kv.Key()), value(kv.Value().GetString());
            if (!key.empty() && key.size() <= 64 && value.size() <= 64)
                content.options.insert_or_assign(std::move(key), std::move(value));
        }
    return content;
}

json::JsonObject SerializeWidget(WidgetKind kind, WidgetSpan span, int col, int row, const std::wstring& display, const WidgetContent& c)
{
    json::JsonObject e;
    e.SetNamedValue(widgets_file::kKind, json::JsonValue::CreateStringValue(NameOf(kind)));
    e.SetNamedValue(widgets_file::kCols, json::JsonValue::CreateNumberValue(span.cols));
    e.SetNamedValue(widgets_file::kRows, json::JsonValue::CreateNumberValue(span.rows));
    e.SetNamedValue(widgets_file::kCol, json::JsonValue::CreateNumberValue(col));
    e.SetNamedValue(widgets_file::kRow, json::JsonValue::CreateNumberValue(row));
    if (!display.empty())
        e.SetNamedValue(widgets_file::kDisplay, json::JsonValue::CreateStringValue(display));
    if (WidgetSavesPart(kind, WidgetSaves::Text) && !c.text.empty())
        e.SetNamedValue(L"text", json::JsonValue::CreateStringValue(c.text));
    if (WidgetSavesPart(kind, WidgetSaves::Items)) {
        json::JsonArray items;
        for (const Reminder& r : c.items) {
            if (r.text.empty())
                continue; // one being typed
            json::JsonObject io;
            io.SetNamedValue(L"text", json::JsonValue::CreateStringValue(r.text));
            io.SetNamedValue(L"done", json::JsonValue::CreateBooleanValue(r.done));
            items.Append(io);
        }
        e.SetNamedValue(L"items", items);
    }
    if (!c.options.empty()) {
        json::JsonObject options;
        for (const auto& [key, value] : c.options)
            options.SetNamedValue(key, json::JsonValue::CreateStringValue(value));
        e.SetNamedValue(L"options", options);
    }
    if (!c.cities.empty()) {
        json::JsonArray cities;
        for (const std::wstring& city : c.cities)
            cities.Append(json::JsonValue::CreateStringValue(city));
        e.SetNamedValue(widgets_file::kCities, cities);
    }
    return e;
}

bool SameWidgetDisplay(const WidgetDisplay& a, const WidgetDisplay& b)
{
    return a.id == b.id && a.monitor == b.monitor && EqualRect(&a.bounds, &b.bounds) && EqualRect(&a.work, &b.work) && a.primary == b.primary &&
           a.stageSide == b.stageSide && a.barEdge == b.barEdge && a.scale == b.scale;
}

bool SameDisplayGeometry(const std::vector<WidgetDisplay>& a, const std::vector<WidgetDisplay>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].monitor != b[i].monitor || !EqualRect(&a[i].bounds, &b[i].bounds) || !EqualRect(&a[i].work, &b[i].work) ||
            a[i].scale != b[i].scale)
            return false;
    return true;
}

void AddUniqueDisplay(std::vector<std::wstring>& list, const std::wstring& id)
{
    if (!id.empty() && std::ranges::find(list, id) == list.end())
        list.push_back(id);
}

// A saved widget's span: its "cols" and "rows" (each within the grid's cap); an older file's "size"
// (small, medium, large) read as 1×1, 2×1, 2×2.
WidgetSpan ReadWidgetSpan(const json::JsonObject& e)
{
    auto number = [&](const wchar_t* k) { return e.HasKey(k) && e.GetNamedValue(k).ValueType() == json::JsonValueType::Number ? e.GetNamedNumber(k) : 0.0; };
    const double cols = number(widgets_file::kCols), rows = number(widgets_file::kRows);
    if (cols >= 1 && rows >= 1)
        return WidgetSpan{std::min(int(cols), kWidgetMaxCols), std::min(int(rows), kWidgetMaxRows)};
    const bool named = e.HasKey(widgets_file::kSize) && e.GetNamedValue(widgets_file::kSize).ValueType() == json::JsonValueType::String;
    return ParseSizeName(named ? std::wstring(e.GetNamedString(widgets_file::kSize)) : std::wstring());
}

} // namespace

bool DesktopWidgets::ParseKindName(const std::wstring& kind, WidgetKind& outKind) { return ParseKind(kind, outKind); }

// ---- pure per-display geometry, persistence, seeding and drop-target logic ---

RECT WidgetDisplayWorkArea(const WidgetDisplay& display)
{
    RECT wa = display.work;
    if (IsRectEmpty(&wa) && display.monitor) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(display.monitor, &mi))
            wa = mi.rcWork;
    }
    const float s = display.scale > 0.f ? display.scale : PopupScale(wa);
    if (display.barEdge) {
        const LONG room = LONG(std::lround(90 * s));
        switch (*display.barEdge) {
        case BarEdge::Top: wa.top = std::min(wa.bottom, wa.top + room); break;
        case BarEdge::Left: wa.left = std::min(wa.right, wa.left + room); break;
        case BarEdge::Right: wa.right = std::max(wa.left, wa.right - room); break;
        default: wa.bottom = std::max(wa.top, wa.bottom - room); break;
        }
    }
    const LONG strip = LONG(std::lround(kStageStripW * s));
    if (display.stageSide < 0)
        wa.left = std::min(wa.right, wa.left + strip);
    else if (display.stageSide > 0)
        wa.right = std::max(wa.left, wa.right - strip);
    return wa;
}

float WidgetDisplayScale(const WidgetDisplay& display)
{
    if (display.scale > 0.f)
        return display.scale;
    if (!IsRectEmpty(&display.work))
        return PopupScale(display.work);
    return PopupScale(WidgetDisplayWorkArea(display));
}

int WidgetDisplayCols(const WidgetDisplay& display)
{
    const RECT wa = WidgetDisplayWorkArea(display);
    const float s = WidgetDisplayScale(display);
    return std::max(1, int((float(wa.right - wa.left) / s - 2 * kMargin + kWidgetGap) / (kWidgetCell + kWidgetGap)));
}

int WidgetDisplayRows(const WidgetDisplay& display)
{
    const RECT wa = WidgetDisplayWorkArea(display);
    const float s = WidgetDisplayScale(display);
    return std::max(1, int((float(wa.bottom - wa.top) / s - 2 * kMargin + kWidgetGap) / (kWidgetCell + kWidgetGap)));
}

// One grid per display, hugging the edge the widgets live by (kMargin from it): whatever the grid
// does not fill is left at the far edge, so any two neighbours stand kWidgetGap apart.
RECT WidgetDisplayCellRect(const WidgetDisplay& display, int col, int row, WidgetSpan span, bool onRight)
{
    const int maxCol = std::max(0, WidgetDisplayCols(display) - span.cols);
    const int maxRow = std::max(0, WidgetDisplayRows(display) - span.rows);
    col = std::clamp(col, 0, maxCol);
    row = std::clamp(row, 0, maxRow);
    const RECT wa = WidgetDisplayWorkArea(display);
    const float s = WidgetDisplayScale(display);
    const float step = kWidgetCell + kWidgetGap;
    const float left = onRight ? float(wa.right - wa.left) / s - kMargin - float(col) * step - WidgetWidth(span) : kMargin + float(col) * step;
    const int x = wa.left + int(std::lround(left * s));
    const int y = wa.top + int(std::lround((kMargin + float(row) * step) * s));
    return RECT{x, y, x + int(std::lround(WidgetWidth(span) * s)), y + int(std::lround(WidgetHeight(span) * s))};
}

WidgetContent CopyWidgetContent(const WidgetContent& src)
{
    WidgetContent dst;
    dst.text = src.text;
    dst.items = src.items;
    dst.cities = src.cities;
    dst.options = src.options;
    return dst;
}

bool ParseWidgetLayoutJson(const std::wstring& text, const std::wstring& desktopDisplayId, WidgetLayoutData& out)
{
    out = {};
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o) || !o.HasKey(widgets_file::kWidgets) ||
        o.GetNamedValue(widgets_file::kWidgets).ValueType() != json::JsonValueType::Array)
        return false;
    const bool hasSeededKey =
        o.HasKey(widgets_file::kSeededDisplays) && o.GetNamedValue(widgets_file::kSeededDisplays).ValueType() == json::JsonValueType::Array;
    if (hasSeededKey) {
        for (const auto& sv : o.GetNamedArray(widgets_file::kSeededDisplays))
            if (sv.ValueType() == json::JsonValueType::String)
                AddUniqueDisplay(out.seededDisplays, std::wstring(sv.GetString()));
    }
    for (const auto& v : o.GetNamedArray(widgets_file::kWidgets)) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        json::JsonObject e = v.GetObject();
        WidgetKind k;
        if (!ParseKind(std::wstring(e.GetNamedString(widgets_file::kKind, L"")), k))
            continue;
        // A span the kind does not have (hand-edited, or a kind's shapes narrowed since): one it has.
        const WidgetSpan span = NormalizeWidgetSpan(k, ReadWidgetSpan(e));
        std::wstring display(e.GetNamedString(widgets_file::kDisplay, L""));
        if (display.empty())
            display = desktopDisplayId;
        WidgetContent content = ParseWidgetContent(e);
        AddUniqueDisplay(out.seededDisplays, display);
        out.widgets.push_back(
            {k, span, int(e.GetNamedNumber(widgets_file::kCol, 0)), int(e.GetNamedNumber(widgets_file::kRow, 0)), std::move(display), std::move(content)});
    }
    if (!hasSeededKey)
        AddUniqueDisplay(out.seededDisplays, desktopDisplayId);
    return true;
}

std::wstring SerializeWidgetLayoutJson(const WidgetLayoutData& data)
{
    json::JsonArray list;
    for (const WidgetRecord& w : data.widgets)
        list.Append(SerializeWidget(w.kind, w.span, w.col, w.row, w.display, w.content));
    json::JsonObject o;
    o.SetNamedValue(widgets_file::kWidgets, list);
    std::vector<std::wstring> seeded;
    for (const std::wstring& id : data.seededDisplays)
        AddUniqueDisplay(seeded, id);
    std::ranges::sort(seeded);
    json::JsonArray seededArr;
    for (const std::wstring& id : seeded)
        seededArr.Append(json::JsonValue::CreateStringValue(id));
    o.SetNamedValue(widgets_file::kSeededDisplays, seededArr);
    return std::wstring(o.Stringify());
}

bool SeedMissingWidgetDisplays(std::vector<WidgetRecord>& widgets, std::vector<std::wstring>& seededDisplays, const std::vector<WidgetDisplay>& displays,
                               const std::wstring& desktopDisplayId, bool allDisplays)
{
    if (!allDisplays)
        return false;
    bool changed = false;
    auto isSeeded = [&](const std::wstring& id) { return std::ranges::find(seededDisplays, id) != seededDisplays.end(); };
    std::vector<size_t> sourceIndices;
    for (size_t i = 0; i < widgets.size(); ++i)
        if (widgets[i].display == desktopDisplayId)
            sourceIndices.push_back(i);
    for (const WidgetDisplay& d : displays) {
        if (d.id.empty() || isSeeded(d.id))
            continue;
        if (d.id == desktopDisplayId || std::ranges::any_of(widgets, [&](const WidgetRecord& w) { return w.display == d.id; })) {
            seededDisplays.push_back(d.id);
            changed = true;
            continue;
        }
        std::vector<WidgetGridSlot> slots;
        slots.reserve(sourceIndices.size());
        for (size_t idx : sourceIndices)
            slots.push_back({widgets[idx].span, widgets[idx].col, widgets[idx].row, widgets[idx].col, widgets[idx].row, false, widgets[idx].kind});
        RefitWidgetGrid(slots, WidgetDisplayCols(d), WidgetDisplayRows(d));
        for (size_t k = 0; k < sourceIndices.size(); ++k) {
            const WidgetRecord& src = widgets[sourceIndices[k]];
            const WidgetGridSlot& slot = slots[k];
            widgets.push_back(
                {src.kind, src.span, slot.overflowHidden ? src.col : slot.col, slot.overflowHidden ? src.row : slot.row, d.id, CopyWidgetContent(src.content)});
        }
        seededDisplays.push_back(d.id);
        changed = true;
    }
    return changed;
}

WidgetDropTarget ResolveWidgetDropTarget(const std::vector<WidgetDisplay>& activeDisplays, const std::wstring& sourceDisplay, int sourceCol, int sourceRow,
                                         WidgetSpan span, RECT droppedRect, POINT releasePoint, bool onRight, const std::vector<WidgetPlacement>& occupied)
{
    WidgetDropTarget fallback{sourceDisplay, sourceCol, sourceRow, false};
    if (activeDisplays.empty())
        return fallback;
    auto findById = [&](const std::wstring& id) -> const WidgetDisplay* {
        for (const auto& d : activeDisplays)
            if (d.id == id)
                return &d;
        return nullptr;
    };
    const WidgetDisplay* target = nullptr;
    for (const auto& d : activeDisplays) {
        if (PtInRect(&d.bounds, releasePoint)) {
            target = &d;
            break;
        }
    }
    if (!target)
        target = findById(sourceDisplay);
    if (!target)
        return fallback;

    const RECT wa = WidgetDisplayWorkArea(*target);
    const float s = WidgetDisplayScale(*target);
    const float step = kWidgetCell + kWidgetGap;
    const float cx = float(droppedRect.left + droppedRect.right) * 0.5f;
    const float cy = float(droppedRect.top + droppedRect.bottom) * 0.5f;
    const float halfW = WidgetWidth(span) * s * 0.5f;
    const float halfH = WidgetHeight(span) * s * 0.5f;
    const float colDip = onRight ? (float(wa.right) - (cx + halfW)) / s - kMargin : ((cx - halfW) - float(wa.left)) / s - kMargin;
    const float rowDip = ((cy - halfH) - float(wa.top)) / s - kMargin;
    const float fCol = colDip / step;
    const float fRow = rowDip / step;

    const int cols = WidgetDisplayCols(*target);
    const int rows = WidgetDisplayRows(*target);
    const int spanC = span.cols;
    const int spanR = span.rows;
    auto fits = [&](int c, int r) {
        if (c < 0 || r < 0 || c + spanC > cols || r + spanR > rows)
            return false;
        return std::ranges::none_of(occupied, [&](const WidgetPlacement& o) {
            return o.display == target->id && c < o.col + o.span.cols && o.col < c + spanC && r < o.row + o.span.rows && o.row < r + spanR;
        });
    };

    float best = 1e9f;
    int bestC = sourceCol, bestR = sourceRow;
    bool found = false;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            if (!fits(c, r))
                continue;
            const float d = (float(c) - fCol) * (float(c) - fCol) + (float(r) - fRow) * (float(r) - fRow);
            if (!found || d < best) {
                best = d;
                bestC = c;
                bestR = r;
                found = true;
            }
        }
    }
    if (!found)
        return fallback;
    return {target->id, bestC, bestR, target->id != sourceDisplay || bestC != sourceCol || bestR != sourceRow};
}

// ---- displays and grid -------------------------------------------------------

void DesktopWidgets::EnsureDisplays()
{
    if (!displays_.empty())
        return;
    const auto connected = ConnectedDisplays();
    for (const DisplayInfo& d : connected)
        displays_.push_back({d.id, d.monitor, d.bounds, d.work, d.primary, 0, BarEdge::Bottom, 0.f});
    if (desktopDisplayId_.empty() && !displays_.empty()) {
        auto it = std::ranges::find_if(displays_, [](const WidgetDisplay& d) { return d.primary; });
        desktopDisplayId_ = (it != displays_.end() ? *it : displays_.front()).id;
    }
}

const WidgetDisplay* DesktopWidgets::FindDisplay(const std::wstring& id) const
{
    for (const WidgetDisplay& d : displays_)
        if (d.id == id)
            return &d;
    return nullptr;
}

bool DesktopWidgets::IsDisplayActive(const std::wstring& id) const
{
    if (id.empty() || !FindDisplay(id))
        return false;
    return allDisplays_ || id == desktopDisplayId_;
}

const WidgetDisplay* DesktopWidgets::FindActiveDisplay(const std::wstring& id) const { return IsDisplayActive(id) ? FindDisplay(id) : nullptr; }

float DesktopWidgets::ScaleFor(const std::wstring& id) const
{
    if (const WidgetDisplay* d = FindDisplay(id))
        return WidgetDisplayScale(*d);
    if (const WidgetDisplay* d = FindDisplay(desktopDisplayId_))
        return WidgetDisplayScale(*d);
    return displays_.empty() ? 1.f : WidgetDisplayScale(displays_.front());
}

void DesktopWidgets::SetDisplays(std::vector<WidgetDisplay> displays, std::wstring desktopDisplayId, bool allDisplays, bool refresh)
{
    const bool sameList = displays.size() == displays_.size() && std::ranges::equal(displays, displays_, SameWidgetDisplay);
    if (sameList && desktopDisplayId == desktopDisplayId_ && allDisplays == allDisplays_ && !refresh)
        return;
    const bool onlyInsetsChanged = !refresh && desktopDisplayId == desktopDisplayId_ && allDisplays == allDisplays_ && SameDisplayGeometry(displays, displays_);
    displays_ = std::move(displays);
    desktopDisplayId_ = std::move(desktopDisplayId);
    allDisplays_ = allDisplays;
    if (!addTargetDisplay_.empty() && !IsDisplayActive(addTargetDisplay_))
        ClearAddTarget();
    if (!enabled_)
        return;
    const bool seeded = SeedActiveDisplays();
    RefitToGrid(onlyInsetsChanged);
    if (seeded) {
        Build();
        Save();
    }
    Restack();
}

bool DesktopWidgets::Fits(const WidgetDisplay& display, int col, int row, WidgetSpan span, const Widget* except) const
{
    if (col < 0 || row < 0 || col + span.cols > WidgetDisplayCols(display) || row + span.rows > WidgetDisplayRows(display))
        return false;
    return std::ranges::none_of(widgets_, [&](const auto& w) {
        return w.get() != except && w->display == display.id && w->displayActive && !w->overflowHidden && col < w->col + w->span.cols &&
               w->col < col + span.cols && row < w->row + w->span.rows && w->row < row + span.rows;
    });
}

bool DesktopWidgets::FreeCellNear(const WidgetDisplay& display, float col, float row, WidgetSpan span, const Widget* except, int& outCol, int& outRow) const
{
    float best = 1e9f;
    const int cols = WidgetDisplayCols(display), rows = WidgetDisplayRows(display);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            if (!Fits(display, c, r, span, except))
                continue;
            float d = (float(c) - col) * (float(c) - col) + (float(r) - row) * (float(r) - row);
            if (d < best) {
                best = d;
                outCol = c;
                outRow = r;
            }
        }
    return best < 1e9f;
}

// ---- persistence -------------------------------------------------------------

bool DesktopWidgets::AddLoadedWidget(WidgetKind kind, WidgetSpan span, int col, int row, const std::wstring& display, const WidgetContent& content)
{
    span = NormalizeWidgetSpan(kind, span);
    Widget& w = Create(kind, span, col, row, display);
    w.savedCol = col;
    w.savedRow = row;
    w.overflowHidden = false;
    w.displayActive = IsDisplayActive(display);
    w.content = content;
    return true;
}

bool DesktopWidgets::LoadFromJson(const std::wstring& text)
{
    WidgetLayoutData data;
    if (!ParseWidgetLayoutJson(text, desktopDisplayId_, data))
        return false;
    seededDisplays_ = std::move(data.seededDisplays);
    for (const WidgetRecord& r : data.widgets)
        AddLoadedWidget(r.kind, r.span, r.col, r.row, r.display, r.content);
    RefitToGrid(false);
    return true;
}

void DesktopWidgets::LoadDefaults()
{
    // First run: a column of widgets at the top left, as macOS starts.
    AddLoadedWidget(WidgetKind::Digital, WidgetSpan{2, 1}, 0, 0, desktopDisplayId_, {});
    AddLoadedWidget(WidgetKind::Calendar, WidgetSpan{2, 1}, 0, 1, desktopDisplayId_, {});
    AddLoadedWidget(WidgetKind::Weather, WidgetSpan{2, 1}, 0, 2, desktopDisplayId_, {});
    AddUniqueDisplay(seededDisplays_, desktopDisplayId_);
    RefitToGrid(false);
}

bool DesktopWidgets::SeedActiveDisplays()
{
    std::vector<WidgetRecord> records;
    records.reserve(widgets_.size());
    for (const auto& w : widgets_)
        records.push_back({w->kind, w->savedSpan, w->savedCol, w->savedRow, w->display, CopyWidgetContent(w->content)});
    const size_t before = records.size();
    if (!SeedMissingWidgetDisplays(records, seededDisplays_, displays_, desktopDisplayId_, allDisplays_))
        return false;
    for (size_t i = before; i < records.size(); ++i)
        AddLoadedWidget(records[i].kind, records[i].span, records[i].col, records[i].row, records[i].display, records[i].content);
    return true;
}

void DesktopWidgets::Load()
{
    EnsureDisplays();
    widgets_.clear();
    seededDisplays_.clear();
    std::wstring text = ReadTextFile(LayoutPath());
    bool read = false;
    if (!text.empty()) {
        read = LoadFromJson(text);
        if (!read)
            Log(L"widgets: %s is not valid, starting afresh", LayoutPath().c_str());
    }
    if (!read)
        LoadDefaults();
    if (SeedActiveDisplays()) {
        RefitToGrid(false);
        Save();
    }
}

void DesktopWidgets::Save() const
{
    WidgetLayoutData data;
    data.widgets.reserve(widgets_.size());
    for (const auto& w : widgets_)
        data.widgets.push_back({w->kind, w->savedSpan, w->savedCol, w->savedRow, w->display, w->content});
    data.seededDisplays = seededDisplays_;
    if (!WriteTextFile(LayoutPath(), SerializeWidgetLayoutJson(data)))
        Log(L"widgets: could not save the layout");
}

void DesktopWidgets::SaveSoon() { SetTimer(host_, kSaveTimer, kSaveMs, nullptr); }

} // namespace vitro
