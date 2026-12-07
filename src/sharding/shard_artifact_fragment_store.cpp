/**
 * @file shard_artifact_fragment_store.cpp
 * @brief RocksDB-backed immutable tensor artifact fragment storage.
 */
#include "sharding/shard_artifact_fragment_store.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <unordered_map>

namespace themis::sharding {
namespace {

constexpr std::string_view kKeyspace = "themis/shard-artifact-fragment/v1/";
constexpr std::string_view kMetadataSuffix = "/metadata";
constexpr std::string_view kPayloadSuffix = "/payload";
constexpr std::string_view kRevokedSuffix = "/revoked";
constexpr std::string_view kTensorArtifactCatalogPrefix =
    "themis/tensor-projection-catalog/v1/";
constexpr std::size_t kMaxIdentifierBytes = 1024;
constexpr uint64_t kMaxFragmentBytes = 1024ULL * 1024ULL * 1024ULL;
constexpr std::size_t kMetadataBytes = 4 + sizeof(uint64_t) + 64;
constexpr std::size_t kMaxExtraKeyBytes = 4096;
constexpr std::size_t kMaxExtraValueBytes = 16384;

struct FragmentMetadata {
    uint64_t size = 0;
    std::string sha256;
};

std::string encodeKeyComponent(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(hex[byte >> 4]);
        encoded.push_back(hex[byte & 0x0f]);
    }
    return encoded;
}

std::optional<std::string> decodeKeyComponent(std::string_view value) {
    if (value.empty() || value.size() % 2 != 0 ||
        value.size() > kMaxIdentifierBytes * 2) {
        return std::nullopt;
    }
    const auto decode_nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return ch - 'a' + 10;
        }
        return -1;
    };

    std::string decoded;
    decoded.reserve(value.size() / 2);
    for (std::size_t i = 0; i < value.size(); i += 2) {
        const auto high = decode_nibble(value[i]);
        const auto low = decode_nibble(value[i + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        decoded.push_back(static_cast<char>((high << 4) | low));
    }
    return decoded;
}

bool isNonNegativeJsonInteger(const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        return true;
    }
    return value.is_number_integer() && value.get<int64_t>() >= 0;
}

std::string catalogPrefix(
    std::string_view principal_id,
    std::string_view tenant_id,
    std::string_view shard_id) {
    std::string prefix(kTensorArtifactCatalogPrefix);
    prefix += encodeKeyComponent(principal_id);
    prefix.push_back('/');
    prefix += encodeKeyComponent(tenant_id);
    prefix.push_back('/');
    prefix += encodeKeyComponent(shard_id);
    prefix.push_back('/');
    return prefix;
}

std::string sha256Hex(const std::vector<uint8_t>& bytes) {
    static constexpr unsigned char empty_input = 0;
    const auto* input = bytes.empty() ? &empty_input : bytes.data();
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(input, bytes.size(), digest.data(), &digest_size, EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("Unable to compute tensor fragment SHA-256");
    }

    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const auto byte : std::span<const unsigned char>(digest.data(), digest_size)) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0f]);
    }
    return result;
}

bool isLowercaseSha256(std::string_view digest) noexcept {
    return digest.size() == 64 &&
           std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
               return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
           });
}

std::vector<uint8_t> encodeMetadata(uint64_t size, std::string_view digest) {
    std::vector<uint8_t> metadata;
    metadata.reserve(kMetadataBytes);
    metadata.insert(metadata.end(), {'S', 'A', 'F', '1'});
    for (int shift = 56; shift >= 0; shift -= 8) {
        metadata.push_back(static_cast<uint8_t>((size >> shift) & 0xff));
    }
    metadata.insert(metadata.end(), digest.begin(), digest.end());
    return metadata;
}

std::optional<FragmentMetadata> decodeMetadata(const std::vector<uint8_t>& bytes) {
    if (bytes.size() != kMetadataBytes ||
        bytes[0] != 'S' || bytes[1] != 'A' || bytes[2] != 'F' || bytes[3] != '1') {
        return std::nullopt;
    }

    FragmentMetadata metadata;
    for (std::size_t index = 4; index < 12; ++index) {
        metadata.size = (metadata.size << 8) | bytes[index];
    }
    metadata.sha256.assign(bytes.begin() + 12, bytes.end());
    if (!isLowercaseSha256(metadata.sha256)) {
        return std::nullopt;
    }
    return metadata;
}

} // namespace

