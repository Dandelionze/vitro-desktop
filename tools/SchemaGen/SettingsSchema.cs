using System.Globalization;
using System.Text.Json.Nodes;

namespace Vitro.SchemaGen;

// One key of schema/settings.schema.json, as the generators see it.
internal sealed record SettingKey(
    string Name,
    string Type,
    bool Custom,
    bool Integer,
    bool Round,
    bool OmitWhenEmpty,
    string CsName,
    string? Comment,
    JsonNode? Default,
    double? Min,
    double? Max,
    IReadOnlyList<string> Values,
    string? Fallback,
    int? MaxCount,
    TableNames? DefaultTable,
    string? Unit,
    string? Doc,
    string? DocRange,
    string? DocDefault,
    string Normalize,
    bool IgnoreCase,
    bool Optional)
{
    public bool IsList => Type == "stringArray";
    public bool IsPins => Type == "pins";
    public bool IsTint => Type == "tint";
    public bool IsLanguage => Type == "language";
    public uint DefaultTint => Convert.ToUInt32(DefaultText[1..], 16);

    // A list's default (stringArray keys), for its defaultTable.
    public IReadOnlyList<string> DefaultList => [.. Default!.AsArray().Select(v => v!.GetValue<string>())];
    // The names of its maxCount constant: kMenuBarAppsMax, MenuBarAppsMax.
    public string CppMaxName => "k" + char.ToUpperInvariant(Name[0]) + Name[1..] + "Max";
    public string CsMaxName => char.ToUpperInvariant(Name[0]) + Name[1..] + "Max";

    public bool IsBool => Type == "bool";
    public bool IsNumber => Type == "number";
    public bool IsEnum => Type == "enum";
    public bool IsText => Type == "string";

    public bool DefaultBool => Default!.GetValue<bool>();
    public string DefaultText => Default!.GetValue<string>();
    public string DefaultNumber => Number(Default!.GetValue<double>());
    public string MinText => Number(Min!.Value);
    public string MaxText => Number(Max!.Value);

    public static string Number(double value) => value.ToString("R", CultureInfo.InvariantCulture);
}

// What a table is called on each side.
internal sealed record TableNames(string Cpp, string Cs);

// One of the schema's tables: a list of ids both sides share.
internal sealed record SettingsTable(string Name, TableNames Names, string? Comment, IReadOnlyList<string> Values);

// A widget kind's shapes (dev_docs/02-widget-grid.md §4): compact 1×1; row N×1 and column 1×N with N in
// [Min, Max] (0: none); block from MinCols×MinRows to MaxCols×MaxRows (0: none).
internal sealed record WidgetShapes(bool Compact, int RowMin, int RowMax, int ColumnMin, int ColumnMax,
                                    int BlockMinCols, int BlockMinRows, int BlockMaxCols, int BlockMaxRows)
{
    public bool Allows(int cols, int rows) =>
        cols == 1 && rows == 1 ? Compact
        : rows == 1 ? cols >= RowMin && cols <= RowMax && RowMin > 0
        : cols == 1 ? rows >= ColumnMin && rows <= ColumnMax && ColumnMin > 0
        : BlockMinCols > 0 && cols >= BlockMinCols && cols <= BlockMaxCols && rows >= BlockMinRows && rows <= BlockMaxRows;
}

// A desktop widget kind: its WidgetKind enumerator, its saved name, its shapes.
internal sealed record WidgetKindInfo(string Kind, string Name, WidgetShapes Shapes);

internal sealed record WidgetKinds(string Comment, IReadOnlyList<WidgetKindInfo> Values, int MaxCols, int MaxRows, string GridComment);

// A field of widgets.json both sides read: at the top of the file, or in each widget's entry.
internal sealed record WidgetsFileField(string Name, bool TopLevel, string Type, bool Legacy, string Doc)
{
    public string Pascal => char.ToUpperInvariant(Name[0]) + Name[1..];
}

internal sealed record WidgetsFile(string Comment, IReadOnlyList<WidgetsFileField> Fields, IReadOnlyList<(string Name, int Cols, int Rows)> LegacySizes);

internal sealed record Schema(IReadOnlyList<SettingKey> Keys, IReadOnlyList<SettingsTable> Tables, WidgetKinds Widgets, WidgetsFile WidgetsFile)
{
    public SettingsTable Table(string name) => Tables.FirstOrDefault(t => t.Name == name)
        ?? throw new InvalidDataException($"table {name} is missing");
}

internal static class SettingsSchema
{
    private static readonly string[] Generated = ["bool", "number", "enum", "string", "stringArray", "pins", "tint", "language"];
    private static readonly string[] ListNormalizers = ["Strings", "Folders", "Files"];

    public static Schema Load(string path)
    {
        var root = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
        var schema = new Schema(LoadKeys(root["keys"]!.AsObject()), LoadTables(root["tables"]!.AsObject()),
                                LoadWidgets(root["widgetKinds"]!.AsObject(), root["widgetGrid"]!.AsObject()),
                                LoadWidgetsFile(root["widgetsFile"]!.AsObject()));
        ValidateTables(schema);
        return schema;
    }

