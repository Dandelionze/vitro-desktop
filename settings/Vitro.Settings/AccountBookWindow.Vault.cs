using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private readonly Grid _vaultPage = new() { Padding = new Thickness(28, 8, 28, 24), RowSpacing = 16 };
    private readonly StackPanel _vaultTools = Row();
    private readonly TextBox _vaultSearch = new() { PlaceholderText = Loc.T("Search the vault"), Width = 260 };
    private readonly ComboBox _vaultFilter = new() { MinWidth = 104, MaxWidth = 180 };
    private readonly SegmentTrack _vaultTabs = new();
    private readonly ListView _vaultItems = new() { SelectionMode = ListViewSelectionMode.Single, IsItemClickEnabled = true };
    private readonly StackPanel _vaultDetail = new() { Spacing = 14 };
    private readonly ScrollViewer _vaultScroll = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch };
    private readonly Grid _vaultSplit = new() { ColumnSpacing = 16 };
    private readonly TextBlock _vaultCount = Note("");
    private readonly Border _vaultFeedback = new()
    {
        CornerRadius = new CornerRadius(16),
        HorizontalAlignment = HorizontalAlignment.Center,
        VerticalAlignment = VerticalAlignment.Bottom,
        Margin = new Thickness(0, 0, 0, 12),
        IsHitTestVisible = false,
        Visibility = Visibility.Collapsed,
    };
    private readonly TextBlock _vaultToast = Label("", 13, true);
    private readonly DispatcherTimer _vaultToastTimer = new() { Interval = TimeSpan.FromSeconds(2) };
    private readonly DispatcherTimer _vaultSearchTimer = new() { Interval = TimeSpan.FromMilliseconds(160) };
    private readonly StackPanel _vaultEmpty = new() { Spacing = 16, VerticalAlignment = VerticalAlignment.Center };
    private VaultList? _vault;
    private string _vaultListKey = "", _vaultFilterKey = "", _vaultTab = "all";
    private string? _vaultDetailKey, _vaultSelected;
    private bool _vaultFilling, _vaultShowDetail, _vaultNarrow, _vaultLoading;
    private int _vaultRequest;
    private long _vaultNextState;

    private void BuildVaultPage(Grid body)
    {
        _vaultTools.Visibility = Visibility.Collapsed;
        var add = TextButton(Loc.T("New item"), () => EditVaultItem(null), true);
        add.Content = Row(Glyph("\uE710"), new TextBlock { Text = Loc.T("New item") });
        _vaultTools.Children.Add(_vaultCount);
        _vaultTools.Children.Add(add);
        _vaultPage.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        _vaultPage.RowDefinitions.Add(new RowDefinition());
        AutomationProperties.SetName(_vaultSearch, _vaultSearch.PlaceholderText);
        ToolTipService.SetToolTip(_vaultSearch, Loc.T("Search titles, user names, websites, tags and notes"));
        AutomationProperties.SetName(_vaultFilter, Loc.T("More filters"));
        void Tab(string name, string filter)
        {
            var tab = new RadioButton
            {
                GroupName = "VaultScope",
                Content = name,
                Tag = filter,
                IsChecked = filter == "all",
                Style = (Style)Application.Current.Resources["SegmentStyle"],
            };
            tab.Checked += async (_, _) =>
            {
                _vaultTab = filter;
                if (!_vaultFilling) await FilterVault();
            };
            _vaultTabs.Children.Add(tab);
        }
        Tab(Loc.T("All"), "all");
        Tab(Loc.T("Favorites"), "favorites");
        Tab(Loc.T("One-time code"), "totp");
        Tab("Claude", "claude");
        Tab("Codex", "codex");
        Tab("Antigravity", "antigravity");
        var find = Columns(10, (_vaultFilter, 0), (_vaultSearch, -1));
        var tabs = new ScrollViewer
        {
            Content = _vaultTabs,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
        };
        var bar = Columns(10, (tabs, -1), (find, 0));
        bar.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        bar.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        bar.RowSpacing = 0;
        _vaultPage.Children.Add(bar);
        _vaultSplit.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(0.39, GridUnitType.Star) });
        _vaultSplit.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(0.61, GridUnitType.Star) });
        _vaultSplit.Children.Add(PanelCard(_vaultItems, 6));
        _vaultScroll.Content = PanelCard(_vaultDetail, 20);
        _vaultScroll.VerticalAlignment = VerticalAlignment.Top;
        _vaultSplit.Children.Add(_vaultScroll);
        Grid.SetColumn(_vaultScroll, 1);
        Grid.SetRow(_vaultSplit, 1);
        _vaultPage.Children.Add(_vaultSplit);
        _vaultEmpty.Children.Add(Note(Loc.T("Loading items…")));
        Grid.SetRow(_vaultEmpty, 1);
        _vaultPage.Children.Add(_vaultEmpty);
        _vaultSplit.Visibility = Visibility.Collapsed;
        _vaultToast.HorizontalAlignment = HorizontalAlignment.Center;
        _vaultToast.Padding = new Thickness(14, 9, 14, 9);
        AutomationProperties.SetLiveSetting(_vaultToast, AutomationLiveSetting.Polite);
        _vaultFeedback.Child = _vaultToast;
        Grid.SetRow(_vaultFeedback, 2);
        body.Children.Add(_vaultFeedback);
        _vaultToastTimer.Tick += (_, _) =>
        {
            _vaultToastTimer.Stop();
            _vaultFeedback.Visibility = Visibility.Collapsed;
        };
        _vaultPage.SizeChanged += (_, args) =>
        {
            double width = args.NewSize.Width;
            bool wrap = width < 828;
            _vaultCount.Visibility = width < 480 ? Visibility.Collapsed : Visibility.Visible;
            _vaultSearch.Width = wrap ? double.NaN : Math.Clamp(width - 630, 170, 290);
            _vaultPage.Padding = new Thickness(width < 760 ? 14 : 28, 8, width < 760 ? 14 : 28, 24);
            Grid.SetRow(find, wrap ? 1 : 0);
            Grid.SetColumn(find, wrap ? 0 : 1);
            Grid.SetColumnSpan(find, wrap ? 2 : 1);
            Grid.SetColumnSpan(tabs, wrap ? 2 : 1);
            bar.RowSpacing = wrap ? 8 : 0;
            if (_vaultNarrow == (width < 720)) return;
            _vaultNarrow = width < 720;
            _vaultDetailKey = null;
            RenderVaultDetail();
            VaultPanes();
        };
        _vaultSearchTimer.Tick += async (_, _) =>
        {
            _vaultSearchTimer.Stop();
            if (_page == BookPage.Vault) await FilterVault();
        };
        _vaultSearch.TextChanged += (_, _) =>
        {
            if (_vaultFilling) return;
            _vaultSearchTimer.Stop();
            _vaultSearchTimer.Start();
        };
        _vaultFilter.SelectionChanged += async (_, _) =>
        {
            if (!_vaultFilling) await FilterVault();
        };
        _vaultItems.SelectionChanged += (_, _) =>
        {
            if (!_vaultFilling && _vaultItems.SelectedItem is ListViewItem { Tag: string id }) SelectVaultItem(id);
        };
        _vaultItems.ItemClick += (_, _) =>
        {
            _vaultShowDetail = true;
            VaultPanes();
        };
    }

    private void VaultPanes()
    {
        bool detail = _vaultNarrow && _vaultShowDetail;
        ((FrameworkElement)_vaultSplit.Children[0]).Visibility = detail ? Visibility.Collapsed : Visibility.Visible;
        Grid.SetColumnSpan((FrameworkElement)_vaultSplit.Children[0], _vaultNarrow ? 2 : 1);
        Grid.SetColumn(_vaultScroll, detail ? 0 : 1);
        Grid.SetColumnSpan(_vaultScroll, detail ? 2 : 1);
        _vaultScroll.Visibility = !_vaultNarrow || detail ? Visibility.Visible : Visibility.Collapsed;
    }

    private void SelectVaultItem(string id)
    {
        if (_vaultSelected == id) return;
        _vaultSelected = id;
        _poll.Interval = TimeSpan.FromSeconds(_vault?.Items.Any(i => i.Id == id && i.Totp != null) == true ? 1 : 5);
        _vaultScroll.ChangeView(null, 0, null, true);
        RenderVaultDetail();
    }

    private async Task FilterVault()
    {
        _vaultShowDetail = false;
        _vaultSearchTimer.Stop();
        await ReloadVault();
    }

    private void ResetVaultSearch(string query)
    {
        _vaultFilling = true;
        _vaultSearch.Text = query;
        _vaultFilter.SelectedIndex = _vaultFilter.Items.Count == 0 ? -1 : 0;
        _vaultTabs.Children.OfType<RadioButton>().First().IsChecked = true;
        _vaultTab = "all";
        _vaultFilling = false;
    }

    private async Task OpenVaultItem(string? id, string query = "")
    {
        ResetVaultSearch(query);
        _vaultSelected = id;
        _vaultShowDetail = id != null;
        _vaultDetailKey = null;
        _vault = null;
        _vaultSplit.Visibility = Visibility.Collapsed;
        await Navigate(BookPage.Vault);
    }

    private string VaultFilter() => (_vaultFilter.SelectedItem as ComboBoxItem)?.Tag as string ?? "all";

    private async Task PollVault()
    {
        if (_vaultLoading || _vaultSearchTimer.IsEnabled) return;
        if (Environment.TickCount64 >= _vaultNextState)
        {
            _vaultNextState = Environment.TickCount64 + 15000;
            await Reload();
        }
        if (_page == BookPage.Vault) await ReloadVault();
    }

    private async Task ReloadVault()
    {
        int request = ++_vaultRequest;
        string query = _vaultSearch.Text.Trim(), filter = VaultFilter();
        _vaultLoading = true;
        var list = await _client.VaultAsync(query, filter);
        if (request != _vaultRequest) return;
        _vaultLoading = false;
        if (_page != BookPage.Vault || query != _vaultSearch.Text.Trim()) return;
        _vault = list;
        if (list == null)
        {
            _vaultCount.Text = "";
            _vaultListKey = "";
            _vaultItems.Items.Clear();
            VaultEmpty(Loc.T("Vitro is not running. Start Vitro to manage accounts."));
            return;
        }
        FillVaultFilter(list);
        if (filter != VaultFilter())
        {
            await ReloadVault();
            return;
        }
        FillVaultList(list);
    }

    private static string ShortName(string service) => service switch { "claude" => "Claude", "antigravity" => "Antigravity", _ => "Codex" };

    private void FillVaultFilter(VaultList list)
    {
        var choices = new List<(string Key, string Label)> { ("all", Loc.T("More filters")) };
        foreach (var (name, count) in list.Tags) choices.Add(("tag:" + name, $"# {name} ({count})"));
        foreach (var a in list.Accounts) choices.Add(($"account:{a.Service}:{a.Id}", ShortName(a.Service) + " · " + a.Label));
        string key = string.Join("\n", choices.Select(c => c.Key + "\t" + c.Label));
        if (key == _vaultFilterKey) return;
        _vaultFilterKey = key;
        string current = VaultFilter();
        _vaultFilling = true;
        _vaultFilter.Items.Clear();
        foreach (var (k, label) in choices) _vaultFilter.Items.Add(new ComboBoxItem { Content = label, Tag = k });
        _vaultFilter.SelectedIndex = Math.Max(0, choices.FindIndex(c => c.Key == current));
        _vaultFilter.Visibility = choices.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        _vaultFilling = false;
    }

    private void VaultEmpty(string message, Button? action = null)
    {
        _vaultSplit.Visibility = Visibility.Collapsed;
        _vaultEmpty.Visibility = Visibility.Visible;
        _vaultEmpty.Children.Clear();
        _vaultEmpty.Children.Add(Glyph("\uE72E"));
        var text = Note(message);
        text.TextAlignment = TextAlignment.Center;
        _vaultEmpty.Children.Add(text);
        if (action == null) return;
        action.HorizontalAlignment = HorizontalAlignment.Center;
        _vaultEmpty.Children.Add(action);
    }

    private void FillVaultList(VaultList list)
    {
        var items = _vaultTab switch
        {
            "favorites" => [.. list.Items.Where(i => i.Favorite)],
            "totp" => [.. list.Items.Where(i => i.Totp != null)],
            "claude" or "codex" or "antigravity" => [.. list.Items.Where(i => i.LinkedTo(_vaultTab))],
            _ => list.Items,
        };
        _vaultCount.Text = Loc.F("{0, number} of {1, number}", items.Count, list.Total);
        _poll.Interval = TimeSpan.FromSeconds(items.Any(i => i.Id == _vaultSelected && i.Totp != null) ? 1 : 5);
        string key = string.Join("\n", items.Select(i => $"{i.Id}\t{i.Title}\t{i.Username}\t{i.Favorite}\t{i.HasPassword}"));
        if (_vaultListKey != key)
        {
            _vaultListKey = key;
            _vaultFilling = true;
            _vaultItems.Items.Clear();
            foreach (var item in items) _vaultItems.Items.Add(VaultRow(item));
            _vaultFilling = false;
        }
        if (items.Count == 0)
        {
            if (list.Total == 0)
            {
                VaultEmpty(Loc.T("No items yet. Add one, or import from another password manager."), TextButton(Loc.T("New item"), () => EditVaultItem(null)));
            }
            else
            {
                VaultEmpty(Loc.T("No matching items"), TextButton(Loc.T("Clear filters"), async () =>
                {
                    ResetVaultSearch("");
                    await FilterVault();
                }));
            }
            return;
        }
        _vaultEmpty.Visibility = Visibility.Collapsed;
        _vaultSplit.Visibility = Visibility.Visible;
        if (items.All(i => i.Id != _vaultSelected)) SelectVaultItem(items[0].Id);
        var selected = _vaultItems.Items.OfType<ListViewItem>().First(i => (string)i.Tag == _vaultSelected);
        if (!ReferenceEquals(_vaultItems.SelectedItem, selected))
        {
            _vaultFilling = true;
            _vaultItems.SelectedItem = selected;
            _vaultItems.ScrollIntoView(selected);
            _vaultFilling = false;
        }
        VaultPanes();
        RenderVaultDetail();
    }
}
