using System.Text;

namespace Vitro.SchemaGen;

// The desktop widgets' kinds: native/core/ui/widget_kinds.g.h (WidgetKind, their names and shapes, which
// widget_registry.cpp puts in its rows; the grid's cap) and settings/Vitro.Settings/WidgetKinds.g.cs.
internal static class WidgetsEmitter
{
    public const string HeaderPath = "native/core/ui/widget_kinds.g.h";
    public const string CsPath = "settings/Vitro.Settings/WidgetKinds.g.cs";

    public static string Header(WidgetKinds w)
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
        b.Append($"\n// {w.Comment}.\n");
        b.Append("enum class WidgetKind {\n");
        foreach (var k in w.Values)
            b.Append($"    {k.Kind},\n");
        b.Append("};\n");
        b.Append($"inline constexpr size_t kWidgetKindCount = {w.Values.Count};\n\n");
        b.Append("// By WidgetKind: the name widgets.json and the settings app's add-widget request use.\n");
        b.Append("inline constexpr const wchar_t* kWidgetKindNames[kWidgetKindCount] = {\n");
        foreach (var k in w.Values)
            b.Append($"    L\"{k.Name}\",\n");
        b.Append("};\n\n");
        b.Append($"// {w.GridComment}.\n");
        b.Append($"inline constexpr int kWidgetMaxCols = {w.MaxCols};\n");
        b.Append($"inline constexpr int kWidgetMaxRows = {w.MaxRows};\n\n");
        b.Append("""
            // A kind's shapes (dev_docs/02-widget-grid.md §4): compact 1×1; row N×1 and column 1×N, N from min to max;
            // block from minCols×minRows to maxCols×maxRows. A zero: not that shape.
            struct WidgetShapes {
                bool compact;
                uint8_t rowMin, rowMax, columnMin, columnMax, blockMinCols, blockMinRows, blockMaxCols, blockMaxRows;

                constexpr bool Allows(int cols, int rows) const
                {
                    if (cols == 1 && rows == 1)
                        return compact;
                    if (rows == 1)
                        return rowMin > 0 && cols >= rowMin && cols <= rowMax;
                    if (cols == 1)
                        return columnMin > 0 && rows >= columnMin && rows <= columnMax;
                    return blockMinCols > 0 && cols >= blockMinCols && cols <= blockMaxCols && rows >= blockMinRows && rows <= blockMaxRows;
                }
            };

            // By WidgetKind: its shapes.
            inline constexpr WidgetShapes kWidgetKindShapes[kWidgetKindCount] = {

            """);
        foreach (var k in w.Values)
        {
            var s = k.Shapes;
            b.Append($"    {{{(s.Compact ? "true" : "false")}, {s.RowMin}, {s.RowMax}, {s.ColumnMin}, {s.ColumnMax}, ");
            b.Append($"{s.BlockMinCols}, {s.BlockMinRows}, {s.BlockMaxCols}, {s.BlockMaxRows}}}, // {k.Name}: {Describe(s)}\n");
        }
        b.Append("""
            };

            // clang-format on

            } // namespace vitro

            """);
        return b.ToString();
    }

    public static string Cs(WidgetKinds w)
    {
        var b = new StringBuilder();
        b.Append(Banner.Cs);
        b.Append("""
            #nullable enable
            namespace Vitro.Settings;

            """);
        b.Append($"\n// {w.Comment}.\n");
        b.Append("internal static class WidgetKinds\n{\n");
        b.Append($"    // {w.GridComment}.\n");
        b.Append($"    public const int MaxCols = {w.MaxCols};\n");
        b.Append($"    public const int MaxRows = {w.MaxRows};\n\n");
        b.Append("    // By the core's WidgetKind: the name widgets.json and the add-widget request use.\n");
        b.Append("    public static readonly string[] Names =\n    [\n");
        foreach (var k in w.Values)
            b.Append($"        \"{k.Name}\",\n");
        b.Append("    ];\n\n");
        b.Append("""
                // A kind's shapes (dev_docs/02-widget-grid.md §4), as the core's WidgetShapes. A zero: not that shape.
                private sealed record Shapes(bool Compact, int RowMin, int RowMax, int ColumnMin, int ColumnMax,
                                             int BlockMinCols, int BlockMinRows, int BlockMaxCols, int BlockMaxRows)
                {
                    public bool Allows(int cols, int rows) =>
                        cols == 1 && rows == 1 ? Compact
                        : rows == 1 ? RowMin > 0 && cols >= RowMin && cols <= RowMax
                        : cols == 1 ? ColumnMin > 0 && rows >= ColumnMin && rows <= ColumnMax
                        : BlockMinCols > 0 && cols >= BlockMinCols && cols <= BlockMaxCols && rows >= BlockMinRows && rows <= BlockMaxRows;
                }

                private static readonly Dictionary<string, Shapes> ShapesOf = new()
                {

            """);
        foreach (var k in w.Values)
        {
            var s = k.Shapes;
            b.Append($"        [\"{k.Name}\"] = new({(s.Compact ? "true" : "false")}, {s.RowMin}, {s.RowMax}, {s.ColumnMin}, {s.ColumnMax}, ");
            b.Append($"{s.BlockMinCols}, {s.BlockMinRows}, {s.BlockMaxCols}, {s.BlockMaxRows}), // {Describe(s)}\n");
        }
        b.Append("""
                };

                // Whether a kind comes in `cols` × `rows`; a kind the core does not know is not held back here.
                public static bool Supports(string kind, int cols, int rows) => !ShapesOf.TryGetValue(kind, out Shapes? shapes) || shapes.Allows(cols, rows);
            }

            """);
        return b.ToString();
    }

    private static string Describe(WidgetShapes s)
    {
        var parts = new List<string>();
        if (s.Compact) parts.Add("compact");
        if (s.RowMin > 0) parts.Add($"row {s.RowMin}–{s.RowMax}");
        if (s.ColumnMin > 0) parts.Add($"column {s.ColumnMin}–{s.ColumnMax}");
        if (s.BlockMinCols > 0) parts.Add($"block {s.BlockMinCols}×{s.BlockMinRows}–{s.BlockMaxCols}×{s.BlockMaxRows}");
        return string.Join(", ", parts);
    }
}
