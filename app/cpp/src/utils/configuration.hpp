/// @file
/// @brief Configuration of the samples: parameters, paths of the project, files to transfer, and logs.
#pragma once

#include <openssl/evp.h>
#include <yaml-cpp/yaml.h>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/json.hpp>
#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/sources/severity_logger.hpp>
#include <boost/log/trivial.hpp>
#include <boost/log/utility/setup/console.hpp>
#include <boost/regex.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

/// @brief Log a message, e.g. `LOGGER(info) << "Uploading files";`
#define LOGGER(level) BOOST_LOG_SEV(utils::logger, boost::log::trivial::level)

namespace utils {
namespace json = boost::json;
using LogLevel = boost::log::trivial::severity_level;

// file with the paths of the project, relative to the main folder
inline const std::string PATHS_FILE_REL = "config/paths.yaml";
// environment variable with the main folder of the repository, optional
inline const std::string DIR_TOP_VAR = "DIR_TOP";
// values of `misc.level` in the configuration file
inline const std::map<std::string, LogLevel> LOG_LEVELS = {
    {"debug", LogLevel::debug},
    {"info", LogLevel::info},
    {"warning", LogLevel::warning},
    {"error", LogLevel::error},
};
// end of the names of secrets, case-insensitive
inline const std::string SECRET_NAMES =
    "(?:assertion|authorization|api_?key|passphrase|password|private_key|secret|token)";
// content of a JSON string, not empty, with escaped characters
// `*+` does not keep the previous positions of the repetition: the memory used does not depend on the size of the text
inline const std::string JSON_STRING = R"((?:[^"\\]|\\.)[^"\\]*+(?:\\.[^"\\]*+)*+)";
// content of a JSON string that contains the name of a secret
inline const std::string JSON_SECRET_NAME = R"((?=[^"]*)" + SECRET_NAMES + R"()[^"]*+)";
// secrets in logs: each alternative keeps the text around the secret
inline const boost::regex SECRETS_REGEX(
    // JSON: "password": "<secret>"
    R"(("[^"]*)" + SECRET_NAMES + R"("\s*:\s*"))" + JSON_STRING +
        // JSON, header in transfer spec V2: "key": "Authorization", "value": "<secret>"
        R"(|("key"\s*:\s*")" + JSON_SECRET_NAME + R"("\s*,\s*"value"\s*:\s*"))" + JSON_STRING +
        // same, in the other order
        R"(|("value"\s*:\s*"))" + JSON_STRING + R"(("\s*,\s*"key"\s*:\s*")" + JSON_SECRET_NAME + R"("))" +
        // form parameters: client_secret=<secret>&
        "|(" + SECRET_NAMES + R"(=)[^&\s"]+)" +
        // XML: <Secret><secret></Secret>
        R"(|(<\w*)" + SECRET_NAMES + ">)[^<]+",
    boost::regex::perl | boost::regex::icase);
// logger of the samples
inline boost::log::sources::severity_logger<LogLevel> logger;
// set from the configuration file (misc.show_secrets)
inline bool show_secrets = false;

/// @brief Set up logs on the standard error output: level, and message.
inline void init_log() {
    boost::log::core::get()->remove_all_sinks();
    boost::log::add_console_log(std::cerr)->set_formatter(
        [](const boost::log::record_view& record, boost::log::formatting_ostream& stream) {
            const auto level = record[boost::log::trivial::severity];
            const std::string level_name = level ? boost::log::trivial::to_string(*level) : "";
            stream << std::setw(8) << std::left << boost::algorithm::to_upper_copy(level_name) << " "
                   << record[boost::log::expressions::smessage];
        });
}

/// @brief Find the main folder of the repository.
///
/// It is the environment variable `DIR_TOP` if set,
/// else the first folder containing `config/paths.yaml`, from the current folder up.
///
/// @return absolute path of the main folder
inline std::filesystem::path find_top_folder() {
    const char* const dir_top = std::getenv(DIR_TOP_VAR.c_str());
    if (dir_top != nullptr && *dir_top != '\0') {
        const auto top_folder = std::filesystem::absolute(dir_top).lexically_normal();
        if (!std::filesystem::is_directory(top_folder)) {
            throw std::runtime_error("Folder not found: " + top_folder.string());
        }
        return top_folder;
    }
    auto folder = std::filesystem::current_path();
    while (!std::filesystem::is_regular_file(folder / PATHS_FILE_REL)) {
        if (folder == folder.parent_path()) {
            throw std::runtime_error("Main folder not found: run from inside the repository, or set " + DIR_TOP_VAR);
        }
        folder = folder.parent_path();
    }
    return folder;
}

/// @brief Hide secrets in text for logs, unless configured to show them.
/// @param text text that may contain secrets
/// @return text with hidden secrets
inline std::string mask_secrets(const std::string& text) {
    if (show_secrets) {
        return text;
    }
    return boost::regex_replace(text, SECRETS_REGEX, "$1$2$3$5$6***$4");
}

/// @brief Log a named value: objects are displayed in JSON, and secrets are hidden.
/// @param name name of the value
/// @param value value to log: a string, or an object displayed in JSON
/// @param level log level, debug by default
template <typename T>
void log_dump(const std::string& name, const T& value, const LogLevel level = LogLevel::debug) {
    // the message is evaluated only if the level is enabled
    if constexpr (std::is_convertible_v<T, std::string>) {
        BOOST_LOG_SEV(logger, level) << name << ": " << mask_secrets(value);
    } else {
        BOOST_LOG_SEV(logger, level) << name << ": " << mask_secrets(json::serialize(value));
    }
}

