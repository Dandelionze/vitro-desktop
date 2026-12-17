using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Vitro.Settings;

// One account's card: its name, the two quota windows, what is wrong with it, and switching to it.
internal sealed partial class AccountBookWindow
{
    private readonly Dictionary<TextBlock, QuotaWindow> _resetLabels = [];
    private readonly DispatcherTimer _countdown = new() { Interval = TimeSpan.FromSeconds(1) };

    private void TickCountdown()
    {
        long now = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        foreach (var (label, window) in _resetLabels)
        {
            string text = window.ResetsAt <= now ? Loc.T("Reset pending") : Loc.F("Resets in {0}", window.Countdown(now));
            if (label.Text != text) label.Text = text;
        }
    }

    private TextBlock ResetLabel(QuotaWindow? window, long now)
    {
        var label = Note("—");
        label.FontSize = 12;
        if (window is not { ResetsAt: > 0 }) return label;
        label.Text = window.ResetsAt <= now ? Loc.T("Reset pending") : Loc.F("Resets in {0}", window.Countdown(now));
        ToolTipService.SetToolTip(label, BookAccount.Local(window.ResetsAt).ToString("yyyy-MM-dd HH:mm", Loc.DateCulture));
        label.Loaded += (_, _) => _resetLabels[label] = window;
        label.Unloaded += (_, _) => _resetLabels.Remove(label);
        return label;
    }

    private static SolidColorBrush Tone(string service) => new(service switch
    {
        "claude" => ColorHelper.FromArgb(255, 226, 121, 75),
        "antigravity" => ColorHelper.FromArgb(255, 52, 168, 110),
        _ => ColorHelper.FromArgb(255, 64, 132, 247),
    });

    private static string Remaining(QuotaWindow? window, long now) =>
        window == null ? "—" : window.Left(now) is int left ? $"{left}%" : Loc.T("Reset pending");

    private static ProgressBar Meter(QuotaWindow? window, long now, string service = "codex")
    {
        int? left = window?.Left(now);
        return new ProgressBar
        {
            Minimum = 0,
            Maximum = 100,
            Height = 6,
            Value = Math.Clamp(left ?? 0, 0, 100),
            VerticalAlignment = VerticalAlignment.Center,
            Background = Tokens.Brush("FillBrush"),
            Foreground = left switch
            {
                <= 10 => Tokens.Brush("BookCriticalBrush"),
                <= 25 => Tokens.Brush("BookCautionBrush"),
                _ => Tone(service),
            },
        };
    }

    private StackPanel Quota(string title, QuotaWindow? w, string service)
    {
        long now = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        string value = Remaining(w, now);
        return new StackPanel
        {
            Spacing = 6,
            Children =
            {
                Pair(Note(title), Label(value, value.Length > 5 ? 12 : 17, true)),
                Meter(w, now, service), ResetLabel(w, now),
            },
        };
    }

    private static string Five => Loc.T("5h left");
    private static string Week => Loc.T("7d left");
    // Antigravity's bars are its Gemini and Claude pools.
    private static string FiveOf(string service) => service == "antigravity" ? Loc.T("Gemini left") : Five;
    private static string WeekOf(string service) => service == "antigravity" ? Loc.T("Claude left") : Week;

    private static string DateText(long ms) => ms > 0 ? BookAccount.Local(ms).ToString("yyyy-MM-dd", Loc.DateCulture) : Loc.T("Unknown");

    private static string Lifetime(BookAccount a) => a.DaysAlive(DateTime.Now) switch
    {
        null => "—",
        0 => Loc.T("Under a day"),
        int days => Loc.F("{0, plural, one {# day} other {# days}}", days),
    };

    private static Grid Columns(double gap, params (FrameworkElement Child, double Width)[] cells)
    {
        var grid = new Grid { ColumnSpacing = gap };
        foreach (var (child, width) in cells)
        {
            Grid.SetColumn(child, grid.ColumnDefinitions.Count);
            grid.ColumnDefinitions.Add(new ColumnDefinition
            {
                Width = width == 0 ? GridLength.Auto : width < 0 ? new GridLength(-width, GridUnitType.Star) : new GridLength(width),
            });
            grid.Children.Add(child);
        }
        return grid;
    }

    private static Border PanelCard(UIElement child, double padding = 16) => new()
    {
        Style = (Style)Application.Current.Resources["GroupStyle"],
        CornerRadius = new CornerRadius(17),
        Padding = new Thickness(padding),
        Child = child,
    };

    private bool Includes(string service) => _page switch
    {
        BookPage.Claude => service == "claude",
        BookPage.Codex => service == "codex",
        BookPage.Antigravity => service == "antigravity",
        _ => true,
    };

