// Desktop widgets after macOS's (Sonoma and later): pieces of the bar's glass
// on the desktop, in a grid on the selected desktop display whose halves hug its edges. They
// stand just above the desktop, below normal windows; during Show Desktop they
// sit at the bottom of the topmost band (above the raised desktop, below bars,
// menus, and popups), always clear glass with its ink and a few of macOS's
// colours (widget_faces). Drag one to move it (it snaps to the
// grid), or by its bottom corner to resize it; right-click for its sizes, to
// remove it or to add another. Notes and reminders take typing (the input
// method too) after a click. The layout and the widgets' content are saved in
// %LOCALAPPDATA%\Vitro\widgets.json.
#pragma once

#include "bar_edge.h"
#include "shell/app_catalog.h"
#include "ui/glass_menu.h"
#include "ui/widget_faces.h"
#include "ui/widget_registry.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vitro {
namespace accounts {
class AccountService;
}

class OffscreenCanvas;
struct WidgetStackPlan;

struct WidgetLocationConfig {
    bool manual = false;
    std::wstring country;
    std::wstring region;
    std::wstring city;
    std::wstring coords;
    std::wstring timezone;

    bool operator==(const WidgetLocationConfig&) const = default;
};

struct WidgetDisplay {
    std::wstring id;
    HMONITOR monitor = nullptr;
    RECT bounds{};
    RECT work{};
    bool primary = false;
    // Stage Manager's strip on this display (-1 left, +1 right, 0 none): the grid leaves it room (#255).
    int stageSide = 0;
    std::optional<BarEdge> barEdge = BarEdge::Bottom;
    float scale = 0.f; // <= 0: resolved via PopupScale(work)
};

struct WidgetRecord {
    WidgetKind kind = WidgetKind::Calendar;
    WidgetSpan span;
    int col = 0, row = 0;
    std::wstring display;
    WidgetContent content;
};

struct WidgetLayoutData {
    std::vector<WidgetRecord> widgets;
    std::vector<std::wstring> seededDisplays;
};

struct WidgetPlacement {
    std::wstring display;
    WidgetSpan span;
    int col = 0, row = 0;
};

struct WidgetDropTarget {
    std::wstring display;
    int col = 0, row = 0;
    bool changed = false;
};

RECT WidgetDisplayWorkArea(const WidgetDisplay& display);
float WidgetDisplayScale(const WidgetDisplay& display);
int WidgetDisplayCols(const WidgetDisplay& display);
int WidgetDisplayRows(const WidgetDisplay& display);
RECT WidgetDisplayCellRect(const WidgetDisplay& display, int col, int row, WidgetSpan span, bool onRight);
WidgetContent CopyWidgetContent(const WidgetContent& src);
bool ParseWidgetLayoutJson(const std::wstring& text, const std::wstring& desktopDisplayId, WidgetLayoutData& out);
std::wstring SerializeWidgetLayoutJson(const WidgetLayoutData& data);
bool SeedMissingWidgetDisplays(std::vector<WidgetRecord>& widgets, std::vector<std::wstring>& seededDisplays, const std::vector<WidgetDisplay>& displays,
                               const std::wstring& desktopDisplayId, bool allDisplays);
WidgetDropTarget ResolveWidgetDropTarget(const std::vector<WidgetDisplay>& activeDisplays, const std::wstring& sourceDisplay, int sourceCol, int sourceRow,
                                         WidgetSpan span, RECT droppedRect, POINT releasePoint, bool onRight, const std::vector<WidgetPlacement>& occupied);

class DesktopWidgets {
public:
    explicit DesktopWidgets(HINSTANCE instance);
    ~DesktopWidgets();
    DesktopWidgets(const DesktopWidgets&) = delete;
    DesktopWidgets& operator=(const DesktopWidgets&) = delete;

    void SetEnabled(bool on);
    void SetStatus(const SystemStatus& status);
    void SetOnRight(bool onRight);
    // Connected displays with per-display stage side and bar edge, the resolved desktop display ID,
    // and whether widgets appear on every connected display ("all") or only the desktop display ("desktop").
    void SetDisplays(std::vector<WidgetDisplay> displays, std::wstring desktopDisplayId, bool allDisplays, bool refresh = false);
    void SetMaterial(WidgetMaterial material);
    void SetLocation(const WidgetLocationConfig& location);
    // A language change: the weather's labels are fetched, so fetch them again and repaint.
    void ReloadLanguage();
    // widgets.json was replaced (a snapshot restored): the widgets as it says; what was being typed is dropped.
    void ReloadLayout();
    // Adds a widget in the first free place on `displayId` (or pending widget-menu target / desktop display); false when there is no room.
    bool Add(WidgetKind kind, WidgetSpan span, const std::wstring& displayId = {});
    void ClearAddTarget();
    void OnShellRestart();
    // A kind by its name in widgets.json and the settings app's add-widget request.
    static bool ParseKindName(const std::wstring& kind, WidgetKind& outKind);
    // A widget of kind at span as the desktop would show it now, off screen, as a PNG at scale px
    // per DIP: its content over clear glass, in dark or light ink, with what `example` gives it in place
    // of Core's own (widget_preview.cpp; the settings app's gallery and map, dev_docs/06-core-previews.md).
    // Empty when it could not be drawn.
    // The widget saved with its top left cell at (`col`, `row`) of `display` (as widgets.json has it): given
    // `span`, or removed (the settings app's widget-resize and widget-remove). False when there is no such
    // widget, its kind has no such span, or the span has no room on its display.
    bool ResizeAt(const std::wstring& display, int col, int row, WidgetSpan span);
    bool RemoveAt(const std::wstring& display, int col, int row);
    std::vector<uint8_t> RenderFacePng(WidgetKind kind, WidgetSpan span, bool darkInk, float scale, const WidgetFaceExample& example = {});
    // Other windows of the widgets' layer (the desktop fences): while active, restacked with the
    // widgets just above the desktop, whether the widgets are on or not. `windows` lists those
    // showing now. Their own WM_WINDOWPOSCHANGING keeps the z-order unless Restacking().
    void SetCompanions(std::function<std::vector<HWND>()> windows);
    void SetCompanionsActive(bool on);
    void RequestRestack();
    bool Restacking() const { return zMoving_; }

