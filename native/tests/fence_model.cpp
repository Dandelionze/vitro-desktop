#include "ui/fence_model.h"

#include <gtest/gtest.h>

#include <set>

using namespace vitro;

namespace {

const RECT kWork{0, 0, 1920, 1032}; // a 1080p display above a 48 px bar

bool Same(const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }

::testing::AssertionResult RectIs(const RECT& got, LONG l, LONG t, LONG r, LONG b)
{
    if (Same(got, {l, t, r, b}))
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << "got {" << got.left << ", " << got.top << ", " << got.right << ", " << got.bottom << "}";
}

// ---- geometry ----

TEST(FenceGeometryTest, PlacesAndScales)
{
    Fence f;
    f.x = 40, f.y = 60, f.w = 360, f.h = 240;
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1), 40, 60, 400, 300));
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1.5f), 60, 90, 600, 450)) << "DIP scale with the display";
    const RECT second{1920, 0, 4480, 1392};
    EXPECT_TRUE(RectIs(FenceRect(f, second, 1), 1960, 60, 2320, 300)) << "relative to its own work area";
}

TEST(FenceGeometryTest, ClampsIntoTheWorkArea)
{
    Fence f;
    f.x = 1800, f.y = 1000, f.w = 360, f.h = 240;
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1), 1560, 792, 1920, 1032)) << "moved back inside, size kept";
    f.w = 10, f.h = 10;
    f.x = 0, f.y = 0;
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1), 0, 0, LONG(kFenceMinW), LONG(kFenceMinH))) << "never smaller than the minimum";
    f.w = 5000, f.h = 5000;
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1), 0, 0, 1920, 1032)) << "never larger than the work area";
}

TEST(FenceGeometryTest, RolledUpIsItsTitleBar)
{
    Fence f;
    f.x = 40, f.y = 60, f.h = 300, f.rolledUp = true;
    const RECT r = FenceRect(f, kWork, 1);
    EXPECT_EQ(r.bottom - r.top, LONG(kFenceTitleH));
    StoreFenceRect(f, {50, 70, 450, 70 + LONG(kFenceTitleH)}, kWork, 1);
    EXPECT_FLOAT_EQ(f.h, 300) << "a rolled-up fence keeps the height it opens to";
    EXPECT_FLOAT_EQ(f.x, 50);
    EXPECT_FLOAT_EQ(f.w, 400);
}

TEST(FenceGeometryTest, StoreIsTheInverse)
{
    Fence f;
    StoreFenceRect(f, {60, 90, 600, 450}, kWork, 1.5f);
    EXPECT_FLOAT_EQ(f.x, 40);
    EXPECT_FLOAT_EQ(f.y, 60);
    EXPECT_FLOAT_EQ(f.w, 360);
    EXPECT_FLOAT_EQ(f.h, 240);
    EXPECT_TRUE(RectIs(FenceRect(f, kWork, 1.5f), 60, 90, 600, 450));
}

TEST(FenceGeometryTest, DocksNearAnEdge)
{
    EXPECT_EQ(DockFor({10, 300, 370, 540}, kWork, 1), FenceDock::Left);
    EXPECT_EQ(DockFor({1550, 300, 1910, 540}, kWork, 1), FenceDock::Right);
    EXPECT_EQ(DockFor({600, 20, 960, 260}, kWork, 1), FenceDock::Top);
    EXPECT_EQ(DockFor({600, 780, 960, 1020}, kWork, 1), FenceDock::Bottom);
    EXPECT_EQ(DockFor({600, 300, 960, 540}, kWork, 1), FenceDock::None);
    EXPECT_EQ(DockFor({25, 300, 385, 540}, kWork, 1), FenceDock::None) << "just past the snap distance";
    EXPECT_EQ(DockFor({30, 300, 390, 540}, kWork, 1.5f), FenceDock::Left) << "the snap distance is DIP";
    EXPECT_EQ(DockFor({-50, 300, 310, 540}, kWork, 1), FenceDock::Left) << "dropped past the edge";
    EXPECT_EQ(DockFor({5, 10, 365, 250}, kWork, 1), FenceDock::Left) << "in a corner: the nearer edge";
    EXPECT_EQ(DockFor({10, 10, 370, 250}, kWork, 1), FenceDock::Left) << "a tie: the side edge";
}