    private void RenderOverview(AccountsState s)
    {
        var cards = new ResponsiveGrid { MinCellWidth = 316, MaxColumns = _page == BookPage.Accounts ? 2 : 1, Gap = 16 };
        if (Includes("claude")) cards.Children.Add(Card("claude", s.Claude));
        if (Includes("codex")) cards.Children.Add(Card("codex", s.Codex));
        if (Includes("antigravity")) cards.Children.Add(Card("antigravity", s.Antigravity));
        _overview.Children.Add(cards);
        var issues = s.All.Where(a => Includes(a.Service) && (a.Access is "risk" or "blocked" || (a.Current && a.Archived))).ToList();
        if (issues.Count == 0) return;
        var lines = new StackPanel { Spacing = 4 };
        foreach (var a in issues.OrderByDescending(a => a.Current).Take(3))
            lines.Children.Add(Label($"{a.Provider} · {a.Label}    {AccessNote(a)}", 13));
        if (issues.Count > 3) lines.Children.Add(Note(Loc.F("{0, number} more", issues.Count - 3)));
        var notice = PanelCard(Pair(lines, TextButton(Loc.T("View records"), () => Navigate(BookPage.Archive))), 12);
        ContinuousCorners.SetPaint(notice, Tokens.Brush("BookCautionBackgroundBrush"));
        _overview.Children.Add(notice);
    }

    private Border Card(string service, ServiceState state)
    {
        bool claude = service == "claude";
        var a = state.Accounts.FirstOrDefault(x => x.Current && !x.Archived);
        var layer = new Grid();
        string theme = Tokens.Dark ? "dark" : "light";
        layer.Children.Add(new Border
        {
            Background = new ImageBrush { ImageSource = Artwork($"{service}-{theme}"), Stretch = Stretch.Fill },
            CornerRadius = new CornerRadius(16, 16, 0, 0),
            Height = 147,
            VerticalAlignment = VerticalAlignment.Top,
        });
        var body = new StackPanel { Padding = new Thickness(19, 17, 19, 15), Spacing = 14 };
        layer.Children.Add(body);
        var title = Row(Mark(service, 25), Label(BookAccount.ProviderName(service), 17, true));
        if (a == null)
        {
            body.Children.Add(title);
            string hint = state.Accounts.Any(x => x.Current) ? Loc.T("This sign-in is unavailable.")
                : state.SignedIn ? Loc.F("Not imported · {0}", BookAccount.Prefix(state.LiveEmail))
                : claude ? Loc.T("The CLI is not signed in")
                : service == "antigravity" ? Loc.T("Antigravity is not signed in") : Loc.T("Codex is not signed in");
            body.Children.Add(Label(hint, 15, true));
            body.Children.Add(Note(claude ? Loc.T("Sign in or import the CLI's account to switch between Claude accounts.")
                : service == "antigravity" ? Loc.T("Import the account Antigravity is signed in with, then sign in another to switch between them.")
                : Loc.T("Import the account Codex is signed in with, then sign in another to switch between them.")));
            if (state.SignedIn && !state.Accounts.Any(x => x.Current))
            {
                body.Children.Add(Columns(20, (Quota(FiveOf(service), state.Live.FiveHour, service), -1),
                    (Quota(WeekOf(service), state.Live.SevenDay, service), -1)));
            }
            var actions = new ResponsiveGrid { MinCellWidth = 128, Gap = 8, MaxColumns = 2 };
            actions.Children.Add(TextButton(Loc.T("Import current"), () => ImportCurrent(service)));
            actions.Children.Add(TextButton(Loc.T("Add account"), SignInAnother(service), true));
            body.Children.Add(actions);
        }
        else
        {
            var badge = Label(a.CanSwitch ? Loc.T("In use") : Loc.T("Sign-in expired"), 12, true);
            badge.Foreground = Tokens.Brush(a.CanSwitch ? "BookSuccessBrush" : "BookCriticalBrush");
            title.Children.Add(new Border
            {
                CornerRadius = new CornerRadius(12),
                Background = Tokens.Brush("CardBrush"),
                Padding = new Thickness(9, 3, 9, 3),
                Child = badge,
            });
            body.Children.Add(Pair(title, Actions(a)));
            var name = Pair(Short(a.Label, 20, true), IconButton("\uE70F", Loc.T("Edit account"), () => Edit(a)));
            name.MaxWidth = 248;
            name.HorizontalAlignment = HorizontalAlignment.Left;
            body.Children.Add(new StackPanel { Children = { name, Note(Subtitle(a)) } });
            body.Children.Add(Columns(20, (Quota(FiveOf(service), a.Status.FiveHour, service), -1),
                (Quota(WeekOf(service), a.Status.SevenDay, service), -1)));
            var foot = Pair(Note(Loc.F("Imported {0}", DateText(a.AddedAt))), Label(Loc.F("Alive · {0}", Lifetime(a)), 13, true));
            foot.BorderBrush = Tokens.Brush("SeparatorBrush");
            foot.BorderThickness = new Thickness(0, 1, 0, 0);
            foot.Padding = new Thickness(0, 10, 0, 0);
            body.Children.Add(foot);
            if (a.Status.Error.Length != 0) body.Children.Add(Note(FromCore(a.Status.Error)));
            if (a.Vault.Count > 0) body.Children.Add(VaultShortcuts(a));
        }
        return PanelCard(layer, 0);
    }

