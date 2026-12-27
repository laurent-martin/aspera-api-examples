//! Faspex: download the files of the last package received.
//!
//! To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
//! The files of the command line are not used.

use anyhow::{Context, Result};
use samples::utils::configuration::Configuration;
use samples::utils::rest::{AuthData, Rest};
use samples::utils::transfer_client::TransferClient;
use serde_json::json;

/// paths below the URL of Faspex
const FASPEX_API_PATH: &str = "/api/v5";
const FASPEX_TOKEN_PATH: &str = "/auth/token";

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
    faspex_api.set_verify(config.param_bool("faspex5", "verify", Some(true))?)?;
    faspex_api.set_auth_bearer(AuthData {
        token_url: format!("{faspex_url}{FASPEX_TOKEN_PATH}"),
        key_pem_path: config.param("faspex5", "private_key", None)?,
        client_id: config.param("faspex5", "client_id", None)?,
        client_secret: config.param("faspex5", "client_secret", None)?,
        iss: config.param("faspex5", "client_id", None)?,
        aud: config.param("faspex5", "client_id", None)?,
        sub: format!("user:{}", config.param("faspex5", "username", None)?),
        org: None,
    })?;
    faspex_api.set_default_scope(None).await?;

    // the inbox has the packages received by the user, the last one first
    log::info!("Getting last package");
    let inbox = faspex_api
        .read("inbox/packages", &[("status", "completed"), ("limit", "1")])
        .await?;
    let package_id = inbox["packages"][0]["id"].as_str().context("No package received")?;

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
