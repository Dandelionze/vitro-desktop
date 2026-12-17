using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private StackPanel VaultLinkPicker(HashSet<VaultLink> selected, string username, double height, TextBox? user = null)
    {
        var accounts = _vault?.Accounts ?? [];
        var known = _state?.All.ToDictionary(a => new VaultLink(a.Service, a.Id)) ?? [];
        var count = Note("");
        void UpdateCount() => count.Text = Loc.F("{0, number} selected", selected.Count);

        var panel = new StackPanel { Spacing = 8 };
        panel.Children.Add(Pair(Label(Loc.T("AI accounts (select multiple)"), 14, true), count));
        var available = accounts.Select(a => new VaultLink(a.Service, a.Id)).ToHashSet();
        if (_vault != null && selected.RemoveWhere(l => !available.Contains(l)) > 0)
            panel.Children.Add(Note(Loc.T("Saving will clear links to removed accounts.")));
        UpdateCount();
        if (accounts.Count == 0)
        {
            panel.Children.Add(Note(Loc.T("Add a Claude, Codex or Antigravity account first.")));
            return panel;
        }

        var search = new TextBox { PlaceholderText = Loc.T("Find by name, email or service") };
        AutomationProperties.SetName(search, search.PlaceholderText);
        if (accounts.Count > 6) panel.Children.Add(search);
        var rows = new StackPanel { Spacing = 2 };
        var scroll = new ScrollViewer { MaxHeight = height, Content = rows };
        panel.Children.Add(scroll);

        string address = username.Trim();
        void Fill()
        {
            string query = search.Text.Trim();
            rows.Children.Clear();
            var choices = accounts.Select(a =>
            {
                var key = new VaultLink(a.Service, a.Id);
                var account = known.GetValueOrDefault(key);
                string name = ShortName(a.Service) + " · " + a.Label;
                bool match = address.Length > 0 && address.Equals(account?.Mailbox, StringComparison.OrdinalIgnoreCase);
                return (Key: key, Account: account, Name: name, Match: match);
            }).Where(c => c.Name.Contains(query, StringComparison.OrdinalIgnoreCase) || c.Account?.Matches(query) == true)
                .OrderByDescending(c => c.Match).ThenByDescending(c => selected.Contains(c.Key)).ThenBy(c => c.Name);
            foreach (var (key, account, name, match) in choices)
            {
                var hint = Note(match ? Loc.T("Same mailbox") : "");
                if (match) hint.Foreground = Tokens.Brush("AccentBrush");
                var caption = Short(name, 14, true);
                var row = Columns(9, (Mark(key.Service, 21), 22), (caption, -1), (hint, 0));
                var check = new CheckBox
                {
                    Content = row,
                    HorizontalAlignment = HorizontalAlignment.Stretch,
                    HorizontalContentAlignment = HorizontalAlignment.Stretch,
                    IsChecked = selected.Contains(key),
                    MinHeight = 40,
                };
                AutomationProperties.SetName(check, name + " " + hint.Text);
                ToolTipService.SetToolTip(check, account?.Email is { Length: > 0 } email ? email : name);
                check.Checked += (_, _) => { selected.Add(key); UpdateCount(); };
                check.Unchecked += (_, _) => { selected.Remove(key); UpdateCount(); };
                rows.Children.Add(check);
            }
            if (rows.Children.Count == 0) rows.Children.Add(Note(Loc.T("No matching accounts")));
            scroll.ChangeView(null, 0, null);
        }

        search.TextChanged += (_, _) => Fill();
        if (user != null)
        {
            var mailboxes = known.Values.Select(a => a.Mailbox).ToHashSet(StringComparer.OrdinalIgnoreCase);
            user.TextChanged += (_, _) =>
            {
                string previous = address;
                address = user.Text.Trim();
                if (mailboxes.Contains(previous) || mailboxes.Contains(address)) Fill();
            };
        }
        Fill();
        return panel;
    }

    private async Task ManageVaultLinks(VaultItem item)
    {
        var selected = item.Links.ToHashSet();
        var error = Label("", 13);
        error.Foreground = Tokens.Brush("BookCriticalBrush");
        error.Visibility = Visibility.Collapsed;
        var picker = VaultLinkPicker(selected, item.Username, Math.Clamp(_root.ActualHeight - 325, 120, 334));
        var form = new StackPanel
        {
            Width = Math.Clamp(_root.ActualWidth - 112, 280, 456),
            Spacing = 12,
            Children = { Short(item.Title, 16, true), picker, error },
        };
        var dialog = Dialog(Loc.T("Manage links"), form, Loc.T("Save"));
        dialog.PrimaryButtonClick += async (_, args) =>
        {
            if (selected.SetEquals(item.Links)) return;
            var deferral = args.GetDeferral();
            var (ok, _, message) = await _client.CommandAsync(new JsonObject
            {
                ["op"] = "vault-links",
                ["id"] = item.Id,
                ["links"] = VaultLink.ToJson(selected),
            });
            if (!ok)
            {
                error.Text = FromCore(message);
                error.Visibility = Visibility.Visible;
                args.Cancel = true;
            }
            deferral.Complete();
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        await Reload();
        await ReloadVault();
    }
}
