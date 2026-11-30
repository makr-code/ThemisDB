/**
 * @file model_artifact_store.cpp
 * @brief Durable, tenant-keyed storage for immutable Analytics model payloads.
 */
#include "analytics/model_artifact_store.h"

#include "storage/base_entity.h"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace themisdb::analytics {
namespace {

constexpr std::string_view kArtifactCollection = "_ml_model_artifacts:";
constexpr std::string_view kArtifactEntityType = "ML_MODEL_ARTIFACT";
constexpr uint64_t kMaxIdentifierBytes = 1024;
constexpr int64_t kEntitySchemaVersion = 1;
constexpr std::string_view kActiveState = "ACTIVE";
constexpr std::string_view kTombstonedState = "TOMBSTONED";

enum class ArtifactState {
    Active,
    Tombstoned
};

struct Metadata {
    uint64_t payload_size = 0;
    std::string sha256;
    ArtifactState state = ArtifactState::Active;
};

struct DecodedArtifact {
    Metadata metadata;
    std::optional<std::vector<uint8_t>> payload;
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

int hexValue(char value) noexcept {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    return -1;
}

std::optional<std::string> decodeKeyComponent(std::string_view value) {
    if (value.empty() || value.size() % 2 != 0 ||
        value.size() / 2 > kMaxIdentifierBytes) {
        return std::nullopt;
    }

    std::string decoded;
    decoded.reserve(value.size() / 2);
    for (std::size_t index = 0; index < value.size(); index += 2) {
        const int high = hexValue(value[index]);
        const int low = hexValue(value[index + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        decoded.push_back(static_cast<char>((high << 4) | low));
    }
    return decoded;
}

bool startsWith(std::string_view value, std::string_view prefix) noexcept {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

std::string_view byteView(const std::vector<uint8_t>& bytes) noexcept {
    static constexpr char empty_input = 0;
    const auto* data = bytes.empty()
        ? &empty_input
        : reinterpret_cast<const char*>(bytes.data());
    return {data, bytes.size()};
}

bool isLowercaseSha256(std::string_view digest) noexcept {
    return digest.size() == 64 &&
           std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
               return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
           });
}

std::string sha256Hex(std::string_view value) {
    static constexpr unsigned char empty_input = 0;
    const auto* input = value.empty()
        ? &empty_input
        : reinterpret_cast<const unsigned char*>(value.data());
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(input, value.size(), digest.data(), &digest_size, EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("Unable to compute Analytics model artifact SHA-256");
    }

    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(64);
    for (unsigned int index = 0; index < digest_size; ++index) {
        encoded.push_back(hex[digest[index] >> 4]);
        encoded.push_back(hex[digest[index] & 0x0f]);
    }
    return encoded;
}

template<typename T>
std::optional<T> readEntityField(
    const themis::BaseEntity& entity,
    std::string_view name) {
    auto value = entity.getField(name);
    if (!value) {
        return std::nullopt;
    }
    auto* typed_value = std::get_if<T>(&*value);
    if (!typed_value) {
        return std::nullopt;
    }
    return std::move(*typed_value);
}

std::optional<DecodedArtifact> decodeArtifact(
    std::string_view key,
    std::vector<uint8_t> bytes,
    const ModelArtifactIdentity& expected_identity,
    bool include_payload,
    uint64_t payload_limit = std::numeric_limits<uint64_t>::max()) {
    try {
        const themis::BaseEntity entity(key, std::move(bytes));
        const auto entity_type = readEntityField<std::string>(entity, "_type");
        const auto schema_version = readEntityField<int64_t>(entity, "schema_version");
        const auto tenant = readEntityField<std::string>(entity, "tenant_id");
        const auto kind = readEntityField<std::string>(entity, "artifact_kind");
        const auto model = readEntityField<std::string>(entity, "model_id");
        const auto version = readEntityField<std::string>(entity, "version");
        const auto payload_size = readEntityField<int64_t>(entity, "payload_size");
        auto digest = readEntityField<std::string>(entity, "sha256");
        const auto state = readEntityField<std::string>(entity, "state");
        if (!entity_type || std::string_view(*entity_type) != kArtifactEntityType ||
            !schema_version || *schema_version != kEntitySchemaVersion ||
            !tenant || *tenant != expected_identity.tenant_id ||
            !kind || *kind != expected_identity.artifact_kind ||
            !model || *model != expected_identity.model_id ||
            !version || *version != expected_identity.version ||
            !payload_size || *payload_size < 0 ||
            !digest || !isLowercaseSha256(*digest) || !state) {
            return std::nullopt;
        }

        DecodedArtifact artifact;
        artifact.metadata.payload_size = static_cast<uint64_t>(*payload_size);
        artifact.metadata.sha256 = std::move(*digest);
        if (std::string_view(*state) == kActiveState) {
            artifact.metadata.state = ArtifactState::Active;
        } else if (std::string_view(*state) == kTombstonedState) {
            artifact.metadata.state = ArtifactState::Tombstoned;
        } else {
            return std::nullopt;
        }

        if (include_payload &&
            artifact.metadata.payload_size <= payload_limit) {
            artifact.payload = readEntityField<std::vector<uint8_t>>(entity, "payload");
            if (!artifact.payload) {
                return std::nullopt;
            }
        } else if (!include_payload && !entity.hasField("payload")) {
            return std::nullopt;
        }
        return std::move(artifact);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::vector<uint8_t> encodeArtifact(
    std::string_view key,
    const ModelArtifactIdentity& identity,
    const Metadata& metadata,
    std::string_view payload) {
    const std::vector<uint8_t> payload_bytes(payload.begin(), payload.end());
    const themis::BaseEntity::FieldMap fields{
        {"_type", std::string(kArtifactEntityType)},
        {"schema_version", kEntitySchemaVersion},
        {"tenant_id", identity.tenant_id},
        {"artifact_kind", identity.artifact_kind},
        {"model_id", identity.model_id},
        {"version", identity.version},
        {"payload_size", static_cast<int64_t>(metadata.payload_size)},
        {"sha256", metadata.sha256},
        {"state", std::string(
            metadata.state == ArtifactState::Active ? kActiveState : kTombstonedState)},
        {"payload", payload_bytes}
    };
    const themis::BaseEntity entity(key, fields);
    return entity.serialize();
}

std::optional<ModelArtifactIdentity> identityFromArtifactKey(
    std::string_view key,
    std::string_view tenant_prefix) {
    if (!startsWith(key, tenant_prefix)) {
        return std::nullopt;
    }

    const auto relative = key.substr(tenant_prefix.size());
    std::array<std::string_view, 3> encoded_components{};
    std::size_t component_start = 0;
    for (std::size_t index = 0; index < encoded_components.size(); ++index) {
        const auto separator = relative.find('/', component_start);
        if (index + 1 == encoded_components.size()) {
            if (separator != std::string_view::npos) {
                return std::nullopt;
            }
            encoded_components[index] = relative.substr(component_start);
        } else {
            if (separator == std::string_view::npos) {
                return std::nullopt;
            }
            encoded_components[index] =
                relative.substr(component_start, separator - component_start);
            component_start = separator + 1;
        }
    }

    const auto kind = decodeKeyComponent(encoded_components[0]);
    const auto model = decodeKeyComponent(encoded_components[1]);
    const auto version = decodeKeyComponent(encoded_components[2]);
    if (!kind || !model || !version) {
        return std::nullopt;
    }

    const auto tenant_hex = tenant_prefix.substr(
        kArtifactCollection.size(),
        tenant_prefix.size() - kArtifactCollection.size() - 1);
    const auto tenant = decodeKeyComponent(tenant_hex);
    if (!tenant) {
        return std::nullopt;
    }
    return ModelArtifactIdentity{*tenant, *kind, *model, *version};
}

} // namespace

ModelArtifactStore::ModelArtifactStore(
    std::shared_ptr<themis::RocksDBWrapper> storage,
    uint64_t max_payload_bytes,
    std::size_t max_page_size)
    : storage_(std::move(storage)),
      max_payload_bytes_(max_payload_bytes),
      max_page_size_(max_page_size) {
    if (!storage_ || !storage_->isOpen()) {
        throw std::invalid_argument("ModelArtifactStore requires an open RocksDB instance");
    }
    if (max_payload_bytes_ == 0 ||
        max_payload_bytes_ > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
        max_page_size_ == 0) {
        throw std::invalid_argument("ModelArtifactStore limits are outside supported bounds");
    }
}

bool ModelArtifactStore::validIdentifier(std::string_view value) noexcept {
    return !value.empty() && value.size() <= kMaxIdentifierBytes;
}

bool ModelArtifactStore::validIdentity(const ModelArtifactIdentity& identity) noexcept {
    return validIdentifier(identity.tenant_id) &&
           validIdentifier(identity.artifact_kind) &&
           validIdentifier(identity.model_id) &&
           validIdentifier(identity.version);
}

std::string ModelArtifactStore::tenantPrefix(std::string_view tenant_id) {
    std::string prefix(kArtifactCollection);
    prefix += encodeKeyComponent(tenant_id);
    prefix.push_back('/');
    return prefix;
}

std::string ModelArtifactStore::artifactKey(const ModelArtifactIdentity& identity) {
    auto key = tenantPrefix(identity.tenant_id);
    key += encodeKeyComponent(identity.artifact_kind);
    key.push_back('/');
    key += encodeKeyComponent(identity.model_id);
    key.push_back('/');
    key += encodeKeyComponent(identity.version);
    return key;
}

ModelArtifactStore::PutStatus ModelArtifactStore::put(
    const ModelArtifactIdentity& identity,
    std::string_view payload) {
    if (!validIdentity(identity) ||
        static_cast<uint64_t>(payload.size()) > max_payload_bytes_) {
        return PutStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return PutStatus::StorageError;
    }

    const auto digest = sha256Hex(payload);
    const auto key = artifactKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return PutStatus::StorageError;
    }

    auto existing_bytes = transaction->getChecked(key);
    if (!existing_bytes) {
        transaction->rollback();
        return PutStatus::StorageError;
    }
    if (*existing_bytes) {
        auto existing = decodeArtifact(
            key, std::move(**existing_bytes), identity, true, max_payload_bytes_);
        if (!existing) {
            transaction->rollback();
            return PutStatus::Corrupt;
        }
        if (existing->metadata.state == ArtifactState::Tombstoned) {
            transaction->rollback();
            return PutStatus::Conflict;
        }
        if (existing->metadata.payload_size > max_payload_bytes_) {
            transaction->rollback();
            return PutStatus::TooLarge;
        }
        if (!existing->payload ||
            existing->payload->size() != existing->metadata.payload_size ||
            sha256Hex(byteView(*existing->payload)) != existing->metadata.sha256) {
            transaction->rollback();
            return PutStatus::Corrupt;
        }
        if (byteView(*existing->payload) != payload ||
            existing->metadata.sha256 != digest) {
            transaction->rollback();
            return PutStatus::Conflict;
        }
        transaction->rollback();
        return PutStatus::Unchanged;
    }

    const Metadata metadata{
        static_cast<uint64_t>(payload.size()),
        digest,
        ArtifactState::Active
    };
    const auto entity_bytes = encodeArtifact(key, identity, metadata, payload);
    if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return PutStatus::StorageError;
    }
    return PutStatus::Stored;
}

ModelArtifactStore::ReadResult ModelArtifactStore::get(
    const ModelArtifactIdentity& identity,
    uint64_t max_bytes) const {
    if (!validIdentity(identity) || max_bytes == 0) {
        return {ReadStatus::InvalidInput, std::nullopt};
    }
    if (!storage_ || !storage_->isOpen()) {
        return {ReadStatus::StorageError, std::nullopt};
    }

    const auto key = artifactKey(identity);
    auto transaction = storage_->beginTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return {ReadStatus::StorageError, std::nullopt};
    }

