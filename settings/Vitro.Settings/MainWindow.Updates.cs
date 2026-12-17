using System.Net;
using Microsoft.UI.Xaml;

namespace Vitro.Settings;

public sealed partial class MainWindow
{
    private bool _startupUpdateChecked, _showUpdateWhenReady;
    private MindSetRelease? _availableUpdate;

    private void InitUpdates()
    {
        MainAbout.ViewUpdateClicked += OnOpenUpdate;
        MainAbout.CheckForUpdatesClicked += OnCheckForUpdates;
        MainAbout.AutoUpdateToggled += OnAutoUpdateToggled;
    }

    private void OnAutoUpdateToggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        CurrentSettings.AutoUpdate = MainAbout.AutoUpdateToggle.IsOn;
        Changed();
    }

    private bool _showingUpdate, _quitForUpdate;

    private async void OnOpenUpdate(object sender, RoutedEventArgs e) => await ShowUpdateAsync();

    private async Task ShowUpdateAsync()
    {
        if (_availableUpdate is not { } release || _dialog != null || _session.Closed || _showingUpdate || _closePending || !_windowLoaded) return;
        _showingUpdate = true;
        try
        {
            do
            {
                await new UpdateDialog().ShowAsync(release, AskAsync);
                if (!release.Required || _session.Closed) return;
                _quitForUpdate = true;
                await CloseRequestedAsync();
            } while (!_session.Closed && !_closeAfterCore);
        }
        finally
        {
            _showingUpdate = false;
            if (!_closeAfterCore) _quitForUpdate = false;
        }
    }

    private async void ShowRequiredUpdate()
    {
        if (_availableUpdate?.Required == true) await ShowUpdateAsync();
    }

    private void OpenUpdates()
    {
        if (_session.Closed) return;
        if (_showingUpdate) return;
        SelectPage(9);
        _ = CheckForUpdatesAsync(showUpdate: true);
    }

    private async void OnCheckForUpdates(object sender, RoutedEventArgs e) => await CheckForUpdatesAsync(showUpdate: true);

    private async Task CheckForUpdatesAsync(bool showUpdate = false)
    {
        if (_session.Closed) return;
        _showUpdateWhenReady |= showUpdate;
        if (_updateCheck != null) return;
        using var cancel = new CancellationTokenSource();
        _updateCheck = cancel;
        MainAbout.CheckButton.IsEnabled = false;
        MainAbout.UpdateProgressRing.Visibility = Visibility.Visible;
        MainAbout.UpdateProgressRing.IsActive = true;
        _availableUpdate = null;
        MainAbout.ViewButton.Visibility = UpdateAvailableButton.Visibility = Visibility.Collapsed;
        MainAbout.CheckButton.Visibility = Visibility.Visible;
        MainAbout.UpdateStatusText.Text = Loc.T("Checking…");
        try
        {
            var current = typeof(MainWindow).Assembly.GetName().Version!;
            var release = await MindSetUpdates.CheckAsync(MindSetUpdates.Http, current, cancel.Token);
            if (cancel.IsCancellationRequested) return;
            if (release == null || release.Latest.Length == 0)
            {
                MainAbout.UpdateStatusText.Text = Loc.T("No release information yet.");
                return;
            }

            MainAbout.UpdateStatusText.Text = release.Required ? Loc.F("Required update: {0}", release.Latest)
                : release.HasUpdate ? Loc.F("Update available: {0}", release.Latest)
                : Loc.F("No update needed. Latest version: {0}", release.Latest);
            if (release.HasUpdate || release.Required)
            {
                _availableUpdate = release;
                MainAbout.CheckButton.Visibility = Visibility.Collapsed;
                MainAbout.ViewButton.Visibility = UpdateAvailableButton.Visibility = Visibility.Visible;
            }
        }
        catch (Exception error) when (MindSetUpdates.IsRequestError(error))
        {
            if (cancel.IsCancellationRequested) return;
            MainAbout.UpdateStatusText.Text = error switch
            {
                OperationCanceledException => Loc.T("Connection timed out. Try again."),
                HttpRequestException { StatusCode: HttpStatusCode.Forbidden or HttpStatusCode.TooManyRequests }
                    => Loc.T("Update service is busy. Try again later."),
                HttpRequestException or IOException => Loc.T("Could not check for updates. Check your connection."),
                _ => Loc.T("Could not read release information. Try again later."),
            };
        }
        finally
        {
            _updateCheck = null;
            showUpdate = _showUpdateWhenReady;
            _showUpdateWhenReady = false;
            if (!cancel.IsCancellationRequested)
            {
                MainAbout.UpdateProgressRing.IsActive = false;
                MainAbout.UpdateProgressRing.Visibility = Visibility.Collapsed;
                MainAbout.CheckButton.IsEnabled = true;
            }
        }
        if (showUpdate || _availableUpdate?.Required == true) await ShowUpdateAsync();
    }
}
