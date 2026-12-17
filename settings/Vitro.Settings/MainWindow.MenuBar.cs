using System.Collections.ObjectModel;
using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.UI;

namespace Vitro.Settings;

// An app kept on the menu bar (menuBarApps): its icon and name, and buttons to reorder or remove it.
public sealed partial class MenuBarAppVm : AppRowVm
{
    private readonly MainWindow _owner;

    internal MenuBarAppVm(MainWindow owner, PinnedApp app)
    {
        _owner = owner;
        App = app;
        Title = app.Name.Length > 0 ? app.Name : app.Path.Length > 0 ? System.IO.Path.GetFileNameWithoutExtension(app.Path) : app.Aumid;
        if (Title.Length == 0) Title = app.Aumid;
        IconSource = app.Path.Length > 0 ? app.Path : @"shell:AppsFolder\" + app.Aumid;
        UpName = Loc.F("Move up {0}", Title);
        DownName = Loc.F("Move down {0}", Title);
        RemoveName = Loc.F("Remove {0}", Title);
    }

    internal PinnedApp App { get; }
    private (ImageSource Source, Color Ink, WriteableBitmap Bitmap)? _template;

    // Same edge samples and transparency as MenuBarMask. Keep the app picker in its original colours.
    private static bool IsPlainGlyph(byte[] data)
    {
        bool light = true, dark = true;
        for (int i = 0; i + 3 < data.Length; i += 4)
        {
            int a = data[i + 3];
            if (a < 64) continue;
            int lo = Math.Min(data[i], Math.Min(data[i + 1], data[i + 2]));
            int hi = Math.Max(data[i], Math.Max(data[i + 1], data[i + 2]));
            light &= lo * 5 >= a * 4;
            dark &= hi * 5 <= a;
            if ((!light && !dark) || (hi - lo) * 8 > a) return false;
        }
        return true;
    }

    internal ImageSource? PreviewIcon(Color ink, bool monochrome)
    {
        if (Icon is not WriteableBitmap src) return Icon;
        if (monochrome && _template is { } cached && cached.Source == src && cached.Ink == ink) return cached.Bitmap;
        int w = src.PixelWidth, h = src.PixelHeight;
        byte[] data = src.PixelBuffer.ToArray();
        bool keepColor = !monochrome && !IsPlainGlyph(data);
        int At(int x, int y) => 4 * (x + y * w);
        int dx = w / 16, dy = h / 16;
        var edges = new List<int>();
        for (int i = 1; i <= 3; ++i)
        {
            edges.Add(At(w * i / 4, dy));
            edges.Add(At(w * i / 4, h - 1 - dy));
            edges.Add(At(dx, h * i / 4));
            edges.Add(At(w - 1 - dx, h * i / 4));
        }
        int Distance(int p, int bg)
        {
            int d = 0;
            for (int k = 0; k < 3; ++k)
                d = Math.Max(d, Math.Abs(data[p + k] - (data[bg + k] * data[p + 3] + 127) / 255));
            return d;
        }
        int tile = edges.FirstOrDefault(bg => data[bg + 3] >= 250 &&
            edges.Count(p => data[p + 3] >= 232 && Distance(p, bg) < 40) >= 9, -1);
        int White(int p) => Math.Min(data[p], Math.Min(data[p + 1], data[p + 2]));
        int light = 0, other = 0;
        for (int p = 0; p < data.Length; p += 4)
        {
            if (data[p + 3] < 192) continue;
            if (White(p) * 10 > 9 * data[p + 3]) ++light;
            else ++other;
        }
        bool cut = tile < 0 && light > 0 && other > light / 3;
        WriteableBitmap? Make(bool separate)
        {
            int l = w, t = h, r = -1, b = -1, visible = 0;
            byte[] alpha = new byte[w * h];
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    int p = At(x, y), a = data[p + 3];
                    if (separate && tile >= 0) a = Math.Clamp((Distance(p, tile) - 32) * 5 / 4, 0, a);
                    else if (separate && cut) a -= White(p) * 4 / 5;
                    alpha[p / 4] = (byte)a;
                    if (a < 64) continue;
                    ++visible;
                    l = Math.Min(l, x); r = Math.Max(r, x);
                    t = Math.Min(t, y); b = Math.Max(b, y);
                }
            }
            if (visible == 0 || (separate && visible * 16 < w * h)) return null;
            var result = new WriteableBitmap(r - l + 1, b - t + 1);
            byte[] bytes = new byte[(r - l + 1) * (b - t + 1) * 4];
            int pos = 0;
            for (int y = t; y <= b; ++y)
            {
                if (keepColor)
                {
                    int length = (r - l + 1) * 4;
                    Buffer.BlockCopy(data, At(l, y), bytes, pos, length);
                    pos += length;
                    continue;
                }
                for (int x = l; x <= r; ++x)
                {
                    int a = alpha[y * w + x] * ink.A / 255;
                    bytes[pos++] = (byte)(ink.B * a / 255);
                    bytes[pos++] = (byte)(ink.G * a / 255);
                    bytes[pos++] = (byte)(ink.R * a / 255);
                    bytes[pos++] = (byte)a;
                }
            }
            using (var stream = result.PixelBuffer.AsStream()) stream.Write(bytes);
            result.Invalidate();
            return result;
        }
        var bitmap = (!keepColor && (tile >= 0 || cut) ? Make(true) : null) ?? Make(false);
        if (bitmap != null && !keepColor) _template = (src, ink, bitmap);
        return bitmap;
    }
    public string UpName { get; }
    public string DownName { get; }
    public string RemoveName { get; }
    public bool CanUp { get; private set { if (field != value) { field = value; Raise(nameof(CanUp)); } } }
    public bool CanDown { get; private set { if (field != value) { field = value; Raise(nameof(CanDown)); } } }

    internal void SetPosition(int index, int count)
    {
        CanUp = index > 0;
        CanDown = index < count - 1;
    }

    public void MoveUp() => _owner.MoveMenuBarApp(this, -1);
    public void MoveDown() => _owner.MoveMenuBarApp(this, 1);
    public void Remove() => _owner.RemoveMenuBarApp(this);
}

