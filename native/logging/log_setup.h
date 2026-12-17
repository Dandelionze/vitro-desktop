// Size-capped log rotation and formatting for the desktop core.
#pragma once

#include <spdlog/common.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace vitro::logging {

// "2026-12-14 09:26:04.956 [24084] I core: starting": local time, thread id, level letter, text.
inline constexpr char kPattern[] = "%Y-%m-%d %H:%M:%S.%e [%t] %L %v";

struct SinkOptions {
    std::wstring path;         // the log file; its folder is created; empty for none
    std::size_t maxBytes = 0;  // past this the file moves to <name>.1.log (one copy kept)
    bool debugger = true;      // also to OutputDebugString while a debugger is attached
};

struct Sinks {
    std::vector<spdlog::sink_ptr> all;
    spdlog::sink_ptr file; // also in `all`; null when there is no log file
};

// The sinks for `options`. The file is written unbuffered, so every line is on disk once the
// writer has handled it (a reader, a crash's own appended lines and a killed process all see
// it). A log file that cannot be opened is left out and reported through OutputDebugString;
// the other sinks still work.
Sinks MakeSinks(const SinkOptions& options);

// Development builds log from debug up, release builds from info up. VITRO_LOG_LEVEL
// (trace, debug, info, warn, error, critical, off) overrides either.
spdlog::level::level_enum DefaultLevel();

// Reports a failure of the log itself, which has nowhere else to go.
void ReportLogError(std::string_view message);

std::string ToUtf8(std::wstring_view text);

} // namespace vitro::logging
