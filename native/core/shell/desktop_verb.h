// "New Fence" in the desktop's own context menu: a verb of the desktop's background, registered for
// this user (HKCU\Software\Classes\DesktopBackground\Shell\VitroNewFence), the documented way to
// add to that menu; nothing runs inside Explorer. Explorer starts `Vitro.exe --new-fence`, which
// tells the running Vitro (WM_VITRO_NEW_FENCE). Windows 11 lists it under "Show more options".
#pragma once

#include <string>

namespace vitro {

inline constexpr const wchar_t* kNewFenceVerbKey = L"Software\\Classes\\DesktopBackground\\Shell\\VitroNewFence";

// The verb's command line for `exe`.
std::wstring NewFenceVerbCommand(const std::wstring& exe);

// Registers the verb (its label in the menu, the icon and command of `exe`) or removes it. Writes
// only when something differs; false when the registry refused.
bool SetNewFenceVerb(bool on, const std::wstring& label, const std::wstring& exe);

} // namespace vitro
