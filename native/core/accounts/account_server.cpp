#include "accounts/account_server.h"

#include "product.g.h"
#include "log.h"
#include "shell/pipe_io.h"
#include "shell/process_integrity.h"
#include "utf8_util.h"

namespace vitro::accounts {

namespace {
constexpr DWORD kBuffer = 64 * 1024;
constexpr DWORD kWriteTimeoutMs = 5000;
constexpr size_t kMaxRequestBytes = 256 * 1024;
constexpr size_t kMaxReplyBytes = 8 * 1024 * 1024;

std::string Reply(const wchar_t* op, std::wstring_view message = {})
{
    JsonObject o;
    SetStr(o, L"op", op);
    if (!message.empty())
        SetStr(o, L"message", message);
    return ToUtf8(o);
}

std::string Ok(const wchar_t* key = nullptr, std::wstring_view value = {})
{
    JsonObject o;
    SetStr(o, L"op", L"ok");
    if (key)
        SetStr(o, key, value);
    return ToUtf8(o);
}

std::string FromFail(const Fail& f) { return f.kind == FailKind::None ? Ok() : Reply(L"error", f.message); }

template<class T> std::string FromResult(const Result<T>& r, const wchar_t* key) { return r ? Ok(key, *r.value) : Reply(L"error", r.fail.message); }

struct ScopedEvent {
    HANDLE handle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~ScopedEvent()
    {
        if (handle)
            CloseHandle(handle);
    }
    ScopedEvent() = default;
    ScopedEvent(const ScopedEvent&) = delete;
    ScopedEvent& operator=(const ScopedEvent&) = delete;
};
} // namespace

struct AccountServer::Shared {
    std::shared_ptr<AccountService> service;
    HANDLE quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~Shared()
    {
        if (quit)
            CloseHandle(quit);
    }
    void Run();
    void Serve(HANDLE pipe);
};

std::wstring AccountsPipeName()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return std::wstring(product::kPipePrefix) + L"Accounts." + std::to_wstring(session);
}

std::string HandleAccountRequest(AccountService& service, const std::string& request)
{
    const JsonObject o = ParseObject(request);
    if (!o)
        return Reply(L"error", L"request is not a JSON object");
    const std::wstring op = Str(o, L"op");
    if (op == L"state")
        return ToUtf8(service.State());
    if (op == L"refresh") {
        service.Refresh(false);
        return Ok();
    }
    if (op == L"claude-login-start")
        return FromResult(service.ClaudeLoginStart(), L"url");
    if (op == L"claude-login-cancel") {
        service.ClaudeLoginCancel();
        return Ok();
    }
    if (op == L"claude-login-complete")
        return FromResult(service.ClaudeLoginComplete(Str(o, L"code")), L"label");
    if (op == L"claude-import")
        return FromResult(service.ClaudeImport(), L"label");
    if (op == L"claude-switch")
        return FromFail(service.ClaudeSwitch(Str(o, L"id")));
    if (op == L"switch-apply")
        return FromFail(service.ApplySuggestion());
    if (op == L"switch-dismiss") {
        service.DismissSuggestion();
        return Ok();
    }
    if (op == L"codex-import")
        return FromResult(service.CodexImport(), L"label");
    if (op == L"codex-switch")
        return FromFail(service.CodexSwitch(Str(o, L"id")));
    if (op == L"codex-login-new")
        return FromFail(service.CodexLoginNew());
    if (op == L"antigravity-import")
        return FromResult(service.AntigravityImport(), L"label");
    if (op == L"antigravity-switch")
        return FromFail(service.AntigravitySwitch(Str(o, L"id")));
    if (op == L"antigravity-login-new")
        return FromFail(service.AntigravityLoginNew());
    if (op == L"account-life")
        return FromFail(service.EditLife(o));
    if (op == L"account-update") {
        const double expires = Num(o, L"expires").value_or(0);
        return FromFail(service.Update(Str(o, L"service"), Str(o, L"id"), Str(o, L"label"), Str(o, L"notes"), int64_t(expires)));
    }
    if (op == L"account-remove")
        return FromFail(service.Remove(Str(o, L"service"), Str(o, L"id")));
    if (op == L"options") {
        const JsonObject in = Obj(o, L"options");
        if (!in)
            return Reply(L"error", L"options missing");
        AccountOptions next;
        const std::wstring mode = Str(in, L"mode");
        next.mode = mode == L"auto" ? SwitchMode::Auto : mode == L"manual" ? SwitchMode::Manual : SwitchMode::Semi;
        next.fiveHour = Num(in, L"fiveHour").value_or(0);
        next.sevenDay = Num(in, L"sevenDay").value_or(0);
        next.pollSecs = int(Num(in, L"pollSecs").value_or(0));
        next.claudeProxy = Str(in, L"claudeProxy");
        next.claudeProxyUrl = Str(in, L"claudeProxyUrl");
        next.codexProxy = Str(in, L"codexProxy");
        next.codexProxyUrl = Str(in, L"codexProxyUrl");
        if (const auto proxy = Str(in, L"antigravityProxy"); !proxy.empty()) // absent: the system proxy
            next.antigravityProxy = proxy;
        next.antigravityProxyUrl = Str(in, L"antigravityProxyUrl");
        return FromFail(service.SetOptions(next));
    }
    if (op == L"vault-list") {
        JsonObject r = service.VaultList(Str(o, L"query"), Str(o, L"filter"));
        return ToUtf8(r);
    }
    if (op == L"vault-get") {
        const auto e = service.VaultGet(Str(o, L"id"));
        if (!e)
            return Reply(L"error", e.fail.message);
        JsonObject r;
        SetStr(r, L"op", L"ok");
        r.SetNamedValue(L"entry", *e.value);
        return ToUtf8(r);
    }
    if (op == L"vault-put") {
        const JsonObject entry = Obj(o, L"entry");
        return entry ? FromResult(service.VaultPut(entry), L"id") : Reply(L"error", L"entry missing");
    }
    if (op == L"vault-links")
        return FromFail(service.SetVaultLinks(o));
    if (op == L"vault-favorite") {
        const auto flag = o.TryLookup(L"favorite");
        if (!flag || flag.ValueType() != winrt::Windows::Data::Json::JsonValueType::Boolean)
            return Reply(L"error", L"favorite missing");
        return FromFail(service.VaultFavorite(Str(o, L"id"), flag.GetBoolean()));
    }
    if (op == L"vault-delete")
        return FromFail(service.VaultDelete(Str(o, L"id")));
    if (op == L"vault-copy")
        return FromFail(service.VaultCopy(Str(o, L"id"), Str(o, L"what")));
    if (op == L"password-generate") {
        auto flag = [&](const wchar_t* key, bool fallback) {
            const auto v = o.TryLookup(key);
            return v && v.ValueType() == winrt::Windows::Data::Json::JsonValueType::Boolean ? v.GetBoolean() : fallback;
        };
        PasswordRecipe r;
        r.length = int(Num(o, L"length").value_or(r.length));
        r.lower = flag(L"lower", true);
        r.upper = flag(L"upper", true);
        r.digits = flag(L"digits", true);
        r.symbols = flag(L"symbols", true);
        r.avoidAmbiguous = flag(L"avoidAmbiguous", true);
        const std::wstring password = GeneratePassword(r);
        return password.empty() ? Reply(L"error", L"Choose at least one kind of character.") : Ok(L"password", password);
    }
    if (op == L"export")
        return FromFail(service.Export(Str(o, L"path"), Str(o, L"password"), unsigned(Num(o, L"scope").value_or(0))));
    if (op == L"import") {
        const auto n = service.Import(Str(o, L"path"), Str(o, L"password"), unsigned(Num(o, L"scope").value_or(15)));
        if (!n)
            return Reply(n.fail.kind == FailKind::Auth ? L"wrong-password" : L"error", n.fail.message);
        if (n.value->needsPassword)
            return Reply(L"password-required");
        JsonObject r;
        SetStr(r, L"op", L"ok");
        SetStr(r, L"format", n.value->format);
        SetNum(r, L"vaultAdded", n.value->vaultAdded);
        SetNum(r, L"vaultUpdated", n.value->vaultUpdated);
        SetNum(r, L"claude", n.value->claude);
        SetNum(r, L"codex", n.value->codex);
        SetNum(r, L"antigravity", n.value->antigravity);
        r.SetNamedValue(L"options", JsonValue::CreateBooleanValue(n.value->options));
        return ToUtf8(r);
    }
    return Reply(L"error", L"unknown op");
}

