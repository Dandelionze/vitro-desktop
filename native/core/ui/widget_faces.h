// What each desktop widget draws, after macOS's widgets: clear glass with its
// ink and a few of macOS's colours. desktop_widgets owns the windows, the grid,
// the input and the saved layout.
#pragma once

#include "icon_image.h"
#include "shell/bluetooth_batteries.h"
#include "shell/lunar.h"
#include "shell/media_snapshot.h"
#include "shell/network_monitor.h"
#include "shell/storage_status.h"
#include "shell/system_status.h"
#include "shell/weather.h"
#include "accounts/card_view.h"
#include "ui/surface.h"
#include "ui/widget_kinds.g.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vitro {

// WidgetKind, kWidgetKindCount and each kind's name and shapes come from schema/settings.schema.json
// (widget_kinds.g.h); each kind has a row in widget_registry.cpp. Music: the session playing, as the
// now-playing card shows it.
// Glass: the bar's clear glass, its ink adapting to what shows through. Dusk: the same glass
// dimmed by a dark veil, everything on it white (macOS's dimmed desktop widgets). Color: each
// widget's own opaque face, white or (weather) its sky, as macOS's full-colour widgets.
enum class WidgetMaterial { Glass, Dusk, Color };

// A widget's place on the grid: columns × rows of cells (dev_docs/02-widget-grid.md). A cell is a
// square; neighbouring cells stand kWidgetGap apart (DIP).
constexpr float kWidgetCell = 164, kWidgetGap = 16, kWidgetRadius = 22;
struct WidgetSpan {
    int cols = 1, rows = 1;
    bool operator==(const WidgetSpan&) const = default;
};
inline float WidgetWidth(WidgetSpan s) { return float(s.cols) * kWidgetCell + float(s.cols - 1) * kWidgetGap; }
inline float WidgetHeight(WidgetSpan s) { return float(s.rows) * kWidgetCell + float(s.rows - 1) * kWidgetGap; }
// Its shape: compact 1×1, row N×1, column 1×N, block from 2×2. A kind declares the shapes it has (widget_kinds.g.h).
enum class WidgetShape { Compact, Row, Column, Block };
inline WidgetShape ShapeOf(WidgetSpan s)
{
    if (s.cols == 1)
        return s.rows == 1 ? WidgetShape::Compact : WidgetShape::Column;
    return s.rows == 1 ? WidgetShape::Row : WidgetShape::Block;
}
bool WidgetSupports(WidgetKind kind, WidgetSpan span);

// The three sizes (1×1, 2×1, 2×2) the faces, their geometry and the kinds' menus still go by, until each
// kind's face lays itself out by its span (dev_docs/02-widget-grid.md §9, step 3).
enum class WidgetSize { Small, Medium, Large };
inline WidgetSpan SpanOf(WidgetSize s) { return {s == WidgetSize::Small ? 1 : 2, s == WidgetSize::Large ? 2 : 1}; }
inline WidgetSize LegacySize(WidgetSpan s) { return s.cols >= 2 && s.rows >= 2 ? WidgetSize::Large : s.cols >= 2 ? WidgetSize::Medium : WidgetSize::Small; }
inline float WidgetWidth(WidgetSize s) { return WidgetWidth(SpanOf(s)); }
inline float WidgetHeight(WidgetSize s) { return WidgetHeight(SpanOf(s)); }

struct WidgetGridSlot {
    WidgetSpan span; // the span chosen (and saved)
    int savedCol = 0;
    int savedRow = 0;
    int col = 0;
    int row = 0;
    bool overflowHidden = false;
    WidgetKind kind = WidgetKind::Calendar; // its kind's spans are those it may shrink to
    WidgetSpan shown;                    // out: the span it shows at, `span` unless the grid is too small
};

// The spans a widget may take, in order: its own, then the smaller ones its kind has (no wider, no
// taller), the largest first (dev_docs/02-widget-grid.md §4.2).
inline std::vector<WidgetSpan> WidgetShrinkSpans(WidgetKind kind, WidgetSpan span)
{
    std::vector<WidgetSpan> smaller;
    for (int r = 1; r <= span.rows; ++r)
        for (int c = 1; c <= span.cols; ++c)
            if (WidgetSpan s{c, r}; s != span && WidgetSupports(kind, s))
                smaller.push_back(s);
    std::ranges::stable_sort(
        smaller, [](WidgetSpan a, WidgetSpan b) { return a.cols * a.rows != b.cols * b.rows ? a.cols * a.rows > b.cols * b.rows : a.cols > b.cols; });
    smaller.insert(smaller.begin(), span);
    return smaller;
}

