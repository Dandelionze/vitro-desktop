using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Microsoft.Win32;
using System.Net;

namespace Vitro.Settings;

public sealed partial class FeedbackDialog : UserControl
{
    private static readonly HttpClient Http = new(new HttpClientHandler { AllowAutoRedirect = false })
    {
        Timeout = TimeSpan.FromSeconds(15),
    };

    private readonly SccFeedback _client = new(Http);
    private readonly ContentDialog _dialog = new()
    {
        Title = Loc.T("Report a problem"),
        PrimaryButtonText = Loc.T("Sign in with WeChat"),
        CloseButtonText = Loc.T("Cancel"),
    };
    private string? _model;
    private string? _system;
    private string? _token;

    public FeedbackDialog()
    {
        InitializeComponent();
        Loc.Localize(Body);
        Area.SelectedItem = OtherFeature;
        HighlightOnFocus(Summary, SummaryLabel);
        HighlightOnFocus(Description, DescriptionLabel);
        _dialog.Content = this;
        _dialog.PrimaryButtonStyle = (Style)Application.Current.Resources["PrimaryButtonStyle"];
        Consent.Toggled += (_, _) =>
        {
            if (Consent.IsOn) PreviewDevice();
            Preview.Visibility = Consent.IsOn ? Visibility.Visible : Visibility.Collapsed;
        };
    }

    private void OnOpenPrivacyPolicy(object sender, RoutedEventArgs e) => LegalDocuments.OpenPrivacyPolicy();

    private static void HighlightOnFocus(TextBox input, TextBlock label)
    {
        input.GotFocus += (_, _) => label.Foreground = Tokens.Brush("AccentBrush");
        input.LostFocus += (_, _) => label.ClearValue(TextBlock.ForegroundProperty);
    }

    internal bool FirstVisit { get; private set; }
    private static bool _visited;

    private static bool MarkVisited()
    {
        if (_visited) return false;
        _visited = true;
        try
        {
            string path = Path.Combine(CoreClient.DataDirectory, "feedback-visited");
            if (File.Exists(path)) return false;
            File.WriteAllText(path, "1");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            AppLog.Warn("Could not save the first feedback visit.");
        }
        return true;
    }

    internal async Task ShowAsync(Func<ContentDialog, Task<ContentDialogResult>> show)
    {
        _dialog.Opened += (_, _) => FirstVisit = MarkVisited();

        Status.Text = Loc.T("Your report includes the app version and is linked to your WeChat sign-in. Omit passwords and personal data.");
        using var lifetime = new CancellationTokenSource();
        _dialog.Closing += (_, _) => lifetime.Cancel();
        _dialog.PrimaryButtonClick += async (_, args) =>
        {
            args.Cancel = true;
            await ContinueAsync(lifetime.Token);
        };
        await show(_dialog);
    }

    private void PreviewDevice()
    {
        _system = $"Windows {Environment.OSVersion.Version}";
        try
        {
            using var bios = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS");
            _model = bios?.GetValue("SystemProductName") as string;
            if (_model?.Length > 100) _model = _model[..100];
        }
        catch (Exception ex) when (ex is UnauthorizedAccessException or IOException or System.Security.SecurityException)
        {
            AppLog.Warn("Device model unavailable for feedback.");
        }
        Preview.Text = string.IsNullOrWhiteSpace(_model) ? _system : $"{_model} · {_system}";
    }

    private async Task ContinueAsync(CancellationToken cancel)
    {
        if (string.IsNullOrWhiteSpace(Summary.Text) || string.IsNullOrWhiteSpace(Description.Text))
        {
            (string.IsNullOrWhiteSpace(Summary.Text) ? Summary : Description).Focus(FocusState.Programmatic);
            Status.Text = Loc.T("Enter a summary and description first.");
            return;
        }

        _dialog.IsPrimaryButtonEnabled = false;
        Form.Visibility = Visibility.Collapsed;
        Busy.IsActive = true;
        Busy.Visibility = Visibility.Visible;
        try
        {
            if (_token == null)
            {
                Status.Text = Loc.T("Loading QR code…");
                _token = await SignInAsync(cancel);
                Status.Text = Loc.T("Signed in. Review your report before sending.");
                _dialog.PrimaryButtonText = Loc.T("Send report");
                return;
            }

            bool include = Consent.IsOn;
            var severity = Impact.Children.OfType<RadioButton>().Single(button => button.IsChecked == true);
            var report = new BugReport((string)((ComboBoxItem)Area.SelectedItem).Tag,
                (string)severity.Tag, Summary.Text.Trim(), Description.Text.Trim(),
                include ? _model : null, include ? _system : null);
            Status.Text = Loc.T("Sending report…");
            long id = await _client.SubmitAsync(_token, report, cancel);
            Status.Text = Loc.F("Report #{0} submitted. Thank you!", id.ToString(System.Globalization.CultureInfo.InvariantCulture));
            _dialog.PrimaryButtonText = "";
            _dialog.CloseButtonText = Loc.T("Done");
        }
        catch (Exception ex)
        {
            if (cancel.IsCancellationRequested) return;
            var code = (ex as HttpRequestException)?.StatusCode;
            AppLog.Warn($"Feedback failed ({ex.GetType().Name}, {code}).");
            if (code == HttpStatusCode.Unauthorized)
            {
                _token = null;
                _dialog.PrimaryButtonText = Loc.T("Sign in with WeChat");
            }
            Status.Text = code switch
            {
                HttpStatusCode.Unauthorized => Loc.T("Sign-in expired. Please sign in again."),
                HttpStatusCode.Forbidden or HttpStatusCode.NotFound => Loc.T("Feedback is unavailable for this app."),
                HttpStatusCode.TooManyRequests => Loc.T("Too many requests. Try again later."),
                HttpStatusCode.UnprocessableEntity => Loc.T("Check the report fields and try again."),
                _ when ex is TimeoutException => Loc.T("QR code expired. Sign in again to refresh it."),
                _ => Loc.T("Could not complete the request. Check your connection and retry."),
            };
        }
        finally
        {
            Busy.IsActive = false;
            Busy.Visibility = Visibility.Collapsed;
            QrPaper.Visibility = Visibility.Collapsed;
            Qr.Source = null;
            if (_dialog.PrimaryButtonText.Length > 0)
            {
                Form.Visibility = Visibility.Visible;
                _dialog.IsPrimaryButtonEnabled = true;
            }
        }
    }

    private async Task<string> SignInAsync(CancellationToken cancel)
    {
        var (scene, image, lifetime) = await _client.StartAsync(cancel);
        var expires = DateTimeOffset.UtcNow.AddSeconds(lifetime);
        byte[] bytes = await Http.GetByteArrayAsync(image, cancel);
        using var stream = new MemoryStream(bytes);
        using var input = stream.AsRandomAccessStream();
        var bitmap = new BitmapImage();
        await bitmap.SetSourceAsync(input);
        Busy.IsActive = false;
        Busy.Visibility = Visibility.Collapsed;
        Qr.Source = bitmap;
        QrPaper.Visibility = Visibility.Visible;
        Status.Text = Loc.T("Scan with WeChat to sign in. Your report will not be sent yet.");
        while (DateTimeOffset.UtcNow < expires)
        {
            await Task.Delay(2000, cancel);
            string? token = await _client.PollAsync(scene, cancel);
            if (token != null) return token;
        }
        throw new TimeoutException();
    }
}
