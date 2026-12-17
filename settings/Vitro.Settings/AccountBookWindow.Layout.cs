using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private readonly List<TextBlock> _captions = [];
    private readonly TextBlock _brand = Label(Loc.T("AI Account Book"), 17, true);
    private readonly StackPanel _rail = new() { Spacing = 5 };
    private readonly StackPanel _bottom = new() { Spacing = 5 };
    private readonly StackPanel _services = new() { Spacing = 5, Margin = new Thickness(0, 20, 0, 0) };

    private static FontIcon Glyph(string glyph) => new() { Glyph = glyph, FontSize = 18, Width = 22 };

    private static BitmapImage Artwork(string name) => new(new Uri($"ms-appx:///Assets/Accounts/{name}.png"));

    private static Image Mark(string name, double size = 23) => new() { Source = Artwork(name), Width = size, Height = size };

    private static TextBlock Note(string text)
    {
        var note = Label(text, 13);
        note.Foreground = Tokens.Brush("InkSecondaryBrush");
        return note;
    }

    private static TextBlock Short(string text, double size = 14, bool bold = false)
    {
        var label = Label(text, size, bold);
        label.TextWrapping = TextWrapping.NoWrap;
        label.TextTrimming = TextTrimming.CharacterEllipsis;
        return label;
    }

    private Button RailButton(StackPanel host, UIElement mark, string title, Func<Task> click)
    {
        var caption = Short(title);
        caption.ClearValue(TextBlock.ForegroundProperty);
        _captions.Add(caption);
        var button = TextButton(title, click);
        button.Content = Row(mark, caption);
        button.MinHeight = 42;
        button.BorderThickness = new Thickness(0);
        button.Padding = new Thickness(10, 6, 10, 6);
        button.Background = Tokens.Brush("TransparentBrush");
        button.CornerRadius = new CornerRadius(11);
        button.HorizontalAlignment = HorizontalAlignment.Stretch;
        button.HorizontalContentAlignment = HorizontalAlignment.Left;
        AutomationProperties.SetName(button, title);
        ToolTipService.SetToolTip(button, title);
        host.Children.Add(button);
        return button;
    }

    private void BuildBook()
    {
        _root.Background = Tokens.Brush("PageBrush");
        _root.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(226) });
        _root.ColumnDefinitions.Add(new ColumnDefinition());
        var side = new Grid { Padding = new Thickness(12, 26, 12, 18), Background = Tokens.Brush("HoverBrush") };
        side.RowDefinitions.Add(new RowDefinition());
        side.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var brand = Row(Mark("book", 33), _brand);
        brand.Margin = new Thickness(4, 0, 0, 24);
        _rail.Children.Add(brand);
        void Add(BookPage target, UIElement mark, StackPanel host) =>
            _nav[target] = RailButton(host, mark, PageName(target), () => Navigate(target));
        Add(BookPage.Accounts, Glyph("\uE77B"), _rail);
        Add(BookPage.Vault, Glyph("\uE72E"), _rail);
        Add(BookPage.Archive, Glyph("\uE7B8"), _rail);
        var services = Note(Loc.T("Services"));
        services.Margin = new Thickness(12, 0, 0, 4);
        _captions.Add(services);
        _services.Children.Add(services);
        Add(BookPage.Claude, Mark("claude"), _services);
        Add(BookPage.Codex, Mark("codex"), _services);
        Add(BookPage.Antigravity, Mark("antigravity"), _services);
        _rail.Children.Add(_services);
        _nav[BookPage.Accounts].Background = Tokens.Brush("CardBrush");
        _nav[BookPage.Accounts].Foreground = Tokens.Brush("AccentBrush");
        RailButton(_bottom, Glyph("\uE713"), Loc.T("Switching options"), EditOptions);
        var transfer = RailButton(_bottom, Glyph("\uE8B5"), Loc.T("Import and export"), () => Task.CompletedTask);
        transfer.Flyout = new MenuFlyout
        {
            Items = { Item(Loc.T("Import…"), "\uE8B5", ImportBook), Item(Loc.T("Export…"), "\uEDE1", ExportBook) },
        };
        var themeIcon = Glyph("\uE708");
        var themeButton = RailButton(_bottom, themeIcon, Loc.T("Dark mode"), () =>
        {
            _root.RequestedTheme = Tokens.Dark ? ElementTheme.Light : ElementTheme.Dark;
            return Task.CompletedTask;
        });
        var themeText = _captions[^1];
        void UpdateThemeButton()
        {
            themeText.Text = Tokens.Dark ? Loc.T("Light mode") : Loc.T("Dark mode");
            themeIcon.Glyph = Tokens.Dark ? "\uE706" : "\uE708";
            ToolTipService.SetToolTip(themeButton, themeText.Text);
            AutomationProperties.SetName(themeButton, themeText.Text);
        }
        UpdateThemeButton();
        _root.ActualThemeChanged += (_, _) =>
        {
            Tokens.SetDark(_root.ActualTheme == ElementTheme.Dark);
            _root.Background = Tokens.Brush("PageBrush");
            side.Background = Tokens.Brush("HoverBrush");
            _brand.Foreground = _heading.Foreground = _listTitle.Foreground = Tokens.Brush("InkBrush");
            services.Foreground = _summary.Foreground = Tokens.Brush("InkSecondaryBrush");
            foreach (var (key, button) in _nav)
            {
                button.Background = Tokens.Brush(key == _page ? "CardBrush" : "TransparentBrush");
                button.Foreground = Tokens.Brush(key == _page ? "AccentBrush" : "InkBrush");
            }
            _vaultListKey = "";
            _vaultCount.Foreground = Tokens.Brush("InkSecondaryBrush");
            _vaultTabs.Background = Tokens.Brush("FillBrush");
            foreach (var pill in _vaultTabs.Children.OfType<Border>()) pill.Background = Tokens.Brush("SegmentSelectedBrush");
            UpdateThemeButton();
            if (_state != null) Render(_state);
        };
        side.Children.Add(new ScrollViewer { Content = _rail, HorizontalContentAlignment = HorizontalAlignment.Stretch });
        Grid.SetRow(_bottom, 1);
        side.Children.Add(_bottom);
        _root.Children.Add(side);

        _heading.Text = PageName(BookPage.Accounts);
        _summary.Foreground = Tokens.Brush("InkSecondaryBrush");
        _tools.Children.Add(_summary);
        _tools.Children.Add(IconButton("\uE72C", Loc.T("Check now"), () => Command(new JsonObject { ["op"] = "refresh" })));
        var add = TextButton(Loc.T("Add account"), () => Task.CompletedTask, true);
        add.Content = Row(Glyph("\uE710"), new TextBlock { Text = Loc.T("Add account") });
        var menu = new MenuFlyout();
        foreach (string provider in new[] { "claude", "codex", "antigravity" })
        {
            string name = BookAccount.ProviderName(provider);
            if (menu.Items.Count > 0) menu.Items.Add(new MenuFlyoutSeparator());
            menu.Items.Add(Item(name + " · " + Loc.T("Import current"), "\uE8B5", () => ImportCurrent(provider)));
            menu.Items.Add(Item(name + " · " + Loc.T("Sign in another account"), "\uE710", SignInAnother(provider)));
        }
        add.Flyout = menu;
        _tools.Children.Add(add);
        var header = Pair(_heading, Row(_busy, _tools, _vaultTools));
        header.Margin = new Thickness(28, 22, 28, 12);
        _notice.Margin = new Thickness(28, 0, 28, 8);
        var body = new Grid();
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        body.RowDefinitions.Add(new RowDefinition());
        body.Children.Add(header);
        Grid.SetRow(_notice, 1);
        body.Children.Add(_notice);
        Grid.SetRow(_aiPage, 2);
        body.Children.Add(_aiPage);
        Grid.SetRow(_vaultPage, 2);
        body.Children.Add(_vaultPage);
        Grid.SetColumn(body, 1);
        _root.Children.Add(body);
        _vaultPage.Visibility = Visibility.Collapsed;
        BuildVaultPage(body);

        _pane.Children.Add(_suggest);
        _pane.Children.Add(_overview);
        FillChoices(_sort, [Loc.T("Default order"), Loc.T("Most left · 5h"), Loc.T("Most left · 7d"),
            Loc.T("Longest surviving"), Loc.T("Recently added")]);
        FillChoices(_filter, [Loc.T("All records"), Loc.T("Mailbox banned"), Loc.T("Claude banned"),
            Loc.T("Codex banned"), Loc.T("Sign-in at risk"), Loc.T("Cannot sign in again"), Loc.T("Antigravity banned")]);
        _filter.Visibility = Visibility.Collapsed;
        AutomationProperties.SetName(_search, _search.PlaceholderText);
        AutomationProperties.SetName(_sort, Loc.T("Sort accounts"));
        AutomationProperties.SetName(_filter, Loc.T("Filter records"));
        _search.TextChanged += (_, _) => ResetList();
        _pane.Children.Add(Pair(_listTitle, Row(_search, _sort, _filter)));
        _pane.Children.Add(_list);
        _aiPage.Content = _pane;
        _root.SizeChanged += (_, args) =>
        {
            double width = args.NewSize.Width;
            bool rail = width < 980;
            _root.ColumnDefinitions[0].Width = new GridLength(rail ? 70 : 226);
            foreach (var text in _captions) text.Visibility = rail ? Visibility.Collapsed : Visibility.Visible;
            _brand.Visibility = _summary.Visibility = rail ? Visibility.Collapsed : Visibility.Visible;
            _search.Width = width < 700 ? 115 : 186;
            _pane.Padding = new Thickness(rail ? 14 : 28, 8, rail ? 14 : 28, 32);
            bool compact = width < 780;
            if (compact == _compact) return;
            _compact = compact;
            if (_state != null) Render(_state);
        };
    }

    private Task<JsonObject?> ImportCurrent(string service) => Command(new JsonObject { ["op"] = service + "-import" }, Loc.T("Account imported."));

    private void FillChoices(ComboBox control, string[] options)
    {
        foreach (string text in options) control.Items.Add(text);
        control.SelectedIndex = 0;
        control.MaxWidth = 164;
        control.SelectionChanged += (_, _) => ResetList();
    }

    private void ResetList()
    {
        _limit = 30;
        RenderList();
    }
}
