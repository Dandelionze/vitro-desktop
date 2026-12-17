// The menu bar at the top of the main display, after macOS's: at the left Vitro's mark, where macOS has its
// Apple menu (a click opens the system menu: settings, lock, power), and the app in front (its icon and
// name; a click opens the menu its taskbar icon has), and on the right the entries chosen in menuBarItems
// (the tray, input method, weather, Bluetooth, battery, network, the control centre, now playing, the
// clock: the bar's own entries in the bar's order, opening the same panels below it), with the
// apps kept on it (menuBarApps) to their left: an app with a tray icon shows that icon as the tray
// panel does (its live picture, the red dot while it waits for attention, its clicks and its menu),
// others their app's icon. An app bar:
// it keeps its strip of the screen, so maximized windows end below it; a full-screen app in front
// has the screen and the bar goes meanwhile. Its looks (menuBarStyle): islands (the default: two
// capsules of the bar's own glass, left and right, the ink following what is behind each region by
// region, dev_docs/05-menu-bar-islands.md); or a strip across the screen: light and dark (the
// system's acrylic blur of what is behind, tinted), transparent (no backdrop; the ink follows what is
// behind it region by region, as the bar's popups do: an invisible piece of the bar's glass measures it).
// App icons can use the same ink as the controls or keep their original colours.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "pinned_app.h"
#include "render/music_bars.h"
#include "shell/displays.h"
#include "shell/network_monitor.h"
#include "shell/weather.h"
#include "status.h"
#include "ui/menu_bar_appbar.h"
#include "ui/surface.h"

#include <windows.h>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace vitro {

struct TrayIcon;

struct MenuBarNetSpeed {
    double upBps = 0;
    double downBps = 0;
    bool linked = false;
    bool operator==(const MenuBarNetSpeed&) const = default;
};

struct MenuBarSysMon {
    int cpu = 0;
    int gpu = 0; // -1 when GPU counters are unavailable
    int ram = 0;
    bool operator==(const MenuBarSysMon&) const = default;
};

// Island: two capsules of glass. System: light or dark as Windows' own taskbar is
// (SystemUsesLightTheme), following it as it changes.
enum class MenuBarStyle { Island, Light, Dark, Transparent, System };

constexpr MenuBarStyle ParseMenuBarStyle(std::wstring_view name)
{
    return name == L"light"       ? MenuBarStyle::Light :
           name == L"dark"        ? MenuBarStyle::Dark :
           name == L"transparent" ? MenuBarStyle::Transparent :
           name == L"system"      ? MenuBarStyle::System :
                                    MenuBarStyle::Island;
}

// How the menu bar's tray entry opens: dropdown glass panel under `•••` (default), or click-locked
// expansion inside the menu bar (`‹` / `›`).
enum class MenuBarTrayStyle { Popup, Inline };

constexpr MenuBarTrayStyle ParseMenuBarTrayStyle(std::wstring_view name)
{
    return name == L"inline" ? MenuBarTrayStyle::Inline : MenuBarTrayStyle::Popup;
}

struct InlineTrayBudget {
    size_t visible = 0;
    bool overflow = false;
};

// Pure budget for inline tray expansion: keeps at least the left island clear; when icons exceed
// available slots, reserves one slot on the left for the `•••` overflow trigger.
inline InlineTrayBudget ComputeInlineTrayBudget(size_t totalIcons, float availWidthDip, float pitchDip)
{
    if (totalIcons == 0 || pitchDip <= 0.f || availWidthDip < pitchDip)
        return {0, totalIcons > 0};
    const size_t maxSlots = static_cast<size_t>(std::floor(availWidthDip / pitchDip));
    if (totalIcons <= maxSlots)
        return {totalIcons, false};
    if (maxSlots <= 1)
        return {0, true};
    return {maxSlots - 1, true};
}

