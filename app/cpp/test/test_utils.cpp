/// @file
/// @brief Unit tests of the helper functions, with the data shared by all languages: app/test.

#include <boost/algorithm/string/predicate.hpp>
#include <boost/json.hpp>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "utils/configuration.hpp"
#include "utils/rest.hpp"
#include "utils/transfer_client.hpp"

namespace json = boost::json;

// size of the text to test the regular expression of secrets
constexpr std::size_t LONG_TEXT_SIZE = 100000;

int passed = 0;
int failed = 0;

/// @brief Count and display the result of a check.
/// @param name name of the test
/// @param success true if the test passed
/// @param actual actual result, displayed on failure
void report(const std::string& name, const bool success, const std::string& actual) {
    ++(success ? passed : failed);
    if (!success) {
        std::cerr << "FAILED " << name << ": " << actual << std::endl;
    }
}

/// @brief Check the result or the error of a function.
/// @param test name of the test
/// @param vector test data with `expected` or `error`: start of the error message
/// @param function function to test
void check(const std::string& test, const json::object& vector, const std::function<json::value()>& function) {
    const std::string name = test + ": " + json::serialize(vector);
    try {
        const json::value result = function();
        report(name, vector.contains("expected") && result == vector.at("expected"), json::serialize(result));
    } catch (const std::exception& e) {
        const json::value* const error = vector.if_contains("error");
        report(name, error != nullptr && boost::algorithm::starts_with(e.what(), utils::to_text(*error)), e.what());
    }
}

/// @brief Create a configuration with the configuration file of the tests.
/// @param files files to transfer
/// @return configuration
utils::Configuration configuration(const std::vector<std::string>& files) {
    std::vector<const char*> arguments = {"test"};
    for (const auto& file : files) {
        arguments.push_back(file.c_str());
    }
    return {static_cast<int>(arguments.size()), arguments.data()};
}

/// @brief Get the value of a test, or none.
/// @tparam T type of the value
/// @param vector test data
/// @param name name of the value
/// @return value, or none
template <typename T>
std::optional<T> optional_value(const json::object& vector, const std::string& name) {
    const json::value* const value = vector.if_contains(name);
    return value == nullptr ? std::nullopt : std::optional<T>(json::value_to<T>(*value));
}

void test_mask_secrets(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("mask_secrets", vector,
              [&] { return json::value(utils::mask_secrets(utils::to_text(vector.at("input")))); });
    }
}

/// @brief The regular expression accepts long texts: no stack overflow, no quadratic time.
void test_mask_secrets_long() {
    for (const std::string pattern : {"a", "\\\"", "\\\\", "token", "token=", "<token", " ", "\"", "\"token\":", "é"}) {
        std::string text;
        while (text.size() < LONG_TEXT_SIZE) {
            text += pattern;
        }
        const std::string name = "mask_secrets_long: " + pattern;
        try {
            // text only, value of a secret, end of the value missing, and names of headers
            utils::mask_secrets(text);
            utils::mask_secrets("{\"password\": \"" + text);
            utils::mask_secrets("{\"value\": \"" + text + "\", \"key\": \"" + text + "\"}");
            utils::mask_secrets("{\"key\": \"" + text + "\", \"other\": \"" + text + "\"}");
            utils::mask_secrets("<" + text);
            const std::string masked = utils::mask_secrets("{\"password\": \"" + text + "\"}");
            // a quote ends the value
            const bool has_quote = pattern.find('"') != std::string::npos && pattern[0] != '\\';
            report(name, has_quote || masked == "{\"password\": \"***\"}", masked.substr(0, 100));
        } catch (const std::exception& e) {
            report(name, false, e.what());
        }
    }
}

void test_basic_authorization(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("basic_authorization", vector, [&] {
            return json::value(utils::basic_authorization(utils::to_text(vector.at("username")),
                                                          utils::to_text(vector.at("password"))));
        });
    }
}

