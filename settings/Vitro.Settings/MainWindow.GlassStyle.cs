using Microsoft.UI.Dispatching;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.UI;

namespace Vitro.Settings;

// The material page's glass effect (glassStyle) shown, not described: one photo with a menu bar's island
// of the user's own material on it, readable on the left and see-through on the right, split by a handle
// (CompareSlider). Each side picks its text colour as the core does (GlassRenderer.InkDark).
public sealed partial class MainWindow
{
    private const double GlassCompareH = 150, GlassIslandH = 44;
    private Action? _renderGlassCompare;
    private DispatcherQueueTimer? _glassCompareTimer;

    private void InitGlassStyleCompare()
    {
        var compare = new CompareSlider(GlassCompareH, Loc.T("Readable"), Loc.T("See-through"), Loc.T("Glass effect"), 16, VerticalAlignment.Bottom);
        compare.Left.Background = PhotoBrush();
        compare.Right.Background = PhotoBrush();
        var leftText = IslandText(compare.LeftLayer);
        var rightText = IslandText(compare.RightLayer);
        double rendered = 0;
        int request = 0; // the newest render: an older one finishing later is dropped
        void Render()
        {
            double w = compare.Width;
            if (w <= 0) return;
            rendered = w;
            double rs = Math.Clamp(compare.Stage.XamlRoot?.RasterizationScale ?? 1, 1, 2);
            int mine = ++request;
            var photo = Photo.Capture();
            var material = CurrentSettings.Clone();
            Task.Run(() =>
            {
                var readable = RenderGlassStyle(material, true, w, rs, photo.Value);
                var through = RenderGlassStyle(material, false, w, rs, photo.Value);
                DispatcherQueue.TryEnqueue(() =>
                {
                    if (_session.Closed || mine != request) return;
                    compare.Left.Background = readable.Picture.Brush();
                    compare.Right.Background = through.Picture.Brush();
                    Ink(leftText, readable.Dark);
                    Ink(rightText, through.Dark);
                });
            });
        }
        _renderGlassCompare = Render;
        compare.WidthChanged += w => { if (Math.Abs(w - rendered) >= 24) Render(); };
        PhotoChanged += Render;
        GlassStyleCompareHost.Child = compare.Stage;
    }

    // A setting changed (the material, the text colour): the comparison drawn again once it settles.
    private void RefreshGlassStyleCompare()
    {
        if (_renderGlassCompare == null) return;
        if (_glassCompareTimer == null)
        {
            _glassCompareTimer = DispatcherQueue.CreateTimer();
            _glassCompareTimer.Interval = TimeSpan.FromMilliseconds(150);
            _glassCompareTimer.IsRepeating = false;
            _glassCompareTimer.Tick += (_, _) => _renderGlassCompare?.Invoke();
        }
        _glassCompareTimer.Stop();
        _glassCompareTimer.Start();
    }

    private static void Ink(TextBlock text, bool dark) =>
        text.Foreground = new SolidColorBrush(dark ? Color.FromArgb(225, 0x1D, 0x1D, 0x1F) : Color.FromArgb(242, 255, 255, 255));

    // The island's text: the app in front and its menus, where RenderGlassStyle puts the island.
    private static TextBlock IslandText(Grid layer)
    {
        var text = new TextBlock
        {
            Text = $"{Loc.T("File Explorer")}    {Loc.T("File")}    {Loc.T("Edit")}    {Loc.T("View")}",
            FontSize = 13,
            FontWeight = FontWeights.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(22, 0, 0, 0),
            TextTrimming = TextTrimming.CharacterEllipsis,
        };
        layer.Children.Add(new Grid
        {
            Height = GlassIslandH,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(16, (GlassCompareH - GlassIslandH) / 2 - 14, 16, 0),
            Children = { text },
        });
        return text;
    }

    private sealed record GlassStyleRender(Rendered Picture, bool Dark);

    // An island of `material` across the photo (the stage's width less 16 DIP a side), with or without
    // the glass keeping its text readable; its ink as the core chooses it.
    private static GlassStyleRender RenderGlassStyle(BarSettings material, bool readable, double w, double rs, Photo photo)
    {
        int pw = (int)Math.Round(w * rs), ph = (int)Math.Round(GlassCompareH * rs);
        var bg = Backdrop.Create(pw, ph, w, GlassCompareH, 0, 0, rs, photo);
        var spec = GlassSpec.For(material, rs) with { Radius = (float)(GlassIslandH / 2 * rs) };
        int inset = (int)spec.Inset;
        int bw = (int)Math.Round((w - 32) * rs), bh = (int)Math.Round(GlassIslandH * rs);
        int bx = (int)Math.Round(16 * rs), by = (int)Math.Round(((GlassCompareH - GlassIslandH) / 2 - 14) * rs);
        float luma = GlassRenderer.GlassLuma(bg, spec, bx, by, bx + bw, by + bh);
        bool dark = material.TextColor == "dark" || (material.TextColor == "auto" && luma > GlassRenderer.FirstInkAt);
        if (readable)
            spec = spec.WithInk(dark);
        byte[] pixels = new byte[bg.Base.Length];
        Buffer.BlockCopy(bg.Base, 0, pixels, 0, pixels.Length);
        GlassRenderer.Draw(bg, pixels, bx - inset, by - inset, bw + 2 * inset, bh + 2 * inset, spec);
        return new GlassStyleRender(new Rendered(pw, ph, pixels), dark);
    }
}
