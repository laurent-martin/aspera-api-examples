/// @file
/// @brief HSTS: upload files with SSH credentials, and a transfer spec V2.

#include <boost/json.hpp>
#include <boost/url/url.hpp>
#include <stdexcept>
#include <string>

#include "utils/configuration.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

// port of SSH on an HSTS, if not specified in the URL
constexpr int SSH_DEFAULT_PORT = 33001;

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // the destructor stops the daemon
    utils::TransferClient transfer_client(config);

    const boost::urls::url server_url(config.param("server", "url"));
    if (server_url.scheme() != "ssh") {
        throw std::invalid_argument("Expecting SSH URL: " + std::string(server_url.buffer()));
    }

    // `direction` is relative to the client: `send` is an upload, `receive` is a download
    json::object t_spec = {
        // optional: title of the transfer
        {"title", "Sample transfer"},
        {"direction", "send"},
        {"remote_host", server_url.host()},
        {"session_initiation",
         {
             {"ssh",
              {
                  {"ssh_port", server_url.has_port() ? server_url.port_number() : SSH_DEFAULT_PORT},
                  {"remote_user", config.param("server", "username")},
                  {"remote_password", config.param("server", "password")},
              }},
         }},
        // optional: cipher of the transfer
        {"security", json::object{{"cipher", "aes-256"}}},
        {"assets", json::object{{"destination_root", config.param("server", "folder_upload")}}},
    };
    config.add_sources(t_spec, "assets.paths");

    LOGGER(info) << "Uploading files";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
