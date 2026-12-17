using System.Text.Json.Nodes;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using WinRT.Interop;

namespace Vitro.Settings;

// The AI Account Book (dev_docs/06): the Claude CLI's, Codex's and Antigravity's accounts, their quota, and switching
// between them. Vitro's core keeps the accounts and does the work; this window shows its state and sends
// commands over the account pipe.
internal sealed partial class AccountBookWindow : Window, IDisposable
{
    private readonly AccountsClient _client = new();
    private enum BookPage { Accounts, Vault, Archive, Claude, Codex, Antigravity }
    private BookPage _page;
    private readonly Grid _root = new();
    private readonly StackPanel _pane = new() { Spacing = 16, Padding = new Thickness(28, 8, 28, 32), MaxWidth = 1240 };
    private readonly ScrollViewer _aiPage = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock _heading = Label("", 26, true);
    private readonly StackPanel _tools = Row();
    private readonly StackPanel _overview = new() { Spacing = 14 };
    private readonly StackPanel _list = new() { Spacing = 12 };
    private readonly TextBox _search = new() { PlaceholderText = Loc.T("Search name or email"), Width = 186 };
    private readonly ComboBox _sort = new();
    private readonly ComboBox _filter = new();
    private readonly TextBlock _listTitle = Label("", 17, true);
    private readonly Dictionary<BookPage, Button> _nav = [];
    private int _limit = 30;
    private bool _compact;
    private readonly InfoBar _notice = new() { IsClosable = true };
    private readonly InfoBar _suggest = new() { IsClosable = false, Severity = InfoBarSeverity.Warning };
    private readonly TextBlock _summary = Label("", 13);
    private readonly ProgressRing _busy = new() { IsActive = false, Width = 18, Height = 18 };
    private readonly DispatcherTimer _poll = new() { Interval = TimeSpan.FromSeconds(3) };
    private AccountsState? _state;
    private string _shown = "";
    private bool _working;
    [System.Runtime.InteropServices.DllImport("user32.dll")] private static extern uint GetDpiForWindow(nint hwnd);
    private nint Handle => WindowNative.GetWindowHandle(this);

