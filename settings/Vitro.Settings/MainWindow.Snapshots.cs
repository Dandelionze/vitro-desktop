namespace Vitro.Settings;

// The System page's snapshots (SnapshotsSection): restoring one changes the core's settings, so the
// window reads them again, its unsaved changes dropped (the restore dialog says so).
public sealed partial class MainWindow
{
    private void BindSnapshots() =>
        MainSystem.Snapshots.Bind(new SnapshotsHost(
            _client,
            () => WinRT.Interop.WindowNative.GetWindowHandle(this),
            AskAsync,
            () => _session.HasUnsavedChanges,
            ReloadAfterRestoreAsync));

    private async Task ReloadAfterRestoreAsync()
    {
        var state = await _client.GetAsync();
        if (_session.Closed || !state.FromCore) return;
        _session.ApplyInitialState(state.Saved, state.Current, state.InstanceId, state.Revision);
        LoadIntoControls();
        UpdateButtons();
    }
}
