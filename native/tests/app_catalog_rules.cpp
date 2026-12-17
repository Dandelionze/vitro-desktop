#include "shell/app_catalog.h"
#include "shell/app_catalog_rules.h"
#include "shell/shell_icon.h"
#include "shell/task_model.h"

#include <gtest/gtest.h>

#include <vector>

namespace {

TEST(AppCatalogRulesTest, WordBoundaryFilters)
{
    const vitro::CatalogApp goodHelper{L"Quick Helper", L"C:\\Programs\\QuickHelper.lnk", L"", L"C:\\Program Files\\QuickHelper\\helper.exe", L"", 0, false};
    EXPECT_TRUE(vitro::AppCatalog::IsLaunchable(goodHelper)) << "English app containing 'Helper' must stay launchable";

    const vitro::CatalogApp genuineHelp{L"Foo Help", L"C:\\Programs\\FooHelp.lnk", L"", L"C:\\Program Files\\Foo\\foo.exe", L"", 0, false};
    EXPECT_FALSE(vitro::AppCatalog::IsLaunchable(genuineHelp)) << "genuine Help shortcut must still be excluded";

    const vitro::CatalogApp readMe{L"Read Me", L"C:\\Programs\\ReadMe.lnk", L"", L"C:\\Program Files\\Foo\\foo.exe", L"", 0, false};
    EXPECT_FALSE(vitro::AppCatalog::IsLaunchable(readMe)) << "'Read Me' shortcut must still be excluded";

    EXPECT_FALSE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"C:\\Program Files\\JetBrains\\IntelliJ IDEA")))
        << "maker word boundary must not match 'intel' inside 'IntelliJ'";
    EXPECT_FALSE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"3D Modeller Studio"))) << "maker word boundary must not match 'dell' inside 'Modeller'";
    EXPECT_TRUE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"Intel Graphics Command Center"))) << "maker word boundary must match standalone 'Intel'";
    EXPECT_TRUE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"Dell SupportAssist"))) << "maker word boundary must match standalone 'Dell'";
    EXPECT_TRUE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"ASUSTeK Computer Inc."))) << "maker word boundary must match ASUSTeK";
    EXPECT_TRUE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"Advanced Micro Devices, Inc."))) << "maker word boundary must match AMD";
    EXPECT_FALSE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"PHPStorm"))) << "maker 'hp' must not match inside 'PHPStorm'";
    EXPECT_FALSE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"MSIX Packaging Tool"))) << "maker 'msi' must not match inside 'MSIX'";
    EXPECT_FALSE(vitro::CatalogByMaker(vitro::FoldCatalogText(L"Lambda Studio"))) << "maker 'amd' must not match inside 'Lambda'";

    const vitro::CatalogApp batApp{L"WNG Script", L"C:\\Start\\WNG.lnk", L"", L"C:\\Program Files\\ZTE\\WNG\\start.bat", L"", 0, false};
    const vitro::CatalogApp jarApp{L"Java Tool", L"C:\\Start\\JavaTool.lnk", L"", L"C:\\Tools\\tool.jar", L"", 0, false};
    const vitro::CatalogApp clickOnce{L"ClickOnce App", L"C:\\Start\\App.appref-ms", L"", L"C:\\Start\\App.appref-ms", L"", 0, false};
    EXPECT_TRUE(vitro::AppCatalog::IsLaunchable(batApp) && vitro::AppCatalog::IsLaunchable(jarApp) && vitro::AppCatalog::IsLaunchable(clickOnce))
        << "script, jar, and ClickOnce app shortcuts stay launchable";

    EXPECT_TRUE(vitro::IsStartupStartFolder(L"startup") && vitro::IsStartupStartFolder(L"启动")) << "Startup folder detected separately";
    EXPECT_FALSE(vitro::IsSystemStartFolder(L"startup")) << "Startup folder must not mark user apps as system apps";
    EXPECT_TRUE(vitro::IsSystemStartFolder(L"windows accessories") && vitro::IsSystemStartFolder(L"windows 管理工具") &&
                vitro::IsToolStartFolder(L"microsoft office 工具"))
        << "Windows and Office localized utility folders stay in system folder sets";

    EXPECT_TRUE(vitro::IsVisualStudioInstallerApp(L"microsoft.visualstudio.installer", L"") &&
                vitro::IsVisualStudioInstallerApp(L"custom.id", L"c:\\program files (x86)\\microsoft visual studio\\installer\\setup.exe") &&
                !vitro::IsVisualStudioInstallerApp(L"devenv", L"c:\\program files\\microsoft visual studio\\2022\\common7\\ide\\devenv.exe"))
        << "Visual Studio Installer routes to system apps without catching Visual Studio IDE";

    EXPECT_TRUE(vitro::IsBuiltInMicrosoftApp(L"microsoft.windowsnotepad_8wekyb3d8bbwe!app", L"") &&
                vitro::IsBuiltInMicrosoftApp(L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", L"") &&
                vitro::IsBuiltInMicrosoftApp(L"msedge", L"") && vitro::IsBuiltInMicrosoftApp(L"custom", L"microsoft.skydrive.desktop") &&
                !vitro::IsBuiltInMicrosoftApp(L"microsoft.office.winword.exe.15", L"") && !vitro::IsBuiltInMicrosoftApp(L"chrome", L""))
        << "built-in Microsoft utility/inbox apps group separately from third-party and Office desktop apps";
}

