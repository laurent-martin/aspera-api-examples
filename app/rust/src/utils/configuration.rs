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
/// environment variable with the main folder of the repository, optional
const DIR_TOP_VAR: &str = "DIR_TOP";
/// end of the names of secrets, case-insensitive
const SECRET_NAMES: &str = "(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)";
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
pub struct Configuration {
    file_list: Vec<String>,
    top_folder: PathBuf,
    paths: Value,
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
            config: Value::Null,
            log_folder: env::temp_dir(),
        };
        configuration.config = read_yaml(&configuration.get_path("main_config")?)?;
        let level = log_level(&configuration.param("misc", "level", Some("info"))?)?;
        SHOW_SECRETS.store(
            configuration.param_bool("misc", "show_secrets", Some(false))?,
            Ordering::Relaxed,
        );
        setup_logs(level);
        Ok(configuration)
    }

    /// Get a parameter from the configuration file.
    ///
    /// # Arguments
    /// * `section` - section in the configuration file
    /// * `name` - name of the parameter in the section
    /// * `default` - value if the parameter is not set, else the parameter is mandatory
    ///
    /// # Returns
    /// Value of the parameter
    pub fn param(&self, section: &str, name: &str, default: Option<&str>) -> Result<String> {
        match &self.config[section][name] {
            Value::String(value) => Ok(value.clone()),
            Value::Null => default
                .map(str::to_string)
                .with_context(|| format!("Configuration parameter not found: {section}.{name}")),
            _ => bail!("Invalid configuration parameter: {section}.{name}"),
        }
    }

    /// Get a boolean parameter from the configuration file.
    ///
    /// # Arguments
    /// * `section` - section in the configuration file
    /// * `name` - name of the parameter in the section
    /// * `default` - value if the parameter is not set, else the parameter is mandatory
    ///
    /// # Returns
    /// Value of the parameter
    pub fn param_bool(&self, section: &str, name: &str, default: Option<bool>) -> Result<bool> {
        match &self.config[section][name] {
            Value::Bool(value) => Ok(*value),
            Value::Null => default.with_context(|| format!("Configuration parameter not found: {section}.{name}")),
            _ => bail!("Invalid configuration parameter: {section}.{name}"),
        }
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
    let invalid_file = || format!("Failed to read file: {}", path.display());
    let content = fs::read_to_string(path).with_context(invalid_file)?;
    serde_yaml_ng::from_str(&content).with_context(invalid_file)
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
