using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

// Adding and editing a vault item. The core checks it, stamps it and saves it; it also makes passwords.
internal sealed partial class AccountBookWindow
{
    private sealed record FieldRow(TextBox Name, PasswordBox Value, CheckBox Hidden, Grid Row);

    private static string Get(JsonNode? o, string key) => o?[key] is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";

    private static IEnumerable<string> List(JsonNode? o, string key) =>
        o?[key] is JsonArray a ? a.Select(x => x is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "") : [];

    private async Task EditVaultItem(string? id)
    {
        JsonObject? entry = null;
        if (id != null)
        {
            var (ok, reply, failure) = await _client.CommandAsync(new JsonObject { ["op"] = "vault-get", ["id"] = id });
            if (!ok)
            {
                Message(FromCore(failure));
                return;
            }
            entry = reply?["entry"] as JsonObject;
        }
        var title = new TextBox { Header = Loc.T("Title"), Text = Get(entry, "title"), PlaceholderText = Loc.T("Account or site name"), MaxLength = 200 };
        var user = new TextBox { Header = Loc.T("User name"), Text = Get(entry, "username") };
        var password = new PasswordBox
        {
            Header = Loc.T("Password"),
            Password = Get(entry, "password"),
            PasswordRevealMode = PasswordRevealMode.Peek,
        };
        var generate = GenerateButton(made => password.Password = made);
        generate.VerticalAlignment = VerticalAlignment.Bottom;
        var totp = new PasswordBox
        {
            Header = Loc.T("One-time code key"),
            PlaceholderText = Loc.T("Base32 secret or otpauth:// link"),
            Password = Get(entry, "totp"),
            PasswordRevealMode = PasswordRevealMode.Peek,
        };
        var urls = new TextBox { Header = Loc.T("Websites (one per line)"), Text = string.Join("\r", List(entry, "urls")), AcceptsReturn = true, Height = 64 };
        var tags = new TextBox { Header = Loc.T("Tags (separated by commas)"), Text = string.Join(", ", List(entry, "tags")) };
        var selected = VaultLink.Read(entry).ToHashSet();
        var link = VaultLinkPicker(selected, user.Text, 166, user);
        var favorite = new CheckBox { Content = Loc.T("Favorite"), IsChecked = entry?["favorite"] is JsonValue fav && fav.TryGetValue(out bool f) && f };
        var notes = new TextBox { Header = Loc.T("Notes"), Text = Get(entry, "notes"), AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, Height = 90 };

        var fieldRows = new List<FieldRow>();
        var fieldPanel = new StackPanel { Spacing = 6 };
        void AddField(string name, string value, bool hidden)
        {
            var n = new TextBox { PlaceholderText = Loc.T("Name"), Text = name, Width = 108 };
            var v = new PasswordBox { PlaceholderText = Loc.T("Value"), Password = value };
            var h = new CheckBox { Content = Loc.T("Hide"), IsChecked = hidden, MinWidth = 0 };
            void Mask() => v.PasswordRevealMode = h.IsChecked == true ? PasswordRevealMode.Peek : PasswordRevealMode.Visible;
            Mask();
            h.Checked += (_, _) => Mask();
            h.Unchecked += (_, _) => Mask();
            var grid = new Grid { ColumnSpacing = 6 };
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var row = new FieldRow(n, v, h, grid);
            var remove = IconButton("", Loc.T("Remove field"), () =>
            {
                fieldRows.Remove(row);
                fieldPanel.Children.Remove(grid);
                return Task.CompletedTask;
            });
            Grid.SetColumn(v, 1);
            Grid.SetColumn(h, 2);
            Grid.SetColumn(remove, 3);
            grid.Children.Add(n);
            grid.Children.Add(v);
            grid.Children.Add(h);
            grid.Children.Add(remove);
            fieldRows.Add(row);
            fieldPanel.Children.Add(grid);
        }
        if (entry?["fields"] is JsonArray fields)
        {
            foreach (var x in fields)
                AddField(Get(x, "name"), Get(x, "value"), x?["hidden"] is JsonValue hv && hv.TryGetValue(out bool hb) && hb);
        }
        var addField = TextButton(Loc.T("Add field"), () =>
        {
            AddField("", "", false);
            return Task.CompletedTask;
        });
        var fieldsLabel = Label(Loc.T("Extra fields: recovery codes, security questions, API keys…"), 13);
        var error = Label("", 13);
        error.Foreground = (Microsoft.UI.Xaml.Media.Brush)Application.Current.Resources["SystemFillColorCriticalBrush"];

        static Expander Section(string heading, params UIElement[] fields)
        {
            var panel = new StackPanel { Spacing = 10 };
            foreach (var control in fields) panel.Children.Add(control);
            return new Expander
            {
                Header = heading,
                Content = panel,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
            };
        }
        favorite.VerticalAlignment = VerticalAlignment.Bottom;
        var form = new StackPanel
        {
            Spacing = 12,
            Width = Math.Clamp(_root.ActualWidth - 112, 280, 456),
            Children =
            {
                Pair(title, favorite), user, Pair(password, generate), link,
                Section(Loc.T("Two-step verification"), totp),
                Section(Loc.T("Websites"), urls),
                Section(Loc.T("Tags and notes"), tags, notes),
                Section(Loc.T("Additional fields"), fieldsLabel, fieldPanel, addField), error,
            },
        };
        var scroll = new ScrollViewer { Content = form, MaxHeight = Math.Clamp(_root.ActualHeight - 220, 160, 560) };
        var dialog = Dialog(id == null ? Loc.T("New item") : Loc.T("Edit item"), scroll, Loc.T("Save"));
        dialog.IsPrimaryButtonEnabled = title.Text.Trim().Length > 0;
        title.TextChanged += (_, _) => dialog.IsPrimaryButtonEnabled = title.Text.Trim().Length > 0;
        dialog.PrimaryButtonClick += async (_, args) =>
        {
            var deferral = args.GetDeferral();
            var fieldsJson = new JsonArray();
            foreach (var r in fieldRows.Where(r => r.Name.Text.Trim().Length > 0 || r.Value.Password.Length > 0))
                fieldsJson.Add(new JsonObject { ["name"] = r.Name.Text.Trim(), ["value"] = r.Value.Password, ["hidden"] = r.Hidden.IsChecked == true });
            var put = new JsonObject
            {
                ["id"] = id ?? "",
                ["title"] = title.Text,
                ["username"] = user.Text,
                ["password"] = password.Password,
                ["totp"] = totp.Password,
                ["notes"] = notes.Text,
                ["urls"] = new JsonArray([.. urls.Text.Split('\r', '\n').Select(u => u.Trim()).Where(u => u.Length > 0).Select(u => (JsonNode)u)]),
                ["tags"] = new JsonArray([.. tags.Text.Split(',', '，').Select(t => t.Trim()).Where(t => t.Length > 0).Select(t => (JsonNode)t)]),
                ["fields"] = fieldsJson,
                ["favorite"] = favorite.IsChecked == true,
                ["links"] = VaultLink.ToJson(selected),
            };
            var (ok, reply, message) = await _client.CommandAsync(new JsonObject { ["op"] = "vault-put", ["entry"] = put });
            if (ok)
            {
                _vaultSelected = reply?["id"]?.GetValue<string>() ?? _vaultSelected;
            }
            else
            {
                error.Text = FromCore(message);
                args.Cancel = true;
            }
            deferral.Complete();
        };
        if (await dialog.ShowAsync() == ContentDialogResult.Primary)
        {
            ResetVaultSearch("");
            _vaultShowDetail = true;
            _vaultDetailKey = null;
            await Reload();
            await ReloadVault();
        }
    }

