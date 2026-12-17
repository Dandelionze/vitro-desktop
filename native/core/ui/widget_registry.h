// Every desktop widget kind described in one table: its saved name, the sizes it comes in, the
// feeds it reads (what refreshes it, which data sources run for it), what it saves, a few
// behaviour flags, the function that paints its face, what a click or its menu asks for, and its own
// settings (kept per widget, set from its menu).
// desktop_widgets, its storage and input ask this table instead of switching on the kind, so a
// new kind is a face plus one row in widget_registry.cpp (docs/WIDGETS.md).
#pragma once

#include "shell/shell_launch.h"
#include "ui/widget_faces.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vitro {

struct WidgetFaceArgs;

// What a widget reads, and so what keeps it fresh: the host repaints a kind when one of its feeds
// changes, and runs a data source only while a widget reading it shows.
enum class WidgetFeed : uint32_t {
    None = 0,
    Minute = 1u << 1,    // repainted when the minute turns
    ZoneTime = 1u << 2,  // the widgets' own time zone (the chosen location's); a custom city without one needs the forecast's offset
    Weather = 1u << 3,   // the forecast
    System = 1u << 5,    // CPU, memory, and disk, sampled every two seconds
    Bluetooth = 1u << 6, // the connected devices' batteries
    Network = 1u << 7,   // the link's rates, sampled every second
    Drives = 1u << 11,     // the drives' free space, read every five seconds
    RecycleBin = 1u << 12, // the Recycle Bin's size, read every five seconds
    Usage = 1u << 13,      // the AI Account Book's quotas
};

constexpr WidgetFeed operator|(WidgetFeed a, WidgetFeed b) { return WidgetFeed(uint32_t(a) | uint32_t(b)); }
constexpr bool Any(WidgetFeed set, WidgetFeed f) { return (uint32_t(set) & uint32_t(f)) != 0; }

enum class WidgetFlag : uint32_t {
    None = 0,
    Editable = 1u << 0,     // takes typing after a click (notes, reminders)
    AcceptsFiles = 1u << 1, // files can be dropped on it
};

constexpr WidgetFlag operator|(WidgetFlag a, WidgetFlag b) { return WidgetFlag(uint32_t(a) | uint32_t(b)); }
constexpr bool Any(WidgetFlag set, WidgetFlag f) { return (uint32_t(set) & uint32_t(f)) != 0; }

// What a widget keeps in widgets.json besides its place (a chosen world clock's cities are kept for any kind).
enum class WidgetSaves : uint32_t {
    None = 0,
    Text = 1u << 0,   // content.text: a note
    Items = 1u << 1,  // content.items: reminders
};

constexpr WidgetSaves operator|(WidgetSaves a, WidgetSaves b) { return WidgetSaves(uint32_t(a) | uint32_t(b)); }
constexpr bool Any(WidgetSaves set, WidgetSaves f) { return (uint32_t(set) & uint32_t(f)) != 0; }

// What a widget asks of the host: the host's own capabilities, so a kind names one instead of the
// host knowing the kind.
enum class WidgetIntent : uint8_t {
    None,
    Launch,           // target, as launch
    AccountMenu,
    OpenAccountBook,
    RefreshUsage,
    SwitchAccount,    // target: "claude:<id>" or "codex:<id>" (AccountService)
    ApplySuggestion,  // the switch the account service suggests
    OpenCalendar,     // the bar's calendar
    OpenWeather,      // Windows' weather app, else its web page
    PickCity,         // the world clock under the pointer's city
    ClearCompleted,   // the reminders that are done
    SetOption,        // target: "key=value", one of its own settings (WidgetOption)
    EjectDrive,       // target: the drive's letter
    EmptyRecycleBin,  // with Windows' confirmation unless the widget's "confirm" is off
};

struct WidgetCommand {
    WidgetIntent intent = WidgetIntent::None;
    std::wstring target;
    LaunchTargetKind launch = LaunchTargetKind::Uri;
};

inline WidgetCommand LaunchCommand(std::wstring target, LaunchTargetKind launch = LaunchTargetKind::Uri)
{
    return {WidgetIntent::Launch, std::move(target), launch};
}

// A widget's own entries in its right-click menu (the sizes, "remove" and "add" are the host's).
// An empty label is a separator; an item with children opens them as a submenu.
struct WidgetMenuItem {
    std::wstring label;
    WidgetCommand command;
    bool checked = false, disabled = false;
    std::vector<WidgetMenuItem> children;
};

