/// @file
/// @brief HSTS: download a file with SSH credentials, display the progress, stop the transfer, then resume it.
///
/// The API of the daemon (gRPC) is called directly, to show the events of a transfer and how to stop it.
/// The file is a parameter of the configuration file. The files of the command line are not used.

#include <grpcpp/grpcpp.h>

#include <boost/json.hpp>
#include <boost/url/url.hpp>
#include <cstdint>
#include <ctime>
#include <optional>
#include <stdexcept>
#include <string>

// stub code generated from transferd.proto
#include "transferd.grpc.pb.h"
#include "utils/configuration.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;
namespace trapi = transferd::api;

// port of SSH on an HSTS, if not specified in the URL
constexpr int SSH_DEFAULT_PORT = 33001;
// low rate, to have the time to stop the transfer
constexpr int TARGET_RATE_KBPS = 10000;
// the first transfer is stopped after this number of bytes
constexpr std::int64_t STOP_AFTER_BYTES = 5000000;

/// @brief Start a transfer, display its progress, and wait for its end.
/// @param service client of the daemon API
/// @param t_spec transfer spec
/// @param stop_after stop the transfer after this number of bytes, or none
void download(trapi::TransferService::Stub* service, const json::object& t_spec,
              const std::optional<std::int64_t> stop_after = std::nullopt) {
    trapi::TransferRequest request;
    request.set_transfertype(trapi::FILE_REGULAR);
    request.mutable_config();
    request.set_transferspec(json::serialize(t_spec));
    bool stopping = false;
    // the daemon sends an event on each change, until the end of the transfer
    grpc::ClientContext context;
    const auto events = service->StartTransferWithMonitor(&context, request);
    trapi::TransferResponse event;
    while (events->Read(&event)) {
        const std::int64_t transferred = event.transferinfo().bytestransferred();
        LOGGER(info) << "Transfer: " << trapi::TransferStatus_Name(event.status()) << " " << transferred << " bytes";
        if (event.status() == trapi::COMPLETED) {
            return;
        }
        if (stopping && event.status() == trapi::CANCELED) {
            return;
        }
        utils::check_status(event);
        if (stop_after && !stopping && transferred >= *stop_after) {
            LOGGER(info) << "Stopping transfer";
            trapi::StopTransferRequest stop_request;
            stop_request.add_transferid(event.transferid());
            grpc::ClientContext stop_context;
            trapi::StopTransferResponse stop_response;
            const grpc::Status status = service->StopTransfer(&stop_context, stop_request, &stop_response);
            if (!status.ok()) {
                throw std::runtime_error("Failed to stop transfer: " + status.error_message());
            }
            stopping = true;
        }
    }
    const grpc::Status status = events->Finish();
    if (!status.ok()) {
        throw std::runtime_error("Transfer monitoring failed: " + status.error_message());
    }
    throw std::runtime_error("Transfer monitoring ended before transfer completion");
}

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
    const std::string folder_name = "server_resume_" + std::to_string(std::time(nullptr));
    const json::object t_spec = {
        {"direction", "receive"},
        {"remote_host", server_url.host()},
        {"ssh_port", server_url.has_port() ? server_url.port_number() : SSH_DEFAULT_PORT},
        {"remote_user", config.param("server", "username")},
        {"remote_password", config.param("server", "password")},
        // new folder on this computer: the file must not already exist
        {"destination_root", (config.log_folder() / folder_name).string()},
        {"create_dir", true},
        {"paths", json::array{source}},
        {"target_rate_kbps", TARGET_RATE_KBPS},
        // resume: keep the part of the file already received, after a quick check of its content
        {"resume_policy", "sparse_checksum"},
    };

    transfer_client.startup();

    LOGGER(info) << "Downloading file";
    download(transfer_client.transfer_service(), t_spec, STOP_AFTER_BYTES);

    // same transfer spec: the file continues from a point just before the stop, not from the start
    LOGGER(info) << "Resuming download";
    download(transfer_client.transfer_service(), t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
