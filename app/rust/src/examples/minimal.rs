//! HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
//!
//! Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
//! The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.

use anyhow::{Result, bail};
use samples::transferd::transfer_service_client::TransferServiceClient;
use samples::transferd::{TransferConfig, TransferRequest, TransferStatus, TransferType};
use samples::utils::configuration::{Configuration, mask_secrets};
use serde_json::{Value, json};
use std::env;
use std::fs::File;
use std::path::Path;
use std::time::Duration;
use tokio::process::{Child, Command};
use tokio::time::{sleep, timeout};
use tonic::transport::Channel;
use url::Url;

/// address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
const DAEMON_ADDRESS: &str = "127.0.0.1:55002";
/// max wait time for the connection to the daemon
const CONNECT_TIMEOUT: Duration = Duration::from_secs(10);
/// time between two attempts to connect to the daemon
const POLL_INTERVAL: Duration = Duration::from_millis(200);

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;

    // 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
    //    In production, the daemon can also run as a service, started separately.
    let daemon_out = env::temp_dir().join("transferd_minimal.out");
    let out = File::create(&daemon_out)?;
    log::info!("Starting daemon");
    let mut daemon = Command::new(config.get_path("sdk_daemon")?)
        .stdout(out.try_clone()?)
        .stderr(out)
        .kill_on_drop(true)
        .spawn()?;

    // steps 2 to 4: an error is returned after the stop of the daemon
    let result = transfer(&config, &daemon_out).await;

    // 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
    log::info!("Stopping daemon");
    interrupt(&mut daemon)?;
    daemon.wait().await?;
    result
}

/// Connect to the daemon, start the transfer, and follow it until its end.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `daemon_out` - output file of the daemon
async fn transfer(config: &Configuration, daemon_out: &Path) -> Result<()> {
    // 2. Connect to the gRPC API of the daemon
    let Ok(mut client) = timeout(CONNECT_TIMEOUT, connect_when_ready()).await else {
        bail!(
            "Failed to connect to daemon: {DAEMON_ADDRESS}, see: {}",
            daemon_out.display()
        );
    };
    log::info!("Connected to daemon: {DAEMON_ADDRESS}");

    // 3. Build the transfer spec: upload (send) with SSH credentials
    let server_url = Url::parse(&config.param("server", "url", None)?)?;
    // files to transfer: arguments of the command line
    let paths: Value = env::args().skip(1).map(|file| json!({"source": file})).collect();
    let t_spec = json!({
        "direction": "send",
        "remote_host": server_url.host_str(),
        "ssh_port": server_url.port(),
        "remote_user": config.param("server", "username", None)?,
        "remote_password": config.param("server", "password", None)?,
        "destination_root": config.param("server", "folder_upload", None)?,
        "paths": paths,
    });

    // 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
    log::info!("Uploading files");
    let mut events = client
        .start_transfer_with_monitor(TransferRequest {
            transfer_type: TransferType::FileRegular.into(),
            config: Some(TransferConfig::default()),
            transfer_spec: t_spec.to_string(),
        })
        .await?
        .into_inner();
    while let Some(event) = events.message().await? {
        let status = event.status();
        let transfer_info = event.transfer_info.unwrap_or_default();
        log::info!(
            "Transfer: {} {} bytes",
            status.as_str_name(),
            transfer_info.bytes_transferred
        );
        match status {
            TransferStatus::Completed => return Ok(()),
            TransferStatus::Failed | TransferStatus::Canceled | TransferStatus::UnknownStatus => {
                // the cause of an error is in error, or else in transferInfo
                let cause = event
                    .error
                    .map(|error| error.description)
                    .filter(|text| !text.is_empty())
                    .unwrap_or(transfer_info.error_description);
                bail!("Transfer failed: {}", mask_secrets(&cause));
            }
            _ => {}
        }
    }
    // the stream ended before the end of the transfer
    bail!("Transfer monitoring ended before transfer completion")
}

/// Connect to the daemon: retry until it listens.
///
/// # Returns
/// Client of the daemon API
async fn connect_when_ready() -> TransferServiceClient<Channel> {
    loop {
        match TransferServiceClient::connect(format!("http://{DAEMON_ADDRESS}")).await {
            Ok(client) => return client,
            Err(_) => sleep(POLL_INTERVAL).await,
        }
    }
}

/// Send SIGINT to the daemon.
///
/// # Arguments
/// * `daemon` - daemon process
#[cfg(unix)]
fn interrupt(daemon: &mut Child) -> Result<()> {
    use nix::sys::signal::{Signal, kill};
    use nix::unistd::Pid;
    // no identifier: the daemon already exited
    if let Some(pid) = daemon.id() {
        kill(Pid::from_raw(pid.try_into()?), Signal::SIGINT)?;
    }
    Ok(())
}

/// Terminate the daemon.
///
/// # Arguments
/// * `daemon` - daemon process
#[cfg(not(unix))]
fn interrupt(daemon: &mut Child) -> Result<()> {
    Ok(daemon.start_kill()?)
}
