// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/knowledge_entity.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace themis::excerpt::detail {

using Json = nlohmann::json;

class ContractError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline KnowledgeEntityError invalid(std::string message) {
    return KnowledgeEntityError(std::move(message));
}

inline void fields(const Json& value, std::initializer_list<std::string_view> names) {
    if (!value.is_object() || value.size() != names.size()) {
        throw ContractError("missing, extra, or non-object fields");
    }
    for (const auto name : names) {
        if (!value.contains(std::string(name))) {
            throw ContractError("missing or unknown field");
        }
    }
}

inline std::string text(const Json& object, const char* key, std::size_t limit,
                        bool identifier) {
    const auto& value = object.at(key);
    if (!value.is_string()) {
        throw ContractError("field must be a string");
    }
    auto result = value.get<std::string>();
    if (result.empty() || result.size() > limit ||
        std::any_of(result.begin(), result.end(), [identifier](unsigned char c) {
            return c == 0 || (identifier && (c <= 0x20 || c == 0x7f));
        }) ||
        (!identifier && std::all_of(result.begin(), result.end(),
                                    [](unsigned char c) {
                                        return c == ' ' || (c >= '\t' && c <= '\r');
                                    }))) {
        throw ContractError("invalid string field");
    }
    return result;
}

inline std::string id(const Json& object, const char* key) {
    return text(object, key, 256, true);
}

inline std::uint64_t number(const Json& object, const char* key, bool positive) {
    const auto& value = object.at(key);
    if (!value.is_number_unsigned()) {
        throw ContractError("field must be an unsigned integer");
    }
    const auto result = value.get<std::uint64_t>();
    if (positive && result == 0) {
        throw ContractError("revision must be positive");
    }
    return result;
}

inline void version(const Json& object) {
    if (number(object, "schema_version", true) != 1) {
        throw ContractError("unsupported schema version");
    }
}

inline KnowledgeEntityReference reference(const Json& value) {
    fields(value, {"tenant_id", "knowledge_entity_id"});
    return {id(value, "tenant_id"), id(value, "knowledge_entity_id")};
}

inline void checkSize(std::string_view value, std::size_t limit) {
    if (value.size() > limit) {
        throw ContractError("string field exceeds size limit");
    }
}

inline Json parseDocument(std::string_view input) {
    std::vector<std::unordered_set<std::string>> keys;
    bool duplicate = false;
    const auto callback = [&keys, &duplicate](int depth, Json::parse_event_t event, Json& parsed) {
        if (depth > 32) {
            throw ContractError("document exceeds nesting limit");
        }
        if (event == Json::parse_event_t::object_start) {
            keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            if (!keys.back().insert(parsed.get<std::string>()).second) {
                duplicate = true;
            }
        } else if (event == Json::parse_event_t::object_end) {
            keys.pop_back();
        }
        return true;
    };
    auto document = Json::parse(input.begin(), input.end(), callback);
    if (duplicate) {
        throw ContractError("duplicate field");
    }
    return document;
}

inline Json encodeReference(const KnowledgeEntityReference& ref) {
    checkSize(ref.tenant_id, 256);
    checkSize(ref.knowledge_entity_id, 256);
    return {{"tenant_id", ref.tenant_id}, {"knowledge_entity_id", ref.knowledge_entity_id}};
}

} // namespace themis::excerpt::detail
