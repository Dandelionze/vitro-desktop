using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.ApplicationModel.DataTransfer;

namespace Vitro.Settings;

// The account book's dialogs: signing in, editing, removing and the switching options.
internal sealed partial class AccountBookWindow
{
    private ContentDialog Dialog(string title, UIElement body, string confirm) => new()
    {
        XamlRoot = Content.XamlRoot,
        RequestedTheme = _root.ActualTheme,
        Title = title,
        Content = body,
        PrimaryButtonText = confirm,
        CloseButtonText = Loc.T("Cancel"),
        DefaultButton = ContentDialogButton.Primary,
    };

    // Claude's sign-in in the browser: the page shows a code (code#state) to paste back here. The CLI's
    // own sign-in is left alone.
    private async Task ClaudeLogin()
    {
        var start = await Command(new JsonObject { ["op"] = "claude-login-start" });
        if (start?["url"]?.GetValue<string>() is not { Length: > 0 } url) return;
        var code = new TextBox { Header = Loc.T("Code from the page"), PlaceholderText = "code#state" };
        var error = Label("", 13);
        error.Foreground = (Microsoft.UI.Xaml.Media.Brush)Application.Current.Resources["SystemFillColorCriticalBrush"];
        var open = TextButton(Loc.T("Open the sign-in page"), async () => await Windows.System.Launcher.LaunchUriAsync(new Uri(url)), true);
        var copy = TextButton(Loc.T("Copy link"), () =>
        {
            var data = new DataPackage();
            data.SetText(url);
            Clipboard.SetContent(data);
            return Task.CompletedTask;
        });
        var form = new StackPanel
        {
            Spacing = 12,
            Children =
            {
                Label(Loc.T("1. Sign in to Claude in the browser and allow access."), 14),
                Row(open, copy),
                Label(Loc.T("2. Copy the code the page shows and paste it here. The link works for 15 minutes."), 14),
                code,
                error,
            },
        };
        var dialog = Dialog(Loc.T("Add a Claude account"), form, Loc.T("Add account"));
        dialog.IsPrimaryButtonEnabled = false;
        code.TextChanged += (_, _) => dialog.IsPrimaryButtonEnabled = code.Text.Contains('#');
        dialog.PrimaryButtonClick += async (_, args) =>
        {
            var deferral = args.GetDeferral();
            var (ok, reply, message) = await _client.CommandAsync(new JsonObject { ["op"] = "claude-login-complete", ["code"] = code.Text.Trim() });
            if (!ok)
            {
                error.Text = FromCore(message);
                args.Cancel = true;
            }
            else
            {
                Message(Loc.F("Added {0}.", reply?["label"]?.GetValue<string>() ?? ""), true);
            }
            deferral.Complete();
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary)
            await _client.CommandAsync(new JsonObject { ["op"] = "claude-login-cancel" });
        await Reload();
    }

    private async Task CodexLoginNew()
    {
        var dialog = Dialog(Loc.T("Sign in another Codex account?"),
            Label(Loc.T("The Codex app quits, its current account is kept in the book, and it starts again at the sign-in page. After signing in, choose Import current. Do not sign out inside Codex: that ends the kept account's sign-in."), 14),
            Loc.T("Continue"));
        if (await dialog.ShowAsync() == ContentDialogResult.Primary)
            await Command(new JsonObject { ["op"] = "codex-login-new" }, Loc.T("Sign in in the Codex app, then choose Import current."));
    }

    private async Task AntigravityLoginNew()
    {
        var dialog = Dialog(Loc.T("Sign in another Antigravity account?"),
            Label(Loc.T("The Antigravity app quits, its current account is kept in the book, and it starts again at the sign-in page. After signing in, choose Import current. Do not sign out inside Antigravity: that ends the kept account's sign-in."), 14),
            Loc.T("Continue"));
        if (await dialog.ShowAsync() == ContentDialogResult.Primary)
            await Command(new JsonObject { ["op"] = "antigravity-login-new" }, Loc.T("Sign in in the Antigravity app, then choose Import current."));
    }

    private async Task Edit(BookAccount a)
    {
        var name = new TextBox
        {
            Header = Loc.T("Display name (blank uses the email prefix)"),
            Text = a.Label == a.DefaultName ? "" : a.Label,
            PlaceholderText = a.DefaultName,
            MaxLength = 60,
        };
        var notes = new TextBox { Header = Loc.T("Notes"), Text = a.Notes, MaxLength = 500, TextWrapping = TextWrapping.Wrap, AcceptsReturn = true, Height = 90 };
        var form = new StackPanel { Spacing = 10, Children = { name, notes } };
        var renews = new CalendarDatePicker { Header = Loc.T("Renewal date (leave empty to work it out)") };
        if (a.Service == "claude")
        {
            if (a.ExpiresOverride > 0) renews.Date = DateTimeOffset.FromUnixTimeMilliseconds(a.ExpiresOverride);
            form.Children.Add(renews);
        }
        var dialog = Dialog(Loc.T("Edit account"), form, Loc.T("Save"));
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        long expires = renews.Date is { } d ? new DateTimeOffset(d.Date.AddHours(12)).ToUnixTimeMilliseconds() : 0;
        await Command(new JsonObject
        {
            ["op"] = "account-update",
            ["service"] = a.Service,
            ["id"] = a.Id,
            ["label"] = string.IsNullOrWhiteSpace(name.Text) ? a.DefaultName : name.Text.Trim(),
            ["notes"] = notes.Text.Trim(),
            ["expires"] = expires,
        });
    }

