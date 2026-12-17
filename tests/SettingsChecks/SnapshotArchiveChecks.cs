using System.IO.Compression;
using Vitro.Settings;

// Snapshot archives (SnapshotArchive): only a snapshot's own files go in and come out, never outside the folder.
internal static class SnapshotArchiveChecks
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    internal static void Run()
    {
        Require(SnapshotArchive.IsAllowed("manifest.json") && SnapshotArchive.IsAllowed("launchpad.json") && SnapshotArchive.IsAllowed("fences/f1/QQ.lnk")
                && SnapshotArchive.IsAllowed("fences/f1/Site.URL"), "Snapshot archive: its own files are allowed.");
        string[] refusedNames =
        [
            "stage.json", "../settings.json", "fences/../settings.json", "fences/f1/run.exe",
            "fences/f1/x/QQ.lnk", "C:/settings.json", "fences//QQ.lnk", "other/f1/QQ.lnk",
        ];
        foreach (string bad in refusedNames)
            Require(!SnapshotArchive.IsAllowed(bad), $"Snapshot archive: {bad} is refused.");
        string snapRoot = Path.Combine(Path.GetTempPath(), "vitro-snapshot-archive-" + Environment.ProcessId);
        try
        {
            string snap = Path.Combine(snapRoot, "20261214-213000");
            Directory.CreateDirectory(Path.Combine(snap, "fences", "f1"));
            File.WriteAllText(Path.Combine(snap, "manifest.json"), "{\"version\":1}");
            File.WriteAllText(Path.Combine(snap, "settings.json"), "{\"version\":2}");
            File.WriteAllText(Path.Combine(snap, "fences", "f1", "QQ.lnk"), "lnk");
            File.WriteAllText(Path.Combine(snap, "stray.exe"), "MZ");
            string archive = Path.Combine(snapRoot, "out" + SnapshotArchive.Extension);
            SnapshotArchive.Export(snap, archive);
            string[] exported = ["fences/f1/QQ.lnk", "manifest.json", "settings.json"];
            using (var zip = ZipFile.OpenRead(archive))
            {
                Require(zip.Entries.Select(e => e.FullName).OrderBy(n => n, StringComparer.Ordinal).SequenceEqual(exported),
                    "Snapshot archive: export takes the snapshot's own files only.");
            }
            Require(SnapshotArchive.Extension == ".vitro-backup" &&
                NativeFileDialog.FiltersFor(NativeFileDialogPreset.Backup).Single().Spec == "*.vitro-backup;*.atrium-backup",
                "Export only Vitro snapshots, offer both formats for import.");
            string legacy = Path.ChangeExtension(archive, ".atrium-backup");
            File.Copy(archive, legacy);
            Require(SnapshotArchive.TryUnpack(legacy, Path.Combine(snapRoot, "legacy"), out _), "Legacy snapshot import.");
            var settings = BarSettings.FromJson(new() { ["menuBarItems"] = new System.Text.Json.Nodes.JsonArray("atrium") }, new());
            Require(settings.MenuBarItems.Contains("vitro") && !settings.MenuBarItems.Contains("atrium"), "Legacy menu bar item.");
            string unpacked = Path.Combine(snapRoot, "import-1");
            Require(SnapshotArchive.TryUnpack(archive, unpacked, out _), "Snapshot archive: an export unpacks.");
            Require(File.ReadAllText(Path.Combine(unpacked, "fences", "f1", "QQ.lnk")) == "lnk", "Snapshot archive: shortcuts come back.");

            string hostile = Path.Combine(snapRoot, "hostile" + SnapshotArchive.Extension);
            string[] hostileNames = ["manifest.json", "../escaped.json", "fences/f1/run.exe", "settings.json"];
            using (var zip = ZipFile.Open(hostile, ZipArchiveMode.Create))
            {
                foreach (string name in hostileNames)
                {
                    using var w = new StreamWriter(zip.CreateEntry(name).Open());
                    w.Write("x");
                }
            }
            string landed = Path.Combine(snapRoot, "import-2");
            Require(SnapshotArchive.TryUnpack(hostile, landed, out _), "Snapshot archive: a hostile archive still unpacks what is allowed.");
            Require(!File.Exists(Path.Combine(snapRoot, "escaped.json")) && !File.Exists(Path.Combine(landed, "fences", "f1", "run.exe"))
                    && File.Exists(Path.Combine(landed, "settings.json")), "Snapshot archive: nothing escapes, nothing else lands.");

            string noManifest = Path.Combine(snapRoot, "plain.zip");
            using (var zip = ZipFile.Open(noManifest, ZipArchiveMode.Create))
            {
                using var w = new StreamWriter(zip.CreateEntry("settings.json").Open());
                w.Write("x");
            }
            Require(!SnapshotArchive.TryUnpack(noManifest, Path.Combine(snapRoot, "import-3"), out string why) && why.Length > 0
                    && !Directory.Exists(Path.Combine(snapRoot, "import-3")), "Snapshot archive: no manifest, refused, nothing left.");
            File.WriteAllText(Path.Combine(snapRoot, "junk" + SnapshotArchive.Extension), "not a zip");
            Require(!SnapshotArchive.TryUnpack(Path.Combine(snapRoot, "junk" + SnapshotArchive.Extension), Path.Combine(snapRoot, "import-4"), out _),
                "Snapshot archive: not a zip, refused.");
        }
        finally
        {
            if (Directory.Exists(snapRoot)) Directory.Delete(snapRoot, recursive: true);
        }
        Console.WriteLine("Snapshot archives passed.");
    }
}
