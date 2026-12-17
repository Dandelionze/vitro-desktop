#include "shell/fence_files.h"

#include "log.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <algorithm>
#include <thread>

namespace vitro {

namespace {

std::wstring ParentOf(const std::wstring& path)
{
    std::wstring p = path;
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : p.substr(0, slash);
}

std::wstring Trimmed(std::wstring p)
{
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    return p;
}

std::wstring VolumeOf(const std::wstring& path)
{
    wchar_t volume[MAX_PATH]{};
    return GetVolumePathNameW(path.c_str(), volume, MAX_PATH) ? std::wstring(volume) : std::wstring();
}

void Transfer(const std::vector<std::wstring>& paths, const std::wstring& folder, bool copy, HWND owner)
{
    winrt::com_ptr<IFileOperation> op;
    winrt::com_ptr<IShellItem> to;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()))) ||
        FAILED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(to.put())))) {
        Log(L"fences: no file operation for the folder");
        return;
    }
    op->SetOwnerWindow(owner);
    op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR | FOFX_ADDUNDORECORD);
    size_t queued = 0;
    for (const std::wstring& path : paths) {
        winrt::com_ptr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put()))))
            continue;
        if (SUCCEEDED(copy ? op->CopyItem(item.get(), to.get(), nullptr, nullptr) : op->MoveItem(item.get(), to.get(), nullptr, nullptr)))
            ++queued;
    }
    if (!queued)
        return;
    const HRESULT hr = op->PerformOperations();
    BOOL aborted = FALSE;
    op->GetAnyOperationsAborted(&aborted);
    Log(L"fences: %s %zu item(s) into a fence (0x%08lx%s)", copy ? L"copied" : L"moved", queued, static_cast<unsigned long>(hr),
        aborted ? L", some cancelled" : L"");
}

// Moves the items `folder` shows into `desktop`, then (all gone) the folder itself to the Recycle Bin;
// with `desktop` empty, the folder and all in it to the Recycle Bin.
void Remove(const std::wstring& folder, const std::wstring& desktop, HWND owner)
{
    const auto operation = [owner](DWORD flags) {
        winrt::com_ptr<IFileOperation> op;
        if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()))))
            return op;
        op->SetOwnerWindow(owner);
        op->SetOperationFlags(flags | FOF_ALLOWUNDO | FOFX_ADDUNDORECORD);
        return op;
    };
    const auto item = [](const std::wstring& path) {
        winrt::com_ptr<IShellItem> out;
        SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(out.put()));
        return out;
    };
    if (!desktop.empty()) {
        const auto op = operation(FOF_NOCONFIRMMKDIR | FOF_RENAMEONCOLLISION);
        const auto to = item(desktop);
        if (!op || !to) {
            Log(L"fences: no file operation to put a removed fence's items out");
            return;
        }
        size_t queued = 0;
        for (const FolderEntry& e : VisibleEntries(folder))
            if (const auto from = item(folder + L"\\" + e.name); from && SUCCEEDED(op->MoveItem(from.get(), to.get(), nullptr, nullptr)))
                ++queued;
        if (queued) {
            const HRESULT hr = op->PerformOperations();
            BOOL aborted = FALSE;
            op->GetAnyOperationsAborted(&aborted);
            Log(L"fences: a removed fence's %zu item(s) put on the Desktop (0x%08lx%s)", queued, static_cast<unsigned long>(hr),
                aborted ? L", some cancelled" : L"");
        }
        if (!VisibleEntries(folder).empty()) {
            Log(L"fences: a removed fence's folder keeps what did not move");
            return;
        }
    }
    const auto op = operation(FOF_NOCONFIRMATION | FOFX_RECYCLEONDELETE);
    const auto gone = item(folder);
    if (!op || !gone || FAILED(op->DeleteItem(gone.get(), nullptr))) {
        Log(L"fences: could not send a removed fence's folder to the Recycle Bin");
        return;
    }
    const HRESULT hr = op->PerformOperations();
    Log(L"fences: a removed fence's folder sent to the Recycle Bin (0x%08lx)", static_cast<unsigned long>(hr));
}

} // namespace

std::vector<FolderEntry> VisibleEntries(const std::wstring& folder)
{
    std::vector<FolderEntry> out;
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE)
        return out;
    do {
        const std::wstring name = fd.cFileName;
        const bool hidden = (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
        if (name == L"." || name == L".." || hidden || _wcsicmp(name.c_str(), L"desktop.ini") == 0)
            continue;
        out.push_back({name, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return out;
}

bool AllDirectlyIn(const std::vector<std::wstring>& paths, const std::wstring& folder)
{
    const std::wstring dir = Trimmed(folder);
    return !paths.empty() && std::ranges::all_of(paths, [&](const std::wstring& p) { return _wcsicmp(ParentOf(p).c_str(), dir.c_str()) == 0; });
}

bool SameVolume(const std::wstring& a, const std::wstring& b)
{
    const std::wstring va = VolumeOf(a), vb = VolumeOf(b);
    return !va.empty() && _wcsicmp(va.c_str(), vb.c_str()) == 0;
}

FileTransfers::~FileTransfers()
{
    for (Worker& w : workers_)
        if (w.thread.joinable())
            w.thread.join();
}

void FileTransfers::Reap()
{
    std::erase_if(workers_, [](Worker& w) {
        if (!w.done->load())
            return false;
        w.thread.join();
        return true;
    });
}

void FileTransfers::Run(std::function<void()> work)
{
    Reap();
    auto done = std::make_shared<std::atomic<bool>>(false);
    // A long copy, or the shell's question, must not hold the UI thread up.
    std::thread thread([work = std::move(work), done] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        work();
        if (SUCCEEDED(com))
            CoUninitialize();
        done->store(true);
    });
    workers_.push_back({std::move(thread), std::move(done)});
}

void FileTransfers::IntoFolder(std::vector<std::wstring> paths, std::wstring folder, bool copy, HWND owner)
{
    if (paths.empty() || folder.empty())
        return;
    Run([paths = std::move(paths), folder = std::move(folder), copy, owner] { Transfer(paths, folder, copy, owner); });
}

void FileTransfers::RemoveFolder(std::wstring folder, std::wstring desktop, HWND owner)
{
    if (folder.empty())
        return;
    Run([folder = std::move(folder), desktop = std::move(desktop), owner] { Remove(folder, desktop, owner); });
}

} // namespace vitro
