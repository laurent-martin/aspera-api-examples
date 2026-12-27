// Configuration of the samples: parameters, paths of the project, files to transfer, and logs.

// Package utils has the helper functions of the samples.
package utils

import (
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"log/slog"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"

	"go.yaml.in/yaml/v3"
)

const (
	// file with the paths of the project, relative to the main folder
	pathsFileRel = "config/paths.yaml"
	// extension of the executables on Windows
	exeExtension = ".exe"
	// environment variable with the main folder of the repository, optional
	dirTopVar = "DIR_TOP"
	// end of the names of secrets, case-insensitive
	secretNames = `(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)`
	// content of a JSON string, not empty, with escaped characters
	jsonString = `(?:[^"\\]|\\.)+`
)

// values of `misc.level` in the configuration file
var logLevels = map[string]slog.Level{
	"debug":   slog.LevelDebug,
	"info":    slog.LevelInfo,
	"warning": slog.LevelWarn,
	"error":   slog.LevelError,
}

// secrets in logs: each alternative keeps the text around the secret
var secretsRegex = regexp.MustCompile(`(?i)` +
	// JSON: "password": "<secret>"
	`("[^"]*` + secretNames + `"\s*:\s*")` + jsonString +
	// JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
	`|("key"\s*:\s*"[^"]*` + secretNames + `[^"]*"\s*,\s*"value"\s*:\s*")` + jsonString +
	// same, in the other order
	`|("value"\s*:\s*")` + jsonString + `("\s*,\s*"key"\s*:\s*"[^"]*` + secretNames + `[^"]*")` +
	// form parameters: client_secret=<secret>&
	`|(` + secretNames + `=)[^&\s"]+` +
	// XML: <Secret><secret></Secret>
	`|(<\w*` + secretNames + `>)[^<]+`)

// set from the configuration file (misc.show_secrets)
var showSecrets = false

// Configuration is the configuration of the samples.
//
// It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
type Configuration struct {
	// folder where the transfer daemon writes its files
	LogFolder string
	fileList  []string
	topFolder string
	paths     map[string]string
	config    map[string]map[string]any
}

// NewConfiguration reads the configuration file, and sets up logs.
//
// Returns: configuration of the samples
func NewConfiguration() (*Configuration, error) {
	// level used until the configuration file is read
	slog.SetDefault(slog.New(logHandler{slog.LevelInfo}))
	c := &Configuration{LogFolder: os.TempDir(), fileList: os.Args[1:]}
	if len(c.fileList) == 0 {
		return nil, errors.New("Missing arguments: files to transfer")
	}
	var err error
	if c.topFolder, err = findTopFolder(); err != nil {
		return nil, err
	}
	if err := loadYAML(filepath.Join(c.topFolder, pathsFileRel), &c.paths); err != nil {
		return nil, err
	}
	configFile, err := c.GetPath("main_config")
	if err != nil {
		return nil, err
	}
	if err := loadYAML(configFile, &c.config); err != nil {
		return nil, err
	}
	levelName, err := c.Param("misc", "level", "info")
	if err != nil {
		return nil, err
	}
	level, found := logLevels[levelName]
	if !found {
		return nil, fmt.Errorf("Invalid log level: %s", levelName)
	}
	if showSecrets, err = c.ParamBool("misc", "show_secrets", false); err != nil {
		return nil, err
	}
	slog.SetDefault(slog.New(logHandler{level}))
	return c, nil
}

// Param gets a parameter from the configuration file.
//
// Parameters:
//   - section: section in the configuration file
//   - name: name of the parameter in the section
//   - defaultValue: value if the parameter is not set, else the parameter is mandatory
//
// Returns: value of the parameter
func (c *Configuration) Param(section, name string, defaultValue ...string) (string, error) {
	return param(c, section, name, defaultValue)
}

// ParamBool gets a boolean parameter from the configuration file.
//
// Parameters:
//   - section: section in the configuration file
//   - name: name of the parameter in the section
//   - defaultValue: value if the parameter is not set, else the parameter is mandatory
//
// Returns: value of the parameter
func (c *Configuration) ParamBool(section, name string, defaultValue ...bool) (bool, error) {
	return param(c, section, name, defaultValue)
}

// Params gets several mandatory parameters of a section from the configuration file.
//
// Parameters:
//   - section: section in the configuration file
//   - names: names of the parameters in the section
//
// Returns: values of the parameters, by name
func (c *Configuration) Params(section string, names ...string) (map[string]string, error) {
	values := map[string]string{}
	for _, name := range names {
		value, err := c.Param(section, name)
		if err != nil {
			return nil, err
		}
		values[name] = value
	}
	return values, nil
}

// GetPath gets the path of an item of the project, from the paths file.
//
// On Windows, executables have the extension `.exe`: it is added if needed.
//
// Parameters:
//   - name: name of the item in the paths file
//
// Returns: absolute path of the item, that must exist
func (c *Configuration) GetPath(name string) (string, error) {
	relativePath, found := c.paths[name]
	if !found {
		return "", fmt.Errorf("Path not found in %s: %s", pathsFileRel, name)
	}
	itemPath := filepath.Join(c.topFolder, relativePath)
	if _, err := os.Stat(itemPath); err == nil {
		return itemPath, nil
	}
	if _, err := os.Stat(itemPath + exeExtension); err == nil {
		return itemPath + exeExtension, nil
	}
	return "", fmt.Errorf("File not found: %s", itemPath)
}

