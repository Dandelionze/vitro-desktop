#include "shell/search_providers.h"

#include "log.h"

#include <winrt/base.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace vitro::filesearch {

bool LocalPath(std::wstring_view path)
{
    return path.size() >= 3 && path.size() < 32768 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':' &&
           path[2] == L'\\' && path.find(L'\0') == std::wstring_view::npos;
}

Reply Search(std::wstring_view engine, const std::wstring& text, const Cancelled& cancelled, Providers providers)
{
    if (text.empty() || text.size() > 512 || text.find(L'\0') != std::wstring::npos)
        return {};
    for (const auto& [name, provider] : {std::pair{L"arke", providers.arke}, {L"everything", providers.everything}, {L"windows", providers.windows}}) {
        if (cancelled())
            break;
        if (engine != L"auto" && engine != name)
            continue;
        Reply result;
        try {
            result = provider(text, cancelled);
        } catch (const winrt::hresult_error& e) {
            Log(L"spotlight: provider failed (0x%08X)", unsigned(e.code()));
            continue;
        }
        // An empty successful query is authoritative. Don't disclose it to another engine.
        if (result.source != Source::Unavailable)
            return result;
    }
    return {};
}

struct FileSearch::Impl {
    HWND notify;
    UINT message;
    std::atomic<uint32_t> generation{0};
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;
    std::wstring engine, text;
    uint32_t ready = 0;
    Reply answer;
    std::thread worker;

    Impl(HWND window, UINT msg) : notify(window), message(msg), worker([this] { Run(); }) {}

    void Run()
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [this] { return stop || !text.empty(); });
            if (stop)
                break;
            const uint32_t id = generation.load();
            const auto query = std::exchange(text, {});
            const auto choice = engine;
            lock.unlock();
            Reply result = Search(choice, query, [this, id] { return generation.load() != id; });
            lock.lock();
            if (generation == id && !stop) {
                ready = id;
                answer = std::move(result);
                PostMessageW(notify, message, id, 0);
            }
        }
        lock.unlock();
        winrt::uninit_apartment();
    }
};

FileSearch::FileSearch(HWND notify, UINT message) : impl_(std::make_unique<Impl>(notify, message)) {}

FileSearch::~FileSearch()
{
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stop = true;
        ++impl_->generation;
    }
    impl_->wake.notify_one();
    impl_->worker.join();
}

uint32_t FileSearch::Query(std::wstring engine, std::wstring text)
{
    std::lock_guard lock(impl_->mutex);
    impl_->engine = std::move(engine);
    impl_->text = std::move(text);
    impl_->ready = 0;
    impl_->wake.notify_one();
    return ++impl_->generation;
}

void FileSearch::Cancel()
{
    std::lock_guard lock(impl_->mutex);
    ++impl_->generation;
    impl_->text.clear();
    impl_->ready = 0;
    impl_->answer = {};
}

bool FileSearch::Take(uint32_t id, Reply& out)
{
    std::lock_guard lock(impl_->mutex);
    if (!id || id != impl_->ready)
        return false;
    out = std::move(impl_->answer);
    impl_->ready = 0;
    return true;
}
} // namespace vitro::filesearch
