/// @file
/// @brief Simple REST client.
#pragma once

#include <openssl/evp.h>
#include <openssl/pem.h>

#include <boost/algorithm/string/join.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/use_future.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <boost/json.hpp>
#include <boost/system/system_error.hpp>
#include <boost/url/encode.hpp>
#include <boost/url/rfc/unreserved_chars.hpp>
#include <boost/url/url.hpp>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "utils/configuration.hpp"

namespace utils {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = boost::beast::http;
namespace json = boost::json;
namespace ssl = boost::asio::ssl;

// HTTP headers, or authentication data
using StringMap = std::map<std::string, std::string>;
using HttpResponse = http::response<http::string_body>;

// go back in time, to accept a clock difference between client and server
inline constexpr int JWT_CLIENT_SERVER_OFFSET_SEC = 60;
// validity of the JWT
inline constexpr int JWT_VALIDITY_SEC = 600;
inline const std::string MIME_JSON = "application/json";
inline const std::string MIME_FORM = "application/x-www-form-urlencoded";
inline const std::string GRANT_TYPE_JWT = "urn:ietf:params:oauth:grant-type:jwt-bearer";
// max wait time for a response of the server
inline constexpr std::chrono::seconds HTTP_TIMEOUT{60};
// mandatory keys for bearer authentication
inline const std::vector<std::string> AUTH_DATA_KEYS = {
    "token_url", "key_pem_path", "client_id", "client_secret", "iss", "aud", "sub",
};
// CA certificates of the system (macOS, Debian/Ubuntu, RHEL): the OpenSSL library of Conan has no CA certificates
inline const std::vector<std::string> SYSTEM_CA_BUNDLES = {
    "/etc/ssl/cert.pem",
    "/etc/ssl/certs/ca-certificates.crt",
    "/etc/pki/tls/certs/ca-bundle.crt",
};

/// @brief Convert a JSON value to text, for URLs and messages.
/// @param value JSON value, e.g. an identifier: string or number
/// @return content of the string, or value in JSON
inline std::string to_text(const json::value& value) {
    return value.is_string() ? std::string(value.as_string()) : json::serialize(value);
}

/// @brief Encode query or form parameters.
/// @param parameters names and values of the parameters
/// @return encoded parameters: `name1=value1&name2=value2`
inline std::string url_encode(const json::object& parameters) {
    std::vector<std::string> encoded;
    for (const auto& [name, value] : parameters) {
        encoded.push_back(boost::urls::encode(name, boost::urls::unreserved_chars) + "=" +
                          boost::urls::encode(to_text(value), boost::urls::unreserved_chars));
    }
    return boost::algorithm::join(encoded, "&");
}

/// @brief Encode text in base64url, without padding.
/// @param text text to encode
/// @return base64url string
inline std::string base64url_encode(const std::string& text) {
    std::string encoded = base64_encode(text);
    encoded.erase(encoded.find_last_not_of('=') + 1);
    for (char& c : encoded) {
        c = c == '+' ? '-' : c == '/' ? '_' : c;
    }
    return encoded;
}

/// @brief Sign text with an RSA private key, and SHA-256.
/// @param text text to sign
/// @param key_pem private key, in PEM format
/// @return binary signature
inline std::string sign_rs256(const std::string& text, const std::string& key_pem) {
    const std::unique_ptr<BIO, decltype(&BIO_free)> bio(
        BIO_new_mem_buf(key_pem.data(), static_cast<int>(key_pem.size())), BIO_free);
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr), EVP_PKEY_free);
    if (!key) {
        throw std::runtime_error("Failed to load private key");
    }
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    const auto* const data = reinterpret_cast<const unsigned char*>(text.data());
    size_t length = 0;
    // the first call of EVP_DigestSign gives the maximum length of the signature
    if (!context || EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1 ||
        EVP_DigestSign(context.get(), nullptr, &length, data, text.size()) != 1) {
        throw std::runtime_error("Failed to sign with private key");
    }
    std::string signature(length, '\0');
    if (EVP_DigestSign(context.get(), reinterpret_cast<unsigned char*>(signature.data()), &length, data, text.size()) !=
        1) {
        throw std::runtime_error("Failed to sign with private key");
    }
    signature.resize(length);
    return signature;
}

/// @brief Create a JWT signed with RS256.
/// @param payload claims of the JWT
/// @param key_pem private key, in PEM format
/// @return JWT
inline std::string jwt_encode(const json::object& payload, const std::string& key_pem) {
    const json::object header = {{"alg", "RS256"}, {"typ", "JWT"}};
    const std::string unsigned_token =
        base64url_encode(json::serialize(header)) + "." + base64url_encode(json::serialize(payload));
    return unsigned_token + "." + base64url_encode(sign_rs256(unsigned_token, key_pem));
}

