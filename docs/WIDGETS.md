# Desktop widgets: how kinds are described

Every widget kind is one row in `native/core/ui/widget_registry.cpp`:

```cpp
{.kind = WidgetKind::Disks,
 .feeds = Drives,            // what refreshes it, which data sources run for it
 .paint = PaintDisksFace,    // its face
 .open = OpenThisPc,         // what a click asks for
 .hit = DisksHit,            // its own controls (a row, an eject button)
 .menu = DisksMenu,          // its own right-click entries
 .options = kDisksOptions},  // its own settings, per widget
```

The host (`DesktopWidgets`), storage and input ask this table instead of switching on the kind.
Fields left out take their defaults (no feeds, nothing saved, no click, no menu).

A kind's enumerator, name and shapes are not written in its row: they come from the `widgetKinds`
section of `schema/settings.schema.json`, which `tools/SchemaGen` writes into
`native/core/ui/widget_kinds.g.h` (`WidgetKind`, `kWidgetKindNames`, `kWidgetKindShapes`, put into
the rows' `name` and `shapes` at compile time) and `settings/Vitro.Settings/WidgetKinds.g.cs`
(the settings app's `WidgetKinds.Supports`). Both sides read the same list.

| Field | Drives |
|---|---|
| `name` (schema) | `widgets.json` and the settings app's `add-widget` request (never rename one) |
| `shapes` (schema) | `WidgetSupports(kind, span)`: which spans (columns × rows of the grid) it comes in, by shape (compact 1×1, row N×1, column 1×N, block from 2×2; `dev_docs/02-widget-grid.md`): adding, resizing, the size menu; the settings app's gallery and widget map |
| `feeds` (`WidgetFeed`) | when it repaints (`Minute`), which data sources run while it shows (`Weather`, `Bluetooth`, `Network`, `System`, `Drives`, `RecycleBin`), which events repaint it (`InvalidateFeed`) |
| `flags` (`WidgetFlag`) | `Editable` (takes typing), `AcceptsFiles` (a drop target) |
| `saves` (`WidgetSaves`) | the parts of `WidgetContent` written to `widgets.json`: `Text`, `Items` (chosen world-clock cities are kept for any kind) |
| `paint` | `void PaintXxxFace(const WidgetFaceArgs&)` |
| `open` | `WidgetCommand (*)(const WidgetContent&, const WidgetWorld&)`: a click on no control of it |
| `hit` | `WidgetCommand (*)(std::wstring_view id, const WidgetContent&, const WidgetWorld&)`: a click on one of its face's controls, by the id its paint gave the `WidgetHit` (the disks' `drive:E` / `eject:E`, the bin's `empty`) |
| `openLabel` | English text of the menu's first entry, which does what a click does ("Open Clock", "Bluetooth settings"); none: no entry |
| `menu` | `void (*)(const WidgetMenuArgs&, std::vector<WidgetMenuItem>&)`: its own commands; an item with `children` opens them as a submenu |
| `options` | `std::span<const WidgetOption>`: its own settings, kept per widget (below) |

## AI Account Book

Left-click opens the widget’s account menu: a switch waiting for confirmation, the account book window, each service’s accounts to switch to, and a refresh. The cards read `AccountService::View()` (`native/core/accounts/`), the core’s resident account service that keeps the Claude CLI’s and Codex’s accounts, checks their quota and switches the CLI when its account runs out. The window (`Vitro.Settings --account-book`) talks to that service over its own pipe. See [AI Account Book](../dev_docs/06-account-switching.md).

## Commands

A kind never calls the host: a click and its menu entries return a `WidgetCommand`, and
`DesktopWidgets::Execute` carries it out. `WidgetIntent` lists what the host can do (launch a
target, open the calendar, the media app or the weather, pick a photo folder or a city, clear
completed reminders, eject a drive, empty the Recycle Bin, set one of its own options). Most kinds only need
`LaunchCommand(L"ms-settings:…")`; a new host capability is a new intent and its case in `Execute`.

## Storage: the disks and the Recycle Bin

`shell/storage_status.h`'s `StorageStatus` reads the drives (fixed and removable; network, optical
and empty ones left out) and the Recycle Bin's size on one worker thread, every five seconds while a
widget reading `Drives` or `RecycleBin` shows. The same worker runs what those widgets ask of the
shell, then reads again: a drive's own "Eject" verb, `SHEmptyRecycleBin` (Windows' confirmation
unless the widget's `confirm` is off), and files dropped on the bin sent to it with `IFileOperation`
(undoable). A drop on the bin reports no effect back to the source, so Explorer never deletes the
files itself.

## The right-click menu

`WidgetMenu` gives a kind's entries; `DesktopWidgets::Menu` puts the host's around them:

```text
[a note being typed: Cut, Copy, Paste, Select all]
Open Clock                  ← openLabel
──
Choose city…                ← menu
Show seconds hand       ✓   ← options: a switch is a check mark
Temperature unit        ▸   ←          a choice is a submenu of its values
──
Size                    ▸   ← the spans of each shape class (WidgetMenuSpans), the saved one checked
Remove widget
──
Add Widgets…
```

Submenus are `GlassMenu`'s: a `MenuEntry` with `children` opens them beside it when the pointer
rests on it, or on → / Enter; ← and Esc go back.

## Its own settings

A `WidgetOption` is a setting of one widget, not of its whole kind: `{key, label, fallback}` is a
switch (`"1"` / `"0"`), `{key, label, fallback, choices}` one of a few values. The menu shows them,
`SetOption` commands set them (`SetWidgetOption`), `widgets.json` keeps them in the entry's
`options` object (only those not at their fallback), and the face reads them with
`WidgetOptionValue` / `WidgetOptionOn`; a value not declared reads as the fallback. Now: the digital
clock's 24-hour time, the weather's unit, the disks' removable drives, the Recycle Bin's confirmation before emptying.

## widgets.json

The core writes the layout to `%LOCALAPPDATA%\Vitro\widgets.json`; the settings app reads where each
widget is, for its widget map. Both read the fields below by the names `tools/SchemaGen` writes from the
schema's `widgetsFile` (`native/core/ui/widgets_file.g.h`, `settings/Vitro.Settings/WidgetsFile.g.cs`). The
rest of an entry (`text`, `items`, `folder`, `pins`, `hidden`, `order`, `hideNames`, `options`) is the
core's alone, written by the kind's `saves` and `options` (`widget_storage.cpp`).

<!-- widgets.json's fields: generated by tools/SchemaGen from schema/settings.schema.json, do not edit -->
| Field | Where | Type | Meaning |
|---|---|---|---|
| `widgets` | file | object[] | one entry per widget, in the order they were added |
| `seededDisplays` | file | string[] | the displays (device-interface IDs) the default widgets were put on once: emptied by the user, they are not filled again |
| `kind` | widget | string | the kind, by its `name` in the schema's `widgetKinds`; an entry of a kind not known is skipped |
| `cols` | widget | number | columns it spans, 1 to the grid's cap; a span its kind lacks reads as one it has |
| `rows` | widget | number | rows it spans, 1 to the grid's cap |
| `col` | widget | number | the column of its top left cell, from 0. Where the display has no room for it there, it shows elsewhere or smaller; what is saved stays |
| `row` | widget | number | the row of its top left cell, from 0 |
| `display` | widget | string | the device-interface ID of its display; empty or missing: the desktop display |
| `cities` | widget | string[] | a world clock's chosen cities (kept for any kind) |
| `size` | widget | string | an older file's size name, read only: without `cols` and `rows` it reads as the span below; missing, as `small` |

Old size names: `small` 1×1, `medium` 2×1, `large` 2×2.
<!-- end of the generated fields -->

## Adding a kind

1. Append it to `widgetKinds` in `schema/settings.schema.json` (last: its number is saved and sent by the settings app), with its name and shapes, and run `dotnet run --project tools/SchemaGen`.
2. Write its face, `PaintXxxFace(const WidgetFaceArgs&)`, in its own `widget_xxx_face.cpp` (add the file to `native/core/CMakeLists.txt`), declared in `widget_faces_internal.h`.
3. Add its row to `kKinds` in `widget_registry.cpp`, with its `open` / `openLabel` / `hit` / `menu` / `options` next to the others. A missing or misordered row, or an option whose fallback is not one of its values, fails to compile. New menu text goes into `locales/zh-Hans.json` (`tools/check-localization.ps1`).
4. A new data source: a new `WidgetFeed` bit, started in `DesktopWidgets::Tick` / `UpdateSources` with `Shows(feed)`, its event repainting with `InvalidateFeed(feed)`.
5. The settings app's gallery (`WidgetChoices` in `MainWindow.Widgets.cs`; `SettingsChecks` fails while a kind is missing from it or it offers a span the kind lacks) and preview (`settings/Vitro.Settings/WidgetFaces*.cs`).
6. Tests: `native/tests/widget_registry.cpp`.

Still shared rather than per kind: the text editing of notes and reminders (`widget_input.cpp`,
for `Editable` kinds), dropping files on `AcceptsFiles` kinds, and the per-widget state in
`DesktopWidgets::Widget` / `WidgetContent`, which holds every kind's fields.
