#include "shell/search_providers.h"

#include <cstring>
#include <optional>

namespace vitro::filesearch {
namespace {
// voidtools Everything IPC v1 Unicode, as documented in the SDK's Everything_IPC.h.
// The wire fields are 32-bit even on x64. Never interpret reply offsets as pointers.
constexpr ULONG_PTR kQueryW = 2;
constexpr WPARAM kIsDbLoaded = 401;
constexpr DWORD kFolder = 1, kRoot = 2;

struct Header {
    DWORD totalFolders, totalFiles, total, folders, files, count, offset;
};
struct Item {
    DWORD flags, name, path;
};
struct Query {
    DWORD window, replyId, flags, offset, limit;
};

std::optional<std::wstring> ReadText(std::span<const std::byte> data, DWORD offset, size_t start)
{
    if (offset < start || offset >= data.size() || offset % 2)
        return {};
    std::wstring result;
    for (size_t i = offset; i + sizeof(wchar_t) <= data.size() && result.size() < 32768; i += sizeof(wchar_t)) {
        wchar_t c;
        memcpy(&c, data.data() + i, sizeof(c));
        if (!c)
            return result;
        result.push_back(c);
    }
    return {};
}

struct Receiver {
    DWORD id;
    std::optional<Reply> reply;
};

LRESULT CALLBACK Receive(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_COPYDATA && l) {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(l);
        auto* receiver = reinterpret_cast<Receiver*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!receiver || data->dwData != receiver->id || !data->lpData || data->cbData > 4 * 1024 * 1024)
            return FALSE;
        receiver->reply = ParseEverything({static_cast<const std::byte*>(data->lpData), data->cbData});
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

HWND CreateReceiver()
{
    static const ATOM atom = [] {
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = Receive;
        wc.lpszClassName = L"VitroSpotlightEverythingReply";
        return RegisterClassW(&wc);
    }();
    return atom ? CreateWindowExW(0, MAKEINTATOM(atom), nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr) : nullptr;
}
} // namespace

Reply ParseEverything(std::span<const std::byte> data)
{
    Header header{};
    if (data.size() < sizeof(header))
        return {};
    memcpy(&header, data.data(), sizeof(header));
    if (header.count > kLimit || header.count > header.total || header.offset != 0)
        return {};
    const auto start = sizeof(header) + sizeof(Item) * header.count;
    if (start > data.size())
        return {};
    Reply reply{Source::Everything, {}, header.total};
    for (DWORD i = 0; i < header.count; ++i) {
        Item item{};
        memcpy(&item, data.data() + sizeof(header) + i * sizeof(item), sizeof(item));
        auto path = ReadText(data, item.path, start);
        auto name = ReadText(data, item.name, start);
        if (!path || !name || name->empty())
            return {};
        if (!(item.flags & kRoot) && !path->empty() && path->back() != L'\\')
            path->push_back(L'\\');
        path->append(*name);
        if ((item.flags & kRoot) && path->size() == 2)
            path->push_back(L'\\');
        if (LocalPath(*path))
            reply.items.push_back({std::move(*path), (item.flags & (kFolder | kRoot)) != 0});
    }
    return reply;
}

Reply QueryEverything(const std::wstring& text, const Cancelled& cancelled)
{
    return QueryEverythingWindow(FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr), text, cancelled);
}

Reply QueryEverythingWindow(HWND server, const std::wstring& text, const Cancelled& cancelled)
{
    DWORD_PTR ok = 0;
    if (!server || cancelled() || !SendMessageTimeoutW(server, WM_USER, kIsDbLoaded, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 150, &ok) || !ok || cancelled())
        return {};
    HWND window = CreateReceiver();
    if (!window)
        return {};
    Receiver receiver{GetTickCount(), {}};
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&receiver));
    const Query query{HandleToULong(window), receiver.id, 0, 0, DWORD(kLimit)};
    std::vector<std::byte> bytes(sizeof(query) + (text.size() + 1) * sizeof(wchar_t));
    memcpy(bytes.data(), &query, sizeof(query));
    memcpy(bytes.data() + sizeof(query), text.c_str(), bytes.size() - sizeof(query));
    COPYDATASTRUCT data{kQueryW, DWORD(bytes.size()), bytes.data()};
    if (SendMessageTimeoutW(server, WM_COPYDATA, WPARAM(window), LPARAM(&data), SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 200, &ok) && ok) {
        const auto deadline = GetTickCount64() + 800;
        while (!receiver.reply && !cancelled() && GetTickCount64() < deadline) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_SENDMESSAGE);
            MSG msg{};
            PeekMessageW(&msg, window, 0, 0, PM_NOREMOVE); // dispatch synchronous WM_COPYDATA
        }
    }
    DestroyWindow(window);
    return receiver.reply ? std::move(*receiver.reply) : Reply{};
}
} // namespace vitro::filesearch
