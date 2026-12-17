#include "shell/fence_return.h"

#include "product.g.h"
#include "log.h"
#include "settings.h"
#include "shell/fence_files.h"
#include "shell/process_integrity.h"

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/base.h>

#include <algorithm>

namespace vitro {

namespace json = winrt::Windows::Data::Json;

namespace {

constexpr auto& kMutex = product::kFenceReturnLocal; // the core and the guard, one at a time

std::wstring Str(const json::JsonObject& o, const wchar_t* key)
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}

bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool IsFolder(const std::wstring& path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring KnownFolder(REFKNOWNFOLDERID id)
{
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path)) && path)
        out = path;
    CoTaskMemFree(path);
    return out;
}

class ScopedMutex {
public:
    ScopedMutex()
    {
        KernelObjectSecurity security = KernelObjectSecurity::CreateSameUserMutex();
        handle_ = CreateMutexW(security.Get(), FALSE, kMutex);
        if (!handle_)
            return;
        const DWORD wait = WaitForSingleObject(handle_, 10000);
        held_ = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
        if (!held_)
            Log(L"fences: another copy is still returning items (%lu)", wait);
    }
    ~ScopedMutex()
    {
        if (held_)
            ReleaseMutex(handle_);
        if (handle_)
            CloseHandle(handle_);
    }
    ScopedMutex(const ScopedMutex&) = delete;
    ScopedMutex& operator=(const ScopedMutex&) = delete;
    bool Held() const { return held_; }

private:
    HANDLE handle_ = nullptr;
    bool held_ = false;
};

std::vector<FenceReturnItem> ReadList(const std::wstring& path)
{
    std::vector<FenceReturnItem> items;
    const std::wstring text = ReadTextFile(path);
    if (!text.empty() && !ParseFenceReturnJson(text, items))
        Log(L"fences: %s is not a return list; ignored", path.c_str());
    return items;
}

void WriteList(const std::wstring& path, const std::vector<FenceReturnItem>& items)
{
    if (items.empty()) {
        DeleteFileW(path.c_str());
        return;
    }
    if (!WriteTextFile(path, SerializeFenceReturnJson(items)))
        Log(L"fences: could not write the return list (%lu)", GetLastError());
}

bool MakeShortcut(const std::wstring& at, const std::wstring& target, const std::wstring& folder)
{
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) || FAILED(link->SetPath(target.c_str())))
        return false;
    link->SetWorkingDirectory(folder.c_str());
    const auto file = link.try_as<IPersistFile>();
    return file && SUCCEEDED(file->Save(at.c_str(), TRUE));
}

// `path` with its long names (a path may come with 8.3 names, a shortcut keeps the long ones).
std::wstring LongPath(const std::wstring& path)
{
    const DWORD n = GetLongPathNameW(path.c_str(), nullptr, 0);
    if (!n)
        return path;
    std::wstring out(n, L'\0');
    const DWORD got = GetLongPathNameW(path.c_str(), out.data(), n);
    if (!got || got >= n)
        return path;
    out.resize(got);
    return out;
}

bool IsShortcutTo(const std::wstring& at, const std::wstring& target)
{
    winrt::com_ptr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
        return false;
    const auto file = link.try_as<IPersistFile>();
    wchar_t path[MAX_PATH * 2]{};
    return file && SUCCEEDED(file->Load(at.c_str(), STGM_READ)) && SUCCEEDED(link->GetPath(path, DWORD(std::size(path)), nullptr, SLGP_RAWPATH)) &&
           _wcsicmp(LongPath(path).c_str(), LongPath(target).c_str()) == 0;
}

bool SameItem(const FenceReturnItem& a, const FenceReturnItem& b)
{
    return _wcsicmp(a.folder.c_str(), b.folder.c_str()) == 0 && _wcsicmp(a.name.c_str(), b.name.c_str()) == 0;
}

} // namespace

// ---- pure ----

FenceReturnMode FenceReturnModeFor(bool folder, uint64_t bytes, bool sameVolume)
{
    if (sameVolume)
        return FenceReturnMode::Move; // a rename, whatever its size
    return !folder && bytes <= kFenceReturnCopyMaxBytes ? FenceReturnMode::Move : FenceReturnMode::Shortcut;
}

std::wstring FreeDesktopName(const std::wstring& name, bool folder, const std::function<bool(const std::wstring&)>& taken)
{
    if (!taken(name))
        return name;
    const size_t dot = folder ? std::wstring::npos : name.find_last_of(L'.');
    const bool hasExt = dot != std::wstring::npos && dot > 0;
    const std::wstring stem = hasExt ? name.substr(0, dot) : name, ext = hasExt ? name.substr(dot) : std::wstring();
    for (int n = 2;; ++n) {
        std::wstring candidate = stem + L" (" + std::to_wstring(n) + L")" + ext;
        if (!taken(candidate))
            return candidate;
    }
}

bool ParseFenceReturnJson(const std::wstring& text, std::vector<FenceReturnItem>& out)
{
    out.clear();
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o) || !o.HasKey(L"items") || o.GetNamedValue(L"items").ValueType() != json::JsonValueType::Array)
        return false;
    for (const auto& v : o.GetNamedArray(L"items")) {
        if (v.ValueType() != json::JsonValueType::Object)
            continue;
        const json::JsonObject e = v.GetObject();
        FenceReturnItem item{Str(e, L"folder"), Str(e, L"name"), Str(e, L"desktop")};
        if (item.folder.empty() || item.name.empty() || item.desktop.empty())
            continue;
        const auto shortcut = e.TryLookup(L"shortcut");
        item.shortcut = shortcut && shortcut.ValueType() == json::JsonValueType::Boolean && shortcut.GetBoolean();
        out.push_back(std::move(item));
    }
    return true;
}

