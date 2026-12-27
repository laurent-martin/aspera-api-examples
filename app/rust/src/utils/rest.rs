//! Simple REST client.

use crate::utils::configuration::{basic_authorization, log_dump, mask_secrets};
use anyhow::{Context, Result, bail};
use jsonwebtoken::{Algorithm, EncodingKey, Header};
use log::Level::Debug;
use reqwest::{Client, Method, RequestBuilder};
use serde_json::{Value, json};
use std::collections::HashMap;
use std::fs;
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use uuid::Uuid;

/// go back in time, to accept a clock difference between client and server
const JWT_CLIENT_SERVER_OFFSET_SEC: u64 = 60;
/// validity of the JWT
const JWT_VALIDITY_SEC: u64 = 600;
const MIME_JSON: &str = "application/json";
const GRANT_TYPE_JWT: &str = "urn:ietf:params:oauth:grant-type:jwt-bearer";
/// max wait time for a response of the server
const HTTP_TIMEOUT: Duration = Duration::from_secs(60);

/// Parameters of OAuth 2 Bearer authentication, with a JWT signed with a private key.
///
/// All are mandatory, except `org`.
pub struct AuthData {
    pub token_url: String,
    pub key_pem_path: String,
    pub client_id: String,
    pub client_secret: String,
    pub iss: String,
    pub aud: String,
    pub sub: String,
    pub org: Option<String>,
}

/// Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
pub struct Rest {
    base_url: String,
    auth_data: Option<AuthData>,
    headers: HashMap<String, String>,
    client: Client,
}

impl Rest {
    /// Create a REST client.
    ///
    /// # Arguments
    /// * `base_url` - base URL of the API
    ///
    /// # Returns
    /// REST client
    pub fn new(base_url: &str) -> Result<Self> {
        Ok(Self {
            base_url: base_url.to_string(),
            auth_data: None,
            // headers added later have priority
            headers: HashMap::from([("Accept".to_string(), MIME_JSON.to_string())]),
            client: http_client(true)?,
        })
    }

    /// Enable or disable the verification of the server certificate.
    ///
    /// # Arguments
    /// * `verify` - false for development servers with a self-signed certificate
    pub fn set_verify(&mut self, verify: bool) -> Result<()> {
        self.client = http_client(verify)?;
        Ok(())
    }

    /// Add headers to all subsequent requests.
    ///
    /// # Arguments
    /// * `headers` - header names and values
    pub fn add_headers(&mut self, headers: &[(&str, &str)]) {
        for (name, value) in headers {
            self.headers.insert(name.to_string(), value.to_string());
        }
    }

    /// Use Basic authentication.
    ///
    /// # Arguments
    /// * `username` - user name
    /// * `password` - password
    pub fn set_auth_basic(&mut self, username: &str, password: &str) {
        self.add_headers(&[("Authorization", &basic_authorization(username, password))]);
    }

    /// Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
    ///
    /// # Arguments
    /// * `auth_data` - `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
    pub fn set_auth_bearer(&mut self, auth_data: AuthData) -> Result<()> {
        let mandatory = [
            ("token_url", &auth_data.token_url),
            ("key_pem_path", &auth_data.key_pem_path),
            ("client_id", &auth_data.client_id),
            ("client_secret", &auth_data.client_secret),
            ("iss", &auth_data.iss),
            ("aud", &auth_data.aud),
            ("sub", &auth_data.sub),
        ];
        let missing_keys: Vec<&str> = mandatory
            .iter()
            .filter(|(_, value)| value.is_empty())
            .map(|(key, _)| *key)
            .collect();
        if !missing_keys.is_empty() {
            bail!("Missing keys in auth data: {}", missing_keys.join(", "));
        }
        self.auth_data = Some(auth_data);
        Ok(())
    }

    /// Generate a bearer token, and use it for all subsequent requests.
    ///
    /// A new token is generated for each execution of the sample.
    /// In real code, the token should be reused until it expires.
    ///
    /// # Arguments
    /// * `scope` - OAuth scope of the token, or none
    pub async fn set_default_scope(&mut self, scope: Option<&str>) -> Result<()> {
        let authorization = self.bearer_authorization(scope).await?;
        self.add_headers(&[("Authorization", &authorization)]);
        Ok(())
    }

