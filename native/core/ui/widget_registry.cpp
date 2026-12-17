#include "ui/widget_registry.h"
#include "ui/widget_faces_internal.h"

#include "localization.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <ctime>

namespace vitro {

namespace {

using enum WidgetFeed;
using F = WidgetFlag;
using Saves = WidgetSaves;
using Menu = std::vector<WidgetMenuItem>;

WidgetCommand Intent(WidgetIntent intent) { return {intent, {}, LaunchTargetKind::Uri}; }

// ---- each kind's behaviour: what a click opens, its own menu entries, its content per size ----

WidgetCommand OpenClock(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"ms-clock:"); }
WidgetCommand OpenCalendar(const WidgetContent&, const WidgetWorld&) { return Intent(WidgetIntent::OpenCalendar); }
WidgetCommand OpenSystem(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"taskmgr.exe", LaunchTargetKind::Executable); }
WidgetCommand OpenBluetooth(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"ms-settings:bluetooth"); } // each device with its battery
WidgetCommand OpenNetwork(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"ms-settings:network-status"); } // the adapters and their usage
WidgetCommand OpenWeather(const WidgetContent&, const WidgetWorld&) { return Intent(WidgetIntent::OpenWeather); }
WidgetCommand OpenThisPc(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"shell:MyComputerFolder", LaunchTargetKind::Folder); }
WidgetCommand OpenRecycleBin(const WidgetContent&, const WidgetWorld&) { return LaunchCommand(L"shell:RecycleBinFolder", LaunchTargetKind::Folder); }

// The disks' rows open their drive; a removable one's button ejects it.
WidgetCommand DisksHit(std::wstring_view id, const WidgetContent&, const WidgetWorld&)
{
    if (id.size() == 7 && id.starts_with(L"drive:"))
        return LaunchCommand(std::wstring(1, id[6]) + L":\\", LaunchTargetKind::Folder);
    if (id.size() == 7 && id.starts_with(L"eject:"))
        return {WidgetIntent::EjectDrive, std::wstring(1, id[6]), LaunchTargetKind::Uri};
    return {};
}

WidgetCommand RecycleBinHit(std::wstring_view id, const WidgetContent&, const WidgetWorld& w)
{
    return id == L"empty" && w.bin.items ? Intent(WidgetIntent::EmptyRecycleBin) : WidgetCommand{};
}

void ClockMenu(const WidgetMenuArgs& a, Menu& m)
{
    if (!HasWorldClocks(a.kind, a.span))
        return;
    m.push_back({Tr(L"Choose city…"), Intent(WidgetIntent::PickCity)});
}

void RemindersMenu(const WidgetMenuArgs& a, Menu& m)
{
    const bool anyDone = std::ranges::any_of(a.content.items, [](const Reminder& r) { return r.done; });
    m.push_back({Tr(L"Clear completed"), Intent(WidgetIntent::ClearCompleted), false, !anyDone});
}

// Storage settings, then an "Eject" for each removable drive it shows.
void DisksMenu(const WidgetMenuArgs& a, Menu& m)
{
    m.push_back({Tr(L"Storage settings"), LaunchCommand(L"ms-settings:storagesense")});
    if (!WidgetOptionOn(WidgetKind::Disks, a.content, L"removable"))
        return;
    for (const DriveSpace& d : a.world.drives)
        if (d.removable)
            m.push_back({TrMessage(L"Eject {0}", DriveName(d).c_str()), {WidgetIntent::EjectDrive, std::wstring(1, d.letter), LaunchTargetKind::Uri}});
}

void RecycleBinMenu(const WidgetMenuArgs& a, Menu& m)
{
    m.push_back({Tr(L"Empty Recycle Bin"), Intent(WidgetIntent::EmptyRecycleBin), false, a.world.bin.items == 0});
}

// ---- each kind's own settings (WidgetOption) ----

constexpr WidgetOption kDigitalOptions[] = {{L"hour24", L"24-hour time", L"1"}};
constexpr WidgetChoice kUnits[] = {{L"c", L"Celsius (°C)"}, {L"f", L"Fahrenheit (°F)"}};
constexpr WidgetOption kWeatherOptions[] = {{L"unit", L"Temperature unit", L"c", kUnits}};
constexpr WidgetOption kDisksOptions[] = {{L"removable", L"Show removable drives", L"1"}};
WidgetCommand OpenAccounts(const WidgetContent&, const WidgetWorld&) { return Intent(WidgetIntent::AccountMenu); }

