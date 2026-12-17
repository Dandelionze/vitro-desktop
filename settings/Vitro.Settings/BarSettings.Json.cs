using System.Globalization;
using System.Text.Json.Nodes;

namespace Vitro.Settings;

internal sealed partial class BarSettings
{
    public JsonObject ToJson()
    {
        var o = new JsonObject { ["version"] = CurrentVersion };
        WriteFields(o);
        // The hand-written keys (schema/settings.schema.json marks them "codegen": "custom").
        o["notifyListener"] = NotifyListener;
        o["barDodge"] = BarDodge;
        o["controlRows"] = StringsJson(ControlRows);
        o["menuBarItems"] = StringsJson(MenuBarItems);
        // Every surface's key, null while it takes the global material (a patch then says so too).
        for (int i = 1; i < MaterialKeys.Length; i++)
            o[MaterialKeys[i]!] = Materials[i] is { } m ? MaterialJson(m) : null;
        return o;
    }

    // Missing or malformed keys keep the values of `fallback`.
    public static BarSettings FromJson(JsonObject? o, BarSettings fallback)
    {
        var s = new BarSettings();
        var f = fallback;
        ReadFields(o, s, f);
        // The hand-written keys (schema/settings.schema.json marks them "codegen": "custom").
        ReadMaterialsJson(o, s, f); // after the global material: theirs start from it
        // Version 1 files saved the old default (off): from version 2 it is on (as in the core).
        bool v1 = o?["version"] is JsonValue ver && ver.TryGetValue(out double vn) && vn < 2;
        s.NotifyListener = v1 ? f.NotifyListener : ReadFlag(o, "notifyListener", f.NotifyListener);
        // Before barDodge, autoHide "dodge" said the same.
        bool dodge = o?["autoHide"] is JsonValue ah && ah.TryGetValue(out string? autoHide) && autoHide == "dodge" && o["barDodge"] == null;
        s.BarDodge = ReadFlag(o, "barDodge", dodge || f.BarDodge);
        var menuBarItems = ReadStringArray(o, "menuBarItems", f.MenuBarItems);
        s.MenuBarItems = [.. MenuBarItemIds.Where(id => MenuBarFixedItemIds.Contains(id) || menuBarItems.Contains(id) ||
            (id == "vitro" && menuBarItems.Contains("atrium")))];
        // The rows; before them, a list of modules two to a row (controlModules), read into rows.
        if (o?.ContainsKey("controlRows") == true)
            s.ControlRows = Settings.ControlRows.Normalize(ReadStringArray(o, "controlRows", f.ControlRows));
        else if (o?.ContainsKey("controlModules") == true)
            s.ControlRows = Settings.ControlRows.FromModules(ReadStringArray(o, "controlModules", ["stage"]));
        else
            s.ControlRows = Settings.ControlRows.Normalize(f.ControlRows);
        return s;
    }

    // ---- the materials ----

    private static JsonObject MaterialJson(GlassMaterial m) => new()
    {
        ["preset"] = m.Preset,
        ["transparency"] = m.Transparency,
        ["blur"] = m.Blur,
        ["refraction"] = m.Refraction,
        ["edge"] = m.Edge,
        ["dispersion"] = m.Dispersion,
        ["highlight"] = m.Highlight,
        ["shadow"] = m.Shadow,
        ["tint"] = TintText(m.Tint),
    };

    // A surface's own material: an object (its missing values the global material's), null (none: the
    // global one), anything else or no key keeps `fallback`'s. Clamped to the global material's ranges.
    private static void ReadMaterialsJson(JsonObject? o, BarSettings s, BarSettings f)
    {
        for (int i = 1; i < MaterialKeys.Length; i++)
        {
            string key = MaterialKeys[i]!;
            s.Materials[i] = f.Materials[i];
            if (o == null || !o.TryGetPropertyValue(key, out var node)) continue;
            if (node == null) { s.Materials[i] = null; continue; }
            if (node is not JsonObject m) continue;
            var g = s.GlobalMaterial;
            double Num(string k, double d) => m[k] is JsonValue v && v.TryGetValue(out double x) && double.IsFinite(x) ? x : d;
            string preset = m["preset"] is JsonValue pv && pv.TryGetValue(out string? p) && p != null ? p : g.Preset;
            s.Materials[i] = new GlassMaterial(
                preset is "liquid" or "frosted" ? preset : "custom",
                Math.Clamp(Num("transparency", g.Transparency), 0, 1),
                Math.Clamp(Num("blur", g.Blur), 0, 1),
                Math.Clamp(Num("refraction", g.Refraction), 0, 60),
                Math.Clamp(Num("edge", g.Edge), 1, 80),
                Math.Clamp(Num("dispersion", g.Dispersion), 0, 0.5),
                Math.Clamp(Num("highlight", g.Highlight), 0, 1),
                Math.Clamp(Num("shadow", g.Shadow), 0, 1),
                ReadTint(m, "tint", g.Tint));
        }
    }

    // ---- the values the generated code reads and writes (BarSettings.g.cs), beyond bool, number and text ----