/// @brief Encode text in base64.
/// @param text text to encode
/// @return base64 string
inline std::string base64_encode(const std::string& text) {
    std::string encoded(4 * ((text.size() + 2) / 3), '\0');
    EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()),
                    reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
    return encoded;
}

/// @brief Create the value of an HTTP Basic Authorization header.
/// @param username user name
/// @param password password
/// @return header value: `Basic <base64>`
inline std::string basic_authorization(const std::string& username, const std::string& password) {
    return "Basic " + base64_encode(username + ":" + password);
}

/// @brief Generate a random unique identifier.
/// @return UUID
inline std::string random_uuid() { return boost::uuids::to_string(boost::uuids::random_generator()()); }

/// @brief Configuration of the samples.
///
/// It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
class Configuration {
public:
    /// @brief Read the configuration file, and set up logs.
    /// @param argc number of command line arguments
    /// @param argv command line arguments: files to transfer
    Configuration(const int argc, const char* const argv[])
        : _file_list(argv + 1, argv + argc), _log_folder(std::filesystem::temp_directory_path()) {
        if (_file_list.empty()) {
            throw std::invalid_argument("Missing arguments: files to transfer");
        }
        _top_folder = find_top_folder();
        _paths = YAML::LoadFile((_top_folder / PATHS_FILE_REL).string());
        _config = YAML::LoadFile(get_path("main_config").string());
        const auto level_name = param("misc", "level", "info");
        const auto level = LOG_LEVELS.find(level_name);
        if (level == LOG_LEVELS.end()) {
            throw std::invalid_argument("Invalid log level: " + level_name);
        }
        show_secrets = param<bool>("misc", "show_secrets", false);
        boost::log::core::get()->set_filter(boost::log::trivial::severity >= level->second);
    }

    /// @brief Get the folder where the transfer daemon writes its files.
    /// @return path of the folder
    const std::filesystem::path& log_folder() const { return _log_folder; }

    /// @brief Get the files to transfer, from the command line arguments.
    /// @return paths of the files
    const std::vector<std::string>& file_list() const { return _file_list; }

    /// @brief Get a parameter from the configuration file.
    /// @tparam T type of the parameter: string by default
    /// @param section section in the configuration file
    /// @param name name of the parameter in the section
    /// @param default_value value if the parameter is not set, else the parameter is mandatory
    /// @return value of the parameter
    // with `common_type_t`, T is never deduced from the default value
    template <typename T = std::string>
    T param(const std::string& section, const std::string& name,
            const std::optional<std::common_type_t<T>>& default_value = std::nullopt) const {
        const YAML::Node parameters = _config[section];
        if (parameters && parameters.IsMap()) {
            const YAML::Node value = parameters[name];
            if (value && !value.IsNull()) {
                return value.as<T>();
            }
        }
        if (!default_value) {
            throw std::runtime_error("Configuration parameter not found: " + section + "." + name);
        }
        return *default_value;
    }

    /// @brief Get the path of an item of the project, from the paths file.
    /// @param name name of the item in the paths file
    /// @return absolute path of the item, that must exist
    std::filesystem::path get_path(const std::string& name) const {
        const YAML::Node relative_path = _paths[name];
        if (!relative_path) {
            throw std::runtime_error("Path not found in " + PATHS_FILE_REL + ": " + name);
        }
        const auto item_path = _top_folder / relative_path.as<std::string>();
        if (!std::filesystem::exists(item_path)) {
            throw std::runtime_error("File not found: " + item_path.string());
        }
        return item_path;
    }

    /// @brief Add the files to transfer, from the command line arguments, to the transfer spec.
    /// @param t_spec transfer spec to modify
    /// @param path path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
    void add_sources(json::object& t_spec, const std::string& path) const {
        std::vector<std::string> keys;
        boost::algorithm::split(keys, path, boost::algorithm::is_any_of("."));
        const std::string last = keys.back();
        keys.pop_back();
        json::object* node = &t_spec;
        for (const auto& key : keys) {
            json::value* const child = node->if_contains(key);
            if (child == nullptr || !child->is_object()) {
                throw std::invalid_argument("Invalid path in transfer spec: " + path);
            }
            node = &child->as_object();
        }
        json::array sources;
        for (const auto& file : _file_list) {
            sources.push_back(json::object{{"source", file}});
        }
        (*node)[last] = sources;
    }

private:
    const std::vector<std::string> _file_list;
    const std::filesystem::path _log_folder;
    std::filesystem::path _top_folder;
    YAML::Node _paths;
    YAML::Node _config;
};

/// @brief Main function of the samples: run a sample, and log its error.
/// @param argc number of command line arguments
/// @param argv command line arguments: files to transfer
/// @param sample function to run, with the configuration of the samples
/// @return exit code: 0 on success, 1 on error
inline int run_sample(const int argc, const char* const argv[], void (*sample)(const Configuration& config)) {
    init_log();
    try {
        const Configuration config(argc, argv);
        sample(config);
        return 0;
    } catch (const std::exception& e) {
        LOGGER(error) << e.what();
        return 1;
    }
}
}  // namespace utils