// A switch waiting for confirmation first; then each service's accounts to switch to (dev_docs/06 §3).
void UsageMenu(const WidgetMenuArgs& a, Menu& m)
{
    const auto& v = a.world.accounts;
    if (!v.suggestTo.empty())
        m.push_back({TrMessage(L"Switch Claude to {0}", v.suggestLabel), Intent(WidgetIntent::ApplySuggestion)});
    m.push_back({Tr(L"AI Account Book"), Intent(WidgetIntent::OpenAccountBook)});
    m.push_back({});
    struct Line {
        const accounts::CardService& s;
        const wchar_t *name, *service;
    };
    for (const Line& line : {Line{v.claude, L"Claude", L"claude:"}, Line{v.codex, L"Codex", L"codex:"}, Line{v.antigravity, L"Antigravity", L"antigravity:"}}) {
        const auto& s = line.s;
        WidgetMenuItem item{line.name};
        if (!s.label.empty())
            item.label += L"  ·  " + s.label;
        for (const auto& account : s.accounts) {
            std::wstring text = account.label;
            if (account.fiveHourLeft >= 0)
                text += L"  ·  " + std::to_wstring(account.fiveHourLeft) + L"%";
            item.children.push_back({text, {WidgetIntent::SwitchAccount, line.service + account.id, LaunchTargetKind::Uri}, account.current, account.current});
        }
        if (!item.children.empty())
            m.push_back(std::move(item));
    }
    if (!v.claude.accounts.empty() || !v.codex.accounts.empty() || !v.antigravity.accounts.empty())
        m.push_back({});
    const int64_t now = int64_t(std::time(nullptr)) * 1000;
    m.push_back({Tr(L"Refresh usage"), Intent(WidgetIntent::RefreshUsage), false, v.checking || now < v.refreshAfter});
}
constexpr WidgetChoice kProviders[] = {{L"codex", L"Codex"}, {L"claude", L"Claude"}, {L"antigravity", L"Antigravity"}};
constexpr WidgetChoice kIconModes[] = {{L"still", L"Static"}, {L"animated", L"Animated"}};
constexpr WidgetOption kUsageOptions[] = {{L"provider", L"Platform shown", L"codex", kProviders}, {L"icon", L"Icon motion", L"still", kIconModes}};
constexpr WidgetOption kRecycleBinOptions[] = {{L"confirm", L"Ask before emptying", L"1"}};

// The rows' names and shapes, from schema/settings.schema.json (widget_kinds.g.h): the settings app has the same.
constexpr std::array<WidgetDescriptor, kWidgetKindCount> WithNamesAndShapes(std::array<WidgetDescriptor, kWidgetKindCount> rows)
{
    for (WidgetDescriptor& row : rows) {
        row.name = kWidgetKindNames[size_t(row.kind)];
        row.shapes = kWidgetKindShapes[size_t(row.kind)];
    }
    return rows;
}

