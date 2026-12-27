/// @file
/// @brief Faspex: download the files of the last package received.
///
/// To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
/// The files of the command line are not used.

#include <boost/json.hpp>
#include <stdexcept>
#include <string>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

// paths below the URL of Faspex
const std::string FASPEX_API_PATH = "/api/v5";
const std::string FASPEX_TOKEN_PATH = "/auth/token";

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // the destructor stops the daemon
    utils::TransferClient transfer_client(config);

    const std::string faspex_url = config.param("faspex5", "url");
    utils::Rest faspex_api(faspex_url + FASPEX_API_PATH);
    faspex_api.set_verify(config.param<bool>("faspex5", "verify", true));
    faspex_api.set_auth_bearer({
        {"token_url", faspex_url + FASPEX_TOKEN_PATH},
        {"key_pem_path", config.param("faspex5", "private_key")},
        {"client_id", config.param("faspex5", "client_id")},
        {"client_secret", config.param("faspex5", "client_secret")},
        {"iss", config.param("faspex5", "client_id")},
        {"aud", config.param("faspex5", "client_id")},
        {"sub", "user:" + config.param("faspex5", "username")},
    });
    faspex_api.set_default_scope();

    // the inbox has the packages received by the user, the last one first
    LOGGER(info) << "Getting last package";
    const json::value inbox = faspex_api.read("inbox/packages", {{"status", "completed"}, {"limit", 1}});
    const json::array& packages = inbox.at("packages").as_array();
    if (packages.empty()) {
        throw std::runtime_error("No package received");
    }

    // no list of files in the request: all files of the package
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    LOGGER(info) << "Getting transfer spec";
    const std::string endpoint = "packages/" + utils::to_text(packages[0].at("id")) + "/transfer_spec/download";
    json::object t_spec =
        faspex_api.create(endpoint, json::object(), {{"transfer_type", "connect"}, {"type", "received"}}).as_object();
    // not used by the Transfer Daemon (`stable_erase` keeps the order of the other parameters)
    t_spec.stable_erase("authentication");
    // folder on this computer: use an absolute path, a relative one starts from the current folder of `transferd`
    t_spec["destination_root"] = config.log_folder().string();

    LOGGER(info) << "Downloading files";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
