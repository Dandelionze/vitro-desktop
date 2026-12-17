#include "accounts/codex_auth.h"

#include "utf8_util.h"

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>

#include <algorithm>
#include <vector>

namespace vitro::accounts::codex {
namespace fs = std::filesystem;

namespace {
constexpr wchar_t kUsageUrl[] = L"https://chatgpt.com/backend-api/wham/usage";
constexpr wchar_t kIssuer[] = L"https://auth.openai.com";
constexpr wchar_t kClientId[] = L"app_EMoamEEZ73f0CkXaXp7hrann"; // tokens.oauth_provenance.client_id wins
constexpr wchar_t kAgent[] = L"codex_cli_rs";
constexpr wchar_t kAuthClaim[] = L"https://api.openai.com/auth";

JsonObject JwtPayload(std::wstring_view jwt)
{
    const size_t a = jwt.find(L'.');
    const size_t b = a == jwt.npos ? jwt.npos : jwt.find(L'.', a + 1);
    if (b == jwt.npos)
        return nullptr;
    const auto bytes = Base64UrlDecode(WideToUtf8(jwt.substr(a + 1, b - a - 1)));
    return bytes ? ParseObject(*bytes) : nullptr;
}

std::optional<QuotaWindow> Window(const JsonObject& limits, const wchar_t* key)
{
    const JsonObject w = Obj(limits, key);
    const auto used = Num(w, L"used_percent");
    if (!used)
        return std::nullopt;
    return QuotaWindow{*used, int64_t(Num(w, L"reset_at").value_or(0)) * 1000};
}

std::wstring Env(const wchar_t* name)
{
    wchar_t buffer[32768];
    const DWORD n = GetEnvironmentVariableW(name, buffer, DWORD(std::size(buffer)));
    return n && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
}

Fail HttpFail(const HttpResponse& r, const wchar_t* what)
{
    if (!r.status)
        return Failure(FailKind::Http, std::wstring(what) + L": " + r.error);
    return Failure(FailKind::Http, std::wstring(what) + L" " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
}

// Processes ------------------------------------------------------------------------------------

enum class Role { Other, Main, Server, Package };

// ...\WindowsApps\OpenAI.Codex_<version>_<arch>__<publisher>\app\{ChatGPT.exe|Codex.exe|resources\codex.exe}
Role RoleOf(std::wstring path, std::wstring* family = nullptr)
{
    for (auto& c : path)
        c = wchar_t(towlower(c));
    constexpr std::wstring_view kRoot = L"\\windowsapps\\openai.codex_";
    const size_t at = path.find(kRoot);
    if (at == path.npos)
        return Role::Other;
    const size_t folderEnd = path.find(L'\\', at + kRoot.size());
    if (folderEnd == path.npos || path.compare(folderEnd, 5, L"\\app\\") != 0)
        return Role::Other;
    if (family) {
        const std::wstring folder = path.substr(at + 13, folderEnd - at - 13); // openai.codex_...
        if (const size_t publisher = folder.rfind(L"__"); publisher != folder.npos)
            *family = L"OpenAI.Codex_" + folder.substr(publisher + 2);
    }
    const std::wstring rest = path.substr(folderEnd + 5);
    if (rest == L"chatgpt.exe" || rest == L"codex.exe")
        return Role::Main;
    if (rest == L"resources\\codex.exe")
        return Role::Server;
    return Role::Package;
}

struct Proc {
    DWORD pid;
    Role role;
};

std::wstring g_family; // the package family last seen running (worker thread only)

std::vector<Proc> PackageProcesses()
{
    std::vector<Proc> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return out;
    PROCESSENTRY32W e{sizeof(e)};
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!p)
            continue;
        wchar_t path[MAX_PATH * 4];
        DWORD len = DWORD(std::size(path));
        if (QueryFullProcessImageNameW(p, 0, path, &len)) {
            std::wstring family;
            if (const Role role = RoleOf(std::wstring(path, len), &family); role != Role::Other) {
                out.push_back({e.th32ProcessID, role});
                if (!family.empty())
                    g_family = family;
            }
        }
        CloseHandle(p);
    }
    CloseHandle(snap);
    return out;
}

size_t Count(const std::vector<Proc>& procs, std::initializer_list<Role> roles)
{
    size_t n = 0;
    for (const Proc& p : procs)
        for (Role r : roles)
            n += p.role == r;
    return n;
}

BOOL CALLBACK CloseWindowsOf(HWND hwnd, LPARAM param)
{
    const auto& pids = *reinterpret_cast<const std::vector<DWORD>*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (GetWindow(hwnd, GW_OWNER) == nullptr && std::find(pids.begin(), pids.end(), pid) != pids.end())
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return TRUE;
}

std::wstring FindFamily()
{
    if (!g_family.empty())
        return g_family;
    try {
        winrt::Windows::Management::Deployment::PackageManager manager;
        for (const auto& package : manager.FindPackagesForUser(L""))
            if (package.Id().Name() == L"OpenAI.Codex")
                return std::wstring(package.Id().FamilyName());
    } catch (const winrt::hresult_error&) {
    }
    return {};
}
} // namespace

