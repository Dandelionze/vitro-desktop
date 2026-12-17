#include "shell/desktop_verb.h"

#include "log.h"

#include <windows.h>

namespace vitro {

namespace {

std::wstring ReadString(HKEY key, const wchar_t* sub, const wchar_t* name)
{
    wchar_t buf[1024]{};
    DWORD size = sizeof(buf);
    if (RegGetValueW(key, sub, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

bool WriteString(HKEY key, const wchar_t* name, const std::wstring& value)
{
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

} // namespace

std::wstring NewFenceVerbCommand(const std::wstring& exe) { return L"\"" + exe + L"\" --new-fence"; }

bool SetNewFenceVerb(bool on, const std::wstring& label, const std::wstring& exe)
{
    const std::wstring command = NewFenceVerbCommand(exe), icon = exe + L",0";
    const std::wstring commandKey = std::wstring(kNewFenceVerbKey) + L"\\command";
    if (!on) {
        // Only a verb that runs this Vitro: another copy's stays.
        const std::wstring had = ReadString(HKEY_CURRENT_USER, commandKey.c_str(), nullptr);
        if (had.empty() || _wcsicmp(had.c_str(), command.c_str()) != 0)
            return true;
        const LSTATUS r = RegDeleteTreeW(HKEY_CURRENT_USER, kNewFenceVerbKey);
        if (r == ERROR_SUCCESS)
            Log(L"fences: the desktop's menu item removed");
        return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
    }
    if (ReadString(HKEY_CURRENT_USER, kNewFenceVerbKey, L"MUIVerb") == label && ReadString(HKEY_CURRENT_USER, kNewFenceVerbKey, L"Icon") == icon &&
        ReadString(HKEY_CURRENT_USER, commandKey.c_str(), nullptr) == command)
        return true;
    HKEY verb = nullptr, cmd = nullptr;
    bool ok = RegCreateKeyExW(HKEY_CURRENT_USER, kNewFenceVerbKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &verb, nullptr) == ERROR_SUCCESS &&
              WriteString(verb, L"MUIVerb", label) && WriteString(verb, L"Icon", icon) &&
              RegCreateKeyExW(verb, L"command", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &cmd, nullptr) == ERROR_SUCCESS && WriteString(cmd, nullptr, command);
    if (cmd)
        RegCloseKey(cmd);
    if (verb)
        RegCloseKey(verb);
    Log(ok ? L"fences: the desktop's menu item registered" : L"fences: could not register the desktop's menu item");
    return ok;
}

} // namespace vitro
