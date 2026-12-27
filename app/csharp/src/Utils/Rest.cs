using System.Buffers.Text;
using System.Net.Security;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace Utils;

/// <summary>
/// Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
/// </summary>
public sealed class Rest : IDisposable
{
    // go back in time, to accept a clock difference between client and server
    private const int JwtClientServerOffsetSec = 60;
    // validity of the JWT
    private const int JwtValiditySec = 600;
    private const string MimeJson = "application/json";
    private const string GrantTypeJwt = "urn:ietf:params:oauth:grant-type:jwt-bearer";
    // max wait time for a response of the server
    private static readonly TimeSpan HttpTimeout = TimeSpan.FromSeconds(60);
    // mandatory keys for bearer authentication
    private static readonly string[] AuthDataKeys =
        ["token_url", "key_pem_path", "client_id", "client_secret", "iss", "aud", "sub"];

    private readonly string _baseUrl;
    private readonly HttpClient _httpClient;
    private readonly Dictionary<string, string> _headers = [];
    private Dictionary<string, string>? _authData;
    private bool _verify = true;

    /// <summary>
    /// Create a REST client.
    /// </summary>
    /// <param name="baseUrl">base URL of the API</param>
    public Rest(string baseUrl)
    {
        _baseUrl = baseUrl;
        var handler = new HttpClientHandler
        {
            ServerCertificateCustomValidationCallback = (_, _, _, errors) =>
                !_verify || errors == SslPolicyErrors.None,
        };
        _httpClient = new HttpClient(handler) { Timeout = HttpTimeout };
    }

    /// <summary>
    /// Close the connections.
    /// </summary>
    public void Dispose()
    {
        _httpClient.Dispose();
    }

    /// <summary>
    /// Enable or disable the verification of the server certificate.
    /// </summary>
    /// <param name="verify">false for development servers with a self-signed certificate</param>
    public void SetVerify(bool verify)
    {
        _verify = verify;
    }

    /// <summary>
    /// Add headers to all subsequent requests.
    /// </summary>
    /// <param name="headers">header names and values</param>
    public void AddHeaders(Dictionary<string, string> headers)
    {
        foreach (var (name, value) in headers)
        {
            _headers[name] = value;
        }
    }

    /// <summary>
    /// Use Basic authentication.
    /// </summary>
    /// <param name="username">user name</param>
    /// <param name="password">password</param>
    public void SetAuthBasic(string username, string password)
    {
        _headers["Authorization"] = Configuration.BasicAuthorization(username, password);
    }

    /// <summary>
    /// Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
    /// </summary>
    /// <param name="authData">
    /// <c>token_url</c>, <c>key_pem_path</c>, <c>client_id</c>, <c>client_secret</c>, <c>iss</c>, <c>aud</c>,
    /// <c>sub</c> (and <c>org</c>)
    /// </param>
    public void SetAuthBearer(Dictionary<string, string> authData)
    {
        var missingKeys = AuthDataKeys.Where(key => string.IsNullOrEmpty(authData.GetValueOrDefault(key))).ToList();
        if (missingKeys.Count != 0)
        {
            throw new ArgumentException($"Missing keys in auth data: {string.Join(", ", missingKeys)}");
        }
        _authData = authData;
    }

    /// <summary>
    /// Generate a bearer token, and use it for all subsequent requests.
    /// A new token is generated for each execution of the sample.
    /// In real code, the token should be reused until it expires.
    /// </summary>
    /// <param name="scope">OAuth scope of the token, or none</param>
    public async Task SetDefaultScopeAsync(string? scope = null)
    {
        _headers["Authorization"] = await BearerAuthorizationAsync(scope);
    }

    /// <summary>
    /// Generate a bearer token, with the JWT Bearer grant.
    /// </summary>
    /// <param name="scope">OAuth scope of the token, or none</param>
    /// <returns>value of the Authorization header: <c>Bearer &lt;token&gt;</c></returns>
    public async Task<string> BearerAuthorizationAsync(string? scope = null)
    {
        if (_authData == null)
        {
            throw new InvalidOperationException("Auth data not set");
        }
        var privateKeyPem = await File.ReadAllTextAsync(_authData["key_pem_path"]);
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var jwtPayload = new JsonObject
        {
            ["iss"] = _authData["iss"], // issuer
            ["sub"] = _authData["sub"], // subject
            ["aud"] = _authData["aud"], // audience
            ["iat"] = now - JwtClientServerOffsetSec, // issued at
            ["nbf"] = now - JwtClientServerOffsetSec, // not before
            ["exp"] = now + JwtValiditySec, // expiration
            ["jti"] = Guid.NewGuid().ToString(), // unique identifier
        };
        if (!string.IsNullOrEmpty(_authData.GetValueOrDefault("org")))
        {
            jwtPayload["org"] = _authData["org"];
        }
        var tokenParameters = new Dictionary<string, string>
        {
            ["client_id"] = _authData["client_id"],
            ["grant_type"] = GrantTypeJwt,
            ["assertion"] = EncodeJwt(jwtPayload, privateKeyPem),
        };
        if (scope != null)
        {
            tokenParameters["scope"] = scope;
        }
        var headers = new Dictionary<string, string>
        {
            ["Accept"] = MimeJson,
            ["Authorization"] =
                Configuration.BasicAuthorization(_authData["client_id"], _authData["client_secret"]),
        };
        // this content sets the header Content-Type: application/x-www-form-urlencoded
        using var content = new FormUrlEncodedContent(tokenParameters);
        var response = await SendAsync(HttpMethod.Post, _authData["token_url"], headers, content);
        var accessToken = (string?)response?["access_token"];
        if (string.IsNullOrEmpty(accessToken))
        {
            throw new InvalidOperationException("No access_token in token response");
        }
        return $"Bearer {accessToken}";
    }

