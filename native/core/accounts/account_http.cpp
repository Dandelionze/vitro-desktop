#include "accounts/account_http.h"

#include <winhttp.h>

#include <memory>

namespace vitro {
namespace {
struct InternetCloser {
    void operator()(HINTERNET h) const
    {
        if (h)
            WinHttpCloseHandle(h);
    }
};
using Internet = std::unique_ptr<void, InternetCloser>;

std::wstring SystemError(const wchar_t* step)
{
    const DWORD code = GetLastError();
    return std::wstring(step) + L" failed (" + std::to_wstring(code) + L")";
}
} // namespace

std::wstring HttpProxy::Label() const
{
    switch (mode) {
    case Mode::System: return L"system";
    case Mode::Named: return L"http://" + server;
    default: return L"";
    }
}

std::wstring BypassList(std::wstring_view noProxy)
{
    std::wstring out;
    while (!noProxy.empty()) {
        const size_t end = std::min(noProxy.find_first_of(L",;"), noProxy.size());
        std::wstring entry(noProxy.substr(0, end));
        noProxy.remove_prefix(std::min(end + 1, noProxy.size()));
        std::erase_if(entry, [](wchar_t c) { return iswspace(c) != 0; });
        if (entry.empty() || entry.find(L'/') != entry.npos || entry.find(L':') != entry.npos)
            continue;
        if (entry.front() == L'.')
            entry.insert(0, 1, L'*');
        out += (out.empty() ? L"" : L";") + entry;
    }
    return out;
}

bool ParseProxyUrl(std::wstring_view url, HttpProxy& out, std::wstring& error)
{
    while (!url.empty() && iswspace(url.front()))
        url.remove_prefix(1);
    while (!url.empty() && iswspace(url.back()))
        url.remove_suffix(1);
    if (url.empty()) {
        error = L"empty proxy address";
        return false;
    }
    if (const size_t scheme = url.find(L"://"); scheme != url.npos) {
        const std::wstring_view name = url.substr(0, scheme);
        const bool http = name.size() >= 4 && _wcsnicmp(name.data(), L"http", 4) == 0 && (name.size() == 4 || (name.size() == 5 && towlower(name[4]) == L's'));
        if (!http) {
            error = L"only HTTP proxies are supported";
            return false;
        }
        url.remove_prefix(scheme + 3);
    }
    while (!url.empty() && url.back() == L'/')
        url.remove_suffix(1);
    HttpProxy p;
    p.mode = HttpProxy::Mode::Named;
    if (const size_t at = url.rfind(L'@'); at != url.npos) {
        const std::wstring_view auth = url.substr(0, at);
        const size_t colon = auth.find(L':');
        p.user = std::wstring(auth.substr(0, colon));
        if (colon != auth.npos)
            p.password = std::wstring(auth.substr(colon + 1));
        url.remove_prefix(at + 1);
    }
    if (url.empty() || url.find_first_of(L"/ ") != url.npos) {
        error = L"invalid proxy address";
        return false;
    }
    p.server = std::wstring(url);
    out = std::move(p);
    return true;
}

HttpResponse HttpSend(const HttpProxy& proxy, const wchar_t* method, const std::wstring& url, const HttpHeaders& headers, const std::string& body,
                      DWORD timeoutMs)
{
    HttpResponse r;
    URL_COMPONENTS u{sizeof(u)};
    wchar_t host[256]{}, path[4096]{};
    u.lpszHostName = host;
    u.dwHostNameLength = DWORD(std::size(host));
    u.lpszUrlPath = path;
    u.dwUrlPathLength = DWORD(std::size(path));
    wchar_t extra[4096]{};
    u.lpszExtraInfo = extra;
    u.dwExtraInfoLength = DWORD(std::size(extra));
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) {
        r.error = SystemError(L"WinHttpCrackUrl");
        return r;
    }
    const DWORD access = proxy.mode == HttpProxy::Mode::System ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY :
                         proxy.mode == HttpProxy::Mode::Named  ? WINHTTP_ACCESS_TYPE_NAMED_PROXY :
                                                                 WINHTTP_ACCESS_TYPE_NO_PROXY;
    const wchar_t* named = proxy.mode == HttpProxy::Mode::Named ? proxy.server.c_str() : WINHTTP_NO_PROXY_NAME;
    const wchar_t* bypass = proxy.mode == HttpProxy::Mode::Named && !proxy.bypass.empty() ? proxy.bypass.c_str() : WINHTTP_NO_PROXY_BYPASS;
    std::wstring agent = L"Vitro", head;
    for (const auto& [name, value] : headers) {
        if (_wcsicmp(name.c_str(), L"User-Agent") == 0)
            agent = value;
        else
            head += name + L": " + value + L"\r\n";
    }
    Internet session{WinHttpOpen(agent.c_str(), access, named, bypass, 0)};
    if (!session) {
        r.error = SystemError(L"WinHttpOpen");
        return r;
    }
    const int t = int(timeoutMs);
    WinHttpSetTimeouts(session.get(), t, t, t, t);
    Internet connect{WinHttpConnect(session.get(), host, u.nPort, 0)};
    const std::wstring target = std::wstring(path) + extra;
    Internet request{connect ? WinHttpOpenRequest(connect.get(), method, target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) :
                               nullptr};
    if (!request) {
        r.error = SystemError(L"WinHttpOpenRequest");
        return r;
    }
    if (proxy.mode == HttpProxy::Mode::Named && !proxy.user.empty())
        WinHttpSetCredentials(request.get(), WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, proxy.user.c_str(), proxy.password.c_str(), nullptr);
    if (!body.empty())
        head += L"Content-Type: application/json\r\n";
    head += L"Accept: application/json\r\n";
    if (!WinHttpSendRequest(request.get(), head.c_str(), DWORD(head.size()), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                            DWORD(body.size()), DWORD(body.size()), 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        r.error = SystemError(L"HTTP request");
        return r;
    }
    DWORD size = sizeof(r.status);
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &r.status, &size,
                        WINHTTP_NO_HEADER_INDEX);
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            r.error = SystemError(L"HTTP read");
            r.status = 0;
            return r;
        }
        if (!available)
            break;
        if (r.body.size() + available > 4 * 1024 * 1024) {
            r.error = L"response too large";
            r.status = 0;
            return r;
        }
        const size_t at = r.body.size();
        r.body.resize(at + available);
        DWORD got = 0;
        if (!WinHttpReadData(request.get(), r.body.data() + at, available, &got)) {
            r.error = SystemError(L"HTTP read");
            r.status = 0;
            return r;
        }
        r.body.resize(at + got);
    }
    return r;
}

} // namespace vitro
