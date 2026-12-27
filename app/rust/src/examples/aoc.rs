//! Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace.

use anyhow::{Context, Result, bail};
use base64::Engine;
use base64::prelude::BASE64_STANDARD;
use samples::utils::configuration::Configuration;
use samples::utils::rest::{AuthData, Rest};
use samples::utils::transfer_client::TransferClient;
use serde_json::{Value, json};
use url::Url;

/// API of AoC: <https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22>
const AOC_API_URL: &str = "https://api.ibmaspera.com/api/v1";
const AOC_TOKEN_AUDIENCE: &str = "https://api.asperafiles.com/api/v1/oauth2/token";
const PACKAGE_NAME: &str = "Sample package";
/// number of parallel transfer sessions (typically, 1)
const TRANSFER_SESSIONS: u32 = 1;
/// files of at least this size, in bytes, are split between sessions
const MULTI_SESSION_THRESHOLD: u32 = 500000;

/// Find a resource of AoC by its name.
///
/// # Arguments
/// * `aoc_api` - REST client of AoC
/// * `endpoint` - type of resource: `workspaces`, `dropboxes`...
/// * `name` - name of the resource
/// * `query` - additional query parameters, or empty
///
/// # Returns
/// Information about the resource
async fn lookup_by_name(aoc_api: &Rest, endpoint: &str, name: &str, query: &[(&str, &str)]) -> Result<Value> {
    // `name` is the exact name: `q` would also find the names that contain this text
    let response = aoc_api.read(endpoint, &[query, &[("name", name)]].concat()).await?;
    let resources = response.as_array().context("No list in response")?;
    let [resource] = resources.as_slice() else {
        bail!("Found {} {endpoint} for {name}", resources.len());
    };
    Ok(resource.clone())
}

/// Generate the transfer cookie of AoC, that identifies the application and the user.
///
/// It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
///
/// # Arguments
/// * `app` - AoC application, e.g. `packages`
/// * `user_name` - name of the user
/// * `user_id` - identifier of the user: email
///
/// # Returns
/// Cookie
fn generate_cookie(app: &str, user_name: &str, user_id: &str) -> String {
    let encoded = [app, user_name, user_id].map(|value| BASE64_STANDARD.encode(value));
    format!("aspera.aoc:{}", encoded.join(":"))
}

/// Get a string field of a resource of AoC.
///
/// # Arguments
/// * `resource` - information about the resource
/// * `name` - name of the field
///
/// # Returns
/// Value of the field
fn field<'a>(resource: &'a Value, name: &str) -> Result<&'a str> {
    resource[name]
        .as_str()
        .with_context(|| format!("Field not found in response: {name}"))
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

/// Create the package, build its transfer spec, and upload the files.
///
/// # Arguments
/// * `config` - configuration of the samples
/// * `transfer_client` - transfer client
async fn run(config: &Configuration, transfer_client: &mut TransferClient<'_>) -> Result<()> {
    // URL of the organization: https://<ORG>.ibmaspera.com
    let aoc_url = Url::parse(&config.param("aoc", "url", None)?)?;
    let organization = aoc_url
        .host_str()
        .and_then(|host| host.split('.').next())
        .context("No host in the URL of the organization")?;
    let mut aoc_api = Rest::new(AOC_API_URL)?;
    aoc_api.set_auth_bearer(AuthData {
        token_url: format!("{AOC_API_URL}/oauth2/{organization}/token"),
        private_key: config.param("aoc", "private_key", None)?,
        client_id: config.param("aoc", "client_id", None)?,
        client_secret: config.param("aoc", "client_secret", None)?,
        iss: config.param("aoc", "client_id", None)?,
        aud: AOC_TOKEN_AUDIENCE.to_string(),
        sub: config.param("aoc", "username", None)?,
        org: Some(organization.to_string()),
    })?;
    aoc_api.set_default_scope(Some("user:all")).await?;

    log::info!("Getting user information");
    let user_info = aoc_api.read("self", &[]).await?;

    log::info!("Getting workspace");
    let workspace_info = lookup_by_name(&aoc_api, "workspaces", &config.param("aoc", "workspace", None)?, &[]).await?;
    let workspace_id = field(&workspace_info, "id")?;

    // a shared inbox is a `dropbox` in the API
    log::info!("Getting shared inbox");
    let dropbox_info = lookup_by_name(
        &aoc_api,
        "dropboxes",
        &config.param("aoc", "shared_inbox", None)?,
        &[("current_workspace_id", workspace_id)],
    )
    .await?;

    // this allocates a folder for the package on the storage
    log::info!("Creating package");
    let package_info = aoc_api
        .create(
            "packages",
            &json!({
                "workspace_id": workspace_id,
                "recipients": [{"id": dropbox_info["id"], "type": "dropbox"}],
                "name": PACKAGE_NAME,
                "note": "My package note",
                // these two parameters can also be set later, with PUT packages/<id>
                "sent": true,
                "transfers_expected": TRANSFER_SESSIONS,
            }),
            &[],
        )
        .await?;

    // the node is the HSTS of the package
    log::info!("Getting node information");
    let node_info = aoc_api
        .read(&format!("nodes/{}", field(&package_info, "node_id")?), &[])
        .await?;
    let access_key = field(&node_info, "access_key")?;

    // AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
    // tags of the transfer spec:
    // - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
    // - `app`, `files`: mandatory, AoC links the transfer to the package
    // - `usage_id`: optional, the node counts the transferred bytes per usage ID
    // - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
    // for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
    log::info!("Getting transfer spec");
    let mut t_spec = json!({
        "direction": "send",
        "remote_host": node_info["host"],
        // always `xfer` for AoC: the token gives the rights
        "remote_user": "xfer",
        // default ports of HSTS: the AoC API does not give the ports of the node
        "ssh_port": 33001,
        "fasp_port": 33001,
        "token": aoc_api.bearer_authorization(Some(&format!("node.{access_key}:user:all"))).await?,
        "cookie": generate_cookie("packages", field(&user_info, "name")?, field(&user_info, "email")?),
        // the destination is a folder: create it if it does not exist
        "create_dir": true,
        // 100 Mbps: adapt it to your network
        "target_rate_kbps": 100000,
        "tags": {
            "aspera": {
                "app": "packages",
                "files": {
                    "node_id": node_info["id"],
                    "package_id": package_info["id"],
                    "package_name": package_info["name"],
                    "package_operation": "upload",
                    "files_transfer_action": "upload_package",
                    "workspace_name": workspace_info["name"],
                    "workspace_id": workspace_id,
                },
                "node": {
                    "access_key": access_key,
                    "file_id": package_info["contents_file_id"],
                },
                "usage_id": format!("aspera.files.workspace.{workspace_id}"),
                "xfer_retry": 3600,
            },
        },
    });
    if TRANSFER_SESSIONS != 1 {
        t_spec["multi_session"] = json!(TRANSFER_SESSIONS);
        t_spec["multi_session_threshold"] = json!(MULTI_SESSION_THRESHOLD);
    }
    config.add_sources(&mut t_spec, "paths")?;

    log::info!("Uploading files");
    transfer_client.start_transfer_and_wait(&t_spec).await
}