TEST(AppCatalogRulesTest, StartMenuShortcutMergeAndDedup)
{
    std::vector<vitro::CatalogApp> apps{
        {L"Browser App A", L"MSEdge", L"MSEdge", L"C:\\Program Files\\Edge\\msedge.exe", L"--app-id=aaa", 0, false},
        {L"Existing Tool", L"C:\\Existing\\Tool.lnk", L"", L"C:\\Program Files\\Tool\\tool.exe", L"", 0, false},
        {L"Chat WebApp", L"C:\\Start\\ChatWeb.lnk", L"", L"C:\\Program Files\\Chrome\\chrome.exe", L"--app-id=chat --source-shortcut-location=start-menu", 0,
         false},
    };
    const std::vector<vitro::CatalogApp> shortcuts{
        // Missing electron app from Start Menu Programs -> should be merged.
        {L"lx-music-desktop", L"C:\\Start\\lx-music-desktop.lnk", L"org.lxmusic.desktop", L"C:\\Users\\u\\AppData\\Local\\Programs\\lx-music\\lx-music.exe",
         L"", 100, false},
        // Same target + same args as Existing Tool -> duplicate, skip.
        {L"Existing Tool Duplicate", L"C:\\Start\\Tool.lnk", L"", L"c:/program files/tool/tool.exe", L"  ", 100, false},
        // Desktop copy with --source-shortcut-location=desktop -> duplicate, skip.
        {L"Chat WebApp", L"C:\\Desktop\\ChatWeb.lnk", L"", L"C:\\Program Files\\Chrome\\chrome.exe", L"--app-id=chat --source-shortcut-location=desktop", 200,
         false},
        // Same target exe, different --app-id argument -> keep distinct entry.
        {L"Browser App B", L"C:\\Start\\AppB.lnk", L"", L"C:\\Program Files\\Edge\\msedge.exe", L"--app-id=bbb", 100, false},
        // Same AUMID -> duplicate, skip.
        {L"Edge Alias", L"C:\\Start\\EdgeAlias.lnk", L"msedge", L"C:\\Other\\edge.exe", L"", 100, false},
        // Non-launchable help shortcut -> skip.
        {L"Product Help", L"C:\\Start\\Help.lnk", L"", L"C:\\Program Files\\Tool\\help.exe", L"", 100, false},
    };

    const bool added = vitro::MergeStartMenuShortcuts(apps, shortcuts, &vitro::AppCatalog::IsLaunchable);
    EXPECT_TRUE(added) << "MergeStartMenuShortcuts must report added shortcuts";
    ASSERT_EQ(apps.size(), 5u) << "expected 2 merged entries (lx-music-desktop + Browser App B), total 5";
    EXPECT_EQ(apps[3].name, L"lx-music-desktop") << "merged entries must preserve display names and distinct args";
    EXPECT_EQ(apps[4].name, L"Browser App B") << "merged entries must preserve display names and distinct args";
}

