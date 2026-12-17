#include "ui/launchpad.h"

#include "clock.h"
#include "localization.h"
#include "shell/keyboard_hook.h"
#include "shell/launchpad_categories.h"
#include "shell/system_search.h"
#include "ui/launchpad_page_ids.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>

namespace vitro {

namespace launchpad {

constexpr double kOpenMs = 300, kCloseMs = 200, kCatRevealMs = 200;
constexpr double kLoadWaitMs = 4000; // the longest the spinner waits for the icons
// The window: about two thirds of the work area, within these bounds (DIP), and 24 DIP clear of its edges.
constexpr float kMinW = 680, kMaxW = 960, kMinH = 480, kMaxH = 660, kMinRadius = 26, kClear = 24, kWindowInset = 14;
constexpr float kVeil = 0.45f; // launchpadMaterial tint: the black over the glass
constexpr float kSearchH = 36;
constexpr float kLabel = 12.5f, kLabelH = 18, kLabelGap = 8;
constexpr float kDotH = 6, kDotActiveW = 18, kDotGap = 8;
constexpr motion::Spring kPageSpring{0.42f, 0.9f};

} // namespace launchpad

using namespace launchpad;

namespace {

D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

} // namespace

Launchpad::Launchpad(HINSTANCE instance, AppCatalog& catalog) : surface_(instance, L"Vitro Launchpad", true, kWindowInset), catalog_(catalog)
{
    surface_.SetMaterial(MaterialSurface::Launchpad);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] {
        if (!DialogOpen())
            Close(false);
    };
}

Launchpad::~Launchpad()
{
    if (alive_)
        *alive_ = false;
    if (dialogState_)
        *dialogState_ = false;
    if (mouseWatcherToken_ > 0)
        KeyboardHook::Instance().RemoveMouseDownWatcher(std::exchange(mouseWatcherToken_, 0));
    if (auto done = std::exchange(pickDone_, {}))
        done(std::nullopt);
}

void Launchpad::Open(RECT work, HWND previous)
{
    if (DialogOpen())
        return;
    if (auto done = std::exchange(pickDone_, {})) // opened anew while apps were chosen for another list
        done(std::nullopt);
    previous_ = previous;
    layout_ = LoadLaunchpadLayout();
    if (!layout_.categoriesInitialized)
        layout_.categories = DefaultLaunchpadCategories();
    activeCategory_ = kAllCategoryId;
    pickCategory_.clear();
    picked_.clear();
    pickedBefore_.clear();
    pickOrder_.clear();
    catScrollX_ = catMaxScroll_ = 0.f;
    ensureCatVisible_ = false;
    catDragHover_ = -1;
    lifted_ = -1;
    liftedFromFolder_ = dragInFolder_ = false;
    mergeTarget_ = dragPendingSlot_ = -1;
    dragEdge_ = 0;
    stale_ = false;
    inlineEdit_ = InlineEdit::None;
    editCatId_.clear();
    nameDraft_.clear();
    tilePos_.clear();
    BuildStartFolderMap();
    apps_ = LaunchableApps();
    Split();
    openFolder_.clear();
    query_.clear();
    composition_.clear();
    searchFocused_ = false;
    caretX_ = 0;
    shown_.clear();
    Size(work);
    iconPx_ = IconPx(work);
    const float s = PopupScale(work);
    const LONG cx = (work.left + work.right) / 2, cy = (work.top + work.bottom) / 2;
    const LONG halfW = std::lround(w_ * s / 2), halfH = std::lround(h_ * s / 2);
    const RECT rect = full_ ? Monitor(work) : RECT{cx - halfW, cy - halfH, cx + halfW, cy + halfH};
    page_ = 0;
    pageShown_ = pageSpeed_ = 0;
    sel_ = hover_ = pressed_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    down_ = dragging_ = closing_ = launched_ = false;
    wheel_ = 0;
    hoverAnim_.clear();
    KillTimer(surface_.Hwnd(), kCloseTimer);
    openedMs_ = lastPaint_ = revealedMs_ = ClockMs();
    gridRevealMs_ = 0;
    pageIconIds_ = PageIconIds(page_);
    loading_ = !pageIconIds_.empty() && !catalog_.IconsReady(pageIconIds_, iconPx_); // current page icons first
    surface_.SetInset(full_ ? 0.f : kWindowInset);
    surface_.SetRadius(Radius());
    surface_.SetRegion({}); // Restore the full sheet before it becomes interactive.
    surface_.Show(rect, true, POINT{cx, cy}, false);
    if (mouseWatcherToken_ <= 0)
        mouseWatcherToken_ = KeyboardHook::Instance().AddMouseDownWatcher(surface_.Hwnd(), kOutsideClickMsg);
    UpdatePageTargets(false);
    PublishGlass(openedMs_);
    if (const UINT blink = GetCaretBlinkTime(); blink != INFINITE)
        SetTimer(surface_.Hwnd(), kCaretTimer, std::max(1u, blink), nullptr);
    PlaceIme();
    catalog_.Refresh();
}

void Launchpad::SetHideLabels(bool on)
{
    if (hideLabels_ == on)
        return;
    hideLabels_ = on;
    if (surface_.Visible())
        surface_.Invalidate();
}

void Launchpad::Size(RECT work)
{
    const float s = PopupScale(work);
    if (full_) { // the monitor, the bar's included
        const RECT m = Monitor(work);
        w_ = float(m.right - m.left) / s;
        h_ = float(m.bottom - m.top) / s;
        grid_ = ComputeLaunchpadGrid(w_, h_, true);
        return;
    }
    const float workW = float(work.right - work.left) / s, workH = float(work.bottom - work.top) / s;
    w_ = std::min(std::clamp(workW * 0.62f, kMinW, kMaxW), workW - 2 * kClear);
    h_ = std::min(std::clamp(workH * 0.66f, kMinH, kMaxH), workH - 2 * kClear);
    grid_ = ComputeLaunchpadGrid(w_, h_);
}

RECT Launchpad::Monitor(RECT work)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&work, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

