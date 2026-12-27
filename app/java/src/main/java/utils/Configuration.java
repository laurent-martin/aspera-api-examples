package utils;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.Reader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Base64;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.NoSuchElementException;
import java.util.logging.ConsoleHandler;
import java.util.logging.Formatter;
import java.util.logging.Handler;
import java.util.logging.Level;
import java.util.logging.LogRecord;
import java.util.logging.Logger;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONObject;
import org.yaml.snakeyaml.Yaml;

/**
 * Configuration of the samples.
 *
 * <p>It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
 */
public final class Configuration {
    private static final Logger LOGGER = Logger.getLogger(Configuration.class.getName());
    // loggers of the samples: the level is not set for the libraries, their debug logs may have secrets
    private static final List<Logger> SAMPLE_LOGGERS = List.of(Logger.getLogger("examples"), Logger.getLogger("utils"));
    // file with the paths of the project, relative to the main folder
    private static final String PATHS_FILE_REL = "config/paths.yaml";
    // extension of the executables on Windows
    private static final String EXE_EXTENSION = ".exe";
    // environment variable with the main folder of the repository, optional
    private static final String DIR_TOP_VAR = "DIR_TOP";
    // values of `misc.level` in the configuration file
    private static final Map<String, Level> LOG_LEVELS = Map.of(
            "debug", Level.FINE,
            "info", Level.INFO,
            "warning", Level.WARNING,
            "error", Level.SEVERE);
    // end of the names of secrets, case-insensitive
    private static final String SECRET_NAMES =
            "(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)";
    // content of a JSON string, not empty, with escaped characters
    // possessive quantifiers (`*+`): no recursion, else a long string overflows the stack
    private static final String JSON_STRING = "(?:[^\"\\\\]|\\\\.)[^\"\\\\]*+(?:\\\\.[^\"\\\\]*+)*+";
    // secrets in logs: each alternative keeps the text around the secret
    private static final Pattern SECRETS_REGEX = Pattern.compile(
            String.join("|",
                    // JSON: "password": "<secret>"
                    "(\"[^\"]*NAMES\"\\s*:\\s*\")STRING",
                    // JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
                    "(\"key\"\\s*:\\s*\"[^\"]*NAMES[^\"]*\"\\s*,\\s*\"value\"\\s*:\\s*\")STRING",
                    // same, in the other order
                    "(\"value\"\\s*:\\s*\")STRING(\"\\s*,\\s*\"key\"\\s*:\\s*\"[^\"]*NAMES[^\"]*\")",
                    // form parameters: client_secret=<secret>&
                    "(NAMES=)[^&\\s\"]+",
                    // XML: <Secret><secret></Secret>
                    "(<\\w*NAMES>)[^<]+")
                    .replace("NAMES", SECRET_NAMES)
                    .replace("STRING", JSON_STRING),
            Pattern.CASE_INSENSITIVE);
    // set from the configuration file (misc.show_secrets)
    private static boolean showSecrets = false;

    private final List<String> fileList;
    private final Path topFolder;
    private final Map<String, String> paths;
    private final Map<String, Map<String, Object>> config;
    private final Path logFolder;

    /**
     * Read the configuration file, and set up logs.
     *
     * @param args command line arguments: files to transfer
     * @throws IOException if a file cannot be read
     */
    public Configuration(String... args) throws IOException {
        fileList = List.of(args);
        if (fileList.isEmpty()) {
            throw new IllegalArgumentException("Missing arguments: files to transfer");
        }
        topFolder = findTopFolder();
        paths = readYaml(topFolder.resolve(PATHS_FILE_REL));
        config = readYaml(getPath("main_config"));
        logFolder = Path.of(System.getProperty("java.io.tmpdir"));
        String levelName = param("misc", "level", "info");
        if (!LOG_LEVELS.containsKey(levelName)) {
            throw new IllegalArgumentException("Invalid log level: " + levelName);
        }
        showSecrets = paramBool("misc", "show_secrets", false);
        setupLogs(LOG_LEVELS.get(levelName));
    }

