#include "snapshot_refs.h"

#include "settings.h"
#include "shell/launchpad_order.h"
#include "shell/start_layout.h"
#include "ui/fence_model.h"

#include <gtest/gtest.h>

#include <set>

using namespace vitro;

namespace {

constexpr wchar_t kChrome[] = L"Chrome";
constexpr wchar_t kGoneApp[] = L"Gone.App_abc123!App";
constexpr wchar_t kGoneExe[] = L"C:\\Program Files\\Gone\\gone.exe";

SnapshotContent Sample()
{
    SnapshotContent c;
    Settings s;
    s.pins = std::vector<PinnedApp>{{L"Explorer", L"C:\\Links\\Explorer.lnk", L"", L"Microsoft.Windows.Explorer"},
                                    {L"Gone pin", L"C:\\Links\\Gone.lnk", L"", L""},
                                    {L"Store app", L"", L"", L"Store.App_xyz!App"}};
    c.files[L"settings.json"] = s.ToJson();

    LaunchpadLayout l;
    l.order = {kChrome, L"folder:1", L"#system", kGoneApp, L"folder:2"};
    l.folders = {{L"folder:1", L"Work", {kGoneExe}}, {L"folder:2", L"Tools", {kChrome, kGoneApp}}};
    l.hidden = {L"Hidden.App_1!App"};
    LaunchpadCategory cat;
    cat.id = L"cat:1";
    cat.order = {L"folder:3", kChrome};
    cat.folders = {{L"folder:3", L"Old", {kGoneApp}}};
    cat.pinned = {kGoneExe};
    l.categories = {cat};
    l.categoriesInitialized = true;
    c.files[L"launchpad.json"] = SerializeLaunchpadLayoutJson(l);

    StartLayout st;
    st.custom = true;
    st.tiles = {{kChrome, L"Chrome"}, {L"folder:1", L"Games", {{kGoneApp, L"Gone game"}}}, {kGoneExe, L"Gone"}};
    c.files[L"start.json"] = SerializeStartLayoutJson(st);

    Fence mapped, managed;
    mapped.id = L"a1", mapped.title = L"Projects", mapped.folder = L"D:\\Gone\\Projects", mapped.managed = false;
    managed.id = L"b2", managed.title = L"Apps", managed.folder = L"C:\\Users\\u\\Vitro Fences\\Apps", managed.managed = true;
    c.files[L"fences.json"] = SerializeFencesJson({mapped, managed});
    c.files[L"widgets.json"] = L"{\"widgets\":[]}";
    c.shortcuts = {{L"b2", L"QQ.lnk", L"C:\\QQ\\QQ.exe"}, {L"b2", L"Gone.lnk", kGoneExe}, {L"b2", L"Site.url", L""}};
    return c;
}

bool IsGone(const SnapshotRef& r) { return r.key == kGoneApp || r.key == kGoneExe || r.key == L"C:\\Links\\Gone.lnk" || r.key == L"D:\\Gone\\Projects"; }

std::set<std::wstring> Keys(const std::vector<SnapshotRef>& refs, SnapshotRefSource source)
{
    std::set<std::wstring> out;
    for (const SnapshotRef& r : refs)
        if (r.source == source)
            out.insert(r.key);
    return out;
}

TEST(SnapshotRefsTest, CollectsEachReferenceOncePerSource)
{
    const std::vector<SnapshotRef> refs = CollectSnapshotRefs(Sample());
    EXPECT_EQ(Keys(refs, SnapshotRefSource::Dock), (std::set<std::wstring>{L"C:\\Links\\Explorer.lnk", L"C:\\Links\\Gone.lnk", L"Store.App_xyz!App"}));
    EXPECT_EQ(Keys(refs, SnapshotRefSource::Launchpad), (std::set<std::wstring>{kChrome, kGoneApp, kGoneExe})) << "folders and #system are not apps";
    EXPECT_EQ(Keys(refs, SnapshotRefSource::Start), (std::set<std::wstring>{kChrome, kGoneApp, kGoneExe}));
    EXPECT_EQ(Keys(refs, SnapshotRefSource::Fence), (std::set<std::wstring>{L"D:\\Gone\\Projects", L"C:\\QQ\\QQ.exe", kGoneExe}))
        << "a managed fence's own folder is not checked, a .url has no file target";
    const auto store = std::ranges::find(refs, L"Store.App_xyz!App", &SnapshotRef::key);
    ASSERT_NE(store, refs.end());
    EXPECT_EQ(store->kind, SnapshotRefKind::Aumid);
    EXPECT_EQ(store->name, L"Store app");
}

TEST(SnapshotRefsTest, NamesIdsWithoutOne)
{
    EXPECT_EQ(SnapshotRefDisplayName(L"C:\\Program Files\\Gone\\gone.exe"), L"gone");
    EXPECT_EQ(SnapshotRefDisplayName(L"Microsoft.CommandPalette_8wekyb3d8bbwe!App"), L"Microsoft.CommandPalette");
    EXPECT_EQ(SnapshotRefDisplayName(L"Chrome"), L"Chrome");
}

TEST(SnapshotRefsTest, DropsWhatIsGoneAndListsFoldersLeftEmpty)
{
    const SnapshotContent sample = Sample();
    const SnapshotFiltered f = FilterSnapshot(sample, IsGone, false);

    Settings s;
    ASSERT_TRUE(Settings::FromJson(f.content.files.at(L"settings.json"), Settings{}, s));
    ASSERT_TRUE(s.pins);
    ASSERT_EQ(s.pins->size(), 2u);
    EXPECT_EQ((*s.pins)[0].name, L"Explorer");
    EXPECT_EQ((*s.pins)[1].name, L"Store app");

    LaunchpadLayout l;
    ASSERT_TRUE(ParseLaunchpadLayoutJson(f.content.files.at(L"launchpad.json"), l));
    EXPECT_EQ(l.order, (std::vector<std::wstring>{kChrome, L"folder:1", L"#system", L"folder:2"})) << "folders kept unless asked";
    ASSERT_EQ(l.folders.size(), 2u);
    EXPECT_EQ(l.folders[0].apps, std::vector<std::wstring>{kGoneExe}) << "a folder all gone is kept whole";
    EXPECT_EQ(l.folders[1].apps, std::vector<std::wstring>{kChrome}) << "one with an app left loses the rest";
    EXPECT_TRUE(l.categories[0].pinned.empty());
    ASSERT_EQ(l.categories[0].folders.size(), 1u);
    EXPECT_EQ(l.categories[0].folders[0].apps, std::vector<std::wstring>{kGoneApp});

    StartLayout st;
    ASSERT_TRUE(ParseStartLayoutJson(f.content.files.at(L"start.json"), st));
    ASSERT_EQ(st.tiles.size(), 2u);
    EXPECT_EQ(st.tiles[0].id, kChrome);
    ASSERT_EQ(st.tiles[1].apps.size(), 1u) << "kept whole";
    EXPECT_EQ(st.tiles[1].apps[0].id, kGoneApp);

    std::vector<Fence> fences;
    ASSERT_TRUE(ParseFencesJson(f.content.files.at(L"fences.json"), fences));
    ASSERT_EQ(fences.size(), 1u);
    EXPECT_EQ(fences[0].id, L"b2");
    ASSERT_EQ(f.content.shortcuts.size(), 2u);
    EXPECT_EQ(f.content.shortcuts[0].name, L"QQ.lnk");
    EXPECT_EQ(f.content.shortcuts[1].name, L"Site.url");

    EXPECT_EQ(f.content.files.at(L"widgets.json"), sample.files.at(L"widgets.json")) << "untouched";
    EXPECT_EQ(f.emptied, (std::vector<SnapshotEmptyFolder>{{SnapshotRefSource::Launchpad, L"folder:1", L"Work"},
                                                           {SnapshotRefSource::Launchpad, L"folder:3", L"Old"},
                                                           {SnapshotRefSource::Start, L"folder:1", L"Games"}}));
}

TEST(SnapshotRefsTest, DropsFoldersLeftEmptyWhenAsked)
{
    const SnapshotFiltered f = FilterSnapshot(Sample(), IsGone, true);
    LaunchpadLayout l;
    ASSERT_TRUE(ParseLaunchpadLayoutJson(f.content.files.at(L"launchpad.json"), l));
    EXPECT_EQ(l.order, (std::vector<std::wstring>{kChrome, L"#system", L"folder:2"}));
    ASSERT_EQ(l.folders.size(), 1u);
    EXPECT_EQ(l.folders[0].id, L"folder:2");
    EXPECT_TRUE(l.categories[0].folders.empty());
    EXPECT_EQ(l.categories[0].order, std::vector<std::wstring>{kChrome});
    StartLayout st;
    ASSERT_TRUE(ParseStartLayoutJson(f.content.files.at(L"start.json"), st));
    ASSERT_EQ(st.tiles.size(), 1u);
    EXPECT_EQ(f.emptied.size(), 3u) << "still listed";
}

TEST(SnapshotRefsTest, KeepsEverythingWhenNothingIsGone)
{
    const SnapshotContent sample = Sample();
    const SnapshotFiltered f = FilterSnapshot(sample, [](const SnapshotRef&) { return false; }, true);
    EXPECT_EQ(f.content.files, sample.files) << "not even written again";
    EXPECT_EQ(f.content.shortcuts, sample.shortcuts);
    EXPECT_TRUE(f.emptied.empty());
}

} // namespace
