# SNAPSHOTS · 快照

快照是用户布局的还原点：把设置、小组件、桌面格子、启动台和开始菜单当时的样子存下来，以后一键还原。入口在设置中心「系统」页的「快照」一节。

## 存什么

快照目录：`%LOCALAPPDATA%\Vitro\snapshots\<id>\`（开发版随 `--data-dir`），`<id>` 为拍摄时的本地时间 `yyyyMMdd-HHmmss`，同一秒重复时追加 `-2`、`-3`……

| 内容 | 说明 |
| --- | --- |
| `settings.json`、`widgets.json`、`fences.json`、`launchpad.json`、`start.json` | 拍摄时存在的才复制；还原时快照里没有的文件会被删除，回到默认 |
| `fences\<格子 id>\<名称>.lnk / .url` | managed 格子文件夹里的快捷方式（记下 `.lnk` 当时指向的路径）。格子里的其他文件是用户的文件，不复制；映射的格子只记文件夹路径 |
| `manifest.json` | 名称、是否自动、拍摄时间、`settings.json` 的版本、文件与快捷方式清单。**最后写入**：没有它的目录视为未完成，列表忽略 |

不存：`stage.json`（窗口句柄，只对本次运行有效）、`weather.json`、`system.json`（任务栏等系统状态，由退出流程自己还原）、缓存与日志。

## 拍快照

- 手动：「拍快照」，名称可空（最多 120 字符）。手动快照一直保留，直到用户删除。
- 自动：每次还原前先把当前状态拍成自动快照（列表里显示为「还原前」），只保留最新 10 张（`kSnapshotAutoKeep`），更早的自动删除。

## 还原

还原时 Vitro **不退出**（退出会让 managed 格子里的东西暂时回到桌面，见 FENCES.md）。流程：

1. **检查**（`snapshot-check`）：收集快照引用的外部对象，逐一判断是否还在：
   - 固定的应用（`settings.json` 的 `pins`）：有路径的看文件；`.lnk` 还要看它指向的目标；只有 AUMID 的查应用目录。
   - 启动台与开始菜单：应用目录 id（AUMID、已知文件夹路径、快捷方式路径），在应用目录里查；绝对路径的看文件。
   - 桌面格子：映射格子的文件夹、managed 格子里快捷方式的目标。
   - 结果分三档：**存在**、**缺失**、**无法确认**（网络路径、未连接或没插介质的磁盘；应用目录还没读完时的应用）。无法确认的一律按原样还原。
2. **确认**：没有缺失项时只需确认；有缺失项时按来源列出名称（悬停可看完整路径），让用户选择「不还原这些项」（默认）或「仍然还原」。
   - 启动台 / 开始菜单的文件夹不能为空（布局读入时会丢掉空文件夹），所以「应用全部缺失的文件夹」单独列出，由用户选择**同时删除**，或**原样保留**（连同其中缺失的应用，重新安装后即可用）。默认保留。
3. **应用**（`snapshot-apply`）：
   1. 把当前状态拍成自动快照；失败则不还原。
   2. 按选择过滤快照内容（只改写有变化的文件；**快照本身从不修改**，以后仍可完整还原）。
   3. 写回 `widgets.json`、`fences.json`、`launchpad.json`、`start.json`，把快捷方式放回各自 managed 格子的文件夹（文件夹不存在则新建；同名已存在的不覆盖；格子里多出来的东西不删除）。
   4. 设置经 Core 自己的修改路径保存（`revision` 递增），随后小组件、桌面格子、开始菜单重新读取布局；启动台每次打开都会重新读取。设置中心随即重新读取设置，本窗口未保存的更改被丢弃（确认对话框会提示）。
- 快照由更新版本的 Vitro 拍摄（`settings.json` 版本更高）时拒绝还原。

## 导出与导入

- 导出：把快照目录打包成一个 `.vitro-backup` 文件（zip），只含上面列出的文件。
- 导入：选择新版或旧版快照（见[手动迁移](UPGRADE-MIGRATION.md)），设置中心解包到快照目录下的临时目录 `import-<guid>`，只取允许的文件名（`manifest.json`、五个设置文件、`fences/<id>/<名称>.lnk|.url`），拒绝 `..`、盘符、绝对路径与其他文件，单个条目不超过 16 MiB；再由 Core 校验 manifest 并收为新快照（`snapshot-adopt`），临时目录随即删除。导入的快照视为手动快照。

## 代码

| 文件 | 内容 |
| --- | --- |
| `native/core/snapshot_store.{h,cpp}` | 快照目录：拍摄、列表、删除、导入收编、自动快照清理、manifest |
| `native/core/snapshot_refs.{h,cpp}` | 纯逻辑：收集引用、按缺失项过滤、找出全部缺失的文件夹 |
| `native/core/app_snapshots.cpp` | UI 线程：用应用目录与文件系统检查引用；还原并热加载 |
| `native/core/settings_server_snapshots.cpp` | 管道请求 `snapshot-*`（协议见 SETTINGS-PROTOCOL.md） |
| `settings/Vitro.Settings/SnapshotsSection.xaml(.cs)`、`SnapshotRestoreDialog.cs` | 「系统」页的快照一节与还原确认 |
| `settings/Vitro.Settings/CoreClient.Snapshots.cs`、`SnapshotArchive.cs`、`NativeSaveDialog.cs` | 管道调用、`.vitro-backup` 打包与解包、保存对话框 |
| `native/tests/snapshot_store.cpp`、`native/tests/snapshot_refs.cpp`、`native/tests/settings_server.cpp`、`tests/SettingsChecks` | 测试 |
