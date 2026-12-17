// VitroCoreHost window messages shared by main.cpp and settings_server.h.
#pragma once

#include <windows.h>

namespace vitro {

// Effective settings changed; lParam unused, host reads SettingsServer::Current().
constexpr UINT WM_VITRO_SETTINGS = WM_APP + 1;
constexpr UINT WM_TRAY = WM_APP + 2;
constexpr UINT WM_OPEN_SETTINGS = WM_APP + 3; // sent by a second Vitro.exe
constexpr UINT WM_CATALOG = WM_APP + 4;       // the app catalog has news
constexpr UINT WM_NOTICE = WM_APP + 5;        // lParam: Notice* from the listener thread
constexpr UINT WM_TRAY_ICONS = WM_APP + 6;    // the tray model has read the icons
constexpr UINT WM_VOLUME = WM_APP + 7;        // the default playback device's volume changed
// Sent by the pipe thread: WidgetKind in wParam, the span in lParam (cols | rows << 8).
constexpr UINT WM_VITRO_ADD_WIDGET = WM_APP + 9;
constexpr UINT WM_STATUS = WM_APP + 10;       // lParam: SystemStatus*, read off the UI thread
// Background package is validated and ready; also posted cross-process as 0x8000 + 11 by settings/Vitro.Settings/ReleaseInstaller.cs.
constexpr UINT WM_UPDATE_READY = WM_APP + 11;
constexpr UINT WM_WIN_KEY = WM_APP + 12;      // Windows key alone (0, winKeyStart) or Win + 1..9, 0 (1..10, winNumbers)
constexpr UINT WM_USB = WM_APP + 13;          // the device worker has queued removal notices
constexpr UINT WM_IME_STATE = WM_APP + 20;    // the input method may have changed (ImeWatcher)
constexpr UINT WM_BADGES = WM_APP + 21;       // an app's unread badge count changed
constexpr UINT WM_VITRO_SERVER_READY = WM_APP + 22; // settings server pipe is listening and Ready() is true
constexpr UINT WM_VITRO_AGENT_DRAG_OVER = WM_APP + 23;
constexpr UINT WM_VITRO_AGENT_DRAG_LEAVE = WM_APP + 24;
constexpr UINT WM_VITRO_AGENT_DROP_FILES = WM_APP + 25;
// Posted by the pipe thread (pick-apps): Launchpad chooses apps for the settings app. wParam: the pick's
// id (SettingsServer::FinishPick), lParam: for what (PickPurpose).
constexpr UINT WM_VITRO_PICK_APPS = WM_APP + 26;
enum class PickPurpose { MenuBar, Stage, Dock };
constexpr UINT WM_LISTENER_ACCESS = WM_APP + 27; // wParam 1: NotificationListener access is Allowed
constexpr UINT WM_GAME_WATCH = WM_APP + 28;      // watched game process exited while paused/suppressed
constexpr UINT WM_JUMP_LIST_READY = WM_APP + 29; // lParam: async jump list payload ready for open GlassMenu
constexpr UINT WM_OPEN_SETTINGS_QUEUED = WM_APP + 30; // host-owned queue wakeup for LifecycleServer open-settings
// Sent by a second Vitro.exe --new-fence (the desktop's menu): wParam, lParam the pointer (screen px, signed).
constexpr UINT WM_VITRO_NEW_FENCE = WM_APP + 31;
// Posted by the pipe thread: lParam a heap SnapshotJobHandle* (snapshot_job.h) for the UI thread to run and delete.
constexpr UINT WM_VITRO_SNAPSHOT = WM_APP + 32;
// Posted by the pipe thread: lParam a heap WidgetFaceJobHandle* (widget_face_job.h) for the UI thread to draw and delete.
constexpr UINT WM_VITRO_WIDGET_FACE = WM_APP + 33;
// Posted by the pipe thread: lParam a heap WidgetEditJobHandle* (widget_edit_job.h): a widget resized or removed.
constexpr UINT WM_VITRO_WIDGET_EDIT = WM_APP + 34;
constexpr UINT WM_STAGE_GROUPS = WM_APP + 35; // refresh after a stage has finished changing its window sets

} // namespace vitro
