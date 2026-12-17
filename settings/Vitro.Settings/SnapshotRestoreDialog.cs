using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

// The question before a snapshot is restored (docs/SNAPSHOTS.md): what it refers to that is gone from this
// PC, by where it was (the dock, Launchpad, the start menu, the fences), and whether to leave those out or
// restore them as they were; then, of Launchpad's and the start menu's folders whose apps are all gone,
// whether those go too or stay whole. Read DropMissing and DropEmptyFolders after the dialog closes.
internal sealed class SnapshotRestoreDialog
{
    private readonly RadioButton _leaveOut = new() { GroupName = "missing", IsChecked = true };
    private readonly RadioButton _keep = new() { GroupName = "missing" };
    private readonly CheckBox _dropFolders = new();

    private SnapshotRestoreDialog(ContentDialog dialog)
    {
        Dialog = dialog;
    }

    internal ContentDialog Dialog { get; }
    internal bool DropMissing => _leaveOut.IsChecked == true;
    internal bool DropEmptyFolders => DropMissing && _dropFolders.IsChecked == true;

    internal static SnapshotRestoreDialog Build(string title, SnapshotCheck check, bool unsavedChanges)
    {
        var body = new StackPanel { Spacing = 10, MaxWidth = 460 };
        var dialog = new ContentDialog
        {
            Title = Loc.F("Restore “{0}”?", title),
            Content = new ScrollViewer { Content = body, MaxHeight = 420 },
            PrimaryButtonText = Loc.T("Restore"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Primary,
        };
        var d = new SnapshotRestoreDialog(dialog);
        body.Children.Add(Text(Loc.T("What you have now is kept as an automatic snapshot first, so this can be undone.")));
        if (unsavedChanges)
            body.Children.Add(Text(Loc.T("Changes not saved in this window are discarded.")));
        if (!check.CatalogReady)
            body.Children.Add(Text(Loc.T("The app list is still loading, so apps could not be checked; they are restored as they were.")));
        if (check.Missing.Count > 0)
        {
            body.Children.Add(Text(
                Loc.F("{0, plural, one {# item in this snapshot is no longer on this PC:} other {# items in this snapshot are no longer on this PC:}}",
                check.Missing.Count)));
            foreach (var group in check.Missing.GroupBy(m => m.Source))
            {
                string names = string.Join(Loc.T(", "), group.Select(m => m.Name).Distinct());
                var line = Text(SourceName(group.Key) + Loc.T(": ") + names);
                ToolTipService.SetToolTip(line, string.Join("\n", group.Select(m => m.Key)));
                line.IsTextSelectionEnabled = true;
                body.Children.Add(line);
            }
            d._leaveOut.Content = Loc.T("Leave them out");
            d._keep.Content = Loc.T("Restore them anyway (they show again if reinstalled)");
            body.Children.Add(new StackPanel { Children = { d._leaveOut, d._keep } });
        }
        if (check.EmptyFolders.Count > 0)
        {
            string folders = string.Join(Loc.T(", "), check.EmptyFolders.Select(f => SourceName(f.Source) + " " + Loc.F("“{0}”", f.Name)));
            body.Children.Add(Text(Loc.F("{0, plural, one {All the apps of # folder are gone: {1}} other {All the apps of # folders are gone: {1}}}",
                check.EmptyFolders.Count, folders)));
            d._dropFolders.Content = Loc.T("Remove these folders too (otherwise they are kept whole)");
            body.Children.Add(d._dropFolders);
            d._keep.Checked += (_, _) => d._dropFolders.IsEnabled = false;
            d._leaveOut.Checked += (_, _) => d._dropFolders.IsEnabled = true;
        }
        if (check.Unknown > 0 && check.CatalogReady)
        {
            body.Children.Add(Text(
                Loc.F("{0, plural, one {# item on a network or removable drive could not be checked; it is restored.} other {# items on network or removable drives could not be checked; they are restored.}}",
                check.Unknown)));
        }

        return d;
    }

    private static string SourceName(string source) => source switch
    {
        "dock" => Loc.T("Pinned apps"),
        "launchpad" => Loc.T("Launchpad"),
        "start" => Loc.T("Start menu"),
        "fence" => Loc.T("Desktop Fences"),
        _ => source,
    };

    private static TextBlock Text(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };
}