    /// <summary>
    /// Call the API: send a request, and get the response data.
    /// </summary>
    /// <param name="method">HTTP method</param>
    /// <param name="endpoint">path of the endpoint, relative to the base URL</param>
    /// <param name="body">request data, sent in JSON, or none</param>
    /// <param name="query">query parameters, or none</param>
    /// <returns>response data, or none if the response is empty</returns>
    public async Task<JsonNode?> CallAsync(
        HttpMethod method,
        string endpoint,
        JsonObject? body = null,
        Dictionary<string, string>? query = null)
    {
        var headers = new Dictionary<string, string>(_headers);
        headers.TryAdd("Accept", MimeJson);
        // this content sets the header Content-Type
        using var content = body == null ? null : new StringContent(body.ToJsonString(), Encoding.UTF8, MimeJson);
        return await SendAsync(method, $"{_baseUrl}/{endpoint}", headers, content, query);
    }

    /// <summary>
    /// Create a resource (HTTP POST).
    /// </summary>
    /// <param name="endpoint">path of the endpoint, relative to the base URL</param>
    /// <param name="data">request data, sent in JSON</param>
    /// <param name="query">query parameters, or none</param>
    /// <returns>response data, or none if the response is empty</returns>
    public async Task<JsonNode?> CreateAsync(
        string endpoint,
        JsonObject data,
        Dictionary<string, string>? query = null)
    {
        return await CallAsync(HttpMethod.Post, endpoint, body: data, query: query);
    }

    /// <summary>
    /// Read a resource (HTTP GET).
    /// </summary>
    /// <param name="endpoint">path of the endpoint, relative to the base URL</param>
    /// <param name="query">query parameters, or none</param>
    /// <returns>response data, or none if the response is empty</returns>
    public async Task<JsonNode?> ReadAsync(string endpoint, Dictionary<string, string>? query = null)
    {
        return await CallAsync(HttpMethod.Get, endpoint, query: query);
    }

    /// <summary>
    /// Update a resource (HTTP PUT).
    /// </summary>
    /// <param name="endpoint">path of the endpoint, relative to the base URL</param>
    /// <param name="data">request data, sent in JSON</param>
    public async Task UpdateAsync(string endpoint, JsonObject data)
    {
        await CallAsync(HttpMethod.Put, endpoint, body: data);
    }

    /// <summary>
    /// Delete a resource (HTTP DELETE).
    /// </summary>
    /// <param name="endpoint">path of the endpoint, relative to the base URL</param>
    public async Task DeleteAsync(string endpoint)
    {
        await CallAsync(HttpMethod.Delete, endpoint);
    }

    /// <summary>
    /// Send an HTTP request, log request and response bodies, and throw an exception on error.
    /// </summary>
    /// <param name="method">HTTP method</param>
    /// <param name="url">URL without query</param>
    /// <param name="headers">header names and values</param>
    /// <param name="content">request body, or none</param>
    /// <param name="query">query parameters, or none</param>
    /// <returns>response data, or none if the response is empty</returns>
    private async Task<JsonNode?> SendAsync(
        HttpMethod method,
        string url,
        Dictionary<string, string> headers,
        HttpContent? content,
        Dictionary<string, string>? query = null)
    {
        Log.Debug($"HTTP {method} {url}");
        var parameters = (query ?? []).Select(p => $"{Uri.EscapeDataString(p.Key)}={Uri.EscapeDataString(p.Value)}");
        var uri = new UriBuilder(url) { Query = string.Join("&", parameters) }.Uri;
        using var request = new HttpRequestMessage(method, uri) { Content = content };
        foreach (var (name, value) in headers)
        {
            request.Headers.Add(name, value);
        }
        if (content != null)
        {
            Configuration.LogDump("Request body", await content.ReadAsStringAsync());
        }
        using var response = await _httpClient.SendAsync(request);
        var text = await response.Content.ReadAsStringAsync();
        if (!response.IsSuccessStatusCode)
        {
            throw new HttpRequestException(
                $"HTTP {(int)response.StatusCode} for {method} {url}: {Configuration.MaskSecrets(text)}");
        }
        if (text.Length == 0)
        {
            return null;
        }
        Configuration.LogDump("Response body", text);
        return JsonNode.Parse(text);
    }

    /// <summary>
    /// Create a JWT, signed with a private key (RS256).
    /// </summary>
    /// <param name="payload">claims of the token</param>
    /// <param name="privateKeyPem">RSA private key, in PEM format</param>
    /// <returns>signed token: <c>header.payload.signature</c>, each part in base64url</returns>
    private static string EncodeJwt(JsonObject payload, string privateKeyPem)
    {
        var header = new JsonObject { ["alg"] = "RS256", ["typ"] = "JWT" };
        var parts = new[] { header, payload }
            .Select(part => Base64Url.EncodeToString(Encoding.UTF8.GetBytes(part.ToJsonString())));
        var content = string.Join('.', parts);
        using var privateKey = RSA.Create();
        privateKey.ImportFromPem(privateKeyPem);
        var signature = privateKey.SignData(
            Encoding.UTF8.GetBytes(content), HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        return $"{content}.{Base64Url.EncodeToString(signature)}";
    }
}
