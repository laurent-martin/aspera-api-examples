#include "utils/rest.hpp"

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
#include <boost/system/system_error.hpp>
#include <boost/url/encode.hpp>
#include <boost/url/rfc/unreserved_chars.hpp>
#include <boost/url/url.hpp>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

namespace utils {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace ssl = boost::asio::ssl;
using HttpResponse = http::response<http::string_body>;

namespace {
// go back in time, to accept a clock difference between client and server
constexpr int JWT_CLIENT_SERVER_OFFSET_SEC = 60;
// validity of the JWT
constexpr int JWT_VALIDITY_SEC = 600;
const std::string MIME_JSON = "application/json";
const std::string MIME_FORM = "application/x-www-form-urlencoded";
const std::string GRANT_TYPE_JWT = "urn:ietf:params:oauth:grant-type:jwt-bearer";
// max wait time for a response of the server
constexpr std::chrono::seconds HTTP_TIMEOUT{60};
// mandatory keys for bearer authentication
const std::vector<std::string> AUTH_DATA_KEYS = {
    "token_url", "key_pem_path", "client_id", "client_secret", "iss", "aud", "sub",
};
/// @brief Encode query or form parameters.
/// @param parameters names and values of the parameters
/// @return encoded parameters: `name1=value1&name2=value2`
std::string url_encode(const json::object& parameters) {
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
std::string base64url_encode(const std::string& text) {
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
std::string sign_rs256(const std::string& text, const std::string& key_pem) {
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
std::string jwt_encode(const json::object& payload, const std::string& key_pem) {
    const json::object header = {{"alg", "RS256"}, {"typ", "JWT"}};
    const std::string unsigned_token =
        base64url_encode(json::serialize(header)) + "." + base64url_encode(json::serialize(payload));
    return unsigned_token + "." + base64url_encode(sign_rs256(unsigned_token, key_pem));
}

/// @brief Create the TLS settings of a connection.
/// @param host name of the server
/// @param verify false for development servers with a self-signed certificate
/// @return TLS settings
ssl::context tls_context(const std::string& host, const bool verify) {
    ssl::context context(ssl::context::tls_client);
    if (!verify) {
        context.set_verify_mode(ssl::verify_none);
        return context;
    }
    // CA certificates of the system, or of the environment: SSL_CERT_FILE and SSL_CERT_DIR
    context.set_default_verify_paths();
    context.set_verify_mode(ssl::verify_peer);
    context.set_verify_callback(ssl::host_name_verification(host));
    return context;
}

/// @brief Connect to the server, send a request and read the response.
/// @param url URL of the request
/// @param request HTTP request
/// @param verify false for development servers with a self-signed certificate
/// @return HTTP response
HttpResponse exchange(const boost::urls::url& url, const http::request<http::string_body>& request, const bool verify) {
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
HttpResponse send(const http::verb method, const std::string& url, const StringMap& headers, const std::string& body,
                  const json::object& query, const bool verify) {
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
}  // namespace

std::string to_text(const json::value& value) {
    return value.is_string() ? std::string(value.as_string()) : json::serialize(value);
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

Rest::Rest(const std::string& base_url) : _base_url(base_url) {}

void Rest::set_verify(const bool verify) { _verify = verify; }

void Rest::add_headers(const StringMap& headers) {
    for (const auto& [name, value] : headers) {
        _headers.insert_or_assign(name, value);
    }
}

void Rest::set_auth_basic(const std::string& username, const std::string& password) {
    _headers.insert_or_assign("Authorization", basic_authorization(username, password));
}

void Rest::set_auth_bearer(const StringMap& auth_data) {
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

void Rest::set_default_scope(const std::optional<std::string>& scope) {
    _headers.insert_or_assign("Authorization", bearer_authorization(scope));
}

std::string Rest::bearer_authorization(const std::optional<std::string>& scope) const {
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

json::value Rest::call(const http::verb method, const std::string& endpoint, const json::value& body,
                       const json::object& query) const {
    StringMap headers = _headers;
    // `insert` keeps the headers already set
    headers.insert({"Accept", MIME_JSON});
    if (!body.is_null()) {
        headers.insert({"Content-Type", MIME_JSON});
    }
    const HttpResponse response =
        send(method, _base_url + "/" + endpoint, headers, body.is_null() ? "" : json::serialize(body), query, _verify);
    return response.body().empty() ? json::value() : json::parse(response.body());
}

json::value Rest::create(const std::string& endpoint, const json::value& data, const json::object& query) const {
    return call(http::verb::post, endpoint, data, query);
}

json::value Rest::read(const std::string& endpoint, const json::object& query) const {
    return call(http::verb::get, endpoint, nullptr, query);
}

void Rest::update(const std::string& endpoint, const json::value& data) const { call(http::verb::put, endpoint, data); }

void Rest::delete_(const std::string& endpoint) const { call(http::verb::delete_, endpoint); }
}  // namespace utils