    auto entity_read = transaction->getChecked(key);
    transaction->rollback();
    if (!entity_read) {
        return {ReadStatus::StorageError, std::nullopt};
    }
    if (!*entity_read) {
        return {ReadStatus::NotFound, std::nullopt};
    }

    auto artifact = decodeArtifact(
        key,
        std::move(**entity_read),
        identity,
        true,
        std::min(max_bytes, max_payload_bytes_));
    if (!artifact) {
        return {ReadStatus::Corrupt, std::nullopt};
    }
    if (artifact->metadata.state == ArtifactState::Tombstoned) {
        return {ReadStatus::Tombstoned, std::nullopt};
    }
    if (artifact->metadata.payload_size > std::min(max_bytes, max_payload_bytes_) ||
        artifact->metadata.payload_size >
            static_cast<uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return {ReadStatus::TooLarge, std::nullopt};
    }
    if (!artifact->payload ||
        artifact->payload->size() != artifact->metadata.payload_size ||
        sha256Hex(byteView(*artifact->payload)) != artifact->metadata.sha256) {
        return {ReadStatus::Corrupt, std::nullopt};
    }

    return {
        ReadStatus::Found,
        ModelArtifactRecord{
            identity,
            std::move(*artifact->payload),
            std::move(artifact->metadata.sha256)
        }
    };
}

ModelArtifactStore::TombstoneStatus ModelArtifactStore::tombstone(
    const ModelArtifactIdentity& identity) {
    if (!validIdentity(identity)) {
        return TombstoneStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return TombstoneStatus::StorageError;
    }

    const auto key = artifactKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return TombstoneStatus::StorageError;
    }