AccountServer::AccountServer(std::shared_ptr<AccountService> service) : shared_(std::make_shared<Shared>())
{
    shared_->service = std::move(service);
    std::thread([shared = shared_] { shared->Run(); }).detach();
}

AccountServer::~AccountServer()
{
    // The thread ends at its next wait; a command on the network finishes first, holding `shared_`.
    if (shared_->quit)
        SetEvent(shared_->quit);
}

void AccountServer::Shared::Run()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    KernelObjectSecurity security = KernelObjectSecurity::CreateSameUserPipe();
    if (!security.Valid() || !quit) {
        Log(L"accounts: no pipe security descriptor (%lu)", GetLastError());
        winrt::uninit_apartment();
        return;
    }
    ScopedEvent connected;
    const std::wstring name = AccountsPipeName();
    HANDLE pipe = INVALID_HANDLE_VALUE;
    while (WaitForSingleObject(quit, 0) == WAIT_TIMEOUT) {
        if (pipe == INVALID_HANDLE_VALUE) {
            pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                    PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kBuffer, kBuffer, 0, security.Get());
            if (pipe == INVALID_HANDLE_VALUE) {
                Log(L"accounts: CreateNamedPipe failed (%lu)", GetLastError());
                if (WaitForSingleObject(quit, 5000) != WAIT_TIMEOUT)
                    break;
                continue;
            }
        }
        OVERLAPPED ov{};
        ov.hEvent = connected.handle;
        const PipeConnectResult conn = ConnectPipeOverlapped(pipe, ov, quit);
        if (conn == PipeConnectResult::Cancelled)
            break;
        if (conn == PipeConnectResult::ClientClosedEarly)
            continue;
        if (conn == PipeConnectResult::Error) {
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
            continue;
        }
        Serve(pipe);
    }
    if (pipe != INVALID_HANDLE_VALUE)
        CloseHandle(pipe);
    winrt::uninit_apartment();
}

void AccountServer::Shared::Serve(HANDLE pipe)
{
    PipeDisconnectGuard disconnect{pipe};
    ScopedEvent event;
    if (!event.handle)
        return;
    OVERLAPPED ov{};
    ov.hEvent = event.handle;
    for (;;) {
        std::string message;
        bool disconnected = false;
        if (!ReadPipeMessageOverlappedTimed(pipe, ov, quit, INFINITE, kBuffer, kMaxRequestBytes, message, disconnected))
            return;
        std::string reply;
        try {
            reply = HandleAccountRequest(*service, message);
        } catch (const winrt::hresult_error& e) {
            Log(L"accounts: request failed (%08x)", unsigned(e.code().value));
            reply = Reply(L"error", L"request failed");
        }
        if (!WritePipeMessageOverlappedTimed(pipe, ov, quit, kWriteTimeoutMs, kMaxReplyBytes, reply))
            return;
    }
}

} // namespace vitro::accounts
