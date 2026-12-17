#include "ui/desktop_widgets.h"
#include "ui/now_playing_card.h"
#include "ui/widget_faces.h"

#include <gtest/gtest.h>

using namespace vitro;

// The card's own numbers come back from the shared layout, so the music widget draws its rows.
TEST(WidgetLayoutTest, NowPlayingLayoutIsTheCard)
{
    const NowPlayingLayout l = NowPlayingLayoutFor(360, 150, 14);
    EXPECT_FLOAT_EQ(l.art, 52);
    EXPECT_FLOAT_EQ(l.artRadius, 12);
    EXPECT_FLOAT_EQ(l.textX, 78);
    EXPECT_FLOAT_EQ(l.barsRight, 340);
    EXPECT_FLOAT_EQ(l.barsY, 40);
    EXPECT_FLOAT_EQ(l.trackY, 82);
    EXPECT_FLOAT_EQ(l.controlsY, 116);
}

// In a medium cell everything stays inside the widgets' padding.
TEST(WidgetLayoutTest, NowPlayingLayoutFitsTheMediumCell)
{
    const float w = WidgetWidth(SpanOf(WidgetSize::Medium)), h = WidgetHeight(SpanOf(WidgetSize::Medium));
    const NowPlayingLayout l = NowPlayingLayoutFor(w, h, 16);
    EXPECT_FLOAT_EQ(l.Art().left, 16);
    EXPECT_FLOAT_EQ(l.Art().top, 16);
    EXPECT_FLOAT_EQ(l.controlsY + l.playR, h - 16);
    EXPECT_GT(l.trackY, l.Art().bottom);
    EXPECT_LT(l.trackY, l.controlsY - l.playR);
    EXPECT_LE(l.Control(1).x + l.playR, w - 16);
}

namespace {

WidgetDisplay MakeWidgetDisplay(const wchar_t* id, LONG left, LONG top, LONG width, LONG height, bool primary = false, int stageSide = 0,
                                std::optional<BarEdge> barEdge = BarEdge::Bottom, float scale = 1.f)
{
    const RECT r{left, top, left + width, top + height};
    return {id, nullptr, r, r, primary, stageSide, barEdge, scale};
}

} // namespace

TEST(WidgetMultiDisplayTest, LegacyJsonWithoutDisplayMapsToDesktopDisplay)
{
    WidgetLayoutData data;
    const std::wstring legacy =
        LR"({"widgets":[{"kind":"digital","size":"small","col":0,"row":0},{"kind":"notes","size":"small","col":1,"row":0,"text":"hello"}]})";
    ASSERT_TRUE(ParseWidgetLayoutJson(legacy, L"disp-main", data));
    ASSERT_EQ(data.widgets.size(), 2u);
    EXPECT_EQ(data.widgets[0].display, L"disp-main");
    EXPECT_EQ(data.widgets[1].display, L"disp-main");
    EXPECT_EQ(data.widgets[1].content.text, L"hello");
    EXPECT_EQ(data.seededDisplays, (std::vector<std::wstring>{L"disp-main"}));
}

// Files from before the grid name a size: small, medium and large read as 1×1, 2×1 and 2×2.
TEST(WidgetGridTest, OldSizeNamesReadAsSpans)
{
    WidgetLayoutData data;
    const std::wstring old = LR"({"widgets":[{"kind":"weather","size":"small","col":0,"row":0},)"
                             LR"({"kind":"weather","size":"medium","col":0,"row":1},{"kind":"weather","size":"large","col":2,"row":0},)"
                             LR"({"kind":"weather","col":4,"row":0}]})";
    ASSERT_TRUE(ParseWidgetLayoutJson(old, L"d", data));
    ASSERT_EQ(data.widgets.size(), 4u);
    EXPECT_EQ(data.widgets[0].span, (WidgetSpan{1, 1}));
    EXPECT_EQ(data.widgets[1].span, (WidgetSpan{2, 1}));
    EXPECT_EQ(data.widgets[2].span, (WidgetSpan{2, 2}));
    EXPECT_EQ(data.widgets[3].span, (WidgetSpan{1, 1})) << "neither cols/rows nor a size: small, as before";
}

