// App-level presentation of Stage Manager's window sets. No group metadata is persisted.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace vitro {

struct StageApp {
    std::wstring key, name;
    bool operator==(const StageApp&) const = default;
};

struct StageGroup {
    bool current = false;
    std::vector<StageApp> apps;
    uint32_t color = 0;
    bool Contains(std::wstring_view key) const
    {
        return std::ranges::any_of(apps, [&](const StageApp& app) { return app.key == key; });
    }
    bool operator==(const StageGroup&) const = default;
};

inline std::wstring StageAppKey(const std::wstring& windowKey) { return windowKey.substr(0, windowKey.rfind(L'|')); }

inline std::vector<std::wstring> DistinctStageApps(const std::vector<std::wstring>& windows)
{
    std::vector<std::wstring> apps;
    for (const auto& window : windows) {
        auto key = StageAppKey(window);
        if (!key.empty() && std::ranges::find(apps, key) == apps.end())
            apps.push_back(std::move(key));
    }
    return apps;
}

// Resolve only live windows. Assign colours in membership order, independent of which set is in front.
inline std::vector<StageGroup> BuildStageGroups(const std::vector<std::wstring>& current, const std::vector<std::vector<std::wstring>>& parked,
                                                const std::map<std::wstring, std::wstring>& names)
{
    std::vector<StageGroup> groups;
    std::map<std::vector<std::wstring>, std::vector<size_t>> identities;
    auto append = [&](const auto& windows, bool active) {
        StageGroup group;
        group.current = active;
        std::vector<std::wstring> keys;
        for (const auto& window : windows) {
            const auto found = names.find(window);
            if (found == names.end() || found->second.empty())
                continue;
            auto key = StageAppKey(window);
            if (key.empty() || group.Contains(key))
                continue;
            keys.push_back(key);
            group.apps.push_back({std::move(key), found->second});
        }
        if (keys.empty() || (!active && keys.size() == 1))
            return;
        if (keys.size() > 1) {
            std::ranges::sort(keys);
            identities[keys].push_back(groups.size());
        }
        groups.push_back(std::move(group));
    };
    append(current, true);
    for (const auto& windows : parked)
        append(windows, false);

    constexpr std::array<uint32_t, 10> palette{0x3694FF, 0xF49428, 0x19B998, 0xD068E4, 0xFF5F77, 0x89C440, 0x7567F5, 0x09BCD5, 0xDAAC20, 0xD77E60};
    std::set<uint32_t> used;
    for (const auto& [keys, indices] : identities) {
        uint32_t hash = 2166136261u;
        for (const auto& key : keys) {
            for (wchar_t ch : key)
                hash = (hash ^ uint32_t(ch)) * 16777619u;
            hash *= 16777619u;
        }
        size_t slot = hash % palette.size();
        while (used.size() < palette.size() && used.contains(palette[slot]))
            slot = (slot + 1) % palette.size();
        used.insert(palette[slot]);
        for (size_t i : indices)
            groups[i].color = palette[slot];
    }
    return groups;
}

inline uint32_t StageDotColor(const std::vector<StageGroup>& groups, std::wstring_view key)
{
    for (const auto& group : groups)
        if (group.color && group.Contains(key))
            return group.color;
    return 0;
}

inline const StageGroup* StageJoinTarget(const std::vector<StageGroup>& groups, std::wstring_view app)
{
    if (app.empty() || groups.empty() || !groups.front().current || groups.front().apps.empty() || groups.front().Contains(app))
        return nullptr;
    return &groups.front();
}

} // namespace vitro
