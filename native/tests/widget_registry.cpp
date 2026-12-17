#include "ui/desktop_widgets.h"
#include "ui/widget_registry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>

using namespace vitro;

namespace {

TEST(WidgetRegistryTest, EveryKindHasOneCompleteRow)
{
    const auto kinds = WidgetKinds();
    ASSERT_EQ(kinds.size(), kWidgetKindCount);
    std::set<std::wstring> names;
    for (size_t i = 0; i < kinds.size(); ++i) {
        const WidgetDescriptor& d = kinds[i];
        EXPECT_EQ(size_t(d.kind), i);
        EXPECT_NE(d.paint, nullptr);
        EXPECT_TRUE(d.shapes.compact || d.shapes.rowMin || d.shapes.columnMin || d.shapes.blockMinCols) << "a kind with no shape can never be placed";
        EXPECT_TRUE(names.insert(d.name).second) << "duplicate name";
    }
}

TEST(WidgetRegistryTest, NamesRoundTrip)
{
    for (const WidgetDescriptor& d : WidgetKinds()) {
        const WidgetDescriptor* found = FindWidgetKind(d.name);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->kind, d.kind);
        EXPECT_EQ(&DescribeWidget(d.kind), &d);
    }
    EXPECT_EQ(FindWidgetKind(L"no-such-widget"), nullptr);
}

// The names are what widgets.json and the settings app already use: they must not drift.
TEST(WidgetRegistryTest, SavedNamesAreStable)
{
    EXPECT_STREQ(DescribeWidget(WidgetKind::Digital).name, L"digital");
    EXPECT_STREQ(DescribeWidget(WidgetKind::Reminders).name, L"reminders");
    EXPECT_STREQ(DescribeWidget(WidgetKind::RecycleBin).name, L"recyclebin");
}

TEST(WidgetRegistryTest, UsageOpensItsOwnMenu)
{
    const auto kind = WidgetKind::AiUsage;
    WidgetContent c;
    WidgetWorld world;
    EXPECT_EQ(OpenWidget(kind, c, world).intent, WidgetIntent::AccountMenu);
    EXPECT_TRUE(WidgetReads(kind, WidgetFeed::Usage));
    EXPECT_TRUE(WidgetSupports(kind, {1, 1}));
    EXPECT_TRUE(WidgetSupports(kind, {2, 1}));
    EXPECT_TRUE(WidgetSupports(kind, {2, 2}));
    EXPECT_TRUE(SetWidgetOption(kind, c, L"provider=claude"));
    EXPECT_FALSE(SetWidgetOption(kind, c, L"provider=other"));
    EXPECT_EQ(WidgetOptionValue(kind, c, L"provider"), L"claude");
    world.accounts.checking = true;
    const std::vector<WidgetHit> hits;
    auto menu = WidgetMenu({kind, {2, 2}, c, world, hits, std::nullopt});
    ASSERT_FALSE(menu.empty());
    EXPECT_EQ(menu.front().command.intent, WidgetIntent::OpenAccountBook);
    const auto refresh = std::ranges::find_if(menu, [](const auto& item) { return item.command.intent == WidgetIntent::RefreshUsage; });
    ASSERT_NE(refresh, menu.end());
    EXPECT_TRUE(refresh->disabled);
    ASSERT_EQ(menu.back().children.size(), 2u);
    EXPECT_TRUE(menu.back().children[0].checked);
    EXPECT_EQ(menu.back().children[1].command.target, L"icon=animated");
    EXPECT_TRUE(SetWidgetOption(kind, c, L"icon=animated"));
    EXPECT_EQ(WidgetOptionValue(kind, c, L"provider"), L"claude");
    EXPECT_EQ(WidgetOptionValue(kind, c, L"icon"), L"animated");
    EXPECT_FALSE(SetWidgetOption(kind, c, L"icon=rotate"));
    EXPECT_TRUE(SetWidgetOption(kind, c, L"icon=still"));
}

TEST(WidgetRegistryTest, UsageMenuSwitchesAccounts)
{
    const auto kind = WidgetKind::AiUsage;
    WidgetContent c;
    WidgetWorld world;
    world.accounts.claude.accounts = {{L"a", L"Main", 12, true}, {L"b", L"Spare", 80, false}};
    world.accounts.suggestTo = L"b";
    world.accounts.suggestLabel = L"Spare";
    const std::vector<WidgetHit> hits;
    auto menu = WidgetMenu({kind, {2, 2}, c, world, hits, std::nullopt});
    EXPECT_EQ(menu.front().command.intent, WidgetIntent::ApplySuggestion);
    const auto claude = std::ranges::find_if(menu, [](const WidgetMenuItem& i) { return i.label.starts_with(L"Claude"); });
    ASSERT_NE(claude, menu.end());
    ASSERT_EQ(claude->children.size(), 2u);
    EXPECT_TRUE(claude->children[0].checked);
    EXPECT_TRUE(claude->children[0].disabled);
    EXPECT_EQ(claude->children[1].command.intent, WidgetIntent::SwitchAccount);
    EXPECT_EQ(claude->children[1].command.target, L"claude:b");
    EXPECT_EQ(claude->children[1].label, L"Spare  ·  80%");
}