// One row per kind, in WidgetKind's order (checked below): what it reads, keeps, draws and does. A new kind:
// its line in the schema, its face, then a row here.
constexpr std::array<WidgetDescriptor, kWidgetKindCount> kKinds = WithNamesAndShapes({{
    {.kind = WidgetKind::Calendar, .feeds = Minute, .paint = PaintCalendarFace, .open = OpenCalendar, .openLabel = L"Open calendar"},
    {.kind = WidgetKind::Digital,
     .feeds = Minute | ZoneTime,
     .paint = PaintDigitalFace,
     .open = OpenClock,
     .openLabel = L"Open Clock",
     .menu = ClockMenu,
     .options = kDigitalOptions},
    {.kind = WidgetKind::System, .feeds = System, .paint = PaintSystemFace, .open = OpenSystem, .openLabel = L"Open Task Manager"},
    {.kind = WidgetKind::Notes, .flags = F::Editable, .saves = Saves::Text, .paint = PaintNotesFace},
    {.kind = WidgetKind::Reminders, .flags = F::Editable, .saves = Saves::Items, .paint = PaintRemindersFace, .menu = RemindersMenu},
    {.kind = WidgetKind::Weather, .feeds = Weather, .paint = PaintWeatherFace, .open = OpenWeather, .openLabel = L"Open Weather", .options = kWeatherOptions},
    {.kind = WidgetKind::Bluetooth, .feeds = Bluetooth, .paint = PaintBluetoothFace, .open = OpenBluetooth, .openLabel = L"Bluetooth settings"},
    {.kind = WidgetKind::Network, .feeds = Network, .paint = PaintNetworkFace, .open = OpenNetwork, .openLabel = L"Network settings"},
    {.kind = WidgetKind::Disks,
     .feeds = Drives,
     .paint = PaintDisksFace,
     .open = OpenThisPc,
     .openLabel = L"Open This PC",
     .hit = DisksHit,
     .menu = DisksMenu,
     .options = kDisksOptions},
    {.kind = WidgetKind::RecycleBin,
     .feeds = RecycleBin,
     .flags = F::AcceptsFiles, // dropped files go to the bin
     .paint = PaintRecycleBinFace,
     .open = OpenRecycleBin,
     .openLabel = L"Open Recycle Bin",
     .hit = RecycleBinHit,
     .menu = RecycleBinMenu,
     .options = kRecycleBinOptions},
    {.kind = WidgetKind::AiUsage, .feeds = Usage | Minute, .paint = PaintUsageFace, .open = OpenAccounts, .menu = UsageMenu, .options = kUsageOptions},
}});

constexpr bool InKindOrder()
{
    for (size_t i = 0; i < kKinds.size(); ++i)
        if (size_t(kKinds[i].kind) != i || !kKinds[i].name || !kKinds[i].paint)
            return false;
    return true;
}
static_assert(InKindOrder(), "kKinds: one complete row per WidgetKind, in its order");

// Each option's fallback is one of its values ("1" or "0" for a switch).
constexpr bool OptionsSound()
{
    for (const WidgetDescriptor& d : kKinds)
        for (const WidgetOption& o : d.options) {
            bool found = o.choices.empty() && (std::wstring_view(o.fallback) == L"1" || std::wstring_view(o.fallback) == L"0");
            for (const WidgetChoice& c : o.choices)
                found = found || std::wstring_view(c.value) == o.fallback;
            if (!found)
                return false;
        }
    return true;
}
static_assert(OptionsSound(), "kKinds: an option's fallback is one of its values");

WidgetCommand SetOptionCommand(const WidgetOption& o, std::wstring_view value)
{
    return {WidgetIntent::SetOption, std::wstring(o.key) + L'=' + std::wstring(value), LaunchTargetKind::Uri};
}

// Its options as menu items: a switch checked when on, a choice a submenu with the value set checked.
void OptionItems(WidgetKind kind, const WidgetContent& content, Menu& m)
{
    for (const WidgetOption& o : DescribeWidget(kind).options) {
        const std::wstring_view value = WidgetOptionValue(kind, content, o.key);
        if (o.choices.empty()) {
            m.push_back({Tr(o.label), SetOptionCommand(o, value == L"1" ? L"0" : L"1"), value == L"1"});
            continue;
        }
        WidgetMenuItem item{Tr(o.label), {}};
        for (const WidgetChoice& c : o.choices)
            item.children.push_back({Tr(c.label), SetOptionCommand(o, c.value), value == c.value});
        m.push_back(std::move(item));
    }
}

void AddSpan(std::vector<WidgetSpan>& spans, WidgetSpan s, const WidgetShapes& shapes)
{
    if (shapes.Allows(s.cols, s.rows) && std::ranges::find(spans, s) == spans.end())
        spans.push_back(s);
}

} // namespace

std::span<const WidgetDescriptor> WidgetKinds() { return kKinds; }

const WidgetDescriptor& DescribeWidget(WidgetKind kind)
{
    const size_t i = size_t(kind);
    return i < kKinds.size() ? kKinds[i] : kKinds[0];
}

