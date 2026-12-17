using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.ApplicationModel.DataTransfer;

namespace Vitro.Settings;

public sealed partial class UpdateDialog : UserControl
{
    private readonly ContentDialog _dialog = new()
    {
        CloseButtonText = Loc.T("Later"),
        PrimaryButtonText = Loc.T("Official website"),
    };

    public UpdateDialog()
    {
        InitializeComponent();
        Loc.Localize(Body);
        Logo.Source = new BitmapImage(new Uri("ms-appx:///Assets/vitro-256.png"));
        _dialog.Content = this;
    }

    internal async Task ShowAsync(MindSetRelease release, Func<ContentDialog, Task<ContentDialogResult>> show)
    {
        Headline.Text = release.Required ? Loc.T("Update required") : Loc.T("A new version is available");
        Versions.Text = $"Vitro Desktop   {typeof(UpdateDialog).Assembly.GetName().Version!.ToString(3)}   →   {release.Latest}";
        bool quit = false;
        if (release.Required)
        {
            _dialog.CloseButtonText = Loc.T("Quit Vitro");
            Requirement.Text = Loc.F("Install version {0} or later to continue using Vitro.", release.Minimum ?? release.Latest);
            Requirement.Visibility = Visibility.Visible;
            _dialog.CloseButtonClick += (_, _) => quit = true;
        }
        _dialog.PrimaryButtonClick += async (_, args) =>
        {
            args.Cancel = true;
            await OpenLinkAsync(release.Page);
        };
        if (!string.IsNullOrWhiteSpace(release.Notes))
        {
            Notes.Text = release.Notes;
            Changes.Visibility = Visibility.Visible;
        }
        using var lifetime = new CancellationTokenSource();
        _dialog.Opened += async (_, _) => await LoadAsync(lifetime.Token);
        _dialog.Closing += (_, args) =>
        {
            if (release.Required && !quit) args.Cancel = true;
            else lifetime.Cancel();
        };
        await show(_dialog);
    }

    private async Task LoadAsync(CancellationToken cancel)
    {
        try
        {
            var sources = await MindSetUpdates.SourcesAsync(MindSetUpdates.Http, cancel);
            if (cancel.IsCancellationRequested) return;
            foreach (var source in sources) AddSource(source);
            if (sources.Count == 0) ShowHint(Loc.T("Visit the official website for downloads."));
        }
        catch (Exception error) when (MindSetUpdates.IsRequestError(error))
        {
            if (cancel.IsCancellationRequested) return;
            ShowHint(Loc.T("Downloads unavailable. Try the official website."));
        }
        finally
        {
            Busy.IsActive = false;
            Busy.Visibility = Visibility.Collapsed;
        }
    }

    private void AddSource(DownloadSource source)
    {
        var row = (Border)((DataTemplate)Resources["DownloadRow"]).LoadContent();
        var provider = (TextBlock)row.FindName("Provider");
        var (label, iconFile) = source.Provider;
        provider.Text = label;
        var icon = (Image)row.FindName("ProviderIcon");
        if (iconFile != null)
            icon.Source = new BitmapImage(new Uri($"ms-appx:///Assets/Drives/{iconFile}"));
        else
            icon.Visibility = Visibility.Collapsed;
        var download = (Button)row.FindName("Download");
        download.Content = Loc.T("Download update");
        if (Channels.Children.Count == 0) download.Style = (Style)Application.Current.Resources["PrimaryButtonStyle"];
        ToolTipService.SetToolTip(download, source.Url.AbsoluteUri);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(download, Loc.F("Download from {0}", label));
        download.Click += async (_, _) => await OpenLinkAsync(source.Url);
        if (!string.IsNullOrWhiteSpace(source.Password))
        {
            ((StackPanel)row.FindName("CodeRow")).Visibility = Visibility.Visible;
            ((TextBlock)row.FindName("Code")).Text = Loc.F("Access code: {0}", source.Password);
            var copy = (HyperlinkButton)row.FindName("CopyButton");
            copy.Content = Loc.T("Copy");
            copy.Click += (_, _) => CopyCode(copy, source.Password);
        }
        Channels.Children.Add(row);
    }

    private void CopyCode(HyperlinkButton button, string code)
    {
        try
        {
            var data = new DataPackage();
            data.SetText(code);
            Clipboard.SetContent(data);
            button.Content = Loc.T("Code copied");
        }
        catch (COMException) { ShowHint(Loc.T("Select the access code to copy it manually.")); }
    }

    private async Task OpenLinkAsync(Uri url)
    {
        try
        {
            if (await Windows.System.Launcher.LaunchUriAsync(url)) return;
        }
        catch (COMException) { AppLog.Warn("Could not open the update link."); }
        ShowHint(Loc.T("Could not open the browser. Try again."));
    }

    private void ShowHint(string text)
    {
        Hint.Text = text;
        Hint.Visibility = Visibility.Visible;
    }
}
