using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

// What the snapshots' section needs of the settings window.
internal sealed record SnapshotsHost(
    CoreClient Client,
    Func<IntPtr> Owner,                                   // the window's handle (file dialogs)
    Func<ContentDialog, Task<ContentDialogResult>> Ask,   // shows a dialog in the window's style
    Func<bool> HasUnsavedChanges,
    Func<Task> Restored);                                 // the core's settings changed under the window: read them again

/// <summary>Snapshots (docs/SNAPSHOTS.md): take one, restore, export, import, delete.</summary>
public sealed partial class SnapshotsSection : UserControl
{
    private SnapshotsHost? _host;
    private string _root = "";
    private bool _busy;

    public SnapshotsSection()
    {
        InitializeComponent();
    }

    internal void Bind(SnapshotsHost host)
    {
        _host = host;
        if (IsLoaded) _ = RefreshAsync();
    }

    private async Task RefreshAsync()
    {
        if (_host == null) return;
        var listed = await _host.Client.ListSnapshotsAsync();
        bool connected = listed != null;
        TakeButton.IsEnabled = ImportButton.IsEnabled = connected && !_busy;
        ListPanel.Children.Clear();
        if (listed is not { } l)
        {
            EmptyText.Text = Loc.T("Snapshots are available while Vitro is running.");
            EmptyText.Visibility = Visibility.Visible;
            return;
        }
        _root = l.Root;
        EmptyText.Text = Loc.T("No snapshots yet.");
        EmptyText.Visibility = l.Items.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        foreach (var s in l.Items) ListPanel.Children.Add(Row(s));
    }

    private Grid Row(SnapshotEntry s)
    {
        var row = new Grid { ColumnSpacing = 8, Padding = new Thickness(0, 6, 0, 6) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        for (int i = 0; i < 3; i++) row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var text = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center };
        text.Children.Add(new TextBlock
        {
            Text = Title(s),
            Style = (Style)Application.Current.Resources["RowTitleStyle"],
            TextTrimming = TextTrimming.CharacterEllipsis,
        });
        text.Children.Add(new TextBlock { Text = Details(s), Style = (Style)Application.Current.Resources["RowNoteStyle"] });
        row.Children.Add(text);
        AddButton(row, 1, Loc.T("Restore…"), () => RestoreAsync(s));
        AddButton(row, 2, Loc.T("Export…"), () => ExportAsync(s));
        AddButton(row, 3, Loc.T("Delete"), () => DeleteAsync(s));
        return row;
    }

    private void AddButton(Grid row, int column, string label, Func<Task> run)
    {
        var button = new Button { Content = label, VerticalAlignment = VerticalAlignment.Center, IsEnabled = !_busy };
        Grid.SetColumn(button, column);
        button.Click += async (_, _) => await RunAsync(run);
        row.Children.Add(button);
    }

    private static string Title(SnapshotEntry s) =>
        s.Name.Length > 0 ? s.Name : s.Automatic ? Loc.T("Before a restore") : Loc.T("Snapshot");

    private static string Details(SnapshotEntry s)
    {
        string when = s.Created is { } c ? c.ToString("g", System.Globalization.CultureInfo.CurrentUICulture) : s.Id;
        return s.Automatic ? Loc.F("{0} · automatic", when) : when;
    }

    // One action at a time; what went wrong stays on the page, selectable, until the next action.
    private async Task RunAsync(Func<Task> action)
    {
        if (_busy || _host == null) return;
        _busy = true;
        ShowStatus("");
        try { await action(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppLog.Warn("settings: a snapshot action failed", ex);
            ShowStatus(ex.Message);
        }
        finally
        {
            _busy = false;
            await RefreshAsync();
        }
    }

    private void ShowStatus(string text)
    {
        StatusText.Text = text;
        StatusText.Visibility = text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void OnLoaded(object sender, RoutedEventArgs e) => _ = RefreshAsync();

    private async void OnTakeClicked(object sender, RoutedEventArgs e) => await RunAsync(TakeAsync);

    private async void OnImportClicked(object sender, RoutedEventArgs e) => await RunAsync(ImportAsync);

    private async Task TakeAsync()
    {
        var name = new TextBox { PlaceholderText = Loc.T("Name (optional)"), MaxLength = 120 };
        var dialog = new ContentDialog
        {
            Title = Loc.T("Take a snapshot"),
            Content = name,
            PrimaryButtonText = Loc.T("Take Snapshot"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Primary,
        };
        if (await _host!.Ask(dialog) != ContentDialogResult.Primary) return;
        var (_, error) = await _host.Client.CreateSnapshotAsync(name.Text.Trim());
        if (error != null) ShowStatus(Loc.F("Could not take a snapshot: {0}", error));
    }

    private async Task ImportAsync()
    {
        string? archive = NativeFileDialog.PickBackup(_host!.Owner(), Loc.T("Vitro snapshot"), ex => ShowStatus(ex.Message));
        if (archive == null || _root.Length == 0) return;
        string folder = Path.Combine(_root, "import-" + Guid.NewGuid().ToString("N"));
        string? failure = await Task.Run(() => SnapshotArchive.TryUnpack(archive, folder, out string why) ? null : why);
        if (failure == null) (_, failure) = await _host.Client.AdoptSnapshotAsync(folder);
        if (failure != null) ShowStatus(Loc.F("{0} is not a Vitro snapshot: {1}", Path.GetFileName(archive), failure));
    }

    private async Task ExportAsync(SnapshotEntry s)
    {
        string name = s.Name.Length > 0 ? string.Concat(s.Name.Split(Path.GetInvalidFileNameChars())) + " " : "";
        string suggested = "Vitro " + name + s.Id + SnapshotArchive.Extension;
        string? path = NativeSaveDialog.PickSavePath(
            _host!.Owner(), suggested, Loc.T("Vitro snapshot"), SnapshotArchive.Extension, ex => ShowStatus(ex.Message));
        if (path == null) return;
        await Task.Run(() => SnapshotArchive.Export(Path.Combine(_root, s.Id), path));
        ShowStatus(Loc.F("Exported to {0}", path));
    }

    private async Task DeleteAsync(SnapshotEntry s)
    {
        var dialog = new ContentDialog
        {
            Title = Loc.F("Delete “{0}”?", Title(s)),
            Content = Loc.T("The snapshot cannot be brought back. Your current arrangement does not change."),
            PrimaryButtonText = Loc.T("Delete"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        if (await _host!.Ask(dialog) != ContentDialogResult.Primary) return;
        if (await _host.Client.DeleteSnapshotAsync(s.Id) is { } error) ShowStatus(Loc.F("Could not delete the snapshot: {0}", error));
    }

    private async Task RestoreAsync(SnapshotEntry s)
    {
        var (check, error) = await _host!.Client.CheckSnapshotAsync(s.Id);
        if (check == null)
        {
            ShowStatus(Loc.F("Could not check the snapshot: {0}", error));
            return;
        }
        var choice = SnapshotRestoreDialog.Build(Title(s), check, _host.HasUnsavedChanges());
        if (await _host.Ask(choice.Dialog) != ContentDialogResult.Primary) return;
        var (_, applyError) = await _host.Client.ApplySnapshotAsync(s.Id, choice.DropMissing, choice.DropEmptyFolders);
        if (applyError != null)
        {
            ShowStatus(Loc.F("Could not restore the snapshot: {0}", applyError));
            return;
        }
        await _host.Restored();
        ShowStatus(Loc.F("“{0}” restored. What you had before is kept as an automatic snapshot.", Title(s)));
    }
}
