using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Vitro.Settings;

// The widgets page's library (dev_docs/07-widgets-page.md): the kinds in groups, one picture of the
// chosen kind at the chosen size on a piece of glass over the specimen photo (the core draws the
// widget, ShowFace), and "Add to desktop".
public sealed partial class MainWindow
{
    // A kind in the library: its name, a line on what it shows, its group, and its mark (a Segoe Fluent glyph on its tint).
    private sealed record WidgetKindEntry(string Kind, string Name, string Note, string Group, string Glyph, uint Tint);

    private static readonly string[] WidgetGroupNames = ["Time & weather", "System", "Content", "Devices"];

    private static WidgetKindEntry[] WidgetKindEntries =>
    [
        new("digital", Loc.T("Digital clock"), Loc.T("Time, weekday and date"), "Time & weather", "\uE823", 0x3A6FD8),
        new("calendar", Loc.T("Calendar"), Loc.T("Today and lunar date"), "Time & weather", "\uE787", 0xD9483B),
        new("weather", Loc.T("Weather"), Loc.T("Temperature and conditions"), "Time & weather", "\uE9CA", 0x2B8FD6),
        new("system", Loc.T("System monitor"), Loc.T("CPU, memory and disk"), "System", "\uE950", 0x2F8F5B),
        new("network", Loc.T("Network"), Loc.T("Down and up rates, with the last minute"), "System", "\uE968", 0x6A5BD6),
        new("disks", Loc.T("Disks"), Loc.T("Each drive's free space; eject USB drives"), "System", "\uEDA2", 0x5B6472),
        new("ai-usage", Loc.T("AI Account Book"), Loc.T("Remaining allowance and reset times"), "System", "\uE9D9", 0x5365BD),
        new("notes", Loc.T("Notes"), Loc.T("Click to type"), "Content", "\uE70B", 0xC9801A),
        new("reminders", Loc.T("Reminders"), Loc.T("Check off completed items"), "Content", "\uE73A", 0xC2671B),
        new("bluetooth", Loc.T("Bluetooth devices"), Loc.T("Name and battery"), "Devices", "\uE702", 0x2F6BB8),
        new("recyclebin", Loc.T("Recycle Bin"), Loc.T("Its size and an Empty button"), "Devices", "\uE74D", 0x6B7280),
    ];

    // The spans the library offers, of those the kind has: the three sizes the faces still lay out.
    private static readonly (int Cols, int Rows)[] LibrarySpans = [(1, 1), (2, 1), (2, 2)];

    // The kind and span the preview shows. Size: the name its picture still goes by.
    private sealed record WidgetChoice(string Kind, int Cols, int Rows, string Name)
    {
        public string Size => LegacySizeName(Cols, Rows);
    }

    private string _libraryKind = "weather";
    private (int Cols, int Rows) _librarySpan = (2, 1);
    private readonly Dictionary<string, Button> _libraryRows = [];
    private SegmentTrack? _librarySizes;
    private Border? _libraryStage;

    private void BuildWidgetGallery()
    {
        _libraryStage = new Border { Height = 196, CornerRadius = new CornerRadius(14), Background = PhotoBrush() };
        _libraryStage.SizeChanged += (_, _) =>
        {
            if (_galleryStages.Count > 0) RenderGalleryCard(_galleryStages[0]);
        };
        _librarySizes = new SegmentTrack { VerticalAlignment = VerticalAlignment.Center };
        var add = new Button { Content = Loc.T("Add to desktop"), Style = (Style)Application.Current.Resources["PrimaryButtonStyle"] };
        add.Click += (_, _) => OnAddWidget(add);
        var controls = new Grid { ColumnSpacing = 12 };
        controls.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        controls.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        controls.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(add, 2);
        controls.Children.Add(_librarySizes);
        controls.Children.Add(add);

        var groups = new StackPanel { Spacing = 14 };
        foreach (string group in WidgetGroupNames)
        {
            var section = new StackPanel { Spacing = 2 };
            section.Children.Add(new TextBlock
            {
                Text = Loc.T(group),
                Style = (Style)Application.Current.Resources["RowNoteStyle"],
                Margin = new Thickness(4, 0, 0, 2),
            });
            foreach (var entry in WidgetKindEntries.Where(k => k.Group == group))
                section.Children.Add(LibraryRow(entry));
            groups.Children.Add(section);
        }
        WidgetGallery.Children.Add(_libraryStage);
        WidgetGallery.Children.Add(controls);
        WidgetGallery.Children.Add(groups);
        SelectLibraryKind(_libraryKind);
    }