Result<Identity> IdentityOf(const JsonObject& auth)
{
    const JsonObject tokens = Obj(auth, L"tokens");
    if (!tokens)
        return Failure(FailKind::Invalid, L"Codex is not signed in with a ChatGPT account (API keys are not supported).");
    const JsonObject claims = JwtPayload(Str(tokens, L"id_token"));
    if (!claims)
        return Failure(FailKind::Invalid, L"Codex sign-in has no readable id_token.");
    const JsonObject claim = Obj(claims, kAuthClaim);
    std::wstring user = Str(claim, L"chatgpt_user_id");
    if (user.empty())
        user = Str(claim, L"user_id");
    if (user.empty())
        user = Str(claims, L"sub");
    if (user.empty())
        return Failure(FailKind::Invalid, L"Codex sign-in has no user id.");
    std::wstring account = Str(tokens, L"account_id");
    if (account.empty())
        account = Str(claim, L"chatgpt_account_id");
    Identity id;
    id.key = user + L":" + account;
    id.email = Str(claims, L"email");
    id.plan = Str(claim, L"chatgpt_plan_type");
    id.subscriptionUntil = ParseRfc3339(Str(claim, L"chatgpt_subscription_active_until")).value_or(0);
    return id;
}

int64_t AccessExpiresAt(const JsonObject& auth)
{
    const JsonObject claims = JwtPayload(Str(Obj(auth, L"tokens"), L"access_token"));
    return int64_t(Num(claims, L"exp").value_or(0)) * 1000;
}

std::wstring RefreshToken(const JsonObject& auth) { return Str(Obj(auth, L"tokens"), L"refresh_token"); }

Result<Quota> ParseUsage(std::string_view body)
{
    const JsonObject root = ParseObject(body);
    if (!root)
        return Failure(FailKind::Invalid, L"usage response is not JSON");
    const JsonObject limits = Obj(root, L"rate_limit");
    return Quota{Window(limits, L"primary_window"), Window(limits, L"secondary_window")};
}

Result<JsonObject> ApplyRefresh(const JsonObject& auth, const JsonObject& response, int64_t now)
{
    JsonObject next = Clone(auth);
    JsonObject tokens = Obj(next, L"tokens");
    if (!tokens)
        return Failure(FailKind::Invalid, L"auth.json has no tokens");
    bool access = false;
    for (const wchar_t* k : {L"id_token", L"access_token", L"refresh_token"}) {
        if (const auto v = Str(response, k); !v.empty()) {
            SetStr(tokens, k, v);
            access |= std::wstring_view(k) == L"access_token";
        }
    }
    if (!access)
        return Failure(FailKind::Http, L"Codex token response has no access_token");
    SetStr(next, L"last_refresh", FormatRfc3339(now));
    return next;
}

fs::path AuthPath()
{
    if (const std::wstring home = Env(L"CODEX_HOME"); !home.empty())
        return fs::path(home) / L"auth.json";
    return fs::path(Env(L"USERPROFILE")) / L".codex" / L"auth.json";
}

Result<JsonObject> ReadAuth()
{
    std::string bytes;
    bool exists = false;
    if (!ReadFileBytes(AuthPath(), bytes, exists))
        return Failure(FailKind::Invalid, L"cannot read Codex auth.json");
    if (!exists)
        return JsonObject{nullptr};
    JsonObject auth = ParseObject(bytes);
    if (!auth)
        return Failure(FailKind::Invalid, L"Codex auth.json is not valid JSON");
    return auth;
}

