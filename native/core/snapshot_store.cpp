#include "snapshot_store.h"

#include "log.h"
#include "settings.h"
#include "shell/fence_files.h"
#include "ui/fence_model.h"

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/base.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>

namespace vitro {

namespace json = winrt::Windows::Data::Json;
namespace fs = std::filesystem;

namespace {

std::wstring Str(const json::JsonObject& o, const wchar_t* key)
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}

bool IsShortcutName(const std::wstring& name)
{
    const fs::path ext = fs::path(name).extension();
    return _wcsicmp(ext.c_str(), L".lnk") == 0 || _wcsicmp(ext.c_str(), L".url") == 0;
}

// Where a .lnk leads (its path, environment variables expanded); empty when not a file system path.
std::wstring ShortcutTarget(const std::wstring& lnk)
{
    if (_wcsicmp(fs::path(lnk).extension().c_str(), L".lnk") != 0)
        return {};
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
        return {};
    const auto file = link.try_as<IPersistFile>();
    wchar_t path[MAX_PATH * 2]{};
    if (!file || FAILED(file->Load(lnk.c_str(), STGM_READ)) || link->GetPath(path, DWORD(std::size(path)), nullptr, 0) != S_OK)
        return {};
    return path;
}

std::wstring LocalStamp(bool forId)
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t text[32]{};
    if (forId)
        swprintf_s(text, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    else
        swprintf_s(text, L"%04u-%02u-%02uT%02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return text;
}

int SettingsVersionOf(const std::wstring& text)
{
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o))
        return 0;
    const auto v = o.TryLookup(L"version");
    return v && v.ValueType() == json::JsonValueType::Number ? int(v.GetNumber()) : 0;
}

bool CopyInto(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    return CopyFileW(from.c_str(), to.c_str(), FALSE) != FALSE;
}

} // namespace

bool IsSnapshotFile(const std::wstring& name)
{
    return std::ranges::any_of(kSnapshotFiles, [&](const wchar_t* f) { return name == f; });
}

bool IsSnapshotId(const std::wstring& id)
{
    return id.size() >= 15 && id.size() <= 24 && std::ranges::all_of(id, [](wchar_t c) { return (c >= L'0' && c <= L'9') || c == L'-'; });
}

bool IsPlainName(const std::wstring& name)
{
    if (name.empty() || name.size() > 200 || name == L"." || name == L"..")
        return false;
    return std::ranges::none_of(name, [](wchar_t c) { return c < 32 || std::wcschr(L"\\/:*?\"<>|", c) != nullptr; });
}

bool ParseSnapshotManifest(const std::wstring& text, SnapshotInfo& out)
{
    out = {};
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o))
        return false;
    const auto version = o.TryLookup(L"version");
    if (!version || version.ValueType() != json::JsonValueType::Number || version.GetNumber() > kSnapshotVersion)
        return false;
    out.name = Str(o, L"name");
    out.created = Str(o, L"created");
    const auto automatic = o.TryLookup(L"automatic");
    out.automatic = automatic && automatic.ValueType() == json::JsonValueType::Boolean && automatic.GetBoolean();
    const auto sv = o.TryLookup(L"settingsVersion");
    out.settingsVersion = sv && sv.ValueType() == json::JsonValueType::Number ? int(sv.GetNumber()) : 0;
    if (const auto files = o.TryLookup(L"files"); files && files.ValueType() == json::JsonValueType::Array)
        for (const auto& f : files.GetArray())
            if (f.ValueType() == json::JsonValueType::String && IsSnapshotFile(std::wstring(f.GetString())) &&
                std::ranges::find(out.files, std::wstring(f.GetString())) == out.files.end())
                out.files.emplace_back(f.GetString());
    if (const auto list = o.TryLookup(L"shortcuts"); list && list.ValueType() == json::JsonValueType::Array)
        for (const auto& v : list.GetArray()) {
            if (v.ValueType() != json::JsonValueType::Object)
                continue;
            const json::JsonObject e = v.GetObject();
            SnapshotShortcut s{Str(e, L"fence"), Str(e, L"name"), Str(e, L"target")};
            if (IsPlainName(s.fence) && IsPlainName(s.name) && IsShortcutName(s.name))
                out.shortcuts.push_back(std::move(s));
        }
    return true;
}