std::vector<CatalogApp> Launchpad::LaunchableApps()
{
    std::vector<CatalogApp> apps = catalog_.Apps();
    std::erase_if(apps, [](const CatalogApp& a) { return !AppCatalog::IsLaunchable(a); });
    // Windows' own places among them, named and drawn by Windows (ReadPlaces): This PC, the Recycle Bin, the
    // network and Control Panel; the user's folders stay in File Explorer.
    systemSearch_.clear();
    for (CatalogApp& app : catalog_.StartApps()) {
        if (!app.searchOnly)
            continue;
        if (app.id == L"shell:MyComputerFolder" || app.id == L"shell:RecycleBinFolder" || app.id == L"shell:NetworkPlacesFolder" ||
            app.id == L"shell:ControlPanelFolder")
            apps.push_back(std::move(app));
        else
            systemSearch_.push_back(std::move(app));
    }
    // As on macOS: Windows' own first, then the apps in the order they came (by name among equals).
    std::ranges::stable_sort(apps, {}, &CatalogApp::installed);
    for (const LaunchpadCustomApp& custom : layout_.customApps) {
        if (custom.path.empty())
            continue;
        if (std::ranges::any_of(apps, [&](const CatalogApp& a) { return SameLaunchpadId(a.id, custom.path); }))
            continue;
        apps.push_back(BuildCachedCustomCatalogApp(custom.path, custom.name, custom.target, custom.args, custom.aumid, custom.workDir));
    }
    return apps;
}

std::vector<std::wstring> Launchpad::PageIconIds(int page) const
{
    return ExpandLaunchpadPageIds(Shown(), page, grid_.perPage, [&](std::wstring_view id) { return FolderApps(id); });
}

void Launchpad::UpdatePageTargets(bool prioritize)
{
    pageIconIds_ = PageIconIds(page_);
    if (!surface_.Visible() || closing_)
        return;
    std::vector<std::wstring> adjacent;
    const int pages = Pages();
    if (page_ + 1 < pages)
        adjacent = PageIconIds(page_ + 1);
    if (page_ > 0) {
        std::vector<std::wstring> prev = PageIconIds(page_ - 1);
        adjacent.insert(adjacent.end(), prev.begin(), prev.end());
    }
    catalog_.SetAheadIcons(adjacent, iconPx_);
    if (prioritize && !pageIconIds_.empty())
        catalog_.IconsReady(pageIconIds_, iconPx_);
}

int Launchpad::IconPx(RECT work) const { return int(std::lround(grid_.iconDip * PopupScale(work))); }

void Launchpad::Prewarm(RECT work)
{
    if (surface_.Visible() || !catalog_.Loaded())
        return;
    layout_ = LoadLaunchpadLayout();
    if (!layout_.categoriesInitialized)
        layout_.categories = DefaultLaunchpadCategories();
    activeCategory_ = kAllCategoryId;
    BuildStartFolderMap();
    apps_ = LaunchableApps();
    Split();
    Size(work);
    const int px = IconPx(work);
    auto lookup = [&](std::wstring_view id) { return FolderApps(id); };
    std::vector<std::wstring> page0 = ExpandLaunchpadPageIds(tiles_, 0, grid_.perPage, lookup);
    std::vector<std::wstring> page1 =
        PageCount(tiles_.size(), grid_.perPage) > 1 ? ExpandLaunchpadPageIds(tiles_, 1, grid_.perPage, lookup) : std::vector<std::wstring>{};
    std::vector<std::wstring> keyIds = page0;
    keyIds.insert(keyIds.end(), page1.begin(), page1.end());
    if (prewarmed_ == std::make_pair(px, keyIds))
        return;
    prewarmed_ = {px, std::move(keyIds)};
    catalog_.SetAheadIcons(page0, px);
    if (!page1.empty())
        catalog_.PrefetchIcons(page1, px);
}

void Launchpad::Close(bool launched)
{
    if (DialogOpen() || !surface_.Visible() || closing_)
        return;
    if (pickCategory_ == kExternalPick) {
        FinishExternalPick(false); // closes Launchpad, the list hears nothing was chosen
        return;
    }
    closing_ = true;
    launched_ = launched;
    if (mouseWatcherToken_ > 0)
        KeyboardHook::Instance().RemoveMouseDownWatcher(std::exchange(mouseWatcherToken_, 0));
    KillTimer(surface_.Hwnd(), kCaretTimer);
    down_ = dragging_ = false;
    pressed_ = -1;
    CancelDrag();
    if (GetCapture() == surface_.Hwnd())
        ReleaseCapture();
    closedMs_ = ClockMs();
    lastClosed_ = GetTickCount64();
    composition_.clear();
    searchFocused_ = false;
    inlineEdit_ = InlineEdit::None;
    editCatId_.clear();
    SetTimer(surface_.Hwnd(), kCloseTimer, UINT(kCloseMs) + 20, nullptr);
    surface_.Invalidate();
}

void Launchpad::Finish()
{
    KillTimer(surface_.Hwnd(), kCloseTimer);
    closing_ = false;
    // The topmost HWND survives closing and display changes. Drop its hit area
    // once the fade ends, even when the sheet covered the entire monitor.
    surface_.SetRegionNone();
    surface_.Hide(false); // the sheet has already faded
    catalog_.SetVisibleIcons(VisibleIconsOwner::Launchpad, {});
    askedIcons_.clear();
    if (!launched_ && previous_ && IsWindow(previous_)) {
        const HWND fg = GetForegroundWindow();
        wchar_t cls[64] = {};
        if (fg && fg != surface_.Hwnd())
            GetClassNameW(fg, cls, int(std::size(cls)));
        if (!fg || fg == surface_.Hwnd() || std::wstring_view(cls) == L"VitroBarInput")
            SetForegroundWindow(previous_);
    }
}

void Launchpad::Refresh(bool listChanged)
{
    if (!surface_.Visible() || closing_)
        return;
    if (listChanged) {
        if (lifted_ >= 0) {
            stale_ = true;
            return;
        }
        auto apps = LaunchableApps();
        const bool changed = apps.size() != apps_.size() || !std::equal(apps.begin(), apps.end(), apps_.begin(), [](const CatalogApp& a, const CatalogApp& b) {
                                 return a.id == b.id && a.name == b.name && a.system == b.system && a.microsoft == b.microsoft;
                             });
        if (changed) {
            BuildStartFolderMap();
            apps_ = std::move(apps);
            Split();
            if (!openFolder_.empty()) {
                const auto* folder = FolderApps(openFolder_);
                if (!folder || folder->empty())
                    openFolder_.clear();
            }
            page_ = std::min(page_, Pages() - 1);
            if (query_.empty())
                UpdatePageTargets(true);
        }
        if (!query_.empty())
            Filter(); // the Windows search index may have changed without changing the grid
    }
    surface_.Invalidate();
}

void Launchpad::Filter()
{
    shown_.clear();
    const AppCatalog::PreparedQuery q = AppCatalog::PrepareQuery(query_);
    for (const auto& app : apps_)
        if (!Hidden(app.id) && AppCatalog::MatchesPrepared(app, q))
            shown_.push_back(app);
    if (!Picking() && !query_.empty()) {
        for (const auto& app : systemSearch_)
            if (AppCatalog::MatchesPrepared(app, q))
                shown_.push_back(app);
        FilterHiddenSystemSearchResults(shown_, apps_, layout_.hidden);
        DeduplicateSystemSearchResults(shown_);
    }
    page_ = 0;
    pageShown_ = pageSpeed_ = 0;
    sel_ = query_.empty() || shown_.empty() ? -1 : 0; // Enter opens the best match
    hover_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    UpdatePageTargets(true);
}

