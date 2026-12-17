#include "app_runtime.h"

#include "app_launch.h"
#include "app_menus.h"
#include "extras_host.h"
#include "localization.h"
#include "log.h"
#include "settings_server.h"
#include "shell/app_catalog.h"
#include "shell/app_menu_hider.h"
#include "shell/app_menu_source.h"
#include "shell/messengers.h"
#include "shell/shell_launch.h"
#include "shell/task_model.h"
#include "shell/tray_model.h"
#include "ui/calendar_panel.h"
#include "ui/control_center.h"
#include "ui/glass_menu.h"
#include "ui/desktop_widgets.h"
#include "ui/fences.h"
#include "ui/menu_bar.h"
#include "ui/notifications.h"
#include "ui/tray_panel.h"
#include "utf8_util.h"
#include "win32_path.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace vitro {

namespace {

// A click on an entry while its panel is open closes it; the press that closed it must not open it again on the same bar.
template<class Panel, class OpenFn> void TogglePanel(Panel& panel, MenuBar& bar, OpenFn open)
{
    const bool sameBar = g_app.activeMenuBar == &bar;
    if (panel.Visible()) {
        panel.Close();
        if (sameBar)
            return;
    } else if (sameBar && GetTickCount64() - panel.LastClosed() < 400) {
        return;
    }
    g_app.activeMenuBar = &bar;
    open();
    g_app.notes->PanelsChanged();
}

// What Stage Manager's list keeps for an app (stage_excluded.h): its program's file name, else its
// package's prefix (the AUMID's family, up to its '_'), else its AUMID.
std::wstring StageEntryFor(const CatalogApp& app)
{
    if (const std::wstring target = LowerAppKey(app.target); target.ends_with(L".exe"))
        return target.substr(target.find_last_of(L"\\/") + 1);
    std::wstring aumid = LowerAppKey(app.aumid);
    if (const size_t under = aumid.find(L'_'); under != std::wstring::npos && aumid.find(L'!') != std::wstring::npos)
        return aumid.substr(0, under + 1);
    return aumid;
}

std::wstring FileNameFolded(std::wstring_view path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return FoldCase(std::wstring(slash == std::wstring_view::npos ? path : path.substr(slash + 1)));
}

bool SameInstallFolderMatch(std::wstring_view x, std::wstring_view y)
{
    if (x.empty() || y.empty() || FoldCase(std::wstring(x)) != FoldCase(std::wstring(y)))
        return false;
    const std::wstring leaf = FileNameFolded(x);
    if (leaf.empty() || leaf == L"program files" || leaf == L"program files (x86)" || leaf == L"windows" || leaf == L"users" || leaf == L"local" ||
        leaf == L"roaming")
        return false;
    return x.find_first_of(L"\\/") != std::wstring_view::npos;
}

bool SameInstallTreeExe(std::wstring_view a, std::wstring_view b)
{
    if (a.find_first_of(L"\\/") == std::wstring_view::npos || b.find_first_of(L"\\/") == std::wstring_view::npos)
        return false;
    const std::wstring nameA = FileNameFolded(a), nameB = FileNameFolded(b);
    if (nameA.empty() || nameA != nameB)
        return false;
    auto parentDir = [](std::wstring_view p) {
        const size_t s = p.find_last_of(L"\\/");
        return s == std::wstring_view::npos ? std::wstring_view{} : p.substr(0, s);
    };
    const std::wstring_view dirA = parentDir(a), dirB = parentDir(b);
    const std::wstring_view gpA = parentDir(dirA), gpB = parentDir(dirB);
    return SameInstallFolderMatch(dirA, gpB) || SameInstallFolderMatch(gpA, dirB) || SameInstallFolderMatch(gpA, gpB);
}

bool KeptAppExeMatches(const TrayIcon& icon, const std::wstring& exe)
{
    if (exe.empty())
        return false;
    if (tray_detail::IconMatchesTrustedExe(icon, exe))
        return true;
    return icon.trustedIdentity && !icon.exe.empty() && SameInstallTreeExe(icon.exe, exe);
}

// A kept app of the menu bar: to its windows as the bar's icon would (TaskModel's key for it), else started.
void OpenKeptApp(const PinnedApp& app)
{
    const detail::TaskPin pin = detail::ResolveTaskPin(app);
    const std::wstring_view baseKey = StripTaskKeyPid(pin.key);
    for (const TaskItem& t : g_app.tasks->Snapshot())
        if ((t.key == pin.key || StripTaskKeyPid(t.key) == baseKey) && !t.windows.empty()) {
            g_app.tasks->Activate(t.key);
            return;
        }
    // A chat app running in the tray whose icon was not reached: started again, it would open another
    // account's login window (#406), as the dock's pin knows.
    if (!pin.exe.empty() && MessengerOfProgram(pin.exe) != Messenger::None && detail::ProcessRuns(pin.exe)) {
        if (!g_app.tray || !g_app.tray->OpenExisting(pin.exe))
            Log(L"menubar: %s runs, its tray icon not reached: not started again", FileNameFolded(pin.exe).c_str());
        return;
    }
    LaunchRequest req;
    if (!app.path.empty()) {
        req.target = app.path;
        req.parameters = app.args;
        req.kind = LowerAppKey(app.path).ends_with(L".lnk") ? LaunchTargetKind::Shortcut : LaunchTargetKind::Executable;
    } else {
        req.target = app.aumid;
        req.kind = LaunchTargetKind::AppUserModelId;
    }
    req.preferExplorerShell = !req.target.empty() && (req.kind != LaunchTargetKind::AppUserModelId || req.parameters.empty());
    ShellLaunchAsync(std::move(req));
}

// A kept app as the tray knows its icons: its program, else its package's family (the AUMID's part before '!').
std::pair<std::wstring, std::wstring> KeptAppIdentity(const PinnedApp& app)
{
    std::wstring family = FoldCase(app.aumid.substr(0, app.aumid.find(L'!')));
    if (family.find(L'_') == std::wstring::npos)
        family.clear(); // not a package's
    return {FoldCase(detail::ResolveTaskPin(app).exe), std::move(family)};
}

std::vector<std::shared_ptr<const TrayIcon>> KeptAppTrayIcons(const std::wstring& exe, const std::wstring& family)
{
    std::vector<std::shared_ptr<const TrayIcon>> out;
    if (!g_app.tray || (exe.empty() && family.empty()))
        return out;
    for (const TrayIcon& icon : g_app.tray->Icons()) {
        const bool mine = KeptAppExeMatches(icon, exe) || (!family.empty() && icon.packageFamily == family);
        if (mine)
            out.push_back(std::make_shared<const TrayIcon>(icon));
    }
    return out;
}

// Its tray icon, as the tray would open it (TrayModel::OpenExisting): one waiting for attention first.
std::shared_ptr<const TrayIcon> KeptAppTrayIcon(const std::wstring& exe, const std::wstring& family)
{
    const auto icons = KeptAppTrayIcons(exe, family);
    std::shared_ptr<const TrayIcon> chosen;
    for (const auto& icon : icons)
        if (!chosen || (!chosen->flashing && icon->flashing))
            chosen = icon;
    return chosen;
}

// The menu bar whose clock opened the calendar with the notification centre below it (menuBarNotifyInClock).
MenuBar* g_clockPair = nullptr;

// The clock: the calendar, then the notification centre below it (NotifyAnchorBar), as one column;
// either closing closes both. A press on the clock while they are open closes them.
void ToggleClockPair(MenuBar& bar, RECT anchor, RECT strip)
{
    if (g_clockPair && (g_app.calendar->Visible() || g_app.notes->CenterVisible())) {
        g_app.calendar->Close(); // the centre follows (onClosed)
        return;
    }
    if (GetTickCount64() - g_app.calendar->LastClosed() < 400)
        return; // the press that closed them
    g_app.activeMenuBar = &bar;
    g_clockPair = &bar;
    g_app.calendar->Open(anchor, strip);
    if (!g_app.notes->CenterVisible())
        g_app.notes->ToggleCenter();
    g_app.notes->PanelsChanged();
}

// The app menus Vitro took off their windows (menuBarHideAppMenus), to put back.
AppMenuHider& MenuHider()
{
    static AppMenuHider hider(HiddenMenusPath());
    return hider;
}

bool HidingAppMenus()
{
    const Settings& s = g_app.userSettings;
    return s.menuBar && s.menuBarAppMenus && s.menuBarHideAppMenus;
}

// The app in front for the menu bar's left island: the running app (TaskModel's item) owning the
// foreground window. While one of Vitro's own popups is in front (the app's menu opened from the bar),
// the app shown before stays.
std::optional<MenuBarApp> ForegroundMenuBarApp(int iconPx)
{
    static std::optional<MenuBarApp> last;
    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg)
        GetWindowThreadProcessId(fg, &pid);
    if (fg && pid == GetCurrentProcessId())
        return last;
    std::optional<MenuBarApp> found;
    if (fg && g_app.tasks) {
        const HWND root = GetAncestor(fg, GA_ROOTOWNER);
        for (const TaskItem& t : g_app.tasks->Snapshot(true))
            if (std::ranges::any_of(t.windows, [&](HWND w) { return w == fg || w == root; })) {
                found = MenuBarApp{t.key, t.name, g_app.tasks->Icon(t.key, iconPx), fg, {}};
                if (g_app.userSettings.menuBarAppMenus) { // its own Win32 menus, if it has them (cheap: no message to the app)
                    for (const AppMenuTitle& title : ReadAppMenuTitles(fg, MenuHider().MenuOf(fg)))
                        found->menus.push_back(title.text);
                    if (!found->menus.empty() && HidingAppMenus())
                        MenuHider().Hide(fg); // on the menu bar now: off the window (experimental)
                }
                break;
            }
    }
    last = found;
    return found;
}

