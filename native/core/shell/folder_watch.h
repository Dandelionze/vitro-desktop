// What lies in a fence's folder: each file and folder with its kind (an app's shortcut, a document, a
// picture, a folder, an archive, anything else) and its icon, read on a thread of its own and watched
// for changes while asked for. The owner hears of a change by `msg` posted to its window and takes Latest().
#pragma once

#include "icon_image.h"

#include <windows.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vitro {

enum class FolderItemKind { App, Document, Picture, Folder, Archive, Other };

struct FolderItem {
    std::wstring name; // as Explorer shows it (no .lnk, .url)
    std::wstring path;
    FolderItemKind kind = FolderItemKind::Other;
    int64_t modified = 0; // FILETIME ticks
    std::shared_ptr<const IconImage> icon; // null until read
};

// The kind of a folder entry, by what it is and its extension (pure).
FolderItemKind FolderItemKindOf(const std::wstring& name, bool folder);

class FolderWatch {
public:
    FolderWatch(HWND notify, UINT msg, std::vector<std::wstring> dirs);
    ~FolderWatch();
    FolderWatch(const FolderWatch&) = delete;
    FolderWatch& operator=(const FolderWatch&) = delete;

    // Read (and kept up to date) only while on; px: the icons' size.
    void SetActive(bool on, int px);
    std::vector<FolderItem> Latest() const;
    bool Read() const; // the first reading is in

private:
    void Run();
    // The icons not read yet; true when every one is in (one just moved in may not be readable yet).
    bool ReadIcons(std::vector<FolderItem>& now, int px, std::map<std::wstring, std::shared_ptr<const IconImage>>& icons);

    HWND notify_;
    UINT msg_;
    std::vector<std::wstring> dirs_;
    HANDLE wake_ = nullptr;
    mutable std::mutex mu_;
    std::vector<FolderItem> items_;
    bool read_ = false, active_ = false, stop_ = false;
    int px_ = 64;
    std::thread thread_;
};

} // namespace vitro
