#pragma once

#include <algorithm>
#include <cmath>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

namespace themis::tensor::detail {

// Private, deliberately bounded subset of JSON Schema. New assertions in the
// canonical contract fail closed until implemented here, rather than being ignored.
class DreamManifestValidator {
    using Json = nlohmann::json;

    static void require(bool condition, const std::string& reason) {
        if (!condition) {
            throw std::invalid_argument(reason);
        }
    }

    static void checkSchema(const Json& schema, unsigned depth = 0) {
        require(depth < 64 && schema.is_object(), "unsupported schema structure");
        static const std::set<std::string> keywords{
            "$schema", "$id", "title", "description", "$defs", "$ref", "type",
            "required", "properties", "additionalProperties", "enum", "const",
            "minLength", "minItems", "minimum", "pattern", "format", "items"};
        for (auto it = schema.begin(); it != schema.end(); ++it) {
            require(keywords.count(it.key()) != 0, "unsupported schema keyword: " + it.key());
            if (it.key() == "properties" || it.key() == "$defs") {
                for (const auto& child : it.value()) {
                    checkSchema(child, depth + 1);
                }
            } else if (it.key() == "items") {
                checkSchema(it.value(), depth + 1);
            } else if (it.key() == "format") {
                require(it.value() == "date-time", "unsupported schema format");
            } else if (it.key() == "type") {
                require(it.value() == "object" || it.value() == "array" ||
                        it.value() == "string" || it.value() == "boolean" ||
                        it.value() == "integer" || it.value() == "number",
                        "unsupported schema type");
            } else if (it.key() == "additionalProperties") {
                require(it.value().is_boolean(), "unsupported additionalProperties schema");
            } else if (it.key() == "$ref") {
                require(it.value().is_string() &&
                            it.value().get<std::string>().rfind("#/", 0) == 0,
                        "only local schema references are supported");
            }
        }
    }

    static void checkJson(const Json& value, unsigned depth = 0) {
        require(depth < 64, "manifest nesting limit exceeded");
        require(!value.is_binary() && !value.is_discarded(), "non-JSON manifest value");
        if (value.is_number_float()) {
            require(std::isfinite(value.get<double>()), "nonfinite manifest number");
        }
        if (value.is_structured()) {
            for (const auto& child : value) {
                checkJson(child, depth + 1);
            }
        }
    }

    static bool dateTime(const std::string& value) {
        const auto number = [&](std::size_t offset, std::size_t width) {
            int result = 0;
            if (offset + width > value.size()) {
                return -1;
            }
            for (std::size_t i = offset; i < offset + width; ++i) {
                if (value[i] < '0' || value[i] > '9') {
                    return -1;
                }
                result = result * 10 + value[i] - '0';
            }
            return result;
        };
        if (value.size() < 20 || value[4] != '-' || value[7] != '-' ||
            (value[10] != 'T' && value[10] != 't') || value[13] != ':' || value[16] != ':') {
            return false;
        }
        const auto year = number(0, 4);
        const auto month = number(5, 2);
        const auto day = number(8, 2);
        const auto hour = number(11, 2);
        const auto minute = number(14, 2);
        const auto second = number(17, 2);
        constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
        if (year < 1 || month < 1 || month > 12 || day < 1 ||
            day > days[month - 1] + (month == 2 && leap ? 1 : 0) ||
            hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
            return false;
        }
        std::size_t zone = 19;
        if (value[zone] == '.') {
            const auto first = ++zone;
            while (zone < value.size() && value[zone] >= '0' && value[zone] <= '9') {
                ++zone;
            }
            if (zone == first) {
                return false;
            }
        }
        if (zone >= value.size()) {
            return false;
        }
        if (value[zone] == 'Z' || value[zone] == 'z') {
            return zone + 1 == value.size();
        }
        return (value[zone] == '+' || value[zone] == '-') && zone + 6 == value.size() &&
               value[zone + 3] == ':' && number(zone + 1, 2) >= 0 &&
               number(zone + 1, 2) <= 23 && number(zone + 4, 2) >= 0 &&
               number(zone + 4, 2) <= 59;
    }

    static void validate(const Json& value, const Json& schema, const Json& root,
                         const std::string& path, unsigned depth = 0) {
        require(depth < 64, path + ": schema recursion limit exceeded");
        if (schema.contains("$ref")) {
            const auto ref = schema.at("$ref").get<std::string>();
            validate(value, root.at(Json::json_pointer(ref.substr(1))), root, path, depth + 1);
        }
        if (schema.contains("type")) {
            const auto type = schema.at("type").get<std::string>();
            const bool correct =
                (type == "object" && value.is_object()) ||
                (type == "array" && value.is_array()) ||
                (type == "string" && value.is_string()) ||
                (type == "boolean" && value.is_boolean()) ||
                (type == "number" && value.is_number()) ||
                (type == "integer" &&
                 (value.is_number_integer() ||
                  (value.is_number_float() &&
                   std::trunc(value.get<double>()) == value.get<double>())));
            require(correct, path + ": wrong type, expected " + type);
        }
        if (schema.contains("const")) {
            require(value == schema.at("const"), path + ": const mismatch");
        }
        if (schema.contains("enum")) {
            const auto& allowed = schema.at("enum");
            require(std::find(allowed.begin(), allowed.end(), value) != allowed.end(),
                    path + ": invalid enum");
        }
        if (value.is_object()) {
            if (schema.contains("required")) {
                for (const auto& key : schema.at("required")) {
                    require(value.contains(key.get<std::string>()),
                            path + ": missing " + key.get<std::string>());
                }
            }
            const auto properties = schema.value("properties", Json::object());
            for (auto it = value.begin(); it != value.end(); ++it) {
                if (properties.contains(it.key())) {
                    validate(it.value(), properties.at(it.key()), root,
                             path + "/" + it.key(), depth + 1);
                } else {
                    require(schema.value("additionalProperties", true),
                            path + ": unexpected " + it.key());
                }
            }
        } else if (value.is_array()) {
            require(value.size() >= schema.value("minItems", std::size_t{0}),
                    path + ": too few items");
            if (schema.contains("items")) {
                for (std::size_t i = 0; i < value.size(); ++i) {
                    validate(value[i], schema.at("items"), root,
                             path + "/" + std::to_string(i), depth + 1);
                }
            }
        } else if (value.is_string()) {
            const auto& text = value.get_ref<const std::string&>();
            const auto length = static_cast<std::size_t>(std::count_if(
                text.begin(), text.end(), [](unsigned char ch) { return (ch & 0xc0) != 0x80; }));
            require(length >= schema.value("minLength", std::size_t{0}),
                    path + ": string too short");
            if (schema.contains("pattern")) {
                require(std::regex_search(text, std::regex(schema.at("pattern").get<std::string>())),
                        path + ": pattern mismatch");
            }
            if (schema.contains("format")) {
                require(dateTime(text), path + ": invalid date-time");
            }
        } else if (value.is_number() && schema.contains("minimum")) {
            require(value.get<double>() >= schema.at("minimum").get<double>(),
                    path + ": below minimum");
        }
    }

public:
    static void validate(const Json& manifest) {
        static const Json schema = [] {
            auto result = Json::parse(
#include "dream_manifest_schema.inc"
            );
            checkSchema(result);
            return result;
        }();
        checkJson(manifest);
        // Check UTF-8 before schema errors can copy untrusted property names
        // into audit reasons. Nonfinite values must already have been rejected.
        static_cast<void>(manifest.dump());
        validate(manifest, schema, schema, "$");
    }
};

} // namespace themis::tensor::detail