// #370-4: MenuBar IME item visibility is governed by menuBar && "ime" in menuBarItems,
// independent of the Dock's imeStatus switch.
inline bool MenuBarShowsIme(bool menuBarOn, const std::vector<std::wstring>& items) { return menuBarOn && std::ranges::find(items, L"ime") != items.end(); }

inline bool ShouldEnableImeWatcher(bool barOn, bool imeStatus, bool menuBarOn, const std::vector<std::wstring>& menuBarItems)
{
    return (barOn && imeStatus) || MenuBarShowsIme(menuBarOn, menuBarItems);
}

// Pure display selection for the menu bar (follows dockDisplayMode; primary first when multiple).
inline std::vector<std::wstring> ResolveMenuBarDisplays(bool menuBarOn, const std::vector<DisplayInfo>& displays, std::wstring_view dockDisplayMode,
                                                        const std::wstring& dockDisplay)
{
    std::vector<std::wstring> out;
    if (!menuBarOn || displays.empty())
        return out;
    auto primaryIt = std::ranges::find_if(displays, [](const DisplayInfo& d) { return d.primary; });
    if (primaryIt == displays.end())
        primaryIt = displays.begin();
    if (dockDisplayMode == L"primary") {
        out.push_back(primaryIt->id);
        return out;
    }
    if (dockDisplayMode == L"fixed") {
        auto it = std::ranges::find_if(displays, [&](const DisplayInfo& d) { return !dockDisplay.empty() && d.id == dockDisplay; });
        if (it == displays.end())
            it = primaryIt;
        out.push_back(it->id);
        return out;
    }
    out.reserve(displays.size());
    out.push_back(primaryIt->id);
    for (auto it = displays.begin(); it != displays.end(); ++it)
        if (it != primaryIt)
            out.push_back(it->id);
    return out;
}

// The app in front, as the left island shows it: TaskModel's item for the foreground window.
struct MenuBarApp {
    std::wstring key, name;
    IconImage icon; // empty while it loads
    HWND window = nullptr;           // the window in front
    std::vector<std::wstring> menus; // its own Win32 menus' titles, after its name (menuBarAppMenus); empty: none
};

// Trim transparent padding and isolate the mark from a solid icon tile. Source pixels stay untouched.
IconImage MenuBarMask(const IconImage& image);

class MenuBar {
public:
    explicit MenuBar(HINSTANCE instance, std::wstring display = {}, bool ownsSources = true);
    ~MenuBar();
    MenuBar(const MenuBar&) = delete;
    MenuBar& operator=(const MenuBar&) = delete;

