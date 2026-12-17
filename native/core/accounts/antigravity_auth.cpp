#include "accounts/antigravity_auth.h"

#include "accounts/account_store.h"

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <wincred.h>

#include <algorithm>
#include <vector>

namespace vitro::accounts::antigravity {
namespace fs = std::filesystem;

namespace {
constexpr wchar_t kTarget[] = L"gemini:antigravity-unified";
constexpr wchar_t kTargetUser[] = L"antigravity-unified";
constexpr wchar_t kTokenUrl[] = L"https://oauth2.googleapis.com/token";
constexpr wchar_t kQuotaUrl[] = L"https://daily-cloudcode-pa.googleapis.com/v1internal:retrieveUserQuotaSummary";
constexpr wchar_t kAgent[] = L"antigravity/hub/2.40.0 (aidev_client; os_type=windows; arch=amd64)";

// OAuth client credentials are omitted from the public source snapshot.
// Provide them via VITRO_ANTIGRAVITY_OAUTH_CLIENT_ID and VITRO_ANTIGRAVITY_OAUTH_CLIENT_SECRET when needed.
struct OAuthClient {
    std::wstring id;
    std::wstring secret;
};

std::wstring ReadEnv(const wchar_t* name)
{
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n <= 1)
        return {};
    std::wstring out(n - 1, L'\0');
    GetEnvironmentVariableW(name, out.data(), n);
    return out;
}

std::vector<OAuthClient> ConfiguredClients()
{
    std::vector<OAuthClient> clients;
    std::wstring id = ReadEnv(L"VITRO_ANTIGRAVITY_OAUTH_CLIENT_ID");
    std::wstring secret = ReadEnv(L"VITRO_ANTIGRAVITY_OAUTH_CLIENT_SECRET");
    if (!id.empty() && !secret.empty())
        clients.push_back({std::move(id), std::move(secret)});
    return clients;
}

Fail HttpFail(const HttpResponse& r, const wchar_t* what)
{
    if (!r.status)
        return Failure(FailKind::Http, std::wstring(what) + L": " + r.error);
    return Failure(FailKind::Http, std::wstring(what) + L" " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
}

std::wstring Lower(std::wstring s)
{
    for (auto& c : s)
        c = wchar_t(towlower(c));
    return s;
}

JsonArray ArrayOf(const JsonObject& o, std::wstring_view key)
{
    if (!o)
        return nullptr;
    const auto v = o.TryLookup(winrt::hstring(key));
    return v && v.ValueType() == winrt::Windows::Data::Json::JsonValueType::Array ? v.GetArray() : nullptr;
}

enum class Pool { Other, Gemini, Claude };

Pool PoolOf(const std::wstring& bucket)
{
    const std::wstring id = Lower(bucket);
    if (id.starts_with(L"claude") || id.starts_with(L"gpt"))
        return Pool::Claude;
    if (id.starts_with(L"gemini") && id.find(L"flash") == id.npos && id.find(L"lite") == id.npos && id.find(L"image") == id.npos)
        return Pool::Gemini;
    return Pool::Other;
}

// Processes ------------------------------------------------------------------------------------

std::wstring Env(const wchar_t* name)
{
    wchar_t buffer[32768];
    const DWORD n = GetEnvironmentVariableW(name, buffer, DWORD(std::size(buffer)));
    return n && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
}

struct Proc {
    DWORD pid;
    fs::path path;
};

std::vector<Proc> AllProcesses()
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
        if (QueryFullProcessImageNameW(p, 0, path, &len))
            out.push_back({e.th32ProcessID, fs::path(std::wstring(path, len))});
        CloseHandle(p);
    }
    CloseHandle(snap);
    return out;
}

// The desktop app's own folder is named "antigravity"; Antigravity IDE's is "Antigravity IDE".
bool IsAppExe(const fs::path& exe)
{
    return Lower(exe.filename().wstring()) == L"antigravity.exe" && Lower(exe.parent_path().filename().wstring()) == L"antigravity";
}

struct AppProcs {
    std::vector<DWORD> mains, all;
};

AppProcs ProcessesIn(const fs::path& folder)
{
    AppProcs out;
    if (folder.empty())
        return out;
    std::wstring prefix = Lower(folder.wstring());
    if (!prefix.ends_with(L'\\'))
        prefix += L'\\';
    for (const Proc& p : AllProcesses()) {
        if (!Lower(p.path.wstring()).starts_with(prefix))
            continue;
        out.all.push_back(p.pid);
        if (IsAppExe(p.path))
            out.mains.push_back(p.pid);
    }
    return out;
}

