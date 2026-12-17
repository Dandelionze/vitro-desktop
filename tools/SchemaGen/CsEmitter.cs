using System.Text;

namespace Vitro.SchemaGen;

// settings/Vitro.Settings/BarSettings.g.cs: the generated keys' properties, JSON reading and writing, and comparison.
internal static class CsEmitter
{
    public const string Path = "settings/Vitro.Settings/BarSettings.g.cs";

    public static string Source(Schema schema)
    {
        var gen = schema.Keys.Where(k => !k.Custom).ToList();
        var b = new StringBuilder();
        b.Append(Banner.Cs);
        b.Append("""
            #nullable enable
            using System.Text.Json.Nodes;

            namespace Vitro.Settings;

            """);
        b.Append('\n').Append(TablesEmitter.CsEnum(schema));
        b.Append("internal sealed partial class BarSettings\n{\n");
        b.Append(TablesEmitter.CsMembers(schema)).Append('\n');
        foreach (var k in gen)
            b.Append(Banner.Commented("    ", Property(k), k.Comment));

        b.Append("\n    // Reads the generated keys: missing or malformed ones keep `f`'s values; out of range or unknown ones are fixed.\n");
        b.Append("    private static void ReadFields(JsonObject? o, BarSettings s, BarSettings f)\n    {\n");
        foreach (var k in gen)
            b.Append($"        s.{k.CsName} = {Read(k)};\n");
        b.Append("    }\n\n    // Writes every generated key, in schema order (an empty enum marked omitWhenEmpty is left out).\n");
        b.Append("    private void WriteFields(JsonObject o)\n    {\n");
        foreach (var k in gen)
            b.Append("        ").Append(Write(k)).Append('\n');
        b.Append("    }\n\n    private bool SameFields(BarSettings o) =>\n");
        b.Append(string.Join(" &&\n", gen.Select(k => "        " + Same(k)))).Append(";\n");
        b.Append("\n    // The generated lists copied, for Clone: the copy shares none with this.\n");
        b.Append("    private void CloneFields(BarSettings copy)\n    {\n");
        foreach (var k in gen.Where(k => k.IsList || k.IsPins))
        {
            b.Append(k.Optional
                ? $"        copy.{k.CsName} = {k.CsName} == null ? null : [.. {k.CsName}];\n"
                : $"        copy.{k.CsName} = [.. {k.CsName}];\n");
        }
        b.Append("    }\n");
        b.Append(Helpers);
        return b.ToString();
    }

    private static string Property(SettingKey k) => k.Type switch
    {
        "bool" => $"public bool {k.CsName} {{ get; set; }}{(k.DefaultBool ? " = true;" : "")}",
        "number" when k.Integer => $"public int {k.CsName} {{ get; set; }} = {k.DefaultNumber};",
        "number" => $"public double {k.CsName} {{ get; set; }} = {k.DefaultNumber};",
        "stringArray" when k.DefaultTable is { } t => $"public List<string> {k.CsName} {{ get; set; }} = [.. {t.Cs}];",
        "stringArray" => $"public List<string> {k.CsName} {{ get; set; }} = [{string.Join(", ", k.DefaultList.Select(Quote))}];",
        "pins" when k.Optional => $"public List<PinnedApp>? {k.CsName} {{ get; set; }}",
        "pins" => $"public List<PinnedApp> {k.CsName} {{ get; set; }} = [];",
        "tint" => $"public uint {k.CsName} {{ get; set; }} = 0x{k.DefaultTint:X6};",
        _ => $"public string {k.CsName} {{ get; set; }} = {Quote(k.DefaultText)};",
    };

    private static string Write(SettingKey k)
    {
        string key = $"o[{Quote(k.Name)}]", v = k.CsName;
        return k.Type switch
        {
            "number" when k.Integer => $"{key} = (double){v};",
            "enum" when k.OmitWhenEmpty => $"if ({v}.Length > 0) {key} = {v};",
            "stringArray" => $"{key} = StringsJson({v});",
            "pins" when k.Optional => $"if ({v} != null) {key} = PinsJson({v});",
            "pins" => $"{key} = PinsJson({v});",
            "tint" => $"{key} = TintText({v});",
            _ => $"{key} = {v};",
        };
    }

    private static string Same(SettingKey k) => k.Type switch
    {
        "stringArray" when k.IgnoreCase => $"{k.CsName}.SequenceEqual(o.{k.CsName}, StringComparer.OrdinalIgnoreCase)",
        "stringArray" or "pins" when !k.Optional => $"{k.CsName}.SequenceEqual(o.{k.CsName})",
        "pins" => $"({k.CsName} == o.{k.CsName} || ({k.CsName} != null && o.{k.CsName} != null && {k.CsName}.SequenceEqual(o.{k.CsName})))",
        _ => $"{k.CsName} == o.{k.CsName}",
    };

    private static string Read(SettingKey k)
    {
        string key = Quote(k.Name), f = "f." + k.CsName;
        return k.Type switch
        {
            "bool" => $"ReadFlag(o, {key}, {f})",
            "number" when k.Integer => $"ReadInteger(o, {key}, {f}, {k.MinText}, {k.MaxText})",
            "number" when k.Round => $"Math.Round(ReadNumber(o, {key}, {f}, {k.MinText}, {k.MaxText}), MidpointRounding.AwayFromZero)",
            "number" => $"ReadNumber(o, {key}, {f}, {k.MinText}, {k.MaxText})",
            "enum" => $"ReadEnum(o, {key}, {f}, {Quote(k.Fallback!)}, [{string.Join(", ", k.Values.Select(Quote))}])",
            "stringArray" => $"Normalize{k.Normalize}(RawStrings(o, {key}) ?? {f}{(k.MaxCount != null ? ", " + k.CsMaxName : "")})",
            "pins" when k.Optional => $"ReadOptionalPinList(o, {key}, {f}, {k.CsMaxName})",
            "pins" => $"ReadPinList(o, {key}, {f}, {k.CsMaxName})",
            "tint" => $"ReadTint(o, {key}, {f})",
            "language" => $"NormalizeLanguage(ReadText(o, {key}, {f}))",
            _ => $"ReadText(o, {key}, {f})",
        };
    }

    private static string Quote(string text) => "\"" + text.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";

    private const string Helpers = """

            private static bool ReadFlag(JsonObject? o, string key, bool fallback) =>
                o?[key] is JsonValue v && v.TryGetValue(out bool b) ? b : fallback;

            private static string ReadText(JsonObject? o, string key, string fallback) =>
                o?[key] is JsonValue v && v.TryGetValue(out string? text) && text != null ? text : fallback;

            private static double ReadNumber(JsonObject? o, string key, double fallback, double min, double max) =>
                Math.Clamp(o?[key] is JsonValue v && v.TryGetValue(out double x) && double.IsFinite(x) ? x : fallback, min, max);

            private static int ReadInteger(JsonObject? o, string key, int fallback, double min, double max) =>
                (int)Math.Round(ReadNumber(o, key, fallback, min, max), MidpointRounding.AwayFromZero);

            private static string ReadEnum(JsonObject? o, string key, string fallback, string unknown, string[] values) =>
                ReadText(o, key, fallback) is var text && values.Contains(text) ? text : unknown;
        }

        """;
}
