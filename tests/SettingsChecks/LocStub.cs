using System.Globalization;
using Jeffijoe.MessageFormat;

namespace Vitro.Settings;

// The settings-model checks compile DesktopDisplay.cs without the WinUI app.
// It only needs the two lookup calls, in English; messages use the real Loc's syntax (ICU MessageFormat).
internal static class Loc
{
    private static readonly MessageFormatter English = new(useCache: true, culture: CultureInfo.GetCultureInfo("en"));

    public static string T(string text) => text;

    public static string F(string message, params object?[] args)
    {
        var values = new Dictionary<string, object?>(args.Length);
        for (int i = 0; i < args.Length; i++) values[i.ToString(CultureInfo.InvariantCulture)] = args[i];
        return English.FormatMessage(message, values);
    }
}

internal static class App
{
    public static void LogCrash(Exception error) => _ = error;
}
