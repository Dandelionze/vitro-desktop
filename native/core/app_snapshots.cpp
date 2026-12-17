// The settings app's snapshot-check and snapshot-apply, on the UI thread (docs/SNAPSHOTS.md): what a
// snapshot refers to is looked up in the app catalog and on disk; applying one takes an automatic
// snapshot of the arrangement first, writes the snapshot's files back and reloads what reads them,
// all while Vitro keeps running (the fences' items stay where they are).
#include "app_runtime.h"

#include "log.h"
#include "settings.h"
#include "settings_server.h"
#include "shell/app_catalog.h"
#include "shell/launchpad_order.h"
#include "snapshot_job.h"
#include "snapshot_refs.h"
#include "snapshot_store.h"
#include "ui/desktop_widgets.h"
#include "ui/fence_model.h"
#include "ui/fences.h"
#include "ui/start_menu.h"
#include "utf8_util.h"

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/base.h>

#include <algorithm>
#include <filesystem>

namespace vitro {

namespace json = winrt::Windows::Data::Json;

namespace {

constexpr const wchar_t* kLayoutFiles[] = {L"widgets.json", L"fences.json", L"launchpad.json", L"start.json"};

std::string Reply(const wchar_t* op, const std::wstring& message = {})
{
    json::JsonObject o;
    o.SetNamedValue(L"op", json::JsonValue::CreateStringValue(op));
    if (!message.empty())
        o.SetNamedValue(L"message", json::JsonValue::CreateStringValue(message));
    return WideToUtf8(std::wstring(o.Stringify()));
}

const wchar_t* SourceName(SnapshotRefSource s)
{
    switch (s) {
    case SnapshotRefSource::Dock: return L"dock";
    case SnapshotRefSource::Launchpad: return L"launchpad";
    case SnapshotRefSource::Start: return L"start";
    case SnapshotRefSource::Fence: return L"fence";
    }
    return L"dock";
}

bool IsAbsolutePath(const std::wstring& p) { return (p.size() > 2 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) || p.starts_with(L"\\\\"); }

// A path on a drive that is here: there or not. A network path, or a drive not connected now, cannot say.
SnapshotRefState PathState(const std::wstring& path)
{
    if (!IsAbsolutePath(path) || path.starts_with(L"\\\\"))
        return SnapshotRefState::Unknown;
    const wchar_t root[]{path[0], L':', L'\\', 0};
    const UINT type = GetDriveTypeW(root);
    if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN || type == DRIVE_REMOTE)
        return SnapshotRefState::Unknown;
    if (type == DRIVE_REMOVABLE || type == DRIVE_CDROM) {
        wchar_t label[MAX_PATH]{};
        if (!GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0))
            return SnapshotRefState::Unknown; // no medium in it now
    }
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ? SnapshotRefState::Present : SnapshotRefState::Missing;
}

std::wstring LinkTarget(const std::wstring& lnk)
{
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
        return {};
    const auto file = link.try_as<IPersistFile>();
    wchar_t path[MAX_PATH * 2]{};
    if (!file || FAILED(file->Load(lnk.c_str(), STGM_READ)) || link->GetPath(path, DWORD(std::size(path)), nullptr, 0) != S_OK)
        return {};
    return path;
}

// What is there now: the catalog's apps once read, and the file system.
class RefChecker {
public:
    RefChecker() : loaded_(g_app.catalog && g_app.catalog->Loaded())
    {
        if (loaded_)
            apps_ = g_app.catalog->StartApps();
    }

    SnapshotRefState operator()(const SnapshotRef& r) const
    {
        switch (r.kind) {
        case SnapshotRefKind::Path: return FileState(r.key);
        case SnapshotRefKind::Aumid:
            if (!loaded_)
                return SnapshotRefState::Unknown;
            return std::ranges::any_of(apps_,
                                       [&](const CatalogApp& a) { return _wcsicmp(a.aumid.c_str(), r.key.c_str()) == 0 || SameLaunchpadId(a.id, r.key); }) ?
                       SnapshotRefState::Present :
                       SnapshotRefState::Missing;
        case SnapshotRefKind::App:
            if (loaded_ && std::ranges::any_of(apps_, [&](const CatalogApp& a) { return SameLaunchpadId(a.id, r.key); }))
                return SnapshotRefState::Present;
            if (IsAbsolutePath(r.key))
                return FileState(r.key); // a shortcut or program added by its path
            return loaded_ ? SnapshotRefState::Missing : SnapshotRefState::Unknown;
        }
        return SnapshotRefState::Unknown;
    }

private:
    // A shortcut is there when what it leads to is.
    static SnapshotRefState FileState(const std::wstring& path)
    {
        const SnapshotRefState state = PathState(path);
        if (state != SnapshotRefState::Present || _wcsicmp(std::filesystem::path(path).extension().c_str(), L".lnk") != 0)
            return state;
        const std::wstring target = LinkTarget(path);
        return target.empty() ? state : PathState(target);
    }

    bool loaded_;
    std::vector<CatalogApp> apps_;
};

SnapshotContent ReadContent(const SnapshotStore& store, const SnapshotInfo& info)
{
    SnapshotContent content;
    for (const std::wstring& file : info.files) {
        std::wstring text;
        if (store.ReadFile(info.id, file, text))
            content.files[file] = std::move(text);
    }
    content.shortcuts = info.shortcuts;
    return content;
}

