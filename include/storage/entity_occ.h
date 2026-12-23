/**
 * @file entity_occ.h
 * @brief Canonical RocksDB key and byte encoding for entity OCC versions.
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis::storage {

/** @brief Prefix used by canonical entity OCC version markers. */
inline constexpr std::string_view kEntityOCCVersionPrefix = "occ:ver:";

/**
 * @brief Build the canonical, unnamespaced OCC marker key for an entity.
 * @note Callers apply transaction tenant namespacing separately when needed.
 */
[[nodiscard]] inline std::string makeEntityOCCVersionKey(
    std::string_view table,
    std::string_view primary_key) {
    std::string key(kEntityOCCVersionPrefix);
    key.reserve(key.size() + table.size() + 1 + primary_key.size());
    key.append(table);
    key.push_back(':');
    key.append(primary_key);
    return key;
}

/** @brief Encode one positive entity version as the canonical 8-byte marker. */
[[nodiscard]] inline std::vector<uint8_t> encodeEntityOCCVersion(
    uint64_t version) {
    std::vector<uint8_t> bytes(8);
    for (size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] =
            static_cast<uint8_t>(version >> (8 * index));
    }
    return bytes;
}

/**
 * @brief Decode a canonical nonzero entity OCC marker.
 * @return The version, or nullopt for malformed or reserved-zero encodings.
 */
[[nodiscard]] inline std::optional<uint64_t> decodeEntityOCCVersion(
    const std::vector<uint8_t>& bytes) {
    if (bytes.size() != 8) {
        return std::nullopt;
    }
    uint64_t version = 0;
    for (size_t index = 0; index < bytes.size(); ++index) {
        version |=
            static_cast<uint64_t>(bytes[index]) << (8 * index);
    }
    if (version == 0) {
        return std::nullopt;
    }
    return version;
}

}  // namespace themis::storage