ShardArtifactFragmentStore::ShardArtifactFragmentStore(
    std::shared_ptr<RocksDBWrapper> storage,
    uint64_t max_fragment_bytes)
    : storage_(std::move(storage)),
      max_fragment_bytes_(max_fragment_bytes) {
    if (!storage_ || !storage_->isOpen()) {
        throw std::invalid_argument("ShardArtifactFragmentStore requires an open RocksDB instance");
    }
    if (max_fragment_bytes_ == 0 || max_fragment_bytes_ > kMaxFragmentBytes) {
        throw std::invalid_argument("Tensor fragment storage limit must be in [1, 1 GiB]");
    }
}

bool ShardArtifactFragmentStore::validIdentifier(std::string_view value) noexcept {
    return !value.empty() && value.size() <= kMaxIdentifierBytes;
}

std::string ShardArtifactFragmentStore::keyPrefix(
    std::string_view principal_id,
    std::string_view shard_id,
    std::string_view artifact_id) {
    std::string prefix(kKeyspace);
    prefix += encodeKeyComponent(principal_id);
    prefix.push_back('/');
    prefix += encodeKeyComponent(shard_id);
    prefix.push_back('/');
    prefix += encodeKeyComponent(artifact_id);
    return prefix;
}

ShardArtifactFragmentStore::PutResult ShardArtifactFragmentStore::put(
    std::string_view principal_id,
    std::string_view shard_id,
    std::string_view artifact_id,
    const std::vector<uint8_t>& payload) {
    return putBatch(principal_id, shard_id,
                    {{std::string(artifact_id), payload}});
}