    private static string Subtitle(BookAccount a)
    {
        string prefix = BookAccount.Prefix(a.Email);
        return string.Join("   ·   ", new[] { a.Plan, prefix == a.Label ? "" : prefix, a.MailBannedAt > 0 ? Loc.T("Mailbox banned") : "" }
            .Where(t => t.Length != 0).DefaultIfEmpty(a.Provider));
    }

    private Button Actions(BookAccount a)
    {
        var menu = new MenuFlyout();
        menu.Items.Add(Item(Loc.T("Account details"), "\uE946", () => Details(a)));
        menu.Items.Add(Item(Loc.T("Edit account"), "\uE70F", () => Edit(a)));
        menu.Items.Add(Item(Loc.T("Email and sign-in"), "\uE715", () => EditAccess(a)));
        menu.Items.Add(Item(Loc.T("Record a ban"), "\uE7B8", () => Ban(a)));
        foreach (var link in a.Vault) menu.Items.Add(Item(link.Title, "\uE72E", () => OpenVaultItem(link.Id)));
        menu.Items.Add(new MenuFlyoutSeparator());
        menu.Items.Add(Item(Loc.T("Remove"), "\uE74D", () => Remove(a)));
        var button = IconButton("\uE712", Loc.T("Account actions"), () => Task.CompletedTask);
        button.Flyout = menu;
        return button;
    }

    private Grid VaultShortcuts(BookAccount a, ContentDialog? owner = null)
    {
        var link = a.Vault[0];
        var open = new HyperlinkButton { Content = Short(link.Title + (a.Vault.Count > 1 ? $"  +{a.Vault.Count - 1}" : "")), Padding = new Thickness(0) };
        open.Click += async (_, _) =>
        {
            owner?.Hide();
            await OpenVaultItem(link.Id);
        };
        var keys = Row();
        if (link.HasPassword) keys.Children.Add(IconButton("\uE8C8", Loc.T("Copy password"), () => VaultCopy(link.Id, "password", Loc.T("Password"))));
        if (link.HasTotp) keys.Children.Add(IconButton("\uE928", Loc.T("Copy one-time code"), () => VaultCopy(link.Id, "totp", Loc.T("One-time code"))));
        return Pair(open, keys);
    }

    private Func<Task> SignInAnother(string service) => service switch
    {
        "claude" => ClaudeLogin,
        "antigravity" => AntigravityLoginNew,
        _ => CodexLoginNew,
    };

    private async Task Switch(BookAccount a)
    {
        if (a.Service == "antigravity")
        {
            var dialog = Dialog(Loc.F("Switch Antigravity to {0}?", a.Label),
                Label(Loc.T("The Antigravity app quits and starts again signed in with this account. Quit any agy CLI you started yourself first: it shares the sign-in."), 14),
                Loc.T("Switch"));
            if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
            await Command(new JsonObject { ["op"] = "antigravity-switch", ["id"] = a.Id }, Loc.F("Antigravity now uses {0}.", a.Label));
            return;
        }
        if (a.Service == "codex")
        {
            var dialog = Dialog(Loc.F("Switch Codex to {0}?", a.Label),
                Label(Loc.T("The Codex app quits and starts again signed in with this account. Its conversations come back with it. Quit any Codex CLI you started yourself first."), 14),
                Loc.T("Switch"));
            if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
            await Command(new JsonObject { ["op"] = "codex-switch", ["id"] = a.Id }, Loc.F("Codex now uses {0}.", a.Label));
            return;
        }
        await Command(new JsonObject { ["op"] = "claude-switch", ["id"] = a.Id }, Loc.F("The Claude CLI now uses {0}. Running sessions pick it up.", a.Label));
    }
}
