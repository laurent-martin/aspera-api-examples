//! Faspex: download the files of the last package received.
//!
//! To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
//! The files of the command line are not used.

use anyhow::{Context, Result, bail};
use samples::utils::configuration::Configuration;
use samples::utils::rest::{AuthData, Rest};
use samples::utils::transfer_client::TransferClient;
use serde_json::json;
use std::time::{Duration, Instant};
use tokio::time::sleep;

/// paths below the URL of Faspex
const FASPEX_API_PATH: &str = "/api/v5";
const FASPEX_TOKEN_PATH: &str = "/auth/token";
/// status of a package that will never be available
const PACKAGE_FAILED: [&str; 5] = [
    "failed",
    "file_processing_failed",
    "file_processing_timed_out",
    "incorrect_transfer_spec",
    "deleted",
];
/// max wait time for the package
const PACKAGE_TIMEOUT: Duration = Duration::from_secs(300);
/// time between two checks of the package
const POLL_INTERVAL: Duration = Duration::from_secs(5);

/// Wait until the files of a package are available.
///
/// # Arguments
/// * `faspex_api` - REST client of Faspex
/// * `package_id` - identifier of the package
async fn wait_package(faspex_api: &Rest, package_id: &str) -> Result<()> {
    let deadline = Instant::now() + PACKAGE_TIMEOUT;
    loop {
        let package = faspex_api.read(&format!("packages/{package_id}"), &[]).await?;
        let status = package["status"].as_str().context("No package status in response")?;
        log::info!("Package: {status}");
        if status == "completed" {
            return Ok(());
        }
        if PACKAGE_FAILED.contains(&status) {
            bail!("Package not available: {status}");
        }
        if Instant::now() > deadline {
            bail!("Package not available after {} s", PACKAGE_TIMEOUT.as_secs());
        }
        sleep(POLL_INTERVAL).await;
    }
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

/// Find the last package, get its transfer spec, and download the files.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `transfer_client` - transfer client
async fn run(config: &Configuration, transfer_client: &mut TransferClient<'_>) -> Result<()> {
    let faspex_url = config.param("faspex5", "url", None)?;
    let mut faspex_api = Rest::new(&format!("{faspex_url}{FASPEX_API_PATH}"))?;
    faspex_api.set_verify(config.verify("faspex5")?)?;
    faspex_api.set_auth_bearer(AuthData {
        token_url: format!("{faspex_url}{FASPEX_TOKEN_PATH}"),
        private_key: config.param("faspex5", "private_key", None)?,
        client_id: config.param("faspex5", "client_id", None)?,
        client_secret: config.param("faspex5", "client_secret", None)?,
        iss: config.param("faspex5", "client_id", None)?,
        // for Faspex, the audience is also the client ID
        aud: config.param("faspex5", "client_id", None)?,
        // `user:` asks for a token of this user
        sub: format!("user:{}", config.param("faspex5", "username", None)?),
        org: None,
    })?;
    faspex_api.set_default_scope(None).await?;

    // the inbox has the packages received by the user, the last one first
    log::info!("Getting last package");
    let inbox = faspex_api.read("inbox/packages", &[("limit", "1")]).await?;
    let package_id = inbox["packages"][0]["id"].as_str().context("No package received")?;

    // after the upload, Faspex processes the package: this can take one minute
    log::info!("Waiting for package");
    wait_package(&faspex_api, package_id).await?;

    // no list of files in the request: all files of the package
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    log::info!("Getting transfer spec");
    let mut t_spec = faspex_api
        .create(
            &format!("packages/{package_id}/transfer_spec/download"),
            &json!({}),
            &[("transfer_type", "connect"), ("type", "received")],
        )
        .await?;
    // not used by the Transfer Daemon
    if let Some(fields) = t_spec.as_object_mut() {
        fields.shift_remove("authentication");
    }
    // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    t_spec["destination_root"] = json!(config.log_folder);

    log::info!("Downloading files");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