std::wstring SerializeSnapshotManifest(const SnapshotInfo& info)
{
    json::JsonObject o;
    o.SetNamedValue(L"version", json::JsonValue::CreateNumberValue(kSnapshotVersion));
    o.SetNamedValue(L"name", json::JsonValue::CreateStringValue(info.name));
    o.SetNamedValue(L"automatic", json::JsonValue::CreateBooleanValue(info.automatic));
    o.SetNamedValue(L"created", json::JsonValue::CreateStringValue(info.created));
    o.SetNamedValue(L"settingsVersion", json::JsonValue::CreateNumberValue(info.settingsVersion));
    json::JsonArray files;
    for (const std::wstring& f : info.files)
        files.Append(json::JsonValue::CreateStringValue(f));
    o.SetNamedValue(L"files", files);
    json::JsonArray shortcuts;
    for (const SnapshotShortcut& s : info.shortcuts) {
        json::JsonObject e;
        e.SetNamedValue(L"fence", json::JsonValue::CreateStringValue(s.fence));
        e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(s.name));
        e.SetNamedValue(L"target", json::JsonValue::CreateStringValue(s.target));
        shortcuts.Append(e);
    }
    o.SetNamedValue(L"shortcuts", shortcuts);
    return std::wstring(o.Stringify());
}

SnapshotStore::SnapshotStore(std::wstring dataDir) : data_(std::move(dataDir)), root_(data_ + L"\\snapshots") {}

std::vector<SnapshotInfo> SnapshotStore::List() const
{
    std::vector<SnapshotInfo> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(root_, ec)) {
        const std::wstring id = entry.path().filename().wstring();
        if (!entry.is_directory(ec) || !IsSnapshotId(id))
            continue;
        if (auto info = Find(id))
            out.push_back(std::move(*info));
    }
    std::ranges::sort(out, [](const SnapshotInfo& a, const SnapshotInfo& b) { return a.id > b.id; });
    return out;
}

std::optional<SnapshotInfo> SnapshotStore::Find(const std::wstring& id) const
{
    if (!IsSnapshotId(id))
        return std::nullopt;
    SnapshotInfo info;
    if (!ParseSnapshotManifest(ReadTextFile(Folder(id) + L"\\manifest.json"), info))
        return std::nullopt;
    info.id = id;
    return info;
}

std::wstring SnapshotStore::NewId() const
{
    const std::wstring stamp = LocalStamp(true);
    std::wstring id = stamp;
    for (int n = 2; GetFileAttributesW(Folder(id).c_str()) != INVALID_FILE_ATTRIBUTES; ++n)
        id = stamp + L"-" + std::to_wstring(n);
    return id;
}

