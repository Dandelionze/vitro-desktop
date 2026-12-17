// User-adjustable appearance and layout. One flat JSON object, shared with
// Vitro.Settings (settings/Vitro.Settings/BarSettings.cs) and the pipe
// protocol (docs/SETTINGS-PROTOCOL.md). Lengths are in DIP.
//
// schema/settings.schema.json describes every key. Most are generated into
// SettingsFields (settings_fields.g.h); the ones marked "codegen": "custom" are
// declared and read here, by hand.
#pragma once

#include "control_rows.h"
#include "pinned_app.h"
#include "settings_fields.g.h"
#include "settings_tables.g.h"
#include "stage_excluded.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vitro {

// The menu bar's entries (kMenuBarItems, kMenuBarDefaultItems, kMenuBarFixedItems), the material
// surfaces (MaterialSurface, kMaterialKeys) and the lists' limits are generated: settings_tables.g.h.

// One glass material: what a preset sets. Settings keeps the global one in its own fields.
struct Material {
    std::wstring preset = L"liquid"; // liquid | frosted | custom (informational)
    double transparency = 0.95;      // 0 = fully tinted, 1 = clear glass
    double blur = 0.50;              // 0 = sharp backdrop, 1 = fully frosted
    double refraction = 30;          // max sample displacement at the rim
    double edge = 24;                // width of the refracting rim
    double dispersion = 0.30;        // relative channel spread of the refraction
    double highlight = 0.80;
    double shadow = 0.30;
    uint32_t tint = 0xFFFFFF; // 0xRRGGBB
    bool operator==(const Material&) const = default;
};

// The generated keys are SettingsFields'; these are the keys the schema marks "codegen": "custom".
struct Settings : SettingsFields {
    static constexpr int kVersion = 2; // 2: Windows notifications on by default (v1 files are migrated)

    // Their own materials, by MaterialSurface; none: the global one (SettingsFields' preset .. tint;
    // Global's is always none).
    std::array<std::optional<Material>, kMaterialSurfaces> materials;

    bool LaunchpadOnTaskbar() const { return launchpad && showLaunchpad; }
    bool LaunchpadReplacesStart() const { return !showStart && LaunchpadOnTaskbar(); }
    bool SpotlightOnTaskbar() const { return spotlight && showSpotlight; }

    // With autoHide never or fullscreen: also hide whenever any window overlaps the bar. Older files
    // said this with autoHide "dodge".
    bool barDodge = false;
    std::vector<std::wstring> menuBarItems{std::begin(kMenuBarDefaultItems), std::end(kMenuBarDefaultItems)}; // shown on its right (kMenuBarItems)
    std::vector<std::wstring> controlRows{L"wide:stage"}; // the control centre's optional modules in rows (control_rows.h)
    // Windows notifications as Vitro cards (UserNotificationListener); version 1 files saved it off.
    bool notifyListener = true;

    // The material `surface` is drawn with: its own, else the global one.
    Material MaterialFor(MaterialSurface surface) const;

    // Clamps every value into its valid range (input from disk or the pipe).
    void Clamp();

    std::wstring ToJson() const;
    // Missing keys keep the values of `base`; malformed JSON returns false.
    static bool FromJson(const std::wstring& text, const Settings& base, Settings& out);
};

enum class SettingsFileState { Missing, Valid, Corrupt, FutureVersion };

// %LOCALAPPDATA%\Vitro (or --data-dir in development builds)
bool ParseDataDirArgument(const std::vector<std::wstring>& args, std::wstring& outDir, bool& specified);
std::wstring DataDirectory();
std::wstring DataDirectoryArgs();
void WriteDebugMessage(const wchar_t* message);
// %LOCALAPPDATA%\Vitro\settings.json
std::wstring SettingsPath();
// UTF-8 text files (a BOM is skipped); the write replaces the file at once.
std::wstring ReadTextFile(const std::wstring& path);
[[nodiscard]] bool WriteTextFile(const std::wstring& path, const std::wstring& text);
// Copies a corrupt file to `<stem>.corrupt.<YYYYMMDD-HHMMSS>[.<n>].json` (keeping at most `maxBackups`).
[[nodiscard]] bool BackupCorruptSettings(const std::wstring& path, int maxBackups = 3);
Settings LoadSettingsFrom(const std::wstring& path, SettingsFileState* stateOut = nullptr, bool* backupOkOut = nullptr);
Settings LoadSettings();
// True means the file was saved. A failed save says why in `error` (the path,
// the system's reason). `startupChangedOut`, when non-null, reports whether
// `startOnLogin` or `startupMode` differs from the prior valid file on disk.
[[nodiscard]] bool SaveSettingsTo(const std::wstring& path, const Settings& s, std::wstring* error = nullptr,
                                  const std::function<bool(const std::wstring&)>& backupCorrupt = {}, bool* startupChangedOut = nullptr);
[[nodiscard]] bool SaveSettings(const Settings& s, std::wstring* error = nullptr, bool* startupChangedOut = nullptr);
// The process runs below medium integrity (an executable with a Low label):
// the profile and HKCU are closed to it, and its keys cannot reach other windows.
bool LowIntegrity();
bool IsDevelopmentBuild();

} // namespace vitro