// The menu bar's page (native/core/ui/menu_bar.h): on, its look (menuBarStyle) and height (menuBarHeight), and
// Vitro's mark and the bell (menuBarItems), with a strip over a wallpaper that shows it as it will look. Its right-hand entries are
// switched on their features' pages, under “Show on the taskbar” (MenuBarToggles); weather, Bluetooth,
// battery and network are always on it.
public sealed partial class MainWindow
{
    private readonly ObservableCollection<MenuBarAppVm> _menuBarApps = [];
    private Backdrop? _menuBarBackdrop;
    private string _menuBarBackdropKey = "";
    private int _menuBarGlassGen;
    private bool _menuBarLeftDark, _menuBarRightDark, _menuBarTopDark;
    private int _menuBarInkPhotoGen = -1;
    private readonly Image _menuBarLeftGlass = new() { Stretch = Stretch.Fill, IsHitTestVisible = false };
    private readonly Image _menuBarRightGlass = new() { Stretch = Stretch.Fill, IsHitTestVisible = false };

    private static double MenuBarContentScale(double height) => Math.Clamp(1.0 + (height - 24.0) * 0.0175, 1.0, 1.45);
    private static double MenuBarGapScale(double height) => 1.0 + (MenuBarContentScale(height) - 1.0) * 0.5;

    // The page's and the inspector's controls are the user controls'; their events come here.
    private void InitMenuBarPage()
    {
        MainMenuBar.AddAppsButton.Click += OnAddMenuBarApps;
        MainMenuBar.MenuBarAppList.ItemsSource = _menuBarApps;
        MainMenuBar.MenuBarAppsDragCompleted += OnMenuBarAppsDragCompleted;
        MainMenuBar.MenuBarStage.SizeChanged += (_, _) => RefreshMenuBarPreview();
        MainMenuBar.MenuBarGlassCanvas.Children.Add(_menuBarLeftGlass);
        MainMenuBar.MenuBarGlassCanvas.Children.Add(_menuBarRightGlass);
        SideMenuBar.MenuBarSwitch.Toggled += OnMenuBarToggled;
        SideMenuBar.MenuBarNotifyInClock.Toggled += (_, _) =>
        {
            if (_loading) return;
            Set(x => x.MenuBarNotifyInClock = SideMenuBar.MenuBarNotifyInClock.IsOn);
            RefreshMenuBarPreview();
        };
        SideMenuBar.MenuBarStatusCapsule.Toggled += (_, _) =>
        {
            if (_loading) return;
            Set(x => x.MenuBarStatusCapsule = SideMenuBar.MenuBarStatusCapsule.IsOn);
            RefreshMenuBarPreview();
        };
        SideMenuBar.MenuBarHideAppMenus.Toggled += (_, _) =>
        {
            if (_loading) return;
            Set(x => x.MenuBarHideAppMenus = SideMenuBar.MenuBarHideAppMenus.IsOn);
        };
        SideMenuBar.MenuBarAppMenus.Toggled += (_, _) =>
        {
            if (_loading) return;
            Set(x => x.MenuBarAppMenus = SideMenuBar.MenuBarAppMenus.IsOn);
            SideMenuBar.MenuBarHideAppMenus.IsEnabled = SideMenuBar.MenuBarAppMenus.IsOn; // nothing of the app's to hide without it
            RefreshMenuBarPreview();
        };
        SideMenuBar.MenuBarMonochrome.Toggled += (_, _) =>
        {
            if (_loading) return;
            Set(x => x.MenuBarMonochrome = SideMenuBar.MenuBarMonochrome.IsOn);
            RefreshMenuBarPreview();
        };
        SideMenuBar.MenuBarStylePicker.SelectionChanged += OnMenuBarStyleChanged;
        foreach (var tile in SideMenuBar.MenuBarItemTiles.Children.OfType<ToggleTile>()
            .Concat(SideMenuBar.MenuBarMonitorTiles.Children.OfType<ToggleTile>()))
        {
            tile.Toggled += OnMenuBarItemToggled;
        }
    }