// Waits up to `ms` in all for the processes to end.
void WaitForExit(const std::vector<DWORD>& pids, DWORD ms)
{
    const ULONGLONG deadline = GetTickCount64() + ms;
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (!h)
            continue;
        const ULONGLONG now = GetTickCount64();
        WaitForSingleObject(h, now < deadline ? DWORD(deadline - now) : 0);
        CloseHandle(h);
    }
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
} // namespace

Result<Identity> IdentityOf(const JsonObject& credential)
{
    const std::wstring email = Str(credential, L"id_token_email");
    const std::wstring key = MailKey(email);
    if (key.empty())
        return Failure(FailKind::Invalid, L"The Antigravity sign-in has no email address.");
    return Identity{key, email};
}

int64_t AccessExpiresAt(const JsonObject& credential) { return ParseRfc3339(Str(Obj(credential, L"token"), L"expiry")).value_or(0); }

std::wstring RefreshToken(const JsonObject& credential) { return Str(Obj(credential, L"token"), L"refresh_token"); }

Result<Quota> ParseQuotaSummary(std::string_view body)
{
    const JsonObject root = ParseObject(body);
    if (!root)
        return Failure(FailKind::Invalid, L"quota response is not JSON");
    std::optional<QuotaWindow> gemini, claude;
    double geminiLeft = 2, claudeLeft = 2;
    const JsonArray groups = ArrayOf(root, L"groups");
    if (groups) {
        for (const auto& g : groups) {
            if (g.ValueType() != winrt::Windows::Data::Json::JsonValueType::Object)
                continue;
            const JsonArray buckets = ArrayOf(g.GetObject(), L"buckets");
            if (!buckets)
                continue;
            for (const auto& b : buckets) {
                if (b.ValueType() != winrt::Windows::Data::Json::JsonValueType::Object)
                    continue;
                const JsonObject bucket = b.GetObject();
                const Pool pool = PoolOf(Str(bucket, L"bucketId"));
                if (pool == Pool::Other)
                    continue;
                const auto reset = ParseRfc3339(Str(bucket, L"resetTime"));
                // proto3 JSON leaves out zero: a spent bucket has only its reset time.
                const auto fraction = Num(bucket, L"remainingFraction");
                if (!fraction && !reset)
                    continue;
                const double left = std::clamp(fraction.value_or(0), 0.0, 1.0);
                auto& best = pool == Pool::Gemini ? geminiLeft : claudeLeft;
                auto& window = pool == Pool::Gemini ? gemini : claude;
                if (left < best || (left == best && window && reset && (!window->resetsAt || *reset < window->resetsAt))) {
                    best = left;
                    window = QuotaWindow{(1 - left) * 100, reset.value_or(0)};
                }
            }
        }
    }
    if (!groups)
        return Failure(FailKind::Invalid, L"quota response has no groups");
    return Quota{gemini, claude};
}

Result<JsonObject> ApplyRefresh(const JsonObject& credential, const JsonObject& response, int64_t now)
{
    const std::wstring access = Str(response, L"access_token");
    if (access.empty())
        return Failure(FailKind::Http, L"Antigravity token response has no access_token");
    JsonObject next = Clone(credential);
    JsonObject token = Obj(next, L"token");
    if (!token)
        return Failure(FailKind::Invalid, L"the Antigravity sign-in has no token");
    SetStr(token, L"access_token", access);
    if (const auto rt = Str(response, L"refresh_token"); !rt.empty())
        SetStr(token, L"refresh_token", rt);
    SetStr(token, L"expiry", FormatRfc3339(now + int64_t(Num(response, L"expires_in").value_or(3599)) * 1000));
    return next;
}

Result<JsonObject> ReadCredential()
{
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(kTarget, CRED_TYPE_GENERIC, 0, &cred)) {
        if (GetLastError() == ERROR_NOT_FOUND)
            return JsonObject{nullptr};
        return Failure(FailKind::Invalid, L"cannot read the Antigravity sign-in (" + std::to_wstring(GetLastError()) + L")");
    }
    const std::string bytes(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
    CredFree(cred);
    JsonObject credential = ParseObject(bytes);
    if (!credential)
        return Failure(FailKind::Invalid, L"the Antigravity sign-in is not valid JSON");
    return credential;
}

Fail WriteCredential(const JsonObject& credential)
{
    std::string bytes = ToUtf8(credential);
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<wchar_t*>(kTarget);
    cred.UserName = const_cast<wchar_t*>(kTargetUser);
    cred.CredentialBlobSize = DWORD(bytes.size());
    cred.CredentialBlob = reinterpret_cast<BYTE*>(bytes.data());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const bool ok = CredWriteW(&cred, 0);
    SecureZeroMemory(bytes.data(), bytes.size());
    if (!ok)
        return Failure(FailKind::Invalid, L"cannot write the Antigravity sign-in (" + std::to_wstring(GetLastError()) + L")");
    return {};
}

