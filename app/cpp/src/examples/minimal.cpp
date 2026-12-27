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
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// stub code generated from transferd.proto
#include "transferd.grpc.pb.h"
#include "utils/configuration.hpp"

namespace json = boost::json;
namespace process = boost::process;
namespace trapi = transferd::api;

// address of the gRPC API, set in the default configuration file of the SDK: etc/transferd.json
const std::string DAEMON_ADDRESS = "127.0.0.1:55002";
// max wait time for the connection to the daemon
constexpr std::chrono::seconds CONNECT_TIMEOUT{10};

/// @brief Connect to the daemon, start the transfer, and follow it until its end.
/// @param config configuration of the samples
/// @param daemon_out output file of the daemon
void transfer(const utils::Configuration& config, const std::string& daemon_out) {
    // 2. Connect to the gRPC API of the daemon
    const auto channel = grpc::CreateChannel(DAEMON_ADDRESS, grpc::InsecureChannelCredentials());
    if (!channel->WaitForConnected(std::chrono::system_clock::now() + CONNECT_TIMEOUT)) {
        throw std::runtime_error("Failed to connect to daemon: " + DAEMON_ADDRESS + ", see: " + daemon_out);
    }
    const auto client = trapi::TransferService::NewStub(channel);
    LOGGER(info) << "Connected to daemon: " << DAEMON_ADDRESS;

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
    // 1. Start the Transfer Daemon. Without option, transferd reads etc/transferd.json of the SDK.
    //    In production, the daemon can also run as a service, started separately.
    const std::string daemon_out = (std::filesystem::temp_directory_path() / "transferd_minimal.out").string();
    LOGGER(info) << "Starting daemon";
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> out(std::fopen(daemon_out.c_str(), "w"), std::fclose);
    if (!out) {
        throw std::runtime_error("Failed to open file: " + daemon_out);
    }
    boost::asio::io_context io_context;
    process::process daemon(io_context, config.get_path("sdk_daemon").string(), std::vector<std::string>{},
                            process::process_stdio{{}, out.get(), out.get()});
    std::exception_ptr error;
    try {
        transfer(config, daemon_out);
    } catch (...) {
        error = std::current_exception();
    }
    // 5. Stop the daemon: transferd stops cleanly on SIGINT (Windows has no SIGINT for child processes: terminate)
    LOGGER(info) << "Stopping daemon";
    boost::system::error_code ec;
#ifdef _WIN32
    daemon.terminate(ec);
#else
    daemon.interrupt(ec);
#endif
    daemon.wait(ec);
    if (error) {
        std::rethrow_exception(error);
    }
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
