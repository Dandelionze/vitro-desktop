using System.Text.Json.Nodes;

namespace Vitro.Settings;

// Pictures the core draws for the app (widget-face, docs/SETTINGS-PROTOCOL.md, dev_docs/06-core-previews.md):
// a widget's face as the desktop shows it, so the app does not draw it a second time.
internal sealed partial class CoreClient
{
    private static readonly TimeSpan FaceTimeout = TimeSpan.FromSeconds(8); // the core gives its UI thread 5 s

    // The face of a `kind` widget `cols` × `rows` cells, in dark or light ink, `scale` px per DIP, as PNG
    // bytes (clear around and under its content: the app draws the glass), with `example` (WidgetExamples)
    // in place of the core's own data; null when the core did not draw it.
    internal async Task<byte[]?> WidgetFaceAsync(string kind, int cols, int rows, bool darkInk, double scale, JsonObject? example)
    {
        var r = await RequestAsync(new JsonObject
        {
            ["op"] = "widget-face",
            ["kind"] = kind,
            ["cols"] = cols,
            ["rows"] = rows,
            ["dark"] = darkInk,
            ["scale"] = Math.Clamp(scale, 0.5, 4),
            ["example"] = example,
        }, FaceTimeout);
        if (r?["op"]?.GetValue<string>() != "face" || r["png"]?.GetValue<string>() is not { Length: > 0 } png)
        {
            if (r != null) AppLog.Warn($"settings: the core drew no {kind} face ({r["message"]?.GetValue<string>()})");
            return null;
        }
        try
        {
            return Convert.FromBase64String(png);
        }
        catch (FormatException e)
        {
            AppLog.Error("settings: the core's widget face is not base64", e);
            return null;
        }
    }

    // The widget saved at (`col`, `row`) of `display`, as widgets.json has it: resized to `cols` × `rows`, or
    // removed. Null on success; else the core's message, or that Vitro is not running.
    internal async Task<string?> ResizeWidgetAsync(string display, int col, int row, int cols, int rows) =>
        ErrorOf(await RequestAsync(new JsonObject
        {
            ["op"] = "widget-resize",
            ["display"] = display,
            ["col"] = col,
            ["row"] = row,
            ["cols"] = cols,
            ["rows"] = rows,
        }));

    internal async Task<string?> RemoveWidgetAsync(string display, int col, int row) =>
        ErrorOf(await RequestAsync(new JsonObject { ["op"] = "widget-remove", ["display"] = display, ["col"] = col, ["row"] = row }));

}
