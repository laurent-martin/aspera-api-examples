//! Faspex: send a package with local files to myself.

use anyhow::{Context, Result};
use samples::utils::configuration::Configuration;
use samples::utils::rest::{AuthData, Rest};
use samples::utils::transfer_client::TransferClient;
use serde_json::json;

/// paths below the URL of Faspex
const FASPEX_API_PATH: &str = "/api/v5";
const FASPEX_TOKEN_PATH: &str = "/auth/token";
const PACKAGE_NAME: &str = "Sample package";
/// number of parallel transfer sessions (typically, 1)
const TRANSFER_SESSIONS: u32 = 1;
/// files of at least this size, in bytes, are split between sessions
const MULTI_SESSION_THRESHOLD: u32 = 500000;

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;
    let mut transfer_client = TransferClient::new(&config)?;
    let result = run(&config, &mut transfer_client).await;
    // always stop the daemon, also on error
    transfer_client.shutdown().await;
    result
}

/// Create the package, get its transfer spec, and upload the files.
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

    // this allocates a folder for the package on the storage
    // the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
    log::info!("Creating package");
    let package_info = faspex_api
        .create(
            "packages",
            &json!({
                "title": PACKAGE_NAME,
                "recipients": [{"name": config.param("faspex5", "username", None)?}],
            }),
            &[],
        )
        .await?;
    let package_id = package_info["id"]
        .as_str()
        .context("No package identifier in response")?;

    log::info!("Getting transfer spec");
    // the list of files is needed twice: here by Faspex, and below, in the transfer spec, by the Transfer Daemon
    let mut upload_request = json!({});
    config.add_sources(&mut upload_request, "paths")?;
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    let mut t_spec = faspex_api
        .create(
            &format!("packages/{package_id}/transfer_spec/upload"),
            &upload_request,
            &[("transfer_type", "connect")],
        )
        .await?;
    // not used by the Transfer Daemon
    if let Some(fields) = t_spec.as_object_mut() {
        fields.shift_remove("authentication");
    }
    if TRANSFER_SESSIONS != 1 {
        t_spec["multi_session"] = json!(TRANSFER_SESSIONS);
        t_spec["multi_session_threshold"] = json!(MULTI_SESSION_THRESHOLD);
    }
    config.add_sources(&mut t_spec, "paths")?;

    log::info!("Uploading files");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