TEST(AppCatalogRulesTest, PinIdentityAndEmbeddedIcons)
{
    // #156: AppCatalog::PinFor preserves aumid alongside desktop exe target/args.
    const vitro::CatalogApp hybridApp{L"Hybrid App", L"Contoso.Hybrid_8wekyb3d8bbwe!App", L"Contoso.Hybrid_8wekyb3d8bbwe!App",
                                      L"C:\\Program Files\\Contoso\\hybrid.exe", L"--mode=dock"};
    const vitro::PinnedApp hybridPin = vitro::AppCatalog::PinFor(hybridApp);
    EXPECT_TRUE(hybridPin.name == L"Hybrid App" && hybridPin.path == L"C:\\Program Files\\Contoso\\hybrid.exe" && hybridPin.args == L"--mode=dock" &&
                hybridPin.aumid == L"Contoso.Hybrid_8wekyb3d8bbwe!App")
        << "#156: AppCatalog::PinFor preserves aumid with exe target";

    const vitro::CatalogApp inferredAumid{L"Store Hybrid", L"Vendor.Pkg_1234!App", L"", L"C:\\Program Files\\Vendor\\app.exe", L""};
    const vitro::PinnedApp inferredPin = vitro::AppCatalog::PinFor(inferredAumid);
    EXPECT_TRUE(inferredPin.path == L"C:\\Program Files\\Vendor\\app.exe" && inferredPin.aumid == L"Vendor.Pkg_1234!App")
        << "#156: AppCatalog::PinFor keeps AppsFolder AUMID when app.aumid is empty";

    const vitro::CatalogApp desktopOnly{L"Tool", L"C:\\Start\\Tool.lnk", L"", L"C:\\Tools\\tool.exe", L""};
    const vitro::PinnedApp desktopPin = vitro::AppCatalog::PinFor(desktopOnly);
    EXPECT_TRUE(desktopPin.path == L"C:\\Tools\\tool.exe" && desktopPin.aumid.empty())
        << "#156: AppCatalog::PinFor leaves aumid empty for plain desktop shortcut";

    const vitro::CatalogApp packagedOnly{L"Settings", L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", L"", L"", L""};
    const vitro::PinnedApp packagedPin = vitro::AppCatalog::PinFor(packagedOnly);
    EXPECT_TRUE(packagedPin.path.empty() && packagedPin.aumid == L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel")
        << "#156: AppCatalog::PinFor pins packaged app by AUMID";

    // ResolveTaskPin preserves AUMID-first key and path target.
    const vitro::detail::TaskPin resolvedHybrid = vitro::detail::ResolveTaskPin(hybridPin);
    EXPECT_TRUE(resolvedHybrid.aumid == L"Contoso.Hybrid_8wekyb3d8bbwe!App" && resolvedHybrid.key == L"contoso.hybrid_8wekyb3d8bbwe!app" &&
                resolvedHybrid.target == L"c:\\program files\\contoso\\hybrid.exe")
        << "#156: ResolveTaskPin resolves hybrid pin key from preserved aumid";

    const vitro::detail::TaskPin resolvedWeb = vitro::detail::ResolveTaskPin(vitro::PinnedApp{L"Web", L"C:\\Edge\\msedge.exe", L"--app-id=abc", L""});
    EXPECT_TRUE(resolvedWeb.specific && resolvedWeb.key == L"c:\\edge\\msedge.exe") << "#156: ResolveTaskPin marks --app-id pin as specific";

    // HasEmbeddedExeIcon handles empty/missing paths and expands %SystemRoot%.
    EXPECT_FALSE(vitro::HasEmbeddedExeIcon(L"")) << "HasEmbeddedExeIcon rejects empty path";
    EXPECT_FALSE(vitro::HasEmbeddedExeIcon(L"C:\\NonExistent\\missing_binary_12345.exe")) << "HasEmbeddedExeIcon rejects missing path";
    EXPECT_TRUE(vitro::HasEmbeddedExeIcon(L"%SystemRoot%\\explorer.exe")) << "HasEmbeddedExeIcon finds embedded icons in explorer.exe";
}

TEST(AppCatalogRulesTest, LaunchWorkingDirectorySpec)
{
    EXPECT_EQ(vitro::CatalogParentDir(L"E:\\ComfyUI-aki-v3\\launcher.exe"), L"E:\\ComfyUI-aki-v3")
        << "#247: CatalogParentDir extracts folder from drive exe path";
    EXPECT_EQ(vitro::CatalogParentDir(L"C:\\launcher.exe"), L"C:\\") << "#247: CatalogParentDir preserves drive root trailing backslash";

    const vitro::CatalogApp portableExe{L"Launcher", L"E:\\ComfyUI-aki-v3\\launcher.exe", L"", L"E:\\ComfyUI-aki-v3\\launcher.exe", L"--fast"};
    const vitro::CatalogLaunchSpec exeSpec = vitro::BuildCatalogLaunchSpec(portableExe);
    EXPECT_TRUE(exeSpec.isExecutable && exeSpec.target == L"E:\\ComfyUI-aki-v3\\launcher.exe" && exeSpec.parameters == L"--fast" &&
                exeSpec.workingDirectory == L"E:\\ComfyUI-aki-v3")
        << "#247: AppsFolder portable exe defaults workingDirectory to its containing folder";

    vitro::CatalogApp customDirExe = portableExe;
    customDirExe.workDir = L"E:\\ComfyUI-aki-v3\\runtime";
    const vitro::CatalogLaunchSpec customSpec = vitro::BuildCatalogLaunchSpec(customDirExe);
    EXPECT_EQ(customSpec.workingDirectory, L"E:\\ComfyUI-aki-v3\\runtime") << "#247: shortcut workDir overrides exe parent directory";

    const vitro::CatalogApp lnkWithWorkDir{L"Portable", L"C:\\Start\\Portable.lnk", L"", L"D:\\Apps\\Tool\\tool.exe", L"", 0, false, false, L"D:\\Apps\\Data"};
    const vitro::CatalogLaunchSpec lnkSpec = vitro::BuildCatalogLaunchSpec(lnkWithWorkDir);
    EXPECT_TRUE(lnkSpec.isShortcut && lnkSpec.workingDirectory == L"D:\\Apps\\Data") << "#247: shortcut keeps explicit workDir";

    const vitro::CatalogApp lnkNoWorkDir{L"Portable", L"C:\\Start\\Portable.lnk", L"", L"D:\\Apps\\Tool\\tool.exe", L""};
    const vitro::CatalogLaunchSpec lnkFallback = vitro::BuildCatalogLaunchSpec(lnkNoWorkDir);
    EXPECT_TRUE(lnkFallback.isShortcut && lnkFallback.workingDirectory == L"D:\\Apps\\Tool")
        << "#247: shortcut without explicit workDir falls back to target folder";

    const vitro::CatalogApp packaged{L"Settings", L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", L"", L"", L""};
    const vitro::CatalogLaunchSpec pkgSpec = vitro::BuildCatalogLaunchSpec(packaged);
    EXPECT_TRUE(!pkgSpec.isShortcut && !pkgSpec.isExecutable && !pkgSpec.isUri && pkgSpec.workingDirectory.empty())
        << "#247: packaged AUMID app stays AppUserModelId with empty workingDirectory";

    const vitro::CatalogApp lnkCustomWorkDir{L"Portable", L"C:\\Start\\Portable.lnk", L"", L"D:\\Apps\\Tool\\tool.exe", L"--admin", 0, false,
                                             false,       L"D:\\Apps\\Data"};
    const vitro::CatalogLaunchSpec adminExistingWorkDir = vitro::BuildCatalogAdminLaunchSpec(lnkCustomWorkDir, true);
    EXPECT_TRUE(adminExistingWorkDir.isShortcut && !adminExistingWorkDir.isExecutable && adminExistingWorkDir.target == L"C:\\Start\\Portable.lnk" &&
                adminExistingWorkDir.parameters.empty() && adminExistingWorkDir.workingDirectory == L"D:\\Apps\\Data")
        << "BuildCatalogAdminLaunchSpec keeps existing .lnk and explicit workDir";

    const vitro::CatalogApp lnkTargetFallback{L"Portable", L"C:\\Start\\Portable.lnk", L"", L"D:\\Apps\\Tool\\tool.exe", L"--admin"};
    const vitro::CatalogLaunchSpec adminExistingTargetDir = vitro::BuildCatalogAdminLaunchSpec(lnkTargetFallback, true);
    EXPECT_TRUE(adminExistingTargetDir.isShortcut && adminExistingTargetDir.target == L"C:\\Start\\Portable.lnk" && adminExistingTargetDir.parameters.empty() &&
                adminExistingTargetDir.workingDirectory == L"D:\\Apps\\Tool")
        << "BuildCatalogAdminLaunchSpec falls back to target parent dir for existing .lnk without workDir";

    const vitro::CatalogLaunchSpec adminMissingLink = vitro::BuildCatalogAdminLaunchSpec(lnkTargetFallback, false);
    EXPECT_TRUE(!adminMissingLink.isShortcut && adminMissingLink.isExecutable && adminMissingLink.target == L"D:\\Apps\\Tool\\tool.exe" &&
                adminMissingLink.parameters == L"--admin" && adminMissingLink.workingDirectory == L"D:\\Apps\\Tool")
        << "BuildCatalogAdminLaunchSpec falls back to app.target + app.args + ParentDirectoryPath(app.target) when .lnk is missing";

    const vitro::CatalogLaunchSpec adminMissingLinkWorkDir = vitro::BuildCatalogAdminLaunchSpec(lnkCustomWorkDir, false);
    EXPECT_TRUE(adminMissingLinkWorkDir.isExecutable && adminMissingLinkWorkDir.target == L"D:\\Apps\\Tool\\tool.exe" &&
                adminMissingLinkWorkDir.parameters == L"--admin" && adminMissingLinkWorkDir.workingDirectory == L"D:\\Apps\\Data")
        << "BuildCatalogAdminLaunchSpec preserves workDir when .lnk is missing";

    const vitro::CatalogLaunchSpec adminPackagedEmpty = vitro::BuildCatalogAdminLaunchSpec(packaged, false);
    EXPECT_TRUE(adminPackagedEmpty.target.empty() && !adminPackagedEmpty.isShortcut && !adminPackagedEmpty.isExecutable)
        << "BuildCatalogAdminLaunchSpec returns empty target for packaged AUMID without exe target";
}

TEST(AppCatalogRulesTest, StartLayoutCacheRoundTripAndValidation)
{
    const FILETIME stamp11{0x12345678u, 0x01DB9000u};
    const FILETIME stamp10{0x89ABCDEFu, 0x01D81234u};
    const std::wstring win11Payload = L"{\n  \"pinnedList\": [{\"packagedAppId\": \"App!Id\"}]\n}";
    const std::wstring win10Payload = L"<LayoutModificationTemplate>\n  <DefaultLayoutOverride />\n</LayoutModificationTemplate>";

    const std::wstring cached11 = vitro::SerializeStartLayoutCache(true, stamp11, win11Payload);
    std::wstring parsed;
    EXPECT_TRUE(vitro::ParseStartLayoutCache(cached11, true, stamp11, parsed)) << "#339: Win11 start layout cache round-trip must succeed";
    EXPECT_EQ(parsed, win11Payload);

    const std::wstring cached10 = vitro::SerializeStartLayoutCache(false, stamp10, win10Payload);
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(cached10, false, stamp10, parsed)) << "#339: Win10 start layout cache round-trip must succeed";
    EXPECT_EQ(parsed, win10Payload);

    // Optional CRLF on header line is tolerated while preserving payload.
    const std::wstring crlfCached =
        L"vitro-start-layout-v1|1|" + std::to_wstring(stamp11.dwHighDateTime) + L"|" + std::to_wstring(stamp11.dwLowDateTime) + L"\r\n" + win11Payload;
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(crlfCached, true, stamp11, parsed));
    EXPECT_EQ(parsed, win11Payload);

    // Header version / prefix mismatch.
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v2|1|1|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"bad-prefix|1|1|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1|1", true, FILETIME{1, 1}, parsed));

    // Win11 vs Win10 flag mismatch.
    EXPECT_FALSE(vitro::ParseStartLayoutCache(cached11, false, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(cached10, true, stamp10, parsed));

    // Timestamp mismatch (dwHighDateTime / dwLowDateTime).
    EXPECT_FALSE(vitro::ParseStartLayoutCache(cached11, true, FILETIME{stamp11.dwLowDateTime, stamp11.dwHighDateTime + 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(cached11, true, FILETIME{stamp11.dwLowDateTime + 1, stamp11.dwHighDateTime}, parsed));

    // Missing sentinel or empty payload.
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L""), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"other\": []}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, L"<OtherRoot />"), false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, win10Payload), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, win11Payload), false, stamp10, parsed));

    // Corrupted / non-numeric / partial-junk header fields.
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|2|1|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|01|1|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|abc|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1x|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1|1x\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1|-1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1||1\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1|1|extra\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|4294967296|1\n" + win11Payload, true, FILETIME{1, 0}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1|1|1\r\r\n" + win11Payload, true, FILETIME{1, 1}, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(L"vitro-start-layout-v1|1\r|1|1\n" + win11Payload, true, FILETIME{1, 1}, parsed));

    // Complete document validation for cached Win11 JSON and Win10 XML layouts.
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[]}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\""), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":["), true, stamp11, parsed));
    EXPECT_FALSE(
        vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[{\"desktopAppId\":\"a\"}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":123}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[garbage]}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[1,]}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[\"bad\\xescape\"]}"), true, stamp11, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(true, stamp11, L"{\"pinnedList\":[]}{}"), true, stamp11, parsed));

    const std::wstring emptyWin10Xml =
        L"<LayoutModificationTemplate xmlns=\"http://schemas.microsoft.com/Start/2014/LayoutModification\"></LayoutModificationTemplate>";
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, emptyWin10Xml), false, stamp10, parsed));
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate/>"), false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate><DefaultLayoutOverride>"), false,
                                              stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate><Group></LayoutModificationTemplate>"), false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate><Group></Other></LayoutModificationTemplate>"), false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate attr=\"unclosed></LayoutModificationTemplate>"), false, stamp10,
        parsed));
    EXPECT_FALSE(
        vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate/><Extra/>"), false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate"), false, stamp10, parsed));

    const std::wstring validWin10WithGroups =
        L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!-- ok -->\n"
        L"<LayoutModificationTemplate xmlns:defaultlayout=\"http://schemas.microsoft.com/Start/2014/FullDefaultLayout\" "
        L"xmlns:start=\"http://schemas.microsoft.com/Start/2014/StartLayout\">\n"
        L"  <DefaultLayoutOverride><StartLayoutCollection><defaultlayout:StartLayout GroupCellWidth=\"6\">\n"
        L"    <start:Group Name=\"Apps\"><start:DesktopApplicationTile Size=\"2x2\" Column=\"0\" Row=\"0\" DesktopApplicationLinkPath=\"%APPDATA%\\x.lnk\"/></start:Group>\n"
        L"  </defaultlayout:StartLayout></StartLayoutCollection></DefaultLayoutOverride>\n"
        L"</LayoutModificationTemplate>";
    parsed.clear();
    EXPECT_TRUE(vitro::ParseStartLayoutCache(vitro::SerializeStartLayoutCache(false, stamp10, validWin10WithGroups), false, stamp10, parsed));

    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10,
                                         L"<LayoutModificationTemplate xmlns:start=\"http://schemas.microsoft.com/Start/2014/StartLayout\">"
                                         L"<start:DesktopApplicationTile DesktopApplicationLinkPath=\"a.lnk\" DesktopApplicationLinkPath=\"b.lnk\"/>"
                                         L"</LayoutModificationTemplate>"),
        false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10,
                                         L"<LayoutModificationTemplate xmlns:start=\"http://schemas.microsoft.com/Start/2014/StartLayout\">"
                                         L"<start:Group Name=\"A & B\"/></LayoutModificationTemplate>"),
        false, stamp10, parsed));
    EXPECT_FALSE(vitro::ParseStartLayoutCache(
        vitro::SerializeStartLayoutCache(false, stamp10, L"<LayoutModificationTemplate>A & B</LayoutModificationTemplate>"), false, stamp10, parsed));
}

} // namespace
