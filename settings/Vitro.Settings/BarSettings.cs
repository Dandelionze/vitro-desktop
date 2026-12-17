using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Vitro.Settings;

// One pinned app of the bar. Either Path (.lnk / .exe) or Aumid identifies it.
internal sealed record PinnedApp(string Name, string Path, string Args, string Aumid, bool? MultipleWindows = null)
{
    public bool AllowsMultipleWindows(string? resolvedPath = null)
    {
        if (MultipleWindows is bool multiple) return multiple;
        string exe = System.IO.Path.GetFileNameWithoutExtension(resolvedPath ?? Path).ToLowerInvariant();
        return exe is "explorer" or "chrome" or "msedge" or "firefox" or "brave" or "opera" or "vivaldi" or "chromium" ||
               Aumid.Equals("Microsoft.Windows.Explorer", StringComparison.OrdinalIgnoreCase);
    }
}

// One glass material: what a preset sets (Material in native/core/settings.h).
internal sealed record GlassMaterial(string Preset, double Transparency, double Blur, double Refraction, double Edge, double Dispersion,
                                     double Highlight, double Shadow, uint Tint);

// Mirrors native/core/settings.h (same keys, ranges and presets). Lengths in DIP.
// schema/settings.schema.json describes every key; most are generated into BarSettings.g.cs,
// the ones marked "codegen": "custom" are declared and read here, by hand.
internal sealed partial class BarSettings
{
    public const int CurrentVersion = 2;

    // The tables (MenuBarItemIds, ControlModuleIds, StageExcludedDefaults, MaterialKeys, ...), the lists' limits
    // (MenuBarAppsMax, ...) and the MaterialSurface enum are generated into BarSettings.g.cs.

    // Their own materials, by MaterialSurface; null: the global one (the generated Preset .. Tint; Global's is always null).
    public GlassMaterial?[] Materials { get; set; } = new GlassMaterial?[MaterialKeys.Length];
    public bool LaunchpadOnTaskbar => Launchpad && ShowLaunchpad;
    public bool SpotlightOnTaskbar => Spotlight && ShowSpotlight;
    public bool BarDodge { get; set; }                  // Visible / Full screen: also hide whenever a window overlaps the bar
    // The menu bar's entries, in MenuBarItemIds' order; the fixed ones are always on it.
    public List<string> MenuBarItems { get; set; } = [.. MenuBarDefaultItemIds];
    // The modules in rows (ControlRows.cs): "layout:id,id,…".
    public List<string> ControlRows { get; set; } = ["wide:stage"];
    public static readonly string[] NotifyCorners = ["topLeft", "topRight", "bottomLeft", "bottomRight"];
    public bool NotifyListener { get; set; } = true;   // Windows notifications as Vitro cards (version 1 files saved it off)

    public static BarSettings Liquid() => new();

    public static BarSettings Frosted() => new()
    {
        Preset = "frosted",
        Transparency = 0.80,
        Blur = 1.0,
        Refraction = 6,
        Edge = 10,
        Dispersion = 0.04,
        Highlight = 0.45,
        Shadow = 0.30,
        Tint = 0xF5F5FA,
    };

    public GlassMaterial GlobalMaterial => new(Preset, Transparency, Blur, Refraction, Edge, Dispersion, Highlight, Shadow, Tint);

    // The material `surface` is drawn with: its own, else the global one.
    public GlassMaterial MaterialFor(MaterialSurface surface) => Materials[(int)surface] ?? GlobalMaterial;

    // These settings with `surface`'s material in the material's fields: what its glass is drawn with.
    public BarSettings ForSurface(MaterialSurface surface)
    {
        var copy = Clone();
        if (Materials[(int)surface] is { } own) copy.SetGlobalMaterial(own);
        return copy;
    }

    public void SetGlobalMaterial(GlassMaterial m)
    {
        Preset = m.Preset;
        Transparency = m.Transparency;
        Blur = m.Blur;
        Refraction = m.Refraction;
        Edge = m.Edge;
        Dispersion = m.Dispersion;
        Highlight = m.Highlight;
        Shadow = m.Shadow;
        Tint = m.Tint;
    }

