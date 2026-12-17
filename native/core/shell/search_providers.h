// Local Spotlight file providers and the response formats shared by the worker and its tests.
#pragma once

#include "shell/file_search.h"

#include <functional>
#include <span>
#include <string_view>

namespace vitro::filesearch {
inline constexpr size_t kLimit = 200;
using Cancelled = std::function<bool()>;
using Provider = Reply (*)(const std::wstring&, const Cancelled&);

Reply QueryArke(const std::wstring& text, const Cancelled& cancelled);
Reply QueryEverything(const std::wstring& text, const Cancelled& cancelled);
Reply QueryEverythingWindow(HWND server, const std::wstring& text, const Cancelled& cancelled);
Reply QueryWindows(const std::wstring& text, const Cancelled& cancelled);

struct Providers {
    Provider arke = QueryArke;
    Provider everything = QueryEverything;
    Provider windows = QueryWindows;
};
Reply Search(std::wstring_view engine, const std::wstring& text, const Cancelled& cancelled, Providers providers = {});
Reply ParseArke(std::string_view json);
Reply ParseEverything(std::span<const std::byte> data);
std::wstring WindowsQuery(std::wstring_view text);
bool LocalPath(std::wstring_view path);
} // namespace vitro::filesearch