    internal AccountBookWindow(bool openVault = false)
    {
        Title = Loc.T("AI Account Book");
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "vitro.ico"));
        SystemBackdrop = new DesktopAcrylicBackdrop();
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        double scale = GetDpiForWindow(Handle) / 96.0;
        int width = Math.Min((int)(1160 * scale), area.Width * 94 / 100);
        int height = Math.Min((int)(880 * scale), area.Height * 92 / 100);
        AppWindow.MoveAndResize(new RectInt32(area.X + (area.Width - width) / 2, area.Y + (area.Height - height) / 2, width, height));
        BuildBook();
        Content = _root;
        _busy.IsActive = true;
        _poll.Tick += async (_, _) =>
        {
            if (_working || _loading) return;
            if (_page == BookPage.Vault) await PollVault();
            else await Reload();
        };
        Closed += (_, _) => Dispose();
        _countdown.Tick += (_, _) => TickCountdown();
        _countdown.Start();
        _poll.Start();
        _ = openVault ? Navigate(BookPage.Vault) : Reload();
    }

    private static string PageName(BookPage page) => page switch
    {
        BookPage.Vault => Loc.T("Password vault"),
        BookPage.Archive => Loc.T("Ban records"),
        BookPage.Claude => "Claude Code",
        BookPage.Codex => "Codex",
        BookPage.Antigravity => "Antigravity",
        _ => Loc.T("Account management"),
    };

    private async Task Navigate(BookPage page)
    {
        _page = page;
        _heading.Text = PageName(page);
        foreach (var (key, button) in _nav)
        {
            bool selected = key == page;
            button.Background = Tokens.Brush(selected ? "CardBrush" : "TransparentBrush");
            button.Foreground = Tokens.Brush(selected ? "AccentBrush" : "InkBrush");
        }
        bool vault = page == BookPage.Vault, archive = page == BookPage.Archive;
        _aiPage.Visibility = vault ? Visibility.Collapsed : Visibility.Visible;
        _vaultPage.Visibility = _vaultTools.Visibility = vault ? Visibility.Visible : Visibility.Collapsed;
        _vaultFeedback.Visibility = Visibility.Collapsed;
        if (!vault) _vaultShowDetail = false;
        _tools.Visibility = archive || vault ? Visibility.Collapsed : Visibility.Visible;
        _filter.Visibility = archive ? Visibility.Visible : Visibility.Collapsed;
        _sort.Visibility = archive ? Visibility.Collapsed : Visibility.Visible;
        _poll.Interval = TimeSpan.FromSeconds(vault ? 1 : 3);
        _limit = 30;
        _search.Text = "";
        _filter.SelectedIndex = 0;
        _aiPage.ChangeView(null, 0, null, true);
        _shown = "";
        if (_state != null) Render(_state);
        await Reload();
        if (vault && _page == BookPage.Vault) await ReloadVault();
    }

    private bool _loading;

    public void Dispose()
    {
        _poll.Stop();
        _countdown.Stop();
        _resetLabels.Clear();
        _vaultToastTimer.Stop();
        _vaultSearchTimer.Stop();
        _client.Dispose();
    }

    internal static TextBlock Label(string text, double size, bool bold = false) => new()
    {
        Text = text,
        FontSize = size,
        FontFamily = (FontFamily)Application.Current.Resources[bold ? "TitleFont" : "TextFont"],
        Foreground = Tokens.Brush("InkBrush"),
        VerticalAlignment = VerticalAlignment.Center,
        TextWrapping = TextWrapping.Wrap,
    };

    private static StackPanel Row(params UIElement[] children)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        foreach (var child in children) row.Children.Add(child);
        return row;
    }

    private static Grid Pair(FrameworkElement left, FrameworkElement right)
    {
        var grid = new Grid { ColumnSpacing = 12 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(right, 1);
        grid.Children.Add(left);
        grid.Children.Add(right);
        return grid;
    }

    private static Button IconButton(string glyph, string name, Func<Task> action)
    {
        var button = new Button { Style = (Style)Application.Current.Resources["IconButtonStyle"], Content = new FontIcon { Glyph = glyph, FontSize = 16 } };
        AutomationProperties.SetName(button, name);
        ToolTipService.SetToolTip(button, name);
        button.Click += async (_, _) => await action();
        return button;
    }

    private static Button TextButton(string text, Func<Task> action, bool accent = false)
    {
        var button = new Button { Content = text };
        if (accent) button.Style = (Style)Application.Current.Resources["PrimaryButtonStyle"];
        button.Click += async (_, _) => await action();
        return button;
    }

    private static MenuFlyoutItem Item(string label, string icon, Func<Task> action)
    {
        var item = new MenuFlyoutItem { Text = label, Icon = new FontIcon { Glyph = icon } };
        item.Click += async (_, _) => await action();
        return item;
    }

    private void Message(string text, bool success = false)
    {
        _notice.Severity = success ? InfoBarSeverity.Success : InfoBarSeverity.Error;
        _notice.Message = text;
        _notice.IsOpen = true;
    }

    // The core's messages are English; translated where the locale has them.
    private static string FromCore(string? message) => string.IsNullOrEmpty(message) ? Loc.T("Vitro did not answer. Is it running?") : Loc.T(message);

    // A command: the window waits, then shows the core's error or `success`, and reloads.
    private async Task<JsonObject?> Command(JsonObject request, string? success = null)
    {
        if (_working) return null;
        _working = _busy.IsActive = true;
        try
        {
            var (ok, reply, error) = await _client.CommandAsync(request);
            if (!ok) Message(FromCore(error));
            else if (success != null) Message(success, true);
            else _notice.IsOpen = false;
            return ok ? reply : null;
        }
        finally
        {
            _working = false;
            await Reload();
        }
    }

    private async Task Reload()
    {
        if (_loading) return;
        _loading = true;
        AccountsState? state;
        try { state = await _client.StateAsync(); }
        finally { _loading = false; }
        if (state == null)
        {
            _summary.Text = Loc.T("Vitro is not running. Start Vitro to manage accounts.");
            _busy.IsActive = _working;
            _overview.Children.Clear();
            _list.Children.Clear();
            _listTitle.Text = "";
            _list.Children.Add(Label(_summary.Text, 14));
            _suggest.IsOpen = false;
            _state = null;
            _shown = "";
            return;
        }
        _state = state;
        _busy.IsActive = _working || state.Checking;
        string last = state.LastPoll > 0 ? DateTimeOffset.FromUnixTimeMilliseconds(state.LastPoll).LocalDateTime.ToString("HH:mm", Loc.DateCulture) : "—";
        _summary.Text = Loc.F("Checked {0}", last);
        // Rebuild only on news (and each minute for the countdowns): a rebuild closes open menus.
        string key = System.Text.Json.JsonSerializer.Serialize(state with { Checking = false }) + DateTime.Now.ToString("HHmm");
        if (key == _shown) return;
        _shown = key;
        Render(state);
    }

    internal static string ModeText(string mode) => mode switch
    {
        "auto" => Loc.T("Switches automatically"),
        "manual" => Loc.T("Switches only by hand"),
        _ => Loc.T("Suggests a switch"),
    };

    private void Render(AccountsState s)
    {
        if (s.Error.Length > 0 && !_notice.IsOpen) Message(FromCore(s.Error));
        var pending = s.PendingTo == null ? null : s.Claude.Accounts.FirstOrDefault(a => a.Id == s.PendingTo);
        _suggest.IsOpen = pending != null && _page is BookPage.Accounts or BookPage.Claude;
        if (pending != null)
        {
            _suggest.Title = s.PendingReason == "sevenDay" ? Loc.T("The current Claude account reached its weekly limit") : Loc.T("The current Claude account reached its 5-hour limit");
            _suggest.Message = Loc.F("Switch the Claude CLI to {0}?", pending.Label);
            _suggest.ActionButton = null;
            _suggest.Content = Row(
                TextButton(Loc.T("Switch"), () => Command(new JsonObject { ["op"] = "switch-apply" }), true),
                TextButton(Loc.T("Not now"), () => Command(new JsonObject { ["op"] = "switch-dismiss" })));
        }

        _overview.Children.Clear();
        if (_page == BookPage.Vault)
        {
            _vaultDetailKey = null;
            if (_vault != null) FillVaultList(_vault);
            return;
        }
        if (_page != BookPage.Archive) RenderOverview(s);
        RenderList();
    }
}
