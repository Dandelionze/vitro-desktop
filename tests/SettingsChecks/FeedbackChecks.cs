using System.Net;
using System.Net.Http.Json;
using System.Text.Json;
using Vitro.Settings;

internal sealed class FeedbackChecks : HttpMessageHandler
{
    private readonly List<JsonElement> _reports = [];
    private int _polls;

    internal static async Task RunAsync()
    {
        using var handler = new FeedbackChecks();
        using var http = new HttpClient(handler);
        var client = new SccFeedback(http);
        var (scene, image, lifetime) = await client.StartAsync(default);
        Check(scene == "login_test" && image.Host == "mp.weixin.qq.com" && lifetime == 300);
        Check(await client.PollAsync(scene, default) == null);
        string? token = await client.PollAsync(scene, default);
        Check(token == "test");
        var draft = new BugReport("widgets", "major", "summary", "steps", null, null);
        try
        {
            await client.SubmitAsync(token!, draft, default);
            throw new InvalidOperationException("Expected rate limit.");
        }
        catch (HttpRequestException ex) when (ex.StatusCode == HttpStatusCode.TooManyRequests)
        {
            Check(handler._reports.Count == 1);
        }

        Check(await client.SubmitAsync(token!, draft, default) == 123);
        await client.SubmitAsync(token!, draft with { Model = "PC", SystemVersion = "Windows 11" }, default);
        var reports = handler._reports;
        var item = reports[0];
        Check(item.GetProperty("client_ref").GetGuid() == reports[1].GetProperty("client_ref").GetGuid());
        Check(item.GetProperty("client_ref").GetGuid() != reports[2].GetProperty("client_ref").GetGuid());
        Check(!item.GetProperty("diagnostics_consent").GetBoolean() && !item.TryGetProperty("device_model", out _)
            && !item.TryGetProperty("os_version", out _) && !item.TryGetProperty("app_id", out _));
        Check(item.GetProperty("type").GetString() == "bug" && item.GetProperty("platform").GetString() == "windows"
            && item.GetProperty("area").GetString() == "widgets" && item.GetProperty("severity").GetString() == "major");
        Check(reports[2].GetProperty("diagnostics_consent").GetBoolean()
            && reports[2].GetProperty("device_model").GetString() == "PC"
            && reports[2].GetProperty("os_version").GetString() == "Windows 11");
        Console.WriteLine("SCC feedback checks passed.");
    }

    private static void Check(bool valid)
    {
        if (!valid) throw new InvalidOperationException("SCC feedback contract mismatch.");
    }

    protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        Check(request.RequestUri!.Host == "scc.11xy.cn" && request.RequestUri.Scheme == "https");
        if (request.Method == HttpMethod.Post)
        {
            Check(request.RequestUri.AbsolutePath == "/api/v1/client/feedback" && request.Headers.Authorization?.ToString() == "Bearer test");
            _reports.Add(await request.Content!.ReadFromJsonAsync<JsonElement>(cancellationToken));
            if (_reports.Count == 1) return new HttpResponseMessage(HttpStatusCode.TooManyRequests);
            return new HttpResponseMessage { Content = JsonContent.Create(new { id = 123 }) };
        }

        Check(request.Headers.Authorization == null);
        string json = request.RequestUri.PathAndQuery switch
        {
            "/api/v1/client/auth/wechat-qr?app_id=13" =>
                """{"scene_id":"login_test","qrcode_url":"https://mp.weixin.qq.com/cgi-bin/showqrcode?ticket=test","expire_seconds":300}""",
            "/api/v1/client/auth/wechat-qr/status/login_test" =>
                ++_polls == 1 ? """{"status":"waiting"}""" : """{"status":"confirmed","token":"test"}""",
            _ => throw new InvalidOperationException("Unexpected feedback request."),
        };
        return new HttpResponseMessage { Content = new StringContent(json) };
    }
}
