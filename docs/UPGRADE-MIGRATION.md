# 从旧开发版手动迁移

Vitro 使用 %LOCALAPPDATA%\Vitro。首次启动不会扫描、导入、修改或删除 %LOCALAPPDATA%\Atrium 中的旧数据。

1. 在旧版设置中心的「系统 → 快照」拍摄并导出快照。快照保存设置和布局，不包含账户簿、密码库或格子里的普通文件。另行备份需要保留的文件。
2. 在旧版 AI 账户簿中选择要保留的范围，导出加密 JSON 备份并妥善保存密码。将两个备份放在程序目录之外。
3. 关闭旧版开机自启和增强搜索（如已启用），退出主程序和设置中心。若安装过旧开发版，先从 Windows 的「已安装的应用」卸载，以免残留旧程序。不要同时运行两个版本。
4. 安装并启动 Vitro。在「系统 → 快照」手动导入 .atrium-backup 或 .vitro-backup，再选择还原。检查失效的固定应用、快捷方式和格子路径。还原前会自动保存当前布局。
5. 在 AI 账户簿中单独导入备份，输入密码，确认导入范围并核对结果。备份不会自动还原。按需重新开启开机自启。

后续使用同一数据目录的 Vitro 版本可退出后运行新版安装包。卸载保留个人数据。

## Manual migration from a development build

Vitro uses %LOCALAPPDATA%\Vitro and leaves the previous data directory alone.

1. In the old build, take and export a snapshot under System → Snapshots. Back up ordinary files in fences separately.
2. Export a separate encrypted JSON backup from AI Account Book, including the vault if needed. Keep both exports outside the installation folder and save the passphrase.
3. Turn off startup and Enhanced Search if enabled. Quit both programs and uninstall the old development build if installed. Avoid running the two versions together.
4. Install Vitro. Import the old or new snapshot under System → Snapshots and select Restore. Review missing pins, shortcut targets and fence paths.
5. Import the encrypted JSON in AI Account Book, enter the passphrase and verify the selected data. Re-enable startup if desired.

Subsequent Vitro builds using the same data directory can be installed in place after quitting. Uninstalling retains personal data.
