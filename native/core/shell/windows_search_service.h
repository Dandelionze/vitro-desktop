// Read-only Windows Search status and the separate, user-confirmed service start action.
#pragma once

namespace vitro::filesearch {
enum class WindowsSearchState { Unavailable, Stopped, Running };
WindowsSearchState WindowsSearchStatus();
int ConfirmEnableWindowsSearch();
} // namespace vitro::filesearch
