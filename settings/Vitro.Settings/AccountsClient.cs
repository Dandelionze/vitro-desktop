using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Vitro.Settings;

// The account book's state as the core sends it (dev_docs/06 §4, "state").
internal sealed record QuotaWindow(double Used, long ResetsAt)
{
    internal string Countdown(long nowMs)
    {
        long seconds = Math.Max(0, (ResetsAt - nowMs + 999) / 1000);
        if (seconds >= 86400) return $"{seconds / 86400}d {seconds / 3600 % 24}h {seconds / 60 % 60}m";
        if (seconds >= 3600) return $"{seconds / 3600}h {seconds / 60 % 60}m";
        return $"{seconds / 60}m {seconds % 60:D2}s";
    }

    // Percent left; null once past its reset (the next check tells).
    internal int? Left(long nowMs) => ResetsAt != 0 && ResetsAt <= nowMs ? null : (int)Math.Round(100 - Used);
}

internal sealed record AccountStatus(QuotaWindow? FiveHour, QuotaWindow? SevenDay, string Error, bool Relogin, long CheckedAt);

internal sealed record BookAccount(
    string Service, string Id, string Label, string Notes, string Email, string Plan, bool Current, AccountStatus Status,
    long ExpiresOverride, long LoginExpiresAt, string SubscriptionCreatedAt, long SubscriptionUntil, IReadOnlyList<LinkedItem> Vault,
    long AddedAt, long BannedAt, string Mailbox, string MailOverride, long MailBannedAt, long LoginUntil, bool Independent, string Access)
{
    internal static string Prefix(string email) => email.Split('@', 2)[0];
    internal string DefaultName => Email.Length > 0 ? Prefix(Email) : Label;
    internal string Provider => ProviderName(Service);
    internal static string ProviderName(string service) => service switch { "claude" => "Claude Code", "antigravity" => "Antigravity", _ => "Codex" };
    // Antigravity's two bars are its Gemini and Claude pools, not time windows.
    internal bool Pools => Service == "antigravity";
    internal bool Archived => BannedAt > 0 || Access is "banned" or "blocked";
    internal bool CanSwitch => !Archived && Access is "available" or "risk" && !Status.Relogin;
    internal bool Matches(string query) =>
        Label.Contains(query, StringComparison.OrdinalIgnoreCase) || Email.Contains(query, StringComparison.OrdinalIgnoreCase) ||
        Mailbox.Contains(query, StringComparison.OrdinalIgnoreCase) || Provider.Contains(query, StringComparison.OrdinalIgnoreCase) ||
        Plan.Contains(query, StringComparison.OrdinalIgnoreCase);

    internal int? DaysAlive(DateTime now)
    {
        if (AddedAt <= 0) return null;
        var end = BannedAt > 0 ? Local(BannedAt) : now;
        return Math.Max(0, (end.Date - Local(AddedAt).Date).Days);
    }

    internal static DateTime Local(long ms) => DateTimeOffset.FromUnixTimeMilliseconds(ms).LocalDateTime;

    // The subscription's next renewal: set by hand, else from Codex's token, else a whole number of months
    // after the Claude subscription began (no service says when it renews).
    internal DateTime? Renews(DateTime now)
    {
        if (ExpiresOverride > 0) return DateTimeOffset.FromUnixTimeMilliseconds(ExpiresOverride).LocalDateTime;
        if (SubscriptionUntil > 0) return DateTimeOffset.FromUnixTimeMilliseconds(SubscriptionUntil).LocalDateTime;
        if (!DateTimeOffset.TryParse(SubscriptionCreatedAt, out var start)) return null;
        var local = start.LocalDateTime;
        for (int months = 1; months < 1200; months++)
        {
            var next = local.AddMonths(months); // always from the start, so the 31st does not drift
            if (next > now) return next;
        }
        return null;
    }
}

// A vault item linked to an account, as its card lists it.
internal sealed record LinkedItem(string Id, string Title, bool HasPassword, bool HasTotp);

internal sealed record SwitchEntry(DateTime At, string Service, string From, string To, string Trigger);

