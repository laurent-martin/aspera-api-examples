package utils;

import static utils.Configuration.basicAuthorization;
import static utils.Configuration.logDump;
import static utils.Configuration.maskSecrets;

import io.jsonwebtoken.Jwts;
import java.io.IOException;
import java.net.Socket;
import java.net.URI;
import java.net.URLEncoder;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.security.GeneralSecurityException;
import java.security.cert.X509Certificate;
import java.time.Duration;
import java.time.Instant;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.logging.Logger;
import java.util.stream.Collectors;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLEngine;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509ExtendedTrustManager;
import org.json.JSONObject;
import org.json.JSONTokener;

/** Simple REST client, with Basic or OAuth 2 JWT Bearer authentication. */
public final class Rest {
    private static final Logger LOGGER = Logger.getLogger(Rest.class.getName());
    // go back in time, to accept a clock difference between client and server
    private static final int JWT_CLIENT_SERVER_OFFSET_SEC = 60;
    // validity of the JWT
    private static final int JWT_VALIDITY_SEC = 600;
    private static final String MIME_JSON = "application/json";
    private static final String MIME_FORM = "application/x-www-form-urlencoded";
    private static final String GRANT_TYPE_JWT = "urn:ietf:params:oauth:grant-type:jwt-bearer";
    // max wait time for a response of the server
    private static final int HTTP_TIMEOUT_SEC = 60;
    // mandatory keys for bearer authentication
    private static final List<String> AUTH_DATA_KEYS = List.of("token_url", "key_pem_path", "client_id",
            "client_secret", "iss", "aud", "sub");

    private final String baseUrl;
    private final Map<String, String> headers = new HashMap<>();
    private Map<String, String> authData;
    private HttpClient client;

    /**
     * Create a REST client.
     *
     * @param baseUrl base URL of the API
     */
    public Rest(String baseUrl) {
        this.baseUrl = baseUrl;
        setVerify(true);
    }

    /**
     * Enable or disable the verification of the server certificate.
     *
     * @param verify false for development servers with a self-signed certificate
     */
    public void setVerify(boolean verify) {
        HttpClient.Builder builder = HttpClient.newBuilder().followRedirects(HttpClient.Redirect.NORMAL);
        if (!verify) {
            builder.sslContext(insecureSslContext());
        }
        client = builder.build();
    }

    /**
     * Add headers to all subsequent requests.
     *
     * @param headers header names and values
     */
    public void addHeaders(Map<String, String> headers) {
        this.headers.putAll(headers);
    }

    /**
     * Use Basic authentication.
     *
     * @param username user name
     * @param password password
     */
    public void setAuthBasic(String username, String password) {
        headers.put("Authorization", basicAuthorization(username, password));
    }

    /**
     * Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
     *
     * @param authData {@code token_url}, {@code key_pem_path}, {@code client_id}, {@code client_secret}, {@code iss},
     *     {@code aud}, {@code sub} (and {@code org})
     */
    public void setAuthBearer(Map<String, String> authData) {
        List<String> missingKeys = AUTH_DATA_KEYS.stream()
                .filter(key -> authData.getOrDefault(key, "").isEmpty())
                .toList();
        if (!missingKeys.isEmpty()) {
            throw new IllegalArgumentException("Missing keys in auth data: " + String.join(", ", missingKeys));
        }
        this.authData = authData;
    }