    // Copies the material of `preset`, keeping layout and content options.
    public void ApplyMaterial(BarSettings preset)
    {
        Preset = preset.Preset;
        Transparency = preset.Transparency;
        Blur = preset.Blur;
        Refraction = preset.Refraction;
        Edge = preset.Edge;
        Dispersion = preset.Dispersion;
        Highlight = preset.Highlight;
        Shadow = preset.Shadow;
        Tint = preset.Tint;
    }

    public BarSettings Clone()
    {
        var copy = (BarSettings)MemberwiseClone();
        CloneFields(copy);
        copy.Materials = [.. Materials];
        copy.ControlRows = [.. ControlRows];
        copy.MenuBarItems = [.. MenuBarItems];
        return copy;
    }

    public bool SameAs(BarSettings o) =>
        SameFields(o) && Materials.SequenceEqual(o.Materials) && BarDodge == o.BarDodge &&
        MenuBarItems.SequenceEqual(o.MenuBarItems) && ControlRows.SequenceEqual(o.ControlRows) && NotifyListener == o.NotifyListener;

    public bool SameMaterial(BarSettings o) =>
        Transparency == o.Transparency && Blur == o.Blur && Refraction == o.Refraction && Edge == o.Edge && Dispersion == o.Dispersion &&
        Highlight == o.Highlight && Shadow == o.Shadow && Tint == o.Tint;
}

internal static class SettingsPersistence
{
    private static readonly SemaphoreSlim WriteGate = new(1, 1);

