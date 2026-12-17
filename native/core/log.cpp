#include "log.h"

#include "log_setup.h"
#include "settings.h"

#include <spdlog/async_logger.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/base_sink.h>

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace vitro {

namespace {

constexpr std::size_t kMaxBytes = 8ULL << 20; // then core.log moves to core.1.log
constexpr std::size_t kQueueItems = 4096;     // past this new lines are dropped, never waited for

// Trivially destructible, so a FlushLog that outlives static destruction still finds it.
struct FlushState {
    std::atomic<HANDLE> wake{nullptr};
    std::atomic<DWORD> writerThreadId{0};
    std::atomic<uint64_t> requested{0};
    std::atomic<uint64_t> completed{0};
};
FlushState g_flush{};

void SignalFlushWaiters()
{
    if (HANDLE wake = g_flush.wake.load(std::memory_order_acquire))
        SetEvent(wake);
}

// FlushLog queues a marker carrying its number on the same queue as the lines. The writer
// thread handles the queue in order, so when it reaches the marker every line queued before it
// has been written; the marker flushes the files and reports the number as done.
class FlushMarkerSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit FlushMarkerSink(spdlog::sink_ptr file) : file_(std::move(file)) {}

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override
    {
        if (file_)
            file_->flush();
        const uint64_t marker = std::strtoull(std::string(msg.payload.data(), msg.payload.size()).c_str(), nullptr, 10);
        uint64_t done = g_flush.completed.load(std::memory_order_relaxed);
        while (done < marker && !g_flush.completed.compare_exchange_weak(done, marker, std::memory_order_release, std::memory_order_relaxed)) {}
        SignalFlushWaiters();
    }
    void flush_() override {}

private:
    spdlog::sink_ptr file_;
};

struct LogState {
    std::shared_ptr<spdlog::details::thread_pool> pool;
    std::shared_ptr<spdlog::async_logger> core;
    std::shared_ptr<spdlog::async_logger> marker;
};

std::mutex g_lifecycle;
std::atomic<bool> g_stopped{false};
std::atomic<std::shared_ptr<LogState>> g_state;
std::atomic_flag g_reportingDrops = ATOMIC_FLAG_INIT;

std::shared_ptr<LogState> StartLog()
{
    auto state = std::make_shared<LogState>();
    state->pool = std::make_shared<spdlog::details::thread_pool>(kQueueItems, 1, [] {
        g_flush.writerThreadId.store(GetCurrentThreadId(), std::memory_order_relaxed);
        SetThreadDescription(GetCurrentThread(), L"Vitro log");
    });
    logging::Sinks sinks = logging::MakeSinks({.path = DataDirectory() + L"\\logs\\core.log", .maxBytes = kMaxBytes});
    const auto onError = [](const std::string& message) { logging::ReportLogError(message); };
    state->core = std::make_shared<spdlog::async_logger>("core", sinks.all.begin(), sinks.all.end(), state->pool, spdlog::async_overflow_policy::discard_new);
    state->core->set_level(logging::DefaultLevel());
    state->core->set_error_handler(onError);
    state->marker = std::make_shared<spdlog::async_logger>("core-flush", std::make_shared<FlushMarkerSink>(std::move(sinks.file)), state->pool,
                                                           spdlog::async_overflow_policy::discard_new);
    state->marker->set_level(spdlog::level::info);
    state->marker->set_error_handler(onError);
    if (!g_flush.wake.load(std::memory_order_acquire))
        g_flush.wake.store(CreateEventW(nullptr, FALSE, FALSE, nullptr), std::memory_order_release);
    return state;
}

std::shared_ptr<LogState> ActiveLog()
{
    if (auto state = g_state.load(std::memory_order_acquire))
        return state;
    std::lock_guard lock(g_lifecycle);
    if (g_stopped.load(std::memory_order_acquire))
        return nullptr;
    auto state = g_state.load(std::memory_order_acquire);
    if (!state) {
        state = StartLog();
        g_state.store(state, std::memory_order_release);
    }
    return state;
}

spdlog::level::level_enum ToSpdlog(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug: return spdlog::level::debug;
    case LogLevel::Warn: return spdlog::level::warn;
    case LogLevel::Error: return spdlog::level::err;
    case LogLevel::Info: break;
    }
    return spdlog::level::info;
}

