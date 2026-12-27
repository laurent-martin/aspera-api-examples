/// @file
/// @brief HSTS: download a file with SSH credentials.
///
/// The file is a parameter of the configuration file. The files of the command line are not used.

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
    const json::object source = {{"source", config.param("server", "file_download")}};
    const json::object t_spec = {
        {"direction", "receive"},
        {"remote_host", server_url.host()},
        {"ssh_port", server_url.has_port() ? server_url.port_number() : SSH_DEFAULT_PORT},
        {"remote_user", config.param("server", "username")},
        {"remote_password", config.param("server", "password")},
        // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
        {"destination_root", config.log_folder().string()},
        {"paths", json::array{source}},
    };

    LOGGER(info) << "Downloading file";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
