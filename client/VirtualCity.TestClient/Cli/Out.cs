namespace VirtualCity.TestClient.Cli;

/// <summary>Thread-safe console output with optional colors.</summary>
public static class Out
{
    private static readonly object Lock = new();
    private static readonly DateTime Start = DateTime.UtcNow;

    public static bool Timestamps { get; set; } = true;

    public static void Line(string text, ConsoleColor? color = null)
    {
        lock (Lock)
        {
            var old = Console.ForegroundColor;
            if (color is { } c) Console.ForegroundColor = c;
            if (Timestamps) Console.Write($"[{(DateTime.UtcNow - Start).TotalSeconds,7:0.000}] ");
            Console.WriteLine(text);
            if (color != null) Console.ForegroundColor = old;
        }
    }

    public static void Raw(string text, ConsoleColor? color = null)
    {
        lock (Lock)
        {
            var old = Console.ForegroundColor;
            if (color is { } c) Console.ForegroundColor = c;
            Console.WriteLine(text);
            if (color != null) Console.ForegroundColor = old;
        }
    }

    public static void Info(string t) => Line(t);
    public static void Dim(string t) => Line(t, ConsoleColor.DarkGray);
    public static void Ok(string t) => Line(t, ConsoleColor.Green);
    public static void Warn(string t) => Line(t, ConsoleColor.Yellow);
    public static void Error(string t) => Line(t, ConsoleColor.Red);
}
