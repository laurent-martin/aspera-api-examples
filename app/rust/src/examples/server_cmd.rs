//! HSTS: execute file operations with ascmd: on this computer, then on the server, through SSH, with a transfer user.
//!
//! The files of the command line are not used.

use anyhow::{Context, Result, bail};
use log::Level::Info;
use samples::utils::configuration::{Configuration, log_dump};
use samples::utils::server::AsCmd;
use serde_json::json;
use url::Url;

/// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT: u16 = 33001;
/// versions of the protocol of ascmd: both are supported, locally and on the server
const LOCAL_PROTOCOL: u32 = 1;
const REMOTE_PROTOCOL: u32 = 2;

/// Execute file operations with ascmd.
///
/// # Arguments
/// * `ascmd` - ascmd client
/// * `file` - path of an existing file
/// * `folder` - path of a folder, where files are created and deleted
fn execute_commands(ascmd: &mut AsCmd, file: &str, folder: &str) -> Result<()> {
    let copied_file = format!("{folder}/copied_file");
    let moved_file = format!("{folder}/moved_file");
    let new_folder = format!("{folder}/new_folder");

    log_dump("Server information", json!(ascmd.info()?), Info);
    log_dump("Disk space", json!(ascmd.df()?), Info);
    log_dump("File information", json!(ascmd.ls(file)?), Info);
    log_dump("File size", json!(ascmd.du(file)?), Info);
    log_dump("File MD5", ascmd.md5sum(file)?, Info);
    log::info!("Files in folder: {}", ascmd.ls(folder)?.len());

    ascmd.cp(file, &copied_file)?;
    log::info!("File copied");
    ascmd.mv(&copied_file, &moved_file)?;
    log::info!("File moved");
    ascmd.rm(&moved_file)?;
    log::info!("File deleted");
    ascmd.mkdir(&new_folder)?;
    log::info!("Folder created");
    ascmd.rm(&new_folder)?;
    log::info!("Folder deleted");
    Ok(())
}

/// Execute file operations with ascmd on this computer.
///
/// # Arguments
/// * `config` - configuration of the samples
fn execute_local(config: &Configuration) -> Result<()> {
    let file = config.param("local", "file", None)?;
    let folder = config.param("local", "folder", None)?;
    log::info!("Starting local ascmd");
    let mut ascmd = AsCmd::local(LOCAL_PROTOCOL)?;
    let result = execute_commands(&mut ascmd, &file, &folder);
    // always terminate ascmd, also on error
    ascmd.terminate();
    result
}

/// Execute file operations with ascmd on the server.
///
/// # Arguments
/// * `config` - configuration of the samples
fn execute_remote(config: &Configuration) -> Result<()> {
    let server_url = Url::parse(&config.param("server", "url", None)?)?;
    if server_url.scheme() != "ssh" {
        bail!("Expecting SSH URL: {server_url}");
    }
    let username = config.param("server", "username", None)?;
    let password = config.param("server", "password", None)?;
    let file = config.param("server", "file_download", None)?;
    let folder = config.param("server", "folder_upload", None)?;
    log::info!("Starting remote ascmd");
    let mut ascmd = AsCmd::remote(
        server_url.host_str().context("No host in SSH URL")?,
        server_url.port().unwrap_or(SSH_DEFAULT_PORT),
        &username,
        &password,
        REMOTE_PROTOCOL,
    )?;
    let result = execute_commands(&mut ascmd, &file, &folder);
    // always terminate ascmd, also on error
    ascmd.terminate();
    result
}

fn main() -> Result<()> {
    let config = Configuration::new()?;
    execute_local(&config)?;
    execute_remote(&config)
}