    private async Task Remove(BookAccount a)
    {
        string body = a.Current
            ? Loc.T("It stays signed in where it is in use; Vitro only forgets its copy.")
            : Loc.T("Vitro forgets this account's sign-in. To use it again, sign in again.");
        var dialog = Dialog(Loc.F("Remove {0}?", a.Label), Label(body, 14), Loc.T("Remove"));
        if (await dialog.ShowAsync() == ContentDialogResult.Primary)
            await Command(new JsonObject { ["op"] = "account-remove", ["service"] = a.Service, ["id"] = a.Id });
    }

    private static RadioButtons Choice(string header, (string Value, string Label)[] items, string current)
    {
        var radios = new RadioButtons { Header = header };
        foreach (var (value, label) in items) radios.Items.Add(new RadioButton { Content = label, Tag = value });
        int index = Array.FindIndex(items, i => i.Value == current);
        radios.SelectedIndex = Math.Max(0, index);
        return radios;
    }

    private static string Picked(RadioButtons radios) => (radios.SelectedItem as RadioButton)?.Tag as string ?? "";

    private async Task EditOptions()
    {
        if (_state?.Options is not { } o) return;
        var mode = Choice(Loc.T("When the Claude account in use runs out"), [
            ("semi", Loc.T("Suggest a switch and wait for me")),
            ("auto", Loc.T("Switch to the account with the most left")),
            ("manual", Loc.T("Do nothing; I switch by hand")),
        ], o.Mode);
        NumberBox Number(string header, double value, double min, double max) => new()
        {
            Header = header,
            Value = value,
            Minimum = min,
            Maximum = max,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact,
            Width = 180,
        };
        var five = Number(Loc.T("5-hour limit at (% used)"), o.FiveHour, 1, 100);
        var week = Number(Loc.T("Weekly limit at (% used)"), o.SevenDay, 1, 100);
        var poll = Number(Loc.T("Check every (seconds)"), o.PollSecs, 60, 3600);
        var claudeProxy = Choice(Loc.T("Claude requests go through"), [
            ("cli", Loc.T("The Claude CLI's proxy (its settings.json)")), ("custom", Loc.T("This proxy")), ("none", Loc.T("No proxy")),
        ], o.ClaudeProxy);
        var claudeUrl = new TextBox { PlaceholderText = "http://127.0.0.1:7890", Text = o.ClaudeProxyUrl };
        var codexProxy = Choice(Loc.T("Codex requests go through"), [
            ("system", Loc.T("Windows' proxy")), ("custom", Loc.T("This proxy")), ("none", Loc.T("No proxy")),
        ], o.CodexProxy);
        var codexUrl = new TextBox { PlaceholderText = "http://127.0.0.1:7890", Text = o.CodexProxyUrl };
        var antigravityProxy = Choice(Loc.T("Antigravity requests go through"), [
            ("system", Loc.T("Windows' proxy")), ("custom", Loc.T("This proxy")), ("none", Loc.T("No proxy")),
        ], o.AntigravityProxy);
        var antigravityUrl = new TextBox { PlaceholderText = "http://127.0.0.1:7890", Text = o.AntigravityProxyUrl };
        void Sync()
        {
            claudeUrl.IsEnabled = Picked(claudeProxy) == "custom";
            codexUrl.IsEnabled = Picked(codexProxy) == "custom";
            antigravityUrl.IsEnabled = Picked(antigravityProxy) == "custom";
        }
        claudeProxy.SelectionChanged += (_, _) => Sync();
        codexProxy.SelectionChanged += (_, _) => Sync();
        antigravityProxy.SelectionChanged += (_, _) => Sync();
        Sync();
        var form = new StackPanel
        {
            Spacing = 14,
            Children = { mode, Row(five, week), poll, claudeProxy, claudeUrl, codexProxy, codexUrl, antigravityProxy, antigravityUrl,
                Label(Loc.T("Only HTTP proxies are supported. Codex and Antigravity can be switched only by hand."), 12) },
        };
        var history = new StackPanel { Spacing = 8 };
        if (_state.History.Count == 0) history.Children.Add(Note(Loc.T("No switches yet")));
        foreach (var h in _state.History)
        {
            string trigger = h.Trigger switch { "auto" => Loc.T("automatic"), "confirmed" => Loc.T("confirmed"), _ => Loc.T("by hand") };
            string service = h.Service switch { "codex" => "Codex", "antigravity" => "Antigravity", _ => "Claude" };
            history.Children.Add(Note($"{h.At.ToString("MM-dd HH:mm", Loc.DateCulture)}   {service}   {h.From} → {h.To}   ({trigger})"));
        }
        form.Children.Add(new Expander { Header = Loc.T("Switch history"), Content = history, HorizontalAlignment = HorizontalAlignment.Stretch });
        var dialog = Dialog(Loc.T("Switching options"), new ScrollViewer { Content = form, MaxHeight = 520 }, Loc.T("Save"));
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        static double Or(double v, double fallback) => double.IsNaN(v) ? fallback : v;
        var next = new AccountOptions(Picked(mode), Or(five.Value, o.FiveHour), Or(week.Value, o.SevenDay), (int)Or(poll.Value, o.PollSecs),
            Picked(claudeProxy), claudeUrl.Text.Trim(), Picked(codexProxy), codexUrl.Text.Trim(), Picked(antigravityProxy), antigravityUrl.Text.Trim());
        await Command(new JsonObject { ["op"] = "options", ["options"] = next.ToJson() }, Loc.T("Options saved."));
    }
}