// The spans the resize grip snaps to (dev_docs/02-widget-grid.md §7): every span the kind has, the
// one whose corner stands nearest a `width` × `height` DIP outline first (ties: the smaller).
inline std::vector<WidgetSpan> WidgetSpansNearest(WidgetKind kind, float width, float height)
{
    std::vector<WidgetSpan> spans;
    for (int r = 1; r <= kWidgetMaxRows; ++r)
        for (int c = 1; c <= kWidgetMaxCols; ++c)
            if (WidgetSupports(kind, WidgetSpan{c, r}))
                spans.push_back({c, r});
    auto apart = [&](WidgetSpan s) {
        const float dx = WidgetWidth(s) - width, dy = WidgetHeight(s) - height;
        return dx * dx + dy * dy;
    };
    std::ranges::stable_sort(spans, [&](WidgetSpan a, WidgetSpan b) { return apart(a) < apart(b); });
    return spans;
}

// Two-pass grid refit onto `cols x rows`: pass 1 locks every widget whose saved (savedCol, savedRow)
// still fits at its own span, so overflowing widgets never evict valid placements; pass 2 gives each of
// the others the nearest free cell at its own span, else at the largest smaller span its kind has that
// finds one, else marks it overflowHidden. savedCol/savedRow and span stay as they were: a grid large
// enough again restores both.
inline void RefitWidgetGrid(std::vector<WidgetGridSlot>& items, int cols, int rows)
{
    cols = (std::max)(1, cols);
    rows = (std::max)(1, rows);
    std::vector<size_t> placed;
    placed.reserve(items.size());
    std::vector<size_t> displaced;
    auto fits = [&](const WidgetGridSlot& item, int c, int r) {
        const int spanC = item.shown.cols;
        const int spanR = item.shown.rows;
        if (c < 0 || r < 0 || c + spanC > cols || r + spanR > rows)
            return false;
        for (size_t j : placed) {
            const WidgetGridSlot& o = items[j];
            if (c < o.col + o.shown.cols && o.col < c + spanC && r < o.row + o.shown.rows && o.row < r + spanR)
                return false;
        }
        return true;
    };
    // The free cell nearest its saved one at its shown span; false when there is none.
    auto nearest = [&](WidgetGridSlot& item) {
        double bestDist = 1e18;
        bool found = false;
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                if (!fits(item, c, r))
                    continue;
                const double dc = double(c - item.savedCol);
                const double dr = double(r - item.savedRow);
                if (const double d = dc * dc + dr * dr; !found || d < bestDist) {
                    bestDist = d;
                    item.col = c;
                    item.row = r;
                    found = true;
                }
            }
        }
        return found;
    };
    for (size_t i = 0; i < items.size(); ++i) {
        WidgetGridSlot& item = items[i];
        item.shown = item.span;
        if (fits(item, item.savedCol, item.savedRow)) {
            item.col = item.savedCol;
            item.row = item.savedRow;
            item.overflowHidden = false;
            placed.push_back(i);
        } else {
            displaced.push_back(i);
        }
    }
    for (size_t i : displaced) {
        WidgetGridSlot& item = items[i];
        item.overflowHidden = true;
        for (WidgetSpan span : WidgetShrinkSpans(item.kind, item.span)) {
            item.shown = span;
            if (nearest(item)) {
                item.overflowHidden = false;
                placed.push_back(i);
                break;
            }
        }
        if (item.overflowHidden)
            item.shown = item.span;
    }
}

// The cities a world clock can show, each with its Windows time zone.
struct WorldCity {
    const wchar_t* name;
    const wchar_t* zone;
};
const std::vector<WorldCity>& WorldCities();
inline std::wstring CanonicalCity(const std::wstring& name)
{
    static constexpr std::pair<const wchar_t*, const wchar_t*> kLegacy[] = {
        {L"北京", L"Beijing"},       {L"上海", L"Shanghai"},
        {L"香港", L"Hong Kong"},     {L"台北", L"Taipei"},
        {L"东京", L"Tokyo"},         {L"首尔", L"Seoul"},
        {L"新加坡", L"Singapore"},   {L"曼谷", L"Bangkok"},
        {L"新德里", L"New Delhi"},   {L"迪拜", L"Dubai"},
        {L"莫斯科", L"Moscow"},      {L"伊斯坦布尔", L"Istanbul"},
        {L"开罗", L"Cairo"},         {L"约翰内斯堡", L"Johannesburg"},
        {L"柏林", L"Berlin"},        {L"巴黎", L"Paris"},
        {L"伦敦", L"London"},        {L"圣保罗", L"São Paulo"},
        {L"纽约", L"New York"},      {L"多伦多", L"Toronto"},
        {L"芝加哥", L"Chicago"},     {L"丹佛", L"Denver"},
        {L"洛杉矶", L"Los Angeles"}, {L"温哥华", L"Vancouver"},
        {L"安克雷奇", L"Anchorage"}, {L"檀香山", L"Honolulu"},
        {L"悉尼", L"Sydney"},        {L"墨尔本", L"Melbourne"},
        {L"奥克兰", L"Auckland"},
    };
    for (const auto& [legacy, canonical] : kLegacy)
        if (name == legacy)
            return canonical;
    return name;
}
// The world clocks of a widget (the medium Clock shows four, the medium Digital three): its own
// choice where it made one, else the defaults.
bool HasWorldClocks(WidgetKind kind, WidgetSpan span); // every shape but the compact 1×1
std::vector<std::wstring> WidgetCities(WidgetKind kind, const std::vector<std::wstring>& chosen);

