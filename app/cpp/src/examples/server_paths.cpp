/// @file
/// @brief HSTS: upload files with SSH credentials, and control the folders and the names at destination.

#include <boost/json.hpp>
#include <boost/url/url.hpp>
#include <filesystem>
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

    const std::string upload_folder = config.param("server", "folder_upload");
    // part common to the transfers
    json::object t_spec = {
        {"direction", "send"},
        {"remote_host", server_url.host()},
        {"ssh_port", server_url.has_port() ? server_url.port_number() : SSH_DEFAULT_PORT},
        {"remote_user", config.param("server", "username")},
        {"remote_password", config.param("server", "password")},
        // optional: metadata of the application, kept with the transfer
        {"tags", json::object{{"sample", json::object{{"name", "server_paths"}}}}},
    };

    // by default, if there is one source and `destination_root` does not exist, it is the name of the destination file
    // `create_dir`: `destination_root` is always a folder, created if it does not exist
    LOGGER(info) << "Uploading files to new folder";
    t_spec["destination_root"] = upload_folder + "/new_folder";
    t_spec["create_dir"] = true;
    config.add_sources(t_spec, "paths");
    transfer_client.start_transfer_and_wait(t_spec);

    // `destination`: path of the file at destination, relative to `destination_root`
    LOGGER(info) << "Uploading files with new names";
    t_spec["destination_root"] = upload_folder;
    t_spec.stable_erase("create_dir");
    for (auto& path : t_spec.at("paths").as_array()) {
        const std::filesystem::path source = json::value_to<std::string>(path.at("source"));
        path.as_object()["destination"] = "sub_folder/new_" + source.filename().string();
    }
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
