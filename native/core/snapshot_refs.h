// What a snapshot (snapshot_store.h) refers to outside itself, and the snapshot without what is gone.
// The dock's pins (settings.json), Launchpad's and the start menu's apps (catalog ids), a mapped
// fence's folder and the targets of the managed fences' shortcuts. Whether each is still there is
// the caller's to say (app_snapshots.cpp asks the app catalog and the file system); this part is pure.
#pragma once

#include "snapshot_store.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace vitro {

enum class SnapshotRefSource { Dock, Launchpad, Start, Fence };
enum class SnapshotRefKind {
    App,   // a catalog id (CatalogApp::id): an AUMID, a known-folder path, a shortcut's path
    Path,  // a file or folder
    Aumid, // an AppUserModelID (a pin without a path)
};
enum class SnapshotRefState { Present, Missing, Unknown };

struct SnapshotRef {
    SnapshotRefSource source = SnapshotRefSource::Dock;
    SnapshotRefKind kind = SnapshotRefKind::App;
    std::wstring key;  // the id, path or AUMID
    std::wstring name; // as the user knew it
    bool operator==(const SnapshotRef&) const = default;
};

// A folder of apps (Launchpad's, the start menu's) all of whose apps are gone. A folder cannot be empty:
// it is either removed, or kept whole (its apps with it) for when they come back.
struct SnapshotEmptyFolder {
    SnapshotRefSource source = SnapshotRefSource::Launchpad;
    std::wstring id; // "folder:<n>"
    std::wstring name;
    bool operator==(const SnapshotEmptyFolder&) const = default;
};

// A snapshot's files by name (kSnapshotFiles; one it lacks is absent) and its shortcuts.
struct SnapshotContent {
    std::map<std::wstring, std::wstring> files;
    std::vector<SnapshotShortcut> shortcuts;
};

// Each reference once per source, in the files' order.
std::vector<SnapshotRef> CollectSnapshotRefs(const SnapshotContent& content);

// A name for an id without one: a path's file name without its extension, an AUMID's package name.
std::wstring SnapshotRefDisplayName(const std::wstring& key);

struct SnapshotFiltered {
    SnapshotContent content;
    std::vector<SnapshotEmptyFolder> emptied; // folders that lost all their apps
};

// The snapshot without the references `drop` names. A folder all of whose apps go is listed, and removed
// when `dropEmptyFolders`, else kept whole. Files without a dropped reference are returned as they were.
SnapshotFiltered FilterSnapshot(const SnapshotContent& content, const std::function<bool(const SnapshotRef&)>& drop, bool dropEmptyFolders);

} // namespace vitro