    // A colour "#RRGGBB" under `key`, else `fallback`.
    private static uint ReadTint(JsonObject? o, string key, uint fallback) =>
        (o?[key] is JsonValue t && t.TryGetValue(out string? ts) && ts is { Length: 7 } && ts[0] == '#' &&
         ts.Skip(1).All(char.IsAsciiHexDigit) &&
         uint.TryParse(ts.AsSpan(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out uint tint)
            ? tint
            : fallback) & 0xFFFFFFu;

    private static string TintText(uint tint) => "#" + tint.ToString("X6", CultureInfo.InvariantCulture);

    // A locale tag, else auto; the old zh is zh-Hans.
    // Only the interface languages Vitro ships (locales/manifest.json): any other value, a language
    // dropped since (ru, tr), follows Windows again. The old "zh" reads as zh-Hans.
    private static string NormalizeLanguage(string language) =>
        language == "zh" ? "zh-Hans" : language is "en" or "zh-Hans" ? language : "auto";

    // The strings of the array under `key` (other values skipped); null when it is no array.
    private static List<string>? RawStrings(JsonObject? o, string key)
    {
        if (o?[key] is not JsonArray array) return null;
        var items = new List<string>();
        foreach (var node in array)
        {
            if (node is JsonValue value && value.TryGetValue(out string? item) && item != null)
                items.Add(item);
        }
        return items;
    }

    private static List<string> ReadStringArray(JsonObject? o, string key, List<string> fallback) =>
        NormalizeStrings(RawStrings(o, key) ?? fallback);

    // Each entry trimmed of ASCII white space, the empty ones dropped, at most `maxCount`.
    private static List<string> NormalizeStrings(IEnumerable<string> raw, int maxCount = int.MaxValue)
    {
        const string AsciiWs = " \t\r\n\v\f";
        var result = new List<string>();
        foreach (string item in raw)
        {
            if (result.Count >= maxCount) break;
            string trimmed = item.AsSpan().Trim(AsciiWs).ToString();
            if (trimmed.Length > 0) result.Add(trimmed);
        }
        return result;
    }

    // Folder paths: as NormalizeStrings, trailing slashes dropped (not a root's), each folder once.
    private static List<string> NormalizeFolders(IEnumerable<string> raw, int maxCount) => NormalizePaths(raw, true, maxCount);

    // File paths: as NormalizeStrings, each file once.
    private static List<string> NormalizeFiles(IEnumerable<string> raw, int maxCount) => NormalizePaths(raw, false, maxCount);

    private static bool IsFolderRootSlash(ReadOnlySpan<char> path)
    {
        if (path.Length == 1) return path[0] is '\\' or '/';
        if (path.Length == 2) return path[0] == '\\' && path[1] == '\\';
        if (path.Length == 3) return char.IsAsciiLetter(path[0]) && path[1] == ':' && path[2] is '\\' or '/';
        if (path.Length == 7 && (path.StartsWith(@"\\?\") || path.StartsWith(@"\\.\")))
            return char.IsAsciiLetter(path[4]) && path[5] == ':' && path[6] is '\\' or '/';
        return false;
    }

    private static List<string> NormalizePaths(IEnumerable<string> raw, bool trimTrailingSlashes, int maxCount)
    {
        var trimmed = NormalizeStrings(raw);
        var result = new List<string>(Math.Min(trimmed.Count, maxCount));
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string item in trimmed)
        {
            var span = item.AsSpan();
            if (trimTrailingSlashes)
            {
                while (span.Length > 0 && span[^1] is '\\' or '/' && !IsFolderRootSlash(span))
                    span = span[..^1];
                if (span.Length == 0) continue;
            }
            string norm = span.ToString();
            string dedupeKey = norm.Replace('/', '\\');
            if (seen.Add(dedupeKey))
            {
                result.Add(norm);
                if (result.Count >= maxCount) break;
            }
        }
        return result;
    }

    private static JsonArray StringsJson(List<string> list)
    {
        var array = new JsonArray();
        foreach (string item in list)
            array.Add(item);
        return array;
    }

    // Pinned apps (pins, menuBarApps) under `key`, else `fallback`'s; at most `maxCount`.
    private static List<PinnedApp> ReadPinList(JsonObject? o, string key, List<PinnedApp> fallback, int maxCount)
    {
        if (o?[key] is not JsonArray array) return [.. fallback.Take(maxCount)];
        var pins = ReadPins(array);
        if (pins.Count > maxCount) pins.RemoveRange(maxCount, pins.Count - maxCount);
        return pins;
    }

    // As ReadPinList, null (never saved) kept when there is no array and `fallback` is null.
    private static List<PinnedApp>? ReadOptionalPinList(JsonObject? o, string key, List<PinnedApp>? fallback, int maxCount) =>
        o?[key] is JsonArray || fallback != null ? ReadPinList(o, key, fallback ?? [], maxCount) : null;

    // Pins as settings.json keeps them: entries without a path or an AUMID dropped.
    private static List<PinnedApp> ReadPins(JsonArray arr)
    {
        var pins = new List<PinnedApp>();
        foreach (var node in arr)
        {
            if (node is not JsonObject e) continue;
            string PinStr(string k) => e[k] is JsonValue v && v.TryGetValue(out string? x) && x != null ? x : "";
            bool? multiple = e["multipleWindows"] is JsonValue flag && flag.TryGetValue(out bool value) ? value : null;
            var pin = new PinnedApp(PinStr("name"), PinStr("path"), PinStr("args"), PinStr("aumid"), multiple);
            if (pin.Path.Length > 0 || pin.Aumid.Length > 0) pins.Add(pin);
        }
        return pins;
    }

    private static JsonArray PinsJson(IEnumerable<PinnedApp> pins)
    {
        var a = new JsonArray();
        foreach (var p in pins)
        {
            var pin = new JsonObject { ["name"] = p.Name, ["path"] = p.Path, ["args"] = p.Args, ["aumid"] = p.Aumid };
            if (p.MultipleWindows is bool multiple) pin["multipleWindows"] = multiple;
            a.Add(pin);
        }
        return a;
    }
}
