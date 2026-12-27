//! Unit tests of the helper functions, with the data shared by all languages: app/test.

use anyhow::Result;
use samples::utils::configuration::{Configuration, basic_authorization, mask_secrets, read_file};
use samples::utils::server::AsCmd;
use samples::utils::transfer_client::{ascp_level, read_port_file, transfer_spec_from_setup};
use serde_json::{Value, json};
use std::path::Path;
use std::sync::LazyLock;
use std::{env, fs};

/// data of the tests, in the main folder of the tests: `DIR_TOP`
static VECTORS: LazyLock<Value> = LazyLock::new(|| {
    let dir_top = env::var("DIR_TOP").expect("DIR_TOP is set by `make test`");
    let content = fs::read_to_string(Path::new(&dir_top).join("vectors.json")).unwrap();
    serde_json::from_str(&content).unwrap()
});

/// Get the test data of a function.
///
/// # Arguments
/// * `name` - name of the function
///
/// # Returns
/// Test data
fn vectors(name: &str) -> &'static Vec<Value> {
    VECTORS[name].as_array().unwrap()
}

/// Get a string of the test data.
///
/// # Arguments
/// * `vector` - test data
/// * `name` - name of the field
///
/// # Returns
/// Value of the field
fn text<'a>(vector: &'a Value, name: &str) -> &'a str {
    vector[name].as_str().unwrap()
}

/// Create a configuration with the configuration file of the tests.
///
/// # Arguments
/// * `files` - files to transfer
///
/// # Returns
/// Configuration
fn configuration(files: &[&str]) -> Result<Configuration> {
    Configuration::with_files(files.iter().map(|file| file.to_string()).collect())
}

/// Check the result or the error of a function.
///
/// # Arguments
/// * `vector` - test data with `expected` or `error`: start of the error message
/// * `result` - result of the function
fn check(vector: &Value, result: Result<Value>) {
    match (vector["error"].as_str(), result) {
        (Some(expected), Err(error)) => assert!(error.to_string().starts_with(expected), "{vector}: {error}"),
        (Some(_), Ok(value)) => panic!("{vector}: error expected, got {value}"),
        (None, result) => assert_eq!(result.unwrap(), vector["expected"], "{vector}"),
    }
}

#[test]
fn test_mask_secrets() {
    for vector in vectors("mask_secrets") {
        check(vector, Ok(json!(mask_secrets(text(vector, "input")))));
    }
}

#[test]
fn test_mask_secrets_long() {
    let secret = "x\\\"".repeat(100_000);
    let masked = mask_secrets(&format!(r#"{{"token": "{secret}", "next": "{secret}"}}"#));
    assert_eq!(masked, format!(r#"{{"token": "***", "next": "{secret}"}}"#));
}

#[test]
fn test_basic_authorization() {
    for vector in vectors("basic_authorization") {
        let result = basic_authorization(text(vector, "username"), text(vector, "password"));
        check(vector, Ok(json!(result)));
    }
}

#[test]
fn test_missing_arguments() {
    let error = configuration(&[]).err().unwrap();
    assert_eq!(error.to_string(), "Missing arguments: files to transfer");
}

#[test]
fn test_add_sources() {
    for vector in vectors("add_sources") {
        let files: Vec<&str> = vector["files"]
            .as_array()
            .unwrap()
            .iter()
            .filter_map(Value::as_str)
            .collect();
        let mut t_spec = vector["t_spec"].clone();
        let result = configuration(&files)
            .unwrap()
            .add_sources(&mut t_spec, text(vector, "path"));
        check(vector, result.map(|()| t_spec));
    }
}

#[test]
fn test_param() {
    let config = configuration(&["file"]).unwrap();
    for vector in vectors("param") {
        let result = config.param(
            text(vector, "section"),
            text(vector, "name"),
            vector["default"].as_str(),
        );
        check(vector, result.map(Value::from));
    }
    for vector in vectors("param_bool") {
        let result = config.param_bool(
            text(vector, "section"),
            text(vector, "name"),
            vector["default"].as_bool(),
        );
        check(vector, result.map(Value::from));
    }
}

#[test]
fn test_param_number_as_text() {
    let config = configuration(&["file"]).unwrap();
    assert_eq!(config.param("section", "number", None).unwrap(), "10");
}

#[test]
fn test_verify() {
    let config = configuration(&["file"]).unwrap();
    for vector in vectors("verify") {
        check(vector, config.verify(text(vector, "section")).map(Value::from));
    }
}

#[test]
fn test_read_file() {
    let config = configuration(&["file"]).unwrap();
    for vector in vectors("read_file") {
        let content = read_file(&config.get_path(text(vector, "path_name")).unwrap()).unwrap();
        assert!(content.starts_with(text(vector, "expected_start")), "{vector}");
    }
}

#[test]
fn test_get_path() {
    let config = configuration(&["file"]).unwrap();
    for vector in vectors("get_path") {
        let result = config.get_path(text(vector, "name"));
        if let Some(expected_end) = vector["expected_end"].as_str() {
            assert!(result.unwrap().ends_with(expected_end), "{vector}");
        } else {
            check(vector, result.map(|path| json!(path)));
        }
    }
}

#[test]
fn test_ascp_level() {
    for vector in vectors("ascp_level") {
        check(vector, ascp_level(text(vector, "level")).map(Value::from));
    }
}

#[test]
fn test_read_port_file() {
    for (index, vector) in vectors("read_port_file").iter().enumerate() {
        let folder = env::temp_dir().join(format!("test_read_port_file.{}.{index}", std::process::id()));
        fs::create_dir(&folder).unwrap();
        for (name, content) in vector["files"].as_object().unwrap() {
            fs::write(folder.join(name), content.as_str().unwrap()).unwrap();
        }
        let result = read_port_file(&folder);
        fs::remove_dir_all(&folder).unwrap();
        check(vector, result.map(Value::from));
    }
}

#[test]
fn test_transfer_spec_from_setup() {
    for vector in vectors("transfer_spec_from_setup") {
        check(vector, transfer_spec_from_setup(&vector["response"]));
    }
}

#[test]
fn test_unsupported_ascmd_version() {
    let error = AsCmd::local(3).err().unwrap();
    assert_eq!(error.to_string(), "Unsupported ascmd version: 3");
}