std::optional<SnapshotInfo> SnapshotStore::Create(const std::wstring& name, bool automatic)
{
    SnapshotInfo info;
    info.id = NewId();
    info.name = name.substr(0, 120);
    info.automatic = automatic;
    info.created = LocalStamp(false);
    const fs::path folder = Folder(info.id);
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        Log(L"snapshots: could not make %s (%d)", folder.c_str(), ec.value());
        return std::nullopt;
    }
    for (const wchar_t* file : kSnapshotFiles) {
        const fs::path from = fs::path(data_) / file;
        if (GetFileAttributesW(from.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue; // never written yet: restoring brings the defaults back
        if (!CopyInto(from, folder / file)) {
            Log(L"snapshots: could not copy %s (%lu)", from.c_str(), GetLastError());
            fs::remove_all(folder, ec);
            return std::nullopt;
        }
        info.files.emplace_back(file);
    }
    if (std::ranges::find(info.files, std::wstring(L"settings.json")) != info.files.end())
        info.settingsVersion = SettingsVersionOf(ReadTextFile((folder / L"settings.json").wstring()));
    std::vector<Fence> fences;
    ParseFencesJson(ReadTextFile(data_ + L"\\fences.json"), fences);
    for (const Fence& f : fences) {
        if (!f.managed || !IsPlainName(f.id))
            continue;
        for (const FolderEntry& e : VisibleEntries(f.folder)) {
            if (e.folder || !IsShortcutName(e.name))
                continue; // the fence's own files are the user's, not its arrangement
            const fs::path from = fs::path(f.folder) / e.name;
            if (CopyInto(from, folder / L"fences" / f.id / e.name))
                info.shortcuts.push_back({f.id, e.name, ShortcutTarget(from.wstring())});
        }
    }
    if (!WriteTextFile((folder / L"manifest.json").wstring(), SerializeSnapshotManifest(info))) {
        Log(L"snapshots: could not write the manifest (%lu)", GetLastError());
        fs::remove_all(folder, ec);
        return std::nullopt;
    }
    Log(L"snapshots: %s taken (%zu file(s), %zu shortcut(s)%s)", info.id.c_str(), info.files.size(), info.shortcuts.size(), automatic ? L", automatic" : L"");
    if (automatic)
        PruneAutomatic();
    return info;
}

bool SnapshotStore::Delete(const std::wstring& id)
{
    if (!Find(id))
        return false;
    std::error_code ec;
    fs::remove_all(Folder(id), ec);
    if (ec)
        Log(L"snapshots: could not delete %s (%d)", id.c_str(), ec.value());
    return !ec;
}

bool SnapshotStore::ReadFile(const std::wstring& id, const std::wstring& file, std::wstring& text) const
{
    const auto info = Find(id);
    if (!info || std::ranges::find(info->files, file) == info->files.end())
        return false;
    text = ReadTextFile(Folder(id) + L"\\" + file);
    return true;
}

std::wstring SnapshotStore::ShortcutPath(const std::wstring& id, const SnapshotShortcut& s) const
{
    return Folder(id) + L"\\fences\\" + s.fence + L"\\" + s.name;
}

std::optional<SnapshotInfo> SnapshotStore::Adopt(const std::wstring& folder)
{
    std::error_code ec;
    const fs::path from = fs::weakly_canonical(fs::path(folder), ec);
    const fs::path root = fs::weakly_canonical(fs::path(root_), ec);
    if (ec || _wcsicmp(from.parent_path().c_str(), root.c_str()) != 0 || IsSnapshotId(from.filename().wstring()))
        return std::nullopt; // only an unpacked folder of the store's own, never one of its snapshots
    SnapshotInfo info;
    const bool parsed = ParseSnapshotManifest(ReadTextFile((from / L"manifest.json").wstring()), info);
    std::optional<SnapshotInfo> adopted;
    if (parsed) {
        info.id = NewId();
        info.automatic = false; // brought in by the user: kept until deleted
        const fs::path to = Folder(info.id);
        std::erase_if(info.files, [&](const std::wstring& f) { return !fs::is_regular_file(from / f, ec) || !CopyInto(from / f, to / f); });
        std::erase_if(info.shortcuts, [&](const SnapshotShortcut& s) {
            const fs::path p = from / L"fences" / s.fence / s.name;
            return !fs::is_regular_file(p, ec) || !CopyInto(p, to / L"fences" / s.fence / s.name);
        });
        fs::create_directories(to, ec);
        if (WriteTextFile((to / L"manifest.json").wstring(), SerializeSnapshotManifest(info)))
            adopted = info;
        else
            fs::remove_all(to, ec);
    }
    fs::remove_all(from, ec);
    Log(adopted ? L"snapshots: imported as %s" : L"snapshots: an imported snapshot was not valid%s", adopted ? info.id.c_str() : L"");
    return adopted;
}

void SnapshotStore::PruneAutomatic(size_t keep)
{
    size_t seen = 0;
    for (const SnapshotInfo& s : List()) // newest first
        if (s.automatic && ++seen > keep)
            Delete(s.id);
}

} // namespace vitro