TEST(WidgetRegistryTest, FeedsDriveSources)
{
    EXPECT_TRUE(WidgetReads(WidgetKind::Digital, WidgetFeed::Minute));
    EXPECT_TRUE(WidgetReads(WidgetKind::Digital, WidgetFeed::ZoneTime));
    EXPECT_FALSE(WidgetReads(WidgetKind::Notes, WidgetFeed::Minute));
    EXPECT_TRUE(WidgetHas(WidgetKind::Notes, WidgetFlag::Editable));
    EXPECT_FALSE(WidgetHas(WidgetKind::System, WidgetFlag::AcceptsFiles));
    EXPECT_TRUE(WidgetHas(WidgetKind::RecycleBin, WidgetFlag::AcceptsFiles));
}

} // namespace

TEST(WidgetRegistryTest, ClicksBecomeCommands)
{
    WidgetContent none;
    WidgetWorld world;
    EXPECT_EQ(OpenWidget(WidgetKind::Digital, none, world).target, L"ms-clock:");
    EXPECT_EQ(OpenWidget(WidgetKind::System, none, world).launch, LaunchTargetKind::Executable);
    EXPECT_EQ(OpenWidget(WidgetKind::Calendar, none, world).intent, WidgetIntent::OpenCalendar);
    EXPECT_EQ(OpenWidget(WidgetKind::Notes, none, world).intent, WidgetIntent::None); // a note's click starts typing instead
}

namespace {

std::vector<WidgetIntent> Intents(const std::vector<WidgetMenuItem>& items)
{
    std::vector<WidgetIntent> out;
    for (const WidgetMenuItem& i : items)
        if (!i.label.empty())
            out.push_back(i.command.intent);
    return out;
}

} // namespace

TEST(WidgetRegistryTest, KindsAddTheirOwnMenuEntries)
{
    WidgetContent c;
    WidgetWorld world;
    const std::vector<WidgetHit> noHits;
    // What a click opens comes first, then its own commands, then its settings (a choice: a submenu, no command of its own).
    EXPECT_EQ(Intents(WidgetMenu({WidgetKind::System, WidgetSpan{1, 1}, c, world, noHits, std::nullopt})), (std::vector{WidgetIntent::Launch}));
    // The wide digital clock has world clocks to choose; the small one has none.
    EXPECT_EQ(Intents(WidgetMenu({WidgetKind::Digital, WidgetSpan{2, 1}, c, world, noHits, std::nullopt})),
              (std::vector{WidgetIntent::Launch, WidgetIntent::PickCity, WidgetIntent::SetOption}));
    EXPECT_EQ(Intents(WidgetMenu({WidgetKind::Digital, WidgetSpan{1, 1}, c, world, noHits, std::nullopt})),
              (std::vector{WidgetIntent::Launch, WidgetIntent::SetOption}));
    // Notes have nothing of their own (the host adds the sizes, "remove" and "add").
    EXPECT_TRUE(WidgetMenu({WidgetKind::Notes, WidgetSpan{1, 1}, c, world, noHits, std::nullopt}).empty());

    // Nothing done yet: "clear completed" is there but disabled.
    c.items = {{L"a", false}};
    auto reminders = WidgetMenu({WidgetKind::Reminders, WidgetSpan{1, 1}, c, world, noHits, std::nullopt});
    ASSERT_FALSE(reminders.empty());
    EXPECT_TRUE(reminders[0].disabled);
    c.items[0].done = true;
    EXPECT_FALSE(WidgetMenu({WidgetKind::Reminders, WidgetSpan{1, 1}, c, world, noHits, std::nullopt})[0].disabled);
}

// Each kind saves the parts it declares, and only those.
TEST(WidgetRegistryTest, SavedPartsRoundTrip)
{
    WidgetContent everything;
    everything.text = L"t";
    everything.items = {{L"r", true}};
    WidgetLayoutData data;
    data.widgets = {
        {WidgetKind::Notes, SpanOf(WidgetSize::Small), 0, 0, L"d", CopyWidgetContent(everything)},
        {WidgetKind::Reminders, SpanOf(WidgetSize::Small), 1, 0, L"d", CopyWidgetContent(everything)},
    };
    WidgetLayoutData back;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(data), L"d", back));
    ASSERT_EQ(back.widgets.size(), 2u);
    const WidgetContent &notes = back.widgets[0].content, &reminders = back.widgets[1].content;
    EXPECT_EQ(notes.text, L"t");
    EXPECT_TRUE(notes.items.empty());
    ASSERT_EQ(reminders.items.size(), 1u);
    EXPECT_TRUE(reminders.items[0].done);
    EXPECT_TRUE(reminders.text.empty());
}