    /**
     * Get the folder where the transfer daemon writes its files.
     *
     * @return folder for log files
     */
    public Path getLogFolder() {
        return logFolder;
    }

    /**
     * Get a parameter from the configuration file.
     *
     * @param section section in the configuration file
     * @param name name of the parameter in the section, that is mandatory
     * @return value of the parameter
     */
    public String param(String section, String name) {
        return param(section, name, null);
    }

    /**
     * Get a parameter from the configuration file.
     *
     * @param section section in the configuration file
     * @param name name of the parameter in the section
     * @param defaultValue value if the parameter is not set, else the parameter is mandatory
     * @return value of the parameter
     */
    public String param(String section, String name, String defaultValue) {
        return value(section, name, defaultValue).toString();
    }

    /**
     * Get a boolean parameter from the configuration file.
     *
     * @param section section in the configuration file
     * @param name name of the parameter in the section
     * @param defaultValue value if the parameter is not set, else the parameter is mandatory
     * @return value of the parameter
     */
    public boolean paramBool(String section, String name, Boolean defaultValue) {
        return (Boolean) value(section, name, defaultValue);
    }

    /**
     * Get an integer parameter from the configuration file.
     *
     * @param section section in the configuration file
     * @param name name of the parameter in the section
     * @param defaultValue value if the parameter is not set, else the parameter is mandatory
     * @return value of the parameter
     */
    public int paramInt(String section, String name, Integer defaultValue) {
        return (Integer) value(section, name, defaultValue);
    }

    /**
     * Get the path of an item of the project, from the paths file.
     *
     * <p>On Windows, executables have the extension {@code .exe}: it is added if needed.
     *
     * @param name name of the item in the paths file
     * @return absolute path of the item, that must exist
     * @throws FileNotFoundException if the item does not exist
     */
    public Path getPath(String name) throws FileNotFoundException {
        if (!paths.containsKey(name)) {
            throw new NoSuchElementException("Path not found in " + PATHS_FILE_REL + ": " + name);
        }
        Path itemPath = topFolder.resolve(paths.get(name));
        if (Files.exists(itemPath)) {
            return itemPath;
        }
        Path exePath = Path.of(itemPath + EXE_EXTENSION);
        if (Files.exists(exePath)) {
            return exePath;
        }
        throw new FileNotFoundException("File not found: " + itemPath);
    }

    /**
     * Add the files to transfer, from the command line arguments, to the transfer spec.
     *
     * @param tSpec transfer spec to modify
     * @param path path of the file list in the transfer spec: {@code paths} (V1) or {@code assets.paths} (V2)
     */
    public void addSources(JSONObject tSpec, String path) {
        String[] keys = path.split("\\.");
        int last = keys.length - 1;
        JSONObject node = tSpec;
        for (int i = 0; i < last; i++) {
            node = node.optJSONObject(keys[i]);
            if (node == null) {
                throw new IllegalArgumentException("Invalid path in transfer spec: " + path);
            }
        }
        JSONArray sources = new JSONArray();
        for (String file : fileList) {
            sources.put(new JSONObject().put("source", file));
        }
        node.put(keys[last], sources);
    }

    /**
     * Hide secrets in text for logs, unless configured to show them.
     *
     * @param text text that may contain secrets
     * @return text with hidden secrets
     */
    public static String maskSecrets(String text) {
        if (showSecrets) {
            return text;
        }
        return SECRETS_REGEX.matcher(text).replaceAll("$1$2$3$5$6***$4");
    }

    /**
     * Log a named value, at debug level: objects are displayed in JSON, and secrets are hidden.
     *
     * @param name name of the value
     * @param value value to log: a string, or an object displayed in JSON
     */
    public static void logDump(String name, Object value) {
        logDump(name, value, Level.FINE);
    }