    private void LoadMenuBarPage()
    {
        if (!_menuBarApps.Select(vm => vm.App).SequenceEqual(CurrentSettings.MenuBarApps))
        {
            _menuBarApps.Clear();
            foreach (var app in CurrentSettings.MenuBarApps)
            {
                var vm = new MenuBarAppVm(this, app);
                _menuBarApps.Add(vm);
                _ = LoadMenuBarIconAsync(vm);
            }
        }
        RefreshMenuBarApps();
        SideMenuBar.MenuBarSwitch.IsOn = CurrentSettings.MenuBar;
        SideMenuBar.MenuBarAppMenus.IsOn = CurrentSettings.MenuBarAppMenus;
        SideMenuBar.MenuBarHideAppMenus.IsOn = CurrentSettings.MenuBarHideAppMenus;
        SideMenuBar.MenuBarHideAppMenus.IsEnabled = CurrentSettings.MenuBarAppMenus;
        SideMenuBar.MenuBarStatusCapsule.IsOn = CurrentSettings.MenuBarStatusCapsule;
        SideMenuBar.MenuBarNotifyInClock.IsOn = CurrentSettings.MenuBarNotifyInClock;
        SideMenuBar.MenuBarMonochrome.IsOn = CurrentSettings.MenuBarMonochrome;
        string styleTag = CurrentSettings.MenuBarStyle is "light" or "dark" or "transparent" or "system" ? CurrentSettings.MenuBarStyle : "island";
        SideMenuBar.MenuBarStylePicker.SelectedItem = SideMenuBar.MenuBarStylePicker.Items.OfType<ComboBoxItem>()
            .FirstOrDefault(item => string.Equals(item.Tag as string, styleTag, StringComparison.Ordinal))
            ?? SideMenuBar.MenuBarStylePicker.Items[0];
        foreach (var tile in SideMenuBar.MenuBarItemTiles.Children.OfType<ToggleTile>()
            .Concat(SideMenuBar.MenuBarMonitorTiles.Children.OfType<ToggleTile>())
            .Concat(MenuBarFeatureToggles()))
        {
            if (tile.Tag is string id) tile.IsOn = CurrentSettings.MenuBarItems.Contains(id);
        }
        bool trayOnMenuBar = CurrentSettings.MenuBarItems.Contains("tray");
        TrayMenuBarStyleRow.Visibility = trayOnMenuBar ? Visibility.Visible : Visibility.Collapsed;
        string trayStyleTag = CurrentSettings.MenuBarTrayStyle == "inline" ? "inline" : "popup";
        foreach (var rb in TrayMenuBarStyle.Children.OfType<RadioButton>())
        {
            rb.IsChecked = string.Equals(rb.Tag as string, trayStyleTag, StringComparison.Ordinal);
        }
        RefreshMenuBarPreview();
    }

    private async Task LoadMenuBarIconAsync(MenuBarAppVm vm)
    {
        await LoadRowIconAsync(vm);
        if (_session.Closed) return;
        RefreshMenuBarPreview(); // the strip shows it too
    }

    private void RefreshMenuBarApps()
    {
        for (int i = 0; i < _menuBarApps.Count; i++)
            _menuBarApps[i].SetPosition(i, _menuBarApps.Count);
        bool empty = _menuBarApps.Count == 0;
        MainMenuBar.MenuBarAppsEmpty.Visibility = empty ? Visibility.Visible : Visibility.Collapsed;
        MainMenuBar.MenuBarAppList.Visibility = empty ? Visibility.Collapsed : Visibility.Visible;
        MainMenuBar.MenuBarAppCount.Text = $"{_menuBarApps.Count} / {BarSettings.MenuBarAppsMax}";
    }

    private void SyncMenuBarApps()
    {
        CurrentSettings.MenuBarApps = [.. _menuBarApps.Select(vm => vm.App)];
        RefreshMenuBarApps();
        RefreshMenuBarPreview();
        Changed();
    }

    internal void MoveMenuBarApp(MenuBarAppVm vm, int delta)
    {
        int index = _menuBarApps.IndexOf(vm), to = index + delta;
        if (index < 0 || to < 0 || to >= _menuBarApps.Count) return;
        _menuBarApps.Move(index, to);
        SyncMenuBarApps();
        FocusRowButton(MainMenuBar.MenuBarAppList, vm, delta < 0 ? "up" : "down");
    }

    internal void RemoveMenuBarApp(MenuBarAppVm vm)
    {
        int index = _menuBarApps.IndexOf(vm);
        if (index < 0) return;
        _menuBarApps.RemoveAt(index);
        SyncMenuBarApps();
        if (_menuBarApps.Count > 0)
            FocusRowButton(MainMenuBar.MenuBarAppList, _menuBarApps[Math.Min(index, _menuBarApps.Count - 1)], "remove");
    }

    private void OnMenuBarAppsDragCompleted(ListViewBase sender, DragItemsCompletedEventArgs args)
    {
        var order = _menuBarApps.Select(v => v.App).ToList();
        if (order.SequenceEqual(CurrentSettings.MenuBarApps)) return;
        SyncMenuBarApps();
    }

    internal static bool SamePinnedAppIdentity(PinnedApp a, PinnedApp b) =>
        string.Equals(a.Path, b.Path, StringComparison.OrdinalIgnoreCase) &&
        string.Equals(a.Aumid, b.Aumid, StringComparison.OrdinalIgnoreCase) &&
        string.Equals(a.Args, b.Args, StringComparison.OrdinalIgnoreCase);

    // Chosen in Launchpad, as apps are chosen for its categories; each once, at most MenuBarAppsMax.
    private async void OnAddMenuBarApps(object sender, RoutedEventArgs e)
    {
        var button = (Button)sender;
        button.IsEnabled = false;
        List<PickedApp>? picked;
        try { picked = await _client.PickAppsAsync("menubar"); }
        finally { if (!_session.Closed) button.IsEnabled = true; }
        if (_session.Closed) return;
        bool added = false;
        foreach (var app in picked ?? [])
        {
            if (_menuBarApps.Count >= BarSettings.MenuBarAppsMax) break;
            var pin = app.Pin;
            if (_menuBarApps.Any(vm => SamePinnedAppIdentity(vm.App, pin))) continue;
            var vm = new MenuBarAppVm(this, pin);
            _menuBarApps.Add(vm);
            _ = LoadMenuBarIconAsync(vm);
            added = true;
        }
        if (added) SyncMenuBarApps();
    }

