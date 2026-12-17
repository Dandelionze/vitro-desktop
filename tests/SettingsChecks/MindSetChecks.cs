using System.Net;
using System.Text.Json;
using Vitro.Settings;

internal sealed class MindSetChecks : HttpMessageHandler
{
    private string _json = "";
    private HttpStatusCode _status = HttpStatusCode.OK;
    private string _path = "update-check?current=0.1.0";

    internal static async Task RunAsync()
    {
        static string? Icon(string host) => new DownloadSource(new Uri($"https://{host}/s/test"), null).Provider.IconFile;
        Require(Icon("pan.baidu.com") == "baidu.ico");
        Require(Icon("pan.quark.cn") == "quark.png");
        Require(Icon("pan.xunlei.com") == "xunlei.png");
        Require(Icon("www.alipan.com") == "aliyun.png" && Icon("www.aliyundrive.com") == "aliyun.png");
        Require(Icon("pan.baidu.com.example.org") == null);

        using var handler = new MindSetChecks();
        using var http = new HttpClient(handler);
        var current = new Version(0, 1, 0, 0);
        Task<MindSetRelease?> CheckAsync() => MindSetUpdates.CheckAsync(http, current, default);

        handler._status = HttpStatusCode.NotFound;
        Require(await CheckAsync() == null);
        handler._status = HttpStatusCode.OK;
        handler._json = """{"latest_version":null,"has_update":false,"force":false}""";
        Require(await CheckAsync() is { Latest: "", HasUpdate: false });
        handler._json = """{"latest_version":"0.1.0","has_update":false,"force":false,"page_url":"/projects/vitro-desktop"}""";
        Require(await CheckAsync() is { HasUpdate: false, Page.AbsoluteUri: "https://mind.11xy.cn/projects/vitro-desktop" });
        handler._json = """{"latest_version":"0.2.0-beta.1+build","has_update":true,"force":true,"releases":[{"version":"0.2.0-beta.1+build","notes":"- Improved widgets"}],"page_url":"https://example.org/"}""";
        Require(await CheckAsync() is { Latest: "0.2.0-beta.1+build", HasUpdate: true, Required: true, Notes: "•  Improved widgets", Page.Host: "mind.11xy.cn" });
        handler._json = """{"latest_version":null,"has_update":false,"force":true,"min_version":"0.2.0"}""";
        Require(await CheckAsync() is { Required: true, Latest: "0.2.0", Minimum: "0.2.0" });
        handler._json = """{"latest_version":"bad","has_update":true,"force":false}""";
        try
        {
            await CheckAsync();
            throw new InvalidOperationException("Malformed release accepted.");
        }
        catch (JsonException ex) { Require(ex.Message.Contains("version", StringComparison.Ordinal)); }

        handler._path = "sources";
        handler._json = """
            [
              {"locked":true,"is_member_only":false,"url":"https://example.org/locked"},
              {"locked":false,"is_member_only":true,"url":null},
              {"locked":false,"is_member_only":false,"url":"file:///test"},
              {"locked":false,"is_member_only":false,"url":"https://example.org/a","password":"1234"},
              {"locked":false,"is_member_only":false,"url":"https://example.org/b"}
            ]
            """;
        var sources = await MindSetUpdates.SourcesAsync(http, default);
        Require(sources is [{ Url.AbsolutePath: "/a", Password: "1234" }, { Url.AbsolutePath: "/b", Password: null }]);
        handler._json = "[]";
        Require((await MindSetUpdates.SourcesAsync(http, default)).Count == 0);
        Console.WriteLine("MindSet update checks passed.");
    }

    private static void Require(bool condition)
    {
        if (!condition) throw new InvalidOperationException("MindSet update contract mismatch.");
    }

    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        Require(request.Method == HttpMethod.Get && request.Headers.Authorization == null);
        Require(request.RequestUri!.AbsoluteUri == "https://mind.11xy.cn/api/projects/vitro-desktop/" + _path);
        return Task.FromResult(new HttpResponseMessage(_status) { Content = new StringContent(_json) });
    }
}
