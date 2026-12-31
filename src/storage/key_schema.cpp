/**
 * @file key_schema.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "storage/key_schema.h"

#include <array>
#include <stdexcept>

namespace themis {
namespace {

void validateComponent(std::string_view component, std::string_view name) {
    if (component.find(':') != std::string_view::npos) {
        throw std::invalid_argument(
            "KeySchema component '" + std::string(name) +
            "' contains the reserved ':' separator");
    }
}

void validateRequiredComponent(std::string_view component, std::string_view name) {
    if (component.empty()) {
        throw std::invalid_argument(
            "KeySchema component '" + std::string(name) + "' is empty");
    }
    validateComponent(component, name);
}

template <std::size_t Count>
[[nodiscard]] bool splitCanonicalComponents(
    std::string_view key, std::array<std::string_view, Count>& components) {
    for (std::size_t i = 0; i + 1 < Count; ++i) {
        const auto separator = key.find(':');
        if (separator == std::string_view::npos) {
            return false;
        }
        components[i] = key.substr(0, separator);
        key.remove_prefix(separator + 1);
    }
    if (key.find(':') != std::string_view::npos) {
        return false;
    }
    components.back() = key;
    return true;
}

} // namespace

bool KeySchema::isValidNamespaceComponent(std::string_view value) {
    if (value.empty() || value.size() > 1024) {
        return false;
    }
    for (const unsigned char ch : value) {
        if (ch < 0x20 || ch == 0x7f || ch == ':') {
            return false;
        }
    }
    return true;
}

/**
 * @brief Make Relational Key.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeRelationalKey(std::string_view table, std::string_view pk) {
    validateRequiredComponent(table, "table");
    validateComponent(pk, "pk");
    std::string key = {};
    key.reserve(4 + table.size() + pk.size() );
    key += "rel";
    key += SEPARATOR;
    key += table;
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Document Key.
 * @param[in] collection Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeDocumentKey(std::string_view collection, std::string_view pk) {
    validateRequiredComponent(collection, "collection");
    validateComponent(pk, "pk");
    std::string key = {};
    key.reserve(4 + collection.size() + pk.size() );
    key += "doc";
    key += SEPARATOR;
    key += collection;
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Graph Node Key.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeGraphNodeKey(std::string_view pk) {
    validateRequiredComponent(pk, "pk");
    std::string key = {};
    key.reserve(5 + pk.size() );
    key += "node";
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Graph Edge Key.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeGraphEdgeKey(std::string_view pk) {
    validateRequiredComponent(pk, "pk");
    std::string key = {};
    key.reserve(5 + pk.size() );
    key += "edge";
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Vector Key.
 * @param[in] object_name Name of the object.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeVectorKey(std::string_view object_name, std::string_view pk) {
    validateRequiredComponent(object_name, "object_name");
    validateComponent(pk, "pk");
    std::string key = {};
    key.reserve(4 + object_name.size() + pk.size() );
    key += "vec";
    key += SEPARATOR;
    key += object_name;
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Secondary Index Key.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] value Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeSecondaryIndexKey(
    std::string_view table,
    std::string_view column,
    std::string_view value,
    std::string_view pk
) {
    validateRequiredComponent(table, "table");
    validateRequiredComponent(column, "column");
    validateComponent(value, "value");
    validateComponent(pk, "pk");
    std::string key = {};
    key.reserve(5 + table.size() + column.size() + value.size() + pk.size() );
    key += "idx";
    key += SEPARATOR;
    key += table;
    key += SEPARATOR;
    key += column;
    key += SEPARATOR;
    key += value;
    key += SEPARATOR;
    key += pk;
    return key;
}

/**
 * @brief Make Graph Outdex Key.
 * @param[in] pk_start Input parameter.
 * @param[in] pk_edge Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeGraphOutdexKey(std::string_view pk_start, std::string_view pk_edge) {
    validateRequiredComponent(pk_start, "pk_start");
    validateRequiredComponent(pk_edge, "pk_edge");
    std::string key = {};
    key.reserve(10 + pk_start.size() + pk_edge.size() );
    key += "graph";
    key += SEPARATOR;
    key += "out";
    key += SEPARATOR;
    key += pk_start;
    key += SEPARATOR;
    key += pk_edge;
    return key;
}

/**
 * @brief Make Graph Index Key.
 * @param[in] pk_target Input parameter.
 * @param[in] pk_edge Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string KeySchema::makeGraphIndexKey(std::string_view pk_target, std::string_view pk_edge) {
    validateRequiredComponent(pk_target, "pk_target");
    validateRequiredComponent(pk_edge, "pk_edge");
    std::string key = {};
    key.reserve(9 + pk_target.size() + pk_edge.size() );
    key += "graph";
    key += SEPARATOR;
    key += "in";
    key += SEPARATOR;
    key += pk_target;
    key += SEPARATOR;
    key += pk_edge;
    return key;
}

std::optional<KeySchema::ParsedKey> KeySchema::parseKey(std::string_view key) {
    std::array<std::string_view, 5> parts{};
    if (key.starts_with("idx:")) {
        if (!splitCanonicalComponents(key, parts) ||
            parts[0] != "idx" || parts[1].empty() || parts[2].empty() ||
            parts[4].empty()) {
            return std::nullopt;
        }
        return ParsedKey{KeyType::SECONDARY_INDEX, parts[1], parts[4]};
    }

    std::array<std::string_view, 4> graph_parts{};
    if (key.starts_with("graph:out:")) {
        if (!splitCanonicalComponents(key, graph_parts) ||
            graph_parts[0] != "graph" || graph_parts[1] != "out" ||
            graph_parts[2].empty() || graph_parts[3].empty()) {
            return std::nullopt;
        }
        return ParsedKey{KeyType::GRAPH_OUTDEX, graph_parts[2], graph_parts[3]};
    }
    if (key.starts_with("graph:in:")) {
        if (!splitCanonicalComponents(key, graph_parts) ||
            graph_parts[0] != "graph" || graph_parts[1] != "in" ||
            graph_parts[2].empty() || graph_parts[3].empty()) {
            return std::nullopt;
        }
        return ParsedKey{KeyType::GRAPH_INDEX, graph_parts[2], graph_parts[3]};
    }

    std::array<std::string_view, 3> entity_parts{};
    if (key.starts_with("rel:") || key.starts_with("doc:") ||
        key.starts_with("vec:")) {
        if (!splitCanonicalComponents(key, entity_parts) ||
            entity_parts[1].empty() || entity_parts[2].empty()) {
            return std::nullopt;
        }
        const auto type = entity_parts[0] == "rel" ? KeyType::RELATIONAL
            : entity_parts[0] == "doc" ? KeyType::DOCUMENT
            : KeyType::VECTOR;
        return ParsedKey{type, entity_parts[1], entity_parts[2]};
    }

    std::array<std::string_view, 2> graph_entity_parts{};
    if (key.starts_with("node:") || key.starts_with("edge:")) {
        if (!splitCanonicalComponents(key, graph_entity_parts) ||
            graph_entity_parts[1].empty()) {
            return std::nullopt;
        }
        const auto type = graph_entity_parts[0] == "node"
            ? KeyType::GRAPH_NODE
            : KeyType::GRAPH_EDGE;
        return ParsedKey{type, {}, graph_entity_parts[1]};
    }

    return std::nullopt;
}

} // namespace themis