void ReportDrops(const LogState& state)
{
    if (state.pool->discard_counter() == 0 || g_reportingDrops.test_and_set(std::memory_order_acquire))
        return;
    const std::size_t dropped = state.pool->discard_counter();
    state.pool->reset_discard_counter();
    state.core->warn("log: dropped {} lines (queue full)", dropped);
    g_reportingDrops.clear(std::memory_order_release);
}

void Write(LogLevel level, const wchar_t* format, va_list args)
{
    if (g_stopped.load(std::memory_order_acquire))
        return;
    const auto state = ActiveLog();
    if (!state || !state->core->should_log(ToSpdlog(level)))
        return;
    va_list measure;
    va_copy(measure, args);
    const int length = _vscwprintf(format, measure);
    va_end(measure);
    if (length < 0)
        return;
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    _vsnwprintf_s(text.data(), text.size() + 1, _TRUNCATE, format, args);
    state->core->log(ToSpdlog(level), logging::ToUtf8(text));
    ReportDrops(*state);
}

struct FlushRequest {
    std::shared_ptr<LogState> state;
    uint64_t marker = 0;
};

DWORD WINAPI PostFlushMarker(void* param)
{
    const std::unique_ptr<FlushRequest> request(static_cast<FlushRequest*>(param));
    request->state->marker->info("{}", request->marker);
    return 0;
}

void PostFlushMarkerFailed(FlushRequest* request) { const std::unique_ptr<FlushRequest> owned(request); }

// Stops the log when static objects are destroyed, for a process that never called ShutdownLog.
struct ShutdownAtExit {
    ShutdownAtExit() = default;
    ShutdownAtExit(const ShutdownAtExit&) = delete;
    ShutdownAtExit& operator=(const ShutdownAtExit&) = delete;
    ~ShutdownAtExit() { ShutdownLog(); }
} g_shutdownAtExit;

} // namespace

void Log(const wchar_t* format, ...)
{
    va_list args;
    va_start(args, format);
    Write(LogLevel::Info, format, args);
    va_end(args);
}

void LogAt(LogLevel level, const wchar_t* format, ...)
{
    va_list args;
    va_start(args, format);
    Write(level, format, args);
    va_end(args);
}

void WriteDebugMessage(const wchar_t* message) { OutputDebugStringW(message); }

bool FlushLog(unsigned long timeoutMs)
{
    if (g_stopped.load(std::memory_order_acquire))
        return false;
    const auto state = g_state.load(std::memory_order_acquire);
    if (!state)
        return true;
    if (GetCurrentThreadId() == g_flush.writerThreadId.load(std::memory_order_relaxed))
        return false;
    const HANDLE wake = g_flush.wake.load(std::memory_order_acquire);
    if (!wake)
        return false;
    const uint64_t marker = g_flush.requested.fetch_add(1, std::memory_order_acq_rel) + 1;
    // Queued from a thread of its own: a crashed thread may hold the queue's lock, and this
    // wait must still end on time.
    auto* request = std::make_unique<FlushRequest>(FlushRequest{.state = state, .marker = marker}).release(); // the thread takes it back
    HANDLE poster = CreateThread(nullptr, 0, &PostFlushMarker, request, 0, nullptr);
    if (!poster) {
        PostFlushMarkerFailed(request);
        return false;
    }
    CloseHandle(poster);
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (g_flush.completed.load(std::memory_order_acquire) < marker) {
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            return false;
        const ULONGLONG remaining = deadline - now;
        WaitForSingleObject(wake, static_cast<DWORD>(remaining < 25 ? remaining : 25));
    }
    return true;
}

void ShutdownLog()
{
    std::shared_ptr<LogState> state;
    {
        std::lock_guard lock(g_lifecycle);
        g_stopped.store(true, std::memory_order_seq_cst);
        state = g_state.exchange(nullptr, std::memory_order_acq_rel);
    }
    if (!state)
        return;
    // The pool writes what is queued and joins its thread once the last holder lets go of it.
    state->core->flush();
    state.reset();
}

} // namespace vitro
