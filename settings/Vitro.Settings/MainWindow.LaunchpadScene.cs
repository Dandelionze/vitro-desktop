using System.Numerics;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Foundation;
using Windows.UI;

namespace Vitro.Settings;

// Launchpad's preview (ui/launchpad.cpp, drawn smaller): its window of glass in the middle of the
// screen (under a black veil, light ink, with the original color), top category capsule bar, a page
// of apps with a 2x2 frosted folder that settle as it opens, pagination capsule below the grid, and
// the search field + System button at the bottom.
public sealed partial class MainWindow
{
    private sealed class LaunchpadScene : ModuleScene
    {
        private const int Cols = 6, Rows = 3;
        private const double CellW = 92, CellH = 84, IconPx = 44, SideW = 40;
        private const double CatTop = 18, CatTrackH = 30, CatPad = 3, CatPillH = 24, CatAddSize = 26, CatAddGap = 7;
        private const double GridTop = 60, DotsY = GridTop + Rows * CellH + 14;
        private const double FooterTop = DotsY + 14, FooterH = 30, SearchW = 216, SystemW = 82, FooterGap = 8;
        private const double MinRadius = 26, OpenMs = 300;
        private const double CW = Cols * CellW + 2 * SideW, CH = FooterTop + FooterH + 16;

        private static readonly string[] CategoryKeys = ["All", "Productivity", "Development", "Internet", "Utilities"];

        // A page of apps, drawn here: a name, a symbol, a colour. Last slot renders as a 2x2 frosted folder.
        private static readonly (string Name, string Glyph, uint Top, uint Bottom)[] Apps =
        [
            ("File Explorer", "\uE8B7", 0xFFD66B, 0xF2A922), ("Browser", "\uE774", 0x5AC8FA, 0x0A84FF), ("Mail", "\uE715", 0x6AAEFF, 0x2D6BEA),
            ("Calendar", "\uE787", 0xFF7A70, 0xE5383B), ("Photos", "\uEB9F", 0xFFB86B, 0xF0623A), ("Music", "\uE8D6", 0xFF6F91, 0xE0245E),
            ("Settings", "\uE713", 0xA7AFBC, 0x67707D), ("Notepad", "\uE70B", 0x7DD3C0, 0x2BA58C), ("Calculator", "\uE8EF", 0x8E9AAF, 0x4A5568),
            ("Maps", "\uE707", 0x7CDB8A, 0x30B158), ("Camera", "\uE722", 0x9DA6B5, 0x515A68), ("Clock", "\uE823", 0xB39DFF, 0x6E56CF),
            ("Weather", "\uE706", 0x8CD3FF, 0x3A8DDE), ("Store", "\uE719", 0x6FA8FF, 0x3355D6), ("Terminal", "\uE756", 0x5C6370, 0x2B2F36),
            ("Videos", "\uE714", 0xC58CFF, 0x8B3FE0), ("Notes", "\uE70B", 0xFFE27A, 0xF5C400), ("System apps", "", 0, 0),
        ];

        private readonly PanelInk _ink = new();
        private readonly SolidColorBrush _rimBrush = new();
        private readonly SolidColorBrush _trackFill = new(), _trackBorder = new();
        private readonly SolidColorBrush _activePillFill = new(), _activePillBorder = new();
        private readonly SolidColorBrush _addFill = new(), _addBorder = new();
        private readonly SolidColorBrush _searchFill = new(), _searchBorder = new();
        private readonly SolidColorBrush _systemFill = new(), _systemBorder = new();
        private readonly SolidColorBrush _folderBorder = new(), _dotActive = new(), _dotIdle = new();
        private readonly Border _veil = new()
        {
            IsHitTestVisible = false,
            Background = new SolidColorBrush(ColorHelper.FromArgb(115, 0, 0, 0)), // kVeil
        };
        private readonly Border _rim;
        private readonly Border _catTrack, _catActive, _catAdd;
        private readonly TextBlock _catAddGlyph;
        private readonly TextBlock[] _catLabels = new TextBlock[CategoryKeys.Length];
        private readonly Border _search, _systemBtn;
        private readonly TextBlock _searchGlyph, _hint, _systemGlyph, _systemLabel;
        private readonly Border _folderTile;
        private readonly FrameworkElement[] _icons = new FrameworkElement[Apps.Length];
        private readonly TextBlock[] _names = new TextBlock[Apps.Length];
        private readonly Border[] _dots = [new(), new(), new()];
        private bool _glassDark;
        private bool? _lightGlass;
        private double _opened = double.MaxValue;

