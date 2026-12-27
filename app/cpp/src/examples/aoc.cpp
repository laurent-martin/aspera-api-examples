/// @file
/// @brief Aspera on Cloud (AoC): send a package with local files to a shared inbox of a workspace.

#include <boost/json.hpp>
#include <boost/url/url.hpp>
#include <stdexcept>
#include <string>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

// API of AoC: https://developer.ibm.com/apis/catalog?search=%22aspera%20on%20cloud%20api%22
const std::string AOC_API_URL = "https://api.ibmaspera.com/api/v1";
const std::string AOC_TOKEN_AUDIENCE = "https://api.asperafiles.com/api/v1/oauth2/token";
const std::string PACKAGE_NAME = "Sample package";
// number of parallel transfer sessions (typically, 1)
constexpr int TRANSFER_SESSIONS = 1;
// files of at least this size, in bytes, are split between sessions
constexpr int MULTI_SESSION_THRESHOLD = 500000;

/// @brief Find a resource of AoC by its name.
/// @param aoc_api REST client of AoC
/// @param endpoint type of resource: `workspaces`, `dropboxes`...
/// @param name name of the resource
/// @param query additional query parameters, or none (empty)
/// @return information about the resource
json::object lookup_by_name(const utils::Rest& aoc_api, const std::string& endpoint, const std::string& name,
                            json::object query = {}) {
    // `name` is the exact name: `q` would also find the names that contain this text
    query["name"] = name;
    const json::value response = aoc_api.read(endpoint, query);
    const json::array& resources = response.as_array();
    if (resources.size() != 1) {
        throw std::runtime_error("Found " + std::to_string(resources.size()) + " " + endpoint + " for " + name);
    }
    return resources[0].as_object();
}

/// @brief Generate the transfer cookie of AoC, that identifies the application and the user.
///
/// It is not an HTTP cookie, but a text attached to the transfer, for monitoring. Base64 does not hide its content.
///
/// @param app AoC application, e.g. `packages`
/// @param user_name name of the user
/// @param user_id identifier of the user: email
/// @return cookie
std::string generate_cookie(const std::string& app, const std::string& user_name, const std::string& user_id) {
    return "aspera.aoc:" + utils::base64_encode(app) + ":" + utils::base64_encode(user_name) + ":" +
           utils::base64_encode(user_id);
}

/// @brief Run the sample.
/// @param config configuration of the samples
void sample(const utils::Configuration& config) {
    // the destructor stops the daemon
    utils::TransferClient transfer_client(config);

    // URL of the organization: https://<ORG>.ibmaspera.com
    const std::string host = boost::urls::url(config.param("aoc", "url")).host();
    const std::string organization = host.substr(0, host.find('.'));
    utils::Rest aoc_api(AOC_API_URL);
    aoc_api.set_auth_bearer({
        {"token_url", AOC_API_URL + "/oauth2/" + organization + "/token"},
        {"private_key", config.param("aoc", "private_key")},
        {"client_id", config.param("aoc", "client_id")},
        {"client_secret", config.param("aoc", "client_secret")},
        {"iss", config.param("aoc", "client_id")},
        {"aud", AOC_TOKEN_AUDIENCE},
        {"sub", config.param("aoc", "username")},
        {"org", organization},
    });
    aoc_api.set_default_scope("user:all");

    LOGGER(info) << "Getting user information";
    const json::value user_info = aoc_api.read("self");

    LOGGER(info) << "Getting workspace";
    const json::object workspace_info = lookup_by_name(aoc_api, "workspaces", config.param("aoc", "workspace"));

    // a shared inbox is a `dropbox` in the API
    LOGGER(info) << "Getting shared inbox";
    const json::object dropbox_info = lookup_by_name(aoc_api, "dropboxes", config.param("aoc", "shared_inbox"),
                                                     {{"current_workspace_id", workspace_info.at("id")}});

    // this allocates a folder for the package on the storage
    LOGGER(info) << "Creating package";
    const json::object recipient = {{"id", dropbox_info.at("id")}, {"type", "dropbox"}};
    const json::object package_request = {
        {"workspace_id", workspace_info.at("id")},
        {"recipients", json::array{recipient}},
        {"name", PACKAGE_NAME},
        {"note", "My package note"},
        // these two parameters can also be set later, with PUT packages/<id>
        {"sent", true},
        {"transfers_expected", TRANSFER_SESSIONS},
    };
    const json::value package_info = aoc_api.create("packages", package_request);

    // the node is the HSTS of the package
    LOGGER(info) << "Getting node information";
    const json::value node_info = aoc_api.read("nodes/" + utils::to_text(package_info.at("node_id")));

    // AoC does not provide the transfer spec: the client builds it, with a bearer token for the node
    // tags of the transfer spec:
    // - `node`: mandatory, HSTS authorizes the bearer token for this access key and folder
    // - `app`, `files`: mandatory, AoC links the transfer to the package
    // - `usage_id`: optional, the node counts the transferred bytes per usage ID
    // - `xfer_retry`: optional, time in seconds during which the client may retry a failed transfer
    // for a download: `receive`, and tags `package_operation`: `download`, `files_transfer_action`: `download_package`
    LOGGER(info) << "Getting transfer spec";
    const std::string node_scope = "node." + utils::to_text(node_info.at("access_key")) + ":user:all";
    json::object t_spec = {
        {"direction", "send"},
        {"remote_host", node_info.at("host")},
        // always `xfer` for AoC: the token gives the rights
        {"remote_user", "xfer"},
        // default ports of HSTS: the AoC API does not give the ports of the node
        {"ssh_port", 33001},
        {"fasp_port", 33001},
        {"token", aoc_api.bearer_authorization(node_scope)},
        {"cookie",
         generate_cookie("packages", utils::to_text(user_info.at("name")), utils::to_text(user_info.at("email")))},
        // the destination is a folder: create it if it does not exist
        {"create_dir", true},
        // 100 Mbps: adapt it to your network
        {"target_rate_kbps", 100000},
        {"tags",
         {
             {"aspera",
              {
                  {"app", "packages"},
                  {"files",
                   {
                       {"node_id", node_info.at("id")},
                       {"package_id", package_info.at("id")},
                       {"package_name", package_info.at("name")},
                       {"package_operation", "upload"},
                       {"files_transfer_action", "upload_package"},
                       {"workspace_name", workspace_info.at("name")},
                       {"workspace_id", workspace_info.at("id")},
                   }},
                  {"node",
                   {
                       {"access_key", node_info.at("access_key")},
                       {"file_id", package_info.at("contents_file_id")},
                   }},
                  {"usage_id", "aspera.files.workspace." + utils::to_text(workspace_info.at("id"))},
                  {"xfer_retry", 3600},
              }},
         }},
    };
    if (TRANSFER_SESSIONS != 1) {
        t_spec["multi_session"] = TRANSFER_SESSIONS;
        t_spec["multi_session_threshold"] = MULTI_SESSION_THRESHOLD;
    }
    config.add_sources(t_spec, "paths");

    LOGGER(info) << "Uploading files";
    transfer_client.start_transfer_and_wait(t_spec);
}

int main(int argc, char* argv[]) { return utils::run_sample(argc, argv, sample); }
