using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using YamlDotNet.Serialization;

namespace Utils;

/// <summary>
/// Configuration of the samples.
/// It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
/// </summary>
public class Configuration
{
    // file with the paths of the project, relative to the main folder
    private const string PathsFileRel = "config/paths.yaml";
    // extension of the executables on Windows
    private const string ExeExtension = ".exe";
    // environment variable with the main folder of the repository, optional
    private const string DirTopVar = "DIR_TOP";
    // values of `misc.level` in the configuration file
    private static readonly Dictionary<string, LogLevel> LogLevels = new()
    {
        ["debug"] = LogLevel.Debug,
        ["info"] = LogLevel.Info,
        ["warning"] = LogLevel.Warning,
        ["error"] = LogLevel.Error,
    };
    // end of the names of secrets, case-insensitive
    private const string SecretNames =
        "(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)";
    // content of a JSON string, not empty, with escaped characters
    private const string JsonString = """(?:[^"\\]|\\.)[^"\\]*(?:\\.[^"\\]*)*""";
    // secrets in logs: each alternative keeps the text around the secret
    private static readonly Regex SecretsRegex = new(
        // JSON: "password": "<secret>"
        $"""("[^"]*{SecretNames}"\s*:\s*"){JsonString}"""
        // JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
        + $"""|("key"\s*:\s*"[^"]*{SecretNames}[^"]*"\s*,\s*"value"\s*:\s*"){JsonString}"""
        // same, in the other order
        + $"""|("value"\s*:\s*"){JsonString}("\s*,\s*"key"\s*:\s*"[^"]*{SecretNames}[^"]*")"""
        // form parameters: client_secret=<secret>&
        + $"""|({SecretNames}=)[^&\s"]+"""
        // XML: <Secret><secret></Secret>
        + $"""|(<\w*{SecretNames}>)[^<]+""",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant
    );
    // JSON in logs: do not escape characters like `+` or `é`
    private static readonly JsonSerializerOptions LogJsonOptions = new()
    {
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
    };
    // set from the configuration file (misc.show_secrets)
    private static bool _showSecrets;

    private readonly string[] _fileList;
    private readonly string _topFolder;
    private readonly Dictionary<string, string> _paths;
    private readonly Dictionary<string, Dictionary<string, string?>?> _config;

    /// <summary>
    /// Read the configuration file, and set up logs.
    /// </summary>
    /// <param name="files">files to transfer, from the command line</param>
    public Configuration(string[] files)
    {
        _fileList = files;
        if (_fileList.Length == 0)
        {
            throw new ArgumentException("Missing arguments: files to transfer");
        }
        _topFolder = FindTopFolder();
        var yaml = new DeserializerBuilder().Build();
        _paths = yaml.Deserialize<Dictionary<string, string>>(
            File.ReadAllText(Path.Combine(_topFolder, PathsFileRel)));
        _config = yaml.Deserialize<Dictionary<string, Dictionary<string, string?>?>>(
            File.ReadAllText(GetPath("main_config")));
        LogFolder = Path.GetTempPath();
        var levelName = Param("misc", "level", "info");
        if (!LogLevels.TryGetValue(levelName, out var level))
        {
            throw new InvalidOperationException($"Invalid log level: {levelName}");
        }
        _showSecrets = ParamBool("misc", "show_secrets", false);
        Log.Level = level;
    }

    /// <summary>Folder where the transfer daemon writes its files.</summary>
    public string LogFolder { get; }

    /// <summary>
    /// Get a parameter from the configuration file.
    /// </summary>
    /// <param name="section">section in the configuration file</param>
    /// <param name="name">name of the parameter in the section</param>
    /// <param name="defaultValue">value if the parameter is not set, else the parameter is mandatory</param>
    /// <returns>value of the parameter</returns>
    public string Param(string section, string name, string? defaultValue = null)
    {
        return _config.GetValueOrDefault(section)?.GetValueOrDefault(name)
            ?? defaultValue
            ?? throw new KeyNotFoundException($"Configuration parameter not found: {section}.{name}");
    }

