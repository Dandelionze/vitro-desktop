// A widget-resize or widget-remove request the pipe thread (settings_server_preview.cpp) hands to the
// UI thread (WM_VITRO_WIDGET_EDIT, app_previews.cpp), where the widgets are (dev_docs/07-widgets-page.md).
#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace vitro {

struct WidgetEditJob {
    bool remove = false;  // else resize to cols × rows
    std::wstring display; // the widget: its display and top left cell, as widgets.json has them
    int col = 0, row = 0;
    int cols = 1, rows = 1;
    bool done = false; // the answer, set by the UI thread
    HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~WidgetEditJob()
    {
        if (finished)
            CloseHandle(finished);
    }
    WidgetEditJob() = default;
    WidgetEditJob(const WidgetEditJob&) = delete;
    WidgetEditJob& operator=(const WidgetEditJob&) = delete;
};

// WM_VITRO_WIDGET_EDIT's lParam: a heap std::shared_ptr<WidgetEditJob> the UI thread takes and deletes.
using WidgetEditJobHandle = std::shared_ptr<WidgetEditJob>;

} // namespace vitro
