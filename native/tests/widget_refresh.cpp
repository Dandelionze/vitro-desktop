#include "ui/widget_faces.h"
#include "ui/widget_refresh_policy.h"

#include <gtest/gtest.h>

using vitro::RefitWidgetGrid;
using vitro::ShouldSampleDisk;
using vitro::WidgetGridSlot;
using vitro::WidgetKind;
using vitro::WidgetNeedsMinuteRefresh;
using vitro::WidgetShrinkSpans;
using vitro::WidgetSize;
using vitro::WidgetSpan;

namespace {

TEST(WidgetRefreshTest, MinuteRefreshPolicy)
{
    struct Case {
        WidgetKind kind;
        bool expected;
        const char* name;
    };
    const Case cases[] = {
        {WidgetKind::Digital, true, "Digital needs minute refresh"},
        {WidgetKind::Calendar, true, "Calendar needs minute refresh"},
        {WidgetKind::System, false, "System does not need minute refresh"},
        {WidgetKind::Notes, false, "Notes does not need minute refresh"},
        {WidgetKind::Reminders, false, "Reminders does not need minute refresh"},
        {WidgetKind::Weather, false, "Weather does not need minute refresh"},
        {WidgetKind::Bluetooth, false, "Bluetooth does not need minute refresh"},
        {WidgetKind::Network, false, "Network does not need minute refresh"},
    };
    for (const Case& c : cases)
        EXPECT_EQ(WidgetNeedsMinuteRefresh(c.kind), c.expected) << c.name;
}

TEST(WidgetRefreshTest, DiskSamplingCadence)
{
    EXPECT_TRUE(ShouldSampleDisk(false, 0, 0)) << "unsampled disk samples immediately at t=0";
    EXPECT_FALSE(ShouldSampleDisk(true, 2000, 0)) << "disk is not re-sampled at t=2000ms";
    EXPECT_FALSE(ShouldSampleDisk(true, 29999, 0)) << "disk is not re-sampled at t=29999ms";
    EXPECT_TRUE(ShouldSampleDisk(true, 30000, 0)) << "disk re-samples at t=30000ms";
    EXPECT_FALSE(ShouldSampleDisk(true, 30999, 1000)) << "disk respects non-zero baseline before 30000ms";
    EXPECT_TRUE(ShouldSampleDisk(true, 31000, 1000)) << "disk re-samples from non-zero baseline at 30000ms";
}

TEST(WidgetRefreshTest, RefitWidgetGridShrinkOverflowAndRestore)
{
    // Simulate unplugging HDMI (9 cols x 5 rows -> 7 cols x 4 rows), then replugging back to 9 cols x 5 rows.
    std::vector<WidgetGridSlot> slots{
        {SpanOf(WidgetSize::Medium), 7, 0, 7, 0, false, WidgetKind::Weather}, // was at col 7..8 on 100% external monitor
        {SpanOf(WidgetSize::Small), 0, 0, 0, 0, false, WidgetKind::Digital},
        {SpanOf(WidgetSize::Large), 7, 2, 7, 2, false, WidgetKind::Calendar}, // was at col 7..8, row 2..3
    };
    RefitWidgetGrid(slots, 7, 4);
    for (const auto& s : slots) {
        ASSERT_FALSE(s.overflowHidden) << "all three fit within 7x4 laptop grid";
        EXPECT_GE(s.col, 0);
        EXPECT_LE(s.col + s.span.cols, 7);
        EXPECT_GE(s.row, 0);
        EXPECT_LE(s.row + s.span.rows, 4);
    }
    EXPECT_EQ(slots[0].savedCol, 7) << "savedCol preserves external-monitor position";
    EXPECT_EQ(slots[2].savedCol, 7) << "savedCol preserves external-monitor position";

    // Shrink to 2x1: the valid saved widget at (0,0) keeps its cell; the 2×1 weather finds no room at its
    // own span and shows at 1×1 (its kind has one) in the cell left; the 2×2 calendar has none left and hides.
    RefitWidgetGrid(slots, 2, 1);
    EXPECT_FALSE(slots[1].overflowHidden);
    EXPECT_EQ(slots[1].col, 0);
    EXPECT_EQ(slots[1].row, 0);
    EXPECT_FALSE(slots[0].overflowHidden);
    EXPECT_EQ(slots[0].shown, (WidgetSpan{1, 1}));
    EXPECT_EQ(slots[0].span, (WidgetSpan{2, 1})) << "the chosen span is kept";
    EXPECT_EQ(slots[0].col, 1);
    EXPECT_TRUE(slots[2].overflowHidden);
    EXPECT_EQ(slots[2].savedCol, 7);
    EXPECT_EQ(slots[2].savedRow, 2);

    // Overflowing widget 0 cannot evict a later widget whose saved (0,0) cell fits.
    std::vector<WidgetGridSlot> twoPass{
        {SpanOf(WidgetSize::Small), 6, 0, 6, 0, false},
        {SpanOf(WidgetSize::Small), 0, 0, 0, 0, false},
    };
    RefitWidgetGrid(twoPass, 2, 1);
    EXPECT_FALSE(twoPass[0].overflowHidden);
    EXPECT_FALSE(twoPass[1].overflowHidden);
    EXPECT_EQ(twoPass[1].col, 0) << "pass 1 reserves valid saved slot for later widget";
    EXPECT_EQ(twoPass[1].row, 0);
    EXPECT_EQ(twoPass[0].col, 1) << "pass 2 moves overflowing widget into remaining free cell";
    EXPECT_EQ(twoPass[0].row, 0);

    // Plug HDMI back in (9x5): every widget snaps back to its exact saved cell.
    RefitWidgetGrid(slots, 9, 5);
    EXPECT_FALSE(slots[0].overflowHidden);
    EXPECT_FALSE(slots[1].overflowHidden);
    EXPECT_FALSE(slots[2].overflowHidden);
    EXPECT_EQ(slots[0].col, 7);
    EXPECT_EQ(slots[0].row, 0);
    EXPECT_EQ(slots[0].shown, (WidgetSpan{2, 1})) << "back at its own span where there is room";
    EXPECT_EQ(slots[2].col, 7);
    EXPECT_EQ(slots[2].row, 2);
    EXPECT_EQ(slots[2].shown, (WidgetSpan{2, 2}));
}

// A grid too small for a widget's span: the largest smaller span its kind has, never one it lacks.
TEST(WidgetRefreshTest, RefitShrinksOnlyToSpansTheKindHas)
{
    // A 2×2 calendar on a grid one row high: 2×1 (its kind has it) before 1×1.
    std::vector<WidgetGridSlot> calendar{{WidgetSpan{2, 2}, 0, 0, 0, 0, false, WidgetKind::Calendar}};
    RefitWidgetGrid(calendar, 4, 1);
    EXPECT_FALSE(calendar[0].overflowHidden);
    EXPECT_EQ(calendar[0].shown, (WidgetSpan{2, 1}));

    // The shrink order: its own span, then the smaller ones it has, largest first.
    EXPECT_EQ(WidgetShrinkSpans(WidgetKind::Calendar, WidgetSpan{2, 2}), (std::vector<WidgetSpan>{WidgetSpan{2, 2}, WidgetSpan{2, 1}, WidgetSpan{1, 1}}));
}

} // namespace
