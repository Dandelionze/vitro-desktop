// Files moved or copied into a fence's folder (docs/FENCES.md): by the shell's own IFileOperation,
// so a name taken asks as Explorer asks, and the operation can be undone in File Explorer (Ctrl+Z).
// Each operation runs on a thread of its own (an STA with its own dialogs), never the UI thread;
// FileTransfers waits for those still running when it goes (Vitro exits after the copy ends).
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace vitro {

// Whether every path already lies directly in `folder` (case ignored): dropping them there does nothing.
bool AllDirectlyIn(const std::vector<std::wstring>& paths, const std::wstring& folder);

// Whether `a` and `b` are on one volume (a move there is a rename, not a copy).
bool SameVolume(const std::wstring& a, const std::wstring& b);

// What a folder holds, as a fence shows it: without what Windows keeps hidden (desktop.ini and the like).
struct FolderEntry {
    std::wstring name;
    bool folder = false;
    uint64_t bytes = 0;
};
std::vector<FolderEntry> VisibleEntries(const std::wstring& folder);

class FileTransfers {
public:
    FileTransfers() = default;
    ~FileTransfers();
    FileTransfers(const FileTransfers&) = delete;
    FileTransfers& operator=(const FileTransfers&) = delete;

    // Moves (or copies) `paths` into `folder`; `owner` owns the shell's dialogs. Returns at once.
    void IntoFolder(std::vector<std::wstring> paths, std::wstring folder, bool copy, HWND owner);
    // A removed fence's own folder goes: its items first moved into `desktop` (a name taken there
    // numbered, as Explorer does), or, with `desktop` empty, sent to the Recycle Bin with it. The
    // folder goes to the Recycle Bin once nothing it shows is left in it. Undoable in File Explorer.
    void RemoveFolder(std::wstring folder, std::wstring desktop, HWND owner);

private:
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    void Reap(); // joins the workers that have finished
    void Run(std::function<void()> work);
    std::vector<Worker> workers_;
};

} // namespace vitro