    auto entity_read = transaction->getChecked(key);
    if (!entity_read) {
        transaction->rollback();
        return TombstoneStatus::StorageError;
    }
    if (!*entity_read) {
        transaction->rollback();
        return TombstoneStatus::NotFound;
    }

    auto artifact = decodeArtifact(
        key, std::move(**entity_read), identity, true, max_payload_bytes_);
    if (!artifact) {
        transaction->rollback();
        return TombstoneStatus::Corrupt;
    }
    if (artifact->metadata.state == ArtifactState::Tombstoned) {
        transaction->rollback();
        return TombstoneStatus::AlreadyTombstoned;
    }
    if (artifact->metadata.payload_size > max_payload_bytes_) {
        transaction->rollback();
        return TombstoneStatus::TooLarge;
    }
    if (!artifact->payload ||
        artifact->payload->size() != artifact->metadata.payload_size ||
        sha256Hex(byteView(*artifact->payload)) != artifact->metadata.sha256) {
        transaction->rollback();
        return TombstoneStatus::Corrupt;
    }

    artifact->metadata.state = ArtifactState::Tombstoned;
    const auto entity_bytes = encodeArtifact(
        key, identity, artifact->metadata, byteView(*artifact->payload));
    if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return TombstoneStatus::StorageError;
    }
    return TombstoneStatus::Tombstoned;
}

