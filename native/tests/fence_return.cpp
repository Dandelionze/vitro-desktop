#include "shell/fence_return.h"

#include <gtest/gtest.h>

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace vitro;

namespace {

namespace fs = std::filesystem;

// A Desktop, a public Desktop, two fence folders and a data folder, all under one temporary root.
struct Sandbox {
    fs::path root, desktop, publicDesktop, fenceA, fenceB, data;

    explicit Sandbox(const wchar_t* tag)
    {
        root = fs::temp_directory_path() / (std::wstring(L"vitro-fence-return-") + tag + L"-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(root, ec);
        desktop = root / L"Desktop", publicDesktop = root / L"Public", fenceA = root / L"Fences" / L"Apps", fenceB = root / L"Fences" / L"Work",
        data = root / L"Data";
        for (const fs::path& p : {desktop, publicDesktop, fenceA, fenceB, data})
            fs::create_directories(p);
    }
    ~Sandbox()
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;

    FenceReturnPaths Paths() const
    {
        return {desktop.wstring(), publicDesktop.wstring(), (data / L"fence-return.json").wstring(), (data / L"fences-holding").wstring()};
    }
};

void Touch(const fs::path& p, const std::string& text = "x") { std::ofstream(p, std::ios::binary) << text; }

std::string Read(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::set<std::wstring> Names(const fs::path& dir)
{
    std::set<std::wstring> out;
    for (const auto& e : fs::directory_iterator(dir))
        out.insert(e.path().filename().wstring());
    return out;
}

std::set<std::wstring> NamesOf(std::initializer_list<const wchar_t*> names) { return {names.begin(), names.end()}; }

// ---- pure ----

TEST(FenceReturnModeTest, MovesOnOneVolumeAndSmallFilesAcross)
{
    EXPECT_EQ(FenceReturnModeFor(false, 10ull << 30, true), FenceReturnMode::Move) << "a rename, whatever the size";
    EXPECT_EQ(FenceReturnModeFor(true, 0, true), FenceReturnMode::Move);
    EXPECT_EQ(FenceReturnModeFor(false, 2048, false), FenceReturnMode::Move) << "a shortcut file is copied across";
    EXPECT_EQ(FenceReturnModeFor(false, kFenceReturnCopyMaxBytes, false), FenceReturnMode::Move);
    EXPECT_EQ(FenceReturnModeFor(false, kFenceReturnCopyMaxBytes + 1, false), FenceReturnMode::Shortcut);
    EXPECT_EQ(FenceReturnModeFor(true, 0, false), FenceReturnMode::Shortcut) << "a folder is never copied across";
}

TEST(FenceReturnNameTest, NumbersATakenName)
{
    std::set<std::wstring> taken{L"QQ.lnk", L"QQ (2).lnk", L"Notes", L"archive.tar.gz"};
    const auto isTaken = [&](const std::wstring& n) { return taken.contains(n); };
    EXPECT_EQ(FreeDesktopName(L"Chrome.lnk", false, isTaken), L"Chrome.lnk");
    EXPECT_EQ(FreeDesktopName(L"QQ.lnk", false, isTaken), L"QQ (3).lnk");
    EXPECT_EQ(FreeDesktopName(L"Notes", true, isTaken), L"Notes (2)");
    EXPECT_EQ(FreeDesktopName(L"archive.tar.gz", false, isTaken), L"archive.tar (2).gz");
    taken.insert(L"v1.2");
    EXPECT_EQ(FreeDesktopName(L"v1.2", true, isTaken), L"v1.2 (2)") << "a folder's dot is part of its name";
    taken.insert(L".env");
    EXPECT_EQ(FreeDesktopName(L".env", false, isTaken), L".env (2)") << "a leading dot is no extension";
}

TEST(FenceReturnJsonTest, RoundTripsAndDropsIncompleteEntries)
{
    const std::vector<FenceReturnItem> items{{L"C:\\F\\Apps", L"QQ.lnk", L"C:\\D\\QQ (2).lnk", false},
                                             {L"C:\\F\\Work", L"big.iso", L"D:\\D\\big.iso.lnk", true}};
    std::vector<FenceReturnItem> back;
    ASSERT_TRUE(ParseFenceReturnJson(SerializeFenceReturnJson(items), back));
    EXPECT_EQ(back, items);

    ASSERT_TRUE(ParseFenceReturnJson(LR"({"items":[{"folder":"C:\\F","name":"a"},{"folder":"C:\\F","name":"b","desktop":"C:\\D\\b"},3]})", back));
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].name, L"b");
    EXPECT_FALSE(ParseFenceReturnJson(L"{\"fences\":[]}", back));
    EXPECT_TRUE(back.empty());
    EXPECT_FALSE(ParseFenceReturnJson(L"not json", back));
}

// ---- the file system ----

TEST(FenceReturnFilesTest, ReturnsAndStowsUnderTheirOwnNames)
{
    Sandbox box(L"round");
    Touch(box.fenceA / L"QQ.lnk", "qq");
    Touch(box.fenceA / L"Notes.txt", "notes");
    fs::create_directories(box.fenceB / L"Project");
    Touch(box.fenceB / L"Project" / L"readme.md", "inside");
    Touch(box.fenceB / L"desktop.ini");
    SetFileAttributesW((box.fenceB / L"desktop.ini").c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    Touch(box.desktop / L"QQ.lnk", "the user's own"); // the same name stands on the Desktop already
    Touch(box.publicDesktop / L"Notes.txt");          // and on the public Desktop, shown beside it
    const FenceReturnPaths paths = box.Paths();
    StowFenceItems(paths); // the fences come: nothing listed, the mark set
    ASSERT_TRUE(FencesHolding(paths));

    EXPECT_EQ(ReturnFenceItems({box.fenceA.wstring(), box.fenceB.wstring()}, paths), 3u);
    EXPECT_FALSE(FencesHolding(paths));
    EXPECT_EQ(Names(box.desktop), NamesOf({L"QQ.lnk", L"QQ (2).lnk", L"Notes (2).txt", L"Project"}));
    EXPECT_EQ(Read(box.desktop / L"QQ.lnk"), "the user's own") << "never overwritten";
    EXPECT_EQ(Read(box.desktop / L"QQ (2).lnk"), "qq");
    EXPECT_EQ(Read(box.desktop / L"Project" / L"readme.md"), "inside");
    EXPECT_TRUE(Names(box.fenceA).empty());
    EXPECT_EQ(Names(box.fenceB), NamesOf({L"desktop.ini"})) << "what Windows keeps hidden stays";

    EXPECT_EQ(StowFenceItems(paths), 3u);
    EXPECT_TRUE(FencesHolding(paths));
    EXPECT_EQ(Names(box.fenceA), NamesOf({L"QQ.lnk", L"Notes.txt"}));
    EXPECT_EQ(Read(box.fenceA / L"QQ.lnk"), "qq");
    EXPECT_EQ(Names(box.fenceB), NamesOf({L"desktop.ini", L"Project"}));
    EXPECT_EQ(Names(box.desktop), NamesOf({L"QQ.lnk"}));
    EXPECT_FALSE(fs::exists(paths.list)) << "all back: no list left";
}

TEST(FenceReturnFilesTest, TheUsersChangesMeanwhileWin)
{
    Sandbox box(L"changes");
    Touch(box.fenceA / L"Deleted.lnk");
    Touch(box.fenceA / L"Renamed.lnk");
    Touch(box.fenceA / L"Kept.lnk", "kept");
    Touch(box.fenceB / L"Orphan.lnk");
    const FenceReturnPaths paths = box.Paths();
    ASSERT_EQ(ReturnFenceItems({box.fenceA.wstring(), box.fenceB.wstring()}, paths), 4u);

    fs::remove(box.desktop / L"Deleted.lnk");
    fs::rename(box.desktop / L"Renamed.lnk", box.desktop / L"Mine now.lnk");
    Touch(box.fenceA / L"Kept.lnk", "new in the fence"); // the name taken in the fence meanwhile
    fs::remove_all(box.fenceB);                          // the fence's folder gone

    EXPECT_EQ(StowFenceItems(paths), 0u);
    EXPECT_EQ(Names(box.desktop), NamesOf({L"Mine now.lnk", L"Kept.lnk", L"Orphan.lnk"})) << "left where the user has them";
    EXPECT_EQ(Read(box.fenceA / L"Kept.lnk"), "new in the fence");
    EXPECT_FALSE(fs::exists(paths.list));
}

TEST(FenceReturnFilesTest, ReturningAgainKeepsWhatIsStillOut)
{
    Sandbox box(L"again");
    Touch(box.fenceA / L"First.lnk");
    const FenceReturnPaths paths = box.Paths();
    ASSERT_EQ(ReturnFenceItems({box.fenceA.wstring()}, paths), 1u);
    Touch(box.fenceA / L"Second.lnk"); // fences off, then items again without a stow (a copy that ended early)
    ASSERT_EQ(ReturnFenceItems({box.fenceA.wstring()}, paths), 1u);
    EXPECT_EQ(StowFenceItems(paths), 2u) << "both lists' items come back";
    EXPECT_EQ(Names(box.fenceA), NamesOf({L"First.lnk", L"Second.lnk"}));
}

TEST(FenceReturnFilesTest, RemovesOnlyItsOwnShortcuts)
{
    Sandbox box(L"shortcut");
    Touch(box.fenceA / L"big.iso");
    const fs::path ours = box.desktop / L"big.iso.lnk", theirs = box.desktop / L"other.lnk";
    {
        winrt::com_ptr<IShellLinkW> link;
        ASSERT_HRESULT_SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put())));
        ASSERT_HRESULT_SUCCEEDED(link->SetPath((box.fenceA / L"big.iso").c_str()));
        ASSERT_HRESULT_SUCCEEDED(link.as<IPersistFile>()->Save(ours.c_str(), TRUE));
        ASSERT_HRESULT_SUCCEEDED(link->SetPath((box.root / L"elsewhere.iso").c_str()));
        ASSERT_HRESULT_SUCCEEDED(link.as<IPersistFile>()->Save(theirs.c_str(), TRUE));
    }
    const FenceReturnPaths paths = box.Paths();
    std::ofstream(paths.list, std::ios::binary) << winrt::to_string(
        SerializeFenceReturnJson({{box.fenceA.wstring(), L"big.iso", ours.wstring(), true}, {box.fenceA.wstring(), L"big.iso", theirs.wstring(), true}}));
    EXPECT_EQ(StowFenceItems(paths), 1u);
    EXPECT_FALSE(fs::exists(ours));
    EXPECT_TRUE(fs::exists(theirs)) << "a shortcut to something else is the user's";
    EXPECT_TRUE(fs::exists(box.fenceA / L"big.iso"));
}

} // namespace