    // A feature's own “Show on the menu bar”, right under its “Show on the taskbar”: the tray, the input
    // method, the status and the time (MainWindow.xaml), now playing and Spotlight (MainWindow.Extras.cs).
    private ToggleTile MenuBarToggle(string id)
    {
        var tile = new ToggleTile
        {
            Title = Loc.T("Show on the menu bar"),
            SwitchName = Loc.T("Show on the menu bar"),
            Flat = true,
            Tag = id,
        };
        tile.Toggled += OnMenuBarItemToggled;
        return tile;
    }

    private IEnumerable<ToggleTile> MenuBarFeatureToggles() =>
        new[] { TrayMenuBarSwitch, ImeMenuBarSwitch, StatusMenuBarSwitch, ClockMenuBarSwitch, _npMenuBarSwitch, _spMenuBarSwitch }.OfType<ToggleTile>();

    private void OnMenuBarToggled(object s, RoutedEventArgs e) => Set(x => x.MenuBar = SideMenuBar.MenuBarSwitch.IsOn);

    private void OnMenuBarStyleChanged(object s, SelectionChangedEventArgs e)
    {
        if (_loading) return;
        if (SideMenuBar.MenuBarStylePicker.SelectedItem is ComboBoxItem { Tag: string t })
            Set(x => x.MenuBarStyle = t);
        RefreshMenuBarPreview();
    }

    // On: the entry joins at its own place (the order is the menu bar's, not the order of the clicks).
    internal void OnMenuBarItemToggled(object s, RoutedEventArgs e)
    {
        if (_loading || s is not ToggleTile { Tag: string id } tile) return;
        Set(x =>
        {
            var shown = new HashSet<string>(x.MenuBarItems);
            if (tile.IsOn) shown.Add(id); else shown.Remove(id);
            x.MenuBarItems = [.. BarSettings.MenuBarItemIds.Where(shown.Contains)];
        });
        if (id == "tray")
        {
            TrayMenuBarStyleRow.Visibility = tile.IsOn ? Visibility.Visible : Visibility.Collapsed;
        }
        RefreshMenuBarPreview();
    }

    private void OnMenuBarTrayStyleChanged(object s, RoutedEventArgs e)
    {
        if (_loading || s is not RadioButton { Tag: string tag })
        {
            return;
        }
        Set(x => x.MenuBarTrayStyle = tag);
        RefreshMenuBarPreview();
    }

    private static string MenuBarGlyph(string id) => id switch
    {
        "bluetooth" => "\uE702",
        "spotlight" => "\uE721",
        "notify" => "\uEA8F",
        _ => "",
    };