ShardArtifactFragmentStore::PutResult ShardArtifactFragmentStore::putBatch(
    std::string_view principal_id,
    std::string_view shard_id,
    const std::vector<ImmutableFragmentWrite>& fragments,
    const std::vector<ImmutableExtraRecord>& extra_records) {
    if (!validIdentifier(principal_id) || !validIdentifier(shard_id) ||
        fragments.empty()) {
        return PutResult::InvalidInput;
    }

    std::unordered_map<std::string, std::vector<uint8_t>> unique_fragments;
    unique_fragments.reserve(fragments.size());
    for (const auto& fragment : fragments) {
        if (!validIdentifier(fragment.artifact_id) ||
            fragment.payload.size() > max_fragment_bytes_) {
            return PutResult::InvalidInput;
        }
        const auto [it, inserted] =
            unique_fragments.emplace(fragment.artifact_id, fragment.payload);
        if (!inserted && it->second != fragment.payload) {
            return PutResult::Conflict;
        }
    }

    std::unordered_map<std::string, ImmutableExtraRecord> unique_extra;
    unique_extra.reserve(extra_records.size());
    for (const auto& record : extra_records) {
        if (record.key.empty() || record.key.size() > kMaxExtraKeyBytes ||
            record.value.size() > kMaxExtraValueBytes) {
            return PutResult::InvalidInput;
        }
        const auto [it, inserted] = unique_extra.emplace(record.key, record);
        if (!inserted &&
            (it->second.value != record.value ||
             it->second.write_mode != record.write_mode)) {
            return PutResult::Conflict;
        }
    }

    auto transaction = storage_->beginDurableTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return PutResult::StorageError;
    }

    bool has_new_fragments = false;
    for (const auto& [artifact_id, payload] : unique_fragments) {
        const auto prefix = keyPrefix(principal_id, shard_id, artifact_id);
        const auto metadata_key = prefix + std::string(kMetadataSuffix);
        const auto payload_key = prefix + std::string(kPayloadSuffix);
        const auto revoked_key = prefix + std::string(kRevokedSuffix);
        if (!transaction->getForUpdate(metadata_key) ||
            !transaction->getForUpdate(payload_key) ||
            !transaction->getForUpdate(revoked_key)) {
            transaction->rollback();
            return PutResult::StorageError;
        }

        const auto revoked_read = transaction->getChecked(revoked_key);
        if (!revoked_read) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        if (*revoked_read) {
            transaction->rollback();
            std::fprintf(stderr, "SHARD_FRAGMENT_CONFLICT revoked key=%.*s\n",
                         static_cast<int>(revoked_key.size()), revoked_key.data());
            return PutResult::Conflict;
        }

        const auto metadata_read = transaction->getChecked(metadata_key);
        const auto payload_read = transaction->getChecked(payload_key);
        if (!metadata_read || !payload_read) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        const auto& existing_metadata_bytes = *metadata_read;
        const auto& existing_payload = *payload_read;
        if (existing_metadata_bytes) {
            const auto existing_metadata = decodeMetadata(*existing_metadata_bytes);
            if (!existing_metadata || !existing_payload ||
                existing_metadata->size != existing_payload->size() ||
                existing_metadata->size > max_fragment_bytes_ ||
                sha256Hex(*existing_payload) != existing_metadata->sha256) {
                transaction->rollback();
                return PutResult::StorageError;
            }
            if (*existing_payload != payload) {
                transaction->rollback();
                return PutResult::Conflict;
            }
        } else if (existing_payload) {
            transaction->rollback();
            return PutResult::StorageError;
        } else {
            has_new_fragments = true;
        }
    }

    for (const auto& [key, record] : unique_extra) {
        if (!transaction->getForUpdate(key)) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        const auto existing = transaction->getChecked(key);
        if (!existing) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        if (*existing &&
            record.write_mode == ImmutableExtraRecord::WriteMode::RequireIdentical &&
            **existing != record.value) {
            transaction->rollback();
            std::fprintf(stderr, "SHARD_FRAGMENT_CONFLICT extra key=%.*s\n",
                         static_cast<int>(key.size()), key.data());
            return PutResult::Conflict;
        }
        if (!*existing &&
            record.write_mode ==
                ImmutableExtraRecord::WriteMode::CreateIfAbsentWithNewFragment &&
            !has_new_fragments) {
            transaction->rollback();
            return PutResult::Conflict;
        }
    }

    bool stored = false;
    for (const auto& [artifact_id, payload] : unique_fragments) {
        const auto prefix = keyPrefix(principal_id, shard_id, artifact_id);
        const auto metadata_key = prefix + std::string(kMetadataSuffix);
        const auto payload_key = prefix + std::string(kPayloadSuffix);
        const auto metadata_read = transaction->getChecked(metadata_key);
        if (!metadata_read) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        if (!*metadata_read) {
            const auto digest = sha256Hex(payload);
            const auto metadata =
                encodeMetadata(static_cast<uint64_t>(payload.size()), digest);
            if (!transaction->put(payload_key, payload) ||
                !transaction->put(metadata_key, metadata)) {
                transaction->rollback();
                return PutResult::StorageError;
            }
            stored = true;
        } else {
            if (!transaction->put(payload_key, payload) ||
                !transaction->put(metadata_key, **metadata_read)) {
                transaction->rollback();
                return PutResult::StorageError;
            }
        }
    }
    for (const auto& [key, record] : unique_extra) {
        const auto existing = transaction->getChecked(key);
        if (!existing) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        if (!*existing) {
            stored = true;
            if (!transaction->put(key, record.value)) {
                transaction->rollback();
                return PutResult::StorageError;
            }
        } else if (record.write_mode ==
                   ImmutableExtraRecord::WriteMode::RequireIdentical &&
                   !transaction->put(key, record.value)) {
            transaction->rollback();
            return PutResult::StorageError;
        }
    }
    if (!transaction->commit()) {
        // A commit status is uncertain: RocksDB may already have applied the
        // batch while reporting a WAL sync error. Always reconcile by immutable
        // artifact IDs after recovery; rollback failure remains a StorageError.
        (void)transaction->rollbackWithStatus();
        return PutResult::StorageError;
    }
    return stored ? PutResult::Stored : PutResult::Unchanged;
}

