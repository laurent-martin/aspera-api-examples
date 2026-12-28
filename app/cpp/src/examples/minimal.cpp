/// @file
/// @brief HSTS: upload files with SSH credentials, with the Transfer Daemon API only (gRPC).
///
/// Read this sample first: the other samples use the helper class TransferClient, which does the same steps.
/// The class Configuration only reads the parameters of the test environment:
/// replace config.param(...) with your values.

#include <grpcpp/grpcpp.h>

#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>
#include <boost/process.hpp>
#include <boost/url/url.hpp>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// stub code generated from transferd.proto
#include "transferd.grpc.pb.h"
#include "utils/configuration.hpp"

namespace json = boost::json;
namespace process = boost::process;
namespace trapi = transferd::api;

// address where the daemon listens: only this computer can connect
const std::string DAEMON_ADDRESS = "127.0.0.1";
// max wait time for the start of the daemon
constexpr std::chrono::seconds STARTUP_TIMEOUT{10};
// time between two checks of the start of the daemon
constexpr std::chrono::milliseconds POLL_INTERVAL{100};

/// @brief Connect to the daemon, start the transfer, and follow it until its end.
/// @param config configuration of the samples
/// @param daemon daemon process
/// @param daemon_folder `runtime_dir` of the daemon
/// @param daemon_out output file of the daemon
void transfer(const utils::Configuration& config, process::process& daemon, const std::filesystem::path& daemon_folder,
              const std::string& daemon_out) {
    // 2. Connect to the gRPC API of the daemon.
    //    Once the daemon listens, it creates the file transferd.<port>.optport in runtime_dir.
    //    On Windows, its name is transferd.exe.<port>.optport: the port is just before the extension.
    const auto deadline = std::chrono::steady_clock::now() + STARTUP_TIMEOUT;
    std::filesystem::path port_file;
    while (port_file.empty()) {
        for (const auto& entry : std::filesystem::directory_iterator(daemon_folder)) {
            if (entry.path().extension() == ".optport") {
                port_file = entry.path();
            }
        }
        if (port_file.empty()) {
            boost::system::error_code ec;
            if (!daemon.running(ec) || std::chrono::steady_clock::now() > deadline) {
                throw std::runtime_error("Failed to start daemon, see: " + daemon_out);
            }
            std::this_thread::sleep_for(POLL_INTERVAL);
        }
    }
    // without its extension, the name ends with `.<port>`
    const std::string daemon_port = port_file.stem().extension().string().substr(1);
    LOGGER(info) << "Connecting to daemon: " << DAEMON_ADDRESS << ":" << daemon_port;
    const auto channel = grpc::CreateChannel(DAEMON_ADDRESS + ":" + daemon_port, grpc::InsecureChannelCredentials());
    const auto client = trapi::TransferService::NewStub(channel);

    // 3. Build the transfer spec: upload (send) with SSH credentials
    const boost::urls::url server_url(config.param("server", "url"));
    json::object t_spec = {
        {"direction", "send"},
        {"remote_host", server_url.host()},
        {"ssh_port", server_url.port_number()},
        {"remote_user", config.param("server", "username")},
        {"remote_password", config.param("server", "password")},
        {"destination_root", config.param("server", "folder_upload")},
    };
    // files to transfer: arguments of the command line, `paths` is a list of objects with `source`
    config.add_sources(t_spec, "paths");

    // 4. Start the transfer and follow it: the daemon sends an event on each change, until the end of the transfer
    LOGGER(info) << "Uploading files";
    trapi::TransferRequest request;
    request.set_transfertype(trapi::FILE_REGULAR);
    request.mutable_config();
    request.set_transferspec(json::serialize(t_spec));
    grpc::ClientContext context;
    const auto events = client->StartTransferWithMonitor(&context, request);
    trapi::TransferResponse event;
    while (events->Read(&event)) {
        const auto status = event.status();
        LOGGER(info) << "Transfer: " << trapi::TransferStatus_Name(status) << " "
                     << event.transferinfo().bytestransferred() << " bytes";
        if (status == trapi::COMPLETED) {
            return;
        }
        if (status == trapi::FAILED || status == trapi::CANCELED || status == trapi::UNKNOWN_STATUS) {
            // the cause of an error is in error, or else in transferInfo
            const std::string& error = event.error().description();
            const std::string& cause = error.empty() ? event.transferinfo().errordescription() : error;
            throw std::runtime_error("Transfer failed: " + utils::mask_secrets(cause));
        }
    }
    // the stream ended before the end of the transfer
    const grpc::Status status = events->Finish();
    if (!status.ok()) {
        throw std::runtime_error("Transfer monitoring failed: " + status.error_message());
    }
    throw std::runtime_error("Transfer monitoring ended before transfer completion");
}

/// @brief Start the daemon, transfer the files, and stop the daemon.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // 1. Start the Transfer Daemon, with its configuration and output in a new folder.
    //    With port 0, it chooses a free port: several daemons can run at the same time (transferd 1.1.7 or later).
    //    In production, the daemon can also run as a service, started separately, with a fixed port.
    const auto daemon_folder = std::filesystem::temp_directory_path() / ("transferd." + utils::random_uuid());
    std::filesystem::create_directory(daemon_folder);
    std::filesystem::permissions(daemon_folder, std::filesystem::perms::owner_all);
    const std::string daemon_conf = (daemon_folder / "transferd.conf").string();
    const std::string daemon_out = (daemon_folder / "transferd.out").string();
    std::ofstream conf_file(daemon_conf);
    conf_file << json::serialize(
        json::object{{"address", DAEMON_ADDRESS}, {"port", 0}, {"runtime_dir", daemon_folder.string()}});
    conf_file.close();
    if (!conf_file) {
        throw std::runtime_error("Failed to write file: " + daemon_conf);
    }
    LOGGER(info) << "Starting daemon";
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> out(std::fopen(daemon_out.c_str(), "w"), std::fclose);
    if (!out) {
        throw std::runtime_error("Failed to open file: " + daemon_out);
    }
    boost::asio::io_context io_context;
    process::process daemon(io_context, config.get_path("sdk_daemon").string(),
                            std::vector<std::string>{"--config", daemon_conf},
                            process::process_stdio{{}, out.get(), out.get()});
    std::exception_ptr error;
    try {
        transfer(config, daemon, daemon_folder, daemon_out);
    } catch (...) {
        error = std::current_exception();
    }
    // 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
    LOGGER(info) << "Stopping daemon";
    boost::system::error_code ec;
#ifdef _WIN32
    daemon.terminate(ec);
#else
    // no signal to a daemon which already exited
    if (daemon.running(ec)) {
        daemon.interrupt(ec);
    }
#endif
    daemon.wait(ec);
    if (error) {
        std::rethrow_exception(error);
    }
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