ModelArtifactStore::ListPage ModelArtifactStore::listPage(
    std::string_view tenant_id,
    std::size_t page_size,
    std::string_view after_cursor) const {
    ListPage page;
    if (!validIdentifier(tenant_id) || page_size == 0 ||
        page_size > max_page_size_) {
        page.status = ListStatus::InvalidInput;
        return page;
    }
    const auto prefix = tenantPrefix(tenant_id);
    if (!after_cursor.empty() &&
        (!startsWith(after_cursor, prefix) ||
         !identityFromArtifactKey(after_cursor, prefix))) {
        page.status = ListStatus::InvalidInput;
        return page;
    }
    if (!storage_ || !storage_->isOpen()) {
        page.status = ListStatus::StorageError;
        return page;
    }

    auto snapshot_result = storage_->createSnapshot();
    if (!snapshot_result) {
        page.status = ListStatus::StorageError;
        return page;
    }
    auto snapshot = std::move(snapshot_result.value());
    auto iterator_result = storage_->newSafeIterator(snapshot);
    if (!iterator_result) {
        page.status = ListStatus::StorageError;
        return page;
    }
    auto iterator = std::move(iterator_result.value());
    iterator.Seek(std::string(after_cursor.empty() ? std::string_view(prefix) : after_cursor));

    std::string last_key;
    while (iterator.Valid()) {
        const auto key = iterator.key();
        if (!startsWith(key, prefix)) {
            break;
        }
        if (!after_cursor.empty() && key == after_cursor) {
            iterator.Next();
            continue;
        }
        if (page.artifacts.size() == page_size) {
            page.next_cursor = std::move(last_key);
            break;
        }

        const auto identity = identityFromArtifactKey(key, prefix);
        const auto value = iterator.value();
        std::vector<uint8_t> entity_bytes(value.begin(), value.end());
        const auto artifact = identity
            ? decodeArtifact(key, std::move(entity_bytes), *identity, false)
            : std::nullopt;
        if (!identity || !artifact) {
            page.artifacts.clear();
            page.next_cursor.clear();
            page.status = ListStatus::Corrupt;
            return page;
        }

        page.artifacts.push_back(ModelArtifactSummary{
            *identity,
            artifact->metadata.payload_size,
            artifact->metadata.sha256,
            artifact->metadata.state == ArtifactState::Tombstoned
        });
        last_key.assign(key);
        iterator.Next();
    }

    if (!iterator.statusMessage().empty()) {
        page.artifacts.clear();
        page.next_cursor.clear();
        page.status = ListStatus::StorageError;
        return page;
    }
    page.status = ListStatus::Ok;
    return page;
}

} // namespace themisdb::analytics
