// Simple REST client.

package utils

import (
	"bytes"
	"crypto/rand"
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"maps"
	"net/http"
	"net/url"
	"os"
	"strings"
	"time"

	"github.com/golang-jwt/jwt/v5"
)

const (
	// go back in time, to accept a clock difference between client and server
	jwtClientServerOffsetSec = 60
	// validity of the JWT
	jwtValiditySec = 600
	mimeJSON       = "application/json"
	mimeForm       = "application/x-www-form-urlencoded"
	grantTypeJWT   = "urn:ietf:params:oauth:grant-type:jwt-bearer"
	// max wait time for a response of the server
	httpTimeout = 60 * time.Second
)

// mandatory keys for bearer authentication
var authDataKeys = []string{"token_url", "key_pem_path", "client_id", "client_secret", "iss", "aud", "sub"}

// Rest is a simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
type Rest struct {
	baseURL  string
	authData map[string]string
	headers  map[string]string
	client   *http.Client
}

// NewRest creates a REST client.
//
// Parameters:
//   - baseURL: base URL of the API
//
// Returns: REST client
func NewRest(baseURL string) *Rest {
	return &Rest{
		baseURL: baseURL,
		headers: map[string]string{"Accept": mimeJSON},
		client:  &http.Client{Timeout: httpTimeout},
	}
}

// SetVerify enables or disables the verification of the server certificate.
//
// Parameters:
//   - verify: false for development servers with a self-signed certificate
func (r *Rest) SetVerify(verify bool) {
	// the default transport has the proxy of the environment
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.TLSClientConfig = &tls.Config{InsecureSkipVerify: !verify}
	r.client.Transport = transport
}

// AddHeaders adds headers to all subsequent requests.
//
// Parameters:
//   - headers: header names and values
func (r *Rest) AddHeaders(headers map[string]string) {
	maps.Copy(r.headers, headers)
}

// SetAuthBasic uses Basic authentication.
//
// Parameters:
//   - username: user name
//   - password: password
func (r *Rest) SetAuthBasic(username, password string) {
	r.headers["Authorization"] = BasicAuthorization(username, password)
}

// SetAuthBearer uses OAuth 2 Bearer authentication, with a JWT signed with a private key.
//
// Parameters:
//   - authData: `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
func (r *Rest) SetAuthBearer(authData map[string]string) error {
	missingKeys := []string{}
	for _, key := range authDataKeys {
		if authData[key] == "" {
			missingKeys = append(missingKeys, key)
		}
	}
	if len(missingKeys) != 0 {
		return fmt.Errorf("Missing keys in auth data: %s", strings.Join(missingKeys, ", "))
	}
	r.authData = authData
	return nil
}

// SetDefaultScope generates a bearer token, and uses it for all subsequent requests.
//
// A new token is generated for each execution of the sample.
// In real code, the token should be reused until it expires.
//
// Parameters:
//   - scope: OAuth scope of the token, or empty
func (r *Rest) SetDefaultScope(scope string) error {
	authorization, err := r.BearerAuthorization(scope)
	if err != nil {
		return err
	}
	r.headers["Authorization"] = authorization
	return nil
}

// BearerAuthorization generates a bearer token, with the JWT Bearer grant.
//
// Parameters:
//   - scope: OAuth scope of the token, or empty
//
// Returns: value of the Authorization header: `Bearer <token>`
func (r *Rest) BearerAuthorization(scope string) (string, error) {
	if r.authData == nil {
		return "", errors.New("Auth data not set")
	}
	privateKeyPEM, err := os.ReadFile(r.authData["key_pem_path"])
	if err != nil {
		return "", err
	}
	privateKey, err := jwt.ParseRSAPrivateKeyFromPEM(privateKeyPEM)
	if err != nil {
		return "", err
	}
	now := time.Now().Unix()
	jwtPayload := jwt.MapClaims{
		"iss": r.authData["iss"],              // issuer
		"sub": r.authData["sub"],              // subject
		"aud": r.authData["aud"],              // audience
		"iat": now - jwtClientServerOffsetSec, // issued at
		"nbf": now - jwtClientServerOffsetSec, // not before
		"exp": now + jwtValiditySec,           // expiration
		"jti": rand.Text(),                    // unique identifier
	}
	if r.authData["org"] != "" {
		jwtPayload["org"] = r.authData["org"]
	}
	assertion, err := jwt.NewWithClaims(jwt.SigningMethodRS256, jwtPayload).SignedString(privateKey)
	if err != nil {
		return "", err
	}
	tokenParameters := url.Values{
		"client_id":  {r.authData["client_id"]},
		"grant_type": {grantTypeJWT},
		"assertion":  {assertion},
	}
	if scope != "" {
		tokenParameters.Set("scope", scope)
	}
	var token struct {
		AccessToken string `json:"access_token"`
	}
	err = r.send(http.MethodPost, r.authData["token_url"], nil, map[string]string{
		"Accept":        mimeJSON,
		"Content-Type":  mimeForm,
		"Authorization": BasicAuthorization(r.authData["client_id"], r.authData["client_secret"]),
	}, []byte(tokenParameters.Encode()), &token)
	if err != nil {
		return "", err
	}
	if token.AccessToken == "" {
		return "", errors.New("No access_token in token response")
	}
	return "Bearer " + token.AccessToken, nil
}