::testing::AssertionResult RectFIs(const D2D1_RECT_F& got, float l, float t, float r, float b)
{
    if (got.left == l && got.top == t && got.right == r && got.bottom == b)
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << "got {" << got.left << ", " << got.top << ", " << got.right << ", " << got.bottom << "}";
}

TEST(FenceGeometryTest, TitleBandsSitAgainstTheEdge)
{
    EXPECT_TRUE(RectFIs(FenceTitleBand(FenceDock::None, 360, 240), 0, 0, 360, kFenceTitleH));
    EXPECT_TRUE(RectFIs(FenceTitleBand(FenceDock::Top, 360, 240), 0, 0, 360, kFenceTitleH));
    EXPECT_TRUE(RectFIs(FenceTitleBand(FenceDock::Bottom, 360, 240), 0, 240 - kFenceTitleH, 360, 240)) << "on the bottom edge, the title bar at the bottom";
    EXPECT_TRUE(RectFIs(FenceTitleBand(FenceDock::Left, 360, 240), 0, 0, kFenceSideBand, 240));
    EXPECT_TRUE(RectFIs(FenceTitleBand(FenceDock::Right, 360, 240), 360 - kFenceSideBand, 0, 360, 240));
    EXPECT_TRUE(RectFIs(FenceBody(FenceDock::Bottom, 360, 240), 0, 0, 360, 240 - kFenceTitleH));
    EXPECT_TRUE(RectFIs(FenceBody(FenceDock::Left, 360, 240), kFenceSideBand, 0, 360, 240));
    EXPECT_TRUE(RectFIs(FenceBody(FenceDock::Right, 360, 240), 0, 0, 360 - kFenceSideBand, 240));
}

TEST(FenceGeometryTest, RevealGrowsOutOfTheBand)
{
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Top, 360, 240, 0), 0, 0, 360, kFenceTitleH)) << "hidden: the title bar alone";
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Top, 360, 240, 0.5f), 0, 0, 360, kFenceTitleH + 104));
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Top, 360, 240, 1), 0, 0, 360, 240));
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Bottom, 360, 240, 0), 0, 240 - kFenceTitleH, 360, 240));
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Left, 360, 240, 0), 0, 0, kFenceSideBand, 240));
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Right, 360, 240, 1), 0, 0, 360, 240));
    EXPECT_TRUE(RectFIs(FenceRevealed(FenceDock::Right, 360, 240, 2), 0, 0, 360, 240)) << "never more than all of it";
}

TEST(FenceGeometryTest, BandOnScreen)
{
    const RECT top{600, 0, 960, 240};
    EXPECT_TRUE(RectIs(FenceBandRect(top, FenceDock::Top, 1), 600, 0, 960, 32));
    EXPECT_TRUE(RectIs(FenceBandRect({600, 792, 960, 1032}, FenceDock::Bottom, 1.5f), 600, 984, 960, 1032)) << "DIP across";
    EXPECT_TRUE(RectIs(FenceBandRect({0, 300, 360, 540}, FenceDock::Left, 1), 0, 300, 36, 540));
    EXPECT_TRUE(RectIs(FenceBandRect({1560, 300, 1920, 540}, FenceDock::Right, 1), 1884, 300, 1920, 540));
}

TEST(FenceGeometryTest, TriggerIsTheEdgeAlongTheFence)
{
    const RECT r{0, 300, 360, 540};
    EXPECT_TRUE(RectIs(EdgeTriggerRect(r, FenceDock::Left, kWork, 1), 0, 300, 6, 540));
    EXPECT_TRUE(RectIs(EdgeTriggerRect({600, 792, 960, 1032}, FenceDock::Bottom, kWork, 1), 600, 1026, 960, 1032));
    EXPECT_TRUE(RectIs(EdgeTriggerRect({1560, 300, 1920, 540}, FenceDock::Right, kWork, 0.25f), 1918, 300, 1920, 540)) << "at least 2 px";
}

