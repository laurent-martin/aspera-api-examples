//! Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.

use crate::transferd::transfer_service_client::TransferServiceClient;
use crate::transferd::{
    InstanceInfoRequest, TransferConfig, TransferRequest, TransferResponse, TransferStatus, TransferType,
};
use crate::utils::configuration::{Configuration, log_dump, mask_secrets};
use anyhow::{Context, Result, anyhow, bail};
use log::Level::Debug;
use serde_json::{Value, json};
use std::fs::{self, DirBuilder, File};
use std::io;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};
use tokio::net::TcpStream;
use tokio::process::{Child, Command};
use tokio::time::{sleep, timeout};
use tonic::Status;
use tonic::transport::Channel;
use url::Url;
use uuid::Uuid;

const ASCP_LOG_FILE: &str = "aspera-scp-transfer.log";
/// default port of transferd if not specified in URL
const TRANSFERD_DEFAULT_PORT: u16 = 55002;
/// max wait time for the daemon to write its port file
const STARTUP_TIMEOUT: Duration = Duration::from_secs(10);
/// max wait time for the connection to the daemon
const CONNECT_TIMEOUT: Duration = Duration::from_secs(5);
/// max wait time for the daemon to stop gracefully
const SHUTDOWN_TIMEOUT: Duration = Duration::from_secs(10);
/// time between two checks of the port file, or of the connection
const POLL_INTERVAL: Duration = Duration::from_millis(200);
/// extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
const PORT_FILE_EXTENSION: &str = ".optport";

/// Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
pub struct TransferClient<'a> {
    config: &'a Configuration,
    server_address: String,
    /// port 0: the daemon chooses a free port
    configured_port: u16,
    server_port: u16,
    daemon_process: Option<Child>,
    /// client of the daemon API, once started: to call it directly
    pub transfer_service: Option<TransferServiceClient<Channel>>,
    daemon_name: String,
    /// folder of the configuration, output and logs of the daemon: a new one for each start
    daemon_folder: PathBuf,
    daemon_log: PathBuf,
    /// `runtime_dir` of the daemon, where it writes its port file: only with port 0
    runtime_dir: Option<PathBuf>,
}

impl<'a> TransferClient<'a> {
    /// Create a transfer client.
    ///
    /// # Arguments
    /// * `config` - configuration of the samples
    ///
    /// # Returns
    /// Transfer client
    pub fn new(config: &'a Configuration) -> Result<Self> {
        let daemon_url = config.param("trsdk", "url", None)?;
        let invalid_url = || format!("Invalid URL: {daemon_url}");
        let url = Url::parse(&daemon_url).with_context(invalid_url)?;
        let configured_port = url.port().unwrap_or(TRANSFERD_DEFAULT_PORT);
        let daemon_path = config.get_path("sdk_daemon")?;
        Ok(Self {
            config,
            server_address: url.host_str().with_context(invalid_url)?.to_string(),
            configured_port,
            server_port: configured_port,
            daemon_process: None,
            transfer_service: None,
            daemon_name: daemon_path.file_name().unwrap_or_default().display().to_string(),
            daemon_folder: PathBuf::new(),
            daemon_log: PathBuf::new(),
            runtime_dir: None,
        })
    }

    /// Create the configuration file of the daemon.
    ///
    /// See: <https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File>
    ///
    /// # Arguments
    /// * `conf_file` - path of the configuration file
    fn create_config_file(&self, conf_file: &Path) -> Result<()> {
        let mut config_info = json!({
            "address": self.server_address,
            "port": self.configured_port,
            "log_directory": self.daemon_folder,
            "log_level": self.config.param("trsdk", "level", None)?,
            "fasp_runtime": {
                "use_embedded": true,
                "log": {
                    "dir": self.daemon_folder,
                    "level": ascp_level(&self.config.param("trsdk", "ascp_level", None)?)?,
                },
            },
        });
        if let Some(runtime_dir) = &self.runtime_dir {
            config_info["runtime_dir"] = json!(runtime_dir);
        }
        fs::write(conf_file, config_info.to_string())?;
        Ok(())
    }

