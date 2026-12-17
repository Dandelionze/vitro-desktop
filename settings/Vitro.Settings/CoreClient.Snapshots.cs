using System.Text.Json.Nodes;

namespace Vitro.Settings;

// A snapshot as the core lists it (snapshot-list, docs/SETTINGS-PROTOCOL.md).
internal sealed record SnapshotEntry(string Id, string Name, bool Automatic, DateTime? Created, IReadOnlyList<string> Files, int Shortcuts);

// What a snapshot refers to that is gone (snapshot-check): `Source` is dock, launchpad, start or fence.
internal sealed record SnapshotMissing(string Source, string Name, string Key);
internal sealed record SnapshotEmptyFolder(string Source, string Id, string Name);
internal sealed record SnapshotCheck(IReadOnlyList<SnapshotMissing> Missing, IReadOnlyList<SnapshotEmptyFolder> EmptyFolders, int Unknown, bool CatalogReady);

// The core's snapshots (docs/SNAPSHOTS.md). Each call returns null, or a result, when the core answered; the error
// text otherwise (the core's message, or that Vitro is not running).
internal sealed partial class CoreClient
{
    private static readonly TimeSpan SnapshotTimeout = TimeSpan.FromSeconds(70); // the core gives the UI thread 60 s to apply one

    internal async Task<(string Root, List<SnapshotEntry> Items)?> ListSnapshotsAsync()
    {
        var r = await RequestAsync(new JsonObject { ["op"] = "snapshot-list" });
        if (r?["op"]?.GetValue<string>() != "snapshots" || r["items"] is not JsonArray items) return null;
        var list = new List<SnapshotEntry>();
        foreach (var node in items)
            if (node is JsonObject o && ParseSnapshot(o) is { } entry) list.Add(entry);
        return (Str(r, "root"), list);
    }

    internal async Task<(SnapshotEntry? Snapshot, string? Error)> CreateSnapshotAsync(string name) =>
        SnapshotResult(await RequestAsync(new JsonObject { ["op"] = "snapshot-create", ["name"] = name }, SnapshotTimeout));

    internal async Task<string?> DeleteSnapshotAsync(string id) =>
        ErrorOf(await RequestAsync(new JsonObject { ["op"] = "snapshot-delete", ["id"] = id }));

    // `folder`: an archive unpacked inside the snapshots' root (SnapshotArchive.TryUnpack).
    internal async Task<(SnapshotEntry? Snapshot, string? Error)> AdoptSnapshotAsync(string folder) =>
        SnapshotResult(await RequestAsync(new JsonObject { ["op"] = "snapshot-adopt", ["folder"] = folder }, SnapshotTimeout));

    internal async Task<(SnapshotCheck? Check, string? Error)> CheckSnapshotAsync(string id)
    {
        var r = await RequestAsync(new JsonObject { ["op"] = "snapshot-check", ["id"] = id }, SnapshotTimeout);
        if (r?["op"]?.GetValue<string>() != "refs") return (null, ErrorOf(r));
        var missing = new List<SnapshotMissing>();
        if (r["missing"] is JsonArray m)
        {
            foreach (var node in m)
                if (node is JsonObject o) missing.Add(new SnapshotMissing(Str(o, "source"), Str(o, "name"), Str(o, "key")));
        }

        var empty = new List<SnapshotEmptyFolder>();
        if (r["emptyFolders"] is JsonArray e)
        {
            foreach (var node in e)
                if (node is JsonObject o) empty.Add(new SnapshotEmptyFolder(Str(o, "source"), Str(o, "id"), Str(o, "name")));
        }

        int unknown = r["unknown"] is JsonValue u && u.TryGetValue(out double n) ? (int)n : 0;
        bool ready = r["catalogReady"] is JsonValue c && c.TryGetValue(out bool b) && b;
        return (new SnapshotCheck(missing, empty, unknown, ready), null);
    }

    // Restores `id`; the core first keeps the current arrangement as an automatic snapshot (its id returned).
    internal async Task<(string? Backup, string? Error)> ApplySnapshotAsync(string id, bool dropMissing, bool dropEmptyFolders)
    {
        var r = await RequestAsync(new JsonObject
        {
            ["op"] = "snapshot-apply",
            ["id"] = id,
            ["dropMissing"] = dropMissing,
            ["dropEmptyFolders"] = dropEmptyFolders,
        }, SnapshotTimeout);
        return r?["op"]?.GetValue<string>() == "ok" ? (Str(r, "backup"), null) : (null, ErrorOf(r));
    }

    private static (SnapshotEntry?, string?) SnapshotResult(JsonNode? r) =>
        r?["op"]?.GetValue<string>() == "ok" && r["snapshot"] is JsonObject o && ParseSnapshot(o) is { } entry ? (entry, null) : (null, ErrorOf(r));

    private static string? ErrorOf(JsonNode? r) =>
        r == null ? Loc.T("Vitro is not running") : r["op"]?.GetValue<string>() == "ok" ? null : Str(r, "message") is { Length: > 0 } m ? m : "error";

    private static SnapshotEntry? ParseSnapshot(JsonObject o)
    {
        string id = Str(o, "id");
        if (id.Length == 0) return null;
        DateTime? created = DateTime.TryParseExact(Str(o, "created"), "yyyy-MM-dd'T'HH:mm:ss", System.Globalization.CultureInfo.InvariantCulture,
            System.Globalization.DateTimeStyles.AssumeLocal, out var when) ? when : null;
        var files = o["files"] is JsonArray a ? a.Select(f => f is JsonValue v && v.TryGetValue(out string? s) ? s : null).OfType<string>().ToList() : [];
        int shortcuts = o["shortcuts"] is JsonValue sv && sv.TryGetValue(out double n) ? (int)n : 0;
        bool automatic = o["automatic"] is JsonValue av && av.TryGetValue(out bool b) && b;
        return new SnapshotEntry(id, Str(o, "name"), automatic, created, files, shortcuts);
    }

    private static string Str(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out string? s) && s != null ? s : "";
}