    // A kind's row: its mark, its name and what it shows; a click shows it in the preview.
    private Button LibraryRow(WidgetKindEntry entry)
    {
        var mark = new Border
        {
            Width = 32,
            Height = 32,
            CornerRadius = new CornerRadius(9),
            Background = new SolidColorBrush(Windows.UI.Color.FromArgb(255, (byte)(entry.Tint >> 16), (byte)(entry.Tint >> 8),
                                                                       (byte)entry.Tint)),
            Child = new FontIcon { Glyph = entry.Glyph, FontSize = 16, Foreground = new SolidColorBrush(Microsoft.UI.Colors.White) },
        };
        var text = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center };
        text.Children.Add(new TextBlock { Text = entry.Name, Style = (Style)Application.Current.Resources["RowTitleStyle"] });
        text.Children.Add(new TextBlock
        {
            Text = entry.Note,
            Style = (Style)Application.Current.Resources["RowNoteStyle"],
            TextTrimming = TextTrimming.CharacterEllipsis,
        });
        var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12, Children = { mark, text } };
        var row = new Button
        {
            Content = content,
            Padding = new Thickness(10, 8, 10, 8),
            MinHeight = 52,
            CornerRadius = new CornerRadius(12),
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Left,
            BorderThickness = new Thickness(0),
            Background = Tokens.Brush("TransparentBrush"),
        };
        AutomationProperties.SetName(row, entry.Name);
        row.Click += (_, _) => SelectLibraryKind(entry.Kind);
        _libraryRows[entry.Kind] = row;
        return row;
    }

    // Shows `kind` in the preview, at the span chosen if it has it, else its first; its sizes above the list.
    private void SelectLibraryKind(string kind)
    {
        if (_librarySizes == null) return;
        _libraryKind = kind;
        var spans = LibrarySpans.Where(s => WidgetKinds.Supports(kind, s.Cols, s.Rows)).ToList();
        if (!spans.Contains(_librarySpan)) _librarySpan = spans[0];
        foreach (var (k, row) in _libraryRows)
            row.Background = Tokens.Brush(k == kind ? "SegmentSelectedBrush" : "TransparentBrush");
        _librarySizes.Children.Clear();
        foreach (var span in spans)
        {
            var size = new RadioButton
            {
                GroupName = "librarysize",
                Content = $"{span.Cols} × {span.Rows}",
                IsChecked = span == _librarySpan,
                Style = (Style)Application.Current.Resources["SegmentStyle"],
            };
            size.Checked += (_, _) =>
            {
                if (_librarySpan == span) return;
                _librarySpan = span;
                ShowLibraryPreview();
            };
            _librarySizes.Children.Add(size);
        }
        ShowLibraryPreview();
    }

    private void ShowLibraryPreview()
    {
        if (_libraryStage == null) return;
        var entry = WidgetKindEntries.First(k => k.Kind == _libraryKind);
        var face = new Viewbox { Stretch = Stretch.Fill };
        // The bitmap and the face share the last completed viewport. While a
        // resize render is pending, XAML stretches both by the same amount.
        var holder = new Canvas { Width = 1, Height = 1, IsHitTestVisible = false, Children = { face } };
        _libraryStage.Child = new Viewbox { Stretch = Stretch.Fill, Child = holder };
        _galleryStages.Clear();
        var preview = new GalleryPreview(new WidgetChoice(entry.Kind, _librarySpan.Cols, _librarySpan.Rows, entry.Name), _libraryStage, face, holder);
        _galleryStages.Add(preview);
        RenderGalleryCard(preview);
    }

    // Wide: the library beside the desktop; narrow: under it.
    private void OnWidgetsPageSizeChanged(object sender, SizeChangedEventArgs e)
    {
        bool narrow = e.NewSize.Width < 860;
        WidgetLibraryColumn.Width = narrow ? new GridLength(0) : new GridLength(340);
        Grid.SetColumn(WidgetLibrary, narrow ? 0 : 1);
        Grid.SetRow(WidgetLibrary, narrow ? 1 : 0);
    }

    // The gallery only adds while the widgets are on.
    private void UpdateGallery()
    {
        bool on = SideWidgets.WidgetsOn;
        WidgetGallery.Opacity = on ? 1 : 0.45;
        WidgetGallery.IsHitTestVisible = on;
        // Only why the gallery does not answer: the widgets are off.
        WidgetHint.Text = Loc.T("Turn on Desktop widgets first.");
        WidgetHint.Visibility = on ? Visibility.Collapsed : Visibility.Visible;
    }

    // The preview: the widget on a piece of the bar's glass over the picture, rendered like the hero.
    private sealed record GalleryPreview(WidgetChoice Choice, Border Stage, Viewbox Face, Canvas Viewport)
    {
        public bool? DarkInk;
        public long Stamp;
        public string? Material;
        public string? LocationKey;
        public BarSettings? RenderedMaterial;
        public int RenderedGen = -1;
    }

    private readonly List<GalleryPreview> _galleryStages = [];
    private readonly Queue<Action> _galleryApplyQueue = [];
    private bool _galleryApplyScheduled, _addingWidget;

    private async void OnAddWidget(Button button)
    {
        if (_addingWidget || _tilesStopped) return;
        _addingWidget = true;
        button.IsEnabled = false;
        var entry = WidgetKindEntries.First(k => k.Kind == _libraryKind);
        try
        {
            string? error = await _client.AddWidgetAsync(entry.Kind, _librarySpan.Cols, _librarySpan.Rows);
            if (_tilesStopped || _session.Closed) return;
            WidgetHint.Text = error == null
                ? Loc.F("Added “{0}” to the desktop.", entry.Name)
                : error.Contains("room", StringComparison.OrdinalIgnoreCase)
                    ? Loc.T("No room on the desktop: remove or shrink a widget first.")
                    : Loc.F("Not added: {0}", error);
            WidgetHint.Visibility = Visibility.Visible;
        }
        finally
        {
            _addingWidget = false;
            if (!_tilesStopped && !_session.Closed) button.IsEnabled = true;
        }
    }
    // The gallery again when the picture or the material changed since it was drawn.
    private void RefreshGallery()
    {
        if (_tilesStopped) return;
        foreach (var preview in _galleryStages)
        {
            if (preview.RenderedMaterial != null &&
                preview.RenderedMaterial.SameMaterial(CurrentSettings.ForSurface(MaterialSurface.Widgets)) &&
                preview.RenderedMaterial.WidgetMaterial == CurrentSettings.WidgetMaterial &&
                preview.RenderedMaterial.WidgetLocationMode == CurrentSettings.WidgetLocationMode &&
                preview.RenderedMaterial.WidgetLocationCountry == CurrentSettings.WidgetLocationCountry &&
                preview.RenderedMaterial.WidgetLocationRegion == CurrentSettings.WidgetLocationRegion &&
                preview.RenderedMaterial.WidgetLocationCity == CurrentSettings.WidgetLocationCity &&
                preview.RenderedMaterial.WidgetLocationCoords == CurrentSettings.WidgetLocationCoords &&
                preview.RenderedMaterial.WidgetLocationTimezone == CurrentSettings.WidgetLocationTimezone &&
                preview.Stamp == WidgetFaces.Stamp(preview.Choice.Kind) &&
                preview.RenderedGen == Photo.Generation)
            {
                continue;
            }
            RenderGalleryCard(preview);
        }
    }

    private void RenderGalleryCard(GalleryPreview preview)
    {
        if (_tilesStopped) return;
        var (c, stage, face, viewport) = preview;
        double sw = stage.ActualWidth, sh = stage.ActualHeight;
        if (!double.IsFinite(sw) || !double.IsFinite(sh) || sw <= 28 || sh <= 28) return;
        // The widget fitted into the card, 14 DIP of air around.
        var (w, h) = WidgetFaces.Size(c.Size);
        if (w <= 0 || h <= 0) return;
        double k = Math.Min((sw - 28) / w, (sh - 28) / h);
        if (!double.IsFinite(k) || k <= 0) return;
        preview.RenderedMaterial = CurrentSettings.ForSurface(MaterialSurface.Widgets);
        preview.RenderedGen = Photo.Generation;
        var tile = new GlassTile((sw - w * k) / 2, (sh - h * k) / 2, w * k, h * k, 22 * k);
        int mine = 0;
        mine = PostTiles(stage, sw, sh, k, [tile], null, frame => EnqueueGalleryApply(() =>
        {
            if (_tilesStopped || !_tileRequests.TryGetValue(stage, out int current) || current != mine) return;
            if (frame.Lumas.Length == 0 || tile.W <= 0 || tile.H <= 0) return;
            frame.Apply(stage);
            viewport.Width = sw;
            viewport.Height = sh;
            bool dark = frame.Lumas[0] > 0.5f;
            long stamp = WidgetFaces.Stamp(c.Kind);
            string material = CurrentSettings.WidgetMaterial;
            string locationKey =
                $"{CurrentSettings.WidgetLocationMode}|{CurrentSettings.WidgetLocationCountry}|{CurrentSettings.WidgetLocationRegion}|" +
                $"{CurrentSettings.WidgetLocationCity}|{CurrentSettings.WidgetLocationCoords}|{CurrentSettings.WidgetLocationTimezone}|" +
                (c.Kind == "photos" ? Photo.Generation : 0);
            if (preview.DarkInk != dark || preview.Stamp != stamp || preview.Material != material || preview.LocationKey != locationKey)
            {
                ShowFace(face, c.Kind, c.Size, dark, $"{material}|{locationKey}|{stamp}", tile.W);
                preview.DarkInk = dark;
                preview.Stamp = stamp;
                preview.Material = material;
                preview.LocationKey = locationKey;
            }
            face.Width = tile.W;
            face.Height = tile.H;
            Canvas.SetLeft(face, tile.X);
            Canvas.SetTop(face, tile.Y);
        }), material: preview.RenderedMaterial);
    }

    private void EnqueueGalleryApply(Action apply)
    {
        if (_tilesStopped) return;
        _galleryApplyQueue.Enqueue(apply);
        ScheduleGalleryDrain();
    }

    private void ScheduleGalleryDrain()
    {
        if (_galleryApplyScheduled || _tilesStopped || _galleryApplyQueue.Count == 0) return;
        _galleryApplyScheduled = DispatcherQueue.TryEnqueue(DispatcherQueuePriority.Low, DrainGalleryApplies);
    }

    private void DrainGalleryApplies()
    {
        _galleryApplyScheduled = false;
        if (_tilesStopped)
        {
            _galleryApplyQueue.Clear();
            return;
        }
        int processed = 0;
        while (processed < 4 && _galleryApplyQueue.Count > 0 && !_tilesStopped)
        {
            _galleryApplyQueue.Dequeue()();
            processed++;
        }
        ScheduleGalleryDrain();
    }

    // ---- The widgets' glass on the CPU: the picture, the tiles of glass, their mean brightness ----

    // One drain for all tile previews, with at most two tiles rendering at once. Pending requests
    // replace only the same target; equal viewports share a backdrop. No full-size map or obsolete
    // photo is kept alive after the batch.
    // LastMaterial: the last tile's, when it is another surface's glass (the bar under the widgets).
    private sealed record TileJob(object Target, int Id, double W, double H, double K, double Rs,
                                  IReadOnlyList<GlassTile> Tiles, GlassTile? Bar, BarSettings Material, BarSettings? LastMaterial,
                                  Lazy<Photo> Photo, Action<TileFrame> Done, bool Overlays, bool Scaled);
    private readonly Lock _tileLock = new();
    private readonly Dictionary<object, TileJob> _pendingTiles = [];
    private bool _tilesBusy, _tilesStopped;
    private readonly Dictionary<object, int> _tileRequests = [];

    // A rendered stage: its pixels (BGRA), and each tile's brightness.
    private sealed record TileFrame(byte[] Px, int PW, int PH, double Rs, float[] Lumas, GlassOverlay[]? Overlays = null)
    {
        public WriteableBitmap Overlay(int index)
        {
            if (Overlays == null || (uint)index >= (uint)Overlays.Length)
                throw new ArgumentOutOfRangeException(nameof(index));
            var image = Overlays[index];
            if (image.Width <= 0 || image.Height <= 0)
                throw new InvalidOperationException("Tile overlay has empty bounds.");
            var bmp = new WriteableBitmap(image.Width, image.Height);
            using (var stream = bmp.PixelBuffer.AsStream()) stream.Write(image.Pixels);
            bmp.Invalidate();
            return bmp;
        }
        public void Apply(Border stage)
        {
            if (PW <= 0 || PH <= 0 || Px.Length == 0) return;
            var brush = ContinuousCorners.Original(stage) as ImageBrush;
            var bmp = brush?.ImageSource as WriteableBitmap;
            if (bmp == null || bmp.PixelWidth != PW || bmp.PixelHeight != PH)
            {
                bmp = new WriteableBitmap(PW, PH);
                stage.Background = new ImageBrush { ImageSource = bmp, Stretch = Stretch.Fill };
            }
            using (var stream = bmp.PixelBuffer.AsStream()) stream.Write(Px, 0, Px.Length);
            bmp.Invalidate();
        }
    }

    // `material`: the settings the glass is drawn with (by default the global material's); `lastMaterial`,
    // with overlays only: the last tile's.
    private int PostTiles(object target, double w, double h, double k, IReadOnlyList<GlassTile> tiles, GlassTile? bar,
                          Action<TileFrame> done, bool overlays = false, bool scaled = false, BarSettings? material = null,
                          BarSettings? lastMaterial = null)
    {
        if (_tilesStopped || _session.Closed ||
            !double.IsFinite(w) || !double.IsFinite(h) || !double.IsFinite(k) ||
            w <= 0 || h <= 0 || k <= 0 || tiles.Count == 0)
        {
            return 0;
        }
        double rs = Math.Clamp(Content?.XamlRoot?.RasterizationScale ?? 1, 1, 2);
        if (!double.IsFinite(rs) || rs <= 0) rs = 1;
        int mine = _tileRequests[target] = (_tileRequests.TryGetValue(target, out int n) ? n : 0) + 1;
        bool startWorker = false;
        lock (_tileLock)
        {
            if (_tilesStopped) return mine;
            _pendingTiles[target] = new TileJob(target, mine, w, h, k, rs, tiles, bar, material ?? CurrentSettings.Clone(), lastMaterial,
                                                    Photo.Capture(), done, overlays, scaled);
            if (!_tilesBusy)
            {
                _tilesBusy = true;
                startWorker = true;
            }
        }
        if (startWorker) _ = Task.Run(RenderTiles);
        return mine;
    }

    private void StopTiles()
    {
        lock (_tileLock) { _tilesStopped = true; _pendingTiles.Clear(); }
        if (DispatcherQueue.HasThreadAccess)
        {
            _galleryApplyQueue.Clear();
            _galleryApplyScheduled = false;
        }
        else
        {
            DispatcherQueue.TryEnqueue(() =>
            {
                _galleryApplyQueue.Clear();
                _galleryApplyScheduled = false;
            });
        }
    }

    private void RenderTiles()
    {
        Backdrop? bg = null;
        (double W, double H, double Rs, Lazy<Photo> Photo)? backdrop = null;
        bool completed = false;
        try
        {
            while (true)
            {
                TileJob[] jobs;
                lock (_tileLock)
                {
                    if (_tilesStopped || _pendingTiles.Count == 0)
                    {
                        _tilesBusy = false;
                        completed = true;
                        return;
                    }
                    jobs = [.. _pendingTiles.Values];
                    _pendingTiles.Clear();
                }
                foreach (var group in jobs.GroupBy(j => (j.W, j.H, j.Rs, j.Photo)))
                {
                    var key = group.Key;
                    int pw = (int)Math.Round(key.W * key.Rs), ph = (int)Math.Round(key.H * key.Rs);
                    if (pw <= 0 || ph <= 0) continue;
                    try
                    {
                        if (bg == null || backdrop != key)
                        {
                            bg = Backdrop.Create(pw, ph, key.W, key.H, 0, 0, key.Rs, key.Photo.Value);
                            backdrop = key;
                        }
                        Parallel.ForEach(group, new ParallelOptions { MaxDegreeOfParallelism = 2 }, job =>
                        {
                            lock (_tileLock)
                                if (_tilesStopped || _pendingTiles.ContainsKey(job.Target)) return;
                            TileFrame frame;
                            if (job.Overlays)
                            {
                                // Scaled: the widget map, whose picture comes along (its cards move over it).
                                double cardScale = job.Scaled ? job.K : 0;
                                var cards = GlassRenderer.CardOverlays(bg, job.Material, job.Rs,
                                    job.LastMaterial == null ? job.Tiles : [.. job.Tiles.SkipLast(1)], cardScale);
                                if (job.LastMaterial is { } last)
                                    cards = [.. cards, .. GlassRenderer.CardOverlays(bg, last, job.Rs, [job.Tiles[^1]], cardScale)];
                                frame = new TileFrame(job.Scaled ? bg.Base : [], pw, ph, job.Rs, [.. cards.Select(c => c.Luma)], cards);
                            }
                            else
                            {
                                byte[] px = new byte[bg.Base.Length];
                                float[] lumas = GlassRenderer.DrawTiles(bg, px, job.Material, job.K, job.Rs, job.Tiles, job.Bar);
                                frame = new TileFrame(px, pw, ph, job.Rs, lumas);
                            }
                            DispatcherQueue.TryEnqueue(() =>
                            {
                                if (_tilesStopped || _session.Closed) return;
                                if (_tileRequests.TryGetValue(job.Target, out int current) && current == job.Id) job.Done(frame);
                            });
                        });
                    }
                    catch (Exception e)
                    {
                        AppLog.Warn("settings: tile preview render failed", e);
                    }
                }
            }
        }
        finally
        {
            if (!completed)
            {
                lock (_tileLock) { _tilesBusy = false; }
            }
        }
    }
}
