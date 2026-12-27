/// @file
/// @brief Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
#pragma once

#include <grpcpp/grpcpp.h>

#include <boost/algorithm/string/join.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>
#include <boost/process.hpp>
#include <boost/url/url.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// stub code generated from transferd.proto
#include "transferd.grpc.pb.h"
#include "utils/configuration.hpp"

namespace utils {
namespace json = boost::json;
namespace process = boost::process;
namespace trapi = transferd::api;
using Clock = std::chrono::steady_clock;

inline const std::string ASCP_LOG_FILE = "aspera-scp-transfer.log";
// default port of transferd if not specified in URL
inline constexpr int TRANSFERD_DEFAULT_PORT = 55002;
// max wait time for the daemon to write its port file
inline constexpr std::chrono::seconds STARTUP_TIMEOUT{10};
// max wait time for the connection to the daemon
inline constexpr std::chrono::seconds CONNECT_TIMEOUT{5};
// max wait time for the daemon to stop gracefully
inline constexpr std::chrono::seconds SHUTDOWN_TIMEOUT{10};
// time between two checks of the port file, or of the end of the daemon
inline constexpr std::chrono::milliseconds POLL_INTERVAL{200};
// extension of the port file, written in `runtime_dir` with port 0: `transferd.<port>.optport`
inline const std::string PORT_FILE_EXTENSION = ".optport";
// log levels of ascp in the configuration of the daemon
inline const std::map<std::string, int> ASCP_LEVELS = {{"info", 0}, {"debug", 1}, {"trace", 2}};

/// @brief Create a folder readable only by the user, where the OS supports it.
/// @param folder path of the folder
inline void create_private_folder(const std::filesystem::path& folder) {
    std::filesystem::create_directory(folder);
    std::filesystem::permissions(folder, std::filesystem::perms::owner_all);
}

/// @brief Convert the log level of ascp from name to number.
/// @param level `info`, `debug` or `trace`
/// @return 0, 1 or 2
inline int ascp_level(const std::string& level) {
    const auto item = ASCP_LEVELS.find(level);
    if (item == ASCP_LEVELS.end()) {
        throw std::invalid_argument("Invalid ascp level: " + level);
    }
    return item->second;
}

/// @brief Read the port of the daemon in its port file `transferd.<port>.optport`, in its `runtime_dir`.
///
/// The daemon creates the file, then writes the port: an empty file is not ready yet.
///
/// @param runtime_dir `runtime_dir` of the daemon
/// @return port, or none if not written (yet)
inline std::optional<int> read_port_file(const std::filesystem::path& runtime_dir) {
    std::vector<std::filesystem::path> port_files;
    for (const auto& entry : std::filesystem::directory_iterator(runtime_dir)) {
        if (entry.path().extension() == PORT_FILE_EXTENSION) {
            port_files.push_back(entry.path());
        }
    }
    if (port_files.empty()) {
        return std::nullopt;
    }
    if (port_files.size() > 1) {
        throw std::runtime_error("Several port files in " + runtime_dir.string());
    }
    std::ifstream file(port_files.front());
    const std::string content{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (content.empty()) {
        return std::nullopt;
    }
    if (content.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("No port in file " + port_files.front().string());
    }
    return std::stoi(content);
}

/// @brief Get the transfer spec from the response of the Node API (`upload_setup`), and throw an exception on error.
///
/// The Node API may return an error in the response data, or an empty object, instead of an HTTP error.
///
/// @param response_data response data, for a single transfer request
/// @return transfer spec
inline json::object transfer_spec_from_setup(const json::value& response_data) {
    const json::object data = response_data.is_object() ? response_data.as_object() : json::object();
    const json::value* const transfer_specs = data.if_contains("transfer_specs");
    const bool has_result =
        transfer_specs != nullptr && transfer_specs->is_array() && !transfer_specs->as_array().empty();
    const json::object result = has_result ? transfer_specs->as_array().front().as_object() : json::object();
    for (const auto* const item : {&data, &result}) {
        const json::value* const error = item->if_contains("error");
        if (error != nullptr && !error->is_null()) {
            throw std::runtime_error("Node API error: " + json::value_to<std::string>(error->at("user_message")));
        }
    }
    const json::value* const transfer_spec = result.if_contains("transfer_spec");
    if (transfer_spec == nullptr) {
        throw std::runtime_error("No transfer spec in Node API response");
    }
    return transfer_spec->as_object();
}

/// @brief Get the first non-empty error description in an event.
///
/// `error` is empty on session errors: the cause is in session or transfer information.
///
/// @param event event of the transfer
/// @return error description, or `unknown error`
inline std::string error_description(const trapi::TransferResponse& event) {
    for (const std::string& text :
         {event.error().description(), event.sessioninfo().errordesc(), event.transferinfo().errordescription()}) {
        const std::string trimmed = boost::algorithm::trim_copy(text);
        if (!trimmed.empty()) {
            return trimmed;
        }
    }
    return "unknown error";
}

/// @brief Log the transfer status, and the rate when running.
/// @param status transfer status
/// @param average_rate_kbps average rate in kilobits per second
inline void log_status(const trapi::TransferStatus status, const std::int64_t average_rate_kbps) {
    std::ostringstream rate;
    if (status == trapi::RUNNING) {
        rate << " " << std::fixed << std::setprecision(1) << static_cast<double>(average_rate_kbps) / 1000 << " Mbps";
    }
    LOGGER(info) << "Transfer: " << trapi::TransferStatus_Name(status) << rate.str();
}

/// @brief Throw an exception if the transfer status is failed, canceled or unknown.
/// @param event event of the transfer
inline void check_status(const trapi::TransferResponse& event) {
    if (event.status() == trapi::FAILED || event.status() == trapi::CANCELED) {
        throw std::runtime_error("Transfer failed: " + error_description(event));
    }
    if (event.status() == trapi::UNKNOWN_STATUS) {
        throw std::runtime_error("Transfer status unknown: " + error_description(event));
    }
}

/// @brief Stop the daemon: send SIGINT, and kill it if it does not stop in time.
///
/// transferd stops cleanly on SIGINT (not on SIGTERM).
/// Windows has no SIGINT for child processes: the process is terminated.
///
/// @param daemon daemon process
inline void stop_process(process::process& daemon) {
    // errors are ignored: the process may have already exited
    boost::system::error_code ec;
#ifdef _WIN32
    daemon.terminate(ec);
#else
    daemon.interrupt(ec);
#endif
    const auto deadline = Clock::now() + SHUTDOWN_TIMEOUT;
    while (daemon.running(ec)) {
        if (Clock::now() > deadline) {
            LOGGER(warning) << "Daemon did not stop, killing it";
            daemon.terminate(ec);
            return;
        }
        std::this_thread::sleep_for(POLL_INTERVAL);
    }
}

/// @brief Client of the Aspera Transfer Daemon (transferd): start the daemon, start transfers and wait for their end.
class TransferClient {
public:
    /// @brief Create a transfer client.
    /// @param config configuration of the samples
    explicit TransferClient(const Configuration& config)
        : _config(config), _daemon_name(config.get_path("sdk_daemon").filename().string()) {
        const boost::urls::url daemon_url(config.param("trsdk", "url"));
        _server_address = daemon_url.host();
        // port 0: the daemon chooses a free port
        _configured_port = daemon_url.has_port() ? daemon_url.port_number() : TRANSFERD_DEFAULT_PORT;
        _server_port = _configured_port;
    }

    /// @brief Stop the daemon, if it was started.
    ~TransferClient() { shutdown(); }

    TransferClient(const TransferClient&) = delete;
    TransferClient& operator=(const TransferClient&) = delete;

    /// @brief Create the configuration file of the daemon.
    ///
    /// See: https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
    ///
    /// @param conf_file path of the configuration file
    void create_config_file(const std::string& conf_file) const {
        json::object config_info = {
            {"address", _server_address},
            {"port", _configured_port},
            {"log_directory", _daemon_folder.string()},
            {"log_level", _config.param("trsdk", "level")},
            {"fasp_runtime",
             {
                 {"use_embedded", true},
                 {"log",
                  {
                      {"dir", _daemon_folder.string()},
                      {"level", ascp_level(_config.param("trsdk", "ascp_level"))},
                  }},
             }},
        };
        if (!_runtime_dir.empty()) {
            config_info["runtime_dir"] = _runtime_dir.string();
        }
        std::ofstream file(conf_file);
        file << json::serialize(config_info);
        file.close();
        if (!file) {
            throw std::runtime_error("Failed to write file: " + conf_file);
        }
    }

    /// @brief Start the daemon, with its configuration, output and logs in a new folder of the log folder.
    void start_daemon() {
        // samples run at the same time do not share files
        _daemon_folder = _config.log_folder() / (_daemon_name + "." + random_uuid());
        create_private_folder(_daemon_folder);
        const std::string file_base = (_daemon_folder / _daemon_name).string();
        const std::string conf_file = file_base + ".conf";
        const std::string out_file = file_base + ".out";
        const std::string err_file = file_base + ".err";
        _daemon_log = file_base + ".log";
        if (_configured_port == 0) {
            // the daemon writes its port file in this folder: of this daemon only, readable only by the user
            _runtime_dir = _daemon_folder / "run";
            create_private_folder(_runtime_dir);
        }
        const std::string daemon_path = _config.get_path("sdk_daemon").string();
        const std::vector<std::string> arguments = {"--config", conf_file};
        log_dump("Daemon command", daemon_path + " " + boost::algorithm::join(arguments, " "));
        log_dump("Daemon out", out_file);
        log_dump("Daemon err", err_file);
        log_dump("Daemon log", _daemon_log);
        log_dump("Ascp log", (_daemon_folder / ASCP_LOG_FILE).string());
        create_config_file(conf_file);
        LOGGER(info) << "Starting daemon";
        // the files are created by the library, the standard input is not changed
        const process::filesystem::path out_path(out_file);
        const process::filesystem::path err_path(err_file);
        try {
            _daemon_process = std::make_unique<process::process>(_io_context, daemon_path, arguments,
                                                                 process::process_stdio{{}, out_path, err_path});
        } catch (const boost::system::system_error& e) {
            throw std::runtime_error("Failed to start daemon: " + e.code().message());
        }
        wait_daemon_listening();
    }

    /// @brief Wait for the daemon to listen, and get the port if dynamically allocated (port 0).
    ///
    /// With port 0, the daemon writes its port in a file of its `runtime_dir` once it listens.
    /// This requires transferd 1.1.7 or later.
    void wait_daemon_listening() {
        // fixed port: readiness is checked on connection
        if (_configured_port != 0) {
            return;
        }
        const auto deadline = Clock::now() + STARTUP_TIMEOUT;
        while (true) {
            check_daemon_running();
            const auto port = read_port_file(_runtime_dir);
            if (port) {
                _server_port = *port;
                return;
            }
            if (Clock::now() > deadline) {
                throw std::runtime_error("Port file not found in " + _runtime_dir.string() +
                                         ": transferd 1.1.7 or later is required");
            }
            std::this_thread::sleep_for(POLL_INTERVAL);
        }
    }

    /// @brief Throw an exception if the daemon exited.
    void check_daemon_running() {
        // `kill(pid, 0)` cannot be used: it also succeeds on an exited process, until the parent gets its exit code
        boost::system::error_code ec;
        if (!_daemon_process->running(ec)) {
            const int exit_code = _daemon_process->exit_code();
            _daemon_process.reset();
            throw std::runtime_error("Daemon exited with code " + std::to_string(exit_code) +
                                     ", see log: " + _daemon_log);
        }
    }

    /// @brief Connect to the daemon, and check that it answers.
    void connect_to_daemon() {
        const std::string channel_address = _server_address + ":" + std::to_string(_server_port);
        auto service =
            trapi::TransferService::NewStub(grpc::CreateChannel(channel_address, grpc::InsecureChannelCredentials()));
        grpc::ClientContext context;
        context.set_wait_for_ready(true);
        context.set_deadline(std::chrono::system_clock::now() + CONNECT_TIMEOUT);
        trapi::InstanceInfoResponse info;
        const grpc::Status status = service->GetInfo(&context, trapi::InstanceInfoRequest(), &info);
        // with a fixed port, another daemon may already use the port: then ours exited
        check_daemon_running();
        if (!status.ok()) {
            throw std::runtime_error("Failed to connect to daemon: " + channel_address);
        }
        _transfer_service = std::move(service);
        LOGGER(info) << "Connected to daemon: " << channel_address;
    }

    /// @brief Start the daemon and connect to it, if not already done.
    void startup() {
        if (_transfer_service) {
            return;
        }
        try {
            start_daemon();
            connect_to_daemon();
        } catch (...) {
            // do not leave the daemon running
            shutdown();
            throw;
        }
    }

    /// @brief Stop the daemon, if it was started, and delete its `runtime_dir`.
    ///
    /// A killed daemon does not delete its port file.
    void shutdown() {
        // this also closes the connection
        _transfer_service.reset();
        if (_daemon_process) {
            LOGGER(info) << "Stopping daemon";
            stop_process(*_daemon_process);
            _daemon_process.reset();
        }
        if (!_runtime_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(_runtime_dir, ec);
            _runtime_dir.clear();
        }
    }

    /// @brief Start the daemon if needed, start a transfer, and wait for its end.
    /// @param transfer_spec transfer spec
    void start_transfer_and_wait(const json::object& transfer_spec) {
        startup();
        log_dump("Transfer spec", transfer_spec);
        trapi::TransferRequest transfer_request;
        transfer_request.set_transfertype(trapi::FILE_REGULAR);
        transfer_request.mutable_config();
        transfer_request.set_transferspec(json::serialize(transfer_spec));
        // the destructor of the context stops monitoring, if the stream is still open
        grpc::ClientContext context;
        // start the transfer: the daemon sends an event on each change, until the end of the transfer
        const auto events = _transfer_service->StartTransferWithMonitor(&context, transfer_request);
        trapi::TransferResponse event;
        while (events->Read(&event)) {
            log_status(event.status(), event.transferinfo().averageratekbps());
            check_status(event);
            if (event.status() == trapi::COMPLETED) {
                return;
            }
        }
        const grpc::Status status = events->Finish();
        if (!status.ok()) {
            throw std::runtime_error("Transfer monitoring failed: " + status.error_message());
        }
        throw std::runtime_error("Transfer monitoring ended before transfer completion");
    }

private:
    const Configuration& _config;
    const std::string _daemon_name;
    std::string _server_address;
    int _configured_port;
    int _server_port;
    // used by the daemon process: declared before it
    boost::asio::io_context _io_context;
    std::unique_ptr<process::process> _daemon_process;
    std::unique_ptr<trapi::TransferService::Stub> _transfer_service;
    // folder of the configuration, output and logs of the daemon: a new one for each start
    std::filesystem::path _daemon_folder;
    std::string _daemon_log;
    // `runtime_dir` of the daemon, where it writes its port file: only with port 0
    std::filesystem::path _runtime_dir;
};
}  // namespace utils