    // The menu bar over the photo, at its height: two glass islands or a full-width strip, with
    // height-adaptive typography, real backdrop ink adaptation, and » overflow folding.
    private void RefreshMenuBarPreview()
    {
        if (ContinuousCorners.Original(MainMenuBar.MenuBarStage) is not ImageBrush) MainMenuBar.MenuBarStage.Background = PhotoBrush();
        string style = CurrentSettings.MenuBarStyle;
        if (style == "system") style = SystemUsesLight() ? "light" : "dark";
        bool islands = style is not ("light" or "dark" or "transparent");
        double height = CurrentSettings.MenuBarHeight;
        double cs = MenuBarContentScale(height), gs = MenuBarGapScale(height);

        Color InkFor(bool dark) => dark ? Color.FromArgb(238, 0x11, 0x13, 0x17) : Color.FromArgb(248, 0xFF, 0xFF, 0xFF);
        bool leftDark = style == "light" || (islands ? _menuBarLeftDark : style == "transparent" && _menuBarTopDark);
        bool rightDark = style == "light" || (islands ? _menuBarRightDark : style == "transparent" && _menuBarTopDark);
        Color leftInk = InkFor(leftDark), rightInk = InkFor(rightDark);

        double stripPadH = islands ? 6 : 14;
        var strip = MainMenuBar.MenuBarPreviewStrip;
        strip.Height = islands ? height + 12 : height;
        strip.Padding = new Thickness(stripPadH, 0, stripPadH, 0);
        strip.BorderThickness = islands || style == "transparent" ? new Thickness(0) : new Thickness(0, 0, 0, 0.5);
        strip.BorderBrush = new SolidColorBrush(style == "light" ? Color.FromArgb(0x18, 0, 0, 0) : Color.FromArgb(0x55, 0, 0, 0));
        if (style == "transparent")
        {
            // Soft top scrim matching the transparent menu bar's legibility guard.
            var scrim = _menuBarTopDark ? Color.FromArgb(0x40, 0xFF, 0xFF, 0xFF) : Color.FromArgb(0x4A, 0x00, 0x00, 0x00);
            strip.Background = new LinearGradientBrush
            {
                StartPoint = new Windows.Foundation.Point(0, 0),
                EndPoint = new Windows.Foundation.Point(0, 1),
                GradientStops = { new GradientStop { Color = scrim, Offset = 0 }, new GradientStop { Color = Colors.Transparent, Offset = 1 } },
            };
        }
        else
        {
            strip.Background = new SolidColorBrush(style switch
            {
                "light" => Color.FromArgb(0xCC, 0xF2, 0xF2, 0xF5),
                "dark" => Color.FromArgb(0xB8, 0x20, 0x1E, 0x1E),
                _ => Colors.Transparent,
            });
        }

        double islandPad = Math.Round(10 * gs + Math.Max(0, (height - 32) * 0.25));
        foreach (var island in new[] { MainMenuBar.MenuBarPreviewLeftIsland, MainMenuBar.MenuBarPreviewRightIsland })
        {
            island.Height = islands ? height : double.NaN;
            island.CornerRadius = new CornerRadius(islands ? height / 2 : 0);
            island.Padding = islands ? new Thickness(islandPad, 0, islandPad, 0) : new Thickness(0);
            island.Background = null;
            island.BorderBrush = null;
            island.BorderThickness = new Thickness(0);
        }
        _menuBarLeftGlass.Visibility = _menuBarRightGlass.Visibility = islands ? Visibility.Visible : Visibility.Collapsed;

        var leftBrush = new SolidColorBrush(leftInk);
        var rightBrush = new SolidColorBrush(rightInk);
        double stageW = MainMenuBar.MenuBarStage.ActualWidth > 100 ? MainMenuBar.MenuBarStage.ActualWidth : 740;
        double stageH = MainMenuBar.MenuBarStage.ActualHeight > 100 ? MainMenuBar.MenuBarStage.ActualHeight : 300;
        double innerW = Math.Max(200, stageW - 2 * stripPadH);
        const double PreviewGap = 20;

        void Populate(double fit)
        {
            double fcs = cs * fit, fgs = gs * fit;
            double fIslandPad = Math.Round(10 * fgs + Math.Max(0, (height - 32) * 0.25 * fit));
            foreach (var island in new[] { MainMenuBar.MenuBarPreviewLeftIsland, MainMenuBar.MenuBarPreviewRightIsland })
                island.Padding = islands ? new Thickness(fIslandPad, 0, fIslandPad, 0) : new Thickness(0);
            MainMenuBar.MenuBarPreviewLeft.Spacing = Math.Round(12 * fgs);
            MainMenuBar.MenuBarPreviewRight.Spacing = Math.Round(12 * fgs);
            double fLeftFont = 13 * fcs, fStatusFont = 12 * fcs;
            TextBlock MakeLeft(string text, bool bold = false) => new()
            {
                Text = text,
                FontSize = fLeftFont,
                FontFamily = (FontFamily)Application.Current.Resources[bold ? "TitleFont" : "EmphasisFont"],
                Foreground = leftBrush,
                VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.NoWrap,
                TextTrimming = TextTrimming.CharacterEllipsis,
            };
            TextBlock MakeStatus(string text) => new()
            {
                Text = text,
                FontSize = fStatusFont,
                FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                Foreground = rightBrush,
                VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.NoWrap,
            };

            MainMenuBar.MenuBarPreviewRight.Children.Clear();
            foreach (var vm in _menuBarApps.Where(v => v.Icon != null))
            {
                MainMenuBar.MenuBarPreviewRight.Children.Add(new Image
                {
                    Source = vm.PreviewIcon(rightInk, CurrentSettings.MenuBarMonochrome),
                    Width = 13.5 * fcs,
                    Height = 13.5 * fcs,
                    VerticalAlignment = VerticalAlignment.Center
                });
            }
            var entries = PreviewEntries();
            bool IsTelemetry(string id) => id is "netspeed" or "sysmon";
            for (int i = 0; i < entries.Count; i++)
            {
                string id = entries[i];
                if (id == "spotlight" && !CurrentSettings.Spotlight) continue;
                MainMenuBar.MenuBarPreviewRight.Children.Add(MenuBarEntry(id, rightInk, fcs, fgs, height, CurrentSettings.MenuBarNotifyInClock, CurrentSettings.MenuBarTrayStyle == "inline", MakeStatus));
                if (IsTelemetry(id) && i + 1 < entries.Count && !IsTelemetry(entries[i + 1]))
                {
                    MainMenuBar.MenuBarPreviewRight.Children.Add(new Border
                    {
                        Width = 1,
                        Height = Math.Round(height * 0.42),
                        CornerRadius = new CornerRadius(0.5),
                        Background = new SolidColorBrush(Color.FromArgb((byte)(rightInk.A * 0.20), rightInk.R, rightInk.G, rightInk.B)),
                        VerticalAlignment = VerticalAlignment.Center,
                    });
                }
            }

            MainMenuBar.MenuBarPreviewLeft.Children.Clear();
            if (CurrentSettings.MenuBarItems.Contains("vitro"))
                MainMenuBar.MenuBarPreviewLeft.Children.Add(VitroMark(13 * fcs, leftInk));
            MainMenuBar.MenuBarPreviewLeft.Children.Add(MakeLeft(Loc.T("File Explorer"), true));
        }

        // First pass at 1:1 scale; if the preview frame is narrower than the real desktop and cannot hold
        // even the app name + right entries side by side, gently fit the preview scale so nothing ever collides.
        Populate(1.0);
        MainMenuBar.MenuBarPreviewRightIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
        MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
        double rightW = MainMenuBar.MenuBarPreviewRightIsland.DesiredSize.Width;
        double minLeftW = MainMenuBar.MenuBarPreviewLeftIsland.DesiredSize.Width;
        double fitScale = 1.0;
        if (minLeftW + rightW + PreviewGap > innerW)
        {
            fitScale = Math.Clamp(innerW / (minLeftW + rightW + PreviewGap + 24), 0.62, 0.96);
            Populate(fitScale);
            MainMenuBar.MenuBarPreviewRightIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
            MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
            rightW = MainMenuBar.MenuBarPreviewRightIsland.DesiredSize.Width;
        }

        double availableLeft = Math.Max(0, innerW - rightW - PreviewGap);
        MainMenuBar.MenuBarPreviewLeftIsland.MaxWidth = availableLeft;

        // Add app menus and fold trailing ones into » when space is tight (MenuBar::LayoutAppMenus).
        if (CurrentSettings.MenuBarAppMenus && availableLeft > 0)
        {
            double fLeftFont = 13 * cs * fitScale;
            TextBlock MakeMenu(string text) => new()
            {
                Text = text,
                FontSize = fLeftFont,
                FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                Foreground = leftBrush,
                VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.NoWrap,
            };
            string[] titles = [Loc.T("File"), Loc.T("Edit"), Loc.T("View")];
            var added = new List<TextBlock>();
            bool overflowed = false;
            foreach (string title in titles)
            {
                var item = MakeMenu(title);
                MainMenuBar.MenuBarPreviewLeft.Children.Add(item);
                MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
                if (MainMenuBar.MenuBarPreviewLeftIsland.DesiredSize.Width > availableLeft)
                {
                    MainMenuBar.MenuBarPreviewLeft.Children.Remove(item);
                    overflowed = true;
                    break;
                }
                added.Add(item);
            }
            if (overflowed)
            {
                var more = MakeMenu("\u00BB");
                MainMenuBar.MenuBarPreviewLeft.Children.Add(more);
                while (added.Count > 0)
                {
                    MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
                    if (MainMenuBar.MenuBarPreviewLeftIsland.DesiredSize.Width <= availableLeft) break;
                    MainMenuBar.MenuBarPreviewLeft.Children.Remove(added[^1]);
                    added.RemoveAt(added.Count - 1);
                }
                MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
                if (MainMenuBar.MenuBarPreviewLeftIsland.DesiredSize.Width > availableLeft)
                    MainMenuBar.MenuBarPreviewLeft.Children.Remove(more);
            }
        }
        MainMenuBar.MenuBarPreviewLeftIsland.Measure(new Windows.Foundation.Size(double.PositiveInfinity, height));
        double leftW = Math.Min(availableLeft, MainMenuBar.MenuBarPreviewLeftIsland.DesiredSize.Width);

        if (islands || style == "transparent")
            ScheduleMenuBarBackdrop(islands, height, stripPadH, leftW, rightW, stageW, stageH);
    }

