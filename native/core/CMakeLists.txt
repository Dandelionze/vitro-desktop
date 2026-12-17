# Vitro: resident process (glass bar, tray icon, settings pipe).

add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/W4;/WX;/permissive-;/utf-8;/DUNICODE;/D_UNICODE>")

# HLSL is compiled at build time into headers; the runtime needs no compiler.
find_program(VITRO_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
    REQUIRED)

set(shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/render/shaders)
set(shader_out ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${shader_out})
set(shader_headers)
function(vitro_shader source profile entry variable header)
    add_custom_command(
        OUTPUT ${shader_out}/${header}
        COMMAND ${VITRO_FXC} /nologo /O3 /WX /T ${profile} /E ${entry} /Vn ${variable} /Fh ${shader_out}/${header} ${shader_dir}/${source}
        DEPENDS ${shader_dir}/${source}
        COMMENT "fxc ${source} ${entry}"
        VERBATIM)
    set(shader_headers ${shader_headers} ${shader_out}/${header} PARENT_SCOPE)
endfunction()
vitro_shader(glass.hlsl vs_5_0 VS g_GlassVS glass_vs.h)
vitro_shader(glass.hlsl ps_5_0 PS g_GlassPS glass_ps.h)
vitro_shader(glass.hlsl ps_5_0 PSBasic g_GlassBasicPS glass_basic_ps.h)
vitro_shader(compare.hlsl cs_5_0 CS g_CompareCS compare_cs.h)
vitro_shader(backdrop_edge.hlsl ps_5_0 PS g_BackdropEdgePS backdrop_edge_ps.h)
vitro_shader(backdrop_hdr.hlsl ps_5_0 PS g_BackdropHdrPS backdrop_hdr_ps.h)
vitro_shader(genie.hlsl vs_5_0 VS g_GenieVS genie_vs.h)
vitro_shader(genie.hlsl ps_5_0 PS g_GeniePS genie_ps.h)
add_custom_target(vitro_shaders DEPENDS ${shader_headers})

add_library(vitro_core_lib STATIC
    app_menus.cpp
    bar.cpp
    bar_audio.cpp
    bar_input.cpp
    bar_touch.cpp
    bar_layout.cpp
    bar_render.cpp
    bar_stacking.cpp
    crash_dump.cpp
    crash_report.cpp
    desktop_helpers.cpp
    notice_actions.cpp
    extras_host.cpp
    guard_process.cpp
    lifecycle_server.cpp
    near_hover.cpp
    log.cpp
    control_rows.cpp
    settings.cpp
    settings_fields.g.cpp
    settings_values.cpp
    settings_io.cpp
    settings_server.cpp
    localization.cpp
    shell/ime_status.cpp
    shell/keyboard_hook.cpp
    shell/pipe_io.cpp
    shell/process_integrity.cpp
    shell/shell_icon.cpp
    shell/task_launch.cpp
    shell/task_model.cpp
    shell/task_model_actions.cpp
    shell/task_model_icons.cpp
    shell/task_model_windows.cpp
    shell/app_processes.cpp
    shell/app_catalog.cpp
    shell/app_menu_hider.cpp
    shell/app_menu_source.cpp
    shell/system_search.cpp
    shell/system_search_scope.cpp
    shell/file_search.cpp
    shell/search_arke.cpp
    shell/search_everything.cpp
    shell/search_windows.cpp
    shell/windows_search_service.cpp
    shell/quick_answer.cpp
    shell/system_settings.cpp
    shell/system_settings_index.cpp
    shell/app_catalog_stamp.cpp
    shell/start_pins.cpp
    shell/start_layout.cpp
    shell/win_key.cpp
    shell/app_registration.cpp
    shell/update_checker.cpp
    shell/system_chrome.cpp
    shell/system_status.cpp
    shell/wifi.cpp
    shell/radios.cpp
    shell/monitor_brightness.cpp
    shell/lunar.cpp
    shell/audio_devices.cpp
    shell/taskbar_audio.cpp
    shell/audio_meter.cpp
    shell/media_app.cpp
    shell/media_session.cpp
    shell/projection.cpp
    shell/quick_links.cpp
    shell/quick_toggles.cpp
    shell/games.cpp
    shell/launchpad_categories.cpp
    shell/launchpad_order.cpp
    shell/displays.cpp
    shell/desktop_agent_client.cpp
    shell/desktop_agent_host.cpp
    shell/desktop_agent_ipc.cpp
    shell/tray_host.cpp
    shell/tray_model.cpp
    shell/tray_actions.cpp
    shell/tray_match.cpp
    shell/shell_verbs.cpp
    shell/shell_launch.cpp
    shell/jump_list.cpp
    shell/folder_stacks.cpp
    shell/desktop_icons.cpp
    shell/folder_watch.cpp
    shell/desktop_verb.cpp
    shell/fence_files.cpp
    shell/fence_return.cpp
    snapshot_refs.cpp
    snapshot_store.cpp
    settings_server_snapshots.cpp
    settings_server_preview.cpp
    shell/feishu_source.cpp
    ui/surface.cpp
    ui/popup_theme.cpp
    ui/canvas.cpp
    ui/offscreen_canvas.cpp
    ui/start_menu.cpp
    ui/start_menu_data.cpp
    ui/start_menu_input.cpp
    ui/start_menu_layout.cpp
    ui/start_menu_menus.cpp
    ui/start_menu_paint.cpp
    ui/notifications.cpp
    ui/notification_paint.cpp
    ui/tray_panel.cpp
    ui/tray_panel_popup.cpp
    ui/calendar_panel.cpp
    ui/control_center.cpp
    ui/control_center_paint.cpp
    ui/control_connections.cpp
    ui/control_modules.cpp
    ui/control_weather.cpp
    ui/desktop_widgets.cpp
    ui/widget_preview.cpp
    ui/fence_model.cpp
    ui/fences.cpp
    ui/fence_input.cpp
    ui/fence_paint.cpp
    ui/fence_gesture.cpp
    ui/fence_rename.cpp
    ui/fence_drop.cpp
    ui/fence_drawer.cpp
    ui/widget_input.cpp
    ui/widget_storage.cpp
    ui/widget_stacking.cpp
    ui/folder_stack_popup.cpp
    ui/genie_minimize.cpp
    ui/glass_menu.cpp
    ui/menu_bar.cpp
    ui/menu_bar_front.cpp
    ui/menu_bar_paint.cpp
    ui/menu_bar_status.cpp
    ui/ime_bubble.cpp
    ui/ime_bubble_model.cpp
    ui/buoy_model.cpp
    moonrise.cpp
    ui/moonrise_model.cpp
    ui/launchpad.cpp
    ui/launchpad_categories_ui.cpp
    ui/launchpad_input.cpp
    ui/launchpad_drag.cpp
    ui/now_playing_card.cpp
    ui/spotlight.cpp
    ui/spotlight_search.cpp
    ui/stage_host.cpp
    ui/stage_manager.cpp
    ui/stage_layout.cpp
    ui/stage_paint.cpp
    ui/stage_fade.cpp
    ui/stage_min_intercept.cpp
    ui/stage_windows.cpp
    ui/window_snapshot.cpp
    shell/weather.cpp
    shell/bluetooth_audio.cpp
    shell/bluetooth_batteries.cpp
    shell/network_monitor.cpp
    shell/system_monitor.cpp
    shell/logon_task.cpp
    ui/window_peek.cpp
    ui/window_preview.cpp
    ui/widget_faces.cpp
    ui/widget_registry.cpp
    ui/widget_weather_face.cpp
    ui/widget_drive_faces.cpp
    ui/widget_usage_face.cpp
    accounts/account_common.cpp
    accounts/account_http.cpp
    accounts/account_server.cpp
    accounts/account_database.cpp
    accounts/account_life.cpp
    accounts/account_service.cpp
    accounts/account_service_antigravity.cpp
    accounts/account_service_claude.cpp
    accounts/account_service_codex.cpp
    accounts/account_service_vault.cpp
    accounts/account_store.cpp
    accounts/account_transfer.cpp
    accounts/antigravity_auth.cpp
    accounts/backup_crypto.cpp
    accounts/claude_api.cpp
    accounts/claude_files.cpp
    accounts/codex_auth.cpp
    accounts/json_text.cpp
    accounts/secret_clipboard.cpp
    accounts/switch_policy.cpp
    accounts/totp.cpp
    accounts/vault.cpp
    shell/notification_listener.cpp
    shell/usb_volume.cpp
    shell/storage_status.cpp
    render/bar_painter.cpp
    render/bar_extras_painter.cpp
    render/battery_glyph.cpp
    render/ime_glyph.cpp
    render/hover_wave.cpp
    render/capture.cpp
    render/window_capture.cpp
    render/desktop_backdrop.cpp
    render/desktop_wallpaper.cpp
    render/genie_renderer.cpp
    render/glass_renderer.cpp
    render/glass_panel.cpp
    render/panel_glass_host.cpp
    render/ui_font.cpp
    render/gpu.cpp
    render/wifi_glyph.cpp)