    std::function<void()> onCalendar;    // a calendar widget was clicked
    std::function<void()> onAccountBook;
    std::shared_ptr<accounts::AccountService> accounts; // the AI Account Book card's source
    std::function<void()> onAddWidgets;  // "添加小组件…": the settings app's widget gallery
    std::function<void()> onStatusRequest;
    GlassMenu* menu = nullptr;           // a widget's menu (main's)

private:
    struct Widget;
    static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    static LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK EditHostProc(HWND, UINT, WPARAM, LPARAM);
    bool EnsureEditHost();
    void DestroyEditHost();
    void SyncEditHostRect(const Widget& w) const;
    void EndAnyEdit(const Widget* except = nullptr);
    bool ShouldStayVisible(const Widget& w) const;
    void OnHostTimer(WPARAM timerId);
    void BlinkCaret();
    void InvalidateFeed(WidgetFeed feed); // repaints the widgets showing that read it
    void UpdateUsage(bool refresh);
    bool Shows(WidgetFeed feed) const;    // a widget reading it shows
    SYSTEMTIME ResolveWidgetClockTime() const;
    std::wstring ResolveWidgetCity() const;
    void Build();
    void BuildWidget(Widget& w);
    void Clear();
    void EnsureDisplays();
    void Load();
    bool SeedActiveDisplays();
    bool AddLoadedWidget(WidgetKind kind, WidgetSpan span, int col, int row, const std::wstring& display, const WidgetContent& content);
    bool LoadFromJson(const std::wstring& text);
    void LoadDefaults();
    void Save() const;
    void SaveSoon(); // while typing
    Widget& Create(WidgetKind kind, WidgetSpan span, int col, int row, const std::wstring& display);
    bool Has(const Widget* w) const;
    Widget* SavedAt(const std::wstring& display, int col, int row) const; // the widget saved at that cell, or nullptr
    void Remove(Widget& w);
    void RemoveNow(Widget& w);
    void Resize(Widget& w, WidgetSpan span);
    const WidgetDisplay* FindDisplay(const std::wstring& id) const;
    const WidgetDisplay* FindActiveDisplay(const std::wstring& id) const;
    bool IsDisplayActive(const std::wstring& id) const;
    float ScaleFor(const std::wstring& id) const;
    bool Fits(const WidgetDisplay& display, int col, int row, WidgetSpan span, const Widget* except) const;
    bool FreeCellNear(const WidgetDisplay& display, float col, float row, WidgetSpan span, const Widget* except, int& outCol, int& outRow) const;
    void Place(Widget& w, bool glide);
    void RefitToGrid(bool glide);
    void ApplyRefit(Widget& w, const WidgetGridSlot& slot, bool glide, bool& visibilityChanged, bool& anyRestored);
    void Glide();
    void PinSentinelBottom();
    void ParkTopmostFloor();
    void ScheduleRestackFollowup();
    void Restack();
    void OnDisplayChanged();
    void LogRestackAnomaly(const WidgetStackPlan& plan, HWND fg, DWORD swpErr, bool transition, bool restoredVisibility);
    void Tick();
    bool IsOurs(HWND h) const;
    // Bottom corner grips: -1 on the left, 1 on the right, 0 outside either grip.
    int GripAt(const Widget& w, POINT screen) const;
    void DragSize(Widget& w, POINT screen);
    int SideKeepingColumn(const Widget& w, const WidgetDisplay& display, WidgetSpan span) const;
    static void PaintSpanBadge(Canvas& c, WidgetSpan span, float width, float height);
    LRESULT MouseActivate(const Widget& w, LPARAM lp) const;
    bool UpdateCursor(const Widget& w, LPARAM lp, LRESULT& r) const;
    bool Message(Widget& w, UINT m, WPARAM wp, LPARAM lp, LRESULT& r);
    bool OnWindowPosChanging(Widget& w, WINDOWPOS* pos);
    void UpdateLayer(); // the hooks and timers that keep the layer in place: while widgets or companions are on
    bool NeedsVisibilityRestore(const Widget& w) const;
    bool OnMouseWheel(Widget& w, WPARAM wp) const;
    bool OnMouseLeave(Widget& w) const;
    bool OnLButtonDown(Widget& w);
    bool OnMouseMove(Widget& w);
    bool OnLButtonUpOrCapture(Widget& w, UINT m, LPARAM lp);
    void FinishResize(Widget& w);
    void FinishDrag(Widget& w);
    void AttachDropTarget(Widget& w);
    void DetachDropTarget(Widget& w);
    void OnFileDropHover(Widget* w, bool hovering);
    void OnFileDrop(Widget* w, const std::vector<std::wstring>& paths);
    void Menu(Widget& w, bool accountsOnly = false);
    void TextCommand(Widget& w, int cmd, size_t caret, size_t anchor);
    void Activate(Widget& w);
    void Execute(Widget& w, const WidgetCommand& cmd, POINT at); // what a widget asked for: a click, its own menu entries
    void Paint(Widget& w, Canvas& c);
    static void PaintShadow(Widget& w, Canvas& c, D2D1_RECT_F face);
    // Notes and reminders: a click starts typing, keys edit, losing the focus ends it.
    void Click(Widget& w, POINT content);
    void StartEdit(Widget& w, int item);
    void EndEdit(Widget& w, bool restoreForeground = true);
    bool Key(Widget& w, UINT m, WPARAM wp);
    bool HandleKeyDown(Widget& w, std::wstring& text, WPARAM wp, bool& changed);
    bool HandleKeyChar(Widget& w, std::wstring& text, wchar_t ch, bool& changed);
    bool HandleEnter(Widget& w, std::wstring& text, bool& changed);
    bool PasteClipboard(Widget& w);
    // Notes: the pointer's place turned into the caret at the next paint; the selection, and its copy.
    void PlaceCaret(Widget& w, bool extend);
    bool EraseSelection(Widget& w);
    bool CopySelection(Widget& w) const;
    void Insert(Widget& w, const std::wstring& s);
    void PlaceImeWindow(Widget& w);
    void PickCity(Widget& w, POINT at);
    void SampleSystem();
    bool ActivateHit(Widget& w);   // one of its own controls (HitWidget): true when one was hit

