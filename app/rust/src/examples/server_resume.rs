//! HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
//!
//! The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
//! The file is a parameter of the configuration file. The files of the command line are not used.

use anyhow::{Context, Result, bail};
use samples::transferd::transfer_service_client::TransferServiceClient;
use samples::transferd::{StopTransferRequest, TransferConfig, TransferRequest, TransferStatus, TransferType};
use samples::utils::configuration::Configuration;
use samples::utils::transfer_client::{TransferClient, check_status};
use serde_json::{Value, json};
use std::time::{SystemTime, UNIX_EPOCH};
use tonic::transport::Channel;
use url::Url;

/// port of SSH on an HSTS, if not specified in the URL
const SSH_DEFAULT_PORT: u16 = 33001;
/// low rate, to have the time to stop the transfer
const TARGET_RATE_KBPS: u32 = 10000;
/// the first transfer is stopped after this number of bytes
const STOP_AFTER_BYTES: i64 = 5000000;

/// Start a transfer, display its progress, and wait for its end.
///
/// # Arguments
/// * `service` - client of the daemon API
/// * `t_spec` - transfer spec
/// * `stop_after` - stop the transfer after this number of bytes, or none
async fn download(service: &mut TransferServiceClient<Channel>, t_spec: &Value, stop_after: Option<i64>) -> Result<()> {
    let request = TransferRequest {
        transfer_type: TransferType::FileRegular.into(),
        config: Some(TransferConfig::default()),
        transfer_spec: t_spec.to_string(),
    };
    let mut stopping = false;
    // the daemon sends an event on each change, until the end of the transfer
    let mut events = service.start_transfer_with_monitor(request).await?.into_inner();
    while let Some(event) = events.message().await? {
        let status = event.status();
        let transferred = event.transfer_info.as_ref().map_or(0, |info| info.bytes_transferred);
        log::info!("Transfer: {} {transferred} bytes", status.as_str_name());
        if status == TransferStatus::Completed {
            return Ok(());
        }
        if stopping && status == TransferStatus::Canceled {
            return Ok(());
        }
        check_status(&event)?;
        if !stopping && stop_after.is_some_and(|limit| transferred >= limit) {
            log::info!("Stopping transfer");
            service
                .stop_transfer(StopTransferRequest {
                    transfer_id: vec![event.transfer_id],
                    ..Default::default()
                })
                .await?;
            stopping = true;
        }
    }
    bail!("Transfer monitoring ended before transfer completion")
}

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;
    let mut transfer_client = TransferClient::new(&config)?;
    let result = run(&config, &mut transfer_client).await;
    // always stop the daemon, also on error
    transfer_client.shutdown().await;
    result
}

/// Build the transfer spec, start the download, stop it, and resume it.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `transfer_client` - transfer client
async fn run(config: &Configuration, transfer_client: &mut TransferClient<'_>) -> Result<()> {
    let server_url = Url::parse(&config.param("server", "url", None)?)?;
    if server_url.scheme() != "ssh" {
        bail!("Expecting SSH URL: {server_url}");
    }

    let timestamp = SystemTime::now().duration_since(UNIX_EPOCH)?.as_secs();
    // `direction` is relative to the client: `send` is an upload, `receive` is a download
    let t_spec = json!({
        "direction": "receive",
        "remote_host": server_url.host_str(),
        "ssh_port": server_url.port().unwrap_or(SSH_DEFAULT_PORT),
        "remote_user": config.param("server", "username", None)?,
        "remote_password": config.param("server", "password", None)?,
        // new folder on this computer: the file must not already exist
        "destination_root": config.log_folder.join(format!("server_resume_{timestamp}")),
        "create_dir": true,
        "paths": [{"source": config.param("server", "file_download", None)?}],
        "target_rate_kbps": TARGET_RATE_KBPS,
        // resume: keep the part of the file already received, after a quick check of its content
        "resume_policy": "sparse_checksum",
    });

    transfer_client.startup().await?;
    let service = transfer_client
        .transfer_service
        .as_mut()
        .context("Not connected to daemon")?;

    log::info!("Downloading file");
    download(service, &t_spec, Some(STOP_AFTER_BYTES)).await?;

    // same transfer spec: the file continues from a point just before the stop, not from the start
    log::info!("Resuming download");
    download(service, &t_spec, None).await
}
