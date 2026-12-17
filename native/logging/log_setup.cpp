#include "log_setup.h"

#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace vitro::logging {

std::string ToUtf8(std::wstring_view text)
{
    if (text.empty())
        return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0)
        return {};
    std::string utf8(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), bytes, nullptr, nullptr);
    return utf8;
}

void ReportLogError(std::string_view message)
{
    std::string line = "vitro log: ";
    line.append(message);
    line.push_back('\n');
    OutputDebugStringA(line.c_str());
}

namespace {

// spdlog opens the file in "ab" mode, where the C runtime seeks to the end and then writes: a
// line another writer appends in between (crash_dump's emergency lines) would be overwritten.
// A handle holding only FILE_APPEND_DATA makes Windows put every write at the end.
void WriteAtEnd(const spdlog::filename_t& path, std::FILE* file)
{
    HANDLE append = CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (append == INVALID_HANDLE_VALUE) {
        ReportLogError("could not open the log for appending; lines written at the same time may overlap");
        return;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(append), _O_APPEND | _O_BINARY);
    if (fd == -1) {
        CloseHandle(append);
        ReportLogError("could not wrap the log's append handle");
        return;
    }
    if (_dup2(fd, _fileno(file)) != 0)
        ReportLogError("could not switch the log to its append handle");
    _close(fd);
}

} // namespace

Sinks MakeSinks(const SinkOptions& options)
{
    Sinks sinks;
    if (!options.path.empty()) {
        spdlog::file_event_handlers handlers;
        handlers.after_open = [](const spdlog::filename_t& path, std::FILE* file) {
            WriteAtEnd(path, file);
            setvbuf(file, nullptr, _IONBF, 0);
        };
        try {
            sinks.file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(options.path, options.maxBytes, 1, false, handlers);
            sinks.all.push_back(sinks.file);
        } catch (const spdlog::spdlog_ex& e) {
            ReportLogError(e.what());
        }
    }
    if (options.debugger)
        sinks.all.push_back(std::make_shared<spdlog::sinks::msvc_sink_mt>(true));
    for (auto& sink : sinks.all)
        sink->set_pattern(kPattern);
    return sinks;
}

spdlog::level::level_enum DefaultLevel()
{
    char value[16]{};
    std::size_t length = 0;
    if (getenv_s(&length, value, "VITRO_LOG_LEVEL") == 0 && length > 1) {
        const auto level = spdlog::level::from_str(value);
        // from_str answers off for a name it does not know; only a real "off" means off.
        if (level != spdlog::level::off || std::string_view(value) == "off")
            return level;
        ReportLogError("VITRO_LOG_LEVEL is not a level name; using the default");
    }
#ifdef VITRO_DEVELOPMENT
    return spdlog::level::debug;
#else
    return spdlog::level::info;
#endif
}

} // namespace vitro::logging
