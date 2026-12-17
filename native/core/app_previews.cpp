// The settings app's widget requests, run on the UI thread: the pictures it asks Core for
// (dev_docs/06-core-previews.md), and a widget resized or removed from its widgets page (07).
#include "app_runtime.h"

#include "ui/desktop_widgets.h"
#include "widget_edit_job.h"
#include "widget_face_job.h"

#include <memory>

namespace vitro {

void RunWidgetFaceJob(LPARAM l)
{
    const std::unique_ptr<WidgetFaceJobHandle> handle(reinterpret_cast<WidgetFaceJobHandle*>(l));
    if (!handle || !*handle)
        return;
    WidgetFaceJob& job = **handle;
    if (g_app.widgets)
        job.png = g_app.widgets->RenderFacePng(job.kind, WidgetSpan{job.cols, job.rows}, job.darkInk, job.scale, job.example);
    SetEvent(job.done);
}

void RunWidgetEditJob(LPARAM l)
{
    const std::unique_ptr<WidgetEditJobHandle> handle(reinterpret_cast<WidgetEditJobHandle*>(l));
    if (!handle || !*handle)
        return;
    WidgetEditJob& job = **handle;
    if (g_app.widgets)
        job.done = job.remove ? g_app.widgets->RemoveAt(job.display, job.col, job.row) :
                                g_app.widgets->ResizeAt(job.display, job.col, job.row, WidgetSpan{job.cols, job.rows});
    SetEvent(job.finished);
}

} // namespace vitro