TEST(FenceGeometryTest, TopFenceTucksBehindTheMenuBar)
{
    const RECT screen{0, 0, 1920, 1080}, underMenuBar{0, 44, 1920, 1080};
    EXPECT_TRUE(FenceTuckedUnderBar(FenceDock::Top, underMenuBar, screen)) << "the menu bar holds the top edge";
    EXPECT_FALSE(FenceTuckedUnderBar(FenceDock::Top, screen, screen)) << "no bar on top: the band on the edge, as before";
    EXPECT_FALSE(FenceTuckedUnderBar(FenceDock::Left, underMenuBar, screen));
    EXPECT_FALSE(FenceTuckedUnderBar(FenceDock::Bottom, {0, 0, 1920, 1020}, screen)) << "only the top edge";
    EXPECT_TRUE(RectIs(TuckedTriggerRect({600, 44, 960, 284}, screen, 1), 600, 0, 960, 6)) << "the screen's very top, along the fence";
    EXPECT_TRUE(RectIs(TuckedTriggerRect({600, 44, 960, 284}, screen, 0.25f), 600, 0, 960, 2)) << "at least 2 px";
}

TEST(FenceGeometryTest, TopBandUnderTheMenuBar)
{
    const RECT screen{0, 0, 1920, 1080}, work{0, 44, 1920, 1080};
    const RECT fence{800, 44, 1160, 284}; // in the gap between the islands
    FenceBarRow islands{nullptr, {0, 6, 1920, 38}, {{6, 6, 300, 38}, {1500, 6, 1914, 38}}, true};

    FenceEdge e = FenceEdgeOf(fence, FenceDock::Top, work, screen, &islands, 1);
    EXPECT_TRUE(e.inRow) << "nothing of the bar above it: set into the bar's row";
    EXPECT_TRUE(RectIs(e.band, 800, 6, 1160, 38));
    EXPECT_TRUE(RectIs(e.trigger, 800, 0, 1160, 6)) << "the screen's top wakes it";

    e = FenceEdgeOf({200, 44, 560, 284}, FenceDock::Top, work, screen, &islands, 1);
    EXPECT_FALSE(e.inRow) << "the left island above it: below the bar";
    EXPECT_TRUE(RectIs(e.band, 200, 44, 560, 76));
    EXPECT_TRUE(RectIs(e.trigger, 200, 44, 560, 50)) << "woken below the bar, not through the island";

    e = FenceEdgeOf({305, 44, 665, 284}, FenceDock::Top, work, screen, &islands, 1);
    EXPECT_FALSE(e.inRow) << "closer than kFenceBarGapDip to an island counts as under it";

    FenceBarRow opaque = islands;
    opaque.clear = false;
    e = FenceEdgeOf(fence, FenceDock::Top, work, screen, &opaque, 1);
    EXPECT_TRUE(IsRectEmpty(&e.band)) << "behind an opaque strip: hidden";
    EXPECT_TRUE(RectIs(e.trigger, 800, 0, 1160, 6));
    e = FenceEdgeOf(fence, FenceDock::Top, work, screen, nullptr, 1);
    EXPECT_TRUE(IsRectEmpty(&e.band)) << "no bar known: hidden";

    e = FenceEdgeOf({800, 0, 1160, 240}, FenceDock::Top, screen, screen, &islands, 1);
    EXPECT_FALSE(e.inRow) << "no bar holds the edge: the band on it, as before";
    EXPECT_TRUE(RectIs(e.band, 800, 0, 1160, 32));
}