    // On or off, its look and height (menuBarHeight, DIP), its entries (kMenuBarItems ids) and the apps kept on it. UI thread.
    void Apply(bool on, MenuBarStyle style, float height, const std::vector<std::wstring>& items, const std::vector<PinnedApp>& apps, bool monochrome);
    bool On() const { return on_; }
    const std::wstring& DisplayOverride() const { return displayOverride_; }
    bool SetDisplayOverride(std::wstring display);
    HMONITOR Monitor() const { return monitor_; }
    bool OwnsSources() const { return ownsSources_; }
    // Displays, scaling or the work area changed: placed again.
    void RefreshDisplays();
    void ReleaseAppBar();
    void OnTaskbarCreated();
    void SetStatus(const SystemStatus& status);
    void SetIme(const std::wstring& glyph);
    void SetWeatherLocation(const WeatherLocationOverride& location);
    void SetWeather(const Weather& weather);
    void SetRadio(bool btPresent, bool btOn);
    void SetNetSpeed(const MenuBarNetSpeed& speed);
    void SetSysMon(const MenuBarSysMon& usage);
    bool BtPresent() const { return btPresent_; }
    bool BtOn() const { return btOn_; }
    const MenuBarNetSpeed& CurrentNetSpeed() const { return netSpeed_; }
    const MenuBarSysMon& CurrentSysMon() const { return sysMon_; }
    // Now playing (ExtrasHost): whether a player's session shows the entry, its level, and the track.
    void SetMusic(std::shared_ptr<MusicFeed> feed, bool shown, std::wstring tip);
    void WakeMusic(); // the music started again: its bars move
    // The notifications entry: the unread count on its bell, the bell crossed out while Do Not Disturb is on.
    void SetUnread(int unread);
    // The network, the volume and the battery as one entry opening the control centre (menuBarStatusCapsule).
    void SetStatusCapsule(bool on);
    // The unread count on the clock instead of a bell (menuBarNotifyInClock).
    void SetNotifyInClock(bool on);
    // How the tray entry behaves: dropdown glass panel (Popup) or click-locked bar expansion (Inline).
    void SetTrayStyle(MenuBarTrayStyle style);
    MenuBarTrayStyle TrayStyle() const { return trayStyle_; }
    void SetDoNotDisturb(bool on);
    void ReloadLanguage();
    // The bar's glass on screen (popups open below it), and an entry's ("#control", "#clock").
    RECT BarRect() const { return rect_; }
    RECT EntryRect(const std::wstring& key) const;
    // The row its entries stand in and the parts of it they take (the islands; a strip's two groups),
    // screen px, and whether what is behind shows between them (islands, transparent): a top fence
    // sets its band into the row where nothing of the bar is above it. Empty while off.
    struct Row {
        RECT row{};
        std::vector<RECT> taken;
        bool clear = false;
    };
    Row RowOnScreen() const;
    // The row or what takes it changed (placed, laid out, the app in front renamed).
    std::function<void()> onRowChanged;

    // The control centre, or its Wi-Fi, Bluetooth or weather page alone (the network, Bluetooth and weather entries).
    std::function<void(RECT anchor, RECT bar)> onControl, onWifi, onBluetooth, onWeather, onClock, onTray, onNowPlaying, onNotify;
    std::function<void()> onIme, onSpotlight;
    // Vitro's mark and the app in front: their menus, opening below them at `at` (screen px).
    std::function<void(POINT at)> onSystemMenu;
    std::function<void(const std::wstring& key, POINT at)> onAppMenu;
    // One of the app's own menus (`titles`: one index into MenuBarApp::menus), or those that did not fit
    // (», several: each a submenu), opening below the island at `at` (screen px). The host tells
    // AppMenuClosed when that menu closes; meanwhile the pointer moving onto another title opens its menu.
    std::function<void(const std::vector<int>& titles, POINT at)> onAppMenuTitles;
    void AppMenuClosed();
    HWND FrontWindow() const { return front_ ? front_->window : nullptr; } // the app's menus run there
    // The app in front, with its icon `iconPx` square; nullopt: none (the desktop). Called on
    // ForegroundChanged and when the bar is placed.
    std::function<std::optional<MenuBarApp>(int iconPx)> foregroundApp;
    // The window in front or the running apps changed: the app in front is read again.
    void ForegroundChanged();
    // The weather the entry shows, and when it changes (the weather page follows it).
    const Weather& CurrentWeather() const { return weather_; }
    std::function<void(const Weather& weather)> onWeatherChanged;
    std::function<void(bool btPresent, bool btOn)> onRadioChanged;
    std::function<void(const MenuBarNetSpeed& speed)> onNetSpeedChanged;
    std::function<void(const MenuBarSysMon& usage)> onSysMonChanged;
    std::function<void(const PinnedApp& app)> onApp; // a kept app: to its window, or started
    // A kept app's program (lower case; empty for a packaged app) and package family (lower case).
    std::function<std::pair<std::wstring, std::wstring>(const PinnedApp& app)> appIdentity;
    // Its tray icon(s) now (TrayModel), empty when it has none; whether that waits for attention; click & hover.
    std::function<std::shared_ptr<const TrayIcon>(const std::wstring& exe, const std::wstring& family)> trayIconFor;
    std::function<std::vector<std::shared_ptr<const TrayIcon>>(const std::wstring& exe, const std::wstring& family)> trayIconsFor;
    std::function<bool(const TrayIcon& icon)> trayAttention;
    std::function<void(const TrayIcon& icon, RECT cell, bool right)> onTrayClick;
    std::function<void(const TrayIcon* icon, RECT cell)> onTrayHover;
    // The tray icons the tray entry expands to in Inline mode (all non-pinned tray icons).
    std::function<std::vector<std::shared_ptr<const TrayIcon>>()> inlineTrayIcons;
    // Right-click on the tray trigger (`•••` / `‹` / `›`): quick mode switch menu below it.
    std::function<void(POINT at)> onTrayMenu;
    // True while the tray dropdown panel or a tray icon's native context menu is active.
    std::function<bool()> trayPopupVisible;
    // The tray's icons or the apps' attention changed: the kept apps are drawn again.
    void TrayChanged();
    // True while a popup opened from the menu bar is open: a revealed menu bar stays up.
    std::function<bool()> keepShown;

private:
    friend struct MenuBarTestAccess;
    struct Label {
        float width = 0, size = 0, dx = 0, dy = 0; // visible width, em size and offset to centre the ink
    };
    struct Item {
        std::wstring key; // left: "#vitro", "#front" (the app in front); right: "#ime", "#weather", "#bluetooth", ...
        float left = 0, right = 0; // DIP, including half of each neighbouring gap
        Label label{};
    };
    struct AppSlot {
        size_t appIndex = 0;
        std::shared_ptr<const TrayIcon> tray;
    };
    // Detailed application marks need slightly more room than the simple system symbols.
    static constexpr float kAppH = 13.5f;
    struct SlotBitmapCache {
        IconImage source, mask, color;
        float width = kAppH, height = kAppH;
        uint64_t version = 0;
    };