std::vector<MenuEntry> ToMenuEntries(const std::vector<AppMenuItem>& items)
{
    std::vector<MenuEntry> out;
    out.reserve(items.size());
    for (const AppMenuItem& item : items) {
        if (item.text.empty()) {
            out.emplace_back();
            continue;
        }
        MenuEntry e{item.text, int(item.id), item.checked, item.disabled};
        e.shortcut = item.shortcut;
        e.children = ToMenuEntries(item.children);
        out.push_back(std::move(e));
    }
    return out;
}

// The app in front's own menus (app_menu_source), as glass menus below the menu bar: one title's, or
// those under » (each a submenu). A pick goes back to the app as its own menu sends it. The titles are
// read again: if they changed since the bar showed them, nothing opens.
void ShowAppOwnMenus(MenuBar& bar, const std::vector<int>& which, POINT at)
{
    const HWND window = bar.FrontWindow();
    const std::vector<AppMenuTitle> titles = ReadAppMenuTitles(window, MenuHider().MenuOf(window));
    auto itemsOf = [&](int i) -> std::optional<std::vector<MenuEntry>> {
        if (i < 0 || size_t(i) >= titles.size())
            return std::nullopt;
        const auto items = ReadAppMenuItems(window, titles[size_t(i)].popup, titles[size_t(i)].index);
        if (!items) {
            Log(L"menubar: %s's menu did not answer", titles[size_t(i)].text.c_str());
            return std::vector<MenuEntry>{{Tr(L"The app is not responding"), 0, false, true}};
        }
        return ToMenuEntries(*items);
    };
    std::vector<MenuEntry> entries;
    if (which.size() == 1) {
        if (auto items = itemsOf(which.front()))
            entries = std::move(*items);
    } else {
        for (int i : which)
            if (auto items = itemsOf(i)) {
                MenuEntry title{titles[size_t(i)].text, 0};
                title.children = std::move(*items);
                entries.push_back(std::move(title));
            }
    }
    if (entries.empty()) {
        bar.AppMenuClosed();
        return;
    }
    g_app.activeMenuBar = &bar;
    g_app.menu->Open(
        std::move(entries), at, MenuPlace::Below,
        [window](int id) {
            if (id > 0)
                RunAppMenuCommand(window, UINT(id));
        },
        [&bar] { bar.AppMenuClosed(); });
}

} // namespace