TensorArtifactCatalogPage ShardArtifactFragmentStore::listTensorArtifacts(
    std::string_view principal_id,
    std::string_view tenant_id,
    std::string_view shard_id,
    uint64_t now_unix_ms,
    uint64_t max_age_ms,
    uint32_t page_size,
    std::string_view after_artifact_id) const {
    if (!validIdentifier(principal_id) || !validIdentifier(tenant_id) ||
        !validIdentifier(shard_id) || now_unix_ms == 0 || max_age_ms == 0 ||
        max_age_ms > kMaxTensorArtifactCatalogAgeMs || page_size == 0 ||
        page_size > kMaxTensorArtifactCatalogPageSize ||
        (!after_artifact_id.empty() && !validIdentifier(after_artifact_id))) {
        throw std::invalid_argument("invalid tensor artifact catalog query");
    }
    if (!storage_ || !storage_->isOpen()) {
        throw std::runtime_error("Tensor artifact catalog database is not open");
    }

    const auto prefix = catalogPrefix(principal_id, tenant_id, shard_id);
    auto iterator_result = storage_->prefixIterator(prefix);
    if (!iterator_result) {
        throw std::runtime_error("Unable to create tensor artifact catalog iterator: " +
                                 iterator_result.error().message());
    }
    auto iterator = std::move(iterator_result.value());
    if (!after_artifact_id.empty()) {
        iterator.Seek(prefix + encodeKeyComponent(after_artifact_id) + "/record");
    }

    TensorArtifactCatalogPage page;
    uint32_t scanned = 0;
    std::string last_scanned_artifact_id;
    while (iterator.Valid()) {
        const auto key = iterator.key();
        if (key.substr(0, prefix.size()) != prefix) {
            break;
        }
        const auto encoded_id = key.substr(prefix.size());
        constexpr std::string_view kRecordSuffix = "/record";
        if (encoded_id.size() <= kRecordSuffix.size() ||
            encoded_id.substr(encoded_id.size() - kRecordSuffix.size()) !=
                kRecordSuffix) {
            throw std::runtime_error("Tensor artifact catalog contains an invalid key");
        }
        const auto artifact_id = decodeKeyComponent(
            encoded_id.substr(0, encoded_id.size() - kRecordSuffix.size()));
        if (!artifact_id || !validIdentifier(*artifact_id)) {
            throw std::runtime_error("Tensor artifact catalog contains an invalid artifact ID");
        }
        if (!after_artifact_id.empty() && *artifact_id <= after_artifact_id) {
            iterator.Next();
            continue;
        }
        if (scanned == page_size) {
            page.next_after_artifact_id = std::move(last_scanned_artifact_id);
            break;
        }

        nlohmann::json record;
        uint64_t published_at = 0;
        try {
            const auto value = iterator.value();
            record = nlohmann::json::parse(value.begin(), value.end());
            if (record.value("format", 0) != 1 ||
                record.value("principal", std::string{}) != principal_id ||
                record.value("tenant", std::string{}) != tenant_id ||
                record.value("shard", std::string{}) != shard_id ||
                record.value("artifact", std::string{}) != *artifact_id ||
                !record.contains("published_at_unix_ms") ||
                !isNonNegativeJsonInteger(record["published_at_unix_ms"])) {
                throw std::runtime_error(
                    "Tensor artifact catalog record identity is invalid");
            }
            published_at = record["published_at_unix_ms"].get<uint64_t>();
        } catch (const nlohmann::json::exception& error) {
            throw std::runtime_error(
                std::string("Tensor artifact catalog record is corrupt: ") +
                error.what());
        }
        if (published_at == 0 || published_at > now_unix_ms) {
            throw std::runtime_error("Tensor artifact catalog timestamp is invalid");
        }

        ++scanned;
        last_scanned_artifact_id = *artifact_id;
        if (now_unix_ms - published_at <= max_age_ms &&
            !isRevoked(principal_id, shard_id, *artifact_id)) {
            page.entries.push_back(
                {*artifact_id, std::string(tenant_id), published_at});
        }
        iterator.Next();
    }
    if (const auto error = iterator.statusMessage(); !error.empty()) {
        throw std::runtime_error("Tensor artifact catalog scan failed: " + error);
    }
    return page;
}

bool ShardArtifactFragmentStore::isRevoked(
    std::string_view principal_id,
    std::string_view shard_id,
    std::string_view artifact_id) const {
    if (!validIdentifier(principal_id) || !validIdentifier(shard_id) ||
        !validIdentifier(artifact_id)) {
        throw std::invalid_argument("Tensor fragment identifiers must be non-empty and bounded");
    }
    if (!storage_ || !storage_->isOpen()) {
        throw std::runtime_error("Tensor fragment database is not open");
    }

    const auto revoked_key =
        keyPrefix(principal_id, shard_id, artifact_id) + std::string(kRevokedSuffix);
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        throw std::runtime_error("Unable to begin tensor fragment revocation read");
    }
    const auto revoked = transaction->getChecked(revoked_key);
    transaction->rollback();
    if (!revoked) {
        throw std::runtime_error("Unable to read tensor fragment revocation: " +
                                 revoked.error().message());
    }
    if (!*revoked) {
        return false;
    }
    if (**revoked != std::vector<uint8_t>{'R', 'V', 'K', '1'}) {
        throw std::runtime_error("Tensor fragment revocation marker is corrupt");
    }
    return true;
}

