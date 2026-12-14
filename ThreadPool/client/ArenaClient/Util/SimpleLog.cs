namespace Arena.Client.Util;

public enum LogLevel { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4, Off = 5 }

/// <summary>
/// Minimal timestamped console logger. Static so the whole process shares one verbosity switch.
/// Writes are serialized with a lock so lines from many bot tasks do not interleave.
/// </summary>
public static class SimpleLog
{
    private static readonly object Gate = new();
    public static LogLevel Level = LogLevel.Info;

    public static bool Enabled(LogLevel l) => l >= Level;

    public static void Trace(string msg) => Write(LogLevel.Trace, msg);
    public static void Debug(string msg) => Write(LogLevel.Debug, msg);
    public static void Info(string msg) => Write(LogLevel.Info, msg);
    public static void Warn(string msg) => Write(LogLevel.Warn, msg);
    public static void Error(string msg) => Write(LogLevel.Error, msg);

    public static void Write(LogLevel l, string msg)
    {
        if (l < Level) return;
        string line = $"{DateTime.Now:HH:mm:ss.fff} [{Tag(l)}] {msg}";
        lock (Gate)
        {
            var w = l >= LogLevel.Warn ? Console.Error : Console.Out;
            w.WriteLine(line);
        }
    }

    /// <summary>Writes a line without a level tag (for interactive output), still serialized.</summary>
    public static void Raw(string msg)
    {
        lock (Gate) Console.Out.WriteLine(msg);
    }

    private static string Tag(LogLevel l) => l switch
    {
        LogLevel.Trace => "TRC",
        LogLevel.Debug => "DBG",
        LogLevel.Info => "INF",
        LogLevel.Warn => "WRN",
        LogLevel.Error => "ERR",
        _ => "???",
    };
}
