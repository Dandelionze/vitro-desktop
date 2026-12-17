using System.ComponentModel;
using System.Diagnostics;

namespace Vitro.Settings;

internal static class LegalDocuments
{
    private const string RepoBaseUrl = "https://github.com/shiyi-0x7f/vitro-desktop/blob/main/tools/installer/";

    internal static void OpenUserAgreement() => Open("user-agreement");

    internal static void OpenPrivacyPolicy() => Open("privacy-policy");

    private static void Open(string baseName)
    {
        string preferred = Loc.Chinese ? $"{baseName}.txt" : $"{baseName}.en.txt";
        string fallback = $"{baseName}.txt";
        string target = FindLocalPath(preferred) ?? FindLocalPath(fallback) ?? (RepoBaseUrl + preferred);
        try
        {
            Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });
        }
        catch (Exception ex) when (ex is Win32Exception or IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppLog.Warn($"Could not open legal document {preferred}: {ex.Message}");
        }
    }

    private static string? FindLocalPath(string fileName)
    {
        string baseDir = AppContext.BaseDirectory;
        string[] directCandidates =
        [
            Path.GetFullPath(Path.Combine(baseDir, "..", fileName)),
            Path.Combine(baseDir, fileName),
        ];
        foreach (string path in directCandidates)
        {
            if (File.Exists(path)) return path;
        }

        DirectoryInfo? dir = new(baseDir);
        for (int depth = 0; depth < 8 && dir != null; depth++, dir = dir.Parent)
        {
            string devPath = Path.Combine(dir.FullName, "tools", "installer", fileName);
            if (File.Exists(devPath)) return devPath;
        }
        return null;
    }
}