ShardArtifactFragmentStore::PutResult ShardArtifactFragmentStore::revokeBatch(
    std::string_view principal_id,
    std::string_view shard_id,
    const std::vector<std::string>& artifact_ids) {
    if (!validIdentifier(principal_id) || !validIdentifier(shard_id) ||
        artifact_ids.empty()) {
        return PutResult::InvalidInput;
    }

    std::unordered_map<std::string, std::vector<uint8_t>> unique_revocations;
    unique_revocations.reserve(artifact_ids.size());
    const std::vector<uint8_t> revoked_marker{'R', 'V', 'K', '1'};
    for (const auto& artifact_id : artifact_ids) {
        if (!validIdentifier(artifact_id)) {
            return PutResult::InvalidInput;
        }
        unique_revocations.emplace(artifact_id, revoked_marker);
    }

    auto transaction = storage_->beginDurableTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return PutResult::StorageError;
    }

    bool stored = false;
    for (const auto& [artifact_id, marker] : unique_revocations) {
        const auto prefix = keyPrefix(principal_id, shard_id, artifact_id);
        const auto revoked_key = prefix + std::string(kRevokedSuffix);
        if (!transaction->getForUpdate(revoked_key)) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        const auto existing = transaction->getChecked(revoked_key);
        if (!existing) {
            transaction->rollback();
            return PutResult::StorageError;
        }
        if (*existing && **existing != marker) {
            transaction->rollback();
            return PutResult::Conflict;
        }
        if (!*existing) {
            stored = true;
        }
        if (!transaction->put(revoked_key, marker)) {
            transaction->rollback();
            return PutResult::StorageError;
        }
    }
    if (!transaction->commit()) {
        transaction->rollback();
        return PutResult::StorageError;
    }
    return stored ? PutResult::Stored : PutResult::Unchanged;
}

std::optional<TensorFragmentPayload> ShardArtifactFragmentStore::read(
    std::string_view principal_id,
    std::string_view shard_id,
    std::string_view artifact_id,
    uint64_t max_bytes) const {
    if (!validIdentifier(principal_id) || !validIdentifier(shard_id) ||
        !validIdentifier(artifact_id)) {
        throw std::invalid_argument("Tensor fragment identifiers must be non-empty and bounded");
    }
    if (max_bytes == 0 || max_bytes > max_fragment_bytes_) {
        throw std::invalid_argument("Tensor fragment read limit is outside the configured range");
    }
    if (!storage_ || !storage_->isOpen()) {
        throw std::runtime_error("Tensor fragment database is not open");
    }

    const auto prefix = keyPrefix(principal_id, shard_id, artifact_id);
    const auto metadata_key = prefix + std::string(kMetadataSuffix);
    const auto payload_key = prefix + std::string(kPayloadSuffix);
    const auto revoked_key = prefix + std::string(kRevokedSuffix);
    auto transaction = storage_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        throw std::runtime_error("Unable to begin tensor fragment read transaction");
    }

    const auto revoked_read = transaction->getChecked(revoked_key);
    if (!revoked_read) {
        transaction->rollback();
        throw std::runtime_error("Unable to read tensor fragment revocation: " +
                                 revoked_read.error().message());
    }
    if (*revoked_read) {
        transaction->rollback();
        return std::nullopt;
    }

    const auto metadata_read = transaction->getChecked(metadata_key);
    if (!metadata_read) {
        transaction->rollback();
        throw std::runtime_error("Unable to read tensor fragment metadata: " +
                                 metadata_read.error().message());
    }
    const auto& metadata_bytes = *metadata_read;
    if (!metadata_bytes) {
        transaction->rollback();
        return std::nullopt;
    }
    const auto metadata = decodeMetadata(*metadata_bytes);
    if (!metadata || metadata->size > max_fragment_bytes_) {
        transaction->rollback();
        throw std::runtime_error("Tensor fragment metadata is corrupt or exceeds the store limit");
    }
    if (metadata->size > max_bytes) {
        transaction->rollback();
        return std::nullopt;
    }

    auto payload_read = transaction->getChecked(payload_key);
    transaction->rollback();
    if (!payload_read) {
        throw std::runtime_error("Unable to read tensor fragment payload: " +
                                 payload_read.error().message());
    }
    auto& payload = *payload_read;
    if (!payload || payload->size() != metadata->size ||
        sha256Hex(*payload) != metadata->sha256) {
        throw std::runtime_error("Tensor fragment payload is missing or failed SHA-256 verification");
    }
    return TensorFragmentPayload{std::move(*payload), metadata->sha256};
}

} // namespace themis::sharding
