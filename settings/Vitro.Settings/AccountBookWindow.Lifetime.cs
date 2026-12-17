using System.Text.Json.Nodes;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Vitro.Settings;

internal sealed partial class AccountBookWindow
{
    private static string AccessNote(BookAccount a) => a.Access switch
    {
        "banned" => Loc.F("Platform banned on {0}", DateText(a.BannedAt)),
        "blocked" => Loc.T("Mailbox banned. Sign-in expired and email verification is unavailable."),
        "risk" when a.LoginExpiresAt > 0 => Loc.F("Mailbox banned. Sign-in expires {0} and cannot be renewed by email.", DateText(a.LoginExpiresAt)),
        "risk" => Loc.T("Mailbox banned. Sign-in expiry unknown. Email verification is unavailable."),
        "expired" => Loc.T("Sign-in expired"),
        _ when a.MailBannedAt > 0 => Loc.T("Mailbox banned. Independent verification available."),
        _ => a.Current ? Loc.T("In use") : Loc.T("Available"),
    };

    private static string BanDate => Loc.T("Ban date");
    private static string LoginDate => Loc.T("Sign-in expiry");
    private static string Mail => Loc.T("Mailbox");

    private static Grid Field(string title, string value) => Pair(Note(title), Label(value, 13, true));

    private int RenderArchive(AccountsState state, string query)
    {
        bool Include(BookAccount a) => _filter.SelectedIndex switch
        {
            1 => a.MailBannedAt > 0,
            2 => a.Service == "claude" && a.BannedAt > 0,
            3 => a.Service == "codex" && a.BannedAt > 0,
            4 => a.Access == "risk",
            5 => a.Access == "blocked",
            6 => a.Service == "antigravity" && a.BannedAt > 0,
            _ => a.BannedAt > 0 || a.MailBannedAt > 0,
        };
        var groups = state.Groups().Where(g => g.Any(Include) && g.Any(a => a.Matches(query)))
            .OrderByDescending(g => g.Max(a => Math.Max(a.MailBannedAt, a.BannedAt))).ToList();
        _listTitle.Text = $"{Loc.T("Ban records")}   {groups.Count}";
        foreach (var group in groups.Take(_limit))
        {
            var first = group.First();
            var body = new StackPanel { Spacing = 12 };
            var title = Short(first.Mailbox.Length == 0 ? first.Label : BookAccount.Prefix(first.Mailbox), 16, true);
            var vault = group.SelectMany(a => a.Vault).FirstOrDefault();
            var open = TextButton(Loc.T("Password vault"), () => OpenRelated(first, vault));
            body.Children.Add(Pair(title, open));
            var items = new ResponsiveGrid { MinCellWidth = 226, MaxColumns = 3, Gap = 10, StretchLastRow = true };
            if (first.Mailbox.Length > 0)
                items.Children.Add(Record(first, true, group.Where(a => a.AddedAt > 0).Select(a => a.AddedAt).DefaultIfEmpty().Min()));
            foreach (var a in group) items.Children.Add(Record(a, false, a.AddedAt));
            body.Children.Add(items);
            _list.Children.Add(PanelCard(body));
        }
        return groups.Count;
    }

    private Border Record(BookAccount a, bool mail, long added)
    {
        long ban = mail ? a.MailBannedAt : a.BannedAt;
        var title = mail ? Row(Glyph("\uE715"), Label(Mail, 14, true)) : Row(Mark(a.Service, 19), Label(a.Provider, 14, true));
        var status = Label(ban > 0 ? Loc.T("Banned") : Loc.T("Not banned"), 12, true);
        status.Foreground = Tokens.Brush(ban > 0 ? "BookCriticalBrush" : "BookSuccessBrush");
        var body = new StackPanel { Spacing = 8 };
        body.Children.Add(Pair(title, status));
        if (!mail) body.Children.Add(Pair(Short(a.Label), Actions(a)));
        var dates = a with { AddedAt = added, BannedAt = ban };
        body.Children.Add(Label(Loc.F("Alive · {0}", Lifetime(dates)), 15, true));
        body.Children.Add(Field(mail ? Loc.T("First linked") : Loc.T("Imported on"), DateText(added)));
        body.Children.Add(Field(BanDate, ban == 0 ? "—" : DateText(ban)));
        if (!mail && ban == 0)
        {
            body.Children.Add(Field(LoginDate, DateText(a.LoginExpiresAt)));
            var access = Note(AccessNote(a));
            if (a.Access is "risk" or "blocked") access.Foreground = Tokens.Brush("BookCautionBrush");
            body.Children.Add(access);
        }
        var edit = TextButton(ban > 0 ? Loc.T("Change date") : Loc.T("Record a ban"), () => Ban(a, mail));
        var other = ban > 0 ? IconButton("\uE7A7", Loc.T("Undo ban mark"), () => UndoBan(a, mail))
            : IconButton("\uE946", Loc.T("Email and sign-in"), () => EditAccess(a));
        body.Children.Add(Pair(edit, other));
        var card = PanelCard(body, 12);
        ContinuousCorners.SetPaint(card, Tokens.Brush(ban > 0 ? "BookCriticalBackgroundBrush" :
            !mail && a.Access is "risk" or "blocked" ? "BookCautionBackgroundBrush" : "PageBrush"));
        return card;
    }

    private Task OpenRelated(BookAccount a, LinkedItem? vault) =>
        vault != null ? OpenVaultItem(vault.Id) : OpenVaultItem(null, a.Mailbox.Length == 0 ? a.Label : a.Mailbox);

