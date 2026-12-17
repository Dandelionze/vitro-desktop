// A snapshot request the pipe thread (settings_server_snapshots.cpp) hands to the UI thread
// (WM_VITRO_SNAPSHOT, app_snapshots.cpp): checking what a snapshot refers to needs the app
// catalog, and applying one reloads the fences, the widgets and the start menu.
#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace vitro {

struct SnapshotJob {
    enum class Kind { Check, Apply } kind = Kind::Check;
    std::wstring id;
    bool dropMissing = false;      // Apply: without the references found missing
    bool dropEmptyFolders = false; // Apply: and without the folders that leaves empty
    std::string reply;             // the pipe's answer, set by the UI thread
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~SnapshotJob()
    {
        if (done)
            CloseHandle(done);
    }
    SnapshotJob() = default;
    SnapshotJob(const SnapshotJob&) = delete;
    SnapshotJob& operator=(const SnapshotJob&) = delete;
};

// WM_VITRO_SNAPSHOT's lParam: a heap std::shared_ptr<SnapshotJob> the UI thread takes and deletes
// (the pipe thread keeps its own share: it may stop waiting first).
using SnapshotJobHandle = std::shared_ptr<SnapshotJob>;

} // namespace vitro
