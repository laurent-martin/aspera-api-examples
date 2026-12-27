/// @file
/// @brief Faspex: download the files of the last package received.
///
/// To have a package to receive, first execute the sample `faspex5`: it sends a package to myself.
/// The files of the command line are not used.

#include <algorithm>
#include <boost/json.hpp>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;
using Clock = std::chrono::steady_clock;

// paths below the URL of Faspex
const std::string FASPEX_API_PATH = "/api/v5";
const std::string FASPEX_TOKEN_PATH = "/auth/token";
// status of a package that will never be available
const std::vector<std::string> PACKAGE_FAILED = {"failed", "file_processing_failed", "file_processing_timed_out",
                                                 "incorrect_transfer_spec", "deleted"};
// max wait time for the package
constexpr std::chrono::seconds PACKAGE_TIMEOUT{300};
// time between two checks of the package
constexpr std::chrono::seconds POLL_INTERVAL{5};

/// @brief Wait until the files of a package are available.
/// @param faspex_api REST client of Faspex
/// @param package_id identifier of the package
void wait_package(const utils::Rest& faspex_api, const std::string& package_id) {
    const auto deadline = Clock::now() + PACKAGE_TIMEOUT;
    while (true) {
        const json::value package = faspex_api.read("packages/" + package_id);
        const std::string status = utils::to_text(package.at("status"));
        LOGGER(info) << "Package: " << status;
        if (status == "completed") {
            return;
        }
        if (std::find(PACKAGE_FAILED.begin(), PACKAGE_FAILED.end(), status) != PACKAGE_FAILED.end()) {
            throw std::runtime_error("Package not available: " + status);
        }
        if (Clock::now() > deadline) {
            throw std::runtime_error("Package not available after " + std::to_string(PACKAGE_TIMEOUT.count()) + " s");
        }
        std::this_thread::sleep_for(POLL_INTERVAL);
    }
}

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

    // the inbox has the packages received by the user, the last one first
    LOGGER(info) << "Getting last package";
    const json::value inbox = faspex_api.read("inbox/packages", {{"limit", 1}});
    const json::array& packages = inbox.at("packages").as_array();
    if (packages.empty()) {
        throw std::runtime_error("No package received");
    }
    const std::string package_id = utils::to_text(packages[0].at("id"));

    // after the upload, Faspex processes the package: this can take one minute
    LOGGER(info) << "Waiting for package";
    wait_package(faspex_api, package_id);

    // no list of files in the request: all files of the package
    // transfer_type=connect: transfer spec for a web client, also usable by the Transfer Daemon
    LOGGER(info) << "Getting transfer spec";
    const std::string endpoint = "packages/" + package_id + "/transfer_spec/download";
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