    /**
     * Log a named value: objects are displayed in JSON, and secrets are hidden.
     *
     * @param name name of the value
     * @param value value to log: a string, or an object displayed in JSON
     * @param level log level, debug by default
     */
    public static void logDump(String name, Object value, Level level) {
        if (!LOGGER.isLoggable(level)) {
            return;
        }
        String text = value instanceof String string ? string : String.valueOf(JSONObject.wrap(value));
        LOGGER.log(level, name + ": " + maskSecrets(text));
    }

    /**
     * Create the value of an HTTP Basic Authorization header.
     *
     * @param username user name
     * @param password password
     * @return header value: {@code Basic <base64>}
     */
    public static String basicAuthorization(String username, String password) {
        return "Basic " + base64Encode(username + ":" + password);
    }

    /**
     * Encode text in base64.
     *
     * @param text text to encode
     * @return encoded text
     */
    public static String base64Encode(String text) {
        return Base64.getEncoder().encodeToString(text.getBytes(StandardCharsets.UTF_8));
    }

    /**
     * Get the value of a parameter from the configuration file.
     *
     * @param section section in the configuration file
     * @param name name of the parameter in the section
     * @param defaultValue value if the parameter is not set, else the parameter is mandatory
     * @return value of the parameter
     */
    private Object value(String section, String name, Object defaultValue) {
        Map<String, Object> parameters = config.get(section);
        Object value = parameters == null ? null : parameters.get(name);
        if (value == null) {
            value = defaultValue;
        }
        if (value == null) {
            throw new NoSuchElementException("Configuration parameter not found: " + section + "." + name);
        }
        return value;
    }

    /**
     * Find the main folder of the repository.
     *
     * <p>It is the environment variable {@code DIR_TOP} if set, else the first folder containing
     * {@code config/paths.yaml}, from the current folder up.
     *
     * @return absolute path of the main folder
     * @throws FileNotFoundException if the folder is not found
     */
    private static Path findTopFolder() throws FileNotFoundException {
        String dirTop = System.getenv(DIR_TOP_VAR);
        if (dirTop != null && !dirTop.isEmpty()) {
            Path folder = Path.of(dirTop).toAbsolutePath().normalize();
            if (!Files.isDirectory(folder)) {
                throw new FileNotFoundException("Folder not found: " + folder);
            }
            return folder;
        }
        Path folder = Path.of("").toAbsolutePath();
        while (!Files.isRegularFile(folder.resolve(PATHS_FILE_REL))) {
            folder = folder.getParent();
            if (folder == null) {
                throw new FileNotFoundException(
                        "Main folder not found: run from inside the repository, or set " + DIR_TOP_VAR);
            }
        }
        return folder;
    }

    /**
     * Read a YAML file.
     *
     * @param <T> type of the content
     * @param file path of the file
     * @return content of the file
     * @throws IOException if the file cannot be read
     */
    private static <T> T readYaml(Path file) throws IOException {
        try (Reader reader = Files.newBufferedReader(file)) {
            return new Yaml().load(reader);
        }
    }

    /**
     * Log to the error output, one line per message: level and message.
     *
     * @param level log level
     */
    private static void setupLogs(Level level) {
        Logger rootLogger = Logger.getLogger("");
        for (Handler handler : rootLogger.getHandlers()) {
            rootLogger.removeHandler(handler);
        }
        Handler handler = new ConsoleHandler();
        handler.setLevel(level);
        handler.setFormatter(new LogFormatter());
        rootLogger.addHandler(handler);
        SAMPLE_LOGGERS.forEach(logger -> logger.setLevel(level));
    }

    /** Format of the logs: {@code INFO message}. */
    private static final class LogFormatter extends Formatter {
        @Override
        public String format(LogRecord logRecord) {
            Level level = logRecord.getLevel();
            // names of the configuration file: DEBUG and ERROR instead of FINE and SEVERE
            String levelName = LOG_LEVELS.entrySet().stream()
                    .filter(entry -> entry.getValue().equals(level))
                    .map(Map.Entry::getKey)
                    .findFirst()
                    .orElse(level.getName());
            return String.format("%-8s %s%n", levelName.toUpperCase(Locale.ROOT), formatMessage(logRecord));
        }
    }
}
