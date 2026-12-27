//! HSTS: download a file with SSH credentials.
//!
//! The file is a parameter of the configuration file. The files of the command line are not used.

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

/// Build the transfer spec, and download the file.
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
    let t_spec = json!({
        "direction": "receive",
        "remote_host": server_url.host_str(),
        "ssh_port": server_url.port().unwrap_or(SSH_DEFAULT_PORT),
        "remote_user": config.param("server", "username", None)?,
        "remote_password": config.param("server", "password", None)?,
        // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
        "destination_root": config.log_folder,
        "paths": [{"source": config.param("server", "file_download", None)?}],
    });

    log::info!("Downloading file");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