void ToggleIme()
{
    if (g_app.imeWatcher)
        g_app.imeWatcher->Toggle();
}

void PickAppsForSettings(uint64_t id, PickPurpose purpose)
{
    namespace json = winrt::Windows::Data::Json;
    const wchar_t* title = purpose == PickPurpose::Stage ? Tr(L"Choose apps Stage Manager leaves alone") :
                           purpose == PickPurpose::Dock  ? Tr(L"Choose apps for the taskbar") :
                                                           Tr(L"Choose apps for the menu bar");
    g_app.extras->PickApps(title, {}, [id](const std::optional<std::vector<CatalogApp>>& picked) {
        json::JsonObject r;
        r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(picked ? L"ok" : L"cancelled"));
        json::JsonArray apps;
        for (const CatalogApp& app : picked.value_or(std::vector<CatalogApp>{})) {
            const PinnedApp pin = AppCatalog::PinFor(app);
            json::JsonObject a;
            a.SetNamedValue(L"name", json::JsonValue::CreateStringValue(pin.name));
            a.SetNamedValue(L"path", json::JsonValue::CreateStringValue(pin.path));
            a.SetNamedValue(L"args", json::JsonValue::CreateStringValue(pin.args));
            a.SetNamedValue(L"aumid", json::JsonValue::CreateStringValue(pin.aumid));
            a.SetNamedValue(L"exe", json::JsonValue::CreateStringValue(app.target));
            a.SetNamedValue(L"stageEntry", json::JsonValue::CreateStringValue(StageEntryFor(app)));
            apps.Append(a);
        }
        r.SetNamedValue(L"apps", apps);
        if (g_app.server)
            g_app.server->FinishPick(id, WideToUtf8(std::wstring(r.Stringify())));
    });
}

