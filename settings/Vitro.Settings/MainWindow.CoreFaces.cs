using System.Runtime.CompilerServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Text.Json.Nodes;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Storage.Streams;

namespace Vitro.Settings;

// Widget faces for the gallery and the map, drawn by the core (widget-face, dev_docs/06-core-previews.md)
// over the app's own glass. The app draws none itself: until the core's picture comes, and while the
// core is not running, the glass stands empty. What the core has not got, the app sends with the
// request (WidgetExamples).
public sealed partial class MainWindow
{
    private const int MaxCoreFaces = 160;

    private readonly Dictionary<string, BitmapImage> _coreFaces = [];
    private readonly ConditionalWeakTable<Viewbox, string> _faceWanted = []; // the picture each face waits for

    // Shows a `kind` face of the legacy `size` in `face`, drawn `shownWidth` DIP wide, for this `state`
    // (what else changes the face: material, place, minute): the core's picture once it has one.
    private void ShowFace(Viewbox face, string kind, string size, bool darkInk, string state, double shownWidth, IReadOnlyList<string>? cities = null)
    {
        var (cols, rows) = WidgetsFile.LegacySpan(size);
        var (w, h) = WidgetFaces.Size(size);
        double raster = face.XamlRoot?.RasterizationScale ?? 1;
        // Half steps, so a card a pixel wider asks for no new picture.
        double scale = Math.Clamp(Math.Ceiling(shownWidth / w * raster * 2) / 2, 0.5, 4);
        var example = WidgetExamples.For(kind, cities);
        string key = $"{kind}|{cols}x{rows}|{(darkInk ? 1 : 0)}|{scale}|{state}|{example?.ToJsonString()}";
        _faceWanted.AddOrUpdate(face, key);
        if (_coreFaces.TryGetValue(key, out var picture))
        {
            face.Child = CoreFaceImage(picture, w, h);
            ContinuousCorners.Install(face);
            return;
        }
        if (_client.Connected)
            _ = FetchCoreFaceAsync(face, key, kind, cols, rows, darkInk, scale, example, w, h);
    }

    private async Task FetchCoreFaceAsync(Viewbox face, string key, string kind, int cols, int rows, bool darkInk, double scale, JsonObject? example,
                                          double w, double h)
    {
        byte[]? png = await _client.WidgetFaceAsync(kind, cols, rows, darkInk, scale, example);
        if (png == null) return;
        var picture = new BitmapImage();
        try
        {
            using var stream = new InMemoryRandomAccessStream();
            await stream.WriteAsync(png.AsBuffer());
            stream.Seek(0);
            await picture.SetSourceAsync(stream);
        }
        catch (Exception e)
        {
            AppLog.Error($"settings: could not read the core's {kind} face", e);
            return;
        }
        if (_coreFaces.Count >= MaxCoreFaces) _coreFaces.Clear();
        _coreFaces[key] = picture;
        if (_faceWanted.TryGetValue(face, out string? wanted) && wanted == key)
        {
            face.Child = CoreFaceImage(picture, w, h);
            ContinuousCorners.Install(face);
        }
    }

    // In the widget's own DIP, so the Viewbox scales it as the card is.
    private static Image CoreFaceImage(ImageSource picture, double w, double h) =>
        new() { Source = picture, Width = w, Height = h, Stretch = Stretch.Fill, IsHitTestVisible = false };
}