std::string Check(const SnapshotStore& store, const SnapshotInfo& info)
{
    const SnapshotContent content = ReadContent(store, info);
    const RefChecker check;
    json::JsonArray missing;
    size_t unknown = 0;
    for (const SnapshotRef& r : CollectSnapshotRefs(content)) {
        const SnapshotRefState state = check(r);
        unknown += state == SnapshotRefState::Unknown;
        if (state != SnapshotRefState::Missing)
            continue;
        json::JsonObject e;
        e.SetNamedValue(L"source", json::JsonValue::CreateStringValue(SourceName(r.source)));
        e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(r.name));
        e.SetNamedValue(L"key", json::JsonValue::CreateStringValue(r.key));
        missing.Append(e);
    }
    json::JsonArray emptied;
    for (const SnapshotEmptyFolder& f : FilterSnapshot(content, [&](const SnapshotRef& r) { return check(r) == SnapshotRefState::Missing; }, false).emptied) {
        json::JsonObject e;
        e.SetNamedValue(L"source", json::JsonValue::CreateStringValue(SourceName(f.source)));
        e.SetNamedValue(L"id", json::JsonValue::CreateStringValue(f.id));
        e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(f.name));
        emptied.Append(e);
    }
    json::JsonObject r;
    r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(L"refs"));
    r.SetNamedValue(L"missing", missing);
    r.SetNamedValue(L"emptyFolders", emptied);
    r.SetNamedValue(L"unknown", json::JsonValue::CreateNumberValue(double(unknown)));
    r.SetNamedValue(L"catalogReady", json::JsonValue::CreateBooleanValue(g_app.catalog && g_app.catalog->Loaded()));
    return WideToUtf8(std::wstring(r.Stringify()));
}

// The snapshot's shortcuts back in their managed fences' folders; one already there is left as it is.
void RestoreShortcuts(const SnapshotStore& store, const std::wstring& id, const SnapshotContent& content)
{
    std::vector<Fence> fences;
    if (const auto it = content.files.find(L"fences.json"); it != content.files.end())
        ParseFencesJson(it->second, fences);
    size_t restored = 0;
    for (const SnapshotShortcut& s : content.shortcuts) {
        const auto f = std::ranges::find(fences, s.fence, &Fence::id);
        if (f == fences.end() || !f->managed)
            continue;
        SHCreateDirectoryExW(nullptr, f->folder.c_str(), nullptr);
        const std::wstring to = f->folder + L"\\" + s.name;
        if (CopyFileW(store.ShortcutPath(id, s).c_str(), to.c_str(), TRUE))
            ++restored;
    }
    Log(L"snapshots: %zu shortcut(s) put back into their fences", restored);
}

std::string Apply(SnapshotStore& store, const SnapshotInfo& info, bool dropMissing, bool dropEmptyFolders)
{
    if (info.settingsVersion > Settings::kVersion)
        return Reply(L"error", L"made by a newer Vitro");
    SnapshotContent content = ReadContent(store, info);
    if (dropMissing) {
        const RefChecker check;
        content = FilterSnapshot(content, [&](const SnapshotRef& r) { return check(r) == SnapshotRefState::Missing; }, dropEmptyFolders).content;
    }
    const auto backup = store.Create(L"", true);
    if (!backup)
        return Reply(L"error", L"could not save the current arrangement first");
    const std::wstring data = DataDirectory();
    for (const wchar_t* file : kLayoutFiles) {
        const std::wstring path = data + L"\\" + file;
        if (const auto it = content.files.find(file); it != content.files.end()) {
            if (!WriteTextFile(path, it->second))
                Log(L"snapshots: could not write %s (%lu)", path.c_str(), GetLastError());
        } else {
            DeleteFileW(path.c_str()); // never written when it was taken: the defaults
        }
    }
    RestoreShortcuts(store, info.id, content);
    Settings restored;
    if (const auto it = content.files.find(L"settings.json"); it == content.files.end() || !Settings::FromJson(it->second, Settings{}, restored))
        restored = Settings{};
    restored.Clamp();
    if (g_app.server && !g_app.server->Modify([&](Settings& s) { s = restored; }))
        Log(L"snapshots: the settings could not be saved");
    if (g_app.widgets)
        g_app.widgets->ReloadLayout();
    if (g_app.fences)
        g_app.fences->ReloadLayout();
    if (g_app.start)
        g_app.start->ReloadLayout();
    Log(L"snapshots: %s restored (%s)", info.id.c_str(), dropMissing ? L"without what is gone" : L"as it was");
    json::JsonObject r;
    r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(L"ok"));
    r.SetNamedValue(L"backup", json::JsonValue::CreateStringValue(backup->id));
    return WideToUtf8(std::wstring(r.Stringify()));
}

} // namespace

void RunSnapshotJob(LPARAM l)
{
    const std::unique_ptr<SnapshotJobHandle> handle(reinterpret_cast<SnapshotJobHandle*>(l));
    if (!handle || !*handle)
        return;
    SnapshotJob& job = **handle;
    SnapshotStore store(DataDirectory());
    const auto info = store.Find(job.id);
    if (!info)
        job.reply = Reply(L"error", L"unknown snapshot");
    else if (job.kind == SnapshotJob::Kind::Check)
        job.reply = Check(store, *info);
    else
        job.reply = Apply(store, *info, job.dropMissing, job.dropEmptyFolders);
    SetEvent(job.done);
}

} // namespace vitro
