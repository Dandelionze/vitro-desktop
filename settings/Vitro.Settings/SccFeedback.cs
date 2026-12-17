using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text.Json;

namespace Vitro.Settings;

internal sealed record BugReport(string Area, string Severity, string Title, string Content, string? Model, string? SystemVersion);

internal sealed class SccFeedback(HttpClient http)
{
    private static readonly Uri Endpoint = new("https://scc.11xy.cn/api/v1/client/");
    private BugReport? _lastReport;
    private Guid _reference;

    internal async Task<(string Scene, Uri Image, int Lifetime)> StartAsync(CancellationToken cancel)
    {
        var data = await http.GetFromJsonAsync<JsonElement>(new Uri(Endpoint, "auth/wechat-qr?app_id=13"), cancel);
        string scene = Required(data, "scene_id");
        if (!Uri.TryCreate(Required(data, "qrcode_url"), UriKind.Absolute, out var image)
            || image.Scheme != Uri.UriSchemeHttps || image.Host != "mp.weixin.qq.com"
            || !image.IsDefaultPort || image.UserInfo.Length != 0 || scene is "." or "..")
        {
            throw new JsonException();
        }
        return (scene, image, Math.Clamp(data.GetProperty("expire_seconds").GetInt32(), 1, 600));
    }

    internal async Task<string?> PollAsync(string scene, CancellationToken cancel)
    {
        var url = new Uri(Endpoint, $"auth/wechat-qr/status/{Uri.EscapeDataString(scene)}");
        var data = await http.GetFromJsonAsync<JsonElement>(url, cancel);
        return Required(data, "status") switch
        {
            "waiting" => null,
            "confirmed" => Required(data, "token"),
            "expired" => throw new TimeoutException(),
            _ => throw new JsonException(),
        };
    }

    private static string Required(JsonElement data, string key) =>
        data.GetProperty(key).GetString() is string value && !string.IsNullOrWhiteSpace(value) ? value : throw new JsonException();

    internal async Task<long> SubmitAsync(string token, BugReport report, CancellationToken cancel)
    {
        if (report != _lastReport)
        {
            _reference = Guid.NewGuid();
            _lastReport = report;
        }

        var body = new Dictionary<string, object>
        {
            ["client_ref"] = _reference,
            ["type"] = "bug",
            ["area"] = report.Area,
            ["severity"] = report.Severity,
            ["title"] = report.Title,
            ["content"] = report.Content,
            ["app_version"] = typeof(SccFeedback).Assembly.GetName().Version!.ToString(3),
            ["platform"] = "windows",
            ["diagnostics_consent"] = report.SystemVersion != null,
            ["log_consent"] = false,
        };
        if (report.SystemVersion != null)
        {
            body["os_version"] = report.SystemVersion;
            if (report.Model != null) body["device_model"] = report.Model;
        }

        using var request = new HttpRequestMessage(HttpMethod.Post, new Uri(Endpoint, "feedback"))
        {
            Content = JsonContent.Create(body),
        };
        request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
        using var response = await http.SendAsync(request, cancel);
        if (response.StatusCode == System.Net.HttpStatusCode.Conflict) _lastReport = null;
        response.EnsureSuccessStatusCode();
        var result = await response.Content.ReadFromJsonAsync<JsonElement>(cancel);
        return result.GetProperty("id").GetInt64();
    }
}
