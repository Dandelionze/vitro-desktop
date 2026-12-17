// Blocking HTTPS requests for the account service's worker thread (dev_docs/06), over WinHTTP.
#pragma once

#include <windows.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vitro {

struct HttpProxy {
    enum class Mode { Direct, System, Named };
    Mode mode = Mode::Direct;
    std::wstring server; // Named: "host:port"
    std::wstring user, password;
    std::wstring bypass; // NO_PROXY, as WinHTTP's bypass list
    // How it shows in the account book: credentials left out.
    std::wstring Label() const;
};

// NO_PROXY (comma-separated) as WinHTTP's bypass list: CIDR ranges and IPv6 addresses, which WinHTTP refuses,
// are left out, and ".example" becomes "*.example".
std::wstring BypassList(std::wstring_view noProxy);
// `url`: http://[user:pass@]host[:port][/]. SOCKS proxies are refused: WinHTTP has none.
bool ParseProxyUrl(std::wstring_view url, HttpProxy& out, std::wstring& error);

struct HttpResponse {
    DWORD status = 0; // 0: no response (see error)
    std::string body;
    std::wstring error;
};

using HttpHeaders = std::vector<std::pair<std::wstring, std::wstring>>;

// `body` non-empty: sent as application/json. Answers within `timeoutMs` for each step.
HttpResponse HttpSend(const HttpProxy& proxy, const wchar_t* method, const std::wstring& url, const HttpHeaders& headers, const std::string& body = {},
                      DWORD timeoutMs = 30000);

} // namespace vitro