const std::vector<CatalogApp>* Launchpad::FolderApps(std::wstring_view id) const
{
    if (id == kFolderId)
        return &system_;
    if (id == kMicrosoftFolderId)
        return &microsoft_;
    if (auto it = customFolders_.find(std::wstring(id)); it != customFolders_.end())
        return &it->second;
    return nullptr;
}

std::wstring Launchpad::FolderTitle(std::wstring_view id) const
{
    if (id == kMicrosoftFolderId)
        return Tr(L"Microsoft apps");
    if (id == kFolderId)
        return Tr(L"System apps");
    if (auto it = customFolderNames_.find(std::wstring(id)); it != customFolderNames_.end() && !it->second.empty())
        return it->second;
    return Tr(L"New folder");
}

bool Launchpad::Hidden(const std::wstring& id) const
{
    return std::ranges::any_of(layout_.hidden, [&](const std::wstring& hiddenId) { return SameLaunchpadId(hiddenId, id); });
}

void Launchpad::SplitCustomFolders(const std::map<std::wstring, const CatalogApp*>& byId, const std::vector<LaunchpadFolder>& folders,
                                   std::set<std::wstring>& grouped)
{
    for (const LaunchpadFolder& f : folders) {
        if (!IsCustomFolder(f.id))
            continue;
        std::vector<CatalogApp> members;
        for (const std::wstring& appId : f.apps) {
            const std::wstring key = NormalizeLaunchpadId(appId);
            if (auto it = byId.find(key); it != byId.end() && grouped.insert(key).second)
                members.push_back(*it->second);
        }
        if (members.empty())
            continue;
        const std::wstring title = f.name.empty() ? Tr(L"New folder") : f.name;
        customFolderNames_[f.id] = title;
        customFolders_[f.id] = std::move(members);
        tiles_.push_back(CatalogApp{.name = title, .id = f.id});
    }
}

// The built-in folders as arranged first; then each app by its kind, unless it was taken out onto the
// grid (the root order names it).
void Launchpad::SplitBuiltInFolders(const std::map<std::wstring, const CatalogApp*>& byId, std::set<std::wstring>& grouped)
{
    for (const LaunchpadFolder& f : layout_.folders) {
        if (!IsBuiltInFolder(f.id))
            continue;
        auto& members = f.id == kFolderId ? system_ : microsoft_;
        for (const std::wstring& appId : f.apps)
            if (auto it = byId.find(NormalizeLaunchpadId(appId)); it != byId.end() && grouped.insert(it->first).second)
                members.push_back(*it->second);
    }
    std::set<std::wstring> onGrid;
    for (const std::wstring& id : layout_.order)
        onGrid.insert(NormalizeLaunchpadId(id));
    for (const CatalogApp& app : apps_) {
        const std::wstring key = NormalizeLaunchpadId(app.id);
        if (Hidden(app.id) || grouped.contains(key))
            continue;
        const bool kept = !onGrid.contains(key);
        (kept && app.system ? system_ : kept && app.microsoft ? microsoft_ : tiles_).push_back(app);
    }
}

// Built-in utilities go into System apps, built-in Microsoft tools into Microsoft apps, user folders hold grouped apps.
void Launchpad::Split()
{
    tiles_.clear();
    microsoft_.clear();
    system_.clear();
    customFolders_.clear();
    customFolderNames_.clear();
    const LaunchpadCategory* cat = ActiveCategory();
    if (activeCategory_ != kAllCategoryId && !cat)
        activeCategory_ = kAllCategoryId;
    std::map<std::wstring, const CatalogApp*> byId;
    for (const CatalogApp& app : apps_)
        if (!Hidden(app.id) && (!cat || AppInLaunchpadCategory(app, StartFolderFor(app.id), *cat)))
            byId.emplace(NormalizeLaunchpadId(app.id), &app);
    std::set<std::wstring> grouped;
    SplitCustomFolders(byId, cat ? cat->folders : layout_.folders, grouped);
    if (!cat) {
        SplitBuiltInFolders(byId, grouped);
        if (!microsoft_.empty())
            tiles_.push_back(CatalogApp{.name = Tr(L"Microsoft apps"), .id = kMicrosoftFolderId});
        if (!system_.empty())
            tiles_.push_back(CatalogApp{.name = Tr(L"System apps"), .id = kFolderId});
    } else {
        for (const CatalogApp& app : apps_) {
            const std::wstring key = NormalizeLaunchpadId(app.id);
            if (byId.contains(key) && !grouped.contains(key))
                tiles_.push_back(app);
        }
    }
    ApplyOrder();
}

void Launchpad::ShowFolder(const std::wstring& id)
{
    if (inlineEdit_ != InlineEdit::None)
        FinishInlineEdit(false);
    const std::wstring closing = openFolder_;
    openFolder_ = id;
    sel_ = hover_ = pressed_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    hoverAnim_.clear();
    revealedMs_ = ClockMs(); // its apps settle in as the pages' did
    if (!id.empty()) {
        page_ = 0;
    } else {
        auto it = std::ranges::find(tiles_, std::wstring_view(closing), &CatalogApp::id);
        const int idx = it != tiles_.end() ? int(it - tiles_.begin()) : int(tiles_.size()) - 1;
        page_ = std::clamp(idx / std::max(1, grid_.perPage), 0, Pages() - 1);
    }
    pageShown_ = float(page_);
    pageSpeed_ = 0;
    UpdatePageTargets(true);
    surface_.Invalidate();
}

int Launchpad::Pages() const
{
    const bool dragHere = lifted_ >= 0 && Arranging() && (dragInFolder_ ? openFolder_ == dragFolderId_ : openFolder_.empty());
    const size_t n = dragHere ? DragOrder().size() : Shown().size() + (ShowsAddTile() ? 1 : 0);
    return std::max(1, PageCount(n, grid_.perPage));
}

float Launchpad::OpenAmount(double now) const
{
    if (closing_)
        return 1 - motion::EaseOut(float((now - closedMs_) / kCloseMs));
    return motion::EaseOut(float((now - openedMs_) / kOpenMs));
}

D2D1_RECT_F Launchpad::Cell(int slot) const
{
    const int row = slot / grid_.cols, col = slot % grid_.cols;
    const float x = grid_.gridLeft + float(col) * grid_.cellW, y = grid_.gridTop + float(row) * grid_.cellH;
    return D2D1::RectF(x, y, x + grid_.cellW, y + grid_.cellH);
}