void test_missing_arguments() {
    check("missing_arguments", {{"error", "Missing arguments: files to transfer"}}, [] {
        configuration({});
        return json::value();
    });
}

void test_add_sources(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("add_sources", vector, [&] {
            json::object t_spec = vector.at("t_spec").as_object();
            configuration(json::value_to<std::vector<std::string>>(vector.at("files")))
                .add_sources(t_spec, utils::to_text(vector.at("path")));
            return t_spec;
        });
    }
}

/// @brief Test the parameters of a type.
/// @tparam T type of the parameters
/// @param vectors test data
template <typename T>
void test_param(const json::array& vectors) {
    const auto config = configuration({"file"});
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("param", vector, [&] {
            return json::value_from(config.param<T>(utils::to_text(vector.at("section")),
                                                    utils::to_text(vector.at("name")),
                                                    optional_value<T>(vector, "default")));
        });
    }
}

void test_verify(const json::array& vectors) {
    const auto config = configuration({"file"});
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("verify", vector, [&] { return json::value(config.verify(utils::to_text(vector.at("section")))); });
    }
}

void test_read_file(const json::array& vectors) {
    const auto config = configuration({"file"});
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        const std::string path_name = utils::to_text(vector.at("path_name"));
        const std::string content = utils::read_file(config.get_path(path_name));
        report("read_file: " + path_name,
               boost::algorithm::starts_with(content, utils::to_text(vector.at("expected_start"))), content);
    }
}

void test_get_path(const json::array& vectors) {
    const auto config = configuration({"file"});
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        const std::string name = utils::to_text(vector.at("name"));
        if (const auto expected_end = optional_value<std::string>(vector, "expected_end")) {
            const std::string path = config.get_path(name).string();
            report("get_path: " + name, boost::algorithm::ends_with(path, *expected_end), path);
        } else {
            check("get_path", vector, [&] { return json::value(config.get_path(name).string()); });
        }
    }
}

void test_ascp_level(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("ascp_level", vector, [&] { return json::value(utils::ascp_level(utils::to_text(vector.at("level")))); });
    }
}

void test_read_port_file(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        const auto folder = std::filesystem::temp_directory_path() / ("test_utils." + utils::random_uuid());
        utils::create_private_folder(folder);
        for (const auto& [name, content] : vector.at("files").as_object()) {
            std::ofstream(folder / std::string(name)) << utils::to_text(content);
        }
        check("read_port_file", vector, [&] {
            const auto port = utils::read_port_file(folder);
            return port ? json::value(*port) : json::value();
        });
        std::filesystem::remove_all(folder);
    }
}

void test_transfer_spec_from_setup(const json::array& vectors) {
    for (const auto& item : vectors) {
        const json::object& vector = item.as_object();
        check("transfer_spec_from_setup", vector,
              [&] { return utils::transfer_spec_from_setup(vector.at("response")); });
    }
}

int main() {
    try {
        const std::filesystem::path top_folder = utils::find_top_folder();
        const json::value data = json::parse(utils::read_file(top_folder / "vectors.json"));
        const auto vectors = [&data](const std::string& name) -> const json::array& {
            return data.at(name).as_array();
        };
        test_mask_secrets(vectors("mask_secrets"));
        test_mask_secrets_long();
        test_basic_authorization(vectors("basic_authorization"));
        test_missing_arguments();
        test_add_sources(vectors("add_sources"));
        test_param<std::string>(vectors("param"));
        test_param<bool>(vectors("param_bool"));
        test_verify(vectors("verify"));
        test_read_file(vectors("read_file"));
        test_get_path(vectors("get_path"));
        test_ascp_level(vectors("ascp_level"));
        test_read_port_file(vectors("read_port_file"));
        test_transfer_spec_from_setup(vectors("transfer_spec_from_setup"));
    } catch (const std::exception& e) {
        report("test data", false, e.what());
    }
    std::cerr << passed << " passed, " << failed << " failed" << std::endl;
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