// The menu bar (ui/menu_bar.h) wired to the host: Vitro opens the settings, and the entries open the
// same panels as the bar's, below the clicked bar.
void ConfigureMenuBar(MenuBar& bar)
{
    auto control = [&bar](ControlCenter::Panel panel) {
        return [&bar, panel](RECT anchor, RECT strip) { TogglePanel(*g_app.control, bar, [&] { g_app.control->Open(anchor, strip, panel); }); };
    };
    bar.onControl = control(ControlCenter::Panel::All);
    bar.onWifi = control(ControlCenter::Panel::Wifi);
    bar.onBluetooth = control(ControlCenter::Panel::Bluetooth);
    bar.onClock = [&bar](RECT anchor, RECT strip) {
        if (g_app.userSettings.menuBarNotifyInClock)
            ToggleClockPair(bar, anchor, strip); // the calendar with the notifications below it
        else
            TogglePanel(*g_app.calendar, bar, [&] { g_app.calendar->Open(anchor, strip); });
    };
    bar.onNotify = [&bar](RECT, RECT) { // the notification centre, below the bell (NotifyMenuBar)
        g_app.activeMenuBar = &bar;
        g_app.notes->ToggleCenter();
    };
    // The bar's tray and now-playing entries: the same panel and card, below the clicked menu bar.
    bar.onTray = [&bar](RECT anchor, RECT strip) {
        if (g_app.trayPanel)
            TogglePanel(*g_app.trayPanel, bar, [&] { g_app.trayPanel->Open(anchor, strip, GetForegroundWindow(), true); });
    };
    bar.trayPopupVisible = [] { return g_app.trayPanel && (g_app.trayPanel->Visible() || g_app.trayPanel->MenuSessionActive()); };
    bar.onTrayMenu = [&bar](POINT at) {
        if (!g_app.menu)
            return;
        g_app.activeMenuBar = &bar;
        const bool isInline = g_app.userSettings.menuBarTrayStyle == L"inline";
        std::vector<MenuEntry> entries = {
            {Tr(L"Dropdown panel"), 1, !isInline},
            {Tr(L"Expand in bar"), 2, isInline},
        };
        g_app.menu->Open(std::move(entries), at, MenuPlace::Below, [](int cmd) {
            const std::wstring next = cmd == 2 ? L"inline" : L"popup";
            if (g_app.server)
                g_app.server->Modify([next](Settings& s) { s.menuBarTrayStyle = next; });
        });
    };
    bar.onNowPlaying = [&bar](RECT anchor, RECT strip) {
        g_app.activeMenuBar = &bar;
        if (g_app.extras)
            g_app.extras->ToggleNowPlaying(anchor, strip);
    };
    // Vitro's mark: the system menu, as macOS's apple menu; the app in front: its taskbar icon's menu.
    bar.onSystemMenu = [&bar](POINT at) {
        g_app.activeMenuBar = &bar;
        ShowSystemMenu(MenuEnv(), at);
    };
    bar.onAppMenu = [&bar](const std::wstring& key, POINT at) {
        g_app.activeMenuBar = &bar;
        ShowRunningAppMenu(MenuEnv(), key, at);
    };
    bar.foregroundApp = ForegroundMenuBarApp;
    bar.onAppMenuTitles = [&bar](const std::vector<int>& titles, POINT at) { ShowAppOwnMenus(bar, titles, at); };
    bar.onApp = OpenKeptApp;
    bar.appIdentity = KeptAppIdentity;
    bar.trayIconFor = KeptAppTrayIcon;
    bar.trayIconsFor = KeptAppTrayIcons;
    bar.trayAttention = [](const TrayIcon& icon) { return g_app.trayPanel && g_app.trayPanel->HasAttention(icon); };
    bar.onTrayClick = [](const TrayIcon& icon, RECT cell, bool right) {
        if (g_app.trayPanel)
            g_app.trayPanel->ActivateIcon(icon, cell, right);
    };
    // In Inline mode, show all tray icons not already permanently pinned in menuBarApps (avoiding duplicates).
    bar.inlineTrayIcons = [] {
        std::vector<std::shared_ptr<const TrayIcon>> icons;
        if (!g_app.tray)
            return icons;
        std::vector<std::pair<std::wstring, std::wstring>> kept;
        kept.reserve(g_app.userSettings.menuBarApps.size());
        for (const PinnedApp& app : g_app.userSettings.menuBarApps)
            kept.push_back(KeptAppIdentity(app));
        for (const TrayIcon& icon : g_app.tray->Icons()) {
            const bool pinned = std::ranges::any_of(kept, [&](const auto& id) {
                return KeptAppExeMatches(icon, id.first) || (!id.second.empty() && icon.packageFamily == id.second);
            });
            if (!pinned)
                icons.push_back(std::make_shared<const TrayIcon>(icon));
        }
        return icons;
    };
    bar.onTrayHover = [](const TrayIcon* icon, RECT cell) {
        if (g_app.tray)
            g_app.tray->Hover(icon, cell);
    };
    // The weather's own page (the centre's glass), which opens Windows' Weather (MSN Weather) at its foot.
    bar.onWeather = [&bar](RECT anchor, RECT strip) {
        g_app.control->SetWeather(bar.CurrentWeather());
        TogglePanel(*g_app.control, bar, [&] { g_app.control->Open(anchor, strip, ControlCenter::Panel::Weather); });
    };
    if (bar.OwnsSources()) {
        bar.onWeatherChanged = [](const Weather& weather) {
            g_app.control->SetWeather(weather);
            for (const auto& secondary : g_app.secondaryMenuBars)
                secondary->SetWeather(weather);
        };
        bar.onRadioChanged = [](bool btPresent, bool btOn) {
            for (const auto& secondary : g_app.secondaryMenuBars)
                secondary->SetRadio(btPresent, btOn);
        };
        bar.onNetSpeedChanged = [](const MenuBarNetSpeed& speed) {
            for (const auto& secondary : g_app.secondaryMenuBars)
                secondary->SetNetSpeed(speed);
        };
        bar.onSysMonChanged = [](const MenuBarSysMon& usage) {
            for (const auto& secondary : g_app.secondaryMenuBars)
                secondary->SetSysMon(usage);
        };
    }
    bar.onSpotlight = [&bar] {
        g_app.activeMenuBar = &bar;
        if (g_app.extras)
            g_app.extras->ToggleSpotlight();
    };
    bar.onIme = ToggleIme;
    bar.onRowChanged = PublishMenuBarRows;
    bar.keepShown = [&bar] {
        return g_app.activeMenuBar == &bar && (g_app.control->Visible() || g_app.calendar->Visible() ||
                                               (g_app.trayPanel && (g_app.trayPanel->Visible() || g_app.trayPanel->MenuSessionActive())) ||
                                               g_app.menu->Visible() || (g_app.extras && g_app.extras->AnyPopupVisible()));
    };
}