    public static void WriteAtomicText(string path, string text)
    {
        string full = Path.GetFullPath(path);
        string tmp = $"{full}.{Environment.ProcessId}.{Guid.NewGuid():N}.tmp";
        try
        {
            byte[] bytes = new UTF8Encoding(false).GetBytes(text);
            using (var stream = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                stream.Write(bytes, 0, bytes.Length);
                stream.Flush(flushToDisk: true);
            }
            File.Move(tmp, full, overwrite: true);
        }
        catch
        {
            try { File.Delete(tmp); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            throw;
        }
    }

    public static bool TryBackupCorrupt(string path, int maxBackups = 3)
    {
        if (!File.Exists(path)) return false;
        string full = Path.GetFullPath(path);
        string dir = Path.GetDirectoryName(full) ?? ".";
        string stem = Path.GetFileNameWithoutExtension(full);
        if (string.IsNullOrEmpty(stem)) stem = "settings";
        string ext = Path.GetExtension(full);
        if (string.IsNullOrEmpty(ext)) ext = ".json";
        var existing = FindCorruptBackups(dir, stem, ext);
        if (existing.Count > 0 && FilesEqual(full, existing[^1].Path)) return true;
        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture);
        for (int i = 0; i < 100; i++)
        {
            string suffix = i == 0 ? "" : "." + i.ToString(CultureInfo.InvariantCulture);
            string candidate = Path.Combine(dir, $"{stem}.corrupt.{stamp}{suffix}{ext}");
            try
            {
                File.Copy(full, candidate, overwrite: false);
                PruneCorruptBackups(dir, stem, ext, maxBackups);
                return true;
            }
            catch (IOException) when (File.Exists(candidate)) { continue; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
        return false;
    }

    public static BarSettings ReadSettings(string path)
    {
        try
        {
            if (!File.Exists(path)) return new BarSettings();
            string text = File.ReadAllText(path, Encoding.UTF8);
            if (text.Length == 0) return new BarSettings();
            if (JsonNode.Parse(text) is JsonObject obj)
                return BarSettings.FromJson(obj, new());
        }
        catch (JsonException) { }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return new BarSettings(); }
        TryBackupCorrupt(path);
        return new BarSettings();
    }

    private static bool StartupDiffers(BarSettings prev, BarSettings next) =>
        prev.StartOnLogin != next.StartOnLogin || (next.StartOnLogin && prev.StartupMode != next.StartupMode);

    public static bool WriteSettings(
        string path, BarSettings s, Func<string, object?[], string>? formatError = null, Func<string, bool>? backupCorrupt = null)
    {
        WriteGate.Wait();
        try
        {
            bool startupChanged = StartupDiffers(new BarSettings(), s);
            if (File.Exists(path))
            {
                string text = File.ReadAllText(path, Encoding.UTF8);
                if (text.Length > 0)
                {
                    JsonObject? obj = null;
                    try { obj = JsonNode.Parse(text) as JsonObject; }
                    catch (JsonException) { }
                    if (obj == null)
                    {
                        bool backedUp = backupCorrupt != null ? backupCorrupt(path) : TryBackupCorrupt(path);
                        if (!backedUp)
                        {
                            throw new IOException(Format(
                                formatError,
                                "Could not back up corrupt settings file {0} before saving; original file was kept.",
                                path));
                        }
                    }
                    else
                    {
                        if (obj["version"] is JsonValue verNode && verNode.TryGetValue(out double ver) &&
                            double.IsFinite(ver) && ver > BarSettings.CurrentVersion)
                        {
                            throw new IOException(Format(
                                formatError,
                                "Could not save {0}: settings file uses a newer format version (v{1} > v{2}). Update Vitro before saving.",
                                path, ver, BarSettings.CurrentVersion));
                        }
                        startupChanged = StartupDiffers(BarSettings.FromJson(obj, new()), s);
                    }
                }
            }
            string? dir = Path.GetDirectoryName(Path.GetFullPath(path));
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            WriteAtomicText(path, s.ToJson().ToJsonString());
            return startupChanged;
        }
        finally
        {
            WriteGate.Release();
        }
    }

    private static string Format(Func<string, object?[], string>? formatError, string key, params object?[] args) =>
        formatError != null ? formatError(key, args) : string.Format(CultureInfo.InvariantCulture, key, args);

    private static bool FilesEqual(string a, string b)
    {
        try
        {
            if (new FileInfo(a).Length != new FileInfo(b).Length) return false;
            return File.ReadAllBytes(a).AsSpan().SequenceEqual(File.ReadAllBytes(b));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static List<(string Stamp, int Seq, string Path)> FindCorruptBackups(string dir, string stem, string ext)
    {
        var entries = new List<(string Stamp, int Seq, string Path)>();
        if (!Directory.Exists(dir)) return entries;
        string prefix = stem + ".corrupt.";
        foreach (string file in Directory.EnumerateFiles(dir, $"{prefix}*{ext}"))
        {
            string name = Path.GetFileName(file);
            if (name.Length <= prefix.Length + ext.Length ||
                !name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) ||
                !name.EndsWith(ext, StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }
            var middle = name.AsSpan(prefix.Length, name.Length - prefix.Length - ext.Length);
            if (TryParseBackupSuffix(middle, out string stamp, out int seq))
                entries.Add((stamp, seq, file));
        }
        entries.Sort((a, b) =>
        {
            int cmp = StringComparer.Ordinal.Compare(a.Stamp, b.Stamp);
            return cmp != 0 ? cmp : a.Seq.CompareTo(b.Seq);
        });
        return entries;
    }

    private static void PruneCorruptBackups(string dir, string stem, string ext, int maxBackups)
    {
        if (maxBackups < 1) return;
        var entries = FindCorruptBackups(dir, stem, ext);
        if (entries.Count <= maxBackups) return;
        for (int i = 0; i < entries.Count - maxBackups; i++)
        {
            try { File.Delete(entries[i].Path); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }

    private static bool TryParseBackupSuffix(ReadOnlySpan<char> middle, out string stamp, out int seq)
    {
        stamp = "";
        seq = 0;
        if (middle.Length < 15 || middle[8] != '-') return false;
        for (int i = 0; i < 15; i++)
        {
            if (i != 8 && !char.IsAsciiDigit(middle[i])) return false;
        }
        stamp = middle[..15].ToString();
        if (middle.Length == 15) return true;
        return middle[15] == '.' && middle.Length > 16 &&
            int.TryParse(middle[16..], NumberStyles.None, CultureInfo.InvariantCulture, out seq);
    }
}