    private void ScheduleMenuBarBackdrop(bool islands, double height, double stripPadH, double leftW, double rightW, double stageW, double stageH)
    {
        double rs = Math.Clamp(Content.XamlRoot?.RasterizationScale ?? 1, 1, 2);
        int pw = (int)Math.Round(stageW * rs), ph = (int)Math.Round(stageH * rs);
        if (pw < 16 || ph < 16) return;
        int gen = ++_menuBarGlassGen;
        int photoGen = Photo.Generation;
        var photo = Photo.Capture();
        var material = CurrentSettings.ForSurface(MaterialSurface.Taskbar);
        double topY = islands ? 6 : 0;
        var leftTile = new GlassTile(stripPadH, topY, Math.Max(20, leftW), height, height / 2);
        var rightTile = new GlassTile(Math.Max(stripPadH, stageW - stripPadH - rightW), topY, Math.Max(20, rightW), height, height / 2);
        string bKey = $"{pw}x{ph}/{stageW:F1}x{stageH:F1}/{photoGen}";

        _ = Task.Run(() =>
        {
            Backdrop bg;
            if (_menuBarBackdrop != null && _menuBarBackdropKey == bKey)
            {
                bg = _menuBarBackdrop;
            }
            else
            {
                bg = Backdrop.Create(pw, ph, stageW, stageH, 0, 0, rs, photo.Value);
                _menuBarBackdrop = bg;
                _menuBarBackdropKey = bKey;
            }
            var baseSpec = GlassSpec.For(material, rs);
            bool DecideDark(GlassTile t)
            {
                int x = (int)Math.Round(t.X * rs), y = (int)Math.Round(t.Y * rs);
                int w = (int)Math.Round(t.W * rs), h = (int)Math.Round(t.H * rs);
                float luma = GlassRenderer.GlassLuma(bg, baseSpec, x, y, x + w, y + h);
                return material.TextColor == "dark" || (material.TextColor == "auto" && luma > GlassRenderer.FirstInkAt);
            }
            bool topDark = DecideDark(new GlassTile(0, 0, stageW, height, 0));
            bool leftDark = DecideDark(leftTile);
            bool rightDark = DecideDark(rightTile);

            GlassOverlay? leftOv = null, rightOv = null;
            if (islands)
            {
                GlassOverlay RenderIsland(GlassTile t, bool dark)
                {
                    var spec = baseSpec with { Radius = (float)(t.Radius * rs), Rim = 0.12f };
                    if (material.GlassStyle != "transparent")
                        spec = spec.WithInk(dark);
                    int inset = (int)spec.Inset, w = (int)Math.Round(t.W * rs), h = (int)Math.Round(t.H * rs);
                    int ow = w + 2 * inset, oh = h + 2 * inset;
                    byte[] px = new byte[ow * oh * 4];
                    GlassRenderer.DrawOverlay(bg, px, (int)Math.Round(t.X * rs) - inset, (int)Math.Round(t.Y * rs) - inset, ow, oh, spec);
                    return new GlassOverlay(ow, oh, px, 0);
                }
                leftOv = RenderIsland(leftTile, leftDark);
                rightOv = RenderIsland(rightTile, rightDark);
            }

            DispatcherQueue.TryEnqueue(() =>
            {
                if (_session.Closed || gen != _menuBarGlassGen) return;
                bool inkChanged = _menuBarInkPhotoGen != photoGen || _menuBarTopDark != topDark || _menuBarLeftDark != leftDark || _menuBarRightDark != rightDark;
                _menuBarInkPhotoGen = photoGen;
                _menuBarTopDark = topDark;
                _menuBarLeftDark = leftDark;
                _menuBarRightDark = rightDark;
                if (leftOv != null && rightOv != null)
                {
                    PlaceMenuBarGlass(_menuBarLeftGlass, leftTile, leftOv, rs);
                    PlaceMenuBarGlass(_menuBarRightGlass, rightTile, rightOv, rs);
                }
                if (inkChanged) RefreshMenuBarPreview();
            });
        });
    }