void RestoreHiddenAppMenus() { MenuHider().RestoreAll(); }

MenuBar* ClockPairBar() { return g_clockPair; }

void BindClockPair()
{
    // Open together: the focus moving between the two closes neither; one closing closes the other.
    g_app.calendar->keepOpenFor = [](HWND h) { return g_clockPair && h && h == g_app.notes->CenterHwnd(); };
    g_app.notes->keepCenterFor = [](HWND h) { return g_clockPair && h && h == g_app.calendar->Hwnd(); };
    g_app.calendar->onClosed = [] {
        if (!g_clockPair)
            return;
        g_clockPair = nullptr;
        if (g_app.notes->CenterVisible())
            g_app.notes->ToggleCenter();
    };
    g_app.notes->onCenterClosed = [] {
        if (!g_clockPair)
            return;
        g_clockPair = nullptr;
        g_app.calendar->Close();
    };
}

void InitializeMenuBar(HINSTANCE instance)
{
    RestoreLeftoverAppMenus(HiddenMenusPath()); // left off by a Vitro that ended without putting them back
    g_app.menuBar = std::make_unique<MenuBar>(instance, std::wstring{}, true);
    ConfigureMenuBar(*g_app.menuBar);
    if (g_app.extras)
        g_app.extras->SetMenuMusic(
            [](const std::shared_ptr<MusicFeed>& feed, bool shown, const std::wstring& tip) {
                g_app.menuMusicFeed = feed;
                g_app.menuMusicShown = shown;
                g_app.menuMusicTip = tip;
                ForMenuBars([&](MenuBar& bar) { bar.SetMusic(feed, shown, tip); });
            },
            [] { ForMenuBars([](MenuBar& bar) { bar.WakeMusic(); }); });
    g_app.menuBar->SetStatus(g_app.lastStatus);
}

