//! HSTS with the Node API: upload files with a transfer spec V2.
//!
//! The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.

use anyhow::Result;
use samples::utils::configuration::{Configuration, basic_authorization};
use samples::utils::transfer_client::TransferClient;
use serde_json::json;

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
    let mut t_spec = json!({
        "direction": "send",
        "session_initiation": {
            "node_api": {
                "url": config.param("node", "url", None)?,
                "headers": [
                    {
                        "key": "Authorization",
                        "value": basic_authorization(
                            &config.param("node", "username", None)?,
                            &config.param("node", "password", None)?,
                        ),
                    }
                ],
            },
        },
        "assets": {
            "destination_root": config.param("node", "folder_upload", None)?,
        },
    });
    config.add_sources(&mut t_spec, "assets.paths")?;

    log::info!("Uploading files");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