    /**
     * Generate a bearer token without scope, and use it for all subsequent requests.
     *
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public void setDefaultScope() throws IOException, InterruptedException {
        setDefaultScope(null);
    }

    /**
     * Generate a bearer token, and use it for all subsequent requests.
     *
     * <p>A new token is generated for each execution of the sample. In real code, the token should be reused until it
     * expires.
     *
     * @param scope OAuth scope of the token, or null
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public void setDefaultScope(String scope) throws IOException, InterruptedException {
        headers.put("Authorization", bearerAuthorization(scope));
    }

    /**
     * Generate a bearer token, with the JWT Bearer grant.
     *
     * @param scope OAuth scope of the token, or null
     * @return value of the Authorization header: {@code Bearer <token>}
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public String bearerAuthorization(String scope) throws IOException, InterruptedException {
        if (authData == null) {
            throw new IllegalStateException("Auth data not set");
        }
        long now = Instant.now().getEpochSecond();
        Map<String, Object> jwtPayload = new HashMap<>();
        jwtPayload.put("iss", authData.get("iss")); // issuer
        jwtPayload.put("sub", authData.get("sub")); // subject
        jwtPayload.put("aud", authData.get("aud")); // audience
        jwtPayload.put("iat", now - JWT_CLIENT_SERVER_OFFSET_SEC); // issued at
        jwtPayload.put("nbf", now - JWT_CLIENT_SERVER_OFFSET_SEC); // not before
        jwtPayload.put("exp", now + JWT_VALIDITY_SEC); // expiration
        jwtPayload.put("jti", UUID.randomUUID().toString()); // unique identifier
        if (authData.containsKey("org")) {
            jwtPayload.put("org", authData.get("org"));
        }
        String assertion = Jwts.builder()
                .header()
                .type("JWT")
                .and()
                .claims(jwtPayload)
                .signWith(Crypto.loadKey(Path.of(authData.get("key_pem_path"))), Jwts.SIG.RS256)
                .compact();
        Map<String, String> tokenParameters = new LinkedHashMap<>();
        tokenParameters.put("client_id", authData.get("client_id"));
        tokenParameters.put("grant_type", GRANT_TYPE_JWT);
        tokenParameters.put("assertion", assertion);
        if (scope != null) {
            tokenParameters.put("scope", scope);
        }
        String responseBody = send(
                "POST",
                authData.get("token_url"),
                Map.of(
                        "Accept",
                        MIME_JSON,
                        "Content-Type",
                        MIME_FORM,
                        "Authorization",
                        basicAuthorization(authData.get("client_id"), authData.get("client_secret"))),
                urlEncode(tokenParameters),
                null);
        String accessToken = new JSONObject(responseBody).optString("access_token");
        if (accessToken.isEmpty()) {
            throw new IOException("No access_token in token response");
        }
        return "Bearer " + accessToken;
    }

    /**
     * Call the API: send a request, and get the response data.
     *
     * @param method HTTP method
     * @param endpoint path of the endpoint, relative to the base URL
     * @param body request data, sent in JSON, or null
     * @param query query parameters, or null
     * @return response data: {@code JSONObject} or {@code JSONArray}, or null if the response is empty
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public Object call(String method, String endpoint, JSONObject body, Map<String, String> query)
            throws IOException, InterruptedException {
        Map<String, String> requestHeaders = new HashMap<>();
        requestHeaders.put("Accept", MIME_JSON);
        if (body != null) {
            requestHeaders.put("Content-Type", MIME_JSON);
        }
        requestHeaders.putAll(headers);
        String responseBody = send(method, baseUrl + "/" + endpoint, requestHeaders,
                body == null ? null : body.toString(), query);
        return responseBody.isEmpty() ? null : new JSONTokener(responseBody).nextValue();
    }

    /**
     * Create a resource (HTTP POST).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @param data request data, sent in JSON
     * @return response data, or null if the response is empty
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public Object create(String endpoint, JSONObject data) throws IOException, InterruptedException {
        return create(endpoint, data, null);
    }

    /**
     * Create a resource (HTTP POST).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @param data request data, sent in JSON
     * @param query query parameters, or null
     * @return response data, or null if the response is empty
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public Object create(String endpoint, JSONObject data, Map<String, String> query)
            throws IOException, InterruptedException {
        return call("POST", endpoint, data, query);
    }

    /**
     * Read a resource (HTTP GET).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @return response data, or null if the response is empty
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public Object read(String endpoint) throws IOException, InterruptedException {
        return read(endpoint, null);
    }

    /**
     * Read a resource (HTTP GET).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @param query query parameters, or null
     * @return response data, or null if the response is empty
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public Object read(String endpoint, Map<String, String> query) throws IOException, InterruptedException {
        return call("GET", endpoint, null, query);
    }

    /**
     * Update a resource (HTTP PUT).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @param data request data, sent in JSON
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public void update(String endpoint, JSONObject data) throws IOException, InterruptedException {
        call("PUT", endpoint, data, null);
    }

    /**
     * Delete a resource (HTTP DELETE).
     *
     * @param endpoint path of the endpoint, relative to the base URL
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    public void delete(String endpoint) throws IOException, InterruptedException {
        call("DELETE", endpoint, null, null);
    }

    /**
     * Send an HTTP request, log request and response bodies, and throw an exception on error.
     *
     * @param method HTTP method
     * @param url URL without query
     * @param headers request headers
     * @param body request body, or null
     * @param query query parameters, or null
     * @return response body
     * @throws IOException on error of the server
     * @throws InterruptedException if the wait is interrupted
     */
    private String send(String method, String url, Map<String, String> headers, String body, Map<String, String> query)
            throws IOException, InterruptedException {
        LOGGER.fine("HTTP " + method + " " + url);
        HttpRequest.Builder request = HttpRequest.newBuilder(
                URI.create(query == null ? url : url + "?" + urlEncode(query)))
                .timeout(Duration.ofSeconds(HTTP_TIMEOUT_SEC));
        headers.forEach(request::header);
        if (body == null) {
            request.method(method, HttpRequest.BodyPublishers.noBody());
        } else {
            logDump("Request body", body);
            request.method(method, HttpRequest.BodyPublishers.ofString(body));
        }
        HttpResponse<String> response = client.send(request.build(), HttpResponse.BodyHandlers.ofString());
        String responseBody = response.body();
        if (response.statusCode() >= 400) {
            throw new IOException(
                    "HTTP " + response.statusCode() + " for " + method + " " + url + ": " + maskSecrets(responseBody));
        }
        if (!responseBody.isEmpty()) {
            logDump("Response body", responseBody);
        }
        return responseBody;
    }

    /**
     * Encode parameters, for a query or a form.
     *
     * @param parameters names and values
     * @return encoded parameters: {@code name1=value1&name2=value2}
     */
    private static String urlEncode(Map<String, String> parameters) {
        return parameters.entrySet().stream()
                .map(entry -> URLEncoder.encode(entry.getKey(), StandardCharsets.UTF_8)
                        + "="
                        + URLEncoder.encode(entry.getValue(), StandardCharsets.UTF_8))
                .collect(Collectors.joining("&"));
    }

    /**
     * Create a TLS context that accepts any server certificate and host name.
     *
     * @return TLS context
     */
    private static SSLContext insecureSslContext() {
        try {
            SSLContext context = SSLContext.getInstance("TLS");
            context.init(null, new TrustManager[]{new InsecureTrustManager()}, null);
            return context;
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException("TLS not available", e);
        }
    }

    /**
     * Accept any certificate, for development servers only.
     *
     * <p>Java does not verify the host name by itself with an {@code X509ExtendedTrustManager}.
     */
    private static final class InsecureTrustManager extends X509ExtendedTrustManager {
        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType, Socket socket) {}

        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType, SSLEngine engine) {}

        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType) {}

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType, Socket socket) {}

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType, SSLEngine engine) {}

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType) {}

        @Override
        public X509Certificate[] getAcceptedIssuers() {
            return new X509Certificate[0];
        }
    }
}