D2D1_RECT_F Launchpad::SearchRect() const
{
    const auto footer = ComputeLaunchpadFooter(w_, !Picking() && onSystemMenu);
    const float top = ComputeLaunchpadBands(h_, full_).searchTop;
    return D2D1::RectF(footer.left, top, footer.left + footer.searchWidth, top + kSearchH);
}

D2D1_RECT_F Launchpad::SystemRect() const
{
    const auto footer = ComputeLaunchpadFooter(w_, true);
    const float top = ComputeLaunchpadBands(h_, full_).searchTop;
    return D2D1::RectF(footer.systemLeft, top, footer.systemLeft + footer.systemWidth, top + kSearchH);
}

float Launchpad::Radius() const { return full_ ? 0.f : std::max(radius_, kMinRadius); }

// The window's glass, fading with the opening and the closing.
void Launchpad::PublishGlass(double now)
{
    const float a = OpenAmount(now);
    ShapeDip sheet{D2D1::RectF(0, 0, w_, h_), Radius()};
    sheet.fade = 1 - a;
    surface_.SetShapes({sheet}, a > 0 && a < 1);
}

float Launchpad::Hover(Canvas& c, int id, bool on)
{
    auto& f = hoverAnim_[id];
    const float v = f.Step(on, c.now);
    if (f.moving)
        c.Continue();
    return v;
}

void Launchpad::Paint(Canvas& c)
{
    if (tint_) { // light ink on the veil, whatever the glass under it
        c.theme = Theme::For(false);
        c.inkDark = 0;
        c.ink = {};
    }
    const Theme& t = c.theme;
    const float dt = float(std::clamp(c.now - lastPaint_, 0.0, 100.0)) / 1000.f;
    lastPaint_ = c.now;
    glideMs_ = dt * 1000;
    if (!dragging_) {
        kPageSpring.Step(pageShown_, pageSpeed_, float(page_), dt);
        if (motion::Spring::AtRest(pageShown_, pageSpeed_, float(page_))) {
            pageShown_ = float(page_);
            pageSpeed_ = 0;
        } else {
            c.Continue();
        }
    }
    const float a = OpenAmount(c.now);
    PublishGlass(c.now);
    if (a > 0 && a < 1)
        c.Continue();
    const D2D1_RECT_F all = D2D1::RectF(0, 0, w_, h_);
    if (c.panel)
        c.Fill(all, Radius(), Alpha(t.panel, a));
    if (tint_)
        c.Fill(all, Radius(), D2D1::ColorF(0, 0, 0, kVeil * a));
    if (!full_) {
        if (t.light && !tint_) {
            c.Stroke(all, Radius(), D2D1::ColorF(0x000000, 0.12f * a), 1.f);
            const D2D1_RECT_F inner = D2D1::RectF(1.f, 1.f, w_ - 1.f, h_ - 1.f);
            c.Stroke(inner, std::max(0.f, Radius() - 1.f), D2D1::ColorF(0xFFFFFF, 0.48f * a), 1.f);
        } else {
            c.Stroke(all, Radius(), D2D1::ColorF(0xFFFFFF, (tint_ ? 0.15f : 0.22f) * a), 1.f);
        }
    }
    if (loading_ && !closing_) {
        if (pageIconIds_.empty() || catalog_.IconsReady(pageIconIds_, iconPx_) || c.now - openedMs_ > kLoadWaitMs) {
            loading_ = false;
            revealedMs_ = c.now;
        }
        c.Continue();
    }
    // The apps settle from a little larger as the sheet fades in (or once their icons are read), and grow
    // away as it fades out.
    c.BeginGroup(a, 1 + (closing_ ? 0.05f : 0.08f) * (1 - a), w_ / 2, h_ / 2);
    hits_.clear();
    visibleIcons_.clear();
    tipText_.clear();
    tipRect_ = {};
    catBarRect_ = {};
    catDragPills_.clear();
    PaintSearch(c, t, a);
    if (loading_) {
        PaintSpinner(c, t, a);
    } else {
        PaintRevealedSheet(c, t);
    }
    c.EndGroup();
    if (visibleIcons_ != askedIcons_) {
        askedIcons_ = visibleIcons_;
        catalog_.SetVisibleIcons(VisibleIconsOwner::Launchpad, visibleIcons_); // the pages on screen first
    }
}