TEST(FenceGeometryTest, Grips)
{
    EXPECT_EQ(FenceGripAt(100, 100, 360, 240, false), 0);
    EXPECT_EQ(FenceGripAt(2, 100, 360, 240, false), kGripLeft);
    EXPECT_EQ(FenceGripAt(357, 237, 360, 240, false), kGripRight | kGripBottom);
    EXPECT_EQ(FenceGripAt(100, 2, 360, 240, false), kGripTop);
    EXPECT_EQ(FenceGripAt(100, 2, 360, 32, true), 0) << "a rolled-up fence does not grow downwards";
    EXPECT_EQ(FenceGripAt(358, 2, 360, 32, true), kGripRight);
    EXPECT_EQ(FenceGripAt(-1, 100, 360, 240, false), 0);
}

TEST(FenceGeometryTest, Resizes)
{
    const RECT down{100, 100, 460, 340};
    EXPECT_TRUE(RectIs(ResizeFence(down, kGripRight | kGripBottom, 40, 20, 160, 96), 100, 100, 500, 360));
    EXPECT_TRUE(RectIs(ResizeFence(down, kGripLeft | kGripTop, -10, -10, 160, 96), 90, 90, 460, 340));
    EXPECT_TRUE(RectIs(ResizeFence(down, kGripLeft, 400, 0, 160, 96), 300, 100, 460, 340)) << "stops at the minimum, the right side stays";
    EXPECT_TRUE(RectIs(ResizeFence(down, kGripBottom, 0, -500, 160, 96), 100, 100, 460, 196));
}

// ---- the items ----

std::vector<std::wstring> Names(const std::vector<FenceEntry>& e, const std::vector<size_t>& order)
{
    std::vector<std::wstring> out;
    for (size_t i : order)
        out.push_back(e[i].name);
    return out;
}

TEST(FenceItemsTest, Orders)
{
    const std::vector<FenceEntry> e{{L"b10.txt", false, 1, 30}, {L"B2.txt", false, 1, 10}, {L"zeta", true, 3, 5}, {L"a.png", false, 2, 20}};
    using V = std::vector<std::wstring>;
    EXPECT_EQ(Names(e, FenceOrder(e, FenceSort::Name, {})), (V{L"zeta", L"a.png", L"B2.txt", L"b10.txt"})) << "folders first, case ignored, digits as numbers";
    EXPECT_EQ(Names(e, FenceOrder(e, FenceSort::Kind, {})), (V{L"B2.txt", L"b10.txt", L"a.png", L"zeta"}));
    EXPECT_EQ(Names(e, FenceOrder(e, FenceSort::Modified, {})), (V{L"b10.txt", L"a.png", L"B2.txt", L"zeta"}));
    EXPECT_EQ(Names(e, FenceOrder(e, FenceSort::Custom, {L"a.png", L"gone", L"b10.txt"})), (V{L"a.png", L"b10.txt", L"zeta", L"B2.txt"}))
        << "the custom names first, the rest after them by name";
}

TEST(FenceItemsTest, IconGrid)
{
    const FenceLayout l = LayoutFence(FenceView::Icons, 360, 240, 9);
    EXPECT_EQ(l.cols, 4) << "344 DIP hold four 84 DIP cells";
    EXPECT_FLOAT_EQ(l.cellW, 86);
    EXPECT_FLOAT_EQ(l.contentH, 12 + 3 * kFenceIconCellH);
    EXPECT_FLOAT_EQ(l.viewH, 240 - kFenceTitleH);
    const D2D1_RECT_F fifth = FenceCell(l, 5, 0);
    EXPECT_FLOAT_EQ(fifth.left, 8 + 86);
    EXPECT_FLOAT_EQ(fifth.top, kFenceTitleH + 6 + kFenceIconCellH);
    EXPECT_EQ(FenceItemAt(l, fifth.left + 1, fifth.top + 1, 0, 9), 5);
    EXPECT_EQ(FenceItemAt(l, 100, 10, 0, 9), -1) << "the title bar";
    EXPECT_EQ(FenceItemAt(l, 300, 230, 0, 9), -1) << "past the last item";
    EXPECT_EQ(FenceItemAt(l, fifth.left + 1, fifth.top + 1 - kFenceIconCellH, kFenceIconCellH, 9), 5) << "scrolled by a row: the row below shows there";
    EXPECT_FLOAT_EQ(ClampFenceScroll(l, 500), l.contentH - l.viewH);
    EXPECT_FLOAT_EQ(ClampFenceScroll(l, -5), 0);
    EXPECT_EQ(LayoutFence(FenceView::Icons, 60, 240, 3).cols, 1) << "always one column";
}

