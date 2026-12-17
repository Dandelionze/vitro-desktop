// Internal types, constants, and helpers shared across desktop widget modules.
#pragma once

#include "ui/desktop_widgets.h"
#include "ui/widget_registry.h"
#include "ui/widgets_file.g.h"

#include <oleidl.h>

#include <cwchar>
#include <string>
#include <vector>

namespace vitro {

struct DesktopWidgets::Widget {
    WidgetKind kind = WidgetKind::Calendar;
    WidgetSpan span;      // what it shows at: savedSpan, or a smaller one its kind has on a grid too small for it
    WidgetSpan savedSpan; // what was chosen, and saved: shown again where there is room
    int col = 0, row = 0, downCol = 0;
    int savedCol = 0, savedRow = 0;
    bool overflowHidden = false;
    std::wstring display;
    bool displayActive = true;
    std::unique_ptr<Surface> surface;
    bool down = false, dragging = false;
    bool hover = false;    // the mouse is over it: the resize grip shows
    bool tracking = false; // TrackMouseEvent asked for its WM_MOUSELEAVE
    bool resizing = false; // dragged by the grip
    bool selecting = false; // pressed in the note being typed: a drag selects its text
    bool growLeft = false; // the selected grip is at the bottom left
    WidgetSpan downSpan;
    POINT downAt{};
    RECT downRect{}, glideFrom{}, glideTo{};
    double glideMs = 0;
    WidgetContent content;
    std::vector<WidgetHit> hits; // of the last paint
    winrt::com_ptr<IDropTarget> dropTarget;
    struct ShadowCache {
        winrt::com_ptr<ID2D1Device> device;
        winrt::com_ptr<ID2D1CommandList> shadow;
        float w = 0, h = 0, scale = 0;
    } shadow;
};

namespace widget_detail {

inline constexpr float kMargin = 24;
inline constexpr float kGrip = 30; // DIP: the corner that resizes a widget when dragged
inline constexpr double kGlideMs = 240;
inline constexpr UINT_PTR kTickTimer = 1, kGlideTimer = 3, kSafetyTimer = 4, kCaretTimer = 5, kSaveTimer = 6, kRestackFollowupTimer = 7, kUsageIconTimer = 8;
inline constexpr UINT kCaretMs = 530, kSaveMs = 800;
inline constexpr UINT kSafetyNormalMs = 3000, kSafetyShowDesktopMs = 250, kFollowupFirstMs = 40, kFollowupSecondMs = 140;
inline constexpr size_t kMaxNoteText = 8192, kMaxReminderText = 512, kMaxWidgetOptions = 16;
inline constexpr size_t kMaxDroppedFiles = 200; // read from one drop
inline constexpr const wchar_t* kHostClass = L"VitroWidgetsHost";
inline constexpr UINT WM_WIDGET_REMOVE = WM_APP + 1;    // lParam Widget*: removed once its own message is done
inline constexpr UINT WM_WIDGET_RESTACK = WM_APP + 2;   // a burst of window events, one restack
inline constexpr UINT WM_WIDGET_WEATHER = WM_APP + 4;   // a new forecast (WeatherSource::Latest)
inline constexpr UINT WM_WIDGET_BLUETOOTH = WM_APP + 5; // the Bluetooth batteries changed (BluetoothBatteries::Latest)
inline constexpr UINT WM_WIDGET_STORAGE = WM_APP + 9;   // the drives or the Recycle Bin changed (StorageStatus)

const wchar_t* NameOf(WidgetKind kind);
bool ParseKind(const std::wstring& name, WidgetKind& kind);
std::wstring ClampText(std::wstring text, size_t max);
std::wstring LocalCity();

// "2x1", for the log.
inline std::wstring SpanText(WidgetSpan s) { return std::to_wstring(s.cols) + L"x" + std::to_wstring(s.rows); }
// The size names of older widgets.json files (the schema's widgetsFile.legacySizes), as spans; one not known as the first.
inline WidgetSpan ParseSizeName(const std::wstring& s)
{
    const auto [cols, rows] = widgets_file::LegacySpan(s);
    return WidgetSpan{cols, rows};
}
inline bool Editable(WidgetKind k) { return WidgetHas(k, WidgetFlag::Editable); }
// Every span the grid allows, smaller ones first.
template<typename F> void ForEachWidgetSpan(F&& f)
{
    for (int rows = 1; rows <= kWidgetMaxRows; ++rows)
        for (int cols = 1; cols <= kWidgetMaxCols; ++cols)
            f(WidgetSpan{cols, rows});
}
inline bool Resizable(WidgetKind k)
{
    int spans = 0;
    ForEachWidgetSpan([&](WidgetSpan s) { spans += WidgetSupports(k, s) ? 1 : 0; });
    return spans > 1;
}
// `span` if the kind has it; else, as the three sizes were chosen, 2×1, 2×2, 1×1; else its smallest span.
inline WidgetSpan NormalizeWidgetSpan(WidgetKind k, WidgetSpan span)
{
    if (WidgetSupports(k, span))
        return span;
    for (WidgetSpan s : {WidgetSpan{2, 1}, WidgetSpan{2, 2}, WidgetSpan{1, 1}})
        if (WidgetSupports(k, s))
            return s;
    WidgetSpan first{};
    bool found = false;
    ForEachWidgetSpan([&](WidgetSpan s) {
        if (!found && WidgetSupports(k, s)) {
            first = s;
            found = true;
        }
    });
    return first;
}
// The most columns and the most rows the kind spans: the room a resize may need.
inline WidgetSpan LargestWidgetSpan(WidgetKind k)
{
    WidgetSpan most{1, 1};
    ForEachWidgetSpan([&](WidgetSpan s) {
        if (WidgetSupports(k, s))
            most = {std::max(most.cols, s.cols), std::max(most.rows, s.rows)};
    });
    return most;
}
// A new widget's span: 2×1 where it has one, as the three sizes had medium first.
inline WidgetSpan DefaultWidgetSpan(WidgetKind k) { return NormalizeWidgetSpan(k, WidgetSpan{2, 1}); }

} // namespace widget_detail

} // namespace vitro
