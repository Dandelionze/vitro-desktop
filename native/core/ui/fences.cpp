#include "ui/fence_internal.h"

#include "localization.h"
#include "log.h"
#include "settings.h"
#include "shell/desktop_verb.h"
#include "shell/fence_return.h"
#include "shell/shell_launch.h"
#include "ui/glass_menu.h"
#include "ui/popup_theme.h"
#include "win32_path.h"

#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

namespace vitro {

using namespace fence_detail;

namespace {

constexpr const wchar_t* kHostClass = L"VitroFencesHost";

std::wstring LayoutPath() { return DataDirectory() + L"\\fences.json"; }

// The folders of the managed fences fences.json keeps (their items go out to the Desktop).
std::vector<std::wstring> SavedManagedFolders()
{
    std::vector<Fence> fences;
    ParseFencesJson(ReadTextFile(LayoutPath()), fences);
    std::vector<std::wstring> out;
    for (const Fence& f : fences)
        if (f.managed)
            out.push_back(f.folder);
    return out;
}

std::wstring ProfileFolder()
{
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, KF_FLAG_DEFAULT, nullptr, &path)) && path)
        out = path;
    CoTaskMemFree(path);
    return out;
}

bool IsFolder(const std::wstring& path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring LastComponent(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

enum MenuId : int {
    kNew = 1,
    kIcons = 10,
    kList,
    kSortName = 20,
    kSortKind,
    kSortModified,
    kOpenFolder = 30,
    kMapFolder,
    kRollUp,
    kRename,
    kUndock,
    kRemove = 40,
};

} // namespace

namespace fence_detail {

void OrderItems(DesktopFences::Box& b)
{
    std::vector<FenceEntry> entries;
    entries.reserve(b.items.size());
    for (const FolderItem& it : b.items)
        entries.push_back({LastComponent(it.path), it.kind == FolderItemKind::Folder, int(it.kind), it.modified});
    b.order = FenceOrder(entries, b.data.sort, b.data.order);
}

} // namespace fence_detail

DesktopFences::DesktopFences(HINSTANCE instance) : instance_(instance), oleReady_(SUCCEEDED(OleInitialize(nullptr))), gesture_(instance)
{
    gesture_.onDrawn = [this](RECT r) { NewFence(r); };
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance;
    wc.lpfnWndProc = HostProc;
    wc.lpszClassName = kHostClass;
    RegisterClassExW(&wc);
    host_ = CreateWindowExW(0, kHostClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (host_)
        SetWindowLongPtrW(host_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

DesktopFences::~DesktopFences()
{
    SetEnabled(false);
    if (renameFont_)
        DeleteObject(renameFont_);
    if (host_)
        DestroyWindow(host_);
    if (oleReady_)
        OleUninitialize();
}

LRESULT CALLBACK DesktopFences::HostProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<DesktopFences*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_FENCE_FOLDER: self->ReadFolders(); return 0;
    case WM_FENCE_REBUILD:
        if (auto* b = reinterpret_cast<Box*>(l); self->Has(b))
            self->Rebuild(*b);
        return 0;
    case WM_TIMER:
        if (w == kDrawerTimer)
            self->DrawerTick();
        return 0;
    default: return DefWindowProcW(h, m, w, l);
    }
}

void DesktopFences::SetEnabled(bool on)
{
    if (on == enabled_) {
        if (!on)
            ReturnLeftoverFenceItems(); // fences off, yet items left in them by a copy that ended without returning them
        return;
    }
    enabled_ = on;
    if (on) {
        StowFenceItems(); // what went out to the Desktop when the fences last went comes back in
        Load();
        for (auto& b : boxes_)
            Build(*b);
        if (layer)
            layer->SetCompanionsActive(true);
        gesture_.SetActive(true);
        SetNewFenceVerb(true, Tr(L"New Fence"), ModulePath());
        Log(L"fences: on (%zu)", boxes_.size());
        return;
    }
    EndRename(false);
    gesture_.SetActive(false);
    SetNewFenceVerb(false, {}, ModulePath());
    if (layer)
        layer->SetCompanionsActive(false);
    HideAll();
    std::vector<std::wstring> managed;
    for (const auto& b : boxes_)
        if (b->data.managed)
            managed.push_back(b->data.folder);
    boxes_.clear(); // their folders' watches let go first
    UpdateDrawerTimer();
    ReturnFenceItems(managed); // nothing shows them now: back to the Desktop
    Log(L"fences: off");
}

void DesktopFences::HideAll()
{
    for (auto& b : boxes_) {
        DetachDrop(*b);
        if (b->surface)
            b->surface->Hide(false);
        if (b->peek)
            b->peek->Hide(false);
    }
    menuBox_ = nullptr;
}

void DesktopFences::ReloadLayout()
{
    if (!enabled_)
        return; // read when they are turned on
    EndRename(false);
    HideAll();
    boxes_.clear();
    Load();
    for (auto& b : boxes_)
        Build(*b);
    UpdateDrawerTimer();
    LayerChanged();
    Log(L"fences: layout read again (%zu)", boxes_.size());
}

void ReturnLeftoverFenceItems()
{
    if (FencesHolding())
        ReturnFenceItems(SavedManagedFolders());
}

void DesktopFences::SetDisplays(std::vector<WidgetDisplay> displays)
{
    displays_ = std::move(displays);
    if (enabled_)
        PlaceAll();
}

std::vector<HWND> DesktopFences::Windows() const
{
    std::vector<HWND> out;
    for (const auto& b : boxes_) {
        if (b->surface && !b->popup && b->surface->Visible())
            out.push_back(b->surface->Hwnd());
        if (b->peek && b->peek->Visible())
            out.push_back(b->peek->Hwnd()); // a docked fence's strip; the drawer itself floats over all
    }
    return out;
}

bool DesktopFences::Has(const Box* b) const
{
    return std::ranges::any_of(boxes_, [b](const auto& p) { return p.get() == b; });
}

// ---- storage ----

void DesktopFences::Load()
{
    boxes_.clear();
    const std::wstring path = LayoutPath();
    const std::wstring text = ReadTextFile(path);
    std::vector<Fence> fences;
    if (!text.empty() && !ParseFencesJson(text, fences)) {
        Log(L"fences: %s is not valid, kept as fences.json.bad", path.c_str());
        MoveFileExW(path.c_str(), (path + L".bad").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    for (Fence& f : fences) {
        auto b = std::make_unique<Box>();
        b->data = std::move(f);
        boxes_.push_back(std::move(b));
    }
}

void DesktopFences::Save() const
{
    std::vector<Fence> fences;
    fences.reserve(boxes_.size());
    for (const auto& b : boxes_)
        fences.push_back(b->data);
    if (!WriteTextFile(LayoutPath(), SerializeFencesJson(fences)))
        Log(L"fences: could not save the layout");
}

// ---- windows ----

const WidgetDisplay* DesktopFences::DisplayOf(const std::wstring& id) const
{
    if (auto it = std::ranges::find(displays_, id, &WidgetDisplay::id); it != displays_.end() && !id.empty())
        return &*it;
    if (auto it = std::ranges::find_if(displays_, [](const WidgetDisplay& d) { return d.primary; }); it != displays_.end())
        return &*it;
    return displays_.empty() ? nullptr : &displays_.front();
}

const WidgetDisplay* DesktopFences::DisplayAt(const RECT& r) const
{
    const HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    if (auto it = std::ranges::find(displays_, mon, &WidgetDisplay::monitor); it != displays_.end())
        return &*it;
    return DisplayOf({});
}

float DesktopFences::ScaleOf(const WidgetDisplay& d) const { return d.scale > 0 ? d.scale : PopupScale(d.work); }

void DesktopFences::Build(Box& b)
{
    if (b.surface)
        return;
    // Docked, it is a popup that slides out over every window; else a piece of the desktop's layer.
    b.popup = b.data.dock != FenceDock::None;
    if (b.popup)
        b.data.rolledUp = false; // a docked fence rolls up into its band by itself
    b.surface = std::make_unique<Surface>(instance_, L"Vitro Fence", false, kFenceShadow, !b.popup);
    b.surface->SetRadius(kFenceRadius);
    b.surface->SetMaterial(MaterialSurface::Widgets);
    Box* target = &b;
    b.surface->paint = [this, target](Canvas& c) { Paint(*target, c); };
    b.surface->message = [this, target](UINT m, WPARAM wp, LPARAM lp, LRESULT& r) { return Message(*target, m, wp, lp, r); };
    if (b.popup) {
        b.peek = std::make_unique<Surface>(instance_, L"Vitro Fence Edge", false, kFenceShadow, true);
        b.peek->SetRadius(kFenceRadius);
        b.peek->SetMaterial(MaterialSurface::Widgets);
        b.peek->paint = [this, target](Canvas& c) { PaintPeek(*target, c); };
        b.peek->message = [this, target](UINT m, WPARAM wp, LPARAM lp, LRESULT& r) { return OnPeekMessage(*target, m, wp, lp, r); };
    }
    if (!b.watch)
        SetFolder(b, b.data.folder, b.data.managed);
    Place(b);
    AttachDrop(b);
    UpdateDrawerTimer();
}

void DesktopFences::Place(Box& b)
{
    if (b.popup) {
        PlaceDrawer(b);
        return;
    }
    const WidgetDisplay* d = DisplayOf(b.data.display);
    if (!d || !b.surface)
        return;
    const float s = ScaleOf(*d);
    RECT r = FenceRect(b.data, d->work, s);
    if (b.data.dock != FenceDock::None)
        r = FlushToEdge(r, b.data.dock, d->work);
    if (!b.surface->Visible()) {
        b.surface->Show(r, false, POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2}, true);
        LayerChanged();
        return;
    }
    b.surface->Move(r);
}

void DesktopFences::PlaceAll()
{
    for (auto& b : boxes_)
        Place(*b);
}

void DesktopFences::LayerChanged()
{
    if (layer)
        layer->RequestRestack();
}

void DesktopFences::Remove(Box& b)
{
    if (renaming_ == &b)
        EndRename(false);
    DetachDrop(b);
    if (b.surface)
        b.surface->Hide(false); // destroyed right after: no closing animation to wait for
    if (b.peek)
        b.peek->Hide(false);
    if (menuBox_ == &b)
        menuBox_ = nullptr;
    Log(L"fences: removed one (its folder stays)");
    std::erase_if(boxes_, [&b](const auto& p) { return p.get() == &b; });
    Save();
    UpdateDrawerTimer();
}

void DesktopFences::AskRemove(Box& b)
{
    if (!b.data.managed || b.missing) {
        Remove(b); // the user's own folder, or none: it stays as it is
        return;
    }
    const std::wstring folder = b.data.folder, title = b.data.title;
    const size_t count = VisibleEntries(folder).size();
    std::wstring desktop;
    if (count) {
        enum : int { kPutBack = 100, kRecycle };
        const std::wstring heading = TrMessage(L"Remove the fence \"{0}\"?", title);
        const std::wstring body = TrMessage(L"{0, plural, one {It holds # item.} other {It holds # items.}} What should happen to them?", int(count));
        const std::wstring putBack = Tr(L"Put them back on the Desktop"), recycle = Tr(L"Move them to the Recycle Bin");
        const TASKDIALOG_BUTTON buttons[]{{kPutBack, putBack.c_str()}, {kRecycle, recycle.c_str()}};
        TASKDIALOGCONFIG config{sizeof(config)};
        config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
        config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        config.pszWindowTitle = Tr(L"Vitro");
        config.pszMainIcon = TD_WARNING_ICON;
        config.pszMainInstruction = heading.c_str();
        config.pszContent = body.c_str();
        config.cButtons = UINT(std::size(buttons));
        config.pButtons = buttons;
        config.nDefaultButton = kPutBack;
        int choice = IDCANCEL;
        if (FAILED(TaskDialogIndirect(&config, &choice, nullptr, nullptr)) || (choice != kPutBack && choice != kRecycle))
            return;
        if (choice == kPutBack)
            desktop = DefaultFenceReturnPaths().desktop;
    }
    Box* target = &b;
    if (!Has(target)) // the dialog ran its own message loop
        return;
    Remove(*target);
    transfers_.RemoveFolder(folder, desktop, host_); // emptied: to the Recycle Bin, as is
}

// ---- folders ----

void DesktopFences::SetFolder(Box& b, const std::wstring& folder, bool managed)
{
    b.data.folder = folder;
    b.data.managed = managed;
    b.items.clear();
    b.order.clear();
    b.read = false;
    b.scroll = 0;
    b.selected.clear();
    b.missing = !IsFolder(folder);
    const WidgetDisplay* d = DisplayOf(b.data.display);
    const int px = int(std::lround(kFenceIcon * (d ? ScaleOf(*d) : 1.f)));
    b.watch = std::make_unique<FolderWatch>(host_, WM_FENCE_FOLDER, std::vector<std::wstring>{folder});
    b.watch->SetActive(true, px);
    if (b.surface)
        b.surface->Invalidate();
}

void DesktopFences::ReadFolders()
{
    for (auto& b : boxes_) {
        if (!b->watch || !b->watch->Read())
            continue;
        b->items = b->watch->Latest();
        b->read = true;
        b->missing = !IsFolder(b->data.folder);
        OrderItems(*b);
        if (b->surface)
            b->surface->Invalidate();
    }
}

void DesktopFences::NewFence(POINT at)
{
    const RECT point{at.x, at.y, at.x + 1, at.y + 1};
    const WidgetDisplay* d = DisplayAt(point);
    const float s = d ? ScaleOf(*d) : 1.f;
    const LONG w = LONG(std::lround(kFenceDefaultW * s)), h = LONG(std::lround(kFenceDefaultH * s));
    const LONG top = at.y - LONG(std::lround(kFenceTitleH * s / 2));
    NewFence(RECT{at.x - w / 2, top, at.x - w / 2 + w, top + h});
}

void DesktopFences::NewFence(const RECT& r)
{
    if (!enabled_)
        return;
    const std::wstring profile = ProfileFolder();
    if (profile.empty())
        return;
    const std::wstring root = profile + L"\\Vitro Fences";
    CreateDirectoryW(root.c_str(), nullptr);
    const std::wstring name = UniqueFolderName(
        FenceFolderName(Tr(L"New Fence")), [&](const std::wstring& n) { return GetFileAttributesW((root + L"\\" + n).c_str()) != INVALID_FILE_ATTRIBUTES; });
    const std::wstring folder = root + L"\\" + name;
    if (!CreateDirectoryW(folder.c_str(), nullptr)) {
        Log(L"fences: could not make a folder for a new fence (%lu)", GetLastError());
        return;
    }
    auto b = std::make_unique<Box>();
    b->data.id = NewFenceId();
    b->data.title = name;
    b->data.folder = folder;
    b->data.managed = true;
    if (const WidgetDisplay* d = DisplayAt(r)) {
        const float s = ScaleOf(*d);
        b->data.display = d->id;
        StoreFenceRect(b->data, r, d->work, s);
        StoreFenceRect(b->data, FenceRect(b->data, d->work, s), d->work, s); // inside the work area, at least the minimum
    }
    Box& made = *b;
    boxes_.push_back(std::move(b));
    Build(made);
    Save();
    Log(L"fences: a new one");
    StartRename(made); // named at once, as a new folder is
}

void DesktopFences::Rename(Box& b, const std::wstring& typed)
{
    std::wstring title = TrimAsciiWhitespace(StripInvisibleUiChars(typed));
    if (title.size() > 120)
        title.resize(120);
    if (title.empty() || title == b.data.title)
        return;
    b.data.title = title;
    if (b.data.managed) {
        // Its own folder follows the name; a mapped folder is the user's and keeps its own.
        const std::wstring parent = ParentDirectoryPath(b.data.folder), current = LastComponent(b.data.folder);
        std::wstring name = FenceFolderName(title, current);
        if (!parent.empty() && _wcsicmp(name.c_str(), current.c_str()) != 0) {
            name = UniqueFolderName(name, [&](const std::wstring& n) { return GetFileAttributesW((parent + L"\\" + n).c_str()) != INVALID_FILE_ATTRIBUTES; });
            const std::wstring target = parent + L"\\" + name, from = b.data.folder;
            b.watch.reset(); // its watch on the folder lets go first
            if (MoveFileExW(from.c_str(), target.c_str(), 0)) {
                SetFolder(b, target, true);
                Log(L"fences: renamed one and its folder");
            } else {
                Log(L"fences: renamed one; its folder stays (%lu)", GetLastError());
                SetFolder(b, from, true);
            }
        }
    }
    Save();
    if (b.surface)
        b.surface->Invalidate();
}

void DesktopFences::PickFolder(Box& b)
{
    winrt::com_ptr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put()))))
        return;
    FILEOPENDIALOGOPTIONS o = 0;
    dialog->GetOptions(&o);
    dialog->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(Tr(L"Choose a folder for the fence"));
    Box* target = &b;
    winrt::com_ptr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(dialog->Show(host_)) || FAILED(dialog->GetResult(item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        return;
    if (Has(target)) { // the dialog ran its own message loop
        target->data.title = LastComponent(path);
        target->data.order.clear();
        SetFolder(*target, path, false);
        Save();
        Log(L"fences: one maps a chosen folder");
    }
    CoTaskMemFree(path);
}

// ---- the menu ----

void DesktopFences::Menu(Box& b, POINT screen)
{
    if (!menu)
        return;
    const Fence& f = b.data;
    std::vector<MenuEntry> entries;
    entries.push_back({f.title, 0, false, false, true});
    entries.push_back({Tr(L"Icon View"), kIcons, f.view == FenceView::Icons});
    entries.push_back({Tr(L"List View"), kList, f.view == FenceView::List});
    entries.push_back({});
    entries.push_back({Tr(L"Sort by Name"), kSortName, f.sort == FenceSort::Name});
    entries.push_back({Tr(L"Sort by Kind"), kSortKind, f.sort == FenceSort::Kind});
    entries.push_back({Tr(L"Sort by Date Modified"), kSortModified, f.sort == FenceSort::Modified});
    entries.push_back({});
    entries.push_back({Tr(L"Rename"), kRename});
    entries.push_back({Tr(f.rolledUp ? L"Expand" : L"Roll Up"), kRollUp});
    entries.push_back({Tr(L"Open in File Explorer"), kOpenFolder, false, b.missing});
    entries.push_back({Tr(L"Map a Folder…"), kMapFolder});
    if (f.dock != FenceDock::None)
        entries.push_back({Tr(L"Stop Hiding at the Edge"), kUndock});
    entries.push_back({});
    entries.push_back({Tr(L"New Fence"), kNew});
    entries.push_back({Tr(L"Remove Fence"), kRemove});
    Box* target = &b;
    menuBox_ = target; // a docked fence stays out while its menu is open
    menu->Open(
        std::move(entries), screen, MenuPlace::Below,
        [this, target, screen](int cmd) {
            if (!Has(target))
                return;
            Fence& d = target->data;
            switch (cmd) {
            case kIcons:
            case kList:
                d.view = cmd == kIcons ? FenceView::Icons : FenceView::List;
                target->scroll = 0;
                break;
            case kSortName:
            case kSortKind:
            case kSortModified:
                d.sort = cmd == kSortName ? FenceSort::Name : cmd == kSortKind ? FenceSort::Kind : FenceSort::Modified;
                OrderItems(*target);
                break;
            case kRollUp:
                d.rolledUp = !d.rolledUp;
                Place(*target);
                break;
            case kOpenFolder: {
                LaunchRequest req;
                req.target = d.folder;
                req.verb = L"open";
                req.kind = LaunchTargetKind::Folder;
                ShellLaunchAsync(std::move(req));
                return;
            }
            case kMapFolder: PickFolder(*target); return;
            case kRename: StartRename(*target); return;
            case kUndock:
                d.dock = FenceDock::None; // it stays where it is, against the edge, on the desktop
                Save();
                Rebuild(*target);
                return;
            case kNew: NewFence(POINT{screen.x + 48, screen.y + 48}); return; // beside this one, not on it
            case kRemove: AskRemove(*target); return;
            default: return;
            }
            Save();
            if (target->surface)
                target->surface->Invalidate();
        },
        [this, target] {
            if (menuBox_ == target)
                menuBox_ = nullptr;
        });
}

} // namespace vitro
