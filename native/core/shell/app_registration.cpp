#include "shell/app_registration.h"

#include <windows.h>

namespace vitro {

bool IsRegisteredApplication(const std::wstring& directory)
{
    wchar_t value[32768]{};
    DWORD bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Vitro Desktop", L"InstallDir", RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS &&
           _wcsicmp(value, directory.c_str()) == 0;
}

} // namespace vitro
