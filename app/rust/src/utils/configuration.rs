//! Configuration of the samples: parameters, paths of the project, files to transfer, and logs.

use anyhow::{Context, Result, bail};
use base64::Engine;
use base64::prelude::BASE64_STANDARD;
use log::{Level, LevelFilter};
use regex::Regex;
use serde_json::{Value, json};
use std::env;
use std::fmt::Display;
use std::fs;
use std::io::Write;
use std::path::{Path, PathBuf, absolute};
use std::sync::LazyLock;
use std::sync::atomic::{AtomicBool, Ordering};

/// file with the paths of the project, relative to the main folder
const PATHS_FILE_REL: &str = "config/paths.yaml";
/// extension of the executables on Windows
const EXE_EXTENSION: &str = ".exe";
/// section of the configuration file with the name of the default preset of each product
const DEFAULT_PRESETS_SECTION: &str = "default";
/// special values of `ascli`: `@<type>:<value>`, only the content of a file is supported here
static SPECIAL_VALUE_REGEX: LazyLock<Regex> =
    LazyLock::new(|| Regex::new("^@[a-z0-9]*:").expect("the regular expression is constant and valid"));
const FILE_VALUE_PREFIX: &str = "@file:";
/// environment variable with the main folder of the repository, optional
const DIR_TOP_VAR: &str = "DIR_TOP";
/// end of the names of secrets and personal data (cookie: name and email of the user), case-insensitive
const SECRET_NAMES: &str = "(?:assertion|authorization|api_?key|cookie|passphrase|password|private_key|secret|token)";
/// content of a JSON string, not empty, with escaped characters
const JSON_STRING: &str = r#"(?:[^"\\]|\\.)[^"\\]*(?:\\.[^"\\]*)*"#;
/// secrets in logs: each alternative keeps the text around the secret
static SECRETS_REGEX: LazyLock<Regex> = LazyLock::new(|| {
    let alternatives = [
        // JSON: "password": "<secret>"
        format!(r#"("[^"]*{SECRET_NAMES}"\s*:\s*"){JSON_STRING}"#),
        // JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
        format!(r#"("key"\s*:\s*"[^"]*{SECRET_NAMES}[^"]*"\s*,\s*"value"\s*:\s*"){JSON_STRING}"#),
        // same, in the other order
        format!(r#"("value"\s*:\s*"){JSON_STRING}("\s*,\s*"key"\s*:\s*"[^"]*{SECRET_NAMES}[^"]*")"#),
        // form parameters: client_secret=<secret>&
        format!(r#"({SECRET_NAMES}=)[^&\s"]+"#),
        // XML: <Secret><secret></Secret>
        format!(r"(<\w*{SECRET_NAMES}>)[^<]+"),
    ];
    Regex::new(&format!("(?i){}", alternatives.join("|"))).expect("the regular expression is constant and valid")
});
/// set from the configuration file (misc.show_secrets)
static SHOW_SECRETS: AtomicBool = AtomicBool::new(false);

/// Configuration of the samples.
///
/// It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
/// The configuration file is the one of `ascli`: it has one preset (section) for each server.
pub struct Configuration {
    file_list: Vec<String>,
    top_folder: PathBuf,
    paths: Value,
    defaults: Value,
    config: Value,
    /// folder where the transfer daemon writes its files
    pub log_folder: PathBuf,
}

impl Configuration {
    /// Read the configuration file, and set up logs.
    ///
    /// # Returns
    /// Configuration of the samples, with the files to transfer from the command line
    pub fn new() -> Result<Self> {
        // the first argument is the path of the executable
        Self::with_files(env::args().skip(1).collect())
    }

    /// Read the configuration file, and set up logs.
    ///
    /// # Arguments
    /// * `file_list` - files to transfer
    ///
    /// # Returns
    /// Configuration of the samples
    pub fn with_files(file_list: Vec<String>) -> Result<Self> {
        if file_list.is_empty() {
            bail!("Missing arguments: files to transfer");
        }
        let top_folder = find_top_folder()?;
        let mut configuration = Self {
            file_list,
            paths: read_yaml(&top_folder.join(PATHS_FILE_REL))?,
            top_folder,
            defaults: Value::Null,
            config: Value::Null,
            log_folder: env::temp_dir(),
        };
        configuration.defaults = read_yaml(&configuration.get_path("default_config")?)?;
        configuration.config = read_yaml(&configuration.get_path("main_config")?)?;
        let level = log_level(&configuration.param("misc", "level", None)?)?;
        SHOW_SECRETS.store(
            configuration.param_bool("misc", "show_secrets", None)?,
            Ordering::Relaxed,
        );
        setup_logs(level);
        Ok(configuration)
    }

    /// Get a parameter from the configuration file, else from the default settings of the samples.
    ///
    /// The parameters of a product are in its default preset of `ascli`, else in the section with its name.
    ///
    /// # Arguments
    /// * `section` - product: `server`, `node`, `faspex5`..., or section with settings of the samples
    /// * `name` - name of the parameter, with a dot if it is in a sub-section
    /// * `default` - value if the parameter is not set, else the parameter is mandatory
    ///
    /// # Returns
    /// Value of the parameter
    pub fn param(&self, section: &str, name: &str, default: Option<&str>) -> Result<String> {
        match self.find_param(section, name) {
            Some(Value::String(value)) if SPECIAL_VALUE_REGEX.is_match(value) => {
                let path = value
                    .strip_prefix(FILE_VALUE_PREFIX)
                    .with_context(|| format!("Special value not supported: {section}.{name}"))?;
                read_file(Path::new(path))
            }
            Some(Value::String(value)) => Ok(value.clone()),
            // a text that looks like a number is a number in the file of `ascli`
            Some(value @ (Value::Number(_) | Value::Bool(_))) => Ok(value.to_string()),
            None => default
                .map(str::to_string)
                .with_context(|| format!("Configuration parameter not found: {section}.{name}")),
            _ => bail!("Invalid configuration parameter: {section}.{name}"),
        }
    }

    /// Get a boolean parameter from the configuration file, else from the default settings of the samples.
    ///
    /// The parameters of a product are in its default preset of `ascli`, else in the section with its name.
    ///
    /// # Arguments
    /// * `section` - product: `server`, `node`, `faspex5`..., or section with settings of the samples
    /// * `name` - name of the parameter, with a dot if it is in a sub-section
    /// * `default` - value if the parameter is not set, else the parameter is mandatory
    ///
    /// # Returns
    /// Value of the parameter
    pub fn param_bool(&self, section: &str, name: &str, default: Option<bool>) -> Result<bool> {
        match self.find_param(section, name) {
            Some(Value::Bool(value)) => Ok(*value),
            None => default.with_context(|| format!("Configuration parameter not found: {section}.{name}")),
            _ => bail!("Invalid configuration parameter: {section}.{name}"),
        }
    }

    /// Find the value of a parameter: in the configuration file, else in the default settings of the samples.
    ///
    /// # Arguments
    /// * `section` - product: `server`, `node`, `faspex5`..., or section with settings of the samples
    /// * `name` - name of the parameter, with a dot if it is in a sub-section
    ///
    /// # Returns
    /// Value, or none if not found
    fn find_param(&self, section: &str, name: &str) -> Option<&Value> {
        let preset = self.config[DEFAULT_PRESETS_SECTION][section]
            .as_str()
            .unwrap_or(section);
        find_value(&self.config, preset, name).or_else(|| find_value(&self.defaults, section, name))
    }

    /// Tell if the certificate of the server must be verified: yes, unless the preset has the option `insecure`.
    ///
    /// The name of this option of `ascli` is `insecure` or `tls.insecure`, depending on the version.
    ///
    /// # Arguments
    /// * `section` - product: `node`, `faspex5`...
    ///
    /// # Returns
    /// False for development servers with a self-signed certificate
    pub fn verify(&self, section: &str) -> Result<bool> {
        Ok(!(self.param_bool(section, "insecure", Some(false))?
            || self.param_bool(section, "tls.insecure", Some(false))?))
    }

    /// Get the path of an item of the project, from the paths file.
    ///
    /// On Windows, executables have the extension `.exe`: it is added if needed.
    ///
    /// # Arguments
    /// * `name` - name of the item in the paths file
    ///
    /// # Returns
    /// Absolute path of the item, that must exist
    pub fn get_path(&self, name: &str) -> Result<PathBuf> {
        let relative_path = self.paths[name]
            .as_str()
            .with_context(|| format!("Path not found in {PATHS_FILE_REL}: {name}"))?;
        let item_path = self.top_folder.join(relative_path);
        if item_path.exists() {
            return Ok(item_path);
        }
        let exe_path = self.top_folder.join(format!("{relative_path}{EXE_EXTENSION}"));
        if exe_path.exists() {
            return Ok(exe_path);
        }
        bail!("File not found: {}", item_path.display())
    }

    /// Add the files to transfer, from the command line arguments, to the transfer spec.
    ///
    /// # Arguments
    /// * `t_spec` - transfer spec to modify
    /// * `path` - path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
    pub fn add_sources(&self, t_spec: &mut Value, path: &str) -> Result<()> {
        let invalid_path = || format!("Invalid path in transfer spec: {path}");
        let mut parents: Vec<&str> = path.split('.').collect();
        let last = parents.pop().with_context(invalid_path)?;
        let mut node = t_spec;
        for key in parents {
            node = node.get_mut(key).with_context(invalid_path)?;
        }
        let sources = self.file_list.iter().map(|file| json!({"source": file})).collect();
        node.as_object_mut()
            .with_context(invalid_path)?
            .insert(last.to_string(), sources);
        Ok(())
    }
}

/// Find a value in the content of a configuration file.
///
/// # Arguments
/// * `config` - content of the configuration file
/// * `section` - name of the section
/// * `name` - name of the parameter, with a dot if it is in a sub-section
///
/// # Returns
/// Value, or none if not found
fn find_value<'a>(config: &'a Value, section: &str, name: &str) -> Option<&'a Value> {
    let mut value = config.get(section)?;
    for key in name.split('.') {
        value = value.get(key)?;
    }
    Some(value).filter(|value| !value.is_null())
}

/// Read a text file, for example a private key.
///
/// # Arguments
/// * `path` - path of the file, `~` is the home folder of the user
///
/// # Returns
/// Content of the file
pub fn read_file(path: &Path) -> Result<String> {
    let file_path = match path.strip_prefix("~") {
        Ok(relative_path) => env::home_dir().context("Home folder not found")?.join(relative_path),
        Err(_) => path.to_path_buf(),
    };
    if !file_path.is_file() {
        bail!("File not found: {}", file_path.display());
    }
    fs::read_to_string(&file_path).with_context(|| format!("Failed to read file: {}", file_path.display()))
}

/// Find the main folder of the repository.
///
/// It is the environment variable `DIR_TOP` if set,
/// else the first folder containing `config/paths.yaml`, from the current folder up.
///
/// # Returns
/// Absolute path of the main folder
fn find_top_folder() -> Result<PathBuf> {
    if let Some(top_folder) = env::var_os(DIR_TOP_VAR).filter(|value| !value.is_empty()) {
        let top_folder = absolute(top_folder)?;
        if !top_folder.is_dir() {
            bail!("Folder not found: {}", top_folder.display());
        }
        return Ok(top_folder);
    }
    env::current_dir()?
        .ancestors()
        .find(|folder| folder.join(PATHS_FILE_REL).is_file())
        .map(Path::to_path_buf)
        .with_context(|| format!("Main folder not found: run from inside the repository, or set {DIR_TOP_VAR}"))
}

/// Read a YAML file.
///
/// # Arguments
/// * `path` - path of the file
///
/// # Returns
/// Content of the file
fn read_yaml(path: &Path) -> Result<Value> {
    serde_yaml_ng::from_str(&read_file(path)?).with_context(|| format!("Failed to read file: {}", path.display()))
}

/// Convert the log level of the samples from name to value.
///
/// # Arguments
/// * `level_name` - `debug`, `info`, `warning` or `error`
///
/// # Returns
/// Log level
fn log_level(level_name: &str) -> Result<LevelFilter> {
    match level_name {
        "debug" => Ok(LevelFilter::Debug),
        "info" => Ok(LevelFilter::Info),
        "warning" => Ok(LevelFilter::Warn),
        "error" => Ok(LevelFilter::Error),
        _ => bail!("Invalid log level: {level_name}"),
    }
}

/// Set up logs, on `stderr`: does nothing if already done.
///
/// # Arguments
/// * `level` - log level
fn setup_logs(level: LevelFilter) {
    let _ = env_logger::Builder::new()
        .filter_level(level)
        // `Rest` already logs the HTTP requests
        .filter_module("reqwest", LevelFilter::Warn)
        .format(|stream, record| {
            let level_name = match record.level() {
                Level::Warn => "WARNING",
                level => level.as_str(),
            };
            writeln!(stream, "{level_name:<8} {}", record.args())
        })
        .try_init();
}

/// Hide secrets in text for logs, unless configured to show them.
///
/// # Arguments
/// * `text` - text that may contain secrets
///
/// # Returns
/// Text with hidden secrets
pub fn mask_secrets(text: &str) -> String {
    if SHOW_SECRETS.load(Ordering::Relaxed) {
        return text.to_string();
    }
    SECRETS_REGEX
        .replace_all(text, "${1}${2}${3}${5}${6}***${4}")
        .into_owned()
}

/// Log a named value: objects are displayed in JSON, and secrets are hidden.
///
/// # Arguments
/// * `name` - name of the value
/// * `value` - value to log: a string, or an object displayed in JSON
/// * `level` - log level, typically debug
pub fn log_dump(name: &str, value: impl Display, level: Level) {
    if log::log_enabled!(level) {
        log::log!(level, "{name}: {}", mask_secrets(&value.to_string()));
    }
}

/// Create the value of an HTTP Basic Authorization header.
///
/// # Arguments
/// * `username` - user name
/// * `password` - password
///
/// # Returns
/// Header value: `Basic <base64>`
pub fn basic_authorization(username: &str, password: &str) -> String {
    format!("Basic {}", BASE64_STANDARD.encode(format!("{username}:{password}")))
}