    // The shared fields of widgets.json, each once; the old size names, the first of them the one a missing size reads as.
    private static WidgetsFile LoadWidgetsFile(JsonObject o)
    {
        List<WidgetsFileField> fields =
        [
            .. o["fields"]!.AsArray().Select(f => new WidgetsFileField(
                f!["name"]!.GetValue<string>(),
                f["level"]!.GetValue<string>() == "file",
                f["type"]!.GetValue<string>(),
                f["legacy"]?.GetValue<bool>() ?? false,
                f["doc"]!.GetValue<string>())),
        ];
        if (fields.Select(f => f.Name).Distinct().Count() != fields.Count)
            throw new InvalidDataException("widgetsFile: a field appears twice");
        List<(string, int, int)> sizes =
        [
            .. o["legacySizes"]!.AsArray().Select(s => (s![0]!.GetValue<string>(), s[1]!.GetValue<int>(), s[2]!.GetValue<int>())),
        ];
        if (sizes.Count == 0) throw new InvalidDataException("widgetsFile: legacySizes is empty");
        return new WidgetsFile(o["comment"]!.GetValue<string>(), fields, sizes);
    }

    // Each kind once, by enumerator and by name, with at least one shape, all within the grid's cap.
    private static WidgetKinds LoadWidgets(JsonObject o, JsonObject grid)
    {
        int maxCols = grid["maxCols"]!.GetValue<int>(), maxRows = grid["maxRows"]!.GetValue<int>();
        List<WidgetKindInfo> kinds =
        [
            .. o["values"]!.AsArray().Select(v => new WidgetKindInfo(
                v!["kind"]!.GetValue<string>(),
                v["name"]!.GetValue<string>(),
                Shapes(v["name"]!.GetValue<string>(), v["shapes"]!.AsObject(), maxCols, maxRows))),
        ];
        if (kinds.Select(k => k.Name).Distinct().Count() != kinds.Count || kinds.Select(k => k.Kind).Distinct().Count() != kinds.Count)
            throw new InvalidDataException("widgetKinds: a kind or name appears twice");
        return new WidgetKinds(o["comment"]!.GetValue<string>(), kinds, maxCols, maxRows, grid["comment"]!.GetValue<string>());
    }

    private static WidgetShapes Shapes(string name, JsonObject o, int maxCols, int maxRows)
    {
        static (int, int) Pair(JsonNode? n) => n is JsonArray a ? (a[0]!.GetValue<int>(), a[1]!.GetValue<int>()) : (0, 0);
        var (rowMin, rowMax) = Pair(o["row"]);
        var (columnMin, columnMax) = Pair(o["column"]);
        var (blockMin, blockMax) = o["block"] is JsonArray b ? (Pair(b[0]), Pair(b[1])) : ((0, 0), (0, 0));
        var s = new WidgetShapes(o["compact"]?.GetValue<bool>() ?? false, rowMin, rowMax, columnMin, columnMax,
                                 blockMin.Item1, blockMin.Item2, blockMax.Item1, blockMax.Item2);
        string? why =
            o.Select(kv => kv.Key).Except(["compact", "row", "column", "block"]).FirstOrDefault() is { } unknown ? $"unknown shape {unknown}"
            : !s.Compact && s.RowMin == 0 && s.ColumnMin == 0 && s.BlockMinCols == 0 ? "no shape"
            : o["row"] != null && (s.RowMin < 2 || s.RowMax < s.RowMin || s.RowMax > maxCols) ? $"row must be within 2..{maxCols}"
            : o["column"] != null && (s.ColumnMin < 2 || s.ColumnMax < s.ColumnMin || s.ColumnMax > maxRows) ? $"column must be within 2..{maxRows}"
            : o["block"] != null && (s.BlockMinCols < 2 || s.BlockMinRows < 2 || s.BlockMaxCols < s.BlockMinCols || s.BlockMaxRows < s.BlockMinRows ||
                                     s.BlockMaxCols > maxCols || s.BlockMaxRows > maxRows) ? $"block must be within 2×2..{maxCols}×{maxRows}"
            : null;
        return why == null ? s : throw new InvalidDataException($"widget {name}: {why}");
    }

    private static List<SettingsTable> LoadTables(JsonObject tables) =>
    [
        .. tables.Select(kv => new SettingsTable(
            kv.Key,
            Names(kv.Value!.AsObject())!,
            kv.Value!["comment"]?.GetValue<string>(),
            [.. kv.Value!["values"]!.AsArray().Select(v => v!.GetValue<string>())])),
    ];

    private static TableNames? Names(JsonObject? o) =>
        o == null ? null : new TableNames(o["cpp"]!.GetValue<string>(), o["cs"]!.GetValue<string>());

