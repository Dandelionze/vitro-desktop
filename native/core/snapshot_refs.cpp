#include "snapshot_refs.h"

#include "settings.h"
#include "shell/launchpad_order.h"
#include "shell/start_layout.h"
#include "ui/fence_model.h"

#include <algorithm>
#include <filesystem>

namespace vitro {

namespace {

constexpr wchar_t kSettings[] = L"settings.json", kLaunchpad[] = L"launchpad.json", kStart[] = L"start.json", kFences[] = L"fences.json";

const std::wstring* FileOf(const SnapshotContent& c, const wchar_t* name)
{
    const auto it = c.files.find(name);
    return it == c.files.end() ? nullptr : &it->second;
}

// An app's id, not one of Launchpad's own entries (its folders, built-in groups, categories).
bool IsAppId(const std::wstring& id) { return !id.empty() && id[0] != L'#' && !id.starts_with(L"folder:") && !id.starts_with(L"cat:"); }

class Collector {
public:
    explicit Collector(std::vector<SnapshotRef>& out) : out_(out) {}
    void Add(SnapshotRefSource source, SnapshotRefKind kind, const std::wstring& key, const std::wstring& name)
    {
        if (key.empty())
            return;
        const bool seen = std::ranges::any_of(out_, [&](const SnapshotRef& r) { return r.source == source && SameLaunchpadId(r.key, key); });
        if (!seen)
            out_.push_back({source, kind, key, name.empty() ? SnapshotRefDisplayName(key) : name});
    }
    void Apps(SnapshotRefSource source, const std::vector<std::wstring>& ids)
    {
        for (const std::wstring& id : ids)
            if (IsAppId(id))
                Add(source, SnapshotRefKind::App, id, {});
    }

private:
    std::vector<SnapshotRef>& out_;
};

void CollectStartTiles(Collector& c, const std::vector<StartTile>& tiles)
{
    for (const StartTile& t : tiles) {
        if (t.Folder())
            CollectStartTiles(c, t.apps);
        else if (IsAppId(t.id))
            c.Add(SnapshotRefSource::Start, SnapshotRefKind::App, t.id, t.alias.empty() ? t.name : t.alias);
    }
}

// Removes the ids `gone` says from `ids`; true when any went.
bool EraseIds(std::vector<std::wstring>& ids, const std::function<bool(const std::wstring&)>& gone)
{
    return std::erase_if(ids, [&](const std::wstring& id) { return IsAppId(id) && gone(id); }) > 0;
}

// Launchpad's folders (the root's or a category's) without what is gone. A folder holds one app at least
// (LaunchpadLayout::Clamp): one all of whose apps are gone is listed, and either removed along with its
// place in `order` (`dropEmpty`) or kept as it is, its apps for when they come back.
bool FilterLaunchpadFolders(std::vector<LaunchpadFolder>& folders, std::vector<std::wstring>& order, const std::function<bool(const std::wstring&)>& gone,
                            bool dropEmpty, std::vector<SnapshotEmptyFolder>& emptied)
{
    bool changed = false;
    std::vector<std::wstring> removed;
    for (LaunchpadFolder& f : folders) {
        std::vector<std::wstring> left = f.apps;
        if (!EraseIds(left, gone))
            continue;
        if (left.empty() && !f.apps.empty()) {
            emptied.push_back({SnapshotRefSource::Launchpad, f.id, f.name});
            if (!dropEmpty)
                continue;
            removed.push_back(f.id);
        }
        f.apps = std::move(left);
        changed = true;
    }
    for (const std::wstring& id : removed) {
        std::erase_if(folders, [&](const LaunchpadFolder& f) { return f.id == id; });
        std::erase(order, id);
    }
    return changed;
}

bool FilterStartTiles(std::vector<StartTile>& tiles, const std::function<bool(const std::wstring&)>& gone, bool dropEmpty,
                      std::vector<SnapshotEmptyFolder>& emptied)
{
    bool changed = false;
    for (auto it = tiles.begin(); it != tiles.end();) {
        if (!it->Folder()) {
            if (IsAppId(it->id) && gone(it->id)) {
                it = tiles.erase(it);
                changed = true;
                continue;
            }
            ++it;
            continue;
        }
        // A folder holds one app at least (StartLayout::Clamp): as in Launchpad, one emptied goes or stays whole.
        std::vector<StartTile> left = it->apps;
        if (FilterStartTiles(left, gone, dropEmpty, emptied)) {
            if (!left.empty() || it->apps.empty()) {
                it->apps = std::move(left);
                changed = true;
            } else {
                emptied.push_back({SnapshotRefSource::Start, it->id, it->name});
                if (dropEmpty) {
                    it = tiles.erase(it);
                    changed = true;
                    continue;
                }
            }
        }
        ++it;
    }
    return changed;
}

} // namespace

std::wstring SnapshotRefDisplayName(const std::wstring& key)
{
    if (key.find_first_of(L"\\/") != std::wstring::npos) {
        std::wstring name = std::filesystem::path(key).stem().wstring();
        return name.empty() ? key : name;
    }
    std::wstring name = key.substr(0, key.find(L'!')); // Package.Name_publisher!App
    name = name.substr(0, name.find(L'_'));
    return name.empty() ? key : name;
}

std::vector<SnapshotRef> CollectSnapshotRefs(const SnapshotContent& content)
{
    std::vector<SnapshotRef> out;
    Collector c(out);
    if (const std::wstring* text = FileOf(content, kSettings)) {
        Settings s;
        if (Settings::FromJson(*text, Settings{}, s) && s.pins)
            for (const PinnedApp& p : *s.pins) {
                if (!p.path.empty())
                    c.Add(SnapshotRefSource::Dock, SnapshotRefKind::Path, p.path, p.name);
                else
                    c.Add(SnapshotRefSource::Dock, SnapshotRefKind::Aumid, p.aumid, p.name);
            }
    }
    if (const std::wstring* text = FileOf(content, kLaunchpad)) {
        LaunchpadLayout l;
        if (ParseLaunchpadLayoutJson(*text, l)) {
            c.Apps(SnapshotRefSource::Launchpad, l.order);
            for (const LaunchpadFolder& f : l.folders)
                c.Apps(SnapshotRefSource::Launchpad, f.apps);
            for (const LaunchpadCategory& cat : l.categories) {
                c.Apps(SnapshotRefSource::Launchpad, cat.order);
                c.Apps(SnapshotRefSource::Launchpad, cat.pinned);
                for (const LaunchpadFolder& f : cat.folders)
                    c.Apps(SnapshotRefSource::Launchpad, f.apps);
            }
            for (const LaunchpadCustomApp& a : l.customApps)
                c.Add(SnapshotRefSource::Launchpad, SnapshotRefKind::Path, a.path, a.name);
        }
    }
    if (const std::wstring* text = FileOf(content, kStart)) {
        StartLayout l;
        if (ParseStartLayoutJson(*text, l))
            CollectStartTiles(c, l.tiles);
    }
    if (const std::wstring* text = FileOf(content, kFences)) {
        std::vector<Fence> fences;
        if (ParseFencesJson(*text, fences))
            for (const Fence& f : fences)
                if (!f.managed)
                    c.Add(SnapshotRefSource::Fence, SnapshotRefKind::Path, f.folder, f.title);
    }
    for (const SnapshotShortcut& s : content.shortcuts)
        if (!s.target.empty())
            c.Add(SnapshotRefSource::Fence, SnapshotRefKind::Path, s.target, std::filesystem::path(s.name).stem().wstring());
    return out;
}

SnapshotFiltered FilterSnapshot(const SnapshotContent& content, const std::function<bool(const SnapshotRef&)>& drop, bool dropEmptyFolders)
{
    SnapshotFiltered result{content, {}};
    const std::vector<SnapshotRef> refs = CollectSnapshotRefs(content);
    const auto gone = [&](SnapshotRefSource source) {
        return [&refs, &drop, source](const std::wstring& key) {
            return std::ranges::any_of(refs, [&](const SnapshotRef& r) { return r.source == source && SameLaunchpadId(r.key, key) && drop(r); });
        };
    };
    if (const std::wstring* text = FileOf(content, kSettings)) {
        Settings s;
        if (Settings::FromJson(*text, Settings{}, s) && s.pins) {
            const auto dockGone = gone(SnapshotRefSource::Dock);
            if (std::erase_if(*s.pins, [&](const PinnedApp& p) { return dockGone(p.path.empty() ? p.aumid : p.path); }) > 0)
                result.content.files[kSettings] = s.ToJson();
        }
    }
    if (const std::wstring* text = FileOf(content, kLaunchpad)) {
        LaunchpadLayout l;
        if (ParseLaunchpadLayoutJson(*text, l)) {
            const auto appGone = gone(SnapshotRefSource::Launchpad);
            bool changed = EraseIds(l.order, appGone);
            changed |= FilterLaunchpadFolders(l.folders, l.order, appGone, dropEmptyFolders, result.emptied);
            for (LaunchpadCategory& cat : l.categories) {
                changed |= EraseIds(cat.order, appGone);
                changed |= EraseIds(cat.pinned, appGone);
                changed |= FilterLaunchpadFolders(cat.folders, cat.order, appGone, dropEmptyFolders, result.emptied);
            }
            changed |= std::erase_if(l.customApps, [&](const LaunchpadCustomApp& a) { return appGone(a.path); }) > 0;
            if (changed)
                result.content.files[kLaunchpad] = SerializeLaunchpadLayoutJson(l);
        }
    }
    if (const std::wstring* text = FileOf(content, kStart)) {
        StartLayout l;
        if (ParseStartLayoutJson(*text, l) && FilterStartTiles(l.tiles, gone(SnapshotRefSource::Start), dropEmptyFolders, result.emptied))
            result.content.files[kStart] = SerializeStartLayoutJson(l);
    }
    const auto fenceGone = gone(SnapshotRefSource::Fence);
    if (const std::wstring* text = FileOf(content, kFences)) {
        std::vector<Fence> fences;
        if (ParseFencesJson(*text, fences) && std::erase_if(fences, [&](const Fence& f) { return !f.managed && fenceGone(f.folder); }) > 0)
            result.content.files[kFences] = SerializeFencesJson(fences);
    }
    std::erase_if(result.content.shortcuts, [&](const SnapshotShortcut& s) { return !s.target.empty() && fenceGone(s.target); });
    return result;
}

} // namespace vitro
