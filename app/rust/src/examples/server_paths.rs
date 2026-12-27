//! HSTS: upload files with SSH credentials, and control the folders and the names at destination.

use anyhow::{Context, Result, bail};
use samples::utils::configuration::Configuration;
use samples::utils::transfer_client::TransferClient;
use serde_json::json;
use std::path::Path;
use url::Url;

/// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT: u16 = 33001;

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;
    let mut transfer_client = TransferClient::new(&config)?;
    let result = run(&config, &mut transfer_client).await;
    // always stop the daemon, also on error
    transfer_client.shutdown().await;
    result
}

/// Build the transfer spec, and upload the files twice.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `transfer_client` - transfer client
async fn run(config: &Configuration, transfer_client: &mut TransferClient<'_>) -> Result<()> {
    let server_url = Url::parse(&config.param("server", "url", None)?)?;
    if server_url.scheme() != "ssh" {
        bail!("Expecting SSH URL: {server_url}");
    }

    let upload_folder = config.param("server", "folder_upload", None)?;
    // part common to the transfers
    let mut t_spec = json!({
        "direction": "send",
        "remote_host": server_url.host_str(),
        "ssh_port": server_url.port().unwrap_or(SSH_DEFAULT_PORT),
        "remote_user": config.param("server", "username", None)?,
        "remote_password": config.param("server", "password", None)?,
        // optional: metadata of the application, kept with the transfer
        "tags": {"sample": {"name": "server_paths"}},
    });

    // by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
    // `create_dir`: `destination_root` is always a folder, created if it does not exist
    log::info!("Uploading files to new folder");
    t_spec["destination_root"] = json!(format!("{upload_folder}/new_folder"));
    t_spec["create_dir"] = json!(true);
    config.add_sources(&mut t_spec, "paths")?;
    transfer_client.start_transfer_and_wait(&t_spec).await?;

    // `destination`: path of the file at destination, relative to `destination_root`
    log::info!("Uploading files with new names");
    t_spec["destination_root"] = json!(upload_folder);
    let fields = t_spec.as_object_mut().context("The transfer spec is not an object")?;
    fields.shift_remove("create_dir");
    let paths = t_spec["paths"].as_array_mut().context("No paths in transfer spec")?;
    for path in paths {
        let source = path["source"].as_str().context("No source in path")?;
        let file_name = Path::new(source)
            .file_name()
            .with_context(|| format!("Invalid path: {source}"))?;
        path["destination"] = json!(format!("sub_folder/new_{}", file_name.display()));
    }
    transfer_client.start_transfer_and_wait(&t_spec).await
}