// One of a WidgetOption's values; label: English, translated where shown.
struct WidgetChoice {
    const wchar_t* value;
    const wchar_t* label;
};

// A setting of one widget (not of all of its kind): kept in widgets.json's "options", shown in its menu
// as a check mark (no choices: "1" or "0") or a submenu of its choices. Its face reads WidgetOptionValue.
struct WidgetOption {
    const wchar_t* key;
    const wchar_t* label; // English, translated where shown
    const wchar_t* fallback;
    std::span<const WidgetChoice> choices;
};

struct WidgetMenuArgs {
    WidgetKind kind;
    WidgetSpan span;
    const WidgetContent& content;
    const WidgetWorld& world;
    const std::vector<WidgetHit>& hits;    // of its last paint
    std::optional<D2D1_POINT_2F> pointer;  // where the menu was asked for (content DIP)
};

using WidgetFaceFn = void (*)(const WidgetFaceArgs&);
using WidgetOpenFn = WidgetCommand (*)(const WidgetContent&, const WidgetWorld&); // a click on no control of it
// A click on one of the face's own controls, by the id it gave the hit (WidgetHit); None: not one of its.
using WidgetHitFn = WidgetCommand (*)(std::wstring_view id, const WidgetContent&, const WidgetWorld&);
using WidgetMenuFn = void (*)(const WidgetMenuArgs&, std::vector<WidgetMenuItem>&);

struct WidgetDescriptor {
    WidgetKind kind;
    const wchar_t* name = nullptr; // in widgets.json and the settings app's requests (from the schema)
    WidgetShapes shapes{};         // the shapes and spans it comes in (from the schema)
    WidgetFeed feeds = WidgetFeed::None;
    WidgetFlag flags = WidgetFlag::None;
    WidgetSaves saves = WidgetSaves::None;
    WidgetFaceFn paint = nullptr;
    WidgetOpenFn open = nullptr;        // none: a click does nothing but ripple
    const wchar_t* openLabel = nullptr; // the menu's entry for what a click opens (English); none: no entry
    WidgetHitFn hit = nullptr;          // its face's controls
    WidgetMenuFn menu = nullptr;
    std::span<const WidgetOption> options;
};

// The spans the "Size" submenu offers for one shape class: its smallest, the old three sizes' where it has
// them, and its largest (any other span is a drag of a corner away).
struct WidgetSpanGroup {
    WidgetShape shape;
    std::vector<WidgetSpan> spans;
};

std::span<const WidgetDescriptor> WidgetKinds();
const WidgetDescriptor& DescribeWidget(WidgetKind kind);
const WidgetDescriptor* FindWidgetKind(std::wstring_view name);

inline bool WidgetReads(WidgetKind kind, WidgetFeed feed) { return Any(DescribeWidget(kind).feeds, feed); }
inline bool WidgetHas(WidgetKind kind, WidgetFlag flag) { return Any(DescribeWidget(kind).flags, flag); }
inline bool WidgetSavesPart(WidgetKind kind, WidgetSaves part) { return Any(DescribeWidget(kind).saves, part); }

WidgetCommand OpenWidget(WidgetKind kind, const WidgetContent& content, const WidgetWorld& world);
WidgetCommand HitWidget(WidgetKind kind, std::wstring_view id, const WidgetContent& content, const WidgetWorld& world);
// Its menu entries: what a click opens, its own commands, then its options.
std::vector<WidgetMenuItem> WidgetMenu(const WidgetMenuArgs& args);
std::vector<WidgetSpanGroup> WidgetMenuSpans(const WidgetShapes& shapes);

// Its own settings: the value set for this widget, else the option's fallback ("" for a key it does not have).
const WidgetOption* FindWidgetOption(WidgetKind kind, std::wstring_view key);
std::wstring_view WidgetOptionValue(WidgetKind kind, const WidgetContent& content, std::wstring_view key);
inline bool WidgetOptionOn(WidgetKind kind, const WidgetContent& content, std::wstring_view key) { return WidgetOptionValue(kind, content, key) == L"1"; }
// "key=value" from a SetOption command; false for a key or value the kind does not have, or no change.
bool SetWidgetOption(WidgetKind kind, WidgetContent& content, std::wstring_view assignment);

} // namespace vitro
