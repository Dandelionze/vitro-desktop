using Vitro.Settings;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

static void Require(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException(message);
}

// Loc.F logs a message it could not format: to a folder of the checks' own, never the user's settings.log.
string appLogDir = Path.Combine(Path.GetTempPath(), "vitro-localization-checks-" + Environment.ProcessId);
AppLog.FileOverride = Path.Combine(appLogDir, "settings.log");
AppDomain.CurrentDomain.ProcessExit += (_, _) =>
{
    AppLog.Close();
    if (Directory.Exists(appLogDir)) Directory.Delete(appLogDir, recursive: true);
};

Loc.Apply("x-test");
Require(Loc.T("Open") == "Aç", "A non-Chinese locale loads.");
var text = new TextBlock { Text = "Open" };
Loc.Localize(text);
Require(text.Text == "Aç", "Non-Chinese UI trees are translated.");
var button = new ContentControl { Content = "Open" };
Loc.Localize(button);
Require((string?)button.Content == "Aç", "Non-Chinese button labels are translated.");
var ucText = new TextBlock { Text = "Open" };
var uc = new UserControl { Content = ucText };
Loc.Localize(uc);
Require(ucText.Text == "Aç", "Collapsed UserControl content is translated when visual tree has no children yet.");

var collapsedCombo = new ComboBox();
collapsedCombo.Items.Add(new ComboBoxItem { Content = "Open" });
var collapsedBox = new TextBox { PlaceholderText = "Open" };
var collapsedTree = new UserControl
{
    Content = new Panel
    {
        Children =
        {
            new Border
            {
                Child = new Panel { Children = { collapsedCombo, collapsedBox } },
            },
        },
    },
};
Loc.Localize(collapsedTree);
Require((string?)((ComboBoxItem)collapsedCombo.Items[0]).Content == "Aç", "Collapsed Panel/Border ComboBox items are translated before Loaded.");
Require(collapsedBox.PlaceholderText == "Aç", "Collapsed Panel/Border TextBox placeholders are translated before Loaded.");

var selectedCombo = new ComboBox { SelectedIndex = 0 };
selectedCombo.Items.Add(new ComboBoxItem { Content = "Open" });
var closedPresenter = new ContentPresenter { Name = "ContentPresenter", Content = "Open" };
VisualTreeHelper.SetVisualChildren(selectedCombo, closedPresenter);
Loc.Localize(selectedCombo);
Require((string?)((ComboBoxItem)selectedCombo.Items[0]).Content == "Aç", "Selected ComboBoxItem content is translated.");
Require((string?)closedPresenter.Content == "Aç", "Selected ComboBox closed ContentPresenter refreshes to the localized label.");

var templateGrid = new Panel();
var templateCombo = new ComboBox { SelectedIndex = 0 };
templateCombo.Items.Add(new ComboBoxItem { Content = "Open" });
var templatePresenter = new ContentPresenter { Name = "ContentPresenter", Content = "Open" };
VisualTreeHelper.SetVisualChildren(templateCombo, templatePresenter);
var templateBtn = new Button();
ToolTipService.SetToolTip(templateBtn, "Open");
AutomationProperties.SetName(templateBtn, "Open");
var boundTitle = new TextBlock { Text = "Open" };
templateGrid.Children.Add(boundTitle);
templateGrid.Children.Add(templateCombo);
templateGrid.Children.Add(templateBtn);
Loc.LocalizeTemplateControls(templateGrid);
Require((string?)templatePresenter.Content == "Aç", "Template ComboBox refreshes closed ContentPresenter.");
Require((string?)ToolTipService.GetToolTip(templateBtn) == "Aç", "Template Button tooltip is translated.");
Require(AutomationProperties.GetName(templateBtn) == "Aç", "Template Button automation name is translated.");
Require(boundTitle.Text == "Open", "Template data-bound TextBlock text is preserved.");