internal sealed record AccountOptions(string Mode, double FiveHour, double SevenDay, int PollSecs,
    string ClaudeProxy, string ClaudeProxyUrl, string CodexProxy, string CodexProxyUrl, string AntigravityProxy, string AntigravityProxyUrl)
{
    internal JsonObject ToJson() => new()
    {
        ["mode"] = Mode,
        ["fiveHour"] = FiveHour,
        ["sevenDay"] = SevenDay,
        ["pollSecs"] = PollSecs,
        ["claudeProxy"] = ClaudeProxy,
        ["claudeProxyUrl"] = ClaudeProxyUrl,
        ["codexProxy"] = CodexProxy,
        ["codexProxyUrl"] = CodexProxyUrl,
        ["antigravityProxy"] = AntigravityProxy,
        ["antigravityProxyUrl"] = AntigravityProxyUrl,
    };
}

internal sealed record ServiceState(IReadOnlyList<BookAccount> Accounts, bool SignedIn, string LiveEmail, AccountStatus Live, string Folder);

internal sealed record AccountsState(
    ServiceState Claude, ServiceState Codex, bool CodexRunning, ServiceState Antigravity, bool AntigravityRunning,
    string? LoginUrl, string? PendingTo, string PendingReason,
    AccountOptions Options, IReadOnlyList<SwitchEntry> History, long LastPoll, bool Checking, string Error)
{
    private static string S(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";
    private static double N(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out double d) ? d : 0;
    private static bool B(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out bool b) && b;

    private static QuotaWindow? Window(JsonNode? quota, string key) =>
        quota?[key] is JsonObject w ? new QuotaWindow(N(w, "used"), (long)N(w, "resetsAt")) : null;

    private static AccountStatus Status(JsonNode? o) =>
        new(Window(o?["quota"], "fiveHour"), Window(o?["quota"], "sevenDay"), S(o, "error"), B(o, "relogin"), (long)N(o, "checkedAt"));

    private static ServiceState Service(JsonNode? o, string service, string folderKey)
    {
        var list = new List<BookAccount>();
        if (o?["accounts"] is JsonArray items)
        {
            foreach (var a in items)
            {
                if (a is not JsonObject) continue;
                list.Add(new BookAccount(service, S(a, "id"), S(a, "label"), S(a, "notes"), S(a, "email"), S(a, "plan"), B(a, "current"), Status(a),
                    (long)N(a, "expiresOverride"), (long)N(a, "loginExpiresAt"), S(a, "subscriptionCreatedAt"), (long)N(a, "subscriptionUntil"),
                    Linked(a["vault"]), (long)N(a, "addedAt"), (long)N(a, "bannedAt"), S(a, "mailbox"), S(a, "mailOverride"),
                    (long)N(a, "mailBannedAt"), (long)N(a, "loginUntil"), S(a, "verification") == "independent",
                    S(a, "access") is { Length: > 0 } access ? access : "available"));
            }
        }
        return new ServiceState(list, B(o, "signedIn"), S(o, "liveEmail"), Status(o?["live"]), S(o, folderKey));
    }

    internal IEnumerable<BookAccount> All => Claude.Accounts.Concat(Codex.Accounts).Concat(Antigravity.Accounts);

    internal IEnumerable<IGrouping<string, BookAccount>> Groups() =>
        All.GroupBy(a => a.Mailbox.Length == 0 ? $"{a.Service}:{a.Id}" : a.Mailbox, StringComparer.OrdinalIgnoreCase);

    internal IEnumerable<BookAccount> Related(VaultItem item) =>
        All.Where(a => item.Links.Contains(new VaultLink(a.Service, a.Id)));

    private static List<LinkedItem> Linked(JsonNode? list)
    {
        var items = new List<LinkedItem>();
        if (list is JsonArray a)
        {
            foreach (var x in a)
                items.Add(new LinkedItem(S(x, "id"), S(x, "title"), B(x, "hasPassword"), B(x, "hasTotp")));
        }
        return items;
    }

    internal static AccountsState? Parse(JsonObject? r)
    {
        if (r == null || S(r, "op") != "state") return null;
        var o = r["options"];
        var options = new AccountOptions(S(o, "mode"), N(o, "fiveHour"), N(o, "sevenDay"), (int)N(o, "pollSecs"),
            S(o, "claudeProxy"), S(o, "claudeProxyUrl"), S(o, "codexProxy"), S(o, "codexProxyUrl"),
            S(o, "antigravityProxy") is { Length: > 0 } proxy ? proxy : "system", S(o, "antigravityProxyUrl"));
        var history = new List<SwitchEntry>();
        if (r["history"] is JsonArray h)
        {
            foreach (var e in h)
            {
                history.Add(new SwitchEntry(DateTimeOffset.FromUnixTimeMilliseconds((long)N(e, "at")).LocalDateTime,
                    S(e, "service"), BookAccount.Prefix(S(e, "from")), BookAccount.Prefix(S(e, "to")), S(e, "trigger")));
            }
        }
        string loginUrl = S(r["claude"], "loginUrl"), pendingTo = S(r["pending"], "to");
        return new AccountsState(Service(r["claude"], "claude", "configDir"), Service(r["codex"], "codex", "home"), B(r["codex"], "running"),
            Service(r["antigravity"], "antigravity", "home"), B(r["antigravity"], "running"),
            loginUrl.Length == 0 ? null : loginUrl, pendingTo.Length == 0 ? null : pendingTo, S(r["pending"], "reason"),
            options, history, (long)N(r, "lastPoll"), B(r, "checking"), S(r, "error"));
    }
}

// The vault as the core lists it (vault-list): secrets stay in the core; codes come ready-made.
internal sealed record VaultField(int Index, string Name, bool Hidden, string Value);

internal sealed record VaultCode(string Code, int Period, int Remaining);

internal sealed record VaultLink(string Service, string Id)
{
    internal static IReadOnlyList<VaultLink> Read(JsonNode? entry)
    {
        static string Value(JsonNode? node, string key) => node?[key] is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";

        if (entry?["links"] is JsonArray links)
            return [.. links.Select(l => new VaultLink(Value(l, "service"), Value(l, "id"))).Distinct()];
        string service = Value(entry, "linkService");
        return service.Length == 0 ? [] : [new VaultLink(service, Value(entry, "linkId"))];
    }

    internal static JsonArray ToJson(IEnumerable<VaultLink> links) =>
        new([.. links.Select(l => (JsonNode)new JsonObject { ["service"] = l.Service, ["id"] = l.Id })]);
}

internal sealed record VaultItem(
    string Id, string Title, string Username, string Notes, IReadOnlyList<string> Urls, IReadOnlyList<string> Tags, bool Favorite,
    bool HasPassword, IReadOnlyList<VaultLink> Links, IReadOnlyList<VaultField> Fields, VaultCode? Totp)
{
    internal bool LinkedTo(string service) => Links.Any(l => l.Service == service);
}

internal sealed record VaultAccount(string Service, string Id, string Label);

internal sealed record VaultList(IReadOnlyList<VaultItem> Items, IReadOnlyList<(string Name, int Count)> Tags, IReadOnlyList<VaultAccount> Accounts, int Total)
{
    private static string S(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";
    private static double N(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out double d) ? d : 0;
    private static bool B(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out bool b) && b;

    private static List<string> Strings(JsonNode? list) =>
        list is JsonArray a ? [.. a.Select(x => x is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "").Where(s => s.Length > 0)] : [];

    internal static VaultList? Parse(JsonObject? r)
    {
        if (r == null || S(r, "op") != "vault") return null;
        var items = new List<VaultItem>();
        if (r["items"] is JsonArray list)
        {
            foreach (var o in list)
            {
                var fields = new List<VaultField>();
                if (o?["fields"] is JsonArray fs)
                {
                    foreach (var f in fs)
                        fields.Add(new VaultField((int)N(f, "index"), S(f, "name"), B(f, "hidden"), S(f, "value")));
                }
                var t = o?["totp"];
                var code = t is JsonObject ? new VaultCode(S(t, "code"), (int)N(t, "period"), (int)N(t, "remaining")) : null;
                items.Add(new VaultItem(S(o, "id"), S(o, "title"), S(o, "username"), S(o, "notes"), Strings(o?["urls"]), Strings(o?["tags"]), B(o, "favorite"),
                    B(o, "hasPassword"), VaultLink.Read(o), fields, code));
            }
        }
        var tags = new List<(string, int)>();
        if (r["tags"] is JsonArray ts)
        {
            foreach (var t in ts)
                tags.Add((S(t, "name"), (int)N(t, "count")));
        }
        var accounts = new List<VaultAccount>();
        if (r["accounts"] is JsonArray accs)
        {
            foreach (var a in accs)
                accounts.Add(new VaultAccount(S(a, "service"), S(a, "id"), S(a, "label")));
        }
        return new VaultList(items, tags, accounts, (int)N(r, "total"));
    }
}

// Client of the core's account pipe (\\.\pipe\shiyi0x7f.Vitro.Accounts.<session>). One request at a time; a request
// returns the reply, or null when Vitro is not running or did not answer.
internal sealed partial class AccountsClient : IDisposable
{
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetNamedPipeServerProcessId(nint pipe, out uint processId);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool ProcessIdToSessionId(uint processId, out uint sessionId);

    internal static readonly TimeSpan CommandTimeout = TimeSpan.FromSeconds(120); // a command may wait on the network
    private readonly SemaphoreSlim _io = new(1, 1);
    private readonly byte[] _buffer = new byte[64 * 1024];
    private NamedPipeClientStream? _pipe;

    internal static string PipeName()
    {
        ProcessIdToSessionId((uint)Environment.ProcessId, out uint session);
        return ProductIdentity.IpcPrefix + ".Accounts." + session;
    }

    private static async Task<NamedPipeClientStream?> OpenAsync(CancellationToken ct)
    {
        var pipe = new NamedPipeClientStream(".", PipeName(), PipeDirection.InOut, PipeOptions.Asynchronous);
        try
        {
            await pipe.ConnectAsync(1500, ct);
            if (OperatingSystem.IsWindows()) pipe.ReadMode = PipeTransmissionMode.Message;
            // The name is session-wide: talk only to the Vitro.exe of this distribution.
            string? expected = CoreClient.CoreExe();
            if (!GetNamedPipeServerProcessId(pipe.SafePipeHandle.DangerousGetHandle(), out uint pid) || expected == null
                || !string.Equals(CoreClient.TryGetProcessPath(pid), expected, StringComparison.OrdinalIgnoreCase))
            {
                pipe.Dispose();
                return null;
            }
            return pipe;
        }
        catch (Exception e) when (e is TimeoutException or IOException or UnauthorizedAccessException or OperationCanceledException)
        {
            pipe.Dispose();
            return null;
        }
    }

    internal async Task<JsonObject?> RequestAsync(JsonObject request, TimeSpan? timeout = null)
    {
        using var deadline = new CancellationTokenSource(timeout ?? TimeSpan.FromSeconds(10));
        bool entered = false;
        try
        {
            await _io.WaitAsync(deadline.Token);
            entered = true;
            _pipe ??= await OpenAsync(deadline.Token);
            if (_pipe == null) return null;
            await _pipe.WriteAsync(JsonSerializer.SerializeToUtf8Bytes(request), deadline.Token);
            await _pipe.FlushAsync(deadline.Token);
            using var message = new MemoryStream();
            do
            {
                int n = await _pipe.ReadAsync(_buffer, deadline.Token);
                if (n == 0) throw new IOException("pipe closed");
                message.Write(_buffer, 0, n);
            } while (!_pipe.IsMessageComplete);
            return JsonNode.Parse(message.GetBuffer().AsSpan(0, (int)message.Length)) as JsonObject;
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException or JsonException or OperationCanceledException or InvalidOperationException)
        {
            AppLog.Warn("accounts: lost the core's account pipe", e);
            _pipe?.Dispose();
            _pipe = null;
            return null;
        }
        finally
        {
            if (entered) _io.Release();
        }
    }

    internal async Task<AccountsState?> StateAsync() => AccountsState.Parse(await RequestAsync(new JsonObject { ["op"] = "state" }));

    internal async Task<VaultList?> VaultAsync(string query, string filter) =>
        VaultList.Parse(await RequestAsync(new JsonObject { ["op"] = "vault-list", ["query"] = query, ["filter"] = filter }));

    // A command's reply: (true, the reply) or (false, the core's message, or null when it did not answer).
    internal async Task<(bool Ok, JsonObject? Reply, string? Error)> CommandAsync(JsonObject request)
    {
        var r = await RequestAsync(request, CommandTimeout);
        string? op = r?["op"] is JsonValue v && v.TryGetValue(out string? s) ? s : null;
        if (op == "ok") return (true, r, null);
        return (false, r, r?["message"] is JsonValue m && m.TryGetValue(out string? text) ? text : null);
    }

    public void Dispose()
    {
        _pipe?.Dispose();
        _io.Dispose();
    }
}