    /// Return an error if a server already listens on the port: the client would use that one.
    async fn check_port_free(&self) -> Result<()> {
        let address = format!("{}:{}", self.server_address, self.server_port);
        // the connection, if any, is closed at once
        if let Ok(Ok(_)) = timeout(CONNECT_TIMEOUT, TcpStream::connect(&address)).await {
            bail!("Port already used: {address}");
        }
        // nothing listens on this port
        Ok(())
    }

    /// Start the daemon, with its configuration, output and logs in a new folder of the log folder.
    async fn start_daemon(&mut self) -> Result<()> {
        if self.configured_port != 0 {
            self.check_port_free().await?;
        }
        // samples run at the same time do not share files
        let folder_name = format!("{}.{}", self.daemon_name, Uuid::new_v4());
        self.daemon_folder = self.config.log_folder.join(folder_name);
        create_private_folder(&self.daemon_folder)?;
        let daemon_file = |extension| self.daemon_folder.join(format!("{}.{extension}", self.daemon_name));
        let conf_file = daemon_file("conf");
        let out_file = daemon_file("out");
        let err_file = daemon_file("err");
        self.daemon_log = daemon_file("log");
        if self.configured_port == 0 {
            // the daemon writes its port file in this folder: of this daemon only, readable only by the user
            let runtime_dir = self.daemon_folder.join("run");
            create_private_folder(&runtime_dir)?;
            self.runtime_dir = Some(runtime_dir);
        }
        let daemon_path = self.config.get_path("sdk_daemon")?;
        log_dump(
            "Daemon command",
            format!("{} --config {}", daemon_path.display(), conf_file.display()),
            Debug,
        );
        log_dump("Daemon out", out_file.display(), Debug);
        log_dump("Daemon err", err_file.display(), Debug);
        log_dump("Daemon log", self.daemon_log.display(), Debug);
        log_dump("Ascp log", self.daemon_folder.join(ASCP_LOG_FILE).display(), Debug);
        self.create_config_file(&conf_file)?;
        log::info!("Starting daemon");
        let daemon_process = Command::new(daemon_path)
            .arg("--config")
            .arg(conf_file)
            .stdout(File::create(out_file)?)
            .stderr(File::create(err_file)?)
            // if `shutdown` is not called (panic): do not leave the daemon running
            .kill_on_drop(true)
            .spawn()
            .map_err(|e| anyhow!("Failed to start daemon: {e}"))?;
        self.daemon_process = Some(daemon_process);
        self.wait_daemon_listening().await
    }

    /// Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
    ///
    /// With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
    /// This requires transferd 1.1.7 or later.
    async fn wait_daemon_listening(&mut self) -> Result<()> {
        // fixed port: readiness is checked on connection
        let Some(runtime_dir) = self.runtime_dir.clone() else {
            return Ok(());
        };
        let deadline = Instant::now() + STARTUP_TIMEOUT;
        loop {
            self.check_daemon_running()?;
            if let Some(port) = read_port_file(&runtime_dir)? {
                self.server_port = port;
                return Ok(());
            }
            if Instant::now() > deadline {
                bail!(
                    "Port file not found in {}: transferd 1.1.7 or later is required",
                    runtime_dir.display()
                );
            }
            sleep(POLL_INTERVAL).await;
        }
    }

    /// Return an error if the daemon exited.
    fn check_daemon_running(&mut self) -> Result<()> {
        if let Some(process) = &mut self.daemon_process
            && let Some(status) = process.try_wait()?
        {
            self.daemon_process = None;
            bail!(
                "Daemon exited with code {}, see log: {}",
                status.code().unwrap_or(-1),
                self.daemon_log.display()
            );
        }
        Ok(())
    }

    /// Connect to the daemon, and check that it answers.
    async fn connect_to_daemon(&mut self) -> Result<()> {
        let channel_address = format!("{}:{}", self.server_address, self.server_port);
        let connection = timeout(CONNECT_TIMEOUT, wait_for_service(&channel_address)).await;
        // with a fixed port, another daemon may already use the port: then ours exited
        self.check_daemon_running()?;
        let service = connection.with_context(|| format!("Failed to connect to daemon: {channel_address}"))?;
        self.transfer_service = Some(service);
        log::info!("Connected to daemon: {channel_address}");
        Ok(())
    }

