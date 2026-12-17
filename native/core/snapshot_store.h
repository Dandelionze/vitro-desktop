// Snapshots of the user's arrangement (docs/SNAPSHOTS.md): restore points kept under
// %LOCALAPPDATA%\Vitro\snapshots\<id>\, each a copy of the settings and layout files and of the
// shortcuts in the managed fences' folders, with a manifest.json written last (a folder without
// one is unfinished and ignored). Automatic ones (made before a restore) are pruned to the newest
// kSnapshotAutoKeep; the user's own stay until deleted. No window, no catalog: what a snapshot
// refers to is checked, and a snapshot applied, by the core (app_snapshots.cpp).
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vitro {

constexpr size_t kSnapshotAutoKeep = 10;
constexpr int kSnapshotVersion = 1;

// The data folder's files a snapshot keeps (stage.json, weather.json, system.json and caches are the machine's).
inline constexpr const wchar_t* kSnapshotFiles[] = {L"settings.json", L"widgets.json", L"fences.json", L"launchpad.json", L"start.json"};
bool IsSnapshotFile(const std::wstring& name);

// A shortcut from a managed fence's folder: kept as fences\<fence>\<name> in the snapshot.
struct SnapshotShortcut {
    std::wstring fence;  // the fence's id
    std::wstring name;   // its file name (.lnk or .url)
    std::wstring target; // where it led when taken (a .lnk's path), empty when not a file
    bool operator==(const SnapshotShortcut&) const = default;
};

struct SnapshotInfo {
    std::wstring id;   // its folder's name: yyyyMMdd-HHmmss[-n]
    std::wstring name; // the user's, may be empty
    bool automatic = false;
    std::wstring created;    // local time, yyyy-MM-ddTHH:mm:ss
    int settingsVersion = 0; // settings.json's "version" (0: none)
    std::vector<std::wstring> files;
    std::vector<SnapshotShortcut> shortcuts;
    bool operator==(const SnapshotInfo&) const = default;
};

// manifest.json. Parsing drops files that are not snapshot files and shortcuts whose names would
// leave their folder; false when it is not a manifest (or of a newer kSnapshotVersion).
bool ParseSnapshotManifest(const std::wstring& text, SnapshotInfo& out);
std::wstring SerializeSnapshotManifest(const SnapshotInfo& info);
// An id this store could have made (digits and dashes): nothing else names a folder in it.
bool IsSnapshotId(const std::wstring& id);
// A file or fence id safe as one path component.
bool IsPlainName(const std::wstring& name);

class SnapshotStore {
public:
    // `dataDir`: where settings.json and the layout files are; the snapshots go in its snapshots folder.
    explicit SnapshotStore(std::wstring dataDir);

    const std::wstring& Root() const { return root_; }
    std::wstring Folder(const std::wstring& id) const { return root_ + L"\\" + id; }
    // Newest first.
    std::vector<SnapshotInfo> List() const;
    std::optional<SnapshotInfo> Find(const std::wstring& id) const;
    // Takes one now. The calling thread has COM (the shortcuts' targets are read).
    std::optional<SnapshotInfo> Create(const std::wstring& name, bool automatic);
    bool Delete(const std::wstring& id);
    // A snapshot's copy of `file` (one of kSnapshotFiles); false when it has none.
    bool ReadFile(const std::wstring& id, const std::wstring& file, std::wstring& text) const;
    std::wstring ShortcutPath(const std::wstring& id, const SnapshotShortcut& s) const;
    // A snapshot unpacked into `folder` (a folder inside Root(), e.g. from an exported archive) is
    // checked and becomes the store's under a new id; anything else in it is dropped.
    std::optional<SnapshotInfo> Adopt(const std::wstring& folder);
    // Keeps the newest `keep` automatic snapshots.
    void PruneAutomatic(size_t keep = kSnapshotAutoKeep);

private:
    std::wstring NewId() const;

    std::wstring data_, root_;
};

} // namespace vitro