// A layout is saved with cols and rows (no size any more), and reads back the same.
TEST(WidgetGridTest, SpansRoundTripAsColsAndRows)
{
    WidgetLayoutData saved;
    saved.widgets = {
        {WidgetKind::Weather, WidgetSpan{2, 2}, 0, 0, L"d", {}},
        {WidgetKind::System, WidgetSpan{1, 1}, 2, 0, L"d", {}},
    };
    saved.seededDisplays = {L"d"};
    const std::wstring text = SerializeWidgetLayoutJson(saved);
    EXPECT_NE(text.find(LR"("cols":2)"), std::wstring::npos);
    EXPECT_NE(text.find(LR"("rows":2)"), std::wstring::npos);
    EXPECT_EQ(text.find(LR"("size")"), std::wstring::npos);
    WidgetLayoutData reloaded;
    ASSERT_TRUE(ParseWidgetLayoutJson(text, L"d", reloaded));
    ASSERT_EQ(reloaded.widgets.size(), 2u);
    EXPECT_EQ(reloaded.widgets[0].span, (WidgetSpan{2, 2}));
    EXPECT_EQ(reloaded.widgets[1].span, (WidgetSpan{1, 1}));
}

// A span the kind does not have, or past the grid's cap, is brought to one it has; a kind no longer
// known (the removed desktop boxes) is left out.
TEST(WidgetGridTest, UnsupportedSpansAreNormalized)
{
    WidgetLayoutData data;
    const std::wstring text = LR"({"widgets":[{"kind":"digital","cols":2,"rows":2,"col":0,"row":0},{"kind":"photos","cols":1,"rows":1,"col":4,"row":0},)"
                              LR"({"kind":"weather","cols":99,"rows":99,"col":0,"row":1},{"kind":"deskfiles","cols":2,"rows":1,"col":2,"row":0}]})";
    ASSERT_TRUE(ParseWidgetLayoutJson(text, L"d", data));
    ASSERT_EQ(data.widgets.size(), 2u) << "deskfiles and photos are no longer kinds";
    EXPECT_EQ(data.widgets[0].span, (WidgetSpan{2, 1})) << "no 2×2 digital clock: the 2×1 it has";
    EXPECT_TRUE(WidgetSupports(WidgetKind::Weather, data.widgets[1].span)) << "past the cap: a span the weather has";
    EXPECT_EQ(ShapeOf(WidgetSpan{1, 1}), WidgetShape::Compact);
    EXPECT_EQ(ShapeOf(WidgetSpan{3, 1}), WidgetShape::Row);
    EXPECT_EQ(ShapeOf(WidgetSpan{1, 3}), WidgetShape::Column);
    EXPECT_EQ(ShapeOf(WidgetSpan{2, 2}), WidgetShape::Block);
}

