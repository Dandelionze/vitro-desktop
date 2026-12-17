using System.IO.Compression;

namespace Vitro.Settings;

// A snapshot as one file to keep or carry elsewhere (docs/SNAPSHOTS.md): a .vitro-backup is a zip of the
// snapshot's folder, manifest.json, the settings and layout files and fences\<id>\<shortcut>. Unpacking
// takes only those, each checked to stay inside the folder it goes to; the core then checks the manifest
// and adopts the folder (snapshot-adopt).
internal static class SnapshotArchive
{
    internal const string Extension = ".vitro-backup";
    internal const string ImportFilter = "*" + Extension + ";*.atrium-backup";
    private const long MaxEntryBytes = 16L * 1024 * 1024;
    private const int MaxEntries = 2048;
    private static readonly string[] Files = ["manifest.json", "settings.json", "widgets.json", "fences.json", "launchpad.json", "start.json"];

    // Writes the snapshot `folder` to `archive` (replaced if there).
    internal static void Export(string folder, string archive)
    {
        string temporary = archive + "." + Environment.ProcessId + ".tmp";
        File.Delete(temporary);
        using (var zip = ZipFile.Open(temporary, ZipArchiveMode.Create))
        {
            foreach (string file in Directory.EnumerateFiles(folder, "*", SearchOption.AllDirectories))
            {
                string name = Path.GetRelativePath(folder, file).Replace('\\', '/');
                if (IsAllowed(name)) zip.CreateEntryFromFile(file, name, CompressionLevel.Optimal);
            }
        }
        File.Move(temporary, archive, overwrite: true);
    }

    // Unpacks `archive` into a new folder `into` (which must not exist yet). False, with nothing left
    // behind, when it is not a snapshot archive.
    internal static bool TryUnpack(string archive, string into, out string error)
    {
        error = "";
        try
        {
            using var zip = ZipFile.OpenRead(archive);
            if (zip.Entries.Count > MaxEntries) { error = "too many entries"; return false; }
            if (zip.GetEntry("manifest.json") == null) { error = "no manifest.json"; return false; }
            string root = Path.GetFullPath(into);
            Directory.CreateDirectory(root);
            foreach (var entry in zip.Entries)
            {
                if (entry.FullName.EndsWith('/')) continue; // a folder
                if (!IsAllowed(entry.FullName) || entry.Length > MaxEntryBytes) continue;
                string target = Path.GetFullPath(Path.Combine(root, entry.FullName));
                if (!target.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) continue;
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                entry.ExtractToFile(target, overwrite: false);
            }
            return true;
        }
        catch (Exception ex) when (ex is InvalidDataException or IOException or UnauthorizedAccessException or NotSupportedException)
        {
            error = ex.Message;
            try { if (Directory.Exists(into)) Directory.Delete(into, recursive: true); }
            catch (IOException cleanup) { AppLog.Warn($"settings: could not remove the unpacked {into}", cleanup); }
            return false;
        }
    }

    // manifest.json, one of the snapshot files, or fences/<id>/<name>.lnk|.url: nothing else, no "..".
    internal static bool IsAllowed(string name)
    {
        string[] parts = name.Replace('\\', '/').Split('/');
        if (parts.Any(p => p.Length == 0 || p == "." || p == ".." || p.Contains(':'))) return false;
        if (parts.Length == 1) return Files.Contains(parts[0], StringComparer.Ordinal);
        if (parts.Length != 3 || parts[0] != "fences") return false;
        string ext = Path.GetExtension(parts[2]);
        return ext.Equals(".lnk", StringComparison.OrdinalIgnoreCase) || ext.Equals(".url", StringComparison.OrdinalIgnoreCase);
    }
}
