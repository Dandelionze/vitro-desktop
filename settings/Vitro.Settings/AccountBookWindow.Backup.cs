using System.Text.Json.Nodes;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

// Import and export (dev_docs/06 §7). The core reads, writes, encrypts and merges the files; this only asks
// for a file, the parts and a password.
internal sealed partial class AccountBookWindow
{
    private const int ScopeVault = 1, ScopeClaude = 2, ScopeCodex = 4, ScopeOptions = 8, ScopeAntigravity = 16;

    private static (StackPanel Panel, Func<int> Scope) ScopeChoice()
    {
        var vault = new CheckBox { Content = Loc.T("Password vault"), IsChecked = true };
        var claude = new CheckBox { Content = Loc.T("Claude accounts and their sign-ins"), IsChecked = true };
        var codex = new CheckBox { Content = Loc.T("Codex accounts and their sign-ins"), IsChecked = true };
        var antigravity = new CheckBox { Content = Loc.T("Antigravity accounts and their sign-ins"), IsChecked = true };
        var options = new CheckBox { Content = Loc.T("Switching options"), IsChecked = true };
        var panel = new StackPanel { Spacing = 2, Children = { vault, claude, codex, antigravity, options } };
        return (panel, () => (vault.IsChecked == true ? ScopeVault : 0) | (claude.IsChecked == true ? ScopeClaude : 0)
            | (codex.IsChecked == true ? ScopeCodex : 0) | (antigravity.IsChecked == true ? ScopeAntigravity : 0)
            | (options.IsChecked == true ? ScopeOptions : 0));
    }

    private async Task ExportBook()
    {
        var (scope, picked) = ScopeChoice();
        var password = new PasswordBox { Header = Loc.T("Password for the file (at least 8 characters)") };
        var again = new PasswordBox { Header = Loc.T("Password again") };
        var form = new StackPanel
        {
            Spacing = 12,
            Children =
            {
                Label(Loc.T("The file is encrypted with this password. Without it nobody, Vitro included, can read the file."), 14),
                scope, password, again,
            },
        };
        var dialog = Dialog(Loc.T("Export"), form, Loc.T("Choose file…"));
        void Check() => dialog.IsPrimaryButtonEnabled = picked() != 0 && password.Password.Length >= 8 && password.Password == again.Password;
        password.PasswordChanged += (_, _) => Check();
        again.PasswordChanged += (_, _) => Check();
        foreach (var box in scope.Children.OfType<CheckBox>()) box.Click += (_, _) => Check();
        Check();
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        string? path = NativeSaveDialog.PickSavePath(Handle, $"vitro-accounts-{DateTime.Now:yyyyMMdd-HHmm}.json", Loc.T("Vitro account backup"), ".json",
            _ => Message(Loc.T("Could not open the file picker.")));
        if (path == null) return;
        await Command(new JsonObject { ["op"] = "export", ["path"] = path, ["password"] = password.Password, ["scope"] = picked() },
            Loc.F("Exported to {0}.", Path.GetFileName(path)));
    }

    private async Task ImportBook()
    {
        string[] files = NativeFileDialog.PickFiles(Handle, Loc.T("Backups and exports"), _ => Message(Loc.T("Could not open the file picker.")));
        if (files.Length == 0) return;
        var (scope, picked) = ScopeChoice();
        var form = new StackPanel
        {
            Spacing = 12,
            Children =
            {
                Label(Loc.F("Import {0}", Path.GetFileName(files[0])), 14, true),
                Label(Loc.T("Reads Vitro backups, LocalAuthenticator backups, Bitwarden JSON (unencrypted), CSV from browsers, Bitwarden or KeePass, and otpauth:// links. Items already here are kept unless the file has a newer edit; an account's sign-in is replaced only by a newer one."), 13),
                scope,
            },
        };
        var dialog = Dialog(Loc.T("Import"), form, Loc.T("Import"));
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        string password = "";
        for (int attempt = 0; attempt < 5; attempt++)
        {
            var request = new JsonObject { ["op"] = "import", ["path"] = files[0], ["password"] = password, ["scope"] = picked() };
            var (ok, reply, error) = await _client.CommandAsync(request);
            string op = reply?["op"]?.GetValue<string>() ?? "";
            if (ok)
            {
                int N(string key) => (int)(reply?[key]?.GetValue<double>() ?? 0);
                Message(Loc.F("Imported: {0, number} new and {1, number} updated items, {2, number} Claude, {3, number} Codex and {4, number} Antigravity accounts.",
                    N("vaultAdded"), N("vaultUpdated"), N("claude"), N("codex"), N("antigravity")), true);
                break;
            }
            if (op is not ("password-required" or "wrong-password"))
            {
                Message(FromCore(error));
                break;
            }
            var box = new PasswordBox { Header = op == "wrong-password" ? Loc.T("Wrong password. Try again.") : Loc.T("This backup is encrypted. Enter its password.") };
            var ask = Dialog(Loc.T("Backup password"), box, Loc.T("Import"));
            if (await ask.ShowAsync() != ContentDialogResult.Primary) break;
            password = box.Password;
        }
        await Reload();
        if (_vaultPage.Visibility == Microsoft.UI.Xaml.Visibility.Visible) await ReloadVault();
    }
}