/// @brief Read a text file.
/// @param path path of the file
/// @return content of the file
inline std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// @brief Create the TLS settings of a connection.
/// @param host name of the server
/// @param verify false for development servers with a self-signed certificate
/// @return TLS settings
inline ssl::context tls_context(const std::string& host, const bool verify) {
    ssl::context context(ssl::context::tls_client);
    if (!verify) {
        context.set_verify_mode(ssl::verify_none);
        return context;
    }
    // CA certificates of the environment: SSL_CERT_FILE and SSL_CERT_DIR
    context.set_default_verify_paths();
    for (const auto& ca_bundle : SYSTEM_CA_BUNDLES) {
        if (std::filesystem::exists(ca_bundle)) {
            context.load_verify_file(ca_bundle);
            break;
        }
    }
    context.set_verify_mode(ssl::verify_peer);
    context.set_verify_callback(ssl::host_name_verification(host));
    return context;
}

/// @brief Connect to the server, send a request and read the response.
/// @param url URL of the request
/// @param request HTTP request
/// @param verify false for development servers with a self-signed certificate
/// @return HTTP response
inline HttpResponse exchange(const boost::urls::url& url, const http::request<http::string_body>& request,
                             const bool verify) {
    asio::io_context io_context;
    const std::string host = url.host_address();
    // the default port is the one of the service: `https` or `http`
    const std::string port = url.has_port() ? url.port() : url.scheme();
    const auto addresses = asio::ip::tcp::resolver(io_context).resolve(host, port);
    ssl::context context = tls_context(host, verify);
    ssl::stream<beast::tcp_stream> tls_stream(io_context, context);
    beast::tcp_stream& tcp_stream = tls_stream.next_layer();
    beast::flat_buffer buffer;
    HttpResponse response;
    // the timeout applies only to asynchronous operations: start each one, and wait for its end
    const auto wait = [&io_context](auto operation) {
        io_context.restart();
        io_context.run();
        // this throws an exception on error, the result is not used
        static_cast<void>(operation.get());
    };
    const auto send_request = [&](auto& stream) {
        wait(http::async_write(stream, request, asio::use_future));
        wait(http::async_read(stream, buffer, response, asio::use_future));
    };
    tcp_stream.expires_after(HTTP_TIMEOUT);
    wait(tcp_stream.async_connect(addresses, asio::use_future));
    if (url.scheme() == "https") {
        // the server selects its certificate with this name (SNI)
        if (SSL_set_tlsext_host_name(tls_stream.native_handle(), host.c_str()) != 1) {
            throw std::runtime_error("Failed to set the TLS server name: " + host);
        }
        wait(tls_stream.async_handshake(ssl::stream_base::client, asio::use_future));
        send_request(tls_stream);
    } else {
        send_request(tcp_stream);
    }
    // the response is complete: close the connection without TLS shutdown, many servers do not answer to it
    return response;
}

/// @brief Send an HTTP request, log request and response bodies, and throw an exception on error.
/// @param method HTTP method
/// @param url URL without query
/// @param headers header names and values
/// @param body request data, or empty
/// @param query query parameters, or empty
/// @param verify false for development servers with a self-signed certificate
/// @return HTTP response
inline HttpResponse send(const http::verb method, const std::string& url, const StringMap& headers,
                         const std::string& body, const json::object& query, const bool verify) {
    LOGGER(debug) << "HTTP " << method << " " << url;
    boost::urls::url request_url(url);
    if (!query.empty()) {
        request_url.set_encoded_query(url_encode(query));
    }
    constexpr int http_1_1 = 11;
    http::request<http::string_body> request(method, request_url.encoded_target(), http_1_1);
    request.set(http::field::host, request_url.encoded_host_and_port());
    request.set(http::field::user_agent, BOOST_BEAST_VERSION_STRING);
    for (const auto& [name, value] : headers) {
        request.set(name, value);
    }
    if (!body.empty()) {
        log_dump("Request body", body);
        request.body() = body;
    }
    request.prepare_payload();
    HttpResponse response;
    try {
        response = exchange(request_url, request, verify);
    } catch (const boost::system::system_error& e) {
        // connection, TLS or timeout error
        throw std::runtime_error("HTTP request failed for " + std::string(http::to_string(method)) + " " + url + ": " +
                                 e.code().message());
    }
    if (http::to_status_class(response.result()) != http::status_class::successful) {
        throw std::runtime_error("HTTP " + std::to_string(response.result_int()) + " for " +
                                 std::string(http::to_string(method)) + " " + url + ": " +
                                 mask_secrets(response.body()));
    }
    if (!response.body().empty()) {
        log_dump("Response body", response.body());
    }
    return response;
}

/// @brief Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
class Rest {
public:
    /// @brief Create a REST client.
    /// @param base_url base URL of the API
    explicit Rest(const std::string& base_url) : _base_url(base_url) {}

    /// @brief Enable or disable the verification of the server certificate.
    /// @param verify false for development servers with a self-signed certificate
    void set_verify(const bool verify) { _verify = verify; }

    /// @brief Add headers to all subsequent requests.
    /// @param headers header names and values
    void add_headers(const StringMap& headers) {
        for (const auto& [name, value] : headers) {
            _headers.insert_or_assign(name, value);
        }
    }

