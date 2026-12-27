/// @file
/// @brief Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
#pragma once

#include <boost/json.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

// stub code generated from transferd.proto
#include "transferd.grpc.pb.h"
#include "utils/configuration.hpp"

namespace utils {
namespace json = boost::json;
namespace trapi = transferd::api;

/// @brief Throw an exception if the transfer status is failed, canceled or unknown.
/// @param event event of the transfer
void check_status(const trapi::TransferResponse& event);

/// @brief Create a folder readable only by the user, where the OS supports it.
/// @param folder path of the folder
void create_private_folder(const std::filesystem::path& folder);

/// @brief Convert the log level of ascp from name to number.
/// @param level `info`, `debug` or `trace`
/// @return 0, 1 or 2
int ascp_level(const std::string& level);

/// @brief Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
///
/// The daemon creates the file, then writes the port: an empty file is not ready yet.
///
/// @param runtime_dir `runtime_dir` of the daemon
/// @return port, or none if not written (yet)
std::optional<int> read_port_file(const std::filesystem::path& runtime_dir);

/// @brief Get the transfer spec from the response of the Node API (`upload_setup`), and throw an exception on error.
///
/// The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
///
/// @param response_data response data, for a single transfer request
/// @return transfer spec
json::object transfer_spec_from_setup(const json::value& response_data);

/// @brief Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
class TransferClient {
public:
    /// @brief Create a transfer client.
    /// @param config configuration of the samples
    explicit TransferClient(const Configuration& config);

    /// @brief Stop the daemon, if it was started.
    ~TransferClient();

    TransferClient(const TransferClient&) = delete;
    TransferClient& operator=(const TransferClient&) = delete;

    /// @brief Get the client of the daemon API, once started: to call it directly.
    /// @return client of the daemon API, or null if the daemon is not started
    trapi::TransferService::Stub* transfer_service() const;

    /// @brief Create the configuration file of the daemon.
    ///
    /// See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
    ///
    /// @param conf_file path of the configuration file
    void create_config_file(const std::string& conf_file) const;

    /// @brief Throw an exception if a server already listens on the port: the client would use that one.
    void check_port_free() const;

    /// @brief Start the daemon, with its configuration, output and logs in a new folder of the log folder.
    void start_daemon();

    /// @brief Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
    ///
    /// With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
    /// This requires transferd 1.1.7 or later.
    void wait_daemon_listening();

    /// @brief Throw an exception if the daemon exited.
    void check_daemon_running();

    /// @brief Connect to the daemon, and check that it answers.
    void connect_to_daemon();

    /// @brief Start the daemon and connect to it, if not already done.
    void startup();

    /// @brief Stop the daemon, if it was started, and delete its `runtime_dir`.
    ///
    /// A killed daemon does not delete its port file.
    void shutdown();

    /// @brief Start the daemon if needed, start a transfer, and wait for its end.
    /// @param transfer_spec transfer spec
    void start_transfer_and_wait(const json::object& transfer_spec);

private:
    const Configuration& _config;
    const std::string _daemon_name;
    std::string _server_address;
    int _configured_port;
    int _server_port;
    // process of the daemon: defined in the .cpp file, else each sample includes the headers of Boost.Process
    struct Daemon;
    std::unique_ptr<Daemon> _daemon;
    // client of the daemon API, once started
    std::unique_ptr<trapi::TransferService::Stub> _transfer_service;
    // folder of the configuration, output and logs of the daemon: a new one for each start
    std::filesystem::path _daemon_folder;
    std::string _daemon_log;
    // `runtime_dir` of the daemon, where it writes its port file: only with port 0
    std::filesystem::path _runtime_dir;
};
}  // namespace utils
