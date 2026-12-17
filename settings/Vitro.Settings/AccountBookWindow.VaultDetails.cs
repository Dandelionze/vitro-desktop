using System.Text.Json.Nodes;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private ProgressBar? _codeBar;
    private TextBlock? _remaining;

    private static Button BareButton(FrameworkElement content, string name, Func<Task> action)
    {
        var button = TextButton(name, action);
        button.Background = Tokens.Brush("TransparentBrush");
        button.BorderThickness = new Thickness(0);
        button.CornerRadius = new CornerRadius(10);
        button.Padding = new Thickness(6);
        button.HorizontalAlignment = HorizontalAlignment.Stretch;
        button.HorizontalContentAlignment = HorizontalAlignment.Stretch;
        button.Content = content;
        AutomationProperties.SetName(button, name);
        ToolTipService.SetToolTip(button, name);
        return button;
    }

    private static FontIcon SmallGlyph(string glyph) => new()
    {
        Glyph = glyph,
        FontSize = 15,
        Foreground = Tokens.Brush("InkSecondaryBrush"),
    };

    private static Border VaultBadge(VaultItem item, int size)
    {
        string title = item.Title.ToLowerInvariant();
        bool mail = title.Contains("邮箱") || title.Contains("mail") || title.Contains("outlook");
        bool design = title.Contains("设计") || title.Contains("figma") || title.Contains("素材");
        string service = title.Contains("claude") || title.Contains("anthropic") ? "claude"
            : title.Contains("codex") || title.Contains("openai") || title.Contains("chatgpt") ? "codex"
            : title.Contains("antigravity") || title.Contains("gemini") ? "antigravity" : "";
        bool note = !item.HasPassword && item.Totp == null;
        var tint = mail ? ColorHelper.FromArgb(255, 53, 130, 241) : design ? ColorHelper.FromArgb(255, 174, 99, 207)
            : note ? ColorHelper.FromArgb(255, 213, 151, 38) : ColorHelper.FromArgb(255, 34, 163, 142);
        var mark = new FontIcon
        {
            Glyph = mail ? "\uE715" : design ? "\uEB9F" : note ? "\uE70B" : "\uE8D7",
            FontSize = size / 2,
            Foreground = new SolidColorBrush(tint),
        };
        return new Border
        {
            Width = size,
            Height = size,
            CornerRadius = new CornerRadius(size * .29),
            Background = service.Length > 0 ? Tokens.Brush("HoverBrush") : new SolidColorBrush(ColorHelper.FromArgb(32, tint.R, tint.G, tint.B)),
            Child = service.Length > 0 ? Mark(service, size * .6) : mark,
        };
    }

    private static string Host(VaultItem item)
    {
        if (item.Urls.Count == 0) return "";
        return Website(item.Urls[0])?.Host ?? "";
    }

    private static Uri? Website(string url) =>
        Uri.TryCreate(url.Contains("://", StringComparison.Ordinal) ? url : "https://" + url, UriKind.Absolute, out var uri)
            && uri.Scheme is "http" or "https" ? uri : null;

    private ListViewItem VaultRow(VaultItem item)
    {
        var row = new ListViewItem
        {
            Tag = item.Id,
            MinHeight = 64,
            Padding = new Thickness(10, 7, 6, 7),
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            CornerRadius = new CornerRadius(12),
        };
        AutomationProperties.SetName(row, item.Title);
        // Populate the heavier controls only when their row enters the viewport.
        row.Loaded += (_, _) =>
        {
            if (row.Content != null) return;
            string sub = item.Username.Length > 0 ? BookAccount.Prefix(item.Username) : Host(item);
            var heading = Short(item.Title, 14, true);
            var identity = new StackPanel { Spacing = 3, VerticalAlignment = VerticalAlignment.Center };
            if (item.Favorite)
            {
                var star = SmallGlyph("\uE735");
                star.FontSize = 12;
                star.Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 237, 155, 21));
                identity.Children.Add(Columns(5, (star, 0), (heading, -1)));
            }
            else
            {
                identity.Children.Add(heading);
            }
            if (sub.Length > 0)
            {
                var name = Short(sub, 12);
                name.Foreground = Tokens.Brush("InkSecondaryBrush");
                identity.Children.Add(name);
            }
            FrameworkElement action = item.HasPassword
                ? BareButton(SmallGlyph("\uE8C8"), Loc.T("Copy password"), () => VaultCopy(item.Id, "password", Loc.T("Password")))
                : SmallGlyph("\uE76C");
            row.Content = Columns(9, (VaultBadge(item, 36), 36), (identity, -1), (action, 30));
        };
        return row;
    }

    private async Task VaultCopy(string id, string what, string label)
    {
        var (ok, _, error) = await _client.CommandAsync(new JsonObject { ["op"] = "vault-copy", ["id"] = id, ["what"] = what });
        if (!ok)
        {
            Message(FromCore(error));
            return;
        }
        _vaultToastTimer.Stop();
        _vaultToast.Text = Loc.F("{0} copied. The clipboard clears in 30 seconds.", label);
        _vaultToast.Foreground = Tokens.Brush("CardBrush");
        _vaultFeedback.Background = Tokens.Brush("InkBrush");
        _vaultFeedback.Visibility = Visibility.Visible;
        _vaultToastTimer.Start();
    }

    private async Task VaultCommand(JsonObject request)
    {
        var (ok, _, error) = await _client.CommandAsync(request);
        if (!ok) Message(FromCore(error));
        await ReloadVault();
    }

    private static Border Divider() => new() { Background = Tokens.Brush("SeparatorBrush"), Height = 1 };

    private Button CopyRow(VaultItem item, string name, string value, string what, FrameworkElement? extra = null)
    {
        var text = Label(value, extra == null ? 15 : 23, true);
        if (extra != null) text.FontFamily = new FontFamily("Consolas");
        var body = new StackPanel { Spacing = 4, Children = { Note(name), text } };
        var copy = SmallGlyph("\uE8C8");
        var content = Pair(body, extra == null ? copy : Row(extra, copy));
        var button = BareButton(content, Loc.T("Copy") + " · " + name, () => VaultCopy(item.Id, what, name));
        button.Padding = new Thickness(10, 10, 14, 10);
        return button;
    }

    private void RenderVaultDetail()
    {
        var item = _vault?.Items.FirstOrDefault(i => i.Id == _vaultSelected);
        if (item == null) return;
        string key = System.Text.Json.JsonSerializer.Serialize(item with { Totp = null }) + item.Totp?.Code;
        if (key != _vaultDetailKey)
        {
            _vaultDetailKey = key;
            _vaultDetail.Children.Clear();
            _remaining = null;
            _codeBar = null;
            if (_vaultNarrow)
            {
                var back = BareButton(Row(SmallGlyph("\uE72B"), Note(Loc.T("Back to list"))), Loc.T("Back"), () =>
                {
                    _vaultShowDetail = false;
                    VaultPanes();
                    _vaultItems.Focus(FocusState.Programmatic);
                    return Task.CompletedTask;
                });
                back.HorizontalAlignment = HorizontalAlignment.Left;
                _vaultDetail.Children.Add(back);
            }
            VaultHeading(item);
            VaultCredentials(item);
            VaultAssociations(item);
            if (item.Notes.Length > 0)
            {
                _vaultDetail.Children.Add(Divider());
                var notes = Label(item.Notes, 14);
                notes.IsTextSelectionEnabled = true;
                _vaultDetail.Children.Add(new StackPanel { Spacing = 6, Children = { Note(Loc.T("Notes")), notes } });
            }
        }
        if (_codeBar != null && _remaining != null && item.Totp is { } code)
        {
            _remaining.Text = $"{code.Remaining}s";
            _codeBar.Value = code.Remaining;
        }
    }

    private void VaultHeading(VaultItem item)
    {
        var lines = new StackPanel { Spacing = 4, VerticalAlignment = VerticalAlignment.Center };
        lines.Children.Add(Short(item.Title, 19, true));
        string host = Host(item);
        if (host.Length > 0) lines.Children.Add(Short(host, 12));
        var star = SmallGlyph(item.Favorite ? "\uE735" : "\uE734");
        star.FontSize = 19;
        if (item.Favorite) star.Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 237, 155, 21));
        var favorite = BareButton(star, item.Favorite ? Loc.T("Remove from favorites") : Loc.T("Add to favorites"),
            () => VaultCommand(new JsonObject { ["op"] = "vault-favorite", ["id"] = item.Id, ["favorite"] = !item.Favorite }));
        var edit = BareButton(SmallGlyph("\uE70F"), Loc.T("Edit item"), () => EditVaultItem(item.Id));
        var more = BareButton(SmallGlyph("\uE712"), Loc.T("More"), () => Task.CompletedTask);
        more.Flyout = new MenuFlyout { Items = { Item(Loc.T("Delete"), "\uE74D", () => DeleteVaultItem(item)) } };
        var tools = Row(favorite, edit, more);
        tools.Spacing = 2;
        _vaultDetail.Children.Add(Columns(10, (VaultBadge(item, 46), 46), (lines, -1), (tools, 0)));
        if (item.Tags.Count > 0) _vaultDetail.Children.Add(Note(string.Join("    ", item.Tags.Select(t => "# " + t))));
    }

    private void VaultCredentials(VaultItem item)
    {
        var rows = new StackPanel();
        void Add(UIElement row)
        {
            if (rows.Children.Count > 0) rows.Children.Add(Divider());
            rows.Children.Add(row);
        }
        if (item.Username.Length > 0) Add(CopyRow(item, Loc.T("User name"), item.Username, "username"));
        if (item.HasPassword) Add(CopyRow(item, Loc.T("Password"), "••••••••••••", "password"));
        if (item.Totp is { } code)
        {
            _remaining = Short("", 12, true);
            _codeBar = new ProgressBar { Minimum = 0, Maximum = code.Period, Width = 54, Height = 5 };
            var timer = new StackPanel { Spacing = 4, HorizontalAlignment = HorizontalAlignment.Center, Children = { _remaining, _codeBar } };
            string digits = code.Code.Length == 6 ? code.Code.Insert(3, " ") : code.Code;
            Add(CopyRow(item, Loc.T("One-time code"), digits, "totp", timer));
        }
        foreach (var f in item.Fields) Add(CopyRow(item, f.Name, f.Hidden ? "••••••••" : f.Value, "field:" + f.Index));
        if (rows.Children.Count > 0)
        {
            var panel = PanelCard(rows, 3);
            ContinuousCorners.SetPaint(panel, Tokens.Brush("PageBrush"));
            _vaultDetail.Children.Add(panel);
        }
        foreach (string url in item.Urls)
        {
            if (Website(url) is not { } uri)
            {
                _vaultDetail.Children.Add(Note(url));
                continue;
            }
            var caption = Short(url, 13);
            caption.Foreground = Tokens.Brush("AccentBrush");
            var site = BareButton(Columns(10, (SmallGlyph("\uE774"), 18), (caption, -1), (SmallGlyph("\uE8A7"), 18)),
                Loc.T("Open website"), async () => await Windows.System.Launcher.LaunchUriAsync(uri));
            _vaultDetail.Children.Add(site);
        }
    }

    private void VaultAssociations(VaultItem item)
    {
        var linked = _state?.Related(item).ToList() ?? [];
        _vaultDetail.Children.Add(Divider());
        var title = Label(Loc.T("Account links"), 15, true);
        _vaultDetail.Children.Add(Pair(title, TextButton(Loc.T("Manage links"), () => ManageVaultLinks(item))));
        if (item.Links.Count == 0)
            _vaultDetail.Children.Add(Note(Loc.T("No linked accounts")));
        else if (_state != null && linked.Count < item.Links.Count)
            _vaultDetail.Children.Add(Note(Loc.T("Linked account removed")));
        foreach (var group in linked.GroupBy(a => a.Mailbox, StringComparer.OrdinalIgnoreCase))
        {
            var first = group.First();
            var rows = new StackPanel { Spacing = 2 };
            if (first.Mailbox.Length > 0) rows.Children.Add(Association(first, true));
            foreach (var a in group) rows.Children.Add(Association(a, false));
            if (group.Any(a => a.MailBannedAt > 0 || a.BannedAt > 0))
            {
                rows.Children.Add(TextButton(Loc.T("View ban records"), async () =>
                {
                    await Navigate(BookPage.Archive);
                    _search.Text = first.Mailbox.Length > 0 ? BookAccount.Prefix(first.Mailbox) : first.Label;
                }));
            }
            _vaultDetail.Children.Add(rows);
        }
    }

    private Button Association(BookAccount a, bool mail)
    {
        string name = mail ? Mail + " · " + BookAccount.Prefix(a.Mailbox) : a.Provider + " · " + a.Label;
        string status = mail ? a.MailBannedAt > 0 ? "banned" : "available" : a.Access;
        string text = status switch
        {
            "banned" => Loc.T("Banned"),
            "blocked" => Loc.T("Cannot sign in again"),
            "risk" => Loc.T("Sign-in at risk"),
            "expired" => Loc.T("Sign-in expired"),
            _ => mail ? Loc.T("Not banned") : a.Current ? Loc.T("In use") : Loc.T("Available"),
        };
        string tone = status is "banned" or "blocked" ? "Critical" : status is "risk" or "expired" ? "Caution" : "Success";
        var label = Short(text, 12, true);
        label.Foreground = Tokens.Brush($"Book{tone}Brush");
        var mark = mail ? (FrameworkElement)Glyph("\uE715") : Mark(a.Service, 21);
        var line = Columns(9, (mark, 22), (Short(name, 14, true), -1), (label, 0), (SmallGlyph("\uE76C"), 17));
        var button = BareButton(line, name + " · " + text, mail ? () => Ban(a, true) : () => Details(a));
        button.MinHeight = 40;
        if (!mail) ToolTipService.SetToolTip(button, AccessNote(a));
        return button;
    }

    private async Task DeleteVaultItem(VaultItem item)
    {
        var warning = Label(Loc.T("The item and everything in it are deleted. An exported backup keeps its copy."), 14);
        var dialog = Dialog(Loc.F("Delete {0}?", item.Title), warning, Loc.T("Delete"));
        if (await dialog.ShowAsync() == ContentDialogResult.Primary)
        {
            _vaultShowDetail = false;
            await VaultCommand(new JsonObject { ["op"] = "vault-delete", ["id"] = item.Id });
        }
    }
}
