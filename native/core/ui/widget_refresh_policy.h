// Pure refresh-cadence and disk-sampling policy for desktop widgets.
#pragma once

#include "ui/widget_registry.h"

#include <windows.h>

namespace vitro {

inline bool WidgetNeedsMinuteRefresh(WidgetKind kind) { return WidgetReads(kind, WidgetFeed::Minute); }

inline bool ShouldSampleDisk(bool sampledOnce, ULONGLONG nowMs, ULONGLONG lastSampleMs, ULONGLONG intervalMs = 30000)
{
    return !sampledOnce || (nowMs - lastSampleMs) >= intervalMs;
}

} // namespace vitro
