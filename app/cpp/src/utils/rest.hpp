/// @file
/// @brief Simple REST client.
#pragma once

#include <boost/beast/http/verb.hpp>
#include <boost/json.hpp>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

#include "utils/configuration.hpp"

namespace utils {
namespace http = boost::beast::http;
namespace json = boost::json;

// HTTP headers, or authentication data
using StringMap = std::map<std::string, std::string>;

/// @brief Convert a JSON value to text, for URLs and messages.
/// @param value JSON value, e.g. an identifier: string or number
/// @return content of the string, or value in JSON
std::string to_text(const json::value& value);

/// @brief Read a text file.
/// @param path path of the file
/// @return content of the file
std::string read_file(const std::filesystem::path& path);

/// @brief Simple REST client, with Basic or OAuth 2 JWT Bearer authentication.
class Rest {
public:
    /// @brief Create a REST client.
    /// @param base_url base URL of the API
    explicit Rest(const std::string& base_url);

    /// @brief Enable or disable the verification of the server certificate.
    /// @param verify false for development servers with a self-signed certificate
    void set_verify(bool verify);

    /// @brief Add headers to all subsequent requests.
    /// @param headers header names and values
    void add_headers(const StringMap& headers);

    /// @brief Use Basic authentication.
    /// @param username user name
    /// @param password password
    void set_auth_basic(const std::string& username, const std::string& password);

    /// @brief Use OAuth 2 Bearer authentication, with a JWT signed with a private key.
    /// @param auth_data `token_url`, `key_pem_path`, `client_id`, `client_secret`, `iss`, `aud`, `sub` (and `org`)
    void set_auth_bearer(const StringMap& auth_data);

    /// @brief Generate a bearer token, and use it for all subsequent requests.
    ///
    /// A new token is generated for each execution of the sample.
    /// In real code, the token should be reused until it expires.
    ///
    /// @param scope OAuth scope of the token, or none
    void set_default_scope(const std::optional<std::string>& scope = std::nullopt);

    /// @brief Generate a bearer token, with the JWT Bearer grant.
    /// @param scope OAuth scope of the token, or none
    /// @return value of the Authorization header: `Bearer <token>`
    std::string bearer_authorization(const std::optional<std::string>& scope = std::nullopt) const;

    /// @brief Call the API: send a request, and get the response data.
    /// @param method HTTP method
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param body request data, sent in JSON, or none (null)
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value call(http::verb method, const std::string& endpoint, const json::value& body = nullptr,
                     const json::object& query = {}) const;

    /// @brief Create a resource (HTTP POST).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param data request data, sent in JSON
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value create(const std::string& endpoint, const json::value& data, const json::object& query = {}) const;

    /// @brief Read a resource (HTTP GET).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param query query parameters, or none (empty)
    /// @return response data, or none (null) if the response is empty
    json::value read(const std::string& endpoint, const json::object& query = {}) const;

    /// @brief Update a resource (HTTP PUT).
    /// @param endpoint path of the endpoint, relative to the base URL
    /// @param data request data, sent in JSON
    void update(const std::string& endpoint, const json::value& data) const;

    /// @brief Delete a resource (HTTP DELETE).
    /// @param endpoint path of the endpoint, relative to the base URL
    // `delete` is a keyword of C++
    void delete_(const std::string& endpoint) const;

private:
    const std::string _base_url;
    StringMap _auth_data;
    bool _verify = true;
    StringMap _headers;
};
}  // namespace utils
