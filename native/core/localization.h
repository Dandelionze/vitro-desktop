// The interface's language (SETTINGS-PROTOCOL: `language`). English is the
// source language: every user-visible literal is written in English, and a
// locale file supplies another language. An untranslated key falls back to
// English, so a missing translation never blanks a label.
//
// Locale files live in `<exe>/locales`:
//   manifest.json          the languages the picker offers (the settings app)
//   <tag>.json             {"strings": {"Open": "打开", ...}}; a message (TrMessage)
//                          is in ICU MessageFormat syntax
//   legacy.json            old Chinese data names -> English (OS jump lists,
//                          cities and known app names); kept for compatibility.
#pragma once

#include <string>
#include <type_traits>

namespace vitro {

// "auto" follows Windows' UI language (Chinese -> zh-Hans, anything else ->
// en); any other value names a locale file. Unknown values fall back to en.
// Locale snapshots are loaded on first use and reused until process exit.
// Returns true when the active language changed.
bool SetLanguage(const std::wstring& setting);
bool LanguageIsEnglish();
std::wstring LanguageTag();

// The text for an English key in the active language. `context` disambiguates
// the same English word in different places ("Open" file vs menu); a context
// lookup that has no entry falls back to the plain key.
// Returned resource pointers remain valid across settings/language changes.
const wchar_t* Tr(const wchar_t* key, const wchar_t* context = nullptr);

namespace localization_detail {

template<class T> constexpr bool kIsText = std::is_same_v<T, std::wstring> || std::is_convertible_v<const T&, const wchar_t*>; // NUL-terminated

template<class T> constexpr bool kIsNumber = std::is_arithmetic_v<T> && !std::is_same_v<T, bool>;

template<class T> auto MessageValue(const T& value)
{
    if constexpr (std::is_same_v<T, std::wstring>)
        return value.c_str();
    else if constexpr (kIsText<T>)
        return static_cast<const wchar_t*>(value);
    else
        return static_cast<double>(value);
}

// `numbers[i]` tells whether argument i is a number; the arguments follow as C varargs
// (const wchar_t* or double), for ICU's umsg_vformat.
std::wstring FormatTr(const wchar_t* key, const bool* numbers, size_t count, ...);

} // namespace localization_detail

// Formats a message in ICU MessageFormat syntax, through Windows' own ICU (icu.dll):
//   TrMessage(L"Could not write {0}: {1} (error {2})", path, reason, std::to_wstring(code))
//   TrMessage(L"{0, plural, one {# app} other {# apps}}", count)
// Text (std::wstring, const wchar_t*) fills {n} and {n, select, ...}; a number (any integer or
// floating type) fills {n, number}, {n, plural, ...} and {n, selectordinal, ...}. Numbers are
// written the language's way ("1,234"): pass a code, a build or a version as text. A translation
// that reads an argument the English message does not pass, or reads it as the other kind,
// is not used; nor is an English message that does not fit its arguments (the key comes back).
template<class... Args> std::wstring TrMessage(const wchar_t* key, const Args&... args)
{
    static_assert(sizeof...(Args) <= 8, "a message takes at most 8 arguments");
    static_assert(((localization_detail::kIsText<Args> || localization_detail::kIsNumber<Args>) && ...), "a message argument is text or a number");
    constexpr bool kNumbers[] = {localization_detail::kIsNumber<Args>..., false};
    return localization_detail::FormatTr(key, kNumbers, sizeof...(Args), localization_detail::MessageValue(args)...);
}

} // namespace vitro