add_dependencies(vitro_core_lib vitro_shaders)
# C++/WinRT headers come with the Windows SDK.
target_include_directories(vitro_core_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${shader_out})
target_compile_definitions(vitro_core_lib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
if(VITRO_DEVELOPMENT)
    target_compile_definitions(vitro_core_lib PUBLIC VITRO_DEVELOPMENT)
endif()
target_link_libraries(vitro_core_lib PUBLIC
    vitro_logging
    windowsapp d3d11 dxgi dxguid dcomp d2d1 dwrite shcore user32 gdi32 shell32 ole32
    dwmapi version propsys shlwapi xmllite oleaut32 uuid imm32 powrprof wlanapi windowscodecs winhttp setupapi taskschd
    iphlpapi pdh advapi32 comctl32 icu wbemuuid secur32 winsqlite3 bcrypt dxva2 wtsapi32)

add_executable(vitro_core WIN32 main.cpp app_launch.cpp app_runtime.cpp app_bars.cpp app_menubar.cpp app_handlers.cpp app_snapshots.cpp app_previews.cpp core.rc core.manifest)
# build/win-x64/<Config>/Vitro.exe
set(product_file "${CMAKE_CURRENT_SOURCE_DIR}/../../schema/product.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${product_file}")
file(READ "${product_file}" product_json)
string(JSON core_executable GET "${product_json}" coreExecutable)
get_filename_component(core_name "${core_executable}" NAME_WLE)
set_target_properties(vitro_core PROPERTIES OUTPUT_NAME "${core_name}" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
# The interface face (D40) next to the exe, as in the package.
set(ui_fonts MiSans-Medium.otf MiSans-Demibold.otf MiSans-Semibold.otf)
list(TRANSFORM ui_fonts PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/../../assets/fonts/)
add_custom_command(TARGET vitro_core POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:vitro_core>/Fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ui_fonts} $<TARGET_FILE_DIR:vitro_core>/Fonts
    VERBATIM)
target_link_libraries(vitro_core PRIVATE vitro_core_lib)