    private static void PlaceMenuBarGlass(Image image, GlassTile t, GlassOverlay o, double rs)
    {
        if (image.Source is not WriteableBitmap bmp || bmp.PixelWidth != o.Width || bmp.PixelHeight != o.Height)
            image.Source = bmp = new WriteableBitmap(o.Width, o.Height);
        using (var stream = bmp.PixelBuffer.AsStream()) stream.Write(o.Pixels, 0, o.Pixels.Length);
        bmp.Invalidate();
        double w = o.Width / rs, h = o.Height / rs;
        image.Width = w;
        image.Height = h;
        Canvas.SetLeft(image, t.X + t.W / 2 - w / 2);
        Canvas.SetTop(image, t.Y + t.H / 2 - h / 2);
    }

    // The right island's entries left to right, as MenuBar::Layout places them: with the status capsule,
    // the network, battery and control centre are one entry where the control centre's was.
    private List<string> PreviewEntries()
    {
        var ids = CurrentSettings.MenuBarItems.Where(id => id != "vitro").ToList();
        if (CurrentSettings.MenuBarNotifyInClock) ids.Remove("notify"); // the count is on the clock
        if (!CurrentSettings.MenuBarStatusCapsule) return ids;
        ids.RemoveAll(id => id is "network" or "battery" or "control");
        int at = ids.FindIndex(id => id is "nowplaying" or "notify" or "clock");
        ids.Insert(at < 0 ? ids.Count : at, "status");
        return ids;
    }

    // Vitro's four tiles, `s` wide, in the ink: full, two at 70%, one at 45% (MenuBar::PaintEntry).
    private static Grid VitroMark(double s, Color ink)
    {
        var mark = new Grid { Width = s, Height = s, VerticalAlignment = VerticalAlignment.Center };
        double cell = s * 0.43;
        double[] alpha = [1, 0.7, 0.7, 0.45];
        for (int i = 0; i < 4; i++)
        {
            mark.Children.Add(new Border
            {
                Width = cell,
                Height = cell,
                CornerRadius = new CornerRadius(1.5),
                HorizontalAlignment = i % 2 == 0 ? HorizontalAlignment.Left : HorizontalAlignment.Right,
                VerticalAlignment = i / 2 == 0 ? VerticalAlignment.Top : VerticalAlignment.Bottom,
                Background = new SolidColorBrush(Color.FromArgb((byte)(ink.A * alpha[i]), ink.R, ink.G, ink.B)),
            });
        }
        return mark;
    }

