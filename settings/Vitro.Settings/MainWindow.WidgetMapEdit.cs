using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;

namespace Vitro.Settings;

// The desktop on the widgets page, editable (dev_docs/07-widgets-page.md): a click on a widget selects it
// (an accent ring), and the bar under the desktop resizes or removes it through the core (widget-resize,
// widget-remove). The core saves widgets.json; the map follows the file as it always has.
public sealed partial class MainWindow
{
    // A widget on the map: its glass there (stage DIP), and where widgets.json keeps it.
    private sealed record MapHit(GlassTile Tile, int Col, int Row, string Kind, string Size);

    private List<MapHit> _mapHits = [];
    private string? _mapDisplay;
    private (int Col, int Row)? _mapSelected;
    private Border? _mapRing;
    private bool _mapInput, _editingWidget;

    // The widgets just laid out on the map, of `display`; the selection kept if its widget is still there.
    private void SetMapHits(string? display, List<MapHit> hits)
    {
        if (!_mapInput)
        {
            _mapInput = true;
            WidgetMap.Background = new SolidColorBrush(Colors.Transparent); // a canvas takes clicks only where it is painted
            WidgetMap.Tapped += OnWidgetMapTapped;
        }
        _mapDisplay = display;
        _mapHits = hits;
        if (_mapSelected is { } s && !hits.Any(h => h.Col == s.Col && h.Row == s.Row)) _mapSelected = null;
        UpdateMapSelection();
    }

    private void OnWidgetMapTapped(object sender, TappedRoutedEventArgs e)
    {
        var p = e.GetPosition(WidgetMap);
        var hit = _mapHits.LastOrDefault(h => p.X >= h.Tile.X && p.X < h.Tile.X + h.Tile.W && p.Y >= h.Tile.Y && p.Y < h.Tile.Y + h.Tile.H);
        _mapSelected = hit == null ? null : (hit.Col, hit.Row);
        UpdateMapSelection();
    }

    private MapHit? SelectedHit() => _mapSelected is { } s ? _mapHits.FirstOrDefault(h => h.Col == s.Col && h.Row == s.Row) : null;

    // The ring round the selected widget, and the bar: its name, the sizes its kind has, and Remove.
    private void UpdateMapSelection()
    {
        var hit = SelectedHit();
        if (_mapRing != null) WidgetMap.Children.Remove(_mapRing);
        WidgetEditBar.Visibility = hit == null ? Visibility.Collapsed : Visibility.Visible;
        if (hit == null) return;
        const double Gap = 3;
        _mapRing ??= new Border { BorderThickness = new Thickness(2), IsHitTestVisible = false, BorderBrush = Tokens.Brush("AccentBrush") };
        _mapRing.Width = hit.Tile.W + 2 * Gap;
        _mapRing.Height = hit.Tile.H + 2 * Gap;
        _mapRing.CornerRadius = new CornerRadius(hit.Tile.Radius + Gap);
        Canvas.SetLeft(_mapRing, hit.Tile.X - Gap);
        Canvas.SetTop(_mapRing, hit.Tile.Y - Gap);
        WidgetMap.Children.Add(_mapRing);

        var entry = WidgetKindEntries.FirstOrDefault(k => k.Kind == hit.Kind);
        WidgetEditName.Text = entry?.Name ?? hit.Kind;
        var (cols, rows) = WidgetSpan(hit.Size);
        WidgetEditSizes.Children.Clear();
        foreach (var span in LibrarySpans.Where(s => WidgetKinds.Supports(hit.Kind, s.Cols, s.Rows)))
        {
            var size = new RadioButton
            {
                GroupName = "mapsize",
                Content = $"{span.Cols} × {span.Rows}",
                IsChecked = span == (cols, rows),
                Style = (Style)Application.Current.Resources["SegmentStyle"],
            };
            size.Checked += (_, _) =>
            {
                if (span != (cols, rows)) EditSelectedWidget(span);
            };
            WidgetEditSizes.Children.Add(size);
        }
    }

    private void OnRemoveWidgetClick(object sender, RoutedEventArgs e) => EditSelectedWidget(null);

    // Resizes the selected widget to `span`, or removes it (null); the map redraws from widgets.json.
    private async void EditSelectedWidget((int Cols, int Rows)? span)
    {
        var hit = SelectedHit();
        if (hit == null || _mapDisplay == null || _editingWidget) return;
        _editingWidget = true;
        WidgetEditBar.IsHitTestVisible = false;
        try
        {
            string? error = span is { } s
                ? await _client.ResizeWidgetAsync(_mapDisplay, hit.Col, hit.Row, s.Cols, s.Rows)
                : await _client.RemoveWidgetAsync(_mapDisplay, hit.Col, hit.Row);
            if (_session.Closed) return;
            if (span == null && error == null) _mapSelected = null;
            if (error != null)
            {
                WidgetHint.Text = error.Contains("room", StringComparison.OrdinalIgnoreCase)
                    ? Loc.T("No room on the desktop for that size.")
                    : Loc.F("Not changed: {0}", error);
                WidgetHint.Visibility = Visibility.Visible;
                UpdateMapSelection(); // the size shown as it is
            }
        }
        finally
        {
            _editingWidget = false;
            WidgetEditBar.IsHitTestVisible = true;
        }
    }
}