    /// Generate a bearer token, with the JWT Bearer grant.
    ///
    /// # Arguments
    /// * `scope` - OAuth scope of the token, or none
    ///
    /// # Returns
    /// Value of the Authorization header: `Bearer <token>`
    pub async fn bearer_authorization(&self, scope: Option<&str>) -> Result<String> {
        let auth_data = self.auth_data.as_ref().context("Auth data not set")?;
        let private_key_pem = fs::read(&auth_data.key_pem_path)
            .with_context(|| format!("Failed to read file: {}", auth_data.key_pem_path))?;
        let now = SystemTime::now().duration_since(UNIX_EPOCH)?.as_secs();
        let mut jwt_payload = json!({
            "iss": auth_data.iss, // issuer
            "sub": auth_data.sub, // subject
            "aud": auth_data.aud, // audience
            "iat": now - JWT_CLIENT_SERVER_OFFSET_SEC, // issued at
            "nbf": now - JWT_CLIENT_SERVER_OFFSET_SEC, // not before
            "exp": now + JWT_VALIDITY_SEC, // expiration
            "jti": Uuid::new_v4().to_string(), // unique identifier
        });
        if let Some(org) = &auth_data.org {
            jwt_payload["org"] = json!(org);
        }
        let assertion = jsonwebtoken::encode(
            &Header::new(Algorithm::RS256),
            &jwt_payload,
            &EncodingKey::from_rsa_pem(&private_key_pem)?,
        )?;
        let mut token_parameters = vec![
            ("client_id", auth_data.client_id.as_str()),
            ("grant_type", GRANT_TYPE_JWT),
            ("assertion", &assertion),
        ];
        if let Some(scope) = scope {
            token_parameters.push(("scope", scope));
        }
        // `form` adds the header Content-Type
        let request = self
            .client
            .post(&auth_data.token_url)
            .header("Accept", MIME_JSON)
            .header(
                "Authorization",
                basic_authorization(&auth_data.client_id, &auth_data.client_secret),
            )
            .form(&token_parameters);
        let response: Value = serde_json::from_str(&send(request).await?)?;
        let access_token = response["access_token"]
            .as_str()
            .context("No access_token in token response")?;
        Ok(format!("Bearer {access_token}"))
    }

    /// Call the API: send a request, and get the response data.
    ///
    /// # Arguments
    /// * `method` - HTTP method
    /// * `endpoint` - path of the endpoint, relative to the base URL
    /// * `body` - request data, sent in JSON, or none
    /// * `query` - query parameters, or empty
    ///
    /// # Returns
    /// Response data, or null if the response is empty
    pub async fn call(
        &self,
        method: Method,
        endpoint: &str,
        body: Option<&Value>,
        query: &[(&str, &str)],
    ) -> Result<Value> {
        let mut request = self
            .client
            .request(method, format!("{}/{endpoint}", self.base_url))
            .query(query);
        for (name, value) in &self.headers {
            request = request.header(name, value);
        }
        if let Some(body) = body {
            // `json` adds the header Content-Type
            request = request.json(body);
        }
        let response = send(request).await?;
        if response.is_empty() {
            return Ok(Value::Null);
        }
        Ok(serde_json::from_str(&response)?)
    }

    /// Create a resource (HTTP POST).
    ///
    /// # Arguments
    /// * `endpoint` - path of the endpoint, relative to the base URL
    /// * `data` - request data, sent in JSON
    /// * `query` - query parameters, or empty
    ///
    /// # Returns
    /// Response data, or null if the response is empty
    pub async fn create(&self, endpoint: &str, data: &Value, query: &[(&str, &str)]) -> Result<Value> {
        self.call(Method::POST, endpoint, Some(data), query).await
    }

    /// Read a resource (HTTP GET).
    ///
    /// # Arguments
    /// * `endpoint` - path of the endpoint, relative to the base URL
    /// * `query` - query parameters, or empty
    ///
    /// # Returns
    /// Response data, or null if the response is empty
    pub async fn read(&self, endpoint: &str, query: &[(&str, &str)]) -> Result<Value> {
        self.call(Method::GET, endpoint, None, query).await
    }

    /// Update a resource (HTTP PUT).
    ///
    /// # Arguments
    /// * `endpoint` - path of the endpoint, relative to the base URL
    /// * `data` - request data, sent in JSON
    pub async fn update(&self, endpoint: &str, data: &Value) -> Result<()> {
        self.call(Method::PUT, endpoint, Some(data), &[]).await?;
        Ok(())
    }

    /// Delete a resource (HTTP DELETE).
    ///
    /// # Arguments
    /// * `endpoint` - path of the endpoint, relative to the base URL
    pub async fn delete(&self, endpoint: &str) -> Result<()> {
        self.call(Method::DELETE, endpoint, None, &[]).await?;
        Ok(())
    }
}

/// Create an HTTP client.
///
/// # Arguments
/// * `verify` - false for development servers with a self-signed certificate
///
/// # Returns
/// HTTP client
fn http_client(verify: bool) -> Result<Client> {
    Ok(Client::builder()
        .timeout(HTTP_TIMEOUT)
        .tls_danger_accept_invalid_certs(!verify)
        .build()?)
}

/// Send an HTTP request, log request and response bodies, and return an error on failure.
///
/// # Arguments
/// * `request` - HTTP request
///
/// # Returns
/// Response body
async fn send(request: RequestBuilder) -> Result<String> {
    let (client, request) = request.build_split();
    let request = request?;
    let method = request.method().clone();
    // URL without query
    let mut url = request.url().clone();
    url.set_query(None);
    log::debug!("HTTP {method} {url}");
    if let Some(body) = request.body().and_then(|body| body.as_bytes()) {
        log_dump("Request body", String::from_utf8_lossy(body), Debug);
    }
    let response = client.execute(request).await?;
    let status = response.status();
    let body = response.text().await?;
    if !status.is_success() {
        bail!("HTTP {} for {method} {url}: {}", status.as_u16(), mask_secrets(&body));
    }
    if !body.is_empty() {
        log_dump("Response body", &body, Debug);
    }
    Ok(body)
}