    // The core makes the password (CNG's random numbers); this only sets the recipe. A flyout: the edit dialog
    // is already a ContentDialog, and only one shows at a time.
    private Button GenerateButton(Action<string> use)
    {
        var length = new NumberBox
        {
            Header = Loc.T("Length"),
            Value = 20,
            Minimum = 8,
            Maximum = 128,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact,
            Width = 160,
        };
        var lower = new CheckBox { Content = "a–z", IsChecked = true };
        var upper = new CheckBox { Content = "A–Z", IsChecked = true };
        var digits = new CheckBox { Content = "0–9", IsChecked = true };
        var symbols = new CheckBox { Content = "!@#$…", IsChecked = true };
        var ambiguous = new CheckBox { Content = Loc.T("Leave out look-alikes (0 O 1 l I |)"), IsChecked = true };
        var error = Label("", 12);
        var flyout = new Flyout();
        var make = TextButton(Loc.T("Use a new password"), async () =>
        {
            var (ok, reply, message) = await _client.CommandAsync(new JsonObject
            {
                ["op"] = "password-generate",
                ["length"] = double.IsNaN(length.Value) ? 20 : length.Value,
                ["lower"] = lower.IsChecked == true,
                ["upper"] = upper.IsChecked == true,
                ["digits"] = digits.IsChecked == true,
                ["symbols"] = symbols.IsChecked == true,
                ["avoidAmbiguous"] = ambiguous.IsChecked == true,
            });
            if (!ok)
            {
                error.Text = FromCore(message);
                return;
            }
            use(reply?["password"]?.GetValue<string>() ?? "");
            flyout.Hide();
        }, true);
        flyout.Content = new StackPanel { Spacing = 8, Width = 320, Children = { length, Row(lower, upper, digits, symbols), ambiguous, make, error } };
        var button = new Button { Content = Loc.T("Generate…"), Flyout = flyout, VerticalAlignment = VerticalAlignment.Bottom };
        return button;
    }
}