Fail WriteAuth(const JsonObject& auth)
{
    const fs::path path = AuthPath();
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (!WriteFileAtomic(path, ToUtf8(auth)))
        return Failure(FailKind::Invalid, L"cannot write Codex auth.json (" + std::to_wstring(GetLastError()) + L")");
    return {};
}

Fail RemoveAuth()
{
    if (!DeleteFileW(AuthPath().c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
        return Failure(FailKind::Invalid, L"cannot remove Codex auth.json (" + std::to_wstring(GetLastError()) + L")");
    return {};
}

Result<Quota> Client::FetchUsage(const JsonObject& auth) const
{
    const JsonObject tokens = Obj(auth, L"tokens");
    const std::wstring access = Str(tokens, L"access_token");
    if (access.empty())
        return Failure(FailKind::Auth, L"no access token");
    HttpHeaders headers{{L"Authorization", L"Bearer " + access}, {L"User-Agent", kAgent}};
    if (const auto account = Str(tokens, L"account_id"); !account.empty())
        headers.push_back({L"ChatGPT-Account-Id", account});
    const HttpResponse r = HttpSend(proxy_, L"GET", kUsageUrl, headers);
    if (r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"Codex usage " + std::to_wstring(r.status));
    if (r.status / 100 != 2)
        return HttpFail(r, L"Codex usage");
    return ParseUsage(r.body);
}

Result<JsonObject> Client::Refresh(const JsonObject& auth) const
{
    const JsonObject tokens = Obj(auth, L"tokens");
    const std::wstring rt = Str(tokens, L"refresh_token");
    if (rt.empty())
        return Failure(FailKind::Auth, L"no refresh token");
    const JsonObject provenance = Obj(tokens, L"oauth_provenance");
    std::wstring issuer = Str(provenance, L"issuer"), client = Str(provenance, L"client_id");
    if (issuer.empty())
        issuer = kIssuer;
    while (issuer.ends_with(L'/'))
        issuer.pop_back();
    if (client.empty())
        client = kClientId;
    JsonObject body;
    SetStr(body, L"client_id", client);
    SetStr(body, L"grant_type", L"refresh_token");
    SetStr(body, L"refresh_token", rt);
    SetStr(body, L"scope", L"openid profile email");
    const HttpResponse r = HttpSend(proxy_, L"POST", issuer + L"/oauth/token", {{L"User-Agent", kAgent}}, ToUtf8(body));
    if (r.status == 400 || r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"Codex refresh refused " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
    if (r.status / 100 != 2)
        return HttpFail(r, L"Codex refresh");
    const JsonObject response = ParseObject(r.body);
    if (!response)
        return Failure(FailKind::Http, L"Codex refresh response is not JSON");
    return ApplyRefresh(auth, response, NowMs());
}

bool AppRunning() { return Count(PackageProcesses(), {Role::Main}) > 0; }

Fail QuitApp(bool& wasRunning)
{
    auto procs = PackageProcesses();
    wasRunning = Count(procs, {Role::Main}) > 0;
    if (procs.empty())
        return {};
    std::vector<DWORD> mains;
    for (const Proc& p : procs)
        if (p.role == Role::Main)
            mains.push_back(p.pid);
    EnumWindows(CloseWindowsOf, reinterpret_cast<LPARAM>(&mains));
    for (int i = 0; i < 17 && Count(PackageProcesses(), {Role::Main}); ++i)
        Sleep(300);
    procs = PackageProcesses();
    if (!procs.empty()) {
        for (const Proc& p : procs) {
            if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p.pid)) {
                TerminateProcess(h, 1);
                CloseHandle(h);
            }
        }
        Sleep(1000);
    }
    if (Count(PackageProcesses(), {Role::Main, Role::Server}))
        return Failure(FailKind::Invalid, L"The Codex app is still running.");
    return {};
}

Fail LaunchApp()
{
    const std::wstring family = FindFamily();
    if (family.empty())
        return Failure(FailKind::Invalid, L"The Codex app is not installed.");
    const std::wstring target = L"shell:AppsFolder\\" + family + L"!App";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        return Failure(FailKind::Invalid, L"Could not start the Codex app.");
    return {};
}

} // namespace vitro::accounts::codex
