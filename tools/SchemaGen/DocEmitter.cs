using System.Text;
using System.Text.Json.Nodes;

namespace Vitro.SchemaGen;

// The key table of docs/SETTINGS-PROTOCOL.md, between its two markers. The type, range and default columns come
// from the key itself (docRange / docDefault where words say more than the schema can); the description is its doc.
internal static class DocEmitter
{
    public const string Path = "docs/SETTINGS-PROTOCOL.md";
    private const string Begin =
        "<!-- 键表由 tools/SchemaGen 从 schema/settings.schema.json 生成，勿手改：改 schema 后运行 dotnet run --project tools/SchemaGen -->";
    private const string End = "<!-- 键表结束 -->";

    // The document with its table written anew; the text around the markers is kept.
    public static string Rewrite(string document, IReadOnlyList<SettingKey> keys)
    {
        int begin = document.IndexOf(Begin, StringComparison.Ordinal);
        int end = document.IndexOf(End, StringComparison.Ordinal);
        if (begin < 0 || end < begin) throw new InvalidDataException($"{Path}: the key table's markers are missing");
        var b = new StringBuilder(document[..(begin + Begin.Length)]).Append('\n');
        b.Append("| 键 | 类型 | 范围 | 默认（液态，参照 macOS Liquid Glass） | 说明 |\n");
        b.Append("| --- | --- | --- | --- | --- |\n");
        foreach (var k in keys)
        {
            foreach (string cell in new[] { $"`{k.Name}`", Type(k), Range(k), Default(k), k.Doc! })
                b.Append(cell.Length == 0 ? "| " : $"| {cell} ");
            b.Append("|\n");
        }
        return b.Append(document[end..]).ToString();
    }

    private static string Type(SettingKey k) => k.Type switch
    {
        "bool" => "bool",
        "number" => "number",
        "stringArray" => "string[]",
        "pins" => "object[]",
        "material" => "object / null",
        _ => "string",
    };

    private static string Range(SettingKey k)
    {
        if (k.DocRange != null) return k.DocRange;
        return k.Type switch
        {
            "number" => $"{k.MinText}–{k.MaxText}{(k.Unit is { } u ? " " + u : "")}{(k.Round ? "，四舍五入为整数" : "")}",
            "enum" => string.Join(" / ", k.Values.Select(v => $"`{v}`")),
            "stringArray" or "pins" when k.MaxCount is { } max => $"最多 {max} 项",
            _ => "",
        };
    }

    private static string Default(SettingKey k)
    {
        if (k.DocDefault != null) return k.DocDefault;
        return k.Default switch
        {
            null => "null",
            JsonArray a => $"`{Json(a)}`",
            JsonValue v when v.TryGetValue(out bool flag) => flag ? "true" : "false",
            JsonValue v when v.TryGetValue(out double number) => SettingKey.Number(number),
            JsonValue v => $"`{(v.GetValue<string>() is { Length: > 0 } text ? text : "\"\"")}`",
            _ => "",
        };
    }

    private static string Json(JsonArray a) => "[" + string.Join(", ", a.Select(x => $"\"{x!.GetValue<string>()}\"")) + "]";
}