Fail RemoveCredential()
{
    if (!CredDeleteW(kTarget, CRED_TYPE_GENERIC, 0) && GetLastError() != ERROR_NOT_FOUND)
        return Failure(FailKind::Invalid, L"cannot remove the Antigravity sign-in (" + std::to_wstring(GetLastError()) + L")");
    return {};
}

Result<Quota> Client::FetchQuota(const JsonObject& credential) const
{
    const std::wstring access = Str(Obj(credential, L"token"), L"access_token");
    if (access.empty())
        return Failure(FailKind::Auth, L"no access token");
    const HttpResponse r = HttpSend(proxy_, L"POST", kQuotaUrl, {{L"Authorization", L"Bearer " + access}, {L"User-Agent", kAgent}}, "{}");
    if (r.status == 401 || r.status == 403)
        return Failure(FailKind::Auth, L"Antigravity quota " + std::to_wstring(r.status));
    if (r.status / 100 != 2)
        return HttpFail(r, L"Antigravity quota");
    return ParseQuotaSummary(r.body);
}

Result<JsonObject> Client::Refresh(const JsonObject& credential) const
{
    const std::wstring rt = RefreshToken(credential);
    if (rt.empty())
        return Failure(FailKind::Auth, L"no refresh token");
    const std::vector<OAuthClient> clients = ConfiguredClients();
    for (const OAuthClient& client : clients) {
        JsonObject body;
        SetStr(body, L"client_id", client.id);
        SetStr(body, L"client_secret", client.secret);
        SetStr(body, L"grant_type", L"refresh_token");
        SetStr(body, L"refresh_token", rt);
        const HttpResponse r = HttpSend(proxy_, L"POST", kTokenUrl, {{L"User-Agent", kAgent}}, ToUtf8(body));
        if (r.status / 100 == 2) {
            const JsonObject response = ParseObject(r.body);
            if (!response)
                return Failure(FailKind::Http, L"Antigravity refresh response is not JSON");
            return ApplyRefresh(credential, response, NowMs());
        }
        // Another client's sign-in: try the next. invalid_grant: revoked or expired, sign in again.
        if (r.body.find("unauthorized_client") != std::string::npos || r.body.find("invalid_client") != std::string::npos)
            continue;
        if (r.status == 400 || r.status == 401 || r.status == 403)
            return Failure(FailKind::Auth, L"Antigravity refresh refused " + std::to_wstring(r.status) + L": " + Excerpt(r.body));
        return HttpFail(r, L"Antigravity refresh");
    }
    return Failure(FailKind::Http, L"No known Antigravity OAuth client accepts this sign-in.");
}

fs::path AppFolder()
{
    for (const Proc& p : AllProcesses())
        if (IsAppExe(p.path))
            return p.path.parent_path();
    const std::wstring local = Env(L"LOCALAPPDATA");
    if (local.empty())
        return {};
    const fs::path folder = fs::path(local) / L"Programs" / L"antigravity";
    std::error_code ec;
    return fs::exists(folder / L"Antigravity.exe", ec) ? folder : fs::path();
}

bool AppRunning() { return !ProcessesIn(AppFolder()).mains.empty(); }

Fail QuitApp(bool& wasRunning)
{
    const fs::path folder = AppFolder();
    auto procs = ProcessesIn(folder);
    wasRunning = !procs.mains.empty();
    if (procs.all.empty())
        return {};
    EnumWindows(CloseWindowsOf, reinterpret_cast<LPARAM>(&procs.mains));
    WaitForExit(procs.mains, 5000);
    procs = ProcessesIn(folder);
    if (!procs.all.empty()) {
        for (DWORD pid : procs.all) {
            if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
                TerminateProcess(h, 1);
                CloseHandle(h);
            }
        }
        WaitForExit(procs.all, 2000);
    }
    if (!ProcessesIn(folder).all.empty())
        return Failure(FailKind::Invalid, L"The Antigravity app is still running.");
    return {};
}

Fail LaunchApp()
{
    const fs::path folder = AppFolder();
    if (folder.empty())
        return Failure(FailKind::Invalid, L"The Antigravity app is not installed.");
    const fs::path exe = folder / L"Antigravity.exe";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, folder.c_str(), SW_SHOWNORMAL)) <= 32)
        return Failure(FailKind::Invalid, L"Could not start the Antigravity app.");
    return {};
}

} // namespace vitro::accounts::antigravity