std::wstring SerializeFenceReturnJson(const std::vector<FenceReturnItem>& items)
{
    json::JsonArray list;
    for (const FenceReturnItem& item : items) {
        json::JsonObject e;
        e.SetNamedValue(L"folder", json::JsonValue::CreateStringValue(item.folder));
        e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(item.name));
        e.SetNamedValue(L"desktop", json::JsonValue::CreateStringValue(item.desktop));
        if (item.shortcut)
            e.SetNamedValue(L"shortcut", json::JsonValue::CreateBooleanValue(true));
        list.Append(e);
    }
    json::JsonObject o;
    o.SetNamedValue(L"version", json::JsonValue::CreateNumberValue(1));
    o.SetNamedValue(L"items", list);
    return std::wstring(o.Stringify());
}

// ---- the file system ----

FenceReturnPaths DefaultFenceReturnPaths()
{
    const std::wstring data = DataDirectory();
    return {KnownFolder(FOLDERID_Desktop), KnownFolder(FOLDERID_PublicDesktop), data + L"\\fence-return.json", data + L"\\fences-holding"};
}

bool FencesHolding(const FenceReturnPaths& paths) { return Exists(paths.mark); }

size_t ReturnFenceItems(const std::vector<std::wstring>& folders, const FenceReturnPaths& paths)
{
    if (paths.desktop.empty() || !IsFolder(paths.desktop))
        return 0;
    const ScopedMutex lock;
    if (!lock.Held())
        return 0;
    std::vector<FenceReturnItem> listed = ReadList(paths.list);
    std::vector<std::wstring> planned; // the Desktop names given out so far
    const auto taken = [&](const std::wstring& n) {
        return Exists(paths.desktop + L"\\" + n) || (!paths.publicDesktop.empty() && Exists(paths.publicDesktop + L"\\" + n)) ||
               std::ranges::any_of(planned, [&](const std::wstring& p) { return _wcsicmp(p.c_str(), n.c_str()) == 0; });
    };
    struct Step {
        FenceReturnItem item;
        bool folder = false;
    };
    std::vector<Step> steps;
    for (const std::wstring& folder : folders) {
        if (!IsFolder(folder))
            continue;
        const bool sameVolume = SameVolume(folder, paths.desktop);
        for (const FolderEntry& f : VisibleEntries(folder)) {
            const bool shortcut = FenceReturnModeFor(f.folder, f.bytes, sameVolume) == FenceReturnMode::Shortcut;
            const std::wstring name = shortcut ? FreeDesktopName(f.name + L".lnk", false, taken) : FreeDesktopName(f.name, f.folder, taken);
            planned.push_back(name);
            steps.push_back({{folder, f.name, paths.desktop + L"\\" + name, shortcut}, f.folder});
        }
    }
    // Listed before anything moves: whatever an interruption leaves on the Desktop goes back in.
    std::vector<FenceReturnItem> all = listed;
    for (const Step& s : steps) {
        std::erase_if(all, [&](const FenceReturnItem& e) { return SameItem(e, s.item); });
        all.push_back(s.item);
    }
    if (!steps.empty())
        WriteList(paths.list, all);
    size_t moved = 0;
    for (const Step& s : steps) {
        const std::wstring from = s.item.folder + L"\\" + s.item.name;
        const bool ok = s.item.shortcut ? MakeShortcut(s.item.desktop, from, s.item.folder) :
                                          MoveFileExW(from.c_str(), s.item.desktop.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH) != FALSE;
        if (ok) {
            ++moved;
            continue;
        }
        Log(L"fences: could not return %s to the Desktop (%lu)", from.c_str(), GetLastError());
        std::erase_if(all, [&](const FenceReturnItem& e) { return SameItem(e, s.item); });
    }
    if (!steps.empty())
        WriteList(paths.list, all);
    DeleteFileW(paths.mark.c_str());
    if (!steps.empty())
        Log(L"fences: %zu of %zu item(s) returned to the Desktop", moved, steps.size());
    return moved;
}

size_t StowFenceItems(const FenceReturnPaths& paths)
{
    const ScopedMutex lock;
    if (!lock.Held())
        return 0;
    const std::vector<FenceReturnItem> listed = ReadList(paths.list);
    std::vector<FenceReturnItem> left; // to try again next time (the item was in use)
    size_t back = 0;
    for (const FenceReturnItem& e : listed) {
        if (!Exists(e.desktop))
            continue; // deleted or renamed on the Desktop meanwhile: the user's choice
        const std::wstring home = e.folder + L"\\" + e.name;
        if (e.shortcut) {
            if (IsShortcutTo(e.desktop, home) && DeleteFileW(e.desktop.c_str()))
                ++back;
            continue;
        }
        if (!IsFolder(e.folder) || Exists(home))
            continue; // its fence's folder is gone, or the name taken there: it stays on the Desktop
        if (MoveFileExW(e.desktop.c_str(), home.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
            ++back;
            continue;
        }
        const DWORD error = GetLastError();
        Log(L"fences: could not put %s back into its fence (%lu)", e.desktop.c_str(), error);
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION)
            left.push_back(e);
    }
    WriteList(paths.list, left);
    if (!WriteTextFile(paths.mark, L"1"))
        Log(L"fences: could not set the holding mark (%lu)", GetLastError());
    if (!listed.empty())
        Log(L"fences: %zu of %zu item(s) back in their fences", back, listed.size());
    return back;
}

} // namespace vitro