    /// @brief Use Basic authentication.
    /// @param username user name
    /// @param password password
    void set_auth_basic(const std::string& username, const std::string& password) {
        _headers.insert_or_assign("Authorization", basic_authorization(username, password));
    }

    /// @brief Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
    /// @param auth_data `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
    void set_auth_bearer(const StringMap& auth_data) {
        std::vector<std::string> missing_keys;
        for (const auto& key : AUTH_DATA_KEYS) {
            const auto item = auth_data.find(key);
            if (item == auth_data.end() || item->second.empty()) {
                missing_keys.push_back(key);
            }
        }
        if (!missing_keys.empty()) {
            throw std::invalid_argument("Missing keys in auth data: " + boost::algorithm::join(missing_keys, ", "));
        }
        _auth_data = auth_data;
    }

    /// @brief Generate a bearer token, and use it for all subsequent requests.
    ///
    /// A new token is generated for each execution of the sample.
    /// In real code, the token should be reused until it expires.
    ///
    /// @param scope OAuth scope of the token, or none
    void set_default_scope(const std::optional<std::string>& scope = std::nullopt) {
        _headers.insert_or_assign("Authorization", bearer_authorization(scope));
    }

    /// @brief Generate a bearer token, with the JWT Bearer grant.
    /// @param scope OAuth scope of the token, or none
    /// @return value of the Authorization header: `Bearer <token>`
    std::string bearer_authorization(const std::optional<std::string>& scope = std::nullopt) const {
        if (_auth_data.empty()) {
            throw std::runtime_error("Auth data not set");
        }
        const std::string private_key_pem = read_file(_auth_data.at("key_pem_path"));
        const auto now = std::time(nullptr);
        json::object jwt_payload = {
            {"iss", _auth_data.at("iss")},                // issuer
            {"sub", _auth_data.at("sub")},                // subject
            {"aud", _auth_data.at("aud")},                // audience
            {"iat", now - JWT_CLIENT_SERVER_OFFSET_SEC},  // issued at
            {"nbf", now - JWT_CLIENT_SERVER_OFFSET_SEC},  // not before
            {"exp", now + JWT_VALIDITY_SEC},              // expiration
            {"jti", random_uuid()},                       // unique identifier
        };
        if (const auto org = _auth_data.find("org"); org != _auth_data.end() && !org->second.empty()) {
            jwt_payload["org"] = org->second;
        }
        json::object token_parameters = {
            {"client_id", _auth_data.at("client_id")},
            {"grant_type", GRANT_TYPE_JWT},
            {"assertion", jwt_encode(jwt_payload, private_key_pem)},
        };
        if (scope) {
            token_parameters["scope"] = *scope;
        }
        const HttpResponse response =
            send(http::verb::post, _auth_data.at("token_url"),
                 {
                     {"Accept", MIME_JSON},
                     {"Content-Type", MIME_FORM},
                     {"Authorization", basic_authorization(_auth_data.at("client_id"), _auth_data.at("client_secret"))},
                 },
                 url_encode(token_parameters), {}, _verify);
        const json::value token_data = json::parse(response.body());
        const json::value* const access_token = token_data.as_object().if_contains("access_token");
        if (access_token == nullptr || !access_token->is_string() || access_token->as_string().empty()) {
            throw std::runtime_error("No access_token in token response");
        }
        return "Bearer " + std::string(access_token->as_string());
    }

    /// @brief Call the API: send a request, and get the response data.
    /// @param method HTTP method
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param body request data, sent in JSON, or none (null)
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value call(const http::verb method, const std::string& endpoint, const json::value& body = nullptr,
                     const json::object& query = {}) const {
        StringMap headers = _headers;
        // `insert` keeps the headers already set
        headers.insert({"Accept", MIME_JSON});
        if (!body.is_null()) {
            headers.insert({"Content-Type", MIME_JSON});
        }
        const HttpResponse response = send(method, _base_url + "/" + endpoint, headers,
                                           body.is_null() ? "" : json::serialize(body), query, _verify);
        return response.body().empty() ? json::value() : json::parse(response.body());
    }

    /// @brief Create a resource (HTTP POST).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param data request data, sent in JSON
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value create(const std::string& endpoint, const json::value& data, const json::object& query = {}) const {
        return call(http::verb::post, endpoint, data, query);
    }

    /// @brief Read a resource (HTTP GET).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value read(const std::string& endpoint, const json::object& query = {}) const {
        return call(http::verb::get, endpoint, nullptr, query);
    }

    /// @brief Update a resource (HTTP PUT).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param data request data, sent in JSON
    void update(const std::string& endpoint, const json::value& data) const { call(http::verb::put, endpoint, data); }

    /// @brief Delete a resource (HTTP DELETE).
    /// @param endpoint path of the endpoint, relative to the base URL
    // `delete` is a keyword of C++
    void delete_(const std::string& endpoint) const { call(http::verb::delete_, endpoint); }

private:
    const std::string _base_url;
    StringMap _auth_data;
    bool _verify = true;
    StringMap _headers;
};
}  // namespace utils