    static constexpr UINT kMsgWeather = WM_APP + 1;
    static constexpr UINT kMsgIcons = WM_APP + 2;
    static constexpr UINT kMsgRadio = WM_APP + 3;
    static constexpr UINT kMsgSysMon = WM_APP + 4;
    static constexpr UINT kTrayOutsideClickMsg = WM_APP + 5;
    // The left island: Vitro's mark, and the app in front (its icon, and its name up to kFrontNameMax).
    static constexpr float kLogo = 13, kFrontIcon = 16, kFrontGap = 6, kFrontNameMax = 240;
    // The app's menus after its name: each title's padding, and the room kept clear before the right island.
    static constexpr float kMenuPad = 8, kIslandGap = 32;
    static constexpr int kMenuMore = -2; // openMenu_: the » of the titles that did not fit
    static constexpr float kTextPx = 13, kTitlePad = 9, kEdge = 10, kPlateInset = 2.5f, kPlateR = 5;
    // Islands: the margin round them (above, and at the screen's sides), and the inset of a plate
    // inside them (its capsule concentric with the island's).
    static constexpr float kIslandMargin = 6, kIslandPad = 3;
    // Status entries share an ink height and edge-to-edge gap, not a centre-to-centre pitch.
    static constexpr float kMarkH = 12, kStatusGap = 16, kPairGap = 5;
    static constexpr float kStatusTextPx = 12, kCapsuleGap = 8; // the status entries' text; the capsule's parts apart
    static constexpr float kBatteryW = kMarkH * 1.8f, kFanR = kMarkH / 1.0285f, kControlW = 15;
    static constexpr float kTipFontPx = 12, kTipPadX = 10, kTipPadY = 5, kTipMinH = 24, kTipRadius = 7;

