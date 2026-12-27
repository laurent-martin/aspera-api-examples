/// @file
/// @brief HSTS with the Node API: upload files with a transfer spec V2.
///
/// The Transfer Daemon calls the Node API to get the authorization: the sample does not call it.

#include <boost/json.hpp>

#include "utils/configuration.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // the destructor stops the daemon
    utils::TransferClient transfer_client(config);

    const json::object authorization_header = {
        {"key", "Authorization"},
        {"value", utils::basic_authorization(config.param("node", "username"), config.param("node", "password"))},
    };
    json::object t_spec = {
        {"direction", "send"},
        {"session_initiation",
         {
             {"node_api",
              {
                  {"url", config.param("node", "url")},
                  {"headers", json::array{authorization_header}},
              }},
         }},
        {"assets", json::object{{"destination_root", config.param("node", "folder_upload")}}},
    };
    config.add_sources(t_spec, "assets.paths");

    LOGGER(info) << "Uploading files";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