        private sealed record Frame(double Left, double Top);

        public LaunchpadScene(MainWindow m, Border stage, Canvas root) : base(m, stage, root)
        {
            ContinuousCorners.SetEnabled(_veil, true);
            Marks.Children.Add(_veil);

            _rim = new Border { IsHitTestVisible = false, BorderThickness = new Thickness(1), BorderBrush = _rimBrush };
            ContinuousCorners.SetEnabled(_rim, true);
            Marks.Children.Add(_rim);

            _catTrack = Plate(_trackFill, CatTrackH / 2);
            _catTrack.BorderBrush = _trackBorder;
            _catTrack.BorderThickness = new Thickness(1);
            _catActive = Plate(_activePillFill, CatPillH / 2);
            _catActive.BorderBrush = _activePillBorder;
            _catActive.BorderThickness = new Thickness(1);
            _catAdd = Plate(_addFill, CatAddSize / 2);
            _catAdd.BorderBrush = _addBorder;
            _catAdd.BorderThickness = new Thickness(1);
            _catAddGlyph = Symbol("\uE710", 10.5, _ink.Sub);
            Marks.Children.Add(_catTrack);
            Marks.Children.Add(_catActive);
            Marks.Children.Add(_catAdd);
            Marks.Children.Add(_catAddGlyph);
            for (int i = 0; i < CategoryKeys.Length; i++)
            {
                _catLabels[i] = Words(11.5, i == 0 ? _ink.Text : _ink.Sub, bold: i == 0, align: TextAlignment.Center);
                _catLabels[i].Text = Loc.T(CategoryKeys[i], "launchpad");
                Marks.Children.Add(_catLabels[i]);
            }

            _folderTile = BuildFolderTile();
            for (int i = 0; i < Apps.Length; i++)
            {
                FrameworkElement icon = i == Apps.Length - 1
                    ? _folderTile
                    : DrawnIcon(Apps[i].Glyph, Apps[i].Top, Apps[i].Bottom);
                icon.RenderTransformOrigin = new Point(0.5, 0.5);
                icon.RenderTransform = new ScaleTransform();
                _icons[i] = icon;
                _names[i] = Words(12.5, _ink.Text, false, TextAlignment.Center);
                _names[i].Text = Loc.T(Apps[i].Name);
                Marks.Children.Add(icon);
                Marks.Children.Add(_names[i]);
            }

            for (int i = 0; i < _dots.Length; i++)
            {
                _dots[i].IsHitTestVisible = false;
                _dots[i].CornerRadius = new CornerRadius(2.5);
                ContinuousCorners.SetEnabled(_dots[i], true);
                Marks.Children.Add(_dots[i]);
            }

            _search = Plate(_searchFill, FooterH / 2);
            _search.BorderBrush = _searchBorder;
            _search.BorderThickness = new Thickness(1);
            _searchGlyph = Symbol("\uE721", 12.5, _ink.Sub);
            _hint = Words(12.5, _ink.Sub);
            _hint.Text = Loc.T("Search");

            _systemBtn = Plate(_systemFill, FooterH / 2);
            _systemBtn.BorderBrush = _systemBorder;
            _systemBtn.BorderThickness = new Thickness(1);
            _systemGlyph = Symbol("\uE7E8", 12.5, _ink.Text);
            _systemLabel = Words(12, _ink.Text);
            _systemLabel.Text = Loc.T("System");

            foreach (var e in new UIElement[] { _search, _searchGlyph, _hint, _systemBtn, _systemGlyph, _systemLabel })
            {
                Marks.Children.Add(e);
            }
        }