    static void CALLBACK ForegroundEvent(HWINEVENTHOOK, DWORD, HWND, LONG idObject, LONG, DWORD, DWORD);
    static void SyncForegroundHooks();
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool HandleAppBarNotice(WPARAM w, LPARAM l);
    bool HandleStateMessage(UINT m, WPARAM w, LPARAM l);
    bool MouseMessage(UINT m, POINT pt);
    bool TimerMessage(WPARAM w);
    void ScheduleClockTimer();
    void Paint(Canvas& c);
    void PaintGroup(Canvas& c, const InkField& field, size_t begin, size_t end, InkFade& fade);
    void PaintEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink);
    void Layout();
    Label MeasureClock(float size) const;
    Label MeasureLabel(const std::wstring& text, float size) const;
    float ImeSize() const;
    float PrepareSlot(size_t slot);
    HMONITOR ResolveMonitor(MONITORINFO& mi) const;
    void Place(bool reRegister = false);
    void UpdateShown();
    void UpdateFullscreenStepping();
    void ShowOrRaiseSurface(HWND hwnd, bool wasVisible, bool osVisible);
    void WatchPointer();
    struct CoverScan {
        HWND cover = nullptr;
        HWND lowestProtected = nullptr;
        bool protectedAbove = false;
    };
    CoverScan ScanCoverAbove(bool scanAll = false) const;
    void GuardStacking();
    void UpdateAppBar(bool on, bool reRegister = false);
    void ApplyBackdrop();
    void UpdateSources(); // the weather and the radios are read while their entries show
    void WeatherChanged(); // a new reading from the weather source
    void StopRadios();
    void StopSysMon();
    void LoadAppIcons(); // the kept apps' icons, read on the thread pool
    void PruneSlotBitmaps();
    int ItemAt(POINT px) const;
    bool SyncAppSlots();
    std::shared_ptr<const TrayIcon> TrayForSlot(size_t slot) const;
    void PaintApp(Canvas& c, size_t slot, float cx, float mid, D2D1_COLOR_F ink);
    void ArmHoverTip();
    void ShowHoverTip();
    void HideHoverTip();
    void UpdateHoverTip();
    std::wstring HoverTipTextFor(size_t itemIndex) const;
    void Press(int index);
    std::wstring Clock() const;
    float TextWidth(const std::wstring& s, bool bold) const; // DIP
    bool Shows(const wchar_t* id) const;

    Surface surface_;
    std::wstring displayOverride_;
    bool ownsSources_ = true;
    bool on_ = false;
    bool shown_ = false; // on screen (not stepped aside for a full-screen app)
    bool steppedAside_ = false;
    bool revealed_ = false;
    HWND shellFullscreenHwnd_ = nullptr;
    EdgeDwellState edgeDwell_;
    ULONGLONG leftAt_ = 0;
    std::map<HWND, std::pair<int, ULONGLONG>> raises_;
    MenuBarStyle style_ = MenuBarStyle::Light; // as chosen
    bool monochrome_ = true;
    bool systemLight_ = true;                  // Windows' theme, for MenuBarStyle::System
    MenuBarStyle Look() const { return style_ != MenuBarStyle::System ? style_ : systemLight_ ? MenuBarStyle::Light : MenuBarStyle::Dark; }
    bool Islands() const { return style_ == MenuBarStyle::Island; }
    // Height-adaptive content scaling: 24 DIP stays at 1.0x (compact baseline), scaling smoothly up to 48 DIP.
    float ContentScale() const { return std::clamp(1.0f + (height_ - 24.0f) * 0.0175f, 1.0f, 1.45f); }
    float GapScale() const { return 1.0f + (ContentScale() - 1.0f) * 0.5f; }
    float TextPx() const { return kTextPx * ContentScale(); }
    float StatusTextPx() const { return kStatusTextPx * ContentScale(); }
    float MarkH() const { return kMarkH * ContentScale(); }
    float LogoSize() const { return kLogo * ContentScale(); }
    float FrontIconSize() const { return kFrontIcon * ContentScale(); }
    float FrontGap() const { return kFrontGap * GapScale(); }
    float AppH() const { return kAppH * ContentScale(); }
    float BatteryW() const { return MarkH() * 1.8f; }
    float FanR() const { return MarkH() / 1.0285f; }
    float ControlW() const { return kControlW * ContentScale(); }
    float BluetoothW() const { return 7.0f * ContentScale(); }
    float NowPlayingW() const { return 13.0f * ContentScale(); }
    float StatusGap() const { return kStatusGap * GapScale(); }
    float PairGap() const { return kPairGap * GapScale(); }
    float CapsuleGap() const { return kCapsuleGap * GapScale(); }
    float TitlePad() const { return kTitlePad * GapScale(); }
    float MenuPad() const { return kMenuPad * GapScale(); }
    float InlineIcon() const { return kInlineIcon * ContentScale(); }
    float InlinePitch() const { return kInlinePitch * ContentScale(); }
    float IslandPad() const { return kIslandPad + std::max(0.0f, (height_ - 32.0f) * 0.25f); }
    float BadgeH() const { return 14.0f * ContentScale(); }
    float BadgeGap() const { return 6.0f * GapScale(); }
    float BadgeTextPx() const { return 9.5f * ContentScale(); }
    D2D1_RECT_F GlyphBox(float cx, float mid) const
    {
        const float half = std::max(9.0f, MarkH() * 0.85f);
        return D2D1::RectF(cx - half, mid - half, cx + half, mid + half);
    }

    // The row of entries: `height_` high, `Top()` below the window's top; the window adds the margin below the islands.
    float Top() const { return Islands() ? kIslandMargin : 0; }
    float WindowHeight() const { return height_ + (Islands() ? 2 * kIslandMargin : 0); }
    float PlateInset() const { return Islands() ? kIslandPad : std::max(kPlateInset, height_ * 0.1f); }
    float PlateRadius() const { return Islands() ? height_ / 2 - kIslandPad : std::clamp(height_ * 0.2f, kPlateR, 8.0f); }
    void UpdateIslands(); // the islands round the entries, and their glass
    float height_ = 24; // menuBarHeight (DIP)
    std::optional<MenuBarApp> front_; // the app in front (foregroundApp)
    size_t firstHiddenMenu_ = 0;      // front_->menus from here on did not fit: under »
    int openMenu_ = -1;               // the title whose menu is open (an index, kMenuMore), -1: none
    bool openingMenu_ = false;        // inside onAppMenuTitles: the menu it replaces closing is not ours to note
    int closedMenu_ = -1;             // the one that closed last, and when: a press on it then only closed it
    ULONGLONG closedMenuAt_ = 0;
    void OpenAppMenu(int which);      // an index into front_->menus, or kMenuMore
    // While one of the app's menus is open: the pointer looked at, to open the title it moves onto.
    static constexpr UINT_PTR kMenuTimer = 0x4D37;
    static constexpr UINT kMenuMs = 40;
    float LayoutLeftIsland(float x);               // menu_bar_front.cpp
    void LayoutAppMenus(float x, float limit);
    void PaintLeftEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink);
    int MenuAt(POINT screen) const;   // the title under the pointer (as OpenAppMenu takes it), -1: none
    D2D1_RECT_F islands_[2]{}; // left and right, window DIP; empty: none
    Row lastRow_;              // as onRowChanged last told it
    void NotifyRow();
    std::vector<std::wstring> shownItems_;
    AppBarStrip appBar_;
    RECT rect_{};    // screen px
    HMONITOR monitor_ = nullptr;
    float scale_ = 1;
    std::vector<Item> items_;
    size_t titleCount_ = 0;
    InkFade titleInk_{.durationMs = kStatusInkFadeMs}, statusInk_{.durationMs = kStatusInkFadeMs};
    int pressed_ = -1; // the entry held down
    int hover_ = -1;   // the entry under the pointer (a grey plate answers it)
    bool tracking_ = false;
    SystemStatus status_;
    std::wstring ime_;
    int unread_ = 0;
    bool statusCapsule_ = false;
    bool notifyInClock_ = false;
    float ClockBadgeWidth() const; // room right of the clock for its unread count, 0 for none
    void PaintClockBadge(Canvas& c, const Item& it);
    // The tray entry: dropdown `•••` (Popup) or click-locked inline expansion `‹` / `›` (menu_bar_status.cpp).
    enum class InlineTrayPart { None, Overflow, Icon, Chevron };
    struct InlineTrayHit {
        InlineTrayPart part = InlineTrayPart::None;
        size_t iconIndex = 0;
        D2D1_RECT_F dipRect{};
        RECT screenRect{};
    };
    static constexpr float kInlineIcon = 16, kInlinePitch = 26;
    MenuBarTrayStyle trayStyle_ = MenuBarTrayStyle::Popup;
    std::vector<std::shared_ptr<const TrayIcon>> inlineTray_;
    size_t inlineVisible_ = 0;
    bool inlineOverflow_ = false;
    motion::Follow trayOpen_;
    bool trayWanted_ = false;
    int trayWatcherToken_ = 0;
    InlineTrayPart inlineHoverPart_ = InlineTrayPart::None;
    size_t inlineHoverIcon_ = 0;
    POINT pointer_{-1, -1}; // client px, the last the bar heard of
    float InlineTrayWidth() const;
    void PaintTrayDots(Canvas& c, float cx, float cy, D2D1_COLOR_F ink) const;
    void PaintTrayEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink, D2D1_COLOR_F plate);
    bool StepInlineTray(double nowMs); // true while it opens or closes
    void ToggleInlineTray(RECT anchor);
    void CloseInlineTray();
    void OnTrayOutsideClick(POINT screen);
    void RemoveTrayWatcher();
    void RefreshInlineTray();
    InlineTrayHit InlineTrayHitAt(POINT pt) const;
    // The inline tray icon at `pt` (client px) and its cell (screen px), or null.
    std::shared_ptr<const TrayIcon> InlineTrayAt(POINT pt, RECT* cell) const;
    float StatusCapsuleWidth(Label& label) const; // menu_bar_status.cpp
    float NetworkMarkWidth() const;
    void PaintNetworkMark(Canvas& c, float cx, float mid, D2D1_COLOR_F ink) const;
    void PaintStatusCapsule(Canvas& c, const Item& it, D2D1_COLOR_F ink);
    bool dnd_ = false;
    std::shared_ptr<MusicFeed> musicFeed_;
    bool musicShown_ = false;
    std::wstring musicTip_;
    MusicBars musicBars_;
    double musicMs_ = 0; // the bars' last step (ClockMs)
    std::wstring clock_;
    winrt::com_ptr<IDWriteFactory> dwrite_; // measuring the titles
    std::unique_ptr<WeatherSource> weatherSource_;
    Weather weather_;
    WeatherLocationOverride weatherLocation_;
    // Bluetooth: read on a worker every little while (the radio APIs block).
    std::thread radioThread_;
    HANDLE radioQuit_ = nullptr;
    bool btPresent_ = false, btOn_ = false;
    // Optional telemetry: polled only while enabled on the owning menu bar.
    NetworkMonitor net_;
    MenuBarNetSpeed netSpeed_;
    std::thread sysmonThread_;
    HANDLE sysmonQuit_ = nullptr;
    MenuBarSysMon sysMon_;
    std::vector<PinnedApp> apps_;
    std::vector<std::pair<std::wstring, std::wstring>> appIds_; // appIdentity of each
    std::vector<IconImage> appIcons_; // by apps_, once read (empty meanwhile)
    std::vector<AppSlot> appSlots_;   // expanded slots (N instances -> N slots)
    std::vector<SlotBitmapCache> slotBitmapCache_;
    unsigned iconGen_ = 0; // a new list of apps: icons read anew
    std::unique_ptr<Surface> tooltip_;
    std::wstring hoverTipText_;
    D2D1_SIZE_F hoverTipSize_{};
    int hoverTipItem_ = -1;
};

} // namespace vitro
