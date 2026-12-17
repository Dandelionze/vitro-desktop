# Locales

English is the source language. Code and XAML use English keys; a locale file
maps those keys to another language. An untranslated key falls back to English.

```text
locales/
  manifest.json     language picker entries
  zh-Hans.json      Simplified Chinese
  legacy.json       old Chinese OS/data names -> English (compatibility only)
```

## Add a language

1. Copy `zh-Hans.json` to `<tag>.json` (a BCP 47 tag such as `ja` or `fr`).
2. Translate the values; keep every key, and in messages every argument (`{0}`, `{1, number}`, ...).
3. Add the tag and its native name to `manifest.json`.
4. Run `pwsh ./tools/check-localization.ps1`, then rebuild.

No C++ or C# change is needed: the native core loads `<exe>/locales/<tag>.json`
and the settings app reads the same directory.

Restart Vitro after editing resources. The core keeps one immutable snapshot
per loaded language so text remains valid while settings change or workers use it.
Files use UTF-8 (a BOM is accepted). Missing, empty or malformed translations
fall back to the English key. Language tags cannot contain directory separators.

## Contexts

Use the same English word in different places with a context suffix:

```json
{
  "Open": "打开",
  "Open#menu": "打开菜单"
}
```

Code: `Tr(L"Open", L"menu")` / `Loc.T("Open", "menu")`. A missing context entry
falls back to the plain key.

## Messages: arguments and plurals

Text with values in it is an ICU MessageFormat message, formatted by
`TrMessage(L"...", args...)` in the core (Windows' own ICU, `icu.dll`) and by
`Loc.F("...", args...)` in the settings app (the MessageFormat package). Both
accept the same syntax:

```json
{
  "Could not write {0}: {1} (error {2})": "无法写入 {0}：{1}（错误 {2}）",
  "Volume: {0, number}%": "音量：{0, number}%",
  "{0, plural, one {# app} other {# apps}}": "{0, number} 个应用"
}
```

- `{n}` and `{n, select, ...}` take text; `{n, number}`, `{n, plural, ...}` and
  `{n, selectordinal, ...}` take a number. Nothing else (no styles such as
  `{n, number, integer}`, no dates, no named arguments): the core passes the
  values to ICU as C varargs, whose type the message decides.
- A translation may reorder arguments or leave one out, but may not read an
  argument the English message does not, nor read it as the other kind. A
  translation that does falls back to English; so does one that fails to parse.
- English needs `one` and `other` for a count; a language without plural forms
  (Chinese) writes `{n, number}` instead, which reads the same number.
- `{n, number}` groups digits the language's way (`1,234`): pass a code, a
  build or a version number as text. In the settings app, `#` inside a plural is
  written without grouping (`1234`), unlike the core.
- An apostrophe quotes a brace (`'{0}'` is the text `{0}`); `''` is one
  apostrophe; any other apostrophe (`Don't`) is itself.

The resource checker reads every `TrMessage` / `Loc.F` key in the sources,
rejects an English message outside the syntax above and a translation whose
arguments do not match.

## Legacy names

`legacy.json` is not a UI translation table. It maps Chinese names supplied by
Windows (jump-list sections, known app names, cities, lunar festivals) to their
English source keys, so old settings and OS data keep working.