        private Border BuildFolderTile()
        {
            var grid = new Grid { Padding = new Thickness(6), RowSpacing = 3, ColumnSpacing = 3 };
            grid.RowDefinitions.Add(new RowDefinition());
            grid.RowDefinitions.Add(new RowDefinition());
            grid.ColumnDefinitions.Add(new ColumnDefinition());
            grid.ColumnDefinitions.Add(new ColumnDefinition());
            (uint Top, uint Bottom)[] minis =
            [
                (0xA7AFBC, 0x67707D), (0x5AC8FA, 0x0A84FF),
                (0x7CDB8A, 0x30B158), (0xFFB86B, 0xF0623A),
            ];
            for (int i = 0; i < minis.Length; i++)
            {
                var tile = new Border
                {
                    CornerRadius = new CornerRadius(4),
                    Background = new LinearGradientBrush
                    {
                        StartPoint = new Point(0, 0),
                        EndPoint = new Point(0, 1),
                        GradientStops =
                        {
                            new GradientStop { Color = Rgb(minis[i].Top), Offset = 0 },
                            new GradientStop { Color = Rgb(minis[i].Bottom), Offset = 1 },
                        },
                    },
                };
                ContinuousCorners.SetEnabled(tile, true);
                Grid.SetRow(tile, i / 2);
                Grid.SetColumn(tile, i % 2);
                grid.Children.Add(tile);
            }
            var plate = new Border
            {
                IsHitTestVisible = false,
                CornerRadius = new CornerRadius(IconPx * 0.24),
                BorderThickness = new Thickness(1),
                BorderBrush = _folderBorder,
                Child = grid,
            };
            ContinuousCorners.SetEnabled(plate, true);
            return plate;
        }

        private static Color Rgb(uint rgb, byte a = 255) =>
            Color.FromArgb(a, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb);

        private void ApplyChromeTone(bool lightGlass)
        {
            if (_lightGlass == lightGlass)
            {
                return;
            }
            _lightGlass = lightGlass;
            _rimBrush.Color = lightGlass ? Color.FromArgb(31, 0, 0, 0) : Color.FromArgb(Tint ? (byte)38 : (byte)56, 255, 255, 255);
            _trackFill.Color = lightGlass ? Color.FromArgb(13, 0, 0, 0) : Color.FromArgb(20, 255, 255, 255);
            _trackBorder.Color = lightGlass ? Color.FromArgb(18, 0, 0, 0) : Color.FromArgb(28, 255, 255, 255);
            _activePillFill.Color = lightGlass ? Color.FromArgb(230, 255, 255, 255) : Color.FromArgb(56, 255, 255, 255);
            _activePillBorder.Color = lightGlass ? Color.FromArgb(20, 0, 0, 0) : Color.FromArgb(66, 255, 255, 255);
            _addFill.Color = lightGlass ? Color.FromArgb(12, 0, 0, 0) : Color.FromArgb(20, 255, 255, 255);
            _addBorder.Color = lightGlass ? Color.FromArgb(20, 0, 0, 0) : Color.FromArgb(33, 255, 255, 255);
            _searchFill.Color = lightGlass ? Color.FromArgb(12, 0, 0, 0) : Color.FromArgb(23, 255, 255, 255);
            _searchBorder.Color = lightGlass ? Color.FromArgb(28, 0, 0, 0) : Color.FromArgb(46, 255, 255, 255);
            _systemFill.Color = lightGlass ? Color.FromArgb(168, 255, 255, 255) : Color.FromArgb(33, 255, 255, 255);
            _systemBorder.Color = lightGlass ? Color.FromArgb(28, 0, 0, 0) : Color.FromArgb(51, 255, 255, 255);
            _folderBorder.Color = lightGlass ? Color.FromArgb(31, 0, 0, 0) : Color.FromArgb(61, 255, 255, 255);
            _folderTile.Background = new LinearGradientBrush
            {
                StartPoint = new Point(0, 0),
                EndPoint = new Point(0, 1),
                GradientStops =
                {
                    new GradientStop { Color = lightGlass ? Color.FromArgb(184, 255, 255, 255) : Color.FromArgb(56, 255, 255, 255), Offset = 0 },
                    new GradientStop { Color = lightGlass ? Color.FromArgb(158, 0xE8, 0xEC, 0xF2) : Color.FromArgb(31, 255, 255, 255), Offset = 1 },
                },
            };
            _dotActive.Color = lightGlass ? Color.FromArgb(215, 0x11, 0x13, 0x17) : Color.FromArgb(240, 255, 255, 255);
            _dotIdle.Color = lightGlass ? Color.FromArgb(62, 0x11, 0x13, 0x17) : Color.FromArgb(88, 255, 255, 255);
        }

