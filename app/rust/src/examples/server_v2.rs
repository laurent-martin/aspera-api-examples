//! HSTS: upload files with SSH credentials, and a transfer spec V2.

use anyhow::{Result, bail};
use samples::utils::configuration::Configuration;
use samples::utils::transfer_client::TransferClient;
use serde_json::json;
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

/// Build the transfer spec, and upload the files.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `transfer_client` - transfer client
async fn run(config: &Configuration, transfer_client: &mut TransferClient<'_>) -> Result<()> {
    let server_url = Url::parse(&config.param("server", "url", None)?)?;
    if server_url.scheme() != "ssh" {
        bail!("Expecting SSH URL: {server_url}");
    }

    // `direction` is relative to the client: `send` is an upload, `receive` is a download
    let mut t_spec = json!({
        // optional: title of the transfer
        "title": "Sample transfer",
        "direction": "send",
        "remote_host": server_url.host_str(),
        "session_initiation": {
            "ssh": {
                "ssh_port": server_url.port().unwrap_or(SSH_DEFAULT_PORT),
                "remote_user": config.param("server", "username", None)?,
                "remote_password": config.param("server", "password", None)?,
            },
        },
        // optional: cipher of the transfer
        "security": {"cipher": "aes-256"},
        "assets": {
            "destination_root": config.param("server", "folder_upload", None)?,
        },
    });
    config.add_sources(&mut t_spec, "assets.paths")?;

    log::info!("Uploading files");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
