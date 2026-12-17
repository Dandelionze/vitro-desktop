using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Vitro.Settings;

/// <summary>Application metadata, software update status, and settings file path.</summary>
public sealed partial class AboutPage : UserControl
{
    public AboutPage()
    {
        InitializeComponent();
        PublisherText.Text = $"{ProductIdentity.Author} · {ProductIdentity.Company}";
    }

    internal event RoutedEventHandler? ReportProblemClicked;
    private void OnReportProblem(object sender, RoutedEventArgs e) => ReportProblemClicked?.Invoke(sender, e);
    private void OnOpenUserAgreement(object sender, RoutedEventArgs e) => LegalDocuments.OpenUserAgreement();
    private void OnOpenPrivacyPolicy(object sender, RoutedEventArgs e) => LegalDocuments.OpenPrivacyPolicy();

    private void OnProfilesLoaded(object sender, RoutedEventArgs e)
    {
        if (Profiles.Children.Count != 0) return;
        AddProfile("tiktok", Loc.T("Douyin"), Loc.T("Open profile"),
            "https://www.douyin.com/user/MS4wLjABAAAAIAlYkaxIah9plO-YnMgDUq2Vp3kgEMZ-jtJnLV72BeU", qr: "douyin.png");
        AddProfile("xiaohongshu", Loc.T("RedNote"), Loc.T("Open profile"),
            "https://www.xiaohongshu.com/user/profile/5c36e1740000000005002c77", qr: "rednote.jpg");
        AddProfile("wechat-mp", Loc.T("WeChat Official Account"), "拾壹0x7f", qr: "wechat-mp.jpg");
        AddProfile("bilibili", Loc.T("Bilibili"), "UID 19276680", "https://space.bilibili.com/19276680");
        AddProfile("github", "GitHub", "shiyi-0x7f", "https://github.com/shiyi-0x7f");
    }

    private void AddProfile(string icon, string name, string detail, string? url = null, string? qr = null)
    {
        var logo = new Image
        {
            Width = 24,
            Height = 24,
            Source = new SvgImageSource(new Uri($"ms-appx:///Assets/Profiles/{icon}.svg")),
        };
        var badge = new Border
        {
            Width = 36,
            Height = 36,
            CornerRadius = new CornerRadius(11),
            Background = Tokens.Brush("OnAccentBrush"),
            Child = logo,
        };
        var label = new StackPanel
        {
            Spacing = 2,
            Children =
            {
                new TextBlock { Text = name, Style = (Style)Application.Current.Resources["RowTitleStyle"] },
                new TextBlock { Text = detail, Style = (Style)Application.Current.Resources["RowNoteStyle"] },
            },
        };
        var actions = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        FrameworkElement identity = label;
        if (url != null)
        {
            var caption = new Grid { ColumnSpacing = 4, Children = { label } };
            caption.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            caption.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var arrow = new FontIcon { Glyph = "\uE8A7", FontSize = 14 };
            Grid.SetColumn(arrow, 1);
            caption.Children.Add(arrow);
            var link = new HyperlinkButton
            {
                Content = caption,
                NavigateUri = new Uri(url),
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Padding = new Thickness(0),
            };
            string open = Loc.F("Open {0} profile", name);
            AutomationProperties.SetName(link, open);
            ToolTipService.SetToolTip(link, open);
            identity = link;
        }
        if (qr != null)
        {
            var scan = new Button
            {
                Content = ((DataTemplate)Resources["ProfileQrIcon"]).LoadContent(),
                Style = (Style)Application.Current.Resources["IconButtonStyle"],
                BorderThickness = new Thickness(0),
            };
            string caption = Loc.F("{0} QR code", name);
            AutomationProperties.SetName(scan, caption);
            ToolTipService.SetToolTip(scan, caption);
            scan.Click += (_, _) =>
            {
                var image = new Image
                {
                    Width = 222,
                    Height = 222,
                    Source = new BitmapImage(new Uri($"ms-appx:///Assets/Profiles/{qr}")),
                };
                AutomationProperties.SetName(image, caption);
                var paper = new Border
                {
                    Background = Tokens.Brush("OnAccentBrush"),
                    CornerRadius = new CornerRadius(14),
                    Padding = new Thickness(12),
                    Child = image,
                };
                var content = new StackPanel
                {
                    Spacing = 10,
                    Children = { paper, new TextBlock { Text = caption, HorizontalAlignment = HorizontalAlignment.Center } },
                };
                new Flyout { Content = content }.ShowAt(scan);
            };
            actions.Children.Add(scan);
        }
        var row = new Grid { ColumnSpacing = 10, Children = { badge, identity, actions } };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(identity, 1);
        Grid.SetColumn(actions, 2);
        Profiles.Children.Add(new Border
        {
            Style = (Style)Application.Current.Resources["TileStyle"],
            Padding = new Thickness(14, 12, 14, 12),
            Child = row,
        });
    }

    internal Image LogoImage => AboutLogo;
    internal TextBlock VersionLabel => VersionText;
    internal TextBlock PathLabel => PathText;
    internal TextBlock UpdateStatusText => UpdateStatus;
    internal ProgressRing UpdateProgressRing => UpdateProgress;
    internal Button CheckButton => CheckUpdateButton;
    internal Button ViewButton => ViewUpdate;
    internal event RoutedEventHandler? ViewUpdateClicked;
    private void OnViewUpdate(object sender, RoutedEventArgs e) => ViewUpdateClicked?.Invoke(sender, e);
    internal ToggleTile AutoUpdateToggle => AutoUpdateSwitch;

    internal event RoutedEventHandler? CheckForUpdatesClicked;
    internal event RoutedEventHandler? AutoUpdateToggled;

    internal void Load(BarSettings s) => AutoUpdateSwitch.IsOn = s.AutoUpdate;

    private void OnCheckForUpdates(object sender, RoutedEventArgs e) => CheckForUpdatesClicked?.Invoke(sender, e);
    private void OnAutoUpdateToggled(object sender, RoutedEventArgs e) => AutoUpdateToggled?.Invoke(sender, e);
}