TEST(WidgetMultiDisplayTest, SeedingCopiesContentsOnceAndCompactsToSmallerGrid)
{
    const WidgetDisplay mainDisp = MakeWidgetDisplay(L"disp-main", 0, 0, 2560, 1440, true);
    const WidgetDisplay smallDisp = MakeWidgetDisplay(L"disp-small", 2560, 0, 1000, 720, false, 0, std::nullopt);
    const int smallCols = WidgetDisplayCols(smallDisp);
    const int smallRows = WidgetDisplayRows(smallDisp);
    ASSERT_LT(smallCols, WidgetDisplayCols(mainDisp));

    WidgetContent noteContent;
    noteContent.text = L"remember milk";
    WidgetContent remContent;
    remContent.items = {{L"buy coffee", false}, {L"ship it", true}};
    WidgetContent clockContent;
    clockContent.cities = {L"Beijing", L"Tokyo", L"London", L"New York"};

    std::vector<WidgetRecord> widgets{
        {WidgetKind::Notes, SpanOf(WidgetSize::Small), 0, 0, L"disp-main", noteContent},
        {WidgetKind::Reminders, SpanOf(WidgetSize::Medium), 1, 0, L"disp-main", remContent},
        {WidgetKind::Calendar, SpanOf(WidgetSize::Small), 9, 4, L"disp-main", {}}, // outside smallDisp grid
        {WidgetKind::Digital, SpanOf(WidgetSize::Medium), 0, 1, L"disp-main", clockContent},
    };
    std::vector<std::wstring> seeded{L"disp-main"};
    const std::vector<WidgetDisplay> displays{mainDisp, smallDisp};

    // Mode "desktop" must not seed secondary displays.
    EXPECT_FALSE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", false));
    EXPECT_EQ(widgets.size(), 4u);

    // Mode "all" seeds disp-small once with all widget contents and compacted coordinates.
    EXPECT_TRUE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", true));
    ASSERT_EQ(widgets.size(), 8u);
    EXPECT_NE(std::ranges::find(seeded, L"disp-small"), seeded.end());

    // Calling again is a no-op (no duplicate copy).
    EXPECT_FALSE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", true));
    EXPECT_EQ(widgets.size(), 8u);

    // Verify copied contents and in-bounds placement on disp-small.
    EXPECT_EQ(widgets[4].display, L"disp-small");
    EXPECT_EQ(widgets[4].content.text, L"remember milk");
    ASSERT_EQ(widgets[5].content.items.size(), 2u);
    EXPECT_EQ(widgets[5].content.items[1].text, L"ship it");
    EXPECT_TRUE(widgets[5].content.items[1].done);
    EXPECT_GE(widgets[6].col, 0);
    EXPECT_LT(widgets[6].col, smallCols);
    EXPECT_GE(widgets[6].row, 0);
    EXPECT_LT(widgets[6].row, smallRows);
    EXPECT_EQ(widgets[7].content.cities, clockContent.cities);
}

TEST(WidgetMultiDisplayTest, RemovedAllDisplayIsNotReSeededAndUnpluggedWidgetsSurvive)
{
    const WidgetDisplay d1 = MakeWidgetDisplay(L"disp-1", 0, 0, 1920, 1080, true);
    const WidgetDisplay d2 = MakeWidgetDisplay(L"disp-2", 1920, 0, 1920, 1080, false);
    const WidgetDisplay d3 = MakeWidgetDisplay(L"disp-3", 3840, 0, 1920, 1080, false);

    WidgetLayoutData saved;
    saved.widgets = {
        {WidgetKind::Digital, SpanOf(WidgetSize::Small), 0, 0, L"disp-1", {}},
        {WidgetKind::Notes, SpanOf(WidgetSize::Small), 2, 1, L"disp-3", {.text = L"external note"}},
    };
    // User removed all widgets from disp-2; disp-3 is currently unplugged.
    saved.seededDisplays = {L"disp-1", L"disp-2", L"disp-3"};

    const std::wstring jsonText = SerializeWidgetLayoutJson(saved);
    WidgetLayoutData reloaded;
    ASSERT_TRUE(ParseWidgetLayoutJson(jsonText, L"disp-1", reloaded));
    ASSERT_EQ(reloaded.widgets.size(), 2u);

    // Reconnecting with disp-1 and disp-2 (disp-3 unplugged): disp-2 must stay empty, disp-3's widget stays kept.
    EXPECT_FALSE(SeedMissingWidgetDisplays(reloaded.widgets, reloaded.seededDisplays, {d1, d2}, L"disp-1", true));
    EXPECT_EQ(reloaded.widgets.size(), 2u);
    EXPECT_TRUE(std::ranges::none_of(reloaded.widgets, [](const WidgetRecord& w) { return w.display == L"disp-2"; }));
    auto it3 = std::ranges::find_if(reloaded.widgets, [](const WidgetRecord& w) { return w.display == L"disp-3"; });
    ASSERT_NE(it3, reloaded.widgets.end());
    EXPECT_EQ(it3->col, 2);
    EXPECT_EQ(it3->row, 1);
    EXPECT_EQ(it3->content.text, L"external note");

    // Plugging disp-3 back in does not re-seed it; its widget remains untouched.
    EXPECT_FALSE(SeedMissingWidgetDisplays(reloaded.widgets, reloaded.seededDisplays, {d1, d2, d3}, L"disp-1", true));
    EXPECT_EQ(reloaded.widgets.size(), 2u);
}