    friend struct DesktopWidgetsTestAccess;

    HINSTANCE instance_;
    HWND host_ = nullptr; // timers, the menu's owner
    HWND editHost_ = nullptr; // card-sized click-through focus/IME proxy while editing
    HWND prevForeground_ = nullptr;
    Widget* editingWidget_ = nullptr;
    HWND zSentinel_ = nullptr; // dedicated invisible 0x0 bottom sentinel
    HWND topmostFloor_ = nullptr; // dedicated invisible 0x0 topmost-band anchor
    HWINEVENTHOOK hook_ = nullptr, minHook_ = nullptr, showHook_ = nullptr, uncloakHook_ = nullptr;
    bool enabled_ = false;
    bool layerOn_ = false;
    bool companionsOn_ = false;
    std::function<std::vector<HWND>()> companions_;
    bool onRight_ = false;
    bool allDisplays_ = false;
    std::wstring desktopDisplayId_;
    std::vector<WidgetDisplay> displays_;
    std::vector<std::wstring> seededDisplays_;
    std::wstring addTargetDisplay_;
    HWND addTargetWindow_ = nullptr;
    bool oleReady_ = false;
    std::vector<std::unique_ptr<Widget>> widgets_;
    WidgetWorld world_;
    uint64_t accountsSeen_ = 0;  // AccountService::Version shown
    int64_t accountsMinute_ = 0; // the countdowns' minute shown
    WidgetLocationConfig location_;
    WidgetMaterial material_ = WidgetMaterial::Glass;
    std::unique_ptr<OffscreenCanvas> preview_; // RenderFacePng's, made on first use
    std::unique_ptr<WeatherSource> weather_;
    std::unique_ptr<BluetoothBatteries> bluetooth_;
    std::unique_ptr<StorageStatus> storage_; // the disks' and the Recycle Bin's
    std::unique_ptr<NetworkMonitor> network_;
    ChineseCalendar lunar_;
    int lastMinute_ = -1;
    uint64_t cpuIdle_ = 0, cpuTotal_ = 0; // the last GetSystemTimes
    bool diskSampled_ = false;
    ULONGLONG lastDiskSampleMs_ = 0;
    bool restackPosted_ = false;
    bool safetyDirty_ = false;
    bool wasShowDesktop_ = false;
    int restackFollowupStage_ = 0;
    ULONGLONG lastRestackLog_ = 0;
    std::wstring lastRestackSig_;
    // Only Restack may change a widget's place in the z-order: anything else
    // (showing the window, a click, the system) is held back in WM_WINDOWPOSCHANGING.
    bool zMoving_ = false;
};

} // namespace vitro