        protected override bool IsOpen => M.CurrentSettings.Launchpad || OnMaterialPage;
        protected override MaterialSurface Surface => MaterialSurface.Launchpad;
        protected override Size PopupSize => new(CW, CH);
        protected override Vector2 Anchor => new(
            (float)(Bar!.LaunchX >= 0 ? Bar.LaunchX + Bar.P / 2 : Bar.StartX >= 0 ? Bar.StartX + Bar.P / 2 : Bar.BarX + Bar.P / 2),
            (float)PopupBottom);
        private bool Tint => M.CurrentSettings.LaunchpadMaterial == "tint";
        private bool Full => M.CurrentSettings.LaunchpadLayout == "fullscreen";
        protected override void Ink(int piece, bool dark)
        {
            _glassDark = dark;
            bool lightGlass = dark && !Tint;
            _ink.Set(lightGlass);
            ApplyChromeTone(lightGlass);
        }
        protected override void Entered() => _opened = double.MaxValue;
        protected override void PoppedIn() => _opened = Now;

        // In the middle of the stage above the bar, as the window is in the middle of the screen; full screen,
        // the glass over all of the stage and the apps in its middle.
        protected override (GlassTile[] Tiles, object State) Pieces()
        {
            double w = CW * S;
            double h = CH * S;
            double left = (W - w) / 2;
            double top = Math.Max(12, (PopupBottom - h) / 2);
            var glass = Full ? new GlassTile(0, 0, W, H, 0) : new GlassTile(left, top, w, h, Math.Max(Radius, MinRadius) * S);
            return (new[] { glass }, new Frame(left, top));
        }