    // The tables and the keys that use them agree: a default list within its table, the fixed menu bar entries
    // and the control actions within theirs, a material key for each surface but Global.
    private static void ValidateTables(Schema s)
    {
        static void Within(IEnumerable<string> part, SettingsTable whole, string what)
        {
            if (part.Except(whole.Values).FirstOrDefault() is { } stray)
                throw new InvalidDataException($"{what}: {stray} is not in table {whole.Name}");
        }
        var items = s.Table("menuBarItems");
        var menuBarKey = s.Keys.Single(k => k.Name == "menuBarItems");
        Within(menuBarKey.DefaultList, items, "menuBarItems default");
        Within(s.Table("menuBarFixedItems").Values, items, "menuBarFixedItems");
        if (menuBarKey.MaxCount != items.Values.Count)
            throw new InvalidDataException($"menuBarItems maxCount {menuBarKey.MaxCount} != {items.Values.Count} entries");
        Within(s.Table("controlActions").Values, s.Table("controlModules"), "controlActions");
        var surfaces = s.Table("materialSurfaces").Values;
        if (surfaces.Count == 0 || surfaces[0] != "Global")
            throw new InvalidDataException("materialSurfaces must start with Global");
        var materialKeys = s.Keys.Where(k => k.Type == "material").Select(k => k.Name).ToList();
        var expected = surfaces.Skip(1).Select(v => "material" + v).ToList();
        if (!materialKeys.SequenceEqual(expected))
            throw new InvalidDataException($"material keys [{string.Join(", ", materialKeys)}] != surfaces [{string.Join(", ", expected)}]");
    }

    // The keys in schema order; the generated ones are every key not marked "codegen": "custom".
    private static List<SettingKey> LoadKeys(JsonObject keys)
    {
        var result = new List<SettingKey>();
        foreach (var (name, node) in keys)
        {
            var o = node!.AsObject();
            string type = o["type"]!.GetValue<string>();
            bool custom = o["codegen"]?.GetValue<string>() == "custom";
            if (!custom && !Generated.Contains(type))
                throw new InvalidDataException($"{name}: type {type} needs \"codegen\": \"custom\"");
            var key = new SettingKey(
                name,
                type,
                custom,
                o["integer"]?.GetValue<bool>() ?? false,
                o["round"]?.GetValue<bool>() ?? false,
                o["omitWhenEmpty"]?.GetValue<bool>() ?? false,
                o["csName"]?.GetValue<string>() ?? char.ToUpperInvariant(name[0]) + name[1..],
                o["comment"]?.GetValue<string>(),
                o["default"]?.DeepClone(),
                o["min"]?.GetValue<double>(),
                o["max"]?.GetValue<double>(),
                o["values"]?.AsArray().Select(v => v!.GetValue<string>()).ToList() ?? [],
                o["fallback"]?.GetValue<string>(),
                o["maxCount"]?.GetValue<int>(),
                Names(o["defaultTable"]?.AsObject()),
                o["unit"]?.GetValue<string>(),
                o["doc"]?.GetValue<string>() ?? throw new InvalidDataException($"{name}: doc is required (SETTINGS-PROTOCOL.md)"),
                o["docRange"]?.GetValue<string>(),
                o["docDefault"]?.GetValue<string>(),
                o["normalize"]?.GetValue<string>() ?? "Strings",
                o["compare"]?.GetValue<string>() == "ignoreCase",
                o["optional"]?.GetValue<bool>() ?? false);
            if (!custom) Validate(key);
            result.Add(key);
        }
        return result;
    }

    private static void Validate(SettingKey k)
    {
        if (k.IsPins)
        {
            if (k.MaxCount == null) throw new InvalidDataException($"{k.Name}: pins need a maxCount");
            if (k.Optional != (k.Default == null)) throw new InvalidDataException($"{k.Name}: optional pins default to null, the others to []");
            return;
        }
        if (k.Default == null) throw new InvalidDataException($"{k.Name}: a default is required");
        if (k.IsList && !ListNormalizers.Contains(k.Normalize))
            throw new InvalidDataException($"{k.Name}: normalize {k.Normalize} is none of {string.Join(", ", ListNormalizers)}");
        if (k.IsList && k.Normalize != "Strings" && k.MaxCount == null)
            throw new InvalidDataException($"{k.Name}: normalize {k.Normalize} needs a maxCount");
        if (k.IsTint && !(k.DefaultText.Length == 7 && k.DefaultText[0] == '#' && k.DefaultText[1..].All(char.IsAsciiHexDigit)))
            throw new InvalidDataException($"{k.Name}: a tint's default is #RRGGBB");
        if (k.IsNumber && (k.Min == null || k.Max == null)) throw new InvalidDataException($"{k.Name}: min and max are required");
        if (k.IsEnum && (k.Values.Count == 0 || k.Fallback == null)) throw new InvalidDataException($"{k.Name}: values and fallback are required");
        if ((k.Integer || k.Round) && !k.IsNumber) throw new InvalidDataException($"{k.Name}: integer and round apply to numbers");
        if (k.OmitWhenEmpty && !k.IsEnum) throw new InvalidDataException($"{k.Name}: omitWhenEmpty applies to enums");
    }
}
