// Launch CLI commands, single-instance mutex acquisition, settings launch, and logon task sync.
#pragma once

#include "launch_args.h"

#include "product.g.h"

#include <windows.h>

#include <optional>
#include <string>
#include <thread>

namespace vitro {

struct Settings;

inline constexpr wchar_t kHostClass[] = L"VitroCoreHost";
inline constexpr auto& kInstanceMutex = product::kCoreLocal;

std::wstring ExeDir();
void OpenSettings(const wchar_t* page = nullptr);
void OpenSettingsQuiet(const wchar_t* page = nullptr);
std::thread StartLogonUpdate(const Settings& settings);
std::optional<int> HandleLaunchCommand(const CoreLaunchOptions& launch, HINSTANCE instance = nullptr);
HANDLE AcquireInstanceMutex(int& exitCode, bool replace);

} // namespace vitro
