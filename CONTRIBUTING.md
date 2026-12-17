# Contributing to Vitro Desktop

请将 PR 提交到 [Vitro桌面](https://github.com/shiyi-0x7f/vitro-desktop) 的 `main` 分支。中英文均可。涉及账户簿时请使用模拟数据。

Vitro Desktop is an independently maintained fork of [Atrium Desktop](https://github.com/wynter-yaxley/atrium-desktop). We welcome contributions in English or Chinese, especially:

- **Reports from other machines**: stable Windows 11 builds, multiple monitors, HDR, high refresh rates, desktop icons enabled, AMD/NVIDIA-only systems. Describe what you saw and share only relevant, redacted log excerpts.
- **Design review**: the design language is in [docs/DESIGN.md](docs/DESIGN.md).
- **Compatibility reports** for tray icons, task grouping and Show Desktop behaviour with specific applications.

## Ground rules

- Vitro Desktop must never require disabling security features, replacing system files, injecting into Explorer or DWM, or killing Explorer. Proposals that depend on these will not be merged into the core.
- Prefer public, documented Windows APIs. If an undocumented behaviour is unavoidable, isolate it behind a compatibility module and explain it in the pull request.
- Report results honestly: a test is `PASS`, `FAIL` or `SKIP`. Missing hardware is a skip, not "should work".
- Do not commit screenshots or data that show other people's windows, notifications or personal content. Use synthetic data for the AI Account Book. Keep real account files, backups, crash dumps and sign-in details out of the repository and PR discussion.

## Architecture at a glance

- **Native core (`native/core/`)**: strictly one-way layers enforced by `tools/lint.ps1` (no include cycles):
  - **Foundation headers** (`settings.h`, `bar_edge.h`, `clock.h`, `log.h`, `localization.h`, `win32_path.h`, etc.) — pure helpers and data contracts, free of WinRT/DirectX headers.
  - **`render/`** (DirectX/D2D glass, backdrop capture, `CapturePolicy`) and **`shell/`** (task model, tray, displays, system status) — independent siblings; neither includes the other.
  - **`ui/`** (popups, control center, stage manager) — builds on foundation, `render/`, and `shell/`.
  - **Composition root** (`bar.cpp`, `main.cpp`, `settings_server.cpp`) — wires the bar window, render thread, and UI together.
- **Settings app (`settings/Vitro.Settings/`)**: pure C# model/logic files (`BarSettings.cs`, `SettingsSession.cs`, `CoreClient.cs`, `CornerProfile.cs`, `LocalizationValidation.cs`, etc.) stay free of WinUI/UI namespaces (`lint.ps1` enforces this too).
- **Adding or changing a setting**: add or change its line in `schema/settings.schema.json` (its `doc` is its description in `docs/SETTINGS-PROTOCOL.md`) and run `dotnet run --project tools/SchemaGen`, which rewrites the generated code (`native/core/settings_fields.g.{h,cpp}`, `settings_tables.g.h`, `settings/Vitro.Settings/BarSettings.g.cs`) and the key table of `docs/SETTINGS-PROTOCOL.md`. Never edit those by hand: CI fails when they differ from the schema. Then add its control to the settings app. A key whose reading needs more than its type, range and enum fallback (a migration, a list, an object) is marked `"codegen": "custom"` and written by hand on both sides: `native/core/settings.{h,cpp}` and `settings/Vitro.Settings/BarSettings{,.Json}.cs`. `SettingsChecks` cross-checks the schema, the docs and both sides automatically.
- **Adding UI strings**: update every locale file in `locales/*.json` (`LocalizationChecks` and `tools/check-localization.ps1` verify completeness and format specifiers).

## Local checks

Run these from the repository root before opening a pull request:

```powershell
# Build core, Settings, tests, and EXE installer (requires Inno Setup 6)
./tools/build.ps1 -Tests -Ninja

# Native unit tests & settings / localization checks
ctest --test-dir native/build/win-x64 --output-on-failure --timeout 60
dotnet run --project tests/SettingsChecks/SettingsChecks.csproj -c Release -- --core-normalizer native/build/win-x64/tests/display_settings_tests.exe
dotnet run --project tests/LocalizationChecks -c Release
./tools/check-localization.ps1
./tools/tests/check-localization.tests.ps1

# Lint & script checks (add -Base origin/main for PR diffs)
./tools/lint.ps1 -Tidy -DotNet -BuildDir native/build/win-x64
./tools/tests/lint.tests.ps1
```

If your change touches `Update.ps1`, `Uninstall.ps1`, or packaging scripts, also run:

```powershell
./tools/tests/update.tests.ps1            # optional: -CandidateZipPath <zip>
./tools/tests/uninstall.tests.ps1
./tools/verify-package.ps1 -ZipPath <zip> # legacy updater fixture only
```

## Pull requests

1. Start from the latest `main` of [shiyi-0x7f/vitro-desktop](https://github.com/shiyi-0x7f/vitro-desktop). Check the base repository when opening a PR from a fork. GitHub may suggest the original project.
2. Target `shiyi-0x7f/vitro-desktop:main` and keep the change focused. A draft PR is a good place to discuss larger changes. An issue is optional.
3. Use the [PR template](.github/pull_request_template.md). Include relevant test commands and results. For documentation changes, check the links and examples. For desktop changes, include the Windows build and what you tried.
4. If the change affects storage or packaging, explain how an existing installation upgrades, how to roll back, and what happens to local data. For a release build, verify `dist/Vitro-<version>-win-x64-Setup.exe` on a clean Windows runner with `tools/installer/test.ps1`.

Documents under `docs/` are currently written in Chinese; English contributions and translations are welcome.

By contributing you agree that your contributions are licensed under the project's [GNU Affero General Public License v3.0](LICENSE), and you grant the maintainer (拾壹0x7f / shiyi-0x7f) a perpetual, worldwide, non-exclusive, royalty-free, irrevocable and sublicensable right to also use, distribute and license them under other terms, including commercial or closed-source licenses. You confirm that you have the right to make this grant.

提交贡献即表示你同意将贡献按本项目的 [GNU AGPL-3.0](LICENSE) 许可发布，并在保留自身著作权的前提下，向项目维护者（拾壹0x7f / shiyi-0x7f）授予一项永久、全球性、非独占、免版税、不可撤销且可再许可的权利，允许维护者在商业版本、闭源版本或独立商业授权协议中使用、分发和再许可你的贡献。你确认自己有权作出该授权。
