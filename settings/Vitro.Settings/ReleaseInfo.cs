using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Vitro.Settings;

// The legacy installer requires a versioned ZIP and a digest. MindSet sources are browser links.
internal sealed record ReleaseInfo(Version Version, string Tag, Uri Page, Uri? Download, string? Digest = null);

internal sealed record DownloadSource(Uri Url, string? Password)
{
    internal (string Label, string? IconFile) Provider => Url.IdnHost switch
    {
        "pan.quark.cn" => (Loc.T("Quark Drive"), "quark.png"),
        "pan.baidu.com" => (Loc.T("Baidu Netdisk"), "baidu.ico"),
        "pan.xunlei.com" => (Loc.T("Xunlei Drive"), "xunlei.png"),
        "www.alipan.com" or "www.aliyundrive.com" => (Loc.T("Alibaba Cloud Drive"), "aliyun.png"),
        _ => (Url.IdnHost, null),
    };
}
internal sealed record MindSetRelease(string Latest, bool HasUpdate, bool Required, Uri Page, string? Notes, string? Minimum);

internal static partial class MindSetUpdates
{
    internal static bool IsRequestError(Exception error) => error is HttpRequestException or OperationCanceledException
        or JsonException or InvalidOperationException or KeyNotFoundException or IOException;

    private const string Slug = "vitro-desktop";
    private const string Project = "https://mind.11xy.cn/api/projects/" + Slug;
    private static readonly Uri ProjectPage = new("https://mind.11xy.cn/projects/" + Slug);
    internal static readonly HttpClient Http = new()
    {
        Timeout = TimeSpan.FromSeconds(15),
        DefaultRequestHeaders =
        {
            UserAgent = { new ProductInfoHeaderValue("Vitro-Desktop", "1.0") },
            Accept = { new MediaTypeWithQualityHeaderValue("application/json") },
        },
    };

    [GeneratedRegex(@"^[vV]?[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?\z")]
    private static partial Regex VersionPattern();

    internal static async Task<MindSetRelease?> CheckAsync(HttpClient http, Version current, CancellationToken cancel)
    {
        var url = new Uri($"{Project}/update-check?current={current.ToString(3)}");
        using var response = await http.GetAsync(url, cancel);
        if (response.StatusCode == HttpStatusCode.NotFound) return null;
        response.EnsureSuccessStatusCode();
        var data = await response.Content.ReadFromJsonAsync<JsonElement>(cancel);
        string? latest = data.GetProperty("latest_version").GetString();
        bool available = data.GetProperty("has_update").GetBoolean();
        bool required = data.GetProperty("force").GetBoolean();
        string? minimum = data.TryGetProperty("min_version", out var min) ? min.GetString() : null;
        if (minimum != null && (minimum.Length > 50 || !VersionPattern().IsMatch(minimum))) throw new JsonException("Invalid minimum version.");
        if (required && latest == null) latest = minimum;
        if (latest == null ? available || required : latest.Length > 50 || !VersionPattern().IsMatch(latest))
            throw new JsonException("Invalid MindSet release version.");
        var page = ProjectPage;
        if (data.TryGetProperty("page_url", out var field) && Uri.TryCreate(ProjectPage, field.GetString(), out var target)
            && target.Scheme == Uri.UriSchemeHttps && target.Host == ProjectPage.Host && target.IsDefaultPort && target.UserInfo.Length == 0)
        {
            page = target;
        }
        string? notes = null;
        if (data.TryGetProperty("releases", out var releases) && releases.ValueKind == JsonValueKind.Array)
        {
            foreach (var row in releases.EnumerateArray())
            {
                if (!row.TryGetProperty("version", out var version) || version.GetString() != latest) continue;
                if (row.TryGetProperty("notes", out var value) && value.ValueKind == JsonValueKind.String)
                {
                    notes = string.Join("\n", value.GetString()!.Trim().Split('\n').Select(line =>
                        line.StartsWith("- ", StringComparison.Ordinal) || line.StartsWith("* ", StringComparison.Ordinal)
                            ? "•  " + line[2..] : line.TrimEnd()));
                }
                break;
            }
        }
        return new MindSetRelease(latest ?? "", available, required, page, notes, minimum);
    }

    internal static async Task<List<DownloadSource>> SourcesAsync(HttpClient http, CancellationToken cancel)
    {
        var data = await http.GetFromJsonAsync<JsonElement>(new Uri(Project + "/sources"), cancel);
        var sources = new List<DownloadSource>();
        foreach (var item in data.EnumerateArray())
        {
            if (item.GetProperty("is_member_only").GetBoolean() || item.GetProperty("locked").GetBoolean()) continue;
            if (!Uri.TryCreate(item.GetProperty("url").GetString(), UriKind.Absolute, out var url)
                || url.Scheme != Uri.UriSchemeHttps || url.UserInfo.Length != 0)
            {
                continue;
            }
            sources.Add(new DownloadSource(url, item.TryGetProperty("password", out var password) ? password.GetString() : null));
        }
        return sources;
    }
}