// A widget's own settings: the fallback until set, only declared keys and values, and kept in widgets.json.
TEST(WidgetRegistryTest, OptionsAreKeptPerWidget)
{
    WidgetContent c;
    EXPECT_TRUE(WidgetOptionOn(WidgetKind::Digital, c, L"hour24"));
    EXPECT_EQ(WidgetOptionValue(WidgetKind::Digital, c, L"nope"), L"");
    EXPECT_EQ(WidgetOptionValue(WidgetKind::System, c, L"hour24"), L"");

    EXPECT_TRUE(SetWidgetOption(WidgetKind::Digital, c, L"hour24=0"));
    EXPECT_FALSE(WidgetOptionOn(WidgetKind::Digital, c, L"hour24"));
    EXPECT_FALSE(SetWidgetOption(WidgetKind::Digital, c, L"hour24=0")); // no change
    EXPECT_FALSE(SetWidgetOption(WidgetKind::Digital, c, L"hour24=maybe"));
    EXPECT_FALSE(SetWidgetOption(WidgetKind::Digital, c, L"unit=f"));     // the weather's, not the clock's
    EXPECT_FALSE(SetWidgetOption(WidgetKind::Digital, c, L"hour24"));
    EXPECT_TRUE(SetWidgetOption(WidgetKind::Digital, c, L"hour24=1"));
    EXPECT_TRUE(c.options.empty()); // back at the fallback: nothing to write

    // A value not (or no longer) allowed reads as the fallback.
    c.options[L"hour24"] = L"yes";
    EXPECT_TRUE(WidgetOptionOn(WidgetKind::Digital, c, L"hour24"));

    WidgetContent weather;
    ASSERT_TRUE(SetWidgetOption(WidgetKind::Weather, weather, L"unit=f"));
    WidgetLayoutData data;
    data.widgets = {{WidgetKind::Weather, SpanOf(WidgetSize::Small), 0, 0, L"d", CopyWidgetContent(weather)}};
    WidgetLayoutData back;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(data), L"d", back));
    ASSERT_EQ(back.widgets.size(), 1u);
    EXPECT_EQ(WidgetOptionValue(WidgetKind::Weather, back.widgets[0].content, L"unit"), L"f");
}

TEST(WidgetRegistryTest, OptionsShowInTheMenu)
{
    WidgetContent c;
    WidgetWorld world;
    const std::vector<WidgetHit> noHits;
    // A switch: checked while on, its command turns it off.
    const auto clock = WidgetMenu({WidgetKind::Digital, WidgetSpan{1, 1}, c, world, noHits, std::nullopt});
    const auto hour24 = std::ranges::find_if(clock, [](const WidgetMenuItem& i) { return i.command.intent == WidgetIntent::SetOption; });
    ASSERT_NE(hour24, clock.end());
    EXPECT_TRUE(hour24->checked);
    EXPECT_EQ(hour24->command.target, L"hour24=0");

    // A choice: a submenu of its values, the one set checked.
    ASSERT_TRUE(SetWidgetOption(WidgetKind::Weather, c, L"unit=f"));
    const auto weather = WidgetMenu({WidgetKind::Weather, WidgetSpan{1, 1}, c, world, noHits, std::nullopt});
    const auto unit = std::ranges::find_if(weather, [](const WidgetMenuItem& i) { return !i.children.empty(); });
    ASSERT_NE(unit, weather.end());
    ASSERT_EQ(unit->children.size(), 2u);
    EXPECT_FALSE(unit->children[0].checked);
    EXPECT_TRUE(unit->children[1].checked);
    EXPECT_EQ(unit->children[0].command.intent, WidgetIntent::SetOption);
    EXPECT_EQ(unit->children[0].command.target, L"unit=c");
}

