using System.Globalization;
using Windows.UI;

namespace Vitro.Settings;

// What the app still keeps of the widgets' faces, which the core draws (widget-face,
// dev_docs/06-core-previews.md): their sizes, macOS's few accents the design page shows, when a
// preview is out of date, and the Chinese calendar's text the clock scene uses (ChineseCalendar).
internal static class WidgetFaces
{
    public static readonly Color Red = Color.FromArgb(255, 0xFF, 0x45, 0x3A), Orange = Color.FromArgb(255, 0xFF, 0x9F, 0x0A),
                                 Green = Color.FromArgb(255, 0x30, 0xD1, 0x58), Blue = Color.FromArgb(255, 0x0A, 0x84, 0xFF);

    // A legacy size's DIP (small 164 x 164, medium 344 x 164, large 344 x 344).
    public static (double W, double H) Size(string size) => size switch
    {
        "small" => (164, 164),
        "large" => (344, 344),
        _ => (344, 164),
    };

    // Changes when what a preview shows changes: it is asked for again then. Adds no clock or timer.
    public static long Stamp(string kind) => kind switch
    {
        "battery" => BatteryStamp(),
        "clock" or "digital" or "weather" => WeatherStamp(),
        _ => 0,
    };

    private static long BatteryStamp()
    {
        var (fill, charging, low) = BarFace.Battery();
        return (long)Math.Round(fill * 100) | (charging ? 128L : 0) | (low ? 256L : 0);
    }

    // The core's last forecast (%LOCALAPPDATA%\Vitro\weather.json): when it was written.
    private static long WeatherStamp()
    {
        string path = Path.Combine(CoreClient.DataDirectory, "weather.json");
        try { return File.Exists(path) ? File.GetLastWriteTimeUtc(path).Ticks : 0; }
        catch (IOException) { return 0; }
    }

    // ---- The Chinese calendar's text ----
    private static readonly ChineseLunisolarCalendar Lunar = new();
    private static readonly string[] LunarMonths = ["正", "二", "三", "四", "五", "六", "七", "八", "九", "十", "冬", "腊"];

    private static string LunarDay(int d)
    {
        string[] digits = ["一", "二", "三", "四", "五", "六", "七", "八", "九", "十"];
        if (d == 10) return "初十";
        if (d == 20) return "二十";
        if (d == 30) return "三十";
        return (d < 10 ? "初" : d < 20 ? "十" : d < 30 ? "廿" : "三") + digits[(d - 1) % 10];
    }

    // (month, day, leap) of a date in the Chinese calendar.
    private static (int M, int D, bool Leap) ToLunar(DateTime t)
    {
        try
        {
            int y = Lunar.GetYear(t), m = Lunar.GetMonth(t), d = Lunar.GetDayOfMonth(t), leap = Lunar.GetLeapMonth(y);
            bool isLeap = leap > 0 && m == leap;
            if (leap > 0 && m >= leap) m--;
            return (m, d, isLeap);
        }
        catch (ArgumentOutOfRangeException) { return (1, 1, false); }
    }

    internal static string LunarMonthDay(DateTime t)
    {
        var (m, d, leap) = ToLunar(t);
        if (Loc.English) return $"Lunar {m}/{d}";
        return (leap ? "闰" : "") + LunarMonths[Math.Clamp(m, 1, 12) - 1] + "月" + LunarDay(d);
    }

    // ChineseCalendar::Line: "农历丙午年 九月廿三" ("Lunar 9/23" in English).
    internal static string LunarLine(DateTime t)
    {
        const string Stems = "甲乙丙丁戊己庚辛壬癸", Branches = "子丑寅卯辰巳午未申酉戌亥";
        if (Loc.English) return LunarMonthDay(t);
        try
        {
            int n = Lunar.GetSexagenaryYear(t);
            return $"农历{Stems[(n - 1) % 10]}{Branches[(n - 1) % 12]}年 {LunarMonthDay(t)}";
        }
        catch (ArgumentOutOfRangeException) { return ""; }
    }

    // ChineseCalendar::DayLabel: the festivals, else the day (the month's name on its first day).
    internal static string DayLabel(DateTime t, out bool festival)
    {
        festival = true;
        if (t.Month == 1 && t.Day == 1) return Loc.T("New Year's Day");
        if (t.Month == 5 && t.Day == 1) return Loc.T("Labour Day");
        if (t.Month == 10 && t.Day == 1) return Loc.T("National Day");
        var (m, d, leap) = ToLunar(t);
        if (!leap)
        {
            (int M, int D, string Name)[] fests =
            [
                (1, 1, Loc.T("Spring Festival")), (1, 15, Loc.T("Lantern Festival")), (5, 5, Loc.T("Dragon Boat Festival")),
                (7, 7, Loc.T("Qixi Festival")), (8, 15, Loc.T("Mid-Autumn Festival")), (9, 9, Loc.T("Double Ninth Festival")),
                (12, 8, Loc.T("Laba Festival")),
            ];
            foreach (var (fm, fd, name) in fests)
            {
                if (fm == m && fd == d) return Loc.T(name);
            }
            if (m == 12 && ToLunar(t.AddDays(1)) is (1, 1, false)) return Loc.T("New Year's Eve");
        }
        festival = false;
        if (Loc.English) return "";
        return d == 1 ? (leap ? "闰" : "") + LunarMonths[Math.Clamp(m, 1, 12) - 1] + "月" : LunarDay(d);
    }
}
