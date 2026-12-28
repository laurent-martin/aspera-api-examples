//! HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
//!
//! Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
//! The class Configuration only reads the parameters of the test environment: replace config.param(...) with your values.

use anyhow::{Context, Result, bail};
use samples::transferd::transfer_service_client::TransferServiceClient;
use samples::transferd::{TransferConfig, TransferRequest, TransferStatus, TransferType};
use samples::utils::configuration::{Configuration, mask_secrets};
use serde_json::{Value, json};
use std::env;
use std::fs::{self, DirBuilder, File};
use std::path::Path;
use std::time::{Duration, Instant};
use tokio::process::{Child, Command};
use tokio::time::sleep;
use url::Url;
use uuid::Uuid;

/// address where the daemon listens: only this computer can connect
const DAEMON_ADDRESS: &str = "127.0.0.1";
/// max wait time for the start of the daemon
const STARTUP_TIMEOUT: Duration = Duration::from_secs(10);
/// time between two checks of the start of the daemon
const POLL_INTERVAL: Duration = Duration::from_millis(100);

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;

    // 1. Start the Transfer Daemon, with its configuration and output in a new folder.
    //    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
    //    In production, the daemon can also run as a service, started separately, with a fixed port.
    let daemon_folder = env::temp_dir().join(format!("transferd.{}", Uuid::new_v4()));
    let mut builder = DirBuilder::new();
    #[cfg(unix)]
    std::os::unix::fs::DirBuilderExt::mode(&mut builder, 0o700);
    builder.create(&daemon_folder)?;
    let daemon_conf = daemon_folder.join("transferd.conf");
    let daemon_out = daemon_folder.join("transferd.out");
    let daemon_config = json!({"address": DAEMON_ADDRESS, "port": 0, "runtime_dir": daemon_folder});
    fs::write(&daemon_conf, daemon_config.to_string())?;
    let out = File::create(&daemon_out)?;
    log::info!("Starting daemon");
    let mut daemon = Command::new(config.get_path("sdk_daemon")?)
        .arg("--config")
        .arg(daemon_conf)
        .stdout(out.try_clone()?)
        .stderr(out)
        .kill_on_drop(true)
        .spawn()?;

    // steps 2 to 4: an error is returned after the stop of the daemon
    let result = transfer(&config, &mut daemon, &daemon_folder, &daemon_out).await;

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
/// * `daemon` - daemon process
/// * `daemon_folder` - `runtime_dir` of the daemon
/// * `daemon_out` - output file of the daemon
async fn transfer(config: &Configuration, daemon: &mut Child, daemon_folder: &Path, daemon_out: &Path) -> Result<()> {
    // 2. Connect to the gRPC API of the daemon.
    //    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
    //    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
    let deadline = Instant::now() + STARTUP_TIMEOUT;
    let port_file = loop {
        let port_file = fs::read_dir(daemon_folder)?
            .filter_map(|entry| entry.ok().map(|entry| entry.file_name().display().to_string()))
            .find(|name| name.ends_with(".optport"));
        if let Some(port_file) = port_file {
            break port_file;
        }
        if daemon.try_wait()?.is_some() || Instant::now() > deadline {
            bail!("Failed to start daemon, see: {}", daemon_out.display());
        }
        sleep(POLL_INTERVAL).await;
    };
    let daemon_port = port_file
        .rsplit('.')
        .nth(1)
        .context("No port in the name of the port file")?;
    log::info!("Connecting to daemon: {DAEMON_ADDRESS}:{daemon_port}");
    let mut client = TransferServiceClient::connect(format!("http://{DAEMON_ADDRESS}:{daemon_port}")).await?;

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