    // Windows' taskbar and Start in light mode, as the menu bar's system style follows.
    private static bool SystemUsesLight() =>
        Microsoft.Win32.Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "SystemUsesLightTheme", 1)
            is not int v || v != 0;

    private static FrameworkElement MenuBarEntry(string id, Color ink, double cs, double gs, double barHeight, bool notifyInClock, bool trayInline, Func<string, TextBlock> label)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Math.Round(5 * gs), VerticalAlignment = VerticalAlignment.Center };
        double markH = 12 * cs;
        switch (id)
        {
            case "netspeed":
                var netStack = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Spacing = -1.5 * cs };
                var upBrush = new SolidColorBrush(Color.FromArgb((byte)(ink.A * 0.82), ink.R, ink.G, ink.B));
                var downBrush = new SolidColorBrush(ink);
                double netFont = 9.5 * cs;
                netStack.Children.Add(new TextBlock
                {
                    Text = "↑ 12.4 KB/s",
                    FontSize = netFont,
                    FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                    Foreground = upBrush,
                    HorizontalTextAlignment = TextAlignment.Right,
                });
                netStack.Children.Add(new TextBlock
                {
                    Text = "↓ 1.8 MB/s",
                    FontSize = netFont,
                    FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                    Foreground = downBrush,
                    HorizontalTextAlignment = TextAlignment.Right,
                });
                return netStack;
            case "sysmon":
                var sysRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Math.Round(7 * gs), VerticalAlignment = VerticalAlignment.Center };
                var capBrush = new SolidColorBrush(Color.FromArgb((byte)(ink.A * 0.78), ink.R, ink.G, ink.B));
                var valBrush = new SolidColorBrush(ink);
                foreach (var (cap, val) in new[] { ("CPU", "12%"), ("GPU", "8%"), ("RAM", "45%") })
                {
                    var item = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 3.5 * gs, VerticalAlignment = VerticalAlignment.Center };
                    item.Children.Add(new TextBlock
                    {
                        Text = cap,
                        FontSize = 11 * cs,
                        FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                        Foreground = capBrush,
                        VerticalAlignment = VerticalAlignment.Center,
                        Margin = new Thickness(0, 0.5 * cs, 0, 0),
                    });
                    item.Children.Add(new TextBlock
                    {
                        Text = val,
                        FontSize = 12 * cs,
                        FontFamily = (FontFamily)Application.Current.Resources["EmphasisFont"],
                        Foreground = valBrush,
                        VerticalAlignment = VerticalAlignment.Center,
                    });
                    sysRow.Children.Add(item);
                }
                return sysRow;
            case "ime":
                var ime = label("中");
                ime.Width = markH;
                ime.TextAlignment = TextAlignment.Center;
                return ime;
            case "clock":
                var clockText = label(DateTime.Now.ToString(Loc.English ? "ddd MMM d  h:mm tt" : "M月d日 ddd  HH:mm", Loc.DateCulture));
                if (!notifyInClock) return clockText;
                row.Spacing = Math.Round(6 * gs);
                row.Children.Add(clockText);
                double badgeH = 14 * cs;
                row.Children.Add(new Border
                {
                    MinWidth = badgeH,
                    Height = badgeH,
                    CornerRadius = new CornerRadius(badgeH / 2),
                    Padding = new Thickness(4 * cs, 0, 4 * cs, 0),
                    Background = new SolidColorBrush(Color.FromArgb(255, 255, 69, 58)),
                    VerticalAlignment = VerticalAlignment.Center,
                    Child = new TextBlock
                    {
                        Text = "3",
                        FontSize = 9.5 * cs,
                        FontFamily = (FontFamily)Application.Current.Resources["TitleFont"],
                        Foreground = new SolidColorBrush(Colors.White),
                        HorizontalAlignment = HorizontalAlignment.Center,
                        VerticalAlignment = VerticalAlignment.Center,
                    },
                });
                return row;
            case "weather":
                row.Children.Add(SunGlyph(markH, ink));
                row.Children.Add(label("23°"));
                return row;
            case "battery":
                var (fill, charging, _) = BarFace.Battery();
                var percent = label($"{(int)Math.Round(fill * 100)}%");
                var battery = new BatteryGlyph { VerticalAlignment = VerticalAlignment.Center };
                battery.Update(markH * 1.8, ink, (int)Math.Round(fill * 100), charging);
                row.Children.Add(percent);
                row.Children.Add(battery);
                return row;
            case "status": // the capsule: the fan, the speaker, the battery (MenuBar::PaintStatusCapsule)
                var capsule = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Math.Round(8 * gs), VerticalAlignment = VerticalAlignment.Center };
                capsule.Children.Add(MenuBarEntry("network", ink, cs, gs, barHeight, false, false, label));
                capsule.Children.Add(new FontIcon
                {
                    Glyph = "\uE995",
                    FontSize = markH,
                    Foreground = new SolidColorBrush(ink),
                    VerticalAlignment = VerticalAlignment.Center,
                });
                capsule.Children.Add(MenuBarEntry("battery", ink, cs, gs, barHeight, false, false, label));
                return capsule;
            case "tray":
                if (trayInline)
                {
                    return new FontIcon
                    {
                        Glyph = "\uE76B",
                        FontSize = markH * 0.85,
                        Foreground = new SolidColorBrush(ink),
                        VerticalAlignment = VerticalAlignment.Center,
                    };
                }
                var dots = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 1.5 * cs, VerticalAlignment = VerticalAlignment.Center };
                double dotSize = 2.9 * cs;
                var dotBrush = new SolidColorBrush(ink);
                for (int d = 0; d < 3; d++)
                {
                    dots.Children.Add(new Border
                    {
                        Width = dotSize,
                        Height = dotSize,
                        CornerRadius = new CornerRadius(dotSize / 2),
                        Background = dotBrush,
                        VerticalAlignment = VerticalAlignment.Center,
                    });
                }
                return dots;
            case "network":
                double fanW = 16 * cs, fanH = markH;
                var fan = new WifiFan { Width = fanW, Height = fanH, VerticalAlignment = VerticalAlignment.Center };
                fan.Update(fanW / 2, fanH * 0.486, fanH * 0.972, 3, ink, StatusGlyph.Fade(ink, 0.28));
                return fan;
            case "control": return new ControlGlyph(15 * cs, ink) { VerticalAlignment = VerticalAlignment.Center };
            case "nowplaying": // the five bars, at rest (MenuBar::PaintEntry)
                var bars = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 1.11 * cs, VerticalAlignment = VerticalAlignment.Center };
                foreach (double h in new[] { 0.58, 0.86, 1.0, 0.80, 0.52 })
                {
                    bars.Children.Add(new Border
                    {
                        Width = 1.32 * cs,
                        Height = markH * h,
                        CornerRadius = new CornerRadius(0.66 * cs),
                        Background = new SolidColorBrush(ink),
                        VerticalAlignment = VerticalAlignment.Center,
                    });
                }
                return bars;
            default:
                return new FontIcon
                {
                    Glyph = MenuBarGlyph(id),
                    FontSize = markH,
                    Foreground = new SolidColorBrush(ink),
                    VerticalAlignment = VerticalAlignment.Center,
                };
        }
    }

    // The weather's sun in the ink (PaintWeatherSymbol over the menu bar): a disc and eight rays, `s` wide.
    private static Canvas SunGlyph(double s, Color ink)
    {
        var sun = new Canvas { Width = s, Height = s, VerticalAlignment = VerticalAlignment.Center, IsHitTestVisible = false };
        var brush = new SolidColorBrush(ink);
        double c = s / 2, r = 0.2 * s;
        var disc = new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 2 * r, Height = 2 * r, Fill = brush };
        Canvas.SetLeft(disc, c - r);
        Canvas.SetTop(disc, c - r);
        sun.Children.Add(disc);
        for (int i = 0; i < 8; i++)
        {
            double a = i * Math.PI / 4;
            sun.Children.Add(new Microsoft.UI.Xaml.Shapes.Line
            {
                X1 = c + Math.Cos(a) * 0.31 * s,
                Y1 = c + Math.Sin(a) * 0.31 * s,
                X2 = c + Math.Cos(a) * 0.43 * s,
                Y2 = c + Math.Sin(a) * 0.43 * s,
                Stroke = brush,
                StrokeThickness = Math.Max(1, 0.075 * s),
                StrokeStartLineCap = PenLineCap.Round,
                StrokeEndLineCap = PenLineCap.Round,
            });
        }
        return sun;
    }
}
