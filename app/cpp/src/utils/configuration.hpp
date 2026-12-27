/// @file
/// @brief Configuration of the samples: parameters, paths of the project, files to transfer, and logs.
#pragma once

#include <yaml-cpp/yaml.h>

#include <boost/json.hpp>
#include <boost/log/sources/record_ostream.hpp>
#include <boost/log/sources/severity_logger.hpp>
#include <boost/log/trivial.hpp>
#include <filesystem>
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

// logger of the samples
extern boost::log::sources::severity_logger<LogLevel> logger;

/// @brief Set up logs on the standard error output: level, and message.
void init_log();

/// @brief Find the main folder of the repository.
///
/// It is the environment variable `DIR_TOP` if set,
/// else the first folder containing `config/paths.yaml`, from the current folder up.
///
/// @return absolute path of the main folder
std::filesystem::path find_top_folder();

/// @brief Read a text file, for example a private key.
/// @param path path of the file, `~` is the home folder of the user
/// @return content of the file
std::string read_file(const std::filesystem::path& path);

/// @brief Hide secrets in text for logs, unless configured to show them.
/// @param text text that may contain secrets
/// @return text with hidden secrets
std::string mask_secrets(const std::string& text);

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
std::string base64_encode(const std::string& text);

/// @brief Create the value of an HTTP Basic Authorization header.
/// @param username user name
/// @param password password
/// @return header value: `Basic <base64>`
std::string basic_authorization(const std::string& username, const std::string& password);

/// @brief Generate a random unique identifier.
/// @return UUID
std::string random_uuid();

/// @brief Configuration of the samples.
///
/// It has the parameters of the configuration file, the files to transfer from the command line, and sets up logs.
/// The configuration file is the one of `ascli`: it has one preset (section) for each server.
class Configuration {
public:
    /// @brief Read the configuration file, and set up logs.
    /// @param argc number of command line arguments
    /// @param argv command line arguments: files to transfer
    Configuration(int argc, const char* const argv[]);

    /// @brief Get the folder where the transfer daemon writes its files.
    /// @return path of the folder
    const std::filesystem::path& log_folder() const;

    /// @brief Get the files to transfer, from the command line arguments.
    /// @return paths of the files
    const std::vector<std::string>& file_list() const;

    /// @brief Get a parameter from the configuration file, else from the default settings of the samples.
    ///
    /// The parameters of a product are in its default preset of `ascli`, else in the section with its name.
    ///
    /// @tparam T type of the parameter: string by default
    /// @param section product: `server`, `node`, `faspex5`..., or section with settings of the samples
    /// @param name name of the parameter, with a dot if it is in a sub-section
    /// @param default_value value if the parameter is not set, else the parameter is mandatory
    /// @return value of the parameter
    // with `common_type_t`, T is never deduced from the default value
    template <typename T = std::string>
    T param(const std::string& section, const std::string& name,
            const std::optional<std::common_type_t<T>>& default_value = std::nullopt) const {
        const YAML::Node value = find_param(section, name);
        if (!value.IsNull()) {
            try {
                return value.as<T>();
            } catch (const YAML::BadConversion&) {
                throw std::runtime_error("Invalid configuration parameter: " + section + "." + name);
            }
        }
        if (!default_value) {
            throw std::runtime_error("Configuration parameter not found: " + section + "." + name);
        }
        return *default_value;
    }

    /// @brief Tell if the certificate of the server must be verified: yes, unless the preset has the option `insecure`.
    ///
    /// The name of this option of `ascli` is `insecure` or `tls.insecure`, depending on the version.
    ///
    /// @param section product: `node`, `faspex5`...
    /// @return false for development servers with a self-signed certificate
    bool verify(const std::string& section) const;

    /// @brief Get the path of an item of the project, from the paths file.
    ///
    /// On Windows, executables have the extension `.exe`: it is added if needed.
    ///
    /// @param name name of the item in the paths file
    /// @return absolute path of the item, that must exist
    std::filesystem::path get_path(const std::string& name) const;

    /// @brief Add the files to transfer, from the command line arguments, to the transfer spec.
    /// @param t_spec transfer spec to modify
    /// @param path path of the file list in the transfer spec: `paths` (V1) or `assets.paths` (V2)
    void add_sources(json::object& t_spec, const std::string& path) const;

private:
    /// @brief Find a parameter in the configuration file, else in the default settings of the samples.
    /// @param section product, or section with settings of the samples
    /// @param name name of the parameter, with a dot if it is in a sub-section
    /// @return value, with the content of the file for `@file:<path>`, or a null node if not found
    YAML::Node find_param(const std::string& section, const std::string& name) const;

    const std::vector<std::string> _file_list;
    const std::filesystem::path _log_folder;
    std::filesystem::path _top_folder;
    YAML::Node _paths;
    YAML::Node _defaults;
    YAML::Node _config;
};

/// @brief Main function of the samples: run a sample, and log its error.
/// @param argc number of command line arguments
/// @param argv command line arguments: files to transfer
/// @param sample function to run, with the configuration of the samples
/// @return exit code: 0 on success, 1 on error
int run_sample(int argc, const char* const argv[], void (*sample)(const Configuration& config));
}  // namespace utils
