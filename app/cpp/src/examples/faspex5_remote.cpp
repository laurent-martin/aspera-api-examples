/// @file
/// @brief Faspex: send a package with a file of a shared folder (on the server) to a shared inbox.
///
/// The server transfers the file (remote transfer): no local transfer, no Transfer Daemon.
/// The files of the command line are not used.

#include <boost/algorithm/string/predicate.hpp>
#include <boost/json.hpp>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"

namespace json = boost::json;
using Clock = std::chrono::steady_clock;

// paths below the URL of Faspex
const std::string FASPEX_API_PATH = "/api/v5";
const std::string FASPEX_TOKEN_PATH = "/auth/token";
const std::string PACKAGE_NAME = "Sample package (remote files)";
// max wait time for the remote transfer
constexpr std::chrono::seconds REMOTE_TRANSFER_TIMEOUT{600};
// time between two checks of the remote transfer
constexpr std::chrono::seconds POLL_INTERVAL{1};

/// @brief Find a recipient by its name, with an exact match.
/// @param faspex_api REST client of Faspex
/// @param name name of the recipient
/// @param recipient_type type of the recipient: `user`, `shared_inbox`, `workgroup`, `distribution_list`...
/// @return recipient of a package: `name` and `recipient_type`
json::object lookup_recipient(const utils::Rest& faspex_api, const std::string& name,
                              const std::string& recipient_type) {
    // the query `q` also matches parts of names: keep exact matches (case-insensitive)
    const json::value response =
        faspex_api.read("contacts", {{"context", "packages"}, {"type[]", recipient_type}, {"q", name}});
    json::array matches;
    for (const auto& contact : response.at("contacts").as_array()) {
        if (boost::algorithm::iequals(utils::to_text(contact.at("name")), name)) {
            matches.push_back(contact);
        }
    }
    if (matches.size() != 1) {
        throw std::runtime_error("Found " + std::to_string(matches.size()) + " recipients of type " + recipient_type +
                                 " for " + name);
    }
    return {{"name", matches[0].at("name")}, {"recipient_type", matches[0].at("type")}};
}

/// @brief Find a shared folder by its name, with an exact match.
/// @param faspex_api REST client of Faspex
/// @param name name of the shared folder
/// @return identifier of the shared folder
json::value lookup_shared_folder(const utils::Rest& faspex_api, const std::string& name) {
    const json::value response = faspex_api.read("shared_folders");
    json::array matches;
    for (const auto& folder : response.at("shared_folders").as_array()) {
        if (utils::to_text(folder.at("name")) == name) {
            matches.push_back(folder);
        }
    }
    if (matches.size() != 1) {
        throw std::runtime_error("Found " + std::to_string(matches.size()) + " shared folders for " + name);
    }
    return matches[0].at("id");
}

/// @brief Wait for the end of the remote transfer of a package.
/// @param faspex_api REST client of Faspex
/// @param package_id identifier of the package
void wait_remote_transfer(const utils::Rest& faspex_api, const std::string& package_id) {
    const auto deadline = Clock::now() + REMOTE_TRANSFER_TIMEOUT;
    while (true) {
        const json::value details = faspex_api.read("packages/" + package_id + "/upload_details");
        const std::string status = utils::to_text(details.at("upload_status"));
        LOGGER(info) << "Remote transfer: " << status;
        if (status == "completed") {
            return;
        }
        if (status == "failed") {
            throw std::runtime_error("Remote transfer failed");
        }
        if (Clock::now() > deadline) {
            throw std::runtime_error("Remote transfer not completed after " +
                                     std::to_string(REMOTE_TRANSFER_TIMEOUT.count()) + " s");
        }
        std::this_thread::sleep_for(POLL_INTERVAL);
    }
}

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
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

    LOGGER(info) << "Getting recipient";
    const json::object recipient =
        lookup_recipient(faspex_api, config.param("faspex5", "shared_inbox"), "shared_inbox");

    LOGGER(info) << "Getting shared folder";
    const json::value folder_id = lookup_shared_folder(faspex_api, config.param("faspex5", "shared_folder_name"));

    // this allocates a folder for the package on the storage
    LOGGER(info) << "Creating package";
    const json::object package_request = {
        {"title", PACKAGE_NAME},
        {"recipients", json::array{recipient}},
    };
    const json::value package_info = faspex_api.create("packages", package_request);
    const std::string package_id = utils::to_text(package_info.at("id"));

    // the server transfers the file from the shared folder to the folder of the package
    LOGGER(info) << "Starting remote transfer";
    const json::object remote_request = {
        {"shared_folder_id", folder_id},
        {"paths", json::array{config.param("faspex5", "shared_folder_file")}},
    };
    faspex_api.create("packages/" + package_id + "/remote_transfer", remote_request);
    wait_remote_transfer(faspex_api, package_id);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
