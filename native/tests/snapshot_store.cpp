#include "snapshot_store.h"

#include "ui/fence_model.h"

#include <gtest/gtest.h>

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace vitro;

namespace {

namespace fs = std::filesystem;

struct DataDir {
    fs::path root, fence, mapped;

    explicit DataDir(const wchar_t* tag)
    {
        root = fs::temp_directory_path() / (std::wstring(L"vitro-snapshots-") + tag + L"-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(root, ec);
        fence = root / L"Fences" / L"Apps";
        mapped = root / L"Mine";
        fs::create_directories(fence);
        fs::create_directories(mapped);
    }
    ~DataDir()
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    DataDir(const DataDir&) = delete;
    DataDir& operator=(const DataDir&) = delete;
};

void Write(const fs::path& p, const std::string& text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string Read(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void MakeShortcut(const fs::path& at, const fs::path& target)
{
    winrt::com_ptr<IShellLinkW> link;
    ASSERT_HRESULT_SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put())));
    ASSERT_HRESULT_SUCCEEDED(link->SetPath(target.c_str()));
    ASSERT_HRESULT_SUCCEEDED(link.as<IPersistFile>()->Save(at.c_str(), TRUE));
}

// A data folder as Vitro leaves it: settings, widgets and fences (one managed, one mapped), no launchpad or start yet.
void Arrange(const DataDir& d)
{
    Write(d.root / L"settings.json", R"({"version":2,"bar":true})");
    Write(d.root / L"widgets.json", R"({"widgets":[]})");
    Write(d.root / L"stage.json", R"({"version":2})");
    Fence managed, mapped;
    managed.id = L"f1", managed.title = L"Apps", managed.folder = d.fence.wstring(), managed.managed = true;
    mapped.id = L"f2", mapped.title = L"Mine", mapped.folder = d.mapped.wstring(), mapped.managed = false;
    std::ofstream(d.root / L"fences.json", std::ios::binary) << winrt::to_string(SerializeFencesJson({managed, mapped}));
    Write(d.root / L"tool.exe", "MZ");
    MakeShortcut(d.fence / L"Tool.lnk", d.root / L"tool.exe");
    Write(d.fence / L"notes.txt", "the user's own file");
    Write(d.mapped / L"Other.lnk", "not ours");
}

TEST(SnapshotManifestTest, RoundTripsAndRefusesWhatWouldLeaveItsFolder)
{
    SnapshotInfo info;
    info.name = L"Before the trip";
    info.created = L"2026-12-14T21:30:00";
    info.settingsVersion = 2;
    info.files = {L"settings.json", L"fences.json"};
    info.shortcuts = {{L"f1", L"QQ.lnk", L"C:\\QQ\\QQ.exe"}};
    SnapshotInfo back;
    ASSERT_TRUE(ParseSnapshotManifest(SerializeSnapshotManifest(info), back));
    EXPECT_EQ(back, info);

    ASSERT_TRUE(ParseSnapshotManifest(LR"({"version":1,"files":["settings.json","..\\..\\evil.json","stage.json"],"shortcuts":[)"
                                      LR"({"fence":"..","name":"a.lnk"},{"fence":"f1","name":"x\\..\\b.lnk"},)"
                                      LR"({"fence":"f1","name":"run.exe"},{"fence":"f1","name":"ok.url"}]})",
                                      back));
    EXPECT_EQ(back.files, std::vector<std::wstring>{L"settings.json"});
    ASSERT_EQ(back.shortcuts.size(), 1u);
    EXPECT_EQ(back.shortcuts[0].name, L"ok.url");
    EXPECT_FALSE(ParseSnapshotManifest(L"{\"version\":99}", back)) << "a newer format";
    EXPECT_FALSE(ParseSnapshotManifest(L"nope", back));
}

TEST(SnapshotIdTest, OnlyTheStoresOwn)
{
    EXPECT_TRUE(IsSnapshotId(L"20261214-213000"));
    EXPECT_TRUE(IsSnapshotId(L"20261214-213000-2"));
    EXPECT_FALSE(IsSnapshotId(L"..\\..\\Windows"));
    EXPECT_FALSE(IsSnapshotId(L"import-1234"));
    EXPECT_FALSE(IsSnapshotId(L""));
}

TEST(SnapshotStoreTest, TakesTheFilesAndTheFencesShortcuts)
{
    DataDir d(L"take");
    Arrange(d);
    SnapshotStore store(d.root.wstring());
    const auto taken = store.Create(L"Mine", false);
    ASSERT_TRUE(taken);
    EXPECT_EQ(taken->files, (std::vector<std::wstring>{L"settings.json", L"widgets.json", L"fences.json"})) << "only what exists; stage.json is the machine's";
    EXPECT_EQ(taken->settingsVersion, 2);
    ASSERT_EQ(taken->shortcuts.size(), 1u) << "a fence's own files and a mapped fence's folder are the user's";
    EXPECT_EQ(taken->shortcuts[0].fence, L"f1");
    EXPECT_EQ(taken->shortcuts[0].name, L"Tool.lnk");
    EXPECT_TRUE(fs::equivalent(taken->shortcuts[0].target, d.root / L"tool.exe"));
    EXPECT_TRUE(fs::exists(store.ShortcutPath(taken->id, taken->shortcuts[0])));
    std::wstring text;
    ASSERT_TRUE(store.ReadFile(taken->id, L"settings.json", text));
    EXPECT_EQ(text, LR"({"version":2,"bar":true})");
    EXPECT_FALSE(store.ReadFile(taken->id, L"start.json", text));

    const auto found = store.Find(taken->id);
    ASSERT_TRUE(found);
    EXPECT_EQ(*found, *taken);
}

TEST(SnapshotStoreTest, ListsNewestFirstAndPrunesOnlyAutomaticOnes)
{
    DataDir d(L"prune");
    Arrange(d);
    SnapshotStore store(d.root.wstring());
    ASSERT_TRUE(store.Create(L"kept", false));
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(store.Create(L"", true));
    fs::create_directories(fs::path(store.Root()) / L"20990101-000000"); // unfinished: no manifest
    std::vector<SnapshotInfo> all = store.List();
    ASSERT_EQ(all.size(), 4u);
    EXPECT_TRUE(std::ranges::is_sorted(all, [](const SnapshotInfo& a, const SnapshotInfo& b) { return a.id > b.id; }));
    const std::wstring newestAuto = all.front().id;

    store.PruneAutomatic(1);
    all = store.List();
    ASSERT_EQ(all.size(), 2u);
    EXPECT_EQ(all[0].id, newestAuto);
    EXPECT_EQ(all[1].name, L"kept");

    EXPECT_TRUE(store.Delete(all[1].id));
    EXPECT_FALSE(store.Delete(L"..\\..\\Mine"));
    EXPECT_TRUE(fs::exists(d.mapped)) << "nothing outside the store";
    EXPECT_EQ(store.List().size(), 1u);
}

TEST(SnapshotStoreTest, AdoptsAnUnpackedSnapshotUnderANewId)
{
    DataDir d(L"adopt");
    Arrange(d);
    SnapshotStore store(d.root.wstring());
    const auto taken = store.Create(L"exported", true);
    ASSERT_TRUE(taken);
    const fs::path unpacked = fs::path(store.Root()) / L"import-1";
    fs::copy(store.Folder(taken->id), unpacked, fs::copy_options::recursive);
    Write(unpacked / L"payload.exe", "MZ"); // not in the manifest: dropped
    ASSERT_TRUE(store.Delete(taken->id));

    const auto adopted = store.Adopt(unpacked.wstring());
    ASSERT_TRUE(adopted);
    EXPECT_FALSE(adopted->automatic) << "imported by the user: kept";
    EXPECT_EQ(adopted->files, taken->files);
    EXPECT_EQ(adopted->shortcuts, taken->shortcuts);
    EXPECT_FALSE(fs::exists(unpacked));
    EXPECT_FALSE(fs::exists(fs::path(store.Folder(adopted->id)) / L"payload.exe"));
    EXPECT_EQ(Read(fs::path(store.Folder(adopted->id)) / L"widgets.json"), R"({"widgets":[]})");

    const fs::path outside = d.root / L"elsewhere";
    fs::copy(store.Folder(adopted->id), outside, fs::copy_options::recursive);
    EXPECT_FALSE(store.Adopt(outside.wstring())) << "only a folder inside the store";
    EXPECT_FALSE(store.Adopt(store.Folder(adopted->id))) << "never one of its snapshots";
    EXPECT_TRUE(fs::exists(store.Folder(adopted->id)));
}

} // namespace