// AddSources adds the files to transfer, from the command line arguments, to the transfer spec.
//
// Parameters:
//   - tSpec: transfer spec to modify
//   - path: path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
func (c *Configuration) AddSources(tSpec map[string]any, path string) error {
	keys := strings.Split(path, ".")
	last := len(keys) - 1
	node := tSpec
	for _, key := range keys[:last] {
		child, isObject := node[key].(map[string]any)
		if !isObject {
			return fmt.Errorf("Invalid path in transfer spec: %s", path)
		}
		node = child
	}
	sources := []map[string]string{}
	for _, file := range c.fileList {
		sources = append(sources, map[string]string{"source": file})
	}
	node[keys[last]] = sources
	return nil
}

// param gets a parameter of a given type from the configuration file.
//
// Parameters:
//   - c: configuration of the samples
//   - section: section in the configuration file
//   - name: name of the parameter in the section
//   - defaultValue: value if the parameter is not set, else the parameter is mandatory
//
// Returns: value of the parameter
func param[T any](c *Configuration, section, name string, defaultValue []T) (T, error) {
	var none T
	value := c.config[section][name]
	if value == nil {
		if len(defaultValue) != 0 {
			return defaultValue[0], nil
		}
		return none, fmt.Errorf("Configuration parameter not found: %s.%s", section, name)
	}
	typedValue, isExpectedType := value.(T)
	if !isExpectedType {
		return none, fmt.Errorf("Configuration parameter is not a %T: %s.%s", none, section, name)
	}
	return typedValue, nil
}

// findTopFolder finds the main folder of the repository.
//
// It is the environment variable `DIR_TOP` if set,
// else the first folder containing `config/paths.yaml`, from the current folder up.
//
// Returns: absolute path of the main folder
func findTopFolder() (string, error) {
	if topFolder := os.Getenv(dirTopVar); topFolder != "" {
		topFolder, err := filepath.Abs(topFolder)
		if err != nil {
			return "", err
		}
		if info, err := os.Stat(topFolder); err != nil || !info.IsDir() {
			return "", fmt.Errorf("Folder not found: %s", topFolder)
		}
		return topFolder, nil
	}
	folder, err := os.Getwd()
	if err != nil {
		return "", err
	}
	for {
		if info, err := os.Stat(filepath.Join(folder, pathsFileRel)); err == nil && !info.IsDir() {
			return folder, nil
		}
		parent := filepath.Dir(folder)
		if parent == folder {
			return "", fmt.Errorf("Main folder not found: run from inside the repository, or set %s", dirTopVar)
		}
		folder = parent
	}
}

// loadYAML reads a YAML file.
//
// Parameters:
//   - path: path of the YAML file
//   - content: pointer to the variable that receives the content of the file
func loadYAML(path string, content any) error {
	data, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	return yaml.Unmarshal(data, content)
}

// URLPort gets the port of a URL.
//
// Parameters:
//   - u: URL
//   - defaultPort: port if the URL has no port
//
// Returns: port
func URLPort(u *url.URL, defaultPort int) (int, error) {
	if u.Port() == "" {
		return defaultPort, nil
	}
	return strconv.Atoi(u.Port())
}

// MaskSecrets hides secrets in text for logs, unless configured to show them.
//
// Parameters:
//   - text: text that may contain secrets
//
// Returns: text with hidden secrets
func MaskSecrets(text string) string {
	if showSecrets {
		return text
	}
	return secretsRegex.ReplaceAllString(text, "${1}${2}${3}${5}${6}***${4}")
}

// LogDump logs a named value: objects are displayed in JSON, and secrets are hidden.
//
// Parameters:
//   - name: name of the value
//   - value: value to log: a string, or an object displayed in JSON
//   - level: log level, debug by default
func LogDump(name string, value any, level ...slog.Level) {
	logLevel := slog.LevelDebug
	if len(level) != 0 {
		logLevel = level[0]
	}
	if !slog.Default().Enabled(context.Background(), logLevel) {
		return
	}
	text, isString := value.(string)
	if !isString {
		data, err := json.Marshal(value)
		if err != nil {
			data = []byte(err.Error())
		}
		text = string(data)
	}
	slog.Log(context.Background(), logLevel, fmt.Sprintf("%s: %s", name, MaskSecrets(text)))
}

// BasicAuthorization creates the value of an HTTP Basic Authorization header.
//
// Parameters:
//   - username: user name
//   - password: password
//
// Returns: header value: `Basic <base64>`
func BasicAuthorization(username, password string) string {
	return "Basic " + base64.StdEncoding.EncodeToString([]byte(username+":"+password))
}

// logHandler displays the log level and the message on stderr.
type logHandler struct {
	level slog.Level
}

// Enabled tells if messages of a level are displayed.
func (h logHandler) Enabled(_ context.Context, level slog.Level) bool {
	return level >= h.level
}

// Handle displays a message.
func (h logHandler) Handle(_ context.Context, record slog.Record) error {
	levelName := record.Level.String()
	if record.Level == slog.LevelWarn {
		levelName = "WARNING"
	}
	_, err := fmt.Fprintf(os.Stderr, "%-8s %s\n", levelName, record.Message)
	return err
}

// WithAttrs is not used: the samples log messages without attributes.
func (h logHandler) WithAttrs([]slog.Attr) slog.Handler { return h }

// WithGroup is not used: the samples log messages without attributes.
func (h logHandler) WithGroup(string) slog.Handler { return h }
