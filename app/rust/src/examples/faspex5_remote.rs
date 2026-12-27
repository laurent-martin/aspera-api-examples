//! Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
//!
//! The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
//! The files of the command line are not used.

use anyhow::{Context, Result, bail};
use samples::utils::configuration::Configuration;
use samples::utils::rest::{AuthData, Rest};
use serde_json::{Value, json};
use std::time::{Duration, Instant};
use tokio::time::sleep;

/// paths below the URL of Faspex
const FASPEX_API_PATH: &str = "/api/v5";
const FASPEX_TOKEN_PATH: &str = "/auth/token";
const PACKAGE_NAME: &str = "Sample package (remote files)";
/// max wait time for the remote transfer
const REMOTE_TRANSFER_TIMEOUT: Duration = Duration::from_secs(600);
/// time between two checks of the remote transfer
const POLL_INTERVAL: Duration = Duration::from_secs(1);

/// Find a recipient by its name, with an exact match.
///
/// # Arguments
/// * `faspex_api` - REST client of Faspex
/// * `name` - name of the recipient
/// * `recipient_type` - type of the recipient: `user`, `shared_inbox`, `workgroup`, `distribution_list`...
///
/// # Returns
/// Recipient of a package: `name` and `recipient_type`
async fn lookup_recipient(faspex_api: &Rest, name: &str, recipient_type: &str) -> Result<Value> {
    // the query `q` also matches parts of names: keep exact matches (case-insensitive)
    let query = [("context", "packages"), ("type[]", recipient_type), ("q", name)];
    let response = faspex_api.read("contacts", &query).await?;
    let contacts = response["contacts"].as_array().context("No contacts in response")?;
    let matches: Vec<&Value> = contacts
        .iter()
        .filter(|contact| {
            contact["name"]
                .as_str()
                .is_some_and(|contact_name| contact_name.to_lowercase() == name.to_lowercase())
        })
        .collect();
    let [contact] = matches.as_slice() else {
        bail!("Found {} recipients of type {recipient_type} for {name}", matches.len());
    };
    Ok(json!({"name": contact["name"], "recipient_type": contact["type"]}))
}

/// Find a shared folder by its name, with an exact match.
///
/// # Arguments
/// * `faspex_api` - REST client of Faspex
/// * `name` - name of the shared folder
///
/// # Returns
/// Identifier of the shared folder
async fn lookup_shared_folder(faspex_api: &Rest, name: &str) -> Result<Value> {
    let response = faspex_api.read("shared_folders", &[]).await?;
    let shared_folders = response["shared_folders"]
        .as_array()
        .context("No shared folders in response")?;
    let matches: Vec<&Value> = shared_folders.iter().filter(|folder| folder["name"] == name).collect();
    let [folder] = matches.as_slice() else {
        bail!("Found {} shared folders for {name}", matches.len());
    };
    Ok(folder["id"].clone())
}

/// Wait for the end of the remote transfer of a package.
///
/// # Arguments
/// * `faspex_api` - REST client of Faspex
/// * `package_id` - identifier of the package
async fn wait_remote_transfer(faspex_api: &Rest, package_id: &str) -> Result<()> {
    let deadline = Instant::now() + REMOTE_TRANSFER_TIMEOUT;
    loop {
        let details = faspex_api
            .read(&format!("packages/{package_id}/upload_details"), &[])
            .await?;
        let status = details["upload_status"]
            .as_str()
            .context("No upload status in response")?;
        log::info!("Remote transfer: {status}");
        match status {
            "completed" => return Ok(()),
            "failed" => bail!("Remote transfer failed"),
            _ => {}
        }
        if Instant::now() > deadline {
            bail!(
                "Remote transfer not completed after {} s",
                REMOTE_TRANSFER_TIMEOUT.as_secs()
            );
        }
        sleep(POLL_INTERVAL).await;
    }
}

#[tokio::main]
async fn main() -> Result<()> {
    let config = Configuration::new()?;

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

    log::info!("Getting recipient");
    let recipient = lookup_recipient(
        &faspex_api,
        &config.param("faspex5", "shared_inbox", None)?,
        "shared_inbox",
    )
    .await?;

    log::info!("Getting shared folder");
    let folder_id = lookup_shared_folder(&faspex_api, &config.param("faspex5", "shared_folder_name", None)?).await?;

    // this allocates a folder for the package on the storage
    log::info!("Creating package");
    let package_info = faspex_api
        .create(
            "packages",
            &json!({
                "title": PACKAGE_NAME,
                "recipients": [recipient],
            }),
            &[],
        )
        .await?;
    let package_id = package_info["id"]
        .as_str()
        .context("No package identifier in response")?;

    // the server transfers the file from the shared folder to the folder of the package
    log::info!("Starting remote transfer");
    faspex_api
        .create(
            &format!("packages/{package_id}/remote_transfer"),
            &json!({
                "shared_folder_id": folder_id,
                "paths": [config.param("faspex5", "shared_folder_file", None)?],
            }),
            &[],
        )
        .await?;
    wait_remote_transfer(&faspex_api, package_id).await
}