TEST(FenceItemsTest, BodyBesideASideBand)
{
    const FenceLayout l = LayoutFence(FenceView::Icons, FenceBody(FenceDock::Left, 360, 240), 4);
    EXPECT_FLOAT_EQ(l.left, kFenceSideBand);
    EXPECT_FLOAT_EQ(l.top, 0);
    EXPECT_FLOAT_EQ(l.viewH, 240);
    const D2D1_RECT_F first = FenceCell(l, 0, 0);
    EXPECT_FLOAT_EQ(first.left, kFenceSideBand + l.padX);
    EXPECT_EQ(FenceItemAt(l, first.left + 1, first.top + 1, 0, 4), 0);
    EXPECT_EQ(FenceItemAt(l, kFenceSideBand - 2, first.top + 1, 0, 4), -1) << "the band is no item";
}

TEST(FenceItemsTest, List)
{
    const FenceLayout l = LayoutFence(FenceView::List, 300, 400, 3);
    EXPECT_EQ(l.cols, 1);
    EXPECT_FLOAT_EQ(l.cellW, 284);
    EXPECT_FLOAT_EQ(ClampFenceScroll(l, 100), 0) << "everything shows: no scrolling";
    EXPECT_EQ(FenceItemAt(l, 150, kFenceTitleH + 6 + 2 * kFenceListRowH + 3, 0, 3), 2);
}

TEST(FenceItemsTest, DropEffects)
{
    constexpr DWORD kAll = DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK;
    EXPECT_EQ(FenceDropEffect(0, true, false, kAll), DWORD(DROPEFFECT_MOVE)) << "from the desktop: moved in";
    EXPECT_EQ(FenceDropEffect(0, false, false, kAll), DWORD(DROPEFFECT_COPY)) << "from another drive: copied, as Explorer does";
    EXPECT_EQ(FenceDropEffect(MK_CONTROL, true, false, kAll), DWORD(DROPEFFECT_COPY));
    EXPECT_EQ(FenceDropEffect(MK_SHIFT, false, false, kAll), DWORD(DROPEFFECT_MOVE));
    EXPECT_EQ(FenceDropEffect(0, true, false, DROPEFFECT_COPY), DWORD(DROPEFFECT_COPY)) << "a source that only lets copies";
    EXPECT_EQ(FenceDropEffect(0, true, false, DROPEFFECT_LINK), DWORD(DROPEFFECT_NONE));
    EXPECT_EQ(FenceDropEffect(0, true, true, kAll), DWORD(DROPEFFECT_NONE)) << "already in the fence";
}

// ---- the drawer ----

TEST(FenceDrawerTest, DwellsBeforeSlidingOut)
{
    FenceDrawer d;
    EXPECT_FALSE(d.Update({.nowMs = 0, .onTrigger = true}));
    EXPECT_FALSE(d.Update({.nowMs = 100, .onTrigger = true})) << "a pointer passing over the edge does not open it";
    EXPECT_TRUE(d.Update({.nowMs = 150, .onTrigger = true}));
}

TEST(FenceDrawerTest, LeavingTheTriggerRestartsTheDwell)
{
    FenceDrawer d;
    d.Update({.nowMs = 0, .onTrigger = true});
    EXPECT_FALSE(d.Update({.nowMs = 100}));
    EXPECT_FALSE(d.Update({.nowMs = 120, .onTrigger = true}));
    EXPECT_FALSE(d.Update({.nowMs = 200, .onTrigger = true})) << "only 80 ms since it came back";
    EXPECT_TRUE(d.Update({.nowMs = 270, .onTrigger = true}));
}