// Call calls the API: sends a request, and gets the response data.
//
// Parameters:
//   - method: HTTP method
//   - endpoint: path of the endpoint, relative to the base URL
//   - body: request data, sent in JSON, or nil
//   - query: query parameters, or nil
//   - response: pointer to the variable that receives the response data (not modified if the response is empty), or nil
func (r *Rest) Call(method, endpoint string, body any, query map[string]string, response any) error {
	headers := maps.Clone(r.headers)
	var data []byte
	if body != nil {
		var err error
		if data, err = json.Marshal(body); err != nil {
			return err
		}
		headers["Content-Type"] = mimeJSON
	}
	return r.send(method, r.baseURL+"/"+endpoint, query, headers, data, response)
}

// Create creates a resource (HTTP POST).
//
// Parameters:
//   - endpoint: path of the endpoint, relative to the base URL
//   - data: request data, sent in JSON
//   - query: query parameters, or nil
//   - response: pointer to the variable that receives the response data (not modified if the response is empty), or nil
func (r *Rest) Create(endpoint string, data any, query map[string]string, response any) error {
	return r.Call(http.MethodPost, endpoint, data, query, response)
}

// Read reads a resource (HTTP GET).
//
// Parameters:
//   - endpoint: path of the endpoint, relative to the base URL
//   - query: query parameters, or nil
//   - response: pointer to the variable that receives the response data (not modified if the response is empty), or nil
func (r *Rest) Read(endpoint string, query map[string]string, response any) error {
	return r.Call(http.MethodGet, endpoint, nil, query, response)
}

// Update updates a resource (HTTP PUT).
//
// Parameters:
//   - endpoint: path of the endpoint, relative to the base URL
//   - data: request data, sent in JSON
func (r *Rest) Update(endpoint string, data any) error {
	return r.Call(http.MethodPut, endpoint, data, nil, nil)
}

// Delete deletes a resource (HTTP DELETE).
//
// Parameters:
//   - endpoint: path of the endpoint, relative to the base URL
func (r *Rest) Delete(endpoint string) error {
	return r.Call(http.MethodDelete, endpoint, nil, nil, nil)
}

// send sends an HTTP request, logs request and response bodies, and returns an error if the status is not a success.
//
// Parameters:
//   - method: HTTP method
//   - baseURL: URL without query
//   - query: query parameters, or nil
//   - headers: header names and values
//   - body: request body, or nil
//   - response: pointer to the variable that receives the response data (not modified if the response is empty), or nil
func (r *Rest) send(
	method, baseURL string, query, headers map[string]string, body []byte, response any,
) error {
	slog.Debug(fmt.Sprintf("HTTP %s %s", method, baseURL))
	request, err := http.NewRequest(method, baseURL, bytes.NewReader(body))
	if err != nil {
		return err
	}
	parameters := request.URL.Query()
	for name, value := range query {
		parameters.Set(name, value)
	}
	request.URL.RawQuery = parameters.Encode()
	for name, value := range headers {
		request.Header.Set(name, value)
	}
	if len(body) != 0 {
		LogDump("Request body", string(body))
	}
	httpResponse, err := r.client.Do(request)
	if err != nil {
		return err
	}
	defer httpResponse.Body.Close()
	data, err := io.ReadAll(httpResponse.Body)
	if err != nil {
		return err
	}
	if httpResponse.StatusCode < 200 || httpResponse.StatusCode > 299 {
		return fmt.Errorf("HTTP %d for %s %s: %s", httpResponse.StatusCode, method, baseURL, MaskSecrets(string(data)))
	}
	if len(data) == 0 {
		return nil
	}
	LogDump("Response body", string(data))
	if response == nil {
		return nil
	}
	return json.Unmarshal(data, response)
}