    /// <summary>
    /// Get a boolean parameter from the configuration file.
    /// </summary>
    /// <param name="section">section in the configuration file</param>
    /// <param name="name">name of the parameter in the section</param>
    /// <param name="defaultValue">value if the parameter is not set, else the parameter is mandatory</param>
    /// <returns>value of the parameter</returns>
    public bool ParamBool(string section, string name, bool? defaultValue = null)
    {
        return bool.Parse(Param(section, name, defaultValue?.ToString()));
    }

    /// <summary>
    /// Get the path of an item of the project, from the paths file.
    /// On Windows, executables have the extension <c>.exe</c>: it is added if needed.
    /// </summary>
    /// <param name="name">name of the item in the paths file</param>
    /// <returns>absolute path of the item, that must exist</returns>
    public string GetPath(string name)
    {
        if (!_paths.TryGetValue(name, out var relativePath))
        {
            throw new KeyNotFoundException($"Path not found in {PathsFileRel}: {name}");
        }
        var itemPath = Path.Combine(_topFolder, relativePath);
        if (Path.Exists(itemPath))
        {
            return itemPath;
        }
        if (Path.Exists(itemPath + ExeExtension))
        {
            return itemPath + ExeExtension;
        }
        throw new FileNotFoundException($"File not found: {itemPath}");
    }

    /// <summary>
    /// Add the files to transfer, from the command line arguments, to the transfer spec.
    /// </summary>
    /// <param name="tSpec">transfer spec to modify</param>
    /// <param name="path">
    /// path of the file list in the transfer spec: <c>paths</c> (V1) or <c>assets.paths</c> (V2)
    /// </param>
    public void AddSources(JsonObject tSpec, string path)
    {
        var keys = path.Split('.');
        var node = tSpec;
        foreach (var key in keys[..^1])
        {
            node = node[key] as JsonObject
                ?? throw new InvalidOperationException($"Invalid path in transfer spec: {path}");
        }
        node[keys[^1]] = new JsonArray([.. _fileList.Select(file => new JsonObject { ["source"] = file })]);
    }

    /// <summary>
    /// Find the main folder of the repository.
    /// It is the environment variable <c>DIR_TOP</c> if set,
    /// else the first folder containing <c>config/paths.yaml</c>, from the current folder up.
    /// </summary>
    /// <returns>absolute path of the main folder</returns>
    private static string FindTopFolder()
    {
        var topFolder = Environment.GetEnvironmentVariable(DirTopVar);
        if (!string.IsNullOrEmpty(topFolder))
        {
            topFolder = Path.GetFullPath(topFolder);
            if (!Directory.Exists(topFolder))
            {
                throw new DirectoryNotFoundException($"Folder not found: {topFolder}");
            }
            return topFolder;
        }
        var folder = Directory.GetCurrentDirectory();
        while (!File.Exists(Path.Combine(folder, PathsFileRel)))
        {
            folder = Path.GetDirectoryName(folder) ?? throw new FileNotFoundException(
                $"Main folder not found: run from inside the repository, or set {DirTopVar}");
        }
        return folder;
    }

    /// <summary>
    /// Hide secrets in text for logs, unless configured to show them.
    /// </summary>
    /// <param name="text">text that may contain secrets</param>
    /// <returns>text with hidden secrets</returns>
    public static string MaskSecrets(string text)
    {
        return _showSecrets ? text : SecretsRegex.Replace(text, "$1$2$3$5$6***$4");
    }

    /// <summary>
    /// Log a named value: objects are displayed in JSON, and secrets are hidden.
    /// </summary>
    /// <param name="name">name of the value</param>
    /// <param name="value">value to log: a string, or an object displayed in JSON</param>
    /// <param name="level">log level, debug by default</param>
    public static void LogDump(string name, object value, LogLevel level = LogLevel.Debug)
    {
        if (level < Log.Level)
        {
            return;
        }
        var text = value as string ?? JsonSerializer.Serialize(value, LogJsonOptions);
        Log.Write(level, $"{name}: {MaskSecrets(text)}");
    }

    /// <summary>
    /// Create the value of an HTTP Basic Authorization header.
    /// </summary>
    /// <param name="username">user name</param>
    /// <param name="password">password</param>
    /// <returns>header value: <c>Basic &lt;base64&gt;</c></returns>
    public static string BasicAuthorization(string username, string password)
    {
        return $"Basic {Convert.ToBase64String(Encoding.UTF8.GetBytes($"{username}:{password}"))}";
    }
}