TEST(FenceDrawerTest, DraggedFilesOpenAtOnce)
{
    FenceDrawer d;
    EXPECT_TRUE(d.Update({.nowMs = 0, .onTrigger = true, .dragging = true}));
    FenceDrawer e;
    EXPECT_FALSE(e.Update({.nowMs = 0, .dragging = true})) << "a drag elsewhere does not";
}

TEST(FenceDrawerTest, StaysWhileOverItThenGoesBack)
{
    FenceDrawer d;
    d.Update({.nowMs = 0, .onTrigger = true, .dragging = true});
    EXPECT_TRUE(d.Update({.nowMs = 1000, .overFence = true}));
    EXPECT_TRUE(d.Update({.nowMs = 1100}));
    EXPECT_TRUE(d.Update({.nowMs = 1300, .overFence = true})) << "coming back in time cancels the leave";
    EXPECT_TRUE(d.Update({.nowMs = 1400}));
    EXPECT_TRUE(d.Update({.nowMs = 1799}));
    EXPECT_FALSE(d.Update({.nowMs = 1800}));
    EXPECT_FALSE(d.Update({.nowMs = 1900, .overFence = true})) << "hidden, only the edge opens it again";
}

TEST(FenceDrawerTest, HeldStaysOut)
{
    FenceDrawer d;
    d.Update({.nowMs = 0, .onTrigger = true, .dragging = true});
    d.Update({.nowMs = 10});
    EXPECT_TRUE(d.Update({.nowMs = 5000, .held = true})) << "a menu keeps it out";
    EXPECT_TRUE(d.Update({.nowMs = 5100})) << "the leave delay starts again once released";
    EXPECT_FALSE(d.Update({.nowMs = 5500}));
    FenceDrawer h;
    EXPECT_FALSE(h.Update({.nowMs = 0, .onTrigger = true, .held = true}));
}

TEST(FenceDrawerTest, OpenedThenLeftAlone)
{
    FenceDrawer d;
    d.Open(1000);
    EXPECT_TRUE(d.Out());
    EXPECT_TRUE(d.Update({.nowMs = 1300})) << "just docked: out a while";
    EXPECT_FALSE(d.Update({.nowMs = 1400})) << "the pointer never came: back it goes";
    d.Open(2000);
    EXPECT_TRUE(d.Update({.nowMs = 2500, .overFence = true})) << "the pointer on it keeps it out";
}

// ---- folders ----

TEST(FenceFolderTest, CleansTitles)
{
    EXPECT_EQ(FenceFolderName(L"文档"), L"文档");
    EXPECT_EQ(FenceFolderName(L"a<b>c:d\"e/f\\g|h?i*j"), L"abcdefghij");
    EXPECT_EQ(FenceFolderName(L"  Work.  "), L"Work");
    EXPECT_EQ(FenceFolderName(L"tab\there"), L"tabhere");
    EXPECT_EQ(FenceFolderName(L"???"), L"Fence");
    EXPECT_EQ(FenceFolderName(L"", L"格子"), L"格子");
    EXPECT_EQ(FenceFolderName(L"con"), L"con_");
    EXPECT_EQ(FenceFolderName(L"COM3"), L"COM3_");
    EXPECT_EQ(FenceFolderName(L"nul.txt"), L"nul_.txt");
    EXPECT_EQ(FenceFolderName(L"COM0"), L"COM0");
    EXPECT_EQ(FenceFolderName(L"console"), L"console");
    EXPECT_EQ(FenceFolderName(std::wstring(200, L'x')).size(), 120u);
    std::wstring emoji(119, L'x');
    emoji += L"\U0001F4C1"; // a surrogate pair across the limit
    EXPECT_EQ(FenceFolderName(emoji), std::wstring(119, L'x'));
}

