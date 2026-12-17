// A widget-face request the pipe thread (settings_server_preview.cpp) hands to the UI thread
// (WM_VITRO_WIDGET_FACE, app_previews.cpp): the widgets' data lives there, and so does what draws
// them (dev_docs/06-core-previews.md).
#pragma once

#include "ui/widget_faces.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace vitro {

struct WidgetFaceJob {
    WidgetKind kind = WidgetKind::Calendar;
    int cols = 1, rows = 1;
    bool darkInk = false; // the ink the glass under it takes (the settings app measures it)
    float scale = 1;      // px per DIP of the picture
    WidgetFaceExample example; // what the settings app gives it
    std::vector<uint8_t> png; // the answer, set by the UI thread; empty: it could not be drawn
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~WidgetFaceJob()
    {
        if (done)
            CloseHandle(done);
    }
    WidgetFaceJob() = default;
    WidgetFaceJob(const WidgetFaceJob&) = delete;
    WidgetFaceJob& operator=(const WidgetFaceJob&) = delete;
};

// WM_VITRO_WIDGET_FACE's lParam: a heap std::shared_ptr<WidgetFaceJob> the UI thread takes and
// deletes (the pipe thread keeps its own share: it may stop waiting first).
using WidgetFaceJobHandle = std::shared_ptr<WidgetFaceJob>;

} // namespace vitro
