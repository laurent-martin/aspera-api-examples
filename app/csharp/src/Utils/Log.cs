namespace Utils;

/// <summary>
/// Log levels: values of <c>misc.level</c> in the configuration file.
/// </summary>
public enum LogLevel
{
    /// <summary>Data.</summary>
    Debug,
    /// <summary>Progress.</summary>
    Info,
    /// <summary>Unexpected event.</summary>
    Warning,
    /// <summary>Failure.</summary>
    Error,
}

/// <summary>
/// Simple logger, to <c>stderr</c>.
/// </summary>
public static class Log
{
    /// <summary>Lowest level displayed, set from the configuration file.</summary>
    public static LogLevel Level { get; set; } = LogLevel.Info;

    /// <summary>
    /// Log a message.
    /// </summary>
    /// <param name="level">log level</param>
    /// <param name="message">message</param>
    public static void Write(LogLevel level, string message)
    {
        if (level >= Level)
        {
            Console.Error.WriteLine($"{level.ToString().ToUpperInvariant(),-8} {message}");
        }
    }

    /// <summary>Log a message with level <c>debug</c>.</summary>
    /// <param name="message">message</param>
    public static void Debug(string message) => Write(LogLevel.Debug, message);

    /// <summary>Log a message with level <c>info</c>.</summary>
    /// <param name="message">message</param>
    public static void Info(string message) => Write(LogLevel.Info, message);

    /// <summary>Log a message with level <c>warning</c>.</summary>
    /// <param name="message">message</param>
    public static void Warning(string message) => Write(LogLevel.Warning, message);

    /// <summary>Log a message with level <c>error</c>.</summary>
    /// <param name="message">message</param>
    public static void Error(string message) => Write(LogLevel.Error, message);
}