TEST(WidgetMultiDisplayTest, CrossDisplayDropTargetChoiceAndFullDisplayFallback)
{
    const WidgetDisplay left = MakeWidgetDisplay(L"disp-left", 0, 0, 1920, 1080, true, -1, BarEdge::Bottom, 1.f);
    // Small secondary display that fits exactly 2x1 small cells (420x300 without bar/stage).
    const WidgetDisplay right = MakeWidgetDisplay(L"disp-right", 1920, 0, 420, 300, false, 0, std::nullopt, 1.f);
    ASSERT_EQ(WidgetDisplayCols(right), 2);
    ASSERT_EQ(WidgetDisplayRows(right), 1);
    EXPECT_LT(WidgetDisplayCols(left), WidgetDisplayCols(MakeWidgetDisplay(L"disp-nostage", 0, 0, 1920, 1080, true, 0, BarEdge::Bottom, 1.f)));

    const RECT dropAtRightCell0 = WidgetDisplayCellRect(right, 0, 0, SpanOf(WidgetSize::Small), false);
    const POINT releaseRight0{(dropAtRightCell0.left + dropAtRightCell0.right) / 2, (dropAtRightCell0.top + dropAtRightCell0.bottom) / 2};

    // Free cell on disp-right: moves to (0, 0).
    WidgetDropTarget moved = ResolveWidgetDropTarget({left, right}, L"disp-left", 1, 1, SpanOf(WidgetSize::Small), dropAtRightCell0, releaseRight0, false, {});
    EXPECT_EQ(moved.display, L"disp-right");
    EXPECT_EQ(moved.col, 0);
    EXPECT_EQ(moved.row, 0);
    EXPECT_TRUE(moved.changed);

    // Cell (0, 0) on disp-right is occupied: snaps to nearest free cell (1, 0).
    const std::vector<WidgetPlacement> oneOccupied{{L"disp-right", SpanOf(WidgetSize::Small), 0, 0}};
    WidgetDropTarget shifted =
        ResolveWidgetDropTarget({left, right}, L"disp-left", 1, 1, SpanOf(WidgetSize::Small), dropAtRightCell0, releaseRight0, false, oneOccupied);
    EXPECT_EQ(shifted.display, L"disp-right");
    EXPECT_EQ(shifted.col, 1);
    EXPECT_EQ(shifted.row, 0);
    EXPECT_TRUE(shifted.changed);

    // disp-right is completely full: goes back to original display and cell.
    const std::vector<WidgetPlacement> allOccupied{
        {L"disp-right", SpanOf(WidgetSize::Small), 0, 0},
        {L"disp-right", SpanOf(WidgetSize::Small), 1, 0},
    };
    WidgetDropTarget reverted =
        ResolveWidgetDropTarget({left, right}, L"disp-left", 1, 1, SpanOf(WidgetSize::Small), dropAtRightCell0, releaseRight0, false, allOccupied);
    EXPECT_EQ(reverted.display, L"disp-left");
    EXPECT_EQ(reverted.col, 1);
    EXPECT_EQ(reverted.row, 1);
    EXPECT_FALSE(reverted.changed);

    // Mode "desktop" (only disp-left active): releasing over disp-right stays on disp-left.
    WidgetDropTarget desktopOnly = ResolveWidgetDropTarget({left}, L"disp-left", 1, 1, SpanOf(WidgetSize::Small), dropAtRightCell0, releaseRight0, false, {});
    EXPECT_EQ(desktopOnly.display, L"disp-left");
}

TEST(WidgetGridTest, GripSnapsToTheNearestSpanTheKindHas)
{
    using S = WidgetSpan;
    const float one = WidgetWidth(S{1, 1}), two = WidgetWidth(S{2, 1});
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, one, one).front(), (S{1, 1}));
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, two, one).front(), (S{2, 1}));
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, two, two).front(), (S{2, 2}));
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, 900, 900).front(), (S{2, 2})) << "beyond the largest: the largest";
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, one + 80, one).front(), (S{1, 1})) << "short of halfway: still one cell";
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, one + 100, one).front(), (S{2, 1})) << "past halfway: two";
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Weather, two, two).size(), 3u) << "every span it has, to fall back on";
    EXPECT_EQ(WidgetSpansNearest(WidgetKind::Bluetooth, two, two).front(), (S{2, 1})) << "no block: the nearest it has";
}
