using System.Text;

namespace Vitro.SchemaGen;

// The schema's tables, the lists' defaults and limits, and the material surfaces: native/core/settings_tables.g.h,
// and the members of BarSettings.g.cs that hold the same.
internal static class TablesEmitter
{
    public const string HeaderPath = "native/core/settings_tables.g.h";
    private const int Width = 120;

    public static string Header(Schema s)
    {
        var b = new StringBuilder();
        b.Append(Banner.Cpp);
        b.Append("""
            #pragma once

            #include <cstddef>
            #include <cstdint>

            namespace vitro {

            // clang-format off: laid out as generated

            """);
        b.Append('\n');
        foreach (var t in s.Tables.Where(t => t.Name != "materialSurfaces"))
            CppList(b, t.Comment, t.Names.Cpp, t.Values);
        foreach (var k in s.Keys.Where(k => k.DefaultTable != null))
            CppList(b, $"The default of {k.Name}{(k.Comment is { } c ? ": " + c : "")}", k.DefaultTable!.Cpp, k.DefaultList);
        b.Append("// The most entries each list keeps (its maxCount).\n");
        foreach (var k in s.Keys.Where(k => k.MaxCount != null))
            b.Append($"inline constexpr size_t {k.CppMaxName} = {k.MaxCount};\n");
        var surfaces = s.Table("materialSurfaces");
        b.Append($"\n// {surfaces.Comment}.\n");
        b.Append($"enum class {surfaces.Names.Cpp} : uint8_t {{ {string.Join(", ", surfaces.Values)} }};\n");
        b.Append($"inline constexpr size_t kMaterialSurfaces = {surfaces.Values.Count};\n");
        b.Append("inline constexpr const wchar_t* kMaterialKeys[kMaterialSurfaces] = {\n");
        Wrap(b, surfaces.Values.Select((v, i) => i == 0 ? "nullptr" : $"L\"material{v}\""), "    ");
        b.Append("""
            };

            // clang-format on

            } // namespace vitro

            """);
        return b.ToString();
    }

    // The members BarSettings.g.cs adds for the tables (and the enum it declares beside the class).
    public static string CsMembers(Schema s)
    {
        var b = new StringBuilder();
        foreach (var t in s.Tables.Where(t => t.Name != "materialSurfaces"))
            CsList(b, t.Comment, t.Names.Cs, t.Values);
        foreach (var k in s.Keys.Where(k => k.DefaultTable != null))
            CsList(b, $"The default of {k.Name}", k.DefaultTable!.Cs, k.DefaultList);
        b.Append("    // The most entries each list keeps (its maxCount).\n");
        foreach (var k in s.Keys.Where(k => k.MaxCount != null))
            b.Append($"    public const int {k.CsMaxName} = {k.MaxCount};\n");
        var surfaces = s.Table("materialSurfaces");
        var keys = surfaces.Values.Select((v, i) => i == 0 ? "null" : $"\"material{v}\"");
        b.Append("    // The surfaces' own materials in settings.json, by MaterialSurface.\n");
        b.Append($"    public static readonly string?[] MaterialKeys = [{string.Join(", ", keys)}];\n");
        return b.ToString();
    }

    public static string CsEnum(Schema s)
    {
        var surfaces = s.Table("materialSurfaces");
        return $"// {surfaces.Comment}.\ninternal enum {surfaces.Names.Cs} {{ {string.Join(", ", surfaces.Values)} }}\n\n";
    }

    private static void CppList(StringBuilder b, string? comment, string name, IReadOnlyList<string> values)
    {
        if (comment != null) b.Append($"// {comment}.\n");
        b.Append($"inline constexpr const wchar_t* {name}[] = {{\n");
        Wrap(b, values.Select(v => $"L\"{v}\""), "    ");
        b.Append("};\n\n");
    }

    private static void CsList(StringBuilder b, string? comment, string name, IReadOnlyList<string> values)
    {
        if (comment != null) b.Append($"    // {comment}.\n");
        b.Append($"    public static readonly string[] {name} =\n    [\n");
        Wrap(b, values.Select(v => $"\"{v}\""), "        ");
        b.Append("    ];\n");
    }

    // Items, a comma after each, as many to a line as fit the width.
    private static void Wrap(StringBuilder b, IEnumerable<string> items, string indent)
    {
        var line = new StringBuilder(indent);
        foreach (string item in items)
        {
            if (line.Length > indent.Length && line.Length + item.Length + 2 > Width)
            {
                b.Append(line.ToString().TrimEnd()).Append('\n');
                line.Clear().Append(indent);
            }
            line.Append(item).Append(", ");
        }
        if (line.Length > indent.Length) b.Append(line.ToString().TrimEnd()).Append('\n');
    }
}