// The "Size" submenu: per shape class, its smallest, the old sizes' and its largest span, once each.
TEST(WidgetRegistryTest, SizeMenuGroupsSpansByShape)
{
    const auto digital = WidgetMenuSpans(DescribeWidget(WidgetKind::Digital).shapes);
    ASSERT_EQ(digital.size(), 2u);
    EXPECT_EQ(digital[0].shape, WidgetShape::Compact);
    EXPECT_EQ(digital[0].spans, (std::vector<WidgetSpan>{{1, 1}}));
    EXPECT_EQ(digital[1].spans, (std::vector<WidgetSpan>{{2, 1}}));

    const auto calendar = WidgetMenuSpans(DescribeWidget(WidgetKind::Calendar).shapes);
    ASSERT_EQ(calendar.size(), 3u);
    EXPECT_EQ(calendar[1].shape, WidgetShape::Row);
    EXPECT_EQ(calendar[1].spans, (std::vector<WidgetSpan>{{2, 1}}));
    EXPECT_EQ(calendar[2].spans, (std::vector<WidgetSpan>{{2, 2}}));

    // Wider ranges: no compact, rows 2-4 wide, columns 2-3 high, blocks 2x2 to 4x3.
    const WidgetShapes wide{false, 2, 4, 2, 3, 2, 2, 4, 3};
    const auto groups = WidgetMenuSpans(wide);
    ASSERT_EQ(groups.size(), 3u);
    EXPECT_EQ(groups[0].spans, (std::vector<WidgetSpan>{{2, 1}, {4, 1}}));
    EXPECT_EQ(groups[1].shape, WidgetShape::Column);
    EXPECT_EQ(groups[1].spans, (std::vector<WidgetSpan>{{1, 2}, {1, 3}}));
    EXPECT_EQ(groups[2].spans, (std::vector<WidgetSpan>{{2, 2}, {4, 3}}));
}

// The disks: a row opens its drive, a removable one's button ejects it; the menu ejects each removable drive shown.
TEST(WidgetRegistryTest, DisksOpenAndEjectDrives)
{
    WidgetContent c;
    WidgetWorld world;
    const WidgetCommand open = HitWidget(WidgetKind::Disks, L"drive:D", c, world);
    EXPECT_EQ(open.intent, WidgetIntent::Launch);
    EXPECT_EQ(open.target, L"D:\\");
    EXPECT_EQ(open.launch, LaunchTargetKind::Folder);
    const WidgetCommand eject = HitWidget(WidgetKind::Disks, L"eject:E", c, world);
    EXPECT_EQ(eject.intent, WidgetIntent::EjectDrive);
    EXPECT_EQ(eject.target, L"E");
    EXPECT_EQ(HitWidget(WidgetKind::Disks, L"drive:", c, world).intent, WidgetIntent::None);
    EXPECT_EQ(HitWidget(WidgetKind::System, L"drive:D", c, world).intent, WidgetIntent::None);

    world.drives = {{L'C', L"Windows", 100, 50, true, false}, {L'E', L"Kingston", 64, 32, false, true}};
    const std::vector<WidgetHit> noHits;
    auto ejects = [&] {
        size_t n = 0;
        for (const WidgetMenuItem& i : WidgetMenu({WidgetKind::Disks, WidgetSpan{2, 1}, c, world, noHits, std::nullopt}))
            n += i.command.intent == WidgetIntent::EjectDrive && i.command.target == L"E";
        return n;
    };
    EXPECT_EQ(ejects(), 1u);
    ASSERT_TRUE(SetWidgetOption(WidgetKind::Disks, c, L"removable=0"));
    EXPECT_EQ(ejects(), 0u); // removable drives hidden: nothing to eject from here
}

TEST(WidgetRegistryTest, RecycleBinEmptiesOnlyWhenFull)
{
    WidgetContent c;
    WidgetWorld world;
    const std::vector<WidgetHit> noHits;
    EXPECT_EQ(HitWidget(WidgetKind::RecycleBin, L"empty", c, world).intent, WidgetIntent::None);
    auto empty = [&] {
        const auto menu = WidgetMenu({WidgetKind::RecycleBin, WidgetSpan{1, 1}, c, world, noHits, std::nullopt});
        return *std::ranges::find_if(menu, [](const WidgetMenuItem& i) { return i.command.intent == WidgetIntent::EmptyRecycleBin; });
    };
    EXPECT_TRUE(empty().disabled);
    world.bin = {340u << 20, 12};
    EXPECT_EQ(HitWidget(WidgetKind::RecycleBin, L"empty", c, world).intent, WidgetIntent::EmptyRecycleBin);
    EXPECT_FALSE(empty().disabled);
    EXPECT_TRUE(WidgetOptionOn(WidgetKind::RecycleBin, c, L"confirm"));
    EXPECT_TRUE(WidgetHas(WidgetKind::RecycleBin, WidgetFlag::AcceptsFiles));
}

TEST(StorageStatusTest, SystemDriveFirstThenFixedThenRemovable)
{
    std::vector<DriveSpace> drives = {
        {L'F', L"", 1, 1, false, true}, {L'D', L"", 1, 1, false, false}, {L'C', L"", 1, 1, true, false}, {L'E', L"", 1, 1, false, true}};
    SortDrives(drives);
    std::wstring order;
    for (const DriveSpace& d : drives)
        order += d.letter;
    EXPECT_EQ(order, L"CDEF");
    EXPECT_EQ(DriveName({L'E', L"Kingston"}), L"Kingston (E:)");
    EXPECT_EQ(DriveName({L'D', L""}), L"D:");
}
