using Serilog;
using Serilog.Core;
using Serilog.Events;

namespace Vitro.Settings;

// The settings app's log, %LOCALAPPDATA%\Vitro\logs\settings.log, written through Serilog in the
// core's line format (native/logging/log_setup.h): "2026-12-14 09:26:04.956 [12] I settings: started".
// Development builds log from debug up, release builds from info up; VITRO_LOG_LEVEL (trace, debug,
// info, warn, error, critical, off) overrides either, as for the core.
internal static class AppLog
{
    private const long MaxBytes = 4L * 1024 * 1024; // then settings_001.log is started; two files kept
    private const string Template = "{Timestamp:yyyy-MM-dd HH:mm:ss.fff} [{ThreadId}] {Level:u1} {Text:l}{NewLine}{Exception}";
    private static readonly Lazy<Logger> Instance = new(Create);

    // Another file in place of settings.log, so checks never write to the user's own log; set before the first line.
    internal static string? FileOverride { get; set; }

    public static void Debug(string text) => Write(LogEventLevel.Debug, text, null);
    public static void Info(string text) => Write(LogEventLevel.Information, text, null);
    public static void Warn(string text, Exception? error = null) => Write(LogEventLevel.Warning, text, error);
    public static void Error(string text, Exception? error = null) => Write(LogEventLevel.Error, text, error);

    // Writes what is buffered; at exit.
    public static void Close()
    {
        if (Instance.IsValueCreated) Instance.Value.Dispose();
    }

    // The text is a value, never a template: braces in it are written as they are.
    private static void Write(LogEventLevel level, string text, Exception? error) => Instance.Value.Write(level, error, "{Text:l}", text);

    private static Logger Create()
    {
        Serilog.Debugging.SelfLog.Enable(message => System.Diagnostics.Debug.WriteLine("vitro log: " + message));
        var config = new LoggerConfiguration()
            .MinimumLevel.Is(Level())
            .Enrich.With(new ThreadIdEnricher())
            .WriteTo.Debug(outputTemplate: Template);
        string? path = LogPath();
        if (path != null)
        {
            config = config.WriteTo.File(path, outputTemplate: Template, fileSizeLimitBytes: MaxBytes, rollOnFileSizeLimit: true,
                retainedFileCountLimit: 2, shared: true);
        }
        return config.CreateLogger();
    }

    private static string? LogPath()
    {
        try
        {
            return FileOverride ?? Path.Combine(CoreClient.DataDirectory, "logs", "settings.log");
        }
        catch (Exception e) when (e is ArgumentException or IOException or UnauthorizedAccessException)
        {
            System.Diagnostics.Debug.WriteLine("vitro log: no log folder: " + e.Message);
            return null;
        }
    }

    private static LogEventLevel Level()
    {
        string? name = Environment.GetEnvironmentVariable("VITRO_LOG_LEVEL");
        switch (name)
        {
            case "trace": return LogEventLevel.Verbose;
            case "debug": return LogEventLevel.Debug;
            case "info": return LogEventLevel.Information;
            case "warn" or "warning": return LogEventLevel.Warning;
            case "error" or "err": return LogEventLevel.Error;
            case "critical": return LogEventLevel.Fatal;
            case "off": return LevelAlias.Off;
            case null or "": break;
            default: System.Diagnostics.Debug.WriteLine("vitro log: VITRO_LOG_LEVEL is not a level name; using the default"); break;
        }
#if VITRO_DEVELOPMENT
        return LogEventLevel.Debug;
#else
        return LogEventLevel.Information;
#endif
    }

    private sealed class ThreadIdEnricher : ILogEventEnricher
    {
        public void Enrich(LogEvent logEvent, ILogEventPropertyFactory propertyFactory) =>
            logEvent.AddPropertyIfAbsent(propertyFactory.CreateProperty("ThreadId", Environment.CurrentManagedThreadId));
    }
}