const WidgetDescriptor* FindWidgetKind(std::wstring_view name)
{
    const auto it = std::ranges::find_if(kKinds, [&](const WidgetDescriptor& d) { return name == d.name; });
    return it != kKinds.end() ? &*it : nullptr;
}

bool WidgetSupports(WidgetKind kind, WidgetSpan span) { return DescribeWidget(kind).shapes.Allows(span.cols, span.rows); }

WidgetCommand OpenWidget(WidgetKind kind, const WidgetContent& content, const WidgetWorld& world)
{
    const WidgetOpenFn open = DescribeWidget(kind).open;
    return open ? open(content, world) : WidgetCommand{};
}

WidgetCommand HitWidget(WidgetKind kind, std::wstring_view id, const WidgetContent& content, const WidgetWorld& world)
{
    const WidgetHitFn hit = DescribeWidget(kind).hit;
    return hit ? hit(id, content, world) : WidgetCommand{};
}

std::vector<WidgetMenuItem> WidgetMenu(const WidgetMenuArgs& args)
{
    const WidgetDescriptor& d = DescribeWidget(args.kind);
    std::vector<WidgetMenuItem> items;
    if (d.open && d.openLabel)
        items.push_back({Tr(d.openLabel), d.open(args.content, args.world)});
    Menu own;
    if (d.menu)
        d.menu(args, own);
    OptionItems(args.kind, args.content, own);
    if (!items.empty() && !own.empty())
        items.push_back({}); // what it opens, then what it does
    std::ranges::move(own, std::back_inserter(items));
    return items;
}

std::vector<WidgetSpanGroup> WidgetMenuSpans(const WidgetShapes& shapes)
{
    std::vector<WidgetSpanGroup> groups;
    auto group = [&](WidgetShape shape, std::initializer_list<WidgetSpan> candidates) {
        WidgetSpanGroup g{shape, {}};
        for (WidgetSpan s : candidates)
            AddSpan(g.spans, s, shapes);
        if (!g.spans.empty())
            groups.push_back(std::move(g));
    };
    group(WidgetShape::Compact, {{1, 1}});
    group(WidgetShape::Row, {{shapes.rowMin, 1}, {2, 1}, {shapes.rowMax, 1}});
    group(WidgetShape::Column, {{1, shapes.columnMin}, {1, 2}, {1, shapes.columnMax}});
    group(WidgetShape::Block, {{shapes.blockMinCols, shapes.blockMinRows}, {2, 2}, {shapes.blockMaxCols, shapes.blockMaxRows}});
    return groups;
}

const WidgetOption* FindWidgetOption(WidgetKind kind, std::wstring_view key)
{
    for (const WidgetOption& o : DescribeWidget(kind).options)
        if (key == o.key)
            return &o;
    return nullptr;
}

namespace {

bool Allowed(const WidgetOption& o, std::wstring_view value)
{
    if (o.choices.empty())
        return value == L"1" || value == L"0";
    return std::ranges::any_of(o.choices, [&](const WidgetChoice& c) { return value == c.value; });
}

} // namespace

std::wstring_view WidgetOptionValue(WidgetKind kind, const WidgetContent& content, std::wstring_view key)
{
    const WidgetOption* o = FindWidgetOption(kind, key);
    if (!o)
        return {};
    const auto it = content.options.find(key);
    return it != content.options.end() && Allowed(*o, it->second) ? std::wstring_view(it->second) : std::wstring_view(o->fallback);
}

bool SetWidgetOption(WidgetKind kind, WidgetContent& content, std::wstring_view assignment)
{
    const size_t eq = assignment.find(L'=');
    if (eq == std::wstring_view::npos)
        return false;
    const std::wstring_view key = assignment.substr(0, eq), value = assignment.substr(eq + 1);
    const WidgetOption* o = FindWidgetOption(kind, key);
    if (!o || !Allowed(*o, value) || WidgetOptionValue(kind, content, key) == value)
        return false;
    if (value == o->fallback) {
        if (const auto it = content.options.find(key); it != content.options.end())
            content.options.erase(it); // the fallback is not written out
    } else
        content.options.insert_or_assign(std::wstring(key), std::wstring(value));
    return true;
}

} // namespace vitro