void Launchpad::PaintRevealedSheet(Canvas& c, const Theme& t)
{
    const float r = closing_ || revealedMs_ <= openedMs_ ? 1.f : motion::EaseOut(float((c.now - revealedMs_) / kOpenMs));
    if (r < 1)
        c.Continue();
    c.BeginGroup(r, 1 + 0.08f * (1 - r), w_ / 2, h_ / 2);
    if (Picking())
        PaintPickHeader(c, t);
    if (!openFolder_.empty() && query_.empty())
        PaintFolderHeader(c, t, r);
    else if (query_.empty() && openFolder_.empty() && !Picking())
        PaintCategoryBar(c, t, r);
    const float e = closing_ || gridRevealMs_ <= 0 ? 1.f : motion::EaseOut(float((c.now - gridRevealMs_) / kCatRevealMs));
    if (e < 1)
        c.Continue();
    const float gridCenter = grid_.gridTop + float(grid_.rows) * grid_.cellH * 0.5f;
    c.BeginGroup(e, 1 + 0.04f * (1 - e), w_ / 2, gridCenter);
    if (Shown().empty() && !query_.empty())
        c.Text(Tr(L"No matching apps"), D2D1::RectF(0, gridCenter - 14, w_, gridCenter + 14), 17, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
    else if (query_.empty() && openFolder_.empty() && Shown().empty() && activeCategory_ != kAllCategoryId && !ShowsAddTile())
        c.Text(Tr(L"No apps in this category"), D2D1::RectF(0, gridCenter - 14, w_, gridCenter + 14), 17, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
    const int first = int(std::floor(pageShown_));
    for (int page = first; page <= first + 1; ++page)
        if (page >= 0 && page < Pages() && std::abs(float(page) - pageShown_) < 1)
            PaintPage(c, t, page, (float(page) - pageShown_) * w_);
    if (gliding_)
        c.Continue();
    gliding_ = false;
    c.EndGroup();
    PaintDots(c, t);
    PaintHoverTip(c, t);
    PaintDragEdgeArrows(c, t);
    PaintLifted(c, t);
    c.EndGroup();
}

void Launchpad::PaintSearch(Canvas& c, const Theme& t, float shown)
{
    const bool lightGlass = t.light && !tint_;
    const D2D1_RECT_F r = SearchRect();
    const float radius = kSearchH * 0.5f;
    const bool hasQuery = !query_.empty() || !composition_.empty();
    const bool active = searchFocused_ || hasQuery;
    const float sh = Hover(c, kSearch, hoverHit_ == kSearch || hoverHit_ == kSearchClear);
    const D2D1_COLOR_F searchFill = active ? (lightGlass ? D2D1::ColorF(0xFFFFFF, 0.76f) : D2D1::ColorF(0xFFFFFF, 0.15f)) :
                                             (lightGlass ? D2D1::ColorF(0x000000, 0.045f + 0.025f * sh) : D2D1::ColorF(0xFFFFFF, 0.09f + 0.05f * sh));
    c.Fill(r, radius, searchFill);
    if (active)
        c.Stroke(r, radius, Alpha(t.accent, lightGlass ? 0.85f : 0.90f), 1.5f);
    else
        c.Stroke(r, radius, lightGlass ? D2D1::ColorF(0x000000, 0.11f + 0.05f * sh) : D2D1::ColorF(0xFFFFFF, 0.18f + 0.06f * sh), 1.f);
    c.Glyph(L"\uE721", D2D1::RectF(r.left + 12.f, r.top, r.left + 30.f, r.bottom), 13.5f, active ? t.text : t.subtext); // Search
    const D2D1_RECT_F text = D2D1::RectF(r.left + 35.f, r.top, r.right - (hasQuery ? 34.f : 14.f), r.bottom);
    const float maxW = std::max(1.f, text.right - text.left);
    caretX_ = text.left + std::min(c.TextWidth(query_ + composition_, 13.5f), maxW);
    if (!hasQuery) {
        c.Text(Tr(L"Search"), text, 13.5f, t.subtext);
    } else {
        c.Text(query_ + composition_, text, 13.5f, t.text);
        if (!composition_.empty()) {
            const float x0 = text.left + std::min(c.TextWidth(query_, 13.5f), maxW);
            if (caretX_ > x0) {
                const float y = (text.top + text.bottom) * 0.5f + 9.f;
                c.Line(x0, y, caretX_, y, t.text, 1.f);
            }
        }
    }
    // The caret, blinking at the system's pace (kCaretTimer repaints).
    const UINT blink = GetCaretBlinkTime();
    if (shown >= 1 && searchFocused_ && inlineEdit_ == InlineEdit::None && (blink == INFINITE || (ULONGLONG(c.now) / std::max(1u, blink)) % 2 == 0))
        c.Fill(D2D1::RectF(caretX_, r.top + 9.5f, caretX_ + 1.5f, r.bottom - 9.5f), 0.75f, Alpha(t.accent, 0.92f));
    if (!query_.empty()) {
        const D2D1_RECT_F clr = D2D1::RectF(r.right - 29.f, r.top + 7.f, r.right - 7.f, r.bottom - 7.f);
        const float ch = Hover(c, kSearchClear, hoverHit_ == kSearchClear);
        c.Fill(clr, 11.f, lightGlass ? D2D1::ColorF(0x000000, 0.06f + 0.08f * ch) : D2D1::ColorF(0xFFFFFF, 0.12f + 0.12f * ch));
        c.Glyph(L"\uE711", clr, 9.5f, ch > 0.3f ? t.text : t.subtext);
        hits_.push_back({clr, kSearchClear});
    }
    hits_.push_back({r, kSearch});
    if (Picking() || !onSystemMenu)
        return;
    const auto button = SystemRect();
    const float hover = Hover(c, kSystem, hoverHit_ == kSystem);
    const float btnScale = pressed_ == kSystem ? 0.96f : 1.f;
    c.BeginGroup(1.f, btnScale, (button.left + button.right) * 0.5f, (button.top + button.bottom) * 0.5f);
    if (lightGlass) {
        c.Fill(D2D1::RectF(button.left, button.top + 1.f, button.right, button.bottom + 1.5f), radius, D2D1::ColorF(0x0B0D12, 0.07f));
        c.Fill(button, radius, D2D1::ColorF(0xFFFFFF, 0.66f + 0.22f * hover));
        c.Stroke(button, radius, D2D1::ColorF(0x000000, 0.11f + 0.07f * hover), 1.f);
    } else {
        c.Fill(button, radius, D2D1::ColorF(0xFFFFFF, 0.13f + 0.09f * hover));
        c.Stroke(button, radius, D2D1::ColorF(0xFFFFFF, 0.20f + 0.10f * hover), 1.f);
    }
    if (button.right - button.left > kSearchH + 8.f) {
        const std::wstring label = Tr(L"System");
        constexpr float kIconW = 14.f, kGap = 6.f;
        const float tw = c.TextWidth(label, 13.f, DWRITE_FONT_WEIGHT_MEDIUM);
        const float startX = button.left + std::max(10.f, (button.right - button.left - (kIconW + kGap + tw)) * 0.5f);
        c.Glyph(L"\uE7E8", D2D1::RectF(startX, button.top, startX + kIconW, button.bottom), 13.5f, t.text);
        c.Text(label, D2D1::RectF(startX + kIconW + kGap, button.top, button.right - 8.f, button.bottom), 13.f, t.text, DWRITE_FONT_WEIGHT_MEDIUM);
    } else {
        c.Glyph(L"\uE7E8", button, 14.f, t.text);
    }
    c.EndGroup();
    hits_.push_back({button, kSystem});
}

void Launchpad::PaintInlineText(Canvas& c, const Theme& t, D2D1_RECT_F rect, float fontSize, const wchar_t* placeholder, float shown) const
{
    const float midY = (rect.top + rect.bottom) * 0.5f;
    const float boxW = rect.right - rect.left;
    const bool empty = nameDraft_.empty() && composition_.empty();
    const std::wstring shownText = empty ? std::wstring(placeholder) : nameDraft_ + composition_;
    c.Text(shownText, rect, fontSize, empty ? t.subtext : t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    const float maxTextW = std::max(1.f, boxW - 16.f);
    const float textW = empty ? 0.f : std::min(c.TextWidth(shownText, fontSize, DWRITE_FONT_WEIGHT_SEMI_BOLD), maxTextW);
    const float cx = (rect.left + rect.right) * 0.5f;
    const float endX = empty ? cx - std::min(c.TextWidth(shownText, fontSize, DWRITE_FONT_WEIGHT_SEMI_BOLD), maxTextW) * 0.5f : cx + textW * 0.5f + 1.f;
    if (!composition_.empty()) {
        const float preW = std::min(c.TextWidth(nameDraft_, fontSize, DWRITE_FONT_WEIGHT_SEMI_BOLD), maxTextW);
        const float startX = cx - textW * 0.5f + preW;
        if (endX > startX)
            c.Line(startX, midY + fontSize * 0.65f, endX, midY + fontSize * 0.65f, t.text, 1.f);
    }
    const UINT blink = GetCaretBlinkTime();
    if (shown >= 1.f && (blink == INFINITE || (ULONGLONG(c.now) / std::max(1u, blink)) % 2 == 0))
        c.Fill(D2D1::RectF(endX, midY - fontSize * 0.6f, endX + 1.5f, midY + fontSize * 0.6f), 0.75f, t.text);
}

void Launchpad::PaintFolderHeader(Canvas& c, const Theme& t, float shown)
{
    const bool lightGlass = t.light && !tint_;
    const float top = ComputeLaunchpadBands(h_, full_).categoryTop, midY = top + 18.f;
    const std::wstring backLabel = Tr(L"Back");
    const float backW = std::clamp(c.TextWidth(backLabel, 13.f, DWRITE_FONT_WEIGHT_MEDIUM) + 38.f, 70.f, 136.f);
    const D2D1_RECT_F backRect = D2D1::RectF(24.f, midY - 16.f, 24.f + backW, midY + 16.f);
    const float bh = Hover(c, kFolderBack, hoverHit_ == kFolderBack);
    c.BeginGroup(1.f, pressed_ == kFolderBack ? 0.96f : 1.f, (backRect.left + backRect.right) * 0.5f, midY);
    if (lightGlass) {
        c.Fill(D2D1::RectF(backRect.left, backRect.top + 1.f, backRect.right, backRect.bottom + 1.5f), 16.f, D2D1::ColorF(0x0B0D12, 0.06f));
        c.Fill(backRect, 16.f, D2D1::ColorF(0xFFFFFF, 0.64f + 0.24f * bh));
        c.Stroke(backRect, 16.f, D2D1::ColorF(0x000000, 0.10f + 0.08f * bh), 1.f);
    } else {
        c.Fill(backRect, 16.f, D2D1::ColorF(0xFFFFFF, 0.12f + 0.10f * bh));
        c.Stroke(backRect, 16.f, D2D1::ColorF(0xFFFFFF, 0.18f + 0.10f * bh), 1.f);
    }
    c.Glyph(L"\uE76B", D2D1::RectF(backRect.left + 9.f, backRect.top, backRect.left + 23.f, backRect.bottom), 11.5f, t.text);
    c.Text(backLabel, D2D1::RectF(backRect.left + 24.f, backRect.top, backRect.right - 10.f, backRect.bottom), 13.f, t.text, DWRITE_FONT_WEIGHT_MEDIUM);
    c.EndGroup();
    hits_.push_back({backRect, kFolderBack});

    const std::wstring title = FolderTitle(openFolder_);
    const bool editing = inlineEdit_ == InlineEdit::Folder;
    const float maxTitleW = std::max(140.f, w_ - 2.f * (24.f + backW + 16.f));
    const float boxW =
        std::clamp(std::max(160.f, c.TextWidth(editing ? nameDraft_ + composition_ : title, 16.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 34.f), 160.f, maxTitleW);
    folderTitleRect_ = D2D1::RectF((w_ - boxW) * 0.5f, midY - 16.f, (w_ + boxW) * 0.5f, midY + 16.f);
    if (IsCustomFolder(openFolder_))
        hits_.push_back({folderTitleRect_, kFolderTitle});
    if (!editing) {
        if (IsCustomFolder(openFolder_)) {
            const float th = Hover(c, kFolderTitle, hoverHit_ == kFolderTitle);
            if (th > 0.001f) {
                c.Fill(folderTitleRect_, 16.f, lightGlass ? D2D1::ColorF(0x000000, 0.055f * th) : D2D1::ColorF(0xFFFFFF, 0.11f * th));
                c.Stroke(folderTitleRect_, 16.f, lightGlass ? D2D1::ColorF(0x000000, 0.08f * th) : D2D1::ColorF(0xFFFFFF, 0.16f * th), 1.f);
            }
        }
        c.Text(title, folderTitleRect_, 16.f, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        return;
    }
    c.Fill(folderTitleRect_, 16.f, lightGlass ? D2D1::ColorF(0xFFFFFF, 0.78f) : D2D1::ColorF(0xFFFFFF, 0.16f));
    c.Stroke(folderTitleRect_, 16.f, Alpha(t.accent, 0.88f), 1.5f);
    PaintInlineText(c, t, folderTitleRect_, 16.f, Tr(L"New folder"), shown);
}

void Launchpad::PaintPage(Canvas& c, const Theme& t, int page, float dx)
{
    const bool dragHere = lifted_ >= 0 && Arranging() && (dragInFolder_ ? openFolder_ == dragFolderId_ : openFolder_.empty());
    if (dragHere) {
        const std::vector<int> order = DragOrder();
        const LaunchpadSlice slice = PageSlice(order.size(), page, grid_.perPage);
        for (size_t s = slice.begin; s < slice.end; ++s) {
            const int idx = order[s];
            if (idx < 0)
                continue;
            const D2D1_RECT_F cell = Cell(int(s - slice.begin));
            const D2D1_RECT_F at = D2D1::RectF(cell.left + dx, cell.top, cell.right + dx, cell.bottom);
            if (at.right >= 0 && at.left <= w_)
                PaintTile(c, t, Shown()[size_t(idx)], idx, Glide(Shown()[size_t(idx)].id, cell, page, dx));
        }
        return;
    }
    const LaunchpadSlice slice = PageSlice(Shown().size(), page, grid_.perPage);
    for (size_t i = slice.begin; i < slice.end; ++i) {
        const D2D1_RECT_F cell = Cell(int(i - slice.begin));
        const D2D1_RECT_F at = D2D1::RectF(cell.left + dx, cell.top, cell.right + dx, cell.bottom);
        if (at.right < 0 || at.left > w_)
            continue;
        PaintTile(c, t, Shown()[i], int(i), Arranging() ? Glide(Shown()[i].id, cell, page, dx) : at);
        if (std::abs(dx) < 1)
            hits_.push_back({at, int(i)});
    }
    // A category's last slot: Add apps.
    if (const size_t slot = Shown().size(); ShowsAddTile() && slot / size_t(std::max(1, grid_.perPage)) == size_t(page)) {
        const D2D1_RECT_F cell = Cell(int(slot % size_t(std::max(1, grid_.perPage))));
        const D2D1_RECT_F at = D2D1::RectF(cell.left + dx, cell.top, cell.right + dx, cell.bottom);
        PaintAddAppsTile(c, t, at);
        if (std::abs(dx) < 1)
            hits_.push_back({at, kAddApps});
    }
}

void Launchpad::PaintTile(Canvas& c, const Theme& t, const CatalogApp& app, int index, D2D1_RECT_F cell)
{
    const float icon = grid_.iconDip, block = hideLabels_ ? icon : icon + kLabelGap + kLabelH;
    const float cx = (cell.left + cell.right) / 2, top = cell.top + (cell.bottom - cell.top - block) / 2;
    const D2D1_RECT_F ir = D2D1::RectF(cx - icon / 2, top, cx + icon / 2, top + icon);
    // Under the pointer or the keys: a soft glass plate behind the icon and its name.
    const float hv = index >= 0 ? Hover(c, index, hover_ == index || sel_ == index) : 0.f;
    if (hv > 0.001f) {
        const float half = std::min((cell.right - cell.left) * 0.5f - 4.f, icon * 0.5f + 22.f);
        const D2D1_RECT_F plate = D2D1::RectF(cx - half, top - 10.f, cx + half, top + block + 9.f);
        const bool keySel = sel_ == index && hover_ != index;
        const bool lightGlass = t.light && !tint_;
        if (keySel) {
            c.Fill(plate, 16.f, Alpha(t.accent, (lightGlass ? 0.14f : 0.24f) * hv));
            c.Stroke(plate, 16.f, Alpha(t.accent, (lightGlass ? 0.48f : 0.65f) * hv), 1.f);
        } else {
            c.Fill(plate, 16.f, lightGlass ? D2D1::ColorF(0x000000, 0.055f * hv) : D2D1::ColorF(0xFFFFFF, 0.11f * hv));
            c.Stroke(plate, 16.f, lightGlass ? D2D1::ColorF(0x000000, 0.07f * hv) : D2D1::ColorF(0xFFFFFF, 0.15f * hv), 1.f);
        }
    }
    const float into = index >= 0 ? Hover(c, -10000 - index, lifted_ >= 0 && !dragInFolder_ && mergeTarget_ == index) : 0.f;
    const float scale = index >= 0 && pressed_ == index && lifted_ < 0 ? 0.92f : 1 + 0.03f * hv + 0.10f * into;
    c.BeginGroup(1, scale, cx, top + icon / 2);
    if (into > 0.01f) {
        const float r = icon * 0.24f + 4.f;
        const D2D1_RECT_F ring = D2D1::RectF(ir.left - 5, ir.top - 5, ir.right + 5, ir.bottom + 5);
        c.Fill(ring, r, Alpha(t.hover, into));
        c.Stroke(ring, r, Alpha(t.accent, 0.85f * into), 1.75f);
    }
    if (const auto* folderApps = FolderApps(app.id))
        PaintFolder(c, t, *folderApps, ir);
    else
        PaintIcon(c, t, app.id, ir);
    PaintPickMark(c, t, app, index, ir);
    c.EndGroup();
    const bool allowTip = lifted_ < 0 && !menuOpen_ && !closing_ && !dragging_ && !loading_ && inlineEdit_ == InlineEdit::None &&
                          std::fabs(pageShown_ - float(page_)) <= 0.01f && OpenAmount(c.now) >= 1.f &&
                          (revealedMs_ <= openedMs_ || (c.now - revealedMs_) >= kOpenMs) && (gridRevealMs_ <= 0 || (c.now - gridRevealMs_) >= kCatRevealMs);
    const bool tileCanTip = allowTip && index >= 0 && hover_ == index && !app.name.empty();
    if (hideLabels_) {
        if (tileCanTip) {
            tipText_ = app.name;
            tipRect_ = D2D1::RectF(cell.left, ir.bottom + 4, cell.right, cell.bottom);
        }
        return;
    }
    const D2D1_RECT_F lr = D2D1::RectF(cell.left + 6, ir.bottom + kLabelGap, cell.right - 6, ir.bottom + kLabelGap + kLabelH);
    const bool showTip = tileCanTip && c.TextWidth(app.name, kLabel) > (lr.right - lr.left);
    if (showTip) {
        tipText_ = app.name;
        tipRect_ = lr;
        return;
    }
    c.Text(app.name, lr, kLabel, t.text, DWRITE_FONT_WEIGHT_NORMAL, 1);
}

void Launchpad::PaintIcon(Canvas& c, const Theme& t, const std::wstring& id, D2D1_RECT_F r)
{
    // Read at the tiles' size (the folder's small ones too, drawn smaller), so each is read once.
    const int px = int(std::lround(grid_.iconDip * c.scale));
    const std::wstring key = L"lp|" + id + L"|" + std::to_wstring(px);
    visibleIcons_.emplace_back(id, px);
    if (!c.Cached(key)) {
        IconImage image = catalog_.Icon(id, px);
        if (image.Empty()) {
            c.Fill(r, (r.right - r.left) * 0.22f, Alpha(t.hover, 0.85f));
            return;
        }
        c.WarmImage(key, image);
    }
    if (r.right - r.left >= 28.f) {
        const bool lightGlass = t.light && !tint_;
        c.ImageMask(key, IconImage{}, D2D1::RectF(r.left - 0.5f, r.top + 2.f, r.right + 0.5f, r.bottom + 2.5f),
                    D2D1::ColorF(0x0B0D12, lightGlass ? 0.06f : 0.12f));
        c.ImageMask(key, IconImage{}, D2D1::RectF(r.left, r.top + 1.f, r.right, r.bottom + 1.f),
                    D2D1::ColorF(0x0B0D12, lightGlass ? 0.10f : 0.18f));
    }
    c.Image(key, IconImage{}, r);
}

// A frosted glass folder squircle: 2x2 for up to 4 apps (crisp and legible), 3x3 for 5+ apps.
void Launchpad::PaintFolder(Canvas& c, const Theme& t, const std::vector<CatalogApp>& apps, D2D1_RECT_F r)
{
    const bool lightGlass = t.light && !tint_;
    const float s = r.right - r.left, rad = s * 0.24f;
    c.Fill(D2D1::RectF(r.left, r.top + 1.5f, r.right, r.bottom + 2.5f), rad, D2D1::ColorF(0x0B0D12, lightGlass ? 0.10f : 0.24f));
    if (lightGlass) {
        c.Gradient(r, rad, D2D1::ColorF(0xFFFFFF, 0.72f), D2D1::ColorF(0xE8ECF2, 0.62f), true);
        c.Stroke(r, rad, D2D1::ColorF(0x000000, 0.12f), 1.f);
        c.Stroke(D2D1::RectF(r.left + 1.f, r.top + 1.f, r.right - 1.f, r.bottom - 1.f), std::max(0.f, rad - 1.f), D2D1::ColorF(0xFFFFFF, 0.52f), 1.f);
    } else {
        c.Gradient(r, rad, D2D1::ColorF(0xFFFFFF, 0.22f), D2D1::ColorF(0xFFFFFF, 0.12f), true);
        c.Stroke(r, rad, D2D1::ColorF(0xFFFFFF, 0.24f), 1.f);
    }
    const int cols = apps.size() <= 4 ? 2 : 3;
    const size_t limit = cols == 2 ? 4u : 9u;
    const float pad = s * (cols == 2 ? 0.14f : 0.12f);
    const float gap = s * (cols == 2 ? 0.08f : 0.055f);
    const float mini = (s - 2.f * pad - float(cols - 1) * gap) / float(cols);
    for (size_t i = 0; i < apps.size() && i < limit; ++i) {
        const int col = int(i % size_t(cols)), row = int(i / size_t(cols));
        const float x = r.left + pad + float(col) * (mini + gap), y = r.top + pad + float(row) * (mini + gap);
        PaintIcon(c, t, apps[i].id, D2D1::RectF(x, y, x + mini, y + mini));
    }
}

// While the icons are read: an arc turning once a second in the middle, shown only if it takes a moment.
void Launchpad::PaintSpinner(Canvas& c, const Theme& t, float shown)
{
    const float fade = std::clamp(float((c.now - openedMs_ - 150) / 200), 0.f, 1.f) * shown;
    if (fade <= 0)
        return;
    const float from = float(std::fmod(c.now * 0.36, 360.0));
    c.Arc(w_ / 2, h_ / 2, 13, from, from + 270, Alpha(t.subtext, fade), 2.5f);
}

void Launchpad::PaintDots(Canvas& c, const Theme& t)
{
    const int pages = Pages();
    if (pages <= 1)
        return;
    const bool lightGlass = t.light && !tint_;
    const float y = ComputeLaunchpadBands(h_, full_).dotsY;
    float totalW = float(pages - 1) * kDotGap;
    for (int p = 0; p < pages; ++p) {
        const float lit = std::max(0.f, 1.f - std::abs(pageShown_ - float(p)));
        totalW += kDotH + (kDotActiveW - kDotH) * lit;
    }
    float x = (w_ - totalW) * 0.5f;
    for (int p = 0; p < pages; ++p) {
        const float lit = std::max(0.f, 1.f - std::abs(pageShown_ - float(p)));
        const float dw = kDotH + (kDotActiveW - kDotH) * lit;
        const float cx = x + dw * 0.5f;
        const int hitId = -2 - p;
        const float hv = Hover(c, hitId, hoverHit_ == hitId);
        if (hv > 0.001f) {
            const D2D1_RECT_F wash = D2D1::RectF(x - 5.f, y - 8.f, x + dw + 5.f, y + 8.f);
            c.Fill(wash, 8.f, lightGlass ? D2D1::ColorF(0x000000, 0.07f * hv) : D2D1::ColorF(0xFFFFFF, 0.14f * hv));
        }
        const float dotAlpha = (lightGlass ? 0.24f : 0.34f) + (lightGlass ? 0.62f : 0.60f) * lit + 0.14f * hv * (1.f - lit);
        const D2D1_RECT_F pill = D2D1::RectF(x, y - kDotH * 0.5f, x + dw, y + kDotH * 0.5f);
        c.Fill(pill, kDotH * 0.5f, Alpha(t.text, std::min(1.f, dotAlpha)));
        const float hitHalfW = std::max(12.f, (dw + kDotGap) * 0.5f);
        hits_.push_back({D2D1::RectF(cx - hitHalfW, y - 12.f, cx + hitHalfW, y + 12.f), hitId});
        x += dw + kDotGap;
    }
}

void Launchpad::PaintDragEdgeArrows(Canvas& c, const Theme& t)
{
    const DragEdgeHint hint = ComputeDragEdgeHint(lifted_ >= 0, Arranging(), page_, Pages(), dragEdge_, c.now - dragEdgeMs_, kDragEdgeMs);
    if (dragEdge_ != 0)
        c.Continue();
    const float leftVis = Hover(c, kEdgeLeftAnim, hint.showLeft);
    const float rightVis = Hover(c, kEdgeRightAnim, hint.showRight);
    if (leftVis <= 0.001f && rightVis <= 0.001f)
        return;

    const float gridBottom = grid_.gridTop + float(grid_.rows) * grid_.cellH;
    const float cy = grid_.gridTop + float(grid_.rows) * grid_.cellH * 0.5f;
    const float leftEdge = std::max(kDragEdgeMargin, grid_.gridLeft - 4.f);
    const float rightEdge = std::min(w_ - kDragEdgeMargin, grid_.gridLeft + float(grid_.cols) * grid_.cellW + 4.f);
    const float leftCx = std::max(26.f, leftEdge * 0.5f);
    const float rightCx = w_ - std::max(26.f, (w_ - rightEdge) * 0.5f);

    auto drawSide = [&](int dir, float vis, float cx) {
        if (vis <= 0.001f)
            return;
        const D2D1_RECT_F pill = D2D1::RectF(cx - 18.f, cy - 34.f, cx + 18.f, cy + 34.f);
        const wchar_t* glyph = dir < 0 ? L"\uE76B" : L"\uE76C";
        if (hint.activeEdge != dir) {
            c.Fill(pill, 18.f, Alpha(t.hover, 1.35f * vis));
            c.Stroke(pill, 18.f, Alpha(t.text, 0.16f * vis), 1.f);
            c.Glyph(glyph, pill, 15.f, Alpha(t.subtext, 0.90f * vis));
            return;
        }
        const D2D1_RECT_F wash = dir < 0 ? D2D1::RectF(0.f, grid_.gridTop, 30.f, gridBottom) : D2D1::RectF(w_ - 30.f, grid_.gridTop, w_, gridBottom);
        const D2D1_COLOR_F edgeCol = Alpha(t.accent, 0.12f * vis);
        const D2D1_COLOR_F clearCol = D2D1::ColorF(t.accent.r, t.accent.g, t.accent.b, 0.f);
        c.Gradient(wash, 0.f, dir < 0 ? edgeCol : clearCol, dir < 0 ? clearCol : edgeCol, false);
        c.BeginGroup(1.f, 1.06f, cx, cy);
        c.Fill(pill, 18.f, Alpha(t.accent, 0.18f * vis));
        if (hint.progress > 0.001f) {
            c.Clip(D2D1::RectF(pill.left, pill.bottom - 68.f * hint.progress, pill.right, pill.bottom));
            c.Fill(pill, 18.f, Alpha(t.accent, 0.35f * vis));
            c.Unclip();
        }
        c.Stroke(pill, 18.f, Alpha(t.accent, 0.90f * vis), 1.5f);
        c.Glyph(glyph, pill, 15.f, Alpha(t.text, vis));
        c.EndGroup();
        if (hint.progress < 1.f)
            c.Continue();
    };
    drawSide(-1, leftVis, leftCx);
    drawSide(1, rightVis, rightCx);
}

} // namespace vitro