void PublishMenuBarRows()
{
    if (!g_app.fences)
        return;
    std::vector<FenceBarRow> rows;
    ForMenuBars([&](const MenuBar& bar) {
        MenuBar::Row row = bar.RowOnScreen();
        if (bar.Monitor() && !IsRectEmpty(&row.row))
            rows.push_back(FenceBarRow{bar.Monitor(), row.row, std::move(row.taken), row.clear});
    });
    g_app.fences->SetMenuBars(std::move(rows));
}

MenuBar* NotifyMenuBar()
{
    if (!g_app.bar)
        return nullptr;
    const RECT taskbar = ActiveBar().BarRect();
    const HMONITOR monitor = MonitorFromRect(&taskbar, MONITOR_DEFAULTTONEAREST);
    auto hasBell = [&](const MenuBar& bar) {
        const RECT bell = bar.EntryRect(L"#notify");
        return bar.On() && bar.Monitor() == monitor && !IsRectEmpty(&bell);
    };
    if (g_app.activeMenuBar && hasBell(*g_app.activeMenuBar))
        return g_app.activeMenuBar;
    MenuBar* found = nullptr;
    ForMenuBars([&](MenuBar& bar) {
        if (!found && hasBell(bar))
            found = &bar;
    });
    return found;
}

void SyncMenuBars(const Settings& settings, bool refresh)
{
    if (!g_app.menuBar)
        return;
    const std::vector<std::wstring> targets = ResolveMenuBarDisplays(settings.menuBar, CachedDisplays(), settings.dockDisplayMode, settings.dockDisplay);
    const MenuBarStyle style = ParseMenuBarStyle(settings.menuBarStyle);
    const bool on = settings.menuBar && !targets.empty();

    WeatherLocationOverride weatherLoc;
    weatherLoc.manual = settings.widgetLocationMode == L"manual";
    weatherLoc.country = settings.widgetLocationCountry;
    weatherLoc.region = settings.widgetLocationRegion;
    weatherLoc.city = settings.widgetLocationCity;
    double lat = 0, lon = 0;
    if (ParseWeatherCoords(settings.widgetLocationCoords, lat, lon)) {
        weatherLoc.lat = lat;
        weatherLoc.lon = lon;
    }

    auto wantSecondary = [&](const std::wstring& id) {
        return targets.size() > 1 && std::ranges::find(targets.begin() + 1, targets.end(), id) != targets.end();
    };
    bool closeActive = false;
    std::vector<std::unique_ptr<MenuBar>> retired;
    std::erase_if(g_app.secondaryMenuBars, [&](auto& bar) {
        if (on && wantSecondary(bar->DisplayOverride()))
            return false;
        if (g_app.activeMenuBar == bar.get())
            g_app.activeMenuBar = nullptr, closeActive = true;
        retired.push_back(std::move(bar));
        return true;
    });
    for (const auto& bar : retired)
        bar->Apply(false, style, float(settings.menuBarHeight), settings.menuBarItems, settings.menuBarApps, settings.menuBarMonochrome);
    retired.clear();
    if (closeActive)
        CloseBarPopups();

    // Update the primary owner before creating new secondaries so a display handoff never overlaps AppBars.
    const bool primaryChanged = !targets.empty() && g_app.menuBar->SetDisplayOverride(targets.front());
    g_app.menuBar->SetWeatherLocation(weatherLoc);
    if (refresh || primaryChanged)
        g_app.menuBar->RefreshDisplays();
    auto items = settings.menuBarItems;
    if (!settings.spotlight)
        std::erase(items, L"spotlight");
    g_app.menuBar->SetStatusCapsule(settings.menuBarStatusCapsule);
    g_app.menuBar->SetNotifyInClock(settings.menuBarNotifyInClock);
    g_app.menuBar->SetTrayStyle(ParseMenuBarTrayStyle(settings.menuBarTrayStyle));
    g_app.menuBar->Apply(on, style, float(settings.menuBarHeight), items, settings.menuBarApps, settings.menuBarMonochrome);
    if (!on && g_app.activeMenuBar == g_app.menuBar.get())
        g_app.activeMenuBar = nullptr;

    if (on && targets.size() > 1) {
        const std::wstring imeGlyph =
            (MenuBarShowsIme(settings.menuBar, settings.menuBarItems) && !g_app.imeWatch.State().Empty()) ? ImeGlyph(g_app.imeWatch.State()) : std::wstring{};
        for (size_t i = 1; i < targets.size(); ++i) {
            const std::wstring& id = targets[i];
            if (std::ranges::any_of(g_app.secondaryMenuBars, [&](const auto& bar) { return bar->DisplayOverride() == id; }))
                continue;
            auto bar = std::make_unique<MenuBar>(g_app.instance, id, false);
            ConfigureMenuBar(*bar);
            bar->SetStatus(g_app.lastStatus);
            bar->SetIme(imeGlyph);
            bar->SetWeather(g_app.menuBar->CurrentWeather());
            bar->SetRadio(g_app.menuBar->BtPresent(), g_app.menuBar->BtOn());
            bar->SetNetSpeed(g_app.menuBar->CurrentNetSpeed());
            bar->SetSysMon(g_app.menuBar->CurrentSysMon());
            if (g_app.menuMusicFeed)
                bar->SetMusic(g_app.menuMusicFeed, g_app.menuMusicShown, g_app.menuMusicTip);
            if (g_app.notes)
                bar->SetUnread(g_app.notes->Unread()), bar->SetDoNotDisturb(g_app.notes->DoNotDisturb());
            g_app.secondaryMenuBars.push_back(std::move(bar));
        }
    }
    for (const auto& bar : g_app.secondaryMenuBars) {
        bar->SetWeatherLocation(weatherLoc);
        bar->SetStatusCapsule(settings.menuBarStatusCapsule);
        bar->SetNotifyInClock(settings.menuBarNotifyInClock);
        bar->SetTrayStyle(ParseMenuBarTrayStyle(settings.menuBarTrayStyle));
        if (refresh)
            bar->RefreshDisplays();
        bar->Apply(on, style, float(settings.menuBarHeight), items, settings.menuBarApps, settings.menuBarMonochrome);
    }
    if (!HidingAppMenus())
        MenuHider().RestoreAll(); // the apps' own menu bars back on their windows
    ForMenuBars([](MenuBar& bar) { bar.ForegroundChanged(); }); // the app's own menus shown or not (menuBarAppMenus)
    // The taskbars give their system entries to the menu bars now on their displays, or take them back.
    ForBars([](Bar& bar) { bar.Relayout(); });
    PublishMenuBarRows(); // bars that went off say nothing themselves
}

} // namespace vitro