    private async Task Details(BookAccount a)
    {
        var body = new StackPanel { Spacing = 9 };
        body.Children.Add(Label(a.Provider + " · " + a.Label, 17, true));
        if (a.Email.Length > 0) body.Children.Add(Label(a.Email, 14));
        if (a.MailOverride.Length > 0) body.Children.Add(Label(Mail + " · " + a.Mailbox, 14));
        body.Children.Add(Note(AccessNote(a)));
        body.Children.Add(Field(Loc.T("Imported on"), DateText(a.AddedAt)));
        body.Children.Add(Field(Loc.T("Lifetime"), Lifetime(a)));
        body.Children.Add(Field(BanDate, a.BannedAt > 0 ? DateText(a.BannedAt) : "—"));
        body.Children.Add(Field(LoginDate, DateText(a.LoginExpiresAt)));
        if (a.Renews(DateTime.Now) is { } renews)
            body.Children.Add(Note(Loc.F("Renews {0}", renews.ToString("yyyy-MM-dd", Loc.DateCulture))));
        if (a.Status.CheckedAt > 0) body.Children.Add(Note(Loc.F("Checked {0}", BookAccount.Local(a.Status.CheckedAt).ToString("HH:mm", Loc.DateCulture))));
        if (a.Notes.Length > 0) body.Children.Add(Note(a.Notes));
        var dialog = Dialog(Loc.T("Account details"), new ScrollViewer { Content = body, MaxHeight = 500 }, Loc.T("Email and sign-in"));
        if (a.Vault.Count > 0) body.Children.Add(VaultShortcuts(a, dialog));
        if (await dialog.ShowAsync() == ContentDialogResult.Primary) await EditAccess(a);
    }

    private static JsonObject LifeRequest(BookAccount a, string action) => new()
    {
        ["op"] = "account-life",
        ["service"] = a.Service,
        ["id"] = a.Id,
        ["action"] = action,
        ["mailbox"] = a.Mailbox,
    };

    private async Task EditAccess(BookAccount a)
    {
        var email = new TextBox
        {
            Header = Loc.T("Linked mailbox (blank follows the profile)"),
            Text = a.MailOverride,
            PlaceholderText = a.Email,
            MaxLength = 320,
        };
        var method = Choice(Loc.T("Verification after expiry"), [
            ("mail", Loc.T("Requires email")), ("independent", Loc.T("Can verify independently")),
        ], a.Independent ? "independent" : "mail");
        var until = new CalendarDatePicker { Header = Loc.T("Sign-in expiry (blank uses reported date)") };
        if (a.LoginUntil > 0) until.Date = DateTimeOffset.FromUnixTimeMilliseconds(a.LoginUntil);
        var form = new StackPanel
        {
            Spacing = 12,
            Children = { Label(a.Provider + " · " + a.Label, 15, true), email, method, until,
                Note(Loc.T("Accounts sharing a mailbox share its ban record. Each platform has its own status. This does not change your sign-in.")) },
        };
        var dialog = Dialog(Loc.T("Email and sign-in"), form, Loc.T("Save"));
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        var request = LifeRequest(a, "access");
        request["mailbox"] = email.Text.Trim();
        request["verification"] = Picked(method);
        request["loginUntil"] = until.Date is { } day ? new DateTimeOffset(day.Date.AddDays(1)).ToUnixTimeMilliseconds() - 1 : 0;
        await Command(request);
    }

    private async Task Ban(BookAccount a, bool? mailbox = null)
    {
        var choice = new ComboBox { Header = Loc.T("Ban applies to"), HorizontalAlignment = HorizontalAlignment.Stretch };
        choice.Items.Add(a.Provider + " · " + a.Label);
        if (a.Mailbox.Length > 0) choice.Items.Add(Mail + " · " + a.Mailbox);
        var date = new CalendarDatePicker { Header = BanDate, MaxDate = DateTimeOffset.Now };
        var impact = Note("");
        void Changed()
        {
            bool mail = choice.SelectedIndex == 1;
            long previous = mail ? a.MailBannedAt : a.BannedAt;
            date.Date = previous > 0 ? DateTimeOffset.FromUnixTimeMilliseconds(previous) : DateTimeOffset.Now;
            impact.Text = mail
                ? Loc.T("A mailbox ban affects all linked accounts. Existing sign-ins can still work until expiry. Platforms are not marked banned.")
                : Loc.T("Only this platform account is marked. It will be excluded from polling and switching.");
        }
        choice.SelectionChanged += (_, _) => Changed();
        choice.SelectedIndex = mailbox == true ? 1 : 0;
        choice.IsEnabled = mailbox == null && choice.Items.Count > 1;
        Changed();
        var dialog = Dialog(Loc.T("Record a ban"), new StackPanel { Spacing = 14, Children = { choice, date, impact } }, Loc.T("Save"));
        date.DateChanged += (_, _) => dialog.IsPrimaryButtonEnabled = date.Date != null;
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || date.Date is not { } day) return;
        var request = LifeRequest(a, choice.SelectedIndex == 1 ? "mail" : "platform");
        request["bannedAt"] = Math.Min(DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(), new DateTimeOffset(day.Date.AddDays(1)).ToUnixTimeMilliseconds() - 1);
        await Command(request);
    }

    private async Task UndoBan(BookAccount a, bool mail)
    {
        string target = mail ? a.Mailbox : a.Provider + " · " + a.Label;
        var dialog = Dialog(Loc.T("Undo ban mark"), Label(target, 15), Loc.T("Confirm"));
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        var request = LifeRequest(a, mail ? "mail" : "platform");
        request["bannedAt"] = 0;
        await Command(request);
    }
}
