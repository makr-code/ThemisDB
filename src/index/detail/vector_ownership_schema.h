/**
 * @file vector_ownership_schema.h
 * @brief Strict codec for versioned logical ownership attached to a vector.
 *
 * VectorIndexManager uses this codec to reject same-key overwrites unless
 * existing and incoming ownership values decode as the exact same tuple.
 * This write guard does not establish trusted caller context, durable
 * collection isolation, restore/rebuild behavior, or ANN candidate scoping.
 */
#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace themis::index::detail {

/// Versioned identity of one logical vector record.
///
/// The byte-exact tuple `(tenant_id, collection, logical_pk)` is the ownership
/// identity. It is intentionally independent of RocksDB key spelling and ANN
/// labels. A writer must source these values from trusted operation context and
/// atomically persist the encoded tuple with the vector entity.
struct VectorOwnership final {
    static constexpr std::uint16_t kCurrentSchemaVersion = 1;
    static constexpr std::size_t kMaxComponentBytes = 4096;

    std::uint16_t schema_version = kCurrentSchemaVersion;
    std::string tenant_id;
    std::string collection;
    std::string logical_pk;

    [[nodiscard]] bool operator==(const VectorOwnership&) const = default;
};

/// Strict decode failure; no failure mode grants ownership.
enum class VectorOwnershipDecodeError {
    None,
    Missing,
    BadMagic,
    UnsupportedVersion,
    Truncated,
    TrailingData,
    InvalidIdentity
};

/// Decoded ownership and its fail-closed error.
struct VectorOwnershipDecodeResult final {
    std::optional<VectorOwnership> value;
    VectorOwnershipDecodeError error = VectorOwnershipDecodeError::None;

    [[nodiscard]] explicit operator bool() const noexcept {
        return value.has_value() && error == VectorOwnershipDecodeError::None;
    }
};

/// Validate a complete version-1 owner tuple.
///
/// Components are opaque byte strings; this codec performs no normalization,
/// key-name parsing, or authorization. The integrating writer must validate
/// tenant/collection policy and require `logical_pk` to equal the entity's
/// authoritative primary key.
[[nodiscard]] inline bool isValidVectorOwnership(
    const VectorOwnership& ownership) noexcept {
    const auto valid_component = [](const std::string& value) {
        if (value.empty() || value.size() > VectorOwnership::kMaxComponentBytes) {
            return false;
        }
        for (const char raw_byte : value) {
            const auto byte = static_cast<unsigned char>(raw_byte);
            if (byte == 0 || byte < 0x20 || byte == 0x7f) {
                return false;
            }
        }
        return true;
    };
    return ownership.schema_version == VectorOwnership::kCurrentSchemaVersion &&
           valid_component(ownership.tenant_id) &&
           valid_component(ownership.collection) &&
           valid_component(ownership.logical_pk);
}

/// Encode identity in an unambiguous binary record suitable for an entity
/// metadata value. Layout: magic `TVOWN`, uint16 big-endian version, then three
/// uint32 big-endian byte lengths and their exact byte strings in tenant,
/// collection, logical-PK order. Invalid identities return `nullopt`.
///
/// @param ownership Trusted identity candidate; this function validates
///        structure only and does not establish trust.
/// @return Encoded schema record or `nullopt` for invalid/unsupported identity.
[[nodiscard]] inline std::optional<std::string> encodeVectorOwnership(
    const VectorOwnership& ownership) {
    if (!isValidVectorOwnership(ownership)) {
        return std::nullopt;
    }

    std::string encoded;
    encoded.reserve(7 + 12 + ownership.tenant_id.size() +
                    ownership.collection.size() + ownership.logical_pk.size());
    encoded.append("TVOWN", 5);
    const auto append_u16 = [&encoded](std::uint16_t value) {
        encoded.push_back(static_cast<char>((value >> 8) & 0xff));
        encoded.push_back(static_cast<char>(value & 0xff));
    };
    const auto append_component = [&encoded](const std::string& component) {
        const auto size = static_cast<std::uint32_t>(component.size());
        encoded.push_back(static_cast<char>((size >> 24) & 0xff));
        encoded.push_back(static_cast<char>((size >> 16) & 0xff));
        encoded.push_back(static_cast<char>((size >> 8) & 0xff));
        encoded.push_back(static_cast<char>(size & 0xff));
        encoded.append(component);
    };
    append_u16(ownership.schema_version);
    append_component(ownership.tenant_id);
    append_component(ownership.collection);
    append_component(ownership.logical_pk);
    return encoded;
}

/// Decode an ownership metadata value without accepting legacy or partial data.
///
/// @param encoded Exact metadata bytes. Missing, malformed, or unknown-version
///        values fail closed.
/// @return Identity on success; otherwise a precise decode error.
[[nodiscard]] inline VectorOwnershipDecodeResult decodeVectorOwnership(
    std::string_view encoded) {
    constexpr std::string_view kMagic = "TVOWN";
    if (encoded.empty()) {
        return {{}, VectorOwnershipDecodeError::Missing};
    }
    if (encoded.size() < kMagic.size() ||
        encoded.substr(0, kMagic.size()) != kMagic) {
        return {{}, VectorOwnershipDecodeError::BadMagic};
    }
    std::size_t offset = kMagic.size();
    if (encoded.size() - offset < 2) {
        return {{}, VectorOwnershipDecodeError::Truncated};
    }
    const auto version = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(
             static_cast<unsigned char>(encoded[offset])) << 8) |
        static_cast<unsigned char>(encoded[offset + 1]));
    offset += 2;
    if (version != VectorOwnership::kCurrentSchemaVersion) {
        return {{}, VectorOwnershipDecodeError::UnsupportedVersion};
    }

    const auto read_component = [&encoded, &offset](
                                    std::string& component) -> bool {
        if (encoded.size() - offset < 4) {
            return false;
        }
        const auto length =
            (static_cast<std::uint32_t>(
                 static_cast<unsigned char>(encoded[offset])) << 24) |
            (static_cast<std::uint32_t>(
                 static_cast<unsigned char>(encoded[offset + 1])) << 16) |
            (static_cast<std::uint32_t>(
                 static_cast<unsigned char>(encoded[offset + 2])) << 8) |
            static_cast<std::uint32_t>(
                static_cast<unsigned char>(encoded[offset + 3]));
        offset += 4;
        if (length > VectorOwnership::kMaxComponentBytes ||
            encoded.size() - offset < length) {
            return false;
        }
        component.assign(encoded.data() + offset, length);
        offset += length;
        return true;
    };

    VectorOwnership ownership;
    ownership.schema_version = version;
    if (!read_component(ownership.tenant_id) ||
        !read_component(ownership.collection) ||
        !read_component(ownership.logical_pk)) {
        return {{}, VectorOwnershipDecodeError::Truncated};
    }
    if (offset != encoded.size()) {
        return {{}, VectorOwnershipDecodeError::TrailingData};
    }
    if (!isValidVectorOwnership(ownership)) {
        return {{}, VectorOwnershipDecodeError::InvalidIdentity};
    }
    return {std::move(ownership), VectorOwnershipDecodeError::None};
}

/// Exact namespace equality for already-validated ownership values.
///
/// This is only an identity comparison, not a safe ANN filter: callers must
/// constrain the candidate-generation structure itself before traversal.
[[nodiscard]] inline bool sameVectorNamespace(
    const VectorOwnership& left,
    const VectorOwnership& right) noexcept {
    return left.schema_version == right.schema_version &&
           left.tenant_id == right.tenant_id &&
           left.collection == right.collection;
}

} // namespace themis::index::detail
