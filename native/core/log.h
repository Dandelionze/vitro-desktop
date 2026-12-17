// The core's log, %LOCALAPPDATA%\Vitro\logs\core.log, written through spdlog by a thread of
// its own (native/logging sets up the line format, rotation and level).
#pragma once

namespace vitro {

enum class LogLevel { Debug, Info, Warn, Error };

// printf-style; Log is LogAt(LogLevel::Info, ...). A caller never waits for the disk: past
// 4096 queued lines new ones are dropped and the drop is reported in the log.
void Log(const wchar_t* format, ...);
void LogAt(LogLevel level, const wchar_t* format, ...);

// Waits up to `timeoutMs` for every line queued so far to reach the disk, without taking a
// lock a crashed thread could hold. True when nothing was pending or all of it was written;
// false after ShutdownLog, on the writer thread itself, or on timeout.
bool FlushLog(unsigned long timeoutMs);

// Writes what is queued and stops the writer; later lines are discarded. Safe to call twice.
void ShutdownLog();

} // namespace vitro
