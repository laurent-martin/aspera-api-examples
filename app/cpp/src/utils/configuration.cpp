#include "utils/configuration.hpp"

#include <openssl/evp.h>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/utility/setup/console.hpp>
#include <boost/regex.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <utility>

namespace utils {
namespace {
// file with the paths of the project, relative to the main folder
const std::string PATHS_FILE_REL = "config/paths.yaml";
// extension of the executables on Windows
const std::string EXE_EXTENSION = ".exe";
// section of the configuration file with the name of the default preset of each product
const std::string DEFAULT_PRESETS_SECTION = "default";
// special values of `ascli`: `@<type>:<value>`, only the content of a file is supported here
const boost::regex SPECIAL_VALUE_REGEX(R"(\A@[a-z0-9]*:)");
const std::string FILE_VALUE_PREFIX = "@file:";
// environment variable with the main folder of the repository, optional
const std::string DIR_TOP_VAR = "DIR_TOP";
// values of `misc.level` in the configuration file
const std::map<std::string, LogLevel> LOG_LEVELS = {
    {"debug", LogLevel::debug},
    {"info", LogLevel::info},
    {"warning", LogLevel::warning},
    {"error", LogLevel::error},
};
// end of the names of secrets and personal data (cookie: name and email of the user), case-insensitive
const std::string SECRET_NAMES =
    "(?:assertion|authorization|api_?key|cookie|passphrase|password|private_key|secret|token)";
// content of a JSON string, not empty, with escaped characters
// `*+` does not keep the previous positions of the repetition: the memory used does not depend on the size of the text
const std::string JSON_STRING = R"((?:[^"\\]|\\.)[^"\\]*+(?:\\.[^"\\]*+)*+)";
// content of a JSON string that contains the name of a secret
const std::string JSON_SECRET_NAME = R"((?=[^"]*)" + SECRET_NAMES + R"()[^"]*+)";
// secrets in logs: each alternative keeps the text around the secret
const boost::regex SECRETS_REGEX(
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
// set from the configuration file (misc.show_secrets)
bool show_secrets = false;

/// @brief Find a value in the content of a configuration file.
/// @param config content of the configuration file
/// @param section name of the section
/// @param name name of the parameter, with a dot if it is in a sub-section
/// @return value, or a null node if not found
YAML::Node find_value(const YAML::Node& config, const std::string& section, const std::string& name) {
    std::vector<std::string> keys;
    boost::algorithm::split(keys, name, boost::algorithm::is_any_of("."));
    keys.insert(keys.begin(), section);
    YAML::Node value = config;
    for (const auto& key : keys) {
        if (!value.IsMap()) {
            return {};
        }
        // on a node that is not constant, `[]` would add the missing key to the configuration
        const YAML::Node child = std::as_const(value)[key];
        if (!child) {
            return {};
        }
        // `reset` selects another node: `=` would modify the configuration
        value.reset(child);
    }
    return value;
}
}  // namespace

boost::log::sources::severity_logger<LogLevel> logger;

void init_log() {
    boost::log::core::get()->remove_all_sinks();
    boost::log::add_console_log(std::cerr)->set_formatter(
        [](const boost::log::record_view& record, boost::log::formatting_ostream& stream) {
            const auto level = record[boost::log::trivial::severity];
            const std::string level_name = level ? boost::log::trivial::to_string(*level) : "";
            stream << std::setw(8) << std::left << boost::algorithm::to_upper_copy(level_name) << " "
                   << record[boost::log::expressions::smessage];
        });
}

std::filesystem::path find_top_folder() {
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

std::string read_file(const std::filesystem::path& path) {
    std::filesystem::path file_path = path;
    if (!path.empty() && *path.begin() == "~") {
        const char* home = std::getenv("HOME");
        if (home == nullptr) {
            // Windows
            home = std::getenv("USERPROFILE");
        }
        if (home != nullptr) {
            file_path = home / path.lexically_relative("~");
        }
    }
    if (!std::filesystem::is_regular_file(file_path)) {
        throw std::runtime_error("File not found: " + file_path.string());
    }
    std::ifstream file(file_path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + file_path.string());
    }
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::string mask_secrets(const std::string& text) {
    if (show_secrets) {
        return text;
    }
    return boost::regex_replace(text, SECRETS_REGEX, "$1$2$3$5$6***$4");
}

std::string base64_encode(const std::string& text) {
    std::string encoded(4 * ((text.size() + 2) / 3), '\0');
    EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()),
                    reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
    return encoded;
}

std::string basic_authorization(const std::string& username, const std::string& password) {
    return "Basic " + base64_encode(username + ":" + password);
}

std::string random_uuid() { return boost::uuids::to_string(boost::uuids::random_generator()()); }

Configuration::Configuration(const int argc, const char* const argv[])
    : _file_list(argv + 1, argv + argc), _log_folder(std::filesystem::temp_directory_path()) {
    if (_file_list.empty()) {
        throw std::invalid_argument("Missing arguments: files to transfer");
    }
    _top_folder = find_top_folder();
    _paths = YAML::LoadFile((_top_folder / PATHS_FILE_REL).string());
    _defaults = YAML::LoadFile(get_path("default_config").string());
    _config = YAML::LoadFile(get_path("main_config").string());
    const auto level_name = param("misc", "level");
    const auto level = LOG_LEVELS.find(level_name);
    if (level == LOG_LEVELS.end()) {
        throw std::invalid_argument("Invalid log level: " + level_name);
    }
    show_secrets = param<bool>("misc", "show_secrets");
    boost::log::core::get()->set_filter(boost::log::trivial::severity >= level->second);
}

const std::filesystem::path& Configuration::log_folder() const { return _log_folder; }

const std::vector<std::string>& Configuration::file_list() const { return _file_list; }

bool Configuration::verify(const std::string& section) const {
    return !(param<bool>(section, "insecure", false) || param<bool>(section, "tls.insecure", false));
}

std::filesystem::path Configuration::get_path(const std::string& name) const {
    const YAML::Node relative_path = _paths[name];
    if (!relative_path) {
        throw std::runtime_error("Path not found in " + PATHS_FILE_REL + ": " + name);
    }
    const auto item_path = _top_folder / relative_path.as<std::string>();
    if (std::filesystem::exists(item_path)) {
        return item_path;
    }
    const std::filesystem::path exe_path = item_path.string() + EXE_EXTENSION;
    if (std::filesystem::exists(exe_path)) {
        return exe_path;
    }
    throw std::runtime_error("File not found: " + item_path.string());
}

void Configuration::add_sources(json::object& t_spec, const std::string& path) const {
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

YAML::Node Configuration::find_param(const std::string& section, const std::string& name) const {
    const YAML::Node preset = find_value(_config, DEFAULT_PRESETS_SECTION, section);
    YAML::Node value = find_value(_config, preset.IsNull() ? section : preset.as<std::string>(), name);
    if (value.IsNull()) {
        value.reset(find_value(_defaults, section, name));
    }
    if (value.IsScalar() && boost::regex_search(value.Scalar(), SPECIAL_VALUE_REGEX)) {
        if (!boost::algorithm::starts_with(value.Scalar(), FILE_VALUE_PREFIX)) {
            throw std::invalid_argument("Special value not supported: " + section + "." + name);
        }
        return YAML::Node(read_file(value.Scalar().substr(FILE_VALUE_PREFIX.size())));
    }
    return value;
}

int run_sample(const int argc, const char* const argv[], void (*sample)(const Configuration& config)) {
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