TEST(FenceFolderTest, UniqueNames)
{
    std::set<std::wstring> taken{L"Docs", L"Docs (2)"};
    auto isTaken = [&](const std::wstring& n) { return taken.contains(n); };
    EXPECT_EQ(UniqueFolderName(L"Apps", isTaken), L"Apps");
    EXPECT_EQ(UniqueFolderName(L"Docs", isTaken), L"Docs (3)");
}

// ---- fences.json ----

TEST(FenceJsonTest, RoundTrips)
{
    Fence a;
    a.id = NewFenceId();
    a.title = L"文档";
    a.folder = L"C:\\Users\\me\\Vitro Fences\\文档";
    a.managed = true;
    a.display = L"\\\\?\\DISPLAY#ABC";
    a.x = 12.5f, a.y = 40, a.w = 400, a.h = 300;
    a.rolledUp = true;
    a.dock = FenceDock::Right;
    a.view = FenceView::List;
    a.sort = FenceSort::Custom;
    a.order = {L"b.txt", L"a.txt"};
    Fence b;
    b.id = NewFenceId();
    b.folder = L"D:\\Projects";
    std::vector<Fence> back;
    ASSERT_TRUE(ParseFencesJson(SerializeFencesJson({a, b}), back));
    ASSERT_EQ(back.size(), 2u);
    EXPECT_EQ(back[0], a);
    EXPECT_EQ(back[1], b);
}

TEST(FenceJsonTest, RejectsWhatIsNotFences)
{
    std::vector<Fence> out{Fence{}};
    EXPECT_FALSE(ParseFencesJson(L"", out));
    EXPECT_TRUE(out.empty());
    EXPECT_FALSE(ParseFencesJson(L"{\"widgets\":[]}", out));
    EXPECT_FALSE(ParseFencesJson(L"{\"fences\":{}}", out));
    EXPECT_TRUE(ParseFencesJson(L"{\"fences\":[]}", out));
}

TEST(FenceJsonTest, RepairsEntries)
{
    std::vector<Fence> out;
    ASSERT_TRUE(ParseFencesJson(LR"({"fences":[
        {"folder":"C:\\no-id"},
        {"id":"a"},
        3,
        {"id":"x","folder":"C:\\x","w":10,"h":-5,"x":-20,"dock":"diagonal","view":"tiles","sort":"size","order":["k",1,""]},
        {"id":"x","folder":"C:\\again"}
    ]})",
                                out));
    ASSERT_EQ(out.size(), 1u) << "no id, no folder, not an object, a second of one id: dropped";
    const Fence& f = out[0];
    EXPECT_EQ(f.folder, L"C:\\x");
    EXPECT_FLOAT_EQ(f.w, kFenceMinW);
    EXPECT_FLOAT_EQ(f.h, kFenceMinH);
    EXPECT_FLOAT_EQ(f.x, 0);
    EXPECT_EQ(f.dock, FenceDock::None);
    EXPECT_EQ(f.view, FenceView::Icons);
    EXPECT_EQ(f.sort, FenceSort::Name);
    EXPECT_EQ(f.order, std::vector<std::wstring>{L"k"});
}

TEST(FenceJsonTest, WrongTypesTakeDefaults)
{
    std::vector<Fence> out;
    ASSERT_TRUE(ParseFencesJson(LR"({"fences":[{"id":"t","folder":"C:\\t","title":5,"w":"wide","managed":"yes","dock":true,"order":"a"}]})", out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].title, L"");
    EXPECT_FLOAT_EQ(out[0].w, kFenceDefaultW);
    EXPECT_FALSE(out[0].managed);
    EXPECT_EQ(out[0].dock, FenceDock::None);
    EXPECT_TRUE(out[0].order.empty());
    EXPECT_TRUE(ParseFencesJson(LR"({"fences":[{"id":7,"folder":"C:\\t"}]})", out));
    EXPECT_TRUE(out.empty()) << "an id that is not a string is no id";
}

TEST(FenceJsonTest, IdsAreUnique)
{
    const std::wstring a = NewFenceId(), b = NewFenceId();
    EXPECT_EQ(a.size(), 32u);
    EXPECT_NE(a, b);
}

} // namespace
