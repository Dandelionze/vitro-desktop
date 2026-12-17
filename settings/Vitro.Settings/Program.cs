using System.Runtime.InteropServices;

namespace Vitro.Settings;

internal static class Program
{
    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int SetCurrentProcessExplicitAppUserModelID(string appId);

    [STAThread]
    private static int Main(string[] args)
    {
        // Never the install folder: what this starts would inherit it, and a folder some process
        // is in cannot be replaced by an update.
        string profile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (Directory.Exists(profile)) Environment.CurrentDirectory = profile;
        // Ignore legacy BITS callbacks. MindSet provides browser downloads without package digests.
        if (args.Length > 0 && args[0] is "--queue-update" or "--finish-update" or "--resume-update") return 0;
        Marshal.ThrowExceptionForHR(SetCurrentProcessExplicitAppUserModelID(ProductIdentity.AppId));
        XamlGeneratedProgram.XamlGeneratedMain();
        AppLog.Info("settings: exited");
        AppLog.Close();
        return 0;
    }
}
