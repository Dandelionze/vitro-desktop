using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private void RenderList()
    {
        if (_state is not { } state || _page == BookPage.Vault) return;
        string query = _search.Text.Trim();
        _list.Children.Clear();
        int count;
        if (_page == BookPage.Archive)
        {
            count = RenderArchive(state, query);
        }
        else
        {
            var accounts = state.All.Where(a => Includes(a.Service) && !a.Archived && !a.Current && a.Matches(query));
            long now = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
            var sorted = _sort.SelectedIndex switch
            {
                1 => accounts.OrderByDescending(a => a.Status.FiveHour?.Left(now)),
                2 => accounts.OrderByDescending(a => a.Status.SevenDay?.Left(now)),
                3 => accounts.OrderByDescending(a => a.DaysAlive(DateTime.Now)),
                4 => accounts.OrderByDescending(a => a.AddedAt),
                _ => accounts.OrderBy(a => a.Label, StringComparer.CurrentCultureIgnoreCase),
            };
            var rows = sorted.ToList();
            count = rows.Count;
            _listTitle.Text = $"{Loc.T("Standby accounts")}   {count}";
            var table = new StackPanel();
            if (!_compact) table.Children.Add(TableRow(null, now));
            foreach (var a in rows.Take(_limit)) table.Children.Add(TableRow(a, now));
            if (count > 0) _list.Children.Add(PanelCard(table, 0));
        }
        if (count == 0)
        {
            string empty = query.Length > 0 ? Loc.T("No matching items") : _page == BookPage.Archive
                ? Loc.T("No matching ban records.") : Loc.T("Add or import an account to keep a spare here.");
            _list.Children.Add(PanelCard(Note(empty)));
        }
        if (count > _limit)
        {
            _list.Children.Add(TextButton(Loc.T("Show more"), () =>
            {
                _limit += 30;
                RenderList();
                return Task.CompletedTask;
            }));
        }
        if (_page != BookPage.Archive)
        {
            var options = new HyperlinkButton { Content = "Claude Code · " + ModeText(state.Options.Mode) };
            options.Click += async (_, _) => await EditOptions();
            var footer = new ResponsiveGrid { MinCellWidth = 240, MaxColumns = 2, Gap = 6 };
            if (Includes("claude")) footer.Children.Add(options);
            if (Includes("codex")) footer.Children.Add(Note(state.CodexRunning ? Loc.T("The Codex app is running") : Loc.T("The Codex app is not running")));
            if (Includes("antigravity"))
            {
                footer.Children.Add(Note(state.AntigravityRunning ? Loc.T("The Antigravity app is running") : Loc.T("The Antigravity app is not running")));
            }
            _list.Children.Add(footer);
        }
    }

    private StackPanel Mini(QuotaWindow? window, long now, string title, string service)
    {
        var value = Label(Remaining(window, now), 13, true);
        var bar = Meter(window, now, service);
        AutomationProperties.SetName(bar, title);
        return new StackPanel
        {
            Spacing = 3,
            VerticalAlignment = VerticalAlignment.Center,
            Children = { Pair(bar, value), ResetLabel(window, now) },
        };
    }

    private Grid TableRow(BookAccount? a, long now)
    {
        static Grid Cells(FrameworkElement name, FrameworkElement age, FrameworkElement five, FrameworkElement week, FrameworkElement actions) =>
            Columns(16, (name, -1.75), (age, 146), (five, -1), (week, -1), (actions, 126));
        if (a == null)
        {
            var header = Cells(Note(Loc.T("Account")), Note(Loc.T("Lifetime")), Note(Five), Note(Week), Note(Loc.T("Actions")));
            header.Padding = new Thickness(18, 12, 18, 12);
            header.Background = Tokens.Brush("HoverBrush");
            return header;
        }
        var identity = new StackPanel { Spacing = 3, Children = { Short(a.Label, 15, true), Short(Subtitle(a), 12) } };
        var name = new Button
        {
            Background = Tokens.Brush("TransparentBrush"),
            BorderThickness = new Thickness(0),
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            Padding = new Thickness(0),
            Content = Columns(10, (Mark(a.Service), 25), (identity, -1)),
        };
        name.Click += async (_, _) => await Edit(a);
        ToolTipService.SetToolTip(name, Loc.T("Edit account"));
        AutomationProperties.SetName(name, $"{a.Provider} {a.Label} · {Loc.T("Edit account")}");
        var age = new StackPanel { Spacing = 3, Children = { Label(Lifetime(a), 14, true), Note(Loc.F("Imported {0}", DateText(a.AddedAt))) } };
        var five = Mini(a.Status.FiveHour, now, FiveOf(a.Service), a.Service);
        var week = Mini(a.Status.SevenDay, now, WeekOf(a.Service), a.Service);
        var action = a.CanSwitch ? TextButton(Loc.T("Switch"), () => Switch(a))
            : TextButton(Loc.T("Sign in again"), SignInAnother(a.Service));
        action.Padding = new Thickness(10, 3, 10, 3);
        if (a.Service == "codex" && a.CanSwitch) ToolTipService.SetToolTip(action, Loc.T("Switch (restarts Codex)"));
        if (a.Service == "antigravity" && a.CanSwitch) ToolTipService.SetToolTip(action, Loc.T("Switch (restarts Antigravity)"));
        var buttons = Row(action, Actions(a));
        buttons.HorizontalAlignment = HorizontalAlignment.Right;
        var content = new StackPanel { Spacing = 7 };
        if (_compact)
        {
            content.Children.Add(Pair(name, buttons));
            content.Children.Add(Note($"{Loc.F("Imported {0}", DateText(a.AddedAt))}   ·   {Loc.F("Alive · {0}", Lifetime(a))}"));
            content.Children.Add(Columns(10, (Note("5h"), 22), (five, -1), (Note("7d"), 22), (week, -1)));
        }
        else
        {
            content.Children.Add(Cells(name, age, five, week, buttons));
        }
        if (a.Status.Error.Length > 0 || !a.CanSwitch)
            content.Children.Add(Note(a.CanSwitch ? FromCore(a.Status.Error) : AccessNote(a)));
        if (a.Notes.Length > 0) ToolTipService.SetToolTip(content, a.Notes);
        return new Grid
        {
            Children = { content },
            Padding = new Thickness(18, 13, 18, 13),
            BorderBrush = Tokens.Brush("SeparatorBrush"),
            BorderThickness = new Thickness(0, 1, 0, 0),
        };
    }
}