struct Reminder {
    std::wstring text;
    bool done = false;
};

// A widget's own content and its editing state.
inline constexpr size_t kNoSelection = size_t(-1);

struct WidgetContent {
    std::wstring text;           // notes
    std::vector<Reminder> items; // reminders
    std::vector<std::wstring> cities; // the digital clock's cities (WorldCities' names; empty: the defaults)
    std::map<std::wstring, std::wstring, std::less<>> options; // its own settings, by key (saved; widget_registry.h's WidgetOption)
    bool editing = false;
    int item = -1;     // reminders: the item being edited
    size_t caret = 0;  // in the text being edited
    size_t anchor = kNoSelection; // notes: the selection's other end (kNoSelection: none)
    // Notes: where the pointer pressed or dragged (content DIP), turned into the caret by the next paint
    // (its layout); `placeExtends` keeps the anchor (a drag, Shift+click).
    std::optional<D2D1_POINT_2F> place;
    bool placeExtends = false;
    bool caretOn = true; // blinking
    float scroll = 0;   // reminders: viewport offset, not saved
    bool dropHover = false; // files dragged from elsewhere hover over it (WidgetFlag::AcceptsFiles)
};

// What every widget may show.
struct WidgetWorld {
    SYSTEMTIME now{};
    std::wstring city; // the local time zone's first city
    const ChineseCalendar* lunar = nullptr;
    SystemStatus status;
    float cpu = 0, memory = 0, disk = 0; // in use, 0..1
    double memoryGb = 0, memoryTotalGb = 0, diskFreeGb = 0;
    accounts::CardView accounts; // the AI Account Book card's (AccountService::View)
    Weather weather; // the forecast (weather.ok false: none yet)
    std::vector<BluetoothBattery> bluetooth; // the connected devices' batteries
    std::vector<DriveSpace> drives;          // the disks widget's (system first)
    RecycleBinSize bin;                      // the Recycle Bin widget's
    bool storageRead = false;                // false until the first reading of either
    bool bluetoothRead = false;              // false until the first reading
    const NetworkMonitor* network = nullptr; // the link's rates and their minute of history
    const MediaSnapshot* media = nullptr;    // the music widget's session (null: not read yet)
    IconImage mediaArt;                      // its art, corners rounded
    uint64_t mediaArtVersion = 0;
    std::optional<D2D1_COLOR_F> mediaTint;   // the art's colour (the card's bars)
    std::array<float, 5> mediaBars{};        // the painted music widget's bars (0..1), MusicBars'
};

// What the settings app gives a preview of a widget that Core has not got (dev_docs/06-core-previews.md):
// a digital clock's cities, and examples of the readings Core takes only for a widget on the desktop.
// Unset: Core's own.
struct WidgetFaceExample {
    std::vector<std::wstring> cities; // WorldCities' names
    std::optional<std::vector<BluetoothBattery>> bluetooth;
    std::optional<std::vector<DriveSpace>> drives;
    std::optional<RecycleBinSize> bin;
};

// Places in a widget that respond to the pointer (content DIP): "toggle:<i>"
// and "item:<i>" (a reminder's circle and text), "add" (a new reminder),
// "text" (the note). "caret" is where the caret is (the input method's window).
struct WidgetHit {
    D2D1_RECT_F rect;
    std::wstring id;
};

constexpr float kReminderTop = 42, kReminderRow = 27, kReminderBottom = 14;
float ReminderScrollMax(const WidgetContent& content, WidgetSize size);

bool ResolveWidgetTimeZone(const std::wstring& zoneKey, SYSTEMTIME& out);
SYSTEMTIME ApplyUtcOffsetSeconds(const SYSTEMTIME& utc, int offsetSeconds);

// Paints the content over the widget's glass (the face and the ink of `material` included).
// A weather symbol (WMO `code`) of `size` DIP centred on (cx, cy), in the one colour `ink` (the menu bar's).
void PaintWeatherSymbol(Canvas& c, int code, bool day, float cx, float cy, float size, D2D1_COLOR_F ink);
// The same in macOS's colours (a yellow sun, white or grey clouds, blue rain) over glass whose ink is
// dark or light; event: 1 a sunrise, 2 a sunset.
void PaintWeatherIcon(Canvas& c, int code, bool day, float cx, float cy, float size, int event, bool darkInk);
// A temperature's colour on a day's span: blue when cold, through green and yellow, to red.
D2D1_COLOR_F WeatherTempColor(float celsius);
void PaintWidget(Canvas& c, WidgetKind kind, WidgetSize size, WidgetMaterial material, WidgetContent& content, const WidgetWorld& world,
                 std::vector<WidgetHit>& hits);

} // namespace vitro