    /// Start the daemon and connect to it, if not already done.
    pub async fn startup(&mut self) -> Result<()> {
        if self.transfer_service.is_some() {
            return Ok(());
        }
        let mut result = self.start_daemon().await;
        if result.is_ok() {
            result = self.connect_to_daemon().await;
        }
        if result.is_err() {
            // do not leave the daemon running
            self.shutdown().await;
        }
        result
    }

    /// Stop the daemon, if it was started, and delete its `runtime_dir`.
    ///
    /// A killed daemon does not delete its port file.
    pub async fn shutdown(&mut self) {
        self.transfer_service = None;
        if let Some(process) = self.daemon_process.take() {
            log::info!("Stopping daemon");
            // not returned: this would hide the error that ended the sample
            if let Err(e) = stop_process(process).await {
                log::warn!("Failed to stop daemon: {e}");
            }
        }
        if let Some(runtime_dir) = self.runtime_dir.take() {
            let _ = fs::remove_dir_all(runtime_dir);
        }
    }

    /// Start the daemon if needed, start a transfer, and wait for its end.
    ///
    /// # Arguments
    /// * `transfer_spec` - transfer spec
    pub async fn start_transfer_and_wait(&mut self, transfer_spec: &Value) -> Result<()> {
        self.startup().await?;
        let service = self.transfer_service.as_mut().context("Not connected to daemon")?;
        log_dump("Transfer spec", transfer_spec, Debug);
        let transfer_request = TransferRequest {
            transfer_type: TransferType::FileRegular.into(),
            config: Some(TransferConfig::default()),
            transfer_spec: transfer_spec.to_string(),
        };
        // start the transfer: the daemon sends an event on each change, until the end of the transfer
        // dropping the stream on return stops monitoring, if the stream is still open
        let mut events = service
            .start_transfer_with_monitor(transfer_request)
            .await
            .map_err(monitoring_error)?
            .into_inner();
        while let Some(event) = events.message().await.map_err(monitoring_error)? {
            let status = event.status();
            log_status(
                status,
                event.transfer_info.as_ref().map_or(0, |info| info.average_rate_kbps),
            );
            check_status(&event)?;
            if status == TransferStatus::Completed {
                return Ok(());
            }
        }
        bail!("Transfer monitoring ended before transfer completion")
    }
}

/// Create a folder readable only by the user, where the OS supports it.
///
/// # Arguments
/// * `folder` - path of the folder
fn create_private_folder(folder: &Path) -> io::Result<()> {
    let mut builder = DirBuilder::new();
    #[cfg(unix)]
    std::os::unix::fs::DirBuilderExt::mode(&mut builder, 0o700);
    builder.create(folder)
}

/// Connect to the daemon, and retry until it answers.
///
/// # Arguments
/// * `channel_address` - address and port of the daemon
///
/// # Returns
/// Client of the daemon API
async fn wait_for_service(channel_address: &str) -> TransferServiceClient<Channel> {
    loop {
        if let Ok(mut service) = TransferServiceClient::connect(format!("http://{channel_address}")).await
            && service.get_info(InstanceInfoRequest {}).await.is_ok()
        {
            return service;
        }
        sleep(POLL_INTERVAL).await;
    }
}

/// Create the error of a failed gRPC call during a transfer.
///
/// # Arguments
/// * `status` - status of the gRPC call
///
/// # Returns
/// Error
fn monitoring_error(status: Status) -> anyhow::Error {
    anyhow!("Transfer monitoring failed: {}", status.message())
}

/// Return an error if the transfer status is failed, canceled or unknown.
///
/// # Arguments
/// * `event` - event of the transfer
pub fn check_status(event: &TransferResponse) -> Result<()> {
    match event.status() {
        TransferStatus::Failed | TransferStatus::Canceled => {
            bail!("Transfer failed: {}", error_description(event))
        }
        TransferStatus::UnknownStatus => bail!("Transfer status unknown: {}", error_description(event)),
        _ => Ok(()),
    }
}

/// Stop the daemon: send SIGINT, and kill it if it does not stop in time.
///
/// transferd stops cleanly on SIGINT (not on SIGTERM).
/// Windows has no SIGINT for child processes: the process is terminated.
///
/// # Arguments
/// * `process` - daemon process
async fn stop_process(mut process: Child) -> Result<()> {
    #[cfg(unix)]
    if let Some(pid) = process.id() {
        use nix::sys::signal::{Signal, kill};
        kill(nix::unistd::Pid::from_raw(pid.try_into()?), Signal::SIGINT)?;
    }
    #[cfg(not(unix))]
    process.start_kill()?;
    if timeout(SHUTDOWN_TIMEOUT, process.wait()).await.is_err() {
        log::warn!("Daemon did not stop, killing it");
        process.kill().await?;
    }
    Ok(())
}

