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
/// The configuration file is the one of <c>ascli</c>: it has one preset (section) for each server.
/// </summary>
public class Configuration
{
    // file with the paths of the project, relative to the main folder
    private const string PathsFileRel = "config/paths.yaml";
    // extension of the executables on Windows
    private const string ExeExtension = ".exe";
    // section of the configuration file with the name of the default preset of each product
    private const string DefaultPresetsSection = "default";
    // special values of `ascli`: `@<type>:<value>`, only the content of a file is supported here
    private static readonly Regex SpecialValueRegex = new("^@[a-z0-9]*:", RegexOptions.CultureInvariant);
    private const string FileValuePrefix = "@file:";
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
    // end of the names of secrets and personal data (cookie: name and email of the user), case-insensitive
    private const string SecretNames =
        "(?:assertion|authorization|api_?key|cookie|passphrase|password|private_key|secret|token)";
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
    // all scalars are strings, sub-sections are dictionaries
    private readonly Dictionary<string, object?> _defaults;
    private readonly Dictionary<string, object?> _config;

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
        _defaults = yaml.Deserialize<Dictionary<string, object?>>(
            File.ReadAllText(GetPath("default_config")));
        _config = yaml.Deserialize<Dictionary<string, object?>>(
            File.ReadAllText(GetPath("main_config")));
        LogFolder = Path.GetTempPath();
        var levelName = Param("misc", "level");
        if (!LogLevels.TryGetValue(levelName, out var level))
        {
            throw new InvalidOperationException($"Invalid log level: {levelName}");
        }
        _showSecrets = ParamBool("misc", "show_secrets");
        Log.Level = level;
    }

    /// <summary>Folder where the transfer daemon writes its files.</summary>
    public string LogFolder { get; }

    /// <summary>
    /// Get a parameter from the configuration file, else from the default settings of the samples.
    /// The parameters of a product are in its default preset of <c>ascli</c>, else in the section with its name.
    /// </summary>
    /// <param name="section">
    /// product: <c>server</c>, <c>node</c>, <c>faspex5</c>..., or section with settings of the samples
    /// </param>
    /// <param name="name">name of the parameter, with a dot if it is in a sub-section</param>
    /// <param name="defaultValue">value if the parameter is not set, else the parameter is mandatory</param>
    /// <returns>value of the parameter</returns>
    public string Param(string section, string name, string? defaultValue = null)
    {
        var preset = FindValue(_config, DefaultPresetsSection, section) ?? section;
        var value = FindValue(_config, preset, name)
            ?? FindValue(_defaults, section, name)
            ?? defaultValue
            ?? throw new KeyNotFoundException($"Configuration parameter not found: {section}.{name}");
        if (SpecialValueRegex.IsMatch(value))
        {
            if (!value.StartsWith(FileValuePrefix, StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"Special value not supported: {section}.{name}");
            }
            return ReadFile(value[FileValuePrefix.Length..]);
        }
        return value;
    }

    /// <summary>
    /// Get a boolean parameter from the configuration file, else from the default settings of the samples.
    /// The parameters of a product are in its default preset of <c>ascli</c>, else in the section with its name.
    /// </summary>
    /// <param name="section">
    /// product: <c>server</c>, <c>node</c>, <c>faspex5</c>..., or section with settings of the samples
    /// </param>
    /// <param name="name">name of the parameter, with a dot if it is in a sub-section</param>
    /// <param name="defaultValue">value if the parameter is not set, else the parameter is mandatory</param>
    /// <returns>value of the parameter</returns>
    public bool ParamBool(string section, string name, bool? defaultValue = null)
    {
        return bool.TryParse(Param(section, name, defaultValue?.ToString()), out var value)
            ? value
            : throw new InvalidOperationException($"Invalid configuration parameter: {section}.{name}");
    }

    /// <summary>
    /// Tell if the certificate of the server must be verified: yes, unless the preset has the option <c>insecure</c>.
    /// The name of this option of <c>ascli</c> is <c>insecure</c> or <c>tls.insecure</c>, depending on the version.
    /// </summary>
    /// <param name="section">product: <c>node</c>, <c>faspex5</c>...</param>
    /// <returns>false for development servers with a self-signed certificate</returns>
    public bool Verify(string section)
    {
        return !(ParamBool(section, "insecure", false) || ParamBool(section, "tls.insecure", false));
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
    /// Find a value in the content of a configuration file.
    /// </summary>
    /// <param name="config">content of the configuration file</param>
    /// <param name="section">name of the section</param>
    /// <param name="name">name of the parameter, with a dot if it is in a sub-section</param>
    /// <returns>value, or none if not found</returns>
    private static string? FindValue(Dictionary<string, object?> config, string section, string name)
    {
        var value = config.GetValueOrDefault(section);
        foreach (var key in name.Split('.'))
        {
            value = (value as Dictionary<object, object?>)?.GetValueOrDefault(key);
        }
        return value as string;
    }

    /// <summary>
    /// Read a text file, for example a private key.
    /// </summary>
    /// <param name="path">path of the file, <c>~</c> is the home folder of the user</param>
    /// <returns>content of the file</returns>
    public static string ReadFile(string path)
    {
        var filePath = path.StartsWith('~')
            ? Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) + path[1..]
            : path;
        if (!File.Exists(filePath))
        {
            throw new FileNotFoundException($"File not found: {filePath}");
        }
        return File.ReadAllText(filePath);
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