        protected override bool Arrange(object state, double dt)
        {
            var f = (Frame)state;
            PlaceMarks(f.Left, f.Top);
            bool lightGlass = _glassDark && !Tint;
            _ink.Set(lightGlass);
            ApplyChromeTone(lightGlass);

            double sheetRadius = Full ? 0 : Math.Max(Radius, MinRadius);
            _veil.Visibility = Tint ? Visibility.Visible : Visibility.Collapsed;
            _veil.CornerRadius = new CornerRadius(sheetRadius);
            if (Full)
            {
                Put(_veil, -f.Left / S, -f.Top / S, W / S, H / S);
            }
            else
            {
                Put(_veil, 0, 0, CW, CH);
            }

            _rim.Visibility = Full ? Visibility.Collapsed : Visibility.Visible;
            if (!Full)
            {
                _rim.CornerRadius = new CornerRadius(sheetRadius);
                Put(_rim, 0, 0, CW, CH);
            }

            // Top category segmented bar + fixed "+" button.
            double[] pillWidths = new double[CategoryKeys.Length];
            double pillsW = 0.0;
            for (int i = 0; i < CategoryKeys.Length; i++)
            {
                int textLen = _catLabels[i].Text.Length;
                pillWidths[i] = Math.Clamp(textLen * (Loc.Chinese ? 12.5 : 7.0) + 22, 46, 98);
                if (i > 0)
                {
                    pillsW += 3;
                }
                pillsW += pillWidths[i];
            }
            double trackW = Math.Min(CW - 60 - CatAddGap - CatAddSize, pillsW + 2 * CatPad);
            double groupW = trackW + CatAddGap + CatAddSize;
            double trackLeft = (CW - groupW) / 2;
            Put(_catTrack, trackLeft, CatTop, trackW, CatTrackH);
            double cx = trackLeft + CatPad;
            for (int i = 0; i < CategoryKeys.Length; i++)
            {
                double pw = pillWidths[i];
                if (i == 0)
                {
                    Put(_catActive, cx, CatTop + CatPad, pw, CatPillH);
                }
                Box(_catLabels[i], cx, CatTop + CatPad, pw, CatPillH);
                cx += pw + 3;
            }
            double addLeft = trackLeft + trackW + CatAddGap;
            double addTop = CatTop + (CatTrackH - CatAddSize) / 2;
            Put(_catAdd, addLeft, addTop, CatAddSize, CatAddSize);
            Box(_catAddGlyph, addLeft, addTop, CatAddSize, CatAddSize);

            // App grid settling in.
            double e = _opened == double.MaxValue ? 0 : Motion.EaseOut(Math.Clamp((Now - _opened) / OpenMs, 0, 1));
            double k = 1 + 0.08 * (1 - e);
            bool hideLabels = M.CurrentSettings.LaunchpadHideLabels;
            for (int i = 0; i < Apps.Length; i++)
            {
                double x = SideW + i % Cols * CellW;
                double y = GridTop + i / Cols * CellH;
                double top = y + (hideLabels ? (CellH - IconPx) / 2 : (CellH - IconPx - 8 - 16) / 2);
                Put(_icons[i], x + (CellW - IconPx) / 2, top, IconPx, IconPx);
                var scale = (ScaleTransform)_icons[i].RenderTransform;
                scale.ScaleX = scale.ScaleY = k;
                _icons[i].Opacity = e;
                _names[i].Visibility = hideLabels ? Visibility.Collapsed : Visibility.Visible;
                if (!hideLabels)
                {
                    Box(_names[i], x + 4, top + IconPx + 8, CellW - 8, 16);
                    _names[i].Opacity = e;
                }
            }

            // Pagination capsule indicator below the grid (first page active).
            const double ActiveDotW = 16, IdleDotW = 5, DotH = 5, DotGap = 7;
            double dotsTotalW = ActiveDotW + 2 * IdleDotW + 2 * DotGap;
            double dx = (CW - dotsTotalW) / 2;
            for (int i = 0; i < _dots.Length; i++)
            {
                double dw = i == 0 ? ActiveDotW : IdleDotW;
                _dots[i].Background = i == 0 ? _dotActive : _dotIdle;
                Put(_dots[i], dx, DotsY - DotH / 2, dw, DotH);
                dx += dw + DotGap;
            }

            // Bottom ergonomic footer: Search trough + centered System capsule button.
            double footerLeft = (CW - SearchW - FooterGap - SystemW) / 2;
            Put(_search, footerLeft, FooterTop, SearchW, FooterH);
            Box(_searchGlyph, footerLeft + 10, FooterTop, 18, FooterH);
            Box(_hint, footerLeft + 32, FooterTop, SearchW - 44, FooterH);

            double sysLeft = footerLeft + SearchW + FooterGap;
            Put(_systemBtn, sysLeft, FooterTop, SystemW, FooterH);
            double sysTextW = Math.Clamp(_systemLabel.Text.Length * (Loc.Chinese ? 12.5 : 7.0), 24, 48);
            double sysStart = sysLeft + Math.Max(8, (SystemW - (14 + 5 + sysTextW)) / 2);
            Box(_systemGlyph, sysStart, FooterTop, 14, FooterH);
            Box(_systemLabel, sysStart + 19, FooterTop, SystemW - (sysStart - sysLeft) - 23, FooterH);

            return _opened == double.MaxValue || Now - _opened < OpenMs;
        }
    }
}
