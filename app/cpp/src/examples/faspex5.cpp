/// @file
/// @brief Faspex: send a package with local files to myself.

#include <boost/json.hpp>
#include <string>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

// paths below the URL of Faspex
const std::string FASPEX_API_PATH = "/api/v5";
const std::string FASPEX_TOKEN_PATH = "/auth/token";
const std::string PACKAGE_NAME = "Sample package";
// number of parallel transfer sessions (typically, 1)
constexpr int TRANSFER_SESSIONS = 1;
// files of at least this size, in bytes, are split between sessions
constexpr int MULTI_SESSION_THRESHOLD = 500000;

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // the destructor stops the daemon
    utils::TransferClient transfer_client(config);

    const std::string faspex_url = config.param("faspex5", "url");
    utils::Rest faspex_api(faspex_url + FASPEX_API_PATH);
    faspex_api.set_verify(config.verify("faspex5"));
    faspex_api.set_auth_bearer({
        {"token_url", faspex_url + FASPEX_TOKEN_PATH},
        {"private_key", config.param("faspex5", "private_key")},
        {"client_id", config.param("faspex5", "client_id")},
        {"client_secret", config.param("faspex5", "client_secret")},
        {"iss", config.param("faspex5", "client_id")},
        // for Faspex, the audience is also the client ID
        {"aud", config.param("faspex5", "client_id")},
        // `user:` asks for a token of this user
        {"sub", "user:" + config.param("faspex5", "username")},
    });
    faspex_api.set_default_scope();

    // this allocates a folder for the package on the storage
    // the type of a recipient is `user` by default: see faspex5_remote for a shared inbox
    LOGGER(info) << "Creating package";
    const json::object recipient = {{"name", config.param("faspex5", "username")}};
    const json::object package_request = {
        {"title", PACKAGE_NAME},
        {"recipients", json::array{recipient}},
    };
    const json::value package_info = faspex_api.create("packages", package_request);

    LOGGER(info) << "Getting transfer spec";
    // the list of files is needed twice: here by Faspex, and below, in the transfer spec, by the Transfer Daemon
    json::object upload_request;
    config.add_sources(upload_request, "paths");
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    const std::string endpoint = "packages/" + utils::to_text(package_info.at("id")) + "/transfer_spec/upload";
    json::object t_spec = faspex_api.create(endpoint, upload_request, {{"transfer_type", "connect"}}).as_object();
    // not used by the Transfer Daemon (`stable_erase` keeps the order of the other parameters)
    t_spec.stable_erase("authentication");
    if (TRANSFER_SESSIONS != 1) {
        t_spec["multi_session"] = TRANSFER_SESSIONS;
        t_spec["multi_session_threshold"] = MULTI_SESSION_THRESHOLD;
    }
    config.add_sources(t_spec, "paths");

    LOGGER(info) << "Uploading files";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
