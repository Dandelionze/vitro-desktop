// A managed fence's items back on the Desktop while Vitro is not there to show them (docs/FENCES.md).
// A fence with a folder of its own (`managed`) holds what was dragged into it in that folder, off the
// Desktop: when the fences go (Vitro quits, the session ends, fences are turned off) its items are
// moved back to the Desktop and listed in %LOCALAPPDATA%\Vitro\fence-return.json; when they come
// back, what the list names is moved into its fence again, under its own name. The user's changes in
// between win: an item deleted or renamed on the Desktop, or a fence folder gone, is left as it is.
// On another volume than the Desktop a folder or a large file is not copied: it stays in the fence
// and a shortcut to it stands on the Desktop instead. Should Vitro end without returning them (a
// crash), the guard (guard_process) does it, as the `fences-holding` mark in the data folder says.
// Mapped fences show a folder of the user's and are left alone.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vitro {

// Larger files on another volume than the Desktop stay in the fence (a shortcut to them goes out).
constexpr uint64_t kFenceReturnCopyMaxBytes = 32ull * 1024 * 1024;

// One item sent from a fence to the Desktop.
struct FenceReturnItem {
    std::wstring folder;   // the fence's folder
    std::wstring name;     // the item's name in it
    std::wstring desktop;  // its path on the Desktop: the item, or the shortcut to it
    bool shortcut = false; // only a shortcut went out; the item stayed in the fence
    bool operator==(const FenceReturnItem&) const = default;
};

enum class FenceReturnMode { Move, Shortcut };

// ---- pure ---------------------------------------------------------------------------------------

// How an item goes out: moved when that is a rename (one volume) or a small file's copy; else a shortcut.
FenceReturnMode FenceReturnModeFor(bool folder, uint64_t bytes, bool sameVolume);

// `name`, or "stem (2).ext", "stem (3).ext" ... : the first that `taken` says is free. A folder's
// name has no extension to keep apart.
std::wstring FreeDesktopName(const std::wstring& name, bool folder, const std::function<bool(const std::wstring&)>& taken);

// fence-return.json. False (and `out` empty) when it is not one; entries missing a part are dropped.
bool ParseFenceReturnJson(const std::wstring& text, std::vector<FenceReturnItem>& out);
std::wstring SerializeFenceReturnJson(const std::vector<FenceReturnItem>& items);

// ---- the file system ----------------------------------------------------------------------------

struct FenceReturnPaths {
    std::wstring desktop;       // the user's Desktop
    std::wstring publicDesktop; // its names are avoided too (the Desktop shows both); may be empty
    std::wstring list;          // fence-return.json
    std::wstring mark;          // fences-holding
};

// The Desktop's and the data folder's.
FenceReturnPaths DefaultFenceReturnPaths();

// Moves the items of `folders` (the managed fences') to the Desktop, adds them to the list and
// clears the mark. The calling thread has COM (shortcuts). Returns how many went out.
size_t ReturnFenceItems(const std::vector<std::wstring>& folders, const FenceReturnPaths& paths = DefaultFenceReturnPaths());

// Moves what the list names back into its fences, removes the shortcuts it made, and sets the
// mark. The calling thread has COM. Returns how many came back.
size_t StowFenceItems(const FenceReturnPaths& paths = DefaultFenceReturnPaths());

// Whether fences are holding items (the mark is set): Vitro shows them, or ended without returning them.
bool FencesHolding(const FenceReturnPaths& paths = DefaultFenceReturnPaths());

} // namespace vitro