/// Log the transfer status, and the rate when running.
///
/// # Arguments
/// * `status` - transfer status
/// * `average_rate_kbps` - average rate in kilobits per second
fn log_status(status: TransferStatus, average_rate_kbps: i64) {
    let rate = if status == TransferStatus::Running {
        format!(" {:.1} Mbps", average_rate_kbps as f64 / 1000.0)
    } else {
        String::new()
    };
    log::info!("Transfer: {}{rate}", status.as_str_name());
}

/// Get the first non-empty error description in an event.
///
/// `error` is empty on session errors: the cause is in session or transfer information.
/// Secrets are hidden: the error of an invalid transfer spec contains the transfer spec.
///
/// # Arguments
/// * `event` - event of the transfer
///
/// # Returns
/// Error description, or `unknown error`
fn error_description(event: &TransferResponse) -> String {
    let texts = [
        event.error.as_ref().map(|error| &error.description),
        event.session_info.as_ref().map(|info| &info.error_desc),
        event.transfer_info.as_ref().map(|info| &info.error_description),
    ];
    let description = texts
        .into_iter()
        .flatten()
        .map(|text| text.trim())
        .find(|text| !text.is_empty())
        .unwrap_or("unknown error");
    mask_secrets(description)
}

/// Get the transfer spec from the response of the Node API (`upload_setup`), and return an error on failure.
///
/// The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
///
/// # Arguments
/// * `response_data` - response data, for a single transfer request
///
/// # Returns
/// Transfer spec
pub fn transfer_spec_from_setup(response_data: &Value) -> Result<Value> {
    // the value of a missing key is null
    let result = &response_data["transfer_specs"][0];
    for error in [&response_data["error"], &result["error"]] {
        if !error.is_null() {
            bail!(
                "Node API error: {}",
                error["user_message"].as_str().unwrap_or("unknown error")
            );
        }
    }
    let mut transfer_spec = result
        .get("transfer_spec")
        .cloned()
        .context("No transfer spec in Node API response")?;
    // fingerprint of the SSH host key of the server:
    // the name is different in the Transfer Daemon, which ignores `sshfp`
    if let Some(fields) = transfer_spec.as_object_mut()
        && let Some(Value::String(fingerprint)) = fields.shift_remove("sshfp")
        && !fingerprint.is_empty()
    {
        fields.insert("ssh_fingerprint".to_string(), fingerprint.into());
    }
    Ok(transfer_spec)
}

/// Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
///
/// The daemon creates the file, then writes the port: an empty file is not ready yet.
///
/// # Arguments
/// * `runtime_dir` - `runtime_dir` of the daemon
///
/// # Returns
/// Port, or none if not written (yet)
pub fn read_port_file(runtime_dir: &Path) -> Result<Option<u16>> {
    let mut port_files = Vec::new();
    for entry in fs::read_dir(runtime_dir)? {
        let path = entry?.path();
        if path.to_string_lossy().ends_with(PORT_FILE_EXTENSION) {
            port_files.push(path);
        }
    }
    let port_file = match port_files.as_slice() {
        [] => return Ok(None),
        [port_file] => port_file,
        _ => bail!("Several port files in {}", runtime_dir.display()),
    };
    let content = fs::read_to_string(port_file)?;
    if content.is_empty() {
        return Ok(None);
    }
    match content.parse() {
        Ok(port) if content.bytes().all(|byte| byte.is_ascii_digit()) => Ok(Some(port)),
        _ => bail!("No port in file {}", port_file.display()),
    }
}

/// Convert the log level of ascp from name to number.
///
/// # Arguments
/// * `level` - `info`, `debug` or `trace`
///
/// # Returns
/// 0, 1 or 2
pub fn ascp_level(level: &str) -> Result<u8> {
    match level {
        "info" => Ok(0),
        "debug" => Ok(1),
        "trace" => Ok(2),
        _ => bail!("Invalid ascp level: {level}"),
    }
}