var flyoutText = new TextBlock { Text = "Open" };
var subItem = new MenuFlyoutItem { Text = "Open" };
var subMenu = new MenuFlyoutSubItem { Text = "Open", Items = { subItem } };
var menuItem = new MenuFlyoutItem { Text = "Open" };
var flyoutBtn = new Button { Flyout = new Flyout { Content = flyoutText } };
var contextHost = new Panel { ContextFlyout = new MenuFlyout { Items = { menuItem, subMenu } } };
contextHost.Children.Add(flyoutBtn);
Loc.Localize(contextHost);
Require(flyoutText.Text == "Aç", "Button.Flyout content is translated.");
Require(menuItem.Text == "Aç" && subMenu.Text == "Aç" && subItem.Text == "Aç", "ContextFlyout MenuFlyout items and sub-items are translated.");
Require(Loc.T("open") == "lowercase", "Keys remain case sensitive.");
Require(Loc.T("Open", "menu") == "Menüyü aç" && Loc.T("打开", "menu") == "Menüyü aç", "Contexts work through the legacy bridge.");
Require(Loc.T("Open", "missing") == "Aç", "Missing contexts fall back to the base key.");
Require(Loc.T("Empty") == "Empty", "Empty translations fall back to the source.");
Require(Loc.T("Nul") == "Nul", "Embedded NUL translations fall back to the source.");
// The same cases as native/tests/localization_checks.cpp (ContextsMessagesAndSecurity): both runtimes agree.
Require(Loc.F("Read {0}: {1, number}", "file", 7) == "7 file", "A translation may reorder arguments.");
Require(Loc.F("{0} + {1}", "a", "b") == "b et a", "A translation may reorder text arguments.");
Require(Loc.F("Dropped {0} and {1}", "a", "b") == "only b", "A translation may leave an argument out.");
Require(Loc.F("Count {0, number}", 5) == "Count 5", "A translation reading a number as text falls back.");
Require(Loc.F("Value {0}", "v") == "Value v", "A translation reading an argument not passed falls back.");
Require(Loc.F("Share {0, number}", 5) == "Share 5", "A number style falls back.");
Require(Loc.F("Broken {0}", "v") == "Broken v", "A malformed translation falls back.");
Require(Loc.F("{0, plural, one {# file} other {# files}}", 2) == "OTHER 2", "Plural branches are selected.");
Require(Loc.F("Quoted '{0}' {0}", "v") == "{0} X v", "Apostrophes quote braces.");
Require(Loc.F("Untranslated {0, number} and {1}", 3, "x") == "Untranslated 3 and x", "An untranslated key formats in English.");
Require(Loc.F("Missing {1}", "only one") == "Missing {1}", "An English message reading past its arguments comes back as is.");
Loc.Apply("x-malformed");
Require(Loc.Tag == "en" && Loc.T("Open") == "Open", "Malformed JSON clears prior translations.");
Loc.Apply("x-bom");
Require(Loc.T("Open") == "BOM loaded", "UTF-8 BOM resources load correctly.");
Loc.Apply("../../x-test");
Require(Loc.Tag == "en", "A setting cannot traverse outside the locale directory.");
Loc.Apply("ZH-hans");
Require(Loc.Tag == "zh-Hans" && Loc.T("Open") == "打开", "Tags are case insensitive and old zh aliases remain supported.");
Require(Loc.DateCulture.Name == "zh-CN", "Chinese locale selects zh-CN date formatting culture.");
Require(Loc.F("{0, plural, one {# app} other {# apps}}", 2) == "2 个应用", "A plural message reads the Chinese number form.");
Loc.Apply("en");
Require(Loc.F("{0, plural, one {# app} other {# apps}}", 1) == "1 app", "English plurals pick one.");
Require(Loc.F("{0, plural, one {# app} other {# apps}}", 12) == "12 apps", "English plurals pick other.");
// Unlike ICU, MessageFormat writes # without digit grouping ("1234 apps"); {n, number} groups in both.
Require(Loc.F("{0, number} apps", 1234) == "1,234 apps", "Numbers group their digits.");
Loc.Apply("zh-Hans");
foreach (string comboKey in new[]
{
    "Open existing window",
    "Allow multiple windows",
    "Registry Run",
    "Windows Scheduled Task",
    "All taskbars",
    "Main taskbar and taskbars with open windows",
    "Taskbars with open windows",
})
{
    Require(Loc.T(comboKey) != comboKey, $"zh-Hans must translate ComboBox option '{comboKey}'.");
}
static bool Kinds(string text, params MessageArgKind[] expected) => LocalizationValidation.MessageArgs(text) is { } kinds && kinds.SequenceEqual(expected);
Require(Kinds("{0} and {1, number}", MessageArgKind.Text, MessageArgKind.Number), "Text and number arguments are read.");
Require(Kinds("{1}", MessageArgKind.Unused, MessageArgKind.Text), "A skipped index is unused.");
Require(Kinds("{0, plural, one {# in {1}} other {# in {1}}}", MessageArgKind.Number, MessageArgKind.Text), "Arguments inside plural branches count.");
Require(Kinds("{0, select, on {On} other {Off}}", MessageArgKind.Text), "A select reads text.");
Require(Kinds("'{0}' and it''s"), "Quoted braces are text.");
Require(Kinds("{0, plural, one {'#'} other {#}}", MessageArgKind.Number), "A quoted # in a plural is text.");
foreach (string unsupported in new[] { "{0, number, integer}", "{0, date}", "{name}", "{0, plural, one {x}}", "{0} and {0, number}", "{0", "}", "{9} {10}" })
    Require(LocalizationValidation.MessageArgs(unsupported) == null, $"'{unsupported}' is not a message Vitro formats.");
Require(LocalizationValidation.MessageArgsMatch("{0} {1, number}", "{1, number} {0}"), "Reordering is allowed.");
Require(LocalizationValidation.MessageArgsMatch("{0} {1}", "{1}"), "Leaving an argument out is allowed.");
Require(!LocalizationValidation.MessageArgsMatch("{0}", "{0} {1}"), "Reading an argument not passed is not.");
Require(!LocalizationValidation.MessageArgsMatch("{0, number}", "{0}"), "Reading a number as text is not.");
Require(LocalizationValidation.DuplicateKeys("{\"a\":{\"one\":\"x\"},\"b\":{\"one\":\"y\"}}").Length == 0, "Nested objects have independent scopes.");
Require(LocalizationValidation.DuplicateKeys("{\"a\":1,\"a\":2}").Length == 1, "Actual duplicate object properties are rejected.");
await Task.WhenAll(Task.Run(() =>
{
    for (int i = 0; i < 100; i++) Loc.Apply(i % 3 == 0 ? "en" : i % 3 == 1 ? "zh-Hans" : "x-test");
}), Task.Run(() =>
{
    for (int i = 0; i < 1500; i++)
    {
        string value = Loc.T("Open");
        Require(value is "Open" or "打开" or "Aç", "Concurrent loading never exposes partially cleared dictionaries.");
        Require(Loc.F("Concurrent {0, number}", 3) == "Concurrent 3", "Concurrent formatting remains valid.");
    }
}));
Console.WriteLine("Localization loading, UI traversal, fallback and format checks passed.");
