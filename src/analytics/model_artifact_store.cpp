/**
 * @file model_artifact_store.cpp
 * @brief Durable, tenant-keyed storage for immutable Analytics model payloads.
 */
#include "analytics/model_artifact_store.h"

#include "analytics/automl.h"
#include "analytics/forecasting.h"
#include "storage/base_entity.h"
#include "training/training_interfaces.h"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace themisdb::analytics {
namespace {

constexpr std::string_view kArtifactCollection = "_ml_model_artifacts:";
constexpr std::string_view kArtifactEntityType = "ML_MODEL_ARTIFACT";
constexpr std::string_view kAliasCollection = "_ml_model_artifact_aliases:";
constexpr std::string_view kAliasEntityType = "ML_MODEL_ARTIFACT_ALIAS";
constexpr std::string_view kLeaseCollection = "_ml_model_artifact_leases:";
constexpr std::string_view kLeaseEntityType = "ML_MODEL_ARTIFACT_LEASE";
constexpr std::string_view kTrainingRunCollection = "_ml_training_runs:";
constexpr std::string_view kTrainingRunEntityType = "ML_TRAINING_RUN";
constexpr std::string_view kTrainingSnapshotCollection = "_ml_training_snapshots:";
constexpr std::string_view kTrainingSnapshotEntityType = "ML_TRAINING_SNAPSHOT";
constexpr uint64_t kMaxIdentifierBytes = 1024;
constexpr int64_t kTrainingRunEntitySchemaVersion = 2;
constexpr int64_t kArtifactEntitySchemaVersion = 1;
constexpr int64_t kEntitySchemaVersion = kArtifactEntitySchemaVersion;
constexpr std::size_t kMaxSnapshotRecords = 100000;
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
    std::optional<int64_t> tombstoned_at_unix_ms;
};

struct DecodedArtifact {
    Metadata metadata;
    std::optional<std::vector<uint8_t>> payload;
};

enum class PayloadValidation {
    Valid,
    UnsupportedKind,
    Incompatible
};

PayloadValidation validateArtifactPayload(
    std::string_view artifact_kind,
    std::string_view payload) {
    try {
        if (artifact_kind == "automl") {
            const auto model = AutoMLModel::deserialize(std::string(payload));
            return model.isTrained()
                ? PayloadValidation::Valid
                : PayloadValidation::Incompatible;
        }
        if (artifact_kind == "forecast") {
            const auto model = ForecastModel::deserialize(std::string(payload));
            return model.isFitted()
                ? PayloadValidation::Valid
                : PayloadValidation::Incompatible;
        }
    } catch (const std::exception&) {
        return PayloadValidation::Incompatible;
    } catch (...) {
        return PayloadValidation::Incompatible;
    }
    return PayloadValidation::UnsupportedKind;
}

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

bool isSnapshotNamespaceComponent(std::string_view value) noexcept {
    return !value.empty() && value.size() <= kMaxIdentifierBytes &&
           std::all_of(value.begin(), value.end(), [](unsigned char ch) {
               return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
                      ch == '.' || ch == '~';
           });
}

void appendLengthDelimited(std::string& output, std::string_view value) {
    const auto size = static_cast<uint64_t>(value.size());
    for (int shift = 56; shift >= 0; shift -= 8) {
        output.push_back(static_cast<char>((size >> shift) & 0xffU));
    }
    output.append(value);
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
        if (entity.hasField("tombstoned_at_unix_ms")) {
            artifact.metadata.tombstoned_at_unix_ms =
                readEntityField<int64_t>(entity, "tombstoned_at_unix_ms");
            if (!artifact.metadata.tombstoned_at_unix_ms ||
                *artifact.metadata.tombstoned_at_unix_ms <= 0 ||
                artifact.metadata.state != ArtifactState::Tombstoned) {
                return std::nullopt;
            }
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
    themis::BaseEntity::FieldMap fields{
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
    if (metadata.tombstoned_at_unix_ms) {
        fields.emplace("tombstoned_at_unix_ms", *metadata.tombstoned_at_unix_ms);
    }
    const themis::BaseEntity entity(key, fields);
    return entity.serialize();
}

    std::string makeServingLeaseKey(
        const ModelArtifactIdentity& identity,
        std::string_view lease_id) {
        std::string key(kLeaseCollection);
        key += encodeKeyComponent(identity.tenant_id);
        key.push_back('/');
        key += encodeKeyComponent(identity.artifact_kind);
        key.push_back('/');
        key += encodeKeyComponent(identity.model_id);
        key.push_back('/');
        key += encodeKeyComponent(identity.version);
        key.push_back('/');
        key += encodeKeyComponent(lease_id);
        return key;
    }

    std::vector<uint8_t> encodeServingLease(
        std::string_view key,
        const ModelArtifactIdentity& identity,
        std::string_view lease_id,
        int64_t expires_at_unix_ms) {
        const themis::BaseEntity::FieldMap fields{
            {"_type", std::string(kLeaseEntityType)},
            {"schema_version", kEntitySchemaVersion},
            {"tenant_id", identity.tenant_id},
            {"artifact_kind", identity.artifact_kind},
            {"model_id", identity.model_id},
            {"version", identity.version},
            {"lease_id", std::string(lease_id)},
            {"expires_at_unix_ms", expires_at_unix_ms}
        };
        const themis::BaseEntity entity(key, fields);
        return entity.serialize();
    }

    std::optional<int64_t> decodeServingLease(
        std::string_view key,
        std::vector<uint8_t> bytes,
        const ModelArtifactIdentity& expected_identity,
        std::string_view expected_lease_id) {
        try {
            const themis::BaseEntity entity(key, std::move(bytes));
            const auto entity_type = readEntityField<std::string>(entity, "_type");
            const auto schema_version = readEntityField<int64_t>(entity, "schema_version");
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto version = readEntityField<std::string>(entity, "version");
            const auto lease_id = readEntityField<std::string>(entity, "lease_id");
            const auto expires = readEntityField<int64_t>(entity, "expires_at_unix_ms");
            if (!entity_type || std::string_view(*entity_type) != kLeaseEntityType ||
                !schema_version || *schema_version != kEntitySchemaVersion ||
                !tenant || *tenant != expected_identity.tenant_id ||
                !kind || *kind != expected_identity.artifact_kind ||
                !model || *model != expected_identity.model_id ||
                !version || *version != expected_identity.version ||
                !lease_id || *lease_id != expected_lease_id ||
                !expires || *expires <= 0 || entity.hasField("payload")) {
                return std::nullopt;
            }
            return expires;
        } catch (const std::runtime_error&) {
            return std::nullopt;
        }
    }

std::vector<uint8_t> encodeAlias(
    std::string_view key,
    const ModelArtifactAliasIdentity& identity,
    std::string_view version) {
    const themis::BaseEntity::FieldMap fields{
        {"_type", std::string(kAliasEntityType)},
        {"schema_version", kEntitySchemaVersion},
        {"tenant_id", identity.tenant_id},
        {"artifact_kind", identity.artifact_kind},
        {"model_id", identity.model_id},
        {"alias", identity.alias},
        {"version", std::string(version)}
    };
    const themis::BaseEntity entity(key, fields);
    return entity.serialize();
}

std::optional<std::string> decodeAlias(
    std::string_view key,
    std::vector<uint8_t> bytes,
    const ModelArtifactAliasIdentity& expected_identity) {
    try {
        const themis::BaseEntity entity(key, std::move(bytes));
        const auto entity_type = readEntityField<std::string>(entity, "_type");
        const auto schema_version = readEntityField<int64_t>(entity, "schema_version");
        const auto tenant = readEntityField<std::string>(entity, "tenant_id");
        const auto kind = readEntityField<std::string>(entity, "artifact_kind");
        const auto model = readEntityField<std::string>(entity, "model_id");
        const auto alias = readEntityField<std::string>(entity, "alias");
        const auto version = readEntityField<std::string>(entity, "version");
        if (!entity_type || std::string_view(*entity_type) != kAliasEntityType ||
            !schema_version || *schema_version != kEntitySchemaVersion ||
            !tenant || *tenant != expected_identity.tenant_id ||
            !kind || *kind != expected_identity.artifact_kind ||
            !model || *model != expected_identity.model_id ||
            !alias || *alias != expected_identity.alias ||
            !version || version->empty() ||
            version->size() > kMaxIdentifierBytes || entity.hasField("payload")) {
            return std::nullopt;
        }
        return version;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::string_view jobStatusName(themis::training::JobStatus status) noexcept {
    using themis::training::JobStatus;
    switch (status) {
        case JobStatus::Queued: return "QUEUED";
        case JobStatus::Running: return "RUNNING";
        case JobStatus::Completed: return "COMPLETED";
        case JobStatus::Failed: return "FAILED";
        case JobStatus::Cancelled: return "CANCELLED";
    }
    return {};
}

std::optional<themis::training::JobStatus> parseJobStatus(
    std::string_view status) noexcept {
    using themis::training::JobStatus;
    if (status == "QUEUED") return JobStatus::Queued;
    if (status == "RUNNING") return JobStatus::Running;
    if (status == "COMPLETED") return JobStatus::Completed;
    if (status == "FAILED") return JobStatus::Failed;
    if (status == "CANCELLED") return JobStatus::Cancelled;
    return std::nullopt;
}

bool validRunIdentity(const TrainingRunIdentity& identity) noexcept {
    return !identity.tenant_id.empty() &&
           identity.tenant_id.size() <= kMaxIdentifierBytes &&
           !identity.run_id.empty() &&
           identity.run_id.size() <= kMaxIdentifierBytes;
}

std::string makeTrainingRunKey(const TrainingRunIdentity& identity) {
    std::string key(kTrainingRunCollection);
    key += encodeKeyComponent(identity.tenant_id);
    key.push_back('/');
    key += encodeKeyComponent(identity.run_id);
    return key;
}

std::string makeTrainingSnapshotKey(const TrainingRunIdentity& identity) {
    return std::string(kTrainingSnapshotCollection) +
           encodeKeyComponent(identity.tenant_id) + ":" +
           encodeKeyComponent(identity.run_id);
}

std::optional<TrainingRunIdentity> identityFromTrainingRunKey(
    std::string_view key,
    std::string_view tenant_prefix,
    std::string_view tenant_id) {
    if (!startsWith(key, tenant_prefix)) {
        return std::nullopt;
    }

    const auto run_id = decodeKeyComponent(key.substr(tenant_prefix.size()));
    if (!run_id) {
        return std::nullopt;
    }
    TrainingRunIdentity identity{std::string(tenant_id), *run_id};
    if (!validRunIdentity(identity) || makeTrainingRunKey(identity) != key) {
        return std::nullopt;
    }
    return identity;
}

std::optional<TrainingRunRecord> decodeTrainingRun(
    std::string_view key,
    std::vector<uint8_t> bytes,
    const TrainingRunIdentity& expected_identity) {
    try {
        const themis::BaseEntity entity(key, std::move(bytes));
        const auto entity_type = readEntityField<std::string>(entity, "_type");
        const auto schema_version = readEntityField<int64_t>(entity, "schema_version");
        const auto tenant = readEntityField<std::string>(entity, "tenant_id");
        const auto run_id = readEntityField<std::string>(entity, "run_id");
        const auto dataset_collection =
            readEntityField<std::string>(entity, "dataset_collection");
        const auto dataset_revision =
            readEntityField<std::string>(entity, "dataset_revision_ref");
        const auto stored_status = readEntityField<std::string>(entity, "status");
        const auto created_at = readEntityField<int64_t>(entity, "created_at_unix_ms");
        const auto updated_at = readEntityField<int64_t>(entity, "updated_at_unix_ms");
        std::optional<themis::training::JobStatus> status;
        if (stored_status) {
            status = parseJobStatus(*stored_status);
        }
        const bool verified_schema =
            schema_version && *schema_version == kTrainingRunEntitySchemaVersion;
        if (!entity_type || *entity_type != kTrainingRunEntityType ||
            !schema_version ||
            (*schema_version != kArtifactEntitySchemaVersion && !verified_schema) ||
            !tenant || *tenant != expected_identity.tenant_id ||
            !run_id || *run_id != expected_identity.run_id ||
            !dataset_collection || dataset_collection->empty() ||
            dataset_collection->size() > kMaxIdentifierBytes ||
            !dataset_revision || dataset_revision->empty() ||
            dataset_revision->size() > kMaxIdentifierBytes ||
            !status || !created_at || *created_at < 0 ||
            !updated_at || *updated_at < *created_at ||
            entity.hasField("payload")) {
            return std::nullopt;
        }
        TrainingRunRecord run{
            expected_identity,
            InternalDatasetRevisionRef{
                *dataset_collection, *dataset_revision},
            *status,
            *created_at,
            *updated_at
        };
        if (verified_schema) {
            const auto snapshot_sequence =
                readEntityField<int64_t>(entity, "dataset_snapshot_sequence");
            const auto snapshot_record_count =
                readEntityField<int64_t>(entity, "dataset_snapshot_record_count");
            const auto snapshot_encoded_bytes =
                readEntityField<int64_t>(entity, "dataset_snapshot_encoded_bytes");
            const auto snapshot_sha256 =
                readEntityField<std::string>(entity, "dataset_snapshot_sha256");
            if (!snapshot_sequence || *snapshot_sequence <= 0 ||
                !snapshot_record_count || *snapshot_record_count <= 0 ||
                !snapshot_encoded_bytes || *snapshot_encoded_bytes <= 0 ||
                !snapshot_sha256 || !isLowercaseSha256(*snapshot_sha256)) {
                return std::nullopt;
            }
            run.dataset_revision_verified = true;
            run.dataset_snapshot_sequence =
                static_cast<uint64_t>(*snapshot_sequence);
            run.dataset_snapshot_record_count =
                static_cast<uint64_t>(*snapshot_record_count);
            run.dataset_snapshot_encoded_bytes =
                static_cast<uint64_t>(*snapshot_encoded_bytes);
            run.dataset_snapshot_sha256 = *snapshot_sha256;
        }
        const auto output_kind =
            readEntityField<std::string>(entity, "output_artifact_kind");
        const auto output_model =
            readEntityField<std::string>(entity, "output_model_id");
        const auto output_version =
            readEntityField<std::string>(entity, "output_artifact_version");
        const auto output_sha256 =
            readEntityField<std::string>(entity, "output_artifact_sha256");
        const auto execution_error =
            readEntityField<std::string>(entity, "execution_error");
        const auto output_fields =
            static_cast<int>(output_kind.has_value()) +
            static_cast<int>(output_model.has_value()) +
            static_cast<int>(output_version.has_value()) +
            static_cast<int>(output_sha256.has_value());
        if (output_fields != 0 && output_fields != 4) {
            return std::nullopt;
        }
        if (output_kind &&
            (output_kind->empty() || output_kind->size() > kMaxIdentifierBytes ||
             output_model->empty() || output_model->size() > kMaxIdentifierBytes ||
             output_version->empty() ||
             output_version->size() > kMaxIdentifierBytes ||
             !isLowercaseSha256(*output_sha256))) {
            return std::nullopt;
        }
        if (execution_error && (execution_error->empty() ||
                                execution_error->size() > 4096)) {
            return std::nullopt;
        }
        if (((output_kind || execution_error) &&
             run.status != themis::training::JobStatus::Completed &&
             run.status != themis::training::JobStatus::Failed)) {
            return std::nullopt;
        }
        if (output_kind) {
            run.output_artifact = ModelArtifactIdentity{
                expected_identity.tenant_id, *output_kind, *output_model,
                *output_version};
            run.output_artifact_sha256 = *output_sha256;
        }
        if (execution_error) {
            run.execution_error = *execution_error;
        }
        return run;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::vector<uint8_t> encodeTrainingRun(
    std::string_view key,
    const TrainingRunRecord& run) {
    const auto status = jobStatusName(run.status);
    if (status.empty()) {
        throw std::invalid_argument("Unsupported training JobStatus");
    }
    themis::BaseEntity::FieldMap fields{
        {"_type", std::string(kTrainingRunEntityType)},
        {"schema_version", run.dataset_revision_verified
            ? kTrainingRunEntitySchemaVersion
            : kArtifactEntitySchemaVersion},
        {"tenant_id", run.identity.tenant_id},
        {"run_id", run.identity.run_id},
        {"dataset_collection", run.dataset.collection},
        {"dataset_revision_ref", run.dataset.revision},
        {"status", std::string(status)},
        {"created_at_unix_ms", run.created_at_unix_ms},
        {"updated_at_unix_ms", run.updated_at_unix_ms}
    };
    if (run.dataset_revision_verified) {
        fields.emplace("dataset_snapshot_sequence",
            static_cast<int64_t>(run.dataset_snapshot_sequence));
        fields.emplace("dataset_snapshot_record_count",
            static_cast<int64_t>(run.dataset_snapshot_record_count));
        fields.emplace("dataset_snapshot_encoded_bytes",
            static_cast<int64_t>(run.dataset_snapshot_encoded_bytes));
        fields.emplace("dataset_snapshot_sha256", run.dataset_snapshot_sha256);
    }
    if (run.output_artifact) {
        fields.emplace("output_artifact_kind",
                       run.output_artifact->artifact_kind);
        fields.emplace("output_model_id", run.output_artifact->model_id);
        fields.emplace("output_artifact_version",
                       run.output_artifact->version);
        fields.emplace("output_artifact_sha256", run.output_artifact_sha256);
    }
    if (!run.execution_error.empty()) {
        fields.emplace("execution_error", run.execution_error);
    }
    const themis::BaseEntity entity(key, fields);
    return entity.serialize();
}

std::optional<ModelArtifactStore::DatasetSnapshot> decodeTrainingSnapshot(
    std::string_view key,
    std::vector<uint8_t> bytes,
    const TrainingRunIdentity& expected_identity,
    uint64_t payload_limit) {
    try {
        const themis::BaseEntity entity(key, std::move(bytes));
        const auto entity_type = readEntityField<std::string>(entity, "_type");
        const auto schema_version = readEntityField<int64_t>(entity, "schema_version");
        const auto tenant = readEntityField<std::string>(entity, "tenant_id");
        const auto run_id = readEntityField<std::string>(entity, "run_id");
        const auto sequence =
            readEntityField<int64_t>(entity, "dataset_snapshot_sequence");
        const auto record_count =
            readEntityField<int64_t>(entity, "dataset_snapshot_record_count");
        const auto encoded_bytes =
            readEntityField<int64_t>(entity, "dataset_snapshot_encoded_bytes");
        const auto sha256 =
            readEntityField<std::string>(entity, "dataset_snapshot_sha256");
        const auto payload = readEntityField<std::vector<uint8_t>>(
            entity, "payload");
        if (!entity_type || *entity_type != kTrainingSnapshotEntityType ||
            !schema_version || *schema_version != kEntitySchemaVersion ||
            !tenant || *tenant != expected_identity.tenant_id ||
            !run_id || *run_id != expected_identity.run_id ||
            !sequence || *sequence <= 0 ||
            !record_count || *record_count <= 0 ||
            !encoded_bytes || *encoded_bytes <= 0 ||
            static_cast<uint64_t>(*encoded_bytes) > payload_limit ||
            !sha256 || !isLowercaseSha256(*sha256) || !payload ||
            payload->size() != static_cast<std::size_t>(*encoded_bytes) ||
            sha256Hex(byteView(*payload)) != *sha256) {
            return std::nullopt;
        }
        return ModelArtifactStore::DatasetSnapshot{
            static_cast<uint64_t>(*sequence),
            static_cast<uint64_t>(*record_count),
            static_cast<uint64_t>(*encoded_bytes),
            *sha256,
            std::move(*payload)};
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::vector<uint8_t> encodeTrainingSnapshot(
    std::string_view key,
    const TrainingRunIdentity& identity,
    const ModelArtifactStore::DatasetSnapshot& snapshot) {
    const themis::BaseEntity::FieldMap fields{
        {"_type", std::string(kTrainingSnapshotEntityType)},
        {"schema_version", kEntitySchemaVersion},
        {"tenant_id", identity.tenant_id},
        {"run_id", identity.run_id},
        {"dataset_snapshot_sequence",
         static_cast<int64_t>(snapshot.rocksdb_sequence)},
        {"dataset_snapshot_record_count",
         static_cast<int64_t>(snapshot.record_count)},
        {"dataset_snapshot_encoded_bytes",
         static_cast<int64_t>(snapshot.encoded_bytes)},
        {"dataset_snapshot_sha256", snapshot.sha256},
        {"payload", snapshot.encoded_records}
    };
    const themis::BaseEntity entity(key, fields);
    return entity.serialize();
}

int64_t currentUnixMillis() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return millis < 0 ? 0 : millis;
}

bool permittedRunTransition(
    themis::training::JobStatus current,
    themis::training::JobStatus desired) noexcept {
    using themis::training::JobStatus;
    if (current == JobStatus::Queued) {
        return desired == JobStatus::Running || desired == JobStatus::Cancelled;
    }
    if (current == JobStatus::Running) {
        return desired == JobStatus::Completed ||
               desired == JobStatus::Failed ||
               desired == JobStatus::Cancelled;
    }
    return false;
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

bool ModelArtifactStore::validAliasIdentity(
    const ModelArtifactAliasIdentity& identity) noexcept {
    return validIdentifier(identity.tenant_id) &&
           validIdentifier(identity.artifact_kind) &&
           validIdentifier(identity.model_id) &&
           validIdentifier(identity.alias);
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

std::string ModelArtifactStore::aliasKey(
    const ModelArtifactAliasIdentity& identity) {
    std::string key(kAliasCollection);
    key += encodeKeyComponent(identity.tenant_id);
    key.push_back('/');
    key += encodeKeyComponent(identity.artifact_kind);
    key.push_back('/');
    key += encodeKeyComponent(identity.model_id);
    key.push_back('/');
    key += encodeKeyComponent(identity.alias);
    return key;
}

std::string ModelArtifactStore::trainingRunKey(
    const TrainingRunIdentity& identity) {
    return makeTrainingRunKey(identity);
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

    auto existing_bytes = transaction->get(key);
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

    const auto payload_validation =
        validateArtifactPayload(identity.artifact_kind, payload);
    if (payload_validation == PayloadValidation::UnsupportedKind) {
        transaction->rollback();
        return PutStatus::UnsupportedKind;
    }
    if (payload_validation == PayloadValidation::Incompatible) {
        transaction->rollback();
        return PutStatus::IncompatiblePayload;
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

    auto entity_read = transaction->get(key);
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

    auto entity_read = transaction->get(key);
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
    const auto now = currentUnixMillis();
    if (now > 0) {
        artifact->metadata.tombstoned_at_unix_ms = now;
    }
    const auto entity_bytes = encodeArtifact(
        key, identity, artifact->metadata, byteView(*artifact->payload));
    if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return TombstoneStatus::StorageError;
    }
    return TombstoneStatus::Tombstoned;
}

ModelArtifactStore::RetentionStatus ModelArtifactStore::assessRetention(
    const ModelArtifactIdentity& identity,
    const ModelArtifactRetentionPolicy& policy) const {
    if (!validIdentity(identity) ||
        (policy.minimum_retention_ms && *policy.minimum_retention_ms <= 0)) {
        return RetentionStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return RetentionStatus::StorageError;
    }

    const auto key = artifactKey(identity);
    auto transaction = storage_->beginTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return RetentionStatus::StorageError;
    }
    auto entity_read = transaction->get(key);
    transaction->rollback();
    if (!entity_read) {
        return RetentionStatus::StorageError;
    }
    if (!*entity_read) {
        return RetentionStatus::NotFound;
    }
    const auto artifact = decodeArtifact(
        key, std::move(**entity_read), identity, false);
    if (!artifact) {
        return RetentionStatus::Corrupt;
    }
    if (artifact->metadata.state != ArtifactState::Tombstoned) {
        return RetentionStatus::NotTombstoned;
    }
    if (!policy.minimum_retention_ms) {
        return RetentionStatus::Retained;
    }
    const auto now = currentUnixMillis();
    if (!artifact->metadata.tombstoned_at_unix_ms || now <= 0 ||
        now < *artifact->metadata.tombstoned_at_unix_ms) {
        return RetentionStatus::UnknownTombstoneTime;
    }
    return now - *artifact->metadata.tombstoned_at_unix_ms >= *policy.minimum_retention_ms
        ? RetentionStatus::Elapsed
        : RetentionStatus::Retained;
}

ModelArtifactStore::AliasPromoteStatus ModelArtifactStore::promoteAlias(
    const ModelArtifactAliasIdentity& identity,
    std::string_view version,
    std::optional<std::string> expected_version) {
    if (!validAliasIdentity(identity) || !validIdentifier(version) ||
        (expected_version && !validIdentifier(*expected_version))) {
        return AliasPromoteStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return AliasPromoteStatus::StorageError;
    }

    const ModelArtifactIdentity target_identity{
        identity.tenant_id, identity.artifact_kind, identity.model_id, std::string(version)};
    const auto target_key = artifactKey(target_identity);
    const auto key = aliasKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key) ||
        !transaction->getForUpdate(target_key)) {
        if (transaction) {
            transaction->rollback();
        }
        return AliasPromoteStatus::StorageError;
    }

    auto alias_read = transaction->get(key);
    auto target_read = transaction->get(target_key);
    if (!alias_read || !target_read) {
        transaction->rollback();
        return AliasPromoteStatus::StorageError;
    }

    std::optional<std::string> current_version;
    if (*alias_read) {
        current_version = decodeAlias(key, std::move(**alias_read), identity);
        if (!current_version) {
            transaction->rollback();
            return AliasPromoteStatus::Corrupt;
        }
    }
    if (!*target_read) {
        transaction->rollback();
        return AliasPromoteStatus::TargetNotFound;
    }

    auto target = decodeArtifact(
        target_key, std::move(**target_read), target_identity, true, max_payload_bytes_);
    if (!target) {
        transaction->rollback();
        return AliasPromoteStatus::Corrupt;
    }
    if (target->metadata.state == ArtifactState::Tombstoned) {
        transaction->rollback();
        return AliasPromoteStatus::TargetTombstoned;
    }
    if (target->metadata.payload_size > max_payload_bytes_) {
        transaction->rollback();
        return AliasPromoteStatus::TooLarge;
    }
    if (!target->payload ||
        target->payload->size() != target->metadata.payload_size ||
        sha256Hex(byteView(*target->payload)) != target->metadata.sha256) {
        transaction->rollback();
        return AliasPromoteStatus::Corrupt;
    }
    if (validateArtifactPayload(
            identity.artifact_kind, byteView(*target->payload)) !=
        PayloadValidation::Valid) {
        transaction->rollback();
        return AliasPromoteStatus::TargetIncompatible;
    }

    const bool expected_matches = expected_version
        ? current_version && *current_version == *expected_version
        : !current_version;
    if (!expected_matches) {
        transaction->rollback();
        return AliasPromoteStatus::Conflict;
    }
    if (current_version && *current_version == version) {
        transaction->rollback();
        return AliasPromoteStatus::Unchanged;
    }

    const auto entity_bytes = encodeAlias(key, identity, version);
    if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return AliasPromoteStatus::StorageError;
    }
    return AliasPromoteStatus::Promoted;
}

ModelArtifactStore::AliasRemoveStatus ModelArtifactStore::removeAlias(
    const ModelArtifactAliasIdentity& identity,
    std::string_view expected_version) {
    if (!validAliasIdentity(identity) || !validIdentifier(expected_version)) {
        return AliasRemoveStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return AliasRemoveStatus::StorageError;
    }
    const auto key = aliasKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return AliasRemoveStatus::StorageError;
    }
    auto alias_read = transaction->get(key);
    if (!alias_read) {
        transaction->rollback();
        return AliasRemoveStatus::StorageError;
    }
    if (!*alias_read) {
        transaction->rollback();
        return AliasRemoveStatus::NotFound;
    }
    const auto current = decodeAlias(key, std::move(**alias_read), identity);
    if (!current) {
        transaction->rollback();
        return AliasRemoveStatus::Corrupt;
    }
    if (*current != expected_version) {
        transaction->rollback();
        return AliasRemoveStatus::Conflict;
    }
    if (!transaction->del(key) || !transaction->commit()) {
        transaction->rollback();
        return AliasRemoveStatus::StorageError;
    }
    return AliasRemoveStatus::Removed;
}

ModelArtifactStore::ServingLeaseStatus ModelArtifactStore::acquireServingLease(
    const ModelArtifactIdentity& identity,
    std::string_view lease_id,
    int64_t ttl_ms) {
    if (!validIdentity(identity) || !validIdentifier(lease_id) ||
        ttl_ms <= 0) {
        return ServingLeaseStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return ServingLeaseStatus::StorageError;
    }

    const auto artifact_key = artifactKey(identity);
    const auto lease_key = makeServingLeaseKey(identity, lease_id);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(artifact_key) ||
        !transaction->getForUpdate(lease_key)) {
        if (transaction) transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }

    auto artifact_read = transaction->get(artifact_key);
    if (!artifact_read) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    if (!*artifact_read) {
        transaction->rollback();
        return ServingLeaseStatus::NotFound;
    }
    const auto artifact = decodeArtifact(
        artifact_key, std::move(**artifact_read), identity, false);
    if (!artifact) {
        transaction->rollback();
        return ServingLeaseStatus::Corrupt;
    }
    if (artifact->metadata.state != ArtifactState::Active) {
        transaction->rollback();
        return ServingLeaseStatus::Tombstoned;
    }

    const auto now = currentUnixMillis();
    if (now <= 0) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    if (ttl_ms > std::numeric_limits<int64_t>::max() - now) {
        transaction->rollback();
        return ServingLeaseStatus::InvalidInput;
    }

    auto lease_read = transaction->get(lease_key);
    if (!lease_read) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    ServingLeaseStatus status = ServingLeaseStatus::Acquired;
    if (*lease_read) {
        const auto expires = decodeServingLease(
            lease_key, std::move(**lease_read), identity, lease_id);
        if (!expires) {
            transaction->rollback();
            return ServingLeaseStatus::Corrupt;
        }
        status = *expires <= now
            ? ServingLeaseStatus::Acquired
            : ServingLeaseStatus::Renewed;
    }

    const auto expires_at = now + ttl_ms;
    const auto entity_bytes = encodeServingLease(
        lease_key, identity, lease_id, expires_at);
    if (!transaction->put(lease_key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    return status;
}

ModelArtifactStore::ServingLeaseStatus ModelArtifactStore::releaseServingLease(
    const ModelArtifactIdentity& identity,
    std::string_view lease_id) {
    if (!validIdentity(identity) || !validIdentifier(lease_id)) {
        return ServingLeaseStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return ServingLeaseStatus::StorageError;
    }

    const auto lease_key = makeServingLeaseKey(identity, lease_id);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(lease_key)) {
        if (transaction) transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    auto lease_read = transaction->get(lease_key);
    if (!lease_read) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    if (!*lease_read) {
        transaction->rollback();
        return ServingLeaseStatus::NotFound;
    }
    if (!decodeServingLease(
            lease_key, std::move(**lease_read), identity, lease_id)) {
        transaction->rollback();
        return ServingLeaseStatus::Corrupt;
    }
    if (!transaction->del(lease_key) || !transaction->commit()) {
        transaction->rollback();
        return ServingLeaseStatus::StorageError;
    }
    return ServingLeaseStatus::Released;
}

ModelArtifactStore::PurgeStatus ModelArtifactStore::purge(
    const ModelArtifactIdentity& identity,
    const ModelArtifactRetentionPolicy& policy) {
    if (!validIdentity(identity)) {
        return PurgeStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return PurgeStatus::StorageError;
    }

    const auto retention = assessRetention(identity, policy);
    switch (retention) {
        case RetentionStatus::Elapsed:
            break;
        case RetentionStatus::Retained:
        case RetentionStatus::UnknownTombstoneTime:
            return PurgeStatus::RetentionBlocked;
        case RetentionStatus::NotTombstoned:
            return PurgeStatus::NotTombstoned;
        case RetentionStatus::NotFound:
            return PurgeStatus::NotFound;
        case RetentionStatus::InvalidInput:
            return PurgeStatus::InvalidInput;
        case RetentionStatus::Corrupt:
            return PurgeStatus::Corrupt;
        case RetentionStatus::StorageError:
            return PurgeStatus::StorageError;
    }

    const auto now = currentUnixMillis();
    if (now <= 0) {
        return PurgeStatus::RetentionBlocked;
    }

    // No alias may still point at this exact target version.
    auto alias_snapshot = storage_->createSnapshot();
    if (!alias_snapshot) {
        return PurgeStatus::StorageError;
    }
    auto alias_snapshot_handle = std::move(alias_snapshot.value());
    auto alias_iterator = storage_->newSafeIterator(alias_snapshot_handle);
    if (!alias_iterator) {
        return PurgeStatus::StorageError;
    }
    auto aliases = std::move(alias_iterator.value());
    aliases.Seek(std::string(kAliasCollection));
    while (aliases.Valid()) {
        const auto key = aliases.key();
        if (!startsWith(key, kAliasCollection)) {
            break;
        }
        const std::vector<uint8_t> bytes(aliases.value().begin(), aliases.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto alias = readEntityField<std::string>(entity, "alias");
            const auto version = readEntityField<std::string>(entity, "version");
            if (!tenant || !kind || !model || !alias || !version) {
                return PurgeStatus::Corrupt;
            }
            const ModelArtifactAliasIdentity alias_identity{
                *tenant, *kind, *model, *alias};
            if (!validAliasIdentity(alias_identity) ||
                aliasKey(alias_identity) != key ||
                !decodeAlias(key, bytes, alias_identity)) {
                return PurgeStatus::Corrupt;
            }
            if (*tenant == identity.tenant_id &&
                *kind == identity.artifact_kind &&
                *model == identity.model_id &&
                *version == identity.version) {
                return PurgeStatus::AliasReferenced;
            }
        } catch (const std::runtime_error&) {
            return PurgeStatus::Corrupt;
        }
        aliases.Next();
    }
    if (!aliases.statusMessage().empty()) {
        return PurgeStatus::StorageError;
    }

    // Expired lease records are stale and will be deleted atomically with the payload.
    // Live lease records block purge.
    std::vector<std::string> expired_lease_keys;
    auto lease_snapshot = storage_->createSnapshot();
    if (!lease_snapshot) {
        return PurgeStatus::StorageError;
    }
    auto lease_snapshot_handle = std::move(lease_snapshot.value());
    auto lease_iterator = storage_->newSafeIterator(lease_snapshot_handle);
    if (!lease_iterator) {
        return PurgeStatus::StorageError;
    }
    auto leases = std::move(lease_iterator.value());
    leases.Seek(std::string(kLeaseCollection));
    while (leases.Valid()) {
        const auto key = leases.key();
        if (!startsWith(key, kLeaseCollection)) {
            break;
        }
        const std::vector<uint8_t> bytes(leases.value().begin(), leases.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto version = readEntityField<std::string>(entity, "version");
            const auto lease_id = readEntityField<std::string>(entity, "lease_id");
            const auto expires = readEntityField<int64_t>(entity, "expires_at_unix_ms");
            if (!tenant || !kind || !model || !version || !lease_id || !expires) {
                return PurgeStatus::Corrupt;
            }
            const ModelArtifactIdentity lease_identity{
                *tenant, *kind, *model, *version};
            if (!validIdentity(lease_identity) || !validIdentifier(*lease_id) ||
                makeServingLeaseKey(lease_identity, *lease_id) != key ||
                !decodeServingLease(key, bytes, lease_identity, *lease_id)) {
                return PurgeStatus::Corrupt;
            }
            if (*tenant == identity.tenant_id &&
                *kind == identity.artifact_kind &&
                *model == identity.model_id &&
                *version == identity.version) {
                if (*expires > now) {
                    return PurgeStatus::ServingLeaseReferenced;
                }
                expired_lease_keys.push_back(std::string(key));
            }
        } catch (const std::runtime_error&) {
            return PurgeStatus::Corrupt;
        }
        leases.Next();
    }
    if (!leases.statusMessage().empty()) {
        return PurgeStatus::StorageError;
    }

    const auto artifact_key = artifactKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(artifact_key)) {
        if (transaction) transaction->rollback();
        return PurgeStatus::StorageError;
    }
    auto artifact_read = transaction->get(artifact_key);
    if (!artifact_read) {
        transaction->rollback();
        return PurgeStatus::StorageError;
    }
    if (!*artifact_read) {
        transaction->rollback();
        return PurgeStatus::NotFound;
    }
    const auto artifact = decodeArtifact(
        artifact_key, std::move(**artifact_read), identity, false);
    if (!artifact) {
        transaction->rollback();
        return PurgeStatus::Corrupt;
    }
    if (artifact->metadata.state != ArtifactState::Tombstoned) {
        transaction->rollback();
        return PurgeStatus::NotTombstoned;
    }

    // Recheck aliases while holding target's durable lock.  This closes the race
    // where an alias was promoted after the earlier snapshot and before purge.
    auto final_alias_snapshot = storage_->createSnapshot();
    if (!final_alias_snapshot) {
        transaction->rollback();
        return PurgeStatus::StorageError;
    }
    auto final_alias_handle = std::move(final_alias_snapshot.value());
    auto final_alias_iterator = storage_->newSafeIterator(final_alias_handle);
    if (!final_alias_iterator) {
        transaction->rollback();
        return PurgeStatus::StorageError;
    }
    auto final_aliases = std::move(final_alias_iterator.value());
    final_aliases.Seek(std::string(kAliasCollection));
    while (final_aliases.Valid()) {
        const auto key = final_aliases.key();
        if (!startsWith(key, kAliasCollection)) {
            break;
        }
        const std::vector<uint8_t> bytes(
            final_aliases.value().begin(), final_aliases.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto alias = readEntityField<std::string>(entity, "alias");
            const auto version = readEntityField<std::string>(entity, "version");
            if (!tenant || !kind || !model || !alias || !version) {
                transaction->rollback();
                return PurgeStatus::Corrupt;
            }
            const ModelArtifactAliasIdentity alias_identity{
                *tenant, *kind, *model, *alias};
            if (!validAliasIdentity(alias_identity) ||
                aliasKey(alias_identity) != key ||
                !decodeAlias(key, bytes, alias_identity)) {
                transaction->rollback();
                return PurgeStatus::Corrupt;
            }
            if (*tenant == identity.tenant_id &&
                *kind == identity.artifact_kind &&
                *model == identity.model_id &&
                *version == identity.version) {
                transaction->rollback();
                return PurgeStatus::AliasReferenced;
            }
        } catch (const std::runtime_error&) {
            transaction->rollback();
            return PurgeStatus::Corrupt;
        }
        final_aliases.Next();
    }
    if (!final_aliases.statusMessage().empty()) {
        transaction->rollback();
        return PurgeStatus::StorageError;
    }
    for (const auto& lease_key : expired_lease_keys) {
        if (!transaction->getForUpdate(lease_key)) {
            transaction->rollback();
            return PurgeStatus::StorageError;
        }
        if (!transaction->del(lease_key)) {
            transaction->rollback();
            return PurgeStatus::StorageError;
        }
    }
    if (!transaction->del(artifact_key) || !transaction->commit()) {
        transaction->rollback();
        return PurgeStatus::StorageError;
    }
    return PurgeStatus::Purged;
}

ModelArtifactStore::AliasReadResult ModelArtifactStore::getAlias(
    const ModelArtifactAliasIdentity& identity,
    uint64_t max_bytes) const {
    if (!validAliasIdentity(identity) || max_bytes == 0) {
        return {AliasReadStatus::InvalidInput, std::nullopt};
    }
    if (!storage_ || !storage_->isOpen()) {
        return {AliasReadStatus::StorageError, std::nullopt};
    }

    auto transaction = storage_->beginTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return {AliasReadStatus::StorageError, std::nullopt};
    }

    const auto key = aliasKey(identity);
    auto alias_read = transaction->get(key);
    if (!alias_read) {
        transaction->rollback();
        return {AliasReadStatus::StorageError, std::nullopt};
    }
    if (!*alias_read) {
        transaction->rollback();
        return {AliasReadStatus::NotFound, std::nullopt};
    }
    const auto version = decodeAlias(key, std::move(**alias_read), identity);
    if (!version) {
        transaction->rollback();
        return {AliasReadStatus::Corrupt, std::nullopt};
    }

    const ModelArtifactIdentity target_identity{
        identity.tenant_id, identity.artifact_kind, identity.model_id, *version};
    const auto target_key = artifactKey(target_identity);
    auto target_read = transaction->get(target_key);
    transaction->rollback();
    if (!target_read) {
        return {AliasReadStatus::StorageError, std::nullopt};
    }
    if (!*target_read) {
        return {AliasReadStatus::TargetNotFound, std::nullopt};
    }

    const auto effective_limit = std::min(max_bytes, max_payload_bytes_);
    auto target = decodeArtifact(
        target_key, std::move(**target_read), target_identity, true, effective_limit);
    if (!target) {
        return {AliasReadStatus::Corrupt, std::nullopt};
    }
    if (target->metadata.state == ArtifactState::Tombstoned) {
        return {AliasReadStatus::TargetTombstoned, std::nullopt};
    }
    if (target->metadata.payload_size > effective_limit ||
        target->metadata.payload_size >
            static_cast<uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return {AliasReadStatus::TooLarge, std::nullopt};
    }
    if (!target->payload ||
        target->payload->size() != target->metadata.payload_size ||
        sha256Hex(byteView(*target->payload)) != target->metadata.sha256) {
        return {AliasReadStatus::Corrupt, std::nullopt};
    }
    if (validateArtifactPayload(
            identity.artifact_kind, byteView(*target->payload)) !=
        PayloadValidation::Valid) {
        return {AliasReadStatus::TargetIncompatible, std::nullopt};
    }

    return {
        AliasReadStatus::Found,
        ModelArtifactRecord{
            target_identity,
            std::move(*target->payload),
            std::move(target->metadata.sha256)
        }
    };
}

ModelArtifactStore::ReconciliationResult ModelArtifactStore::reconcile() {
    ReconciliationResult result;
    if (!storage_ || !storage_->isOpen()) {
        return result;
    }
    const auto now = currentUnixMillis();
    if (now <= 0) {
        return result;
    }

    const auto validate_artifact =
        [this](std::string_view key,
               std::vector<uint8_t> bytes,
               const ModelArtifactIdentity& identity,
               bool* oversized) -> bool {
        if (!validIdentity(identity) || artifactKey(identity) != key) {
            return false;
        }
        const auto artifact = decodeArtifact(
            key, std::move(bytes), identity, true);
        const bool valid = artifact && artifact->payload &&
               artifact->payload->size() == artifact->metadata.payload_size &&
               sha256Hex(byteView(*artifact->payload)) ==
                   artifact->metadata.sha256 &&
               validateArtifactPayload(
                   identity.artifact_kind, byteView(*artifact->payload)) ==
                   PayloadValidation::Valid;
        if (valid && oversized) {
            *oversized = artifact->metadata.payload_size > max_payload_bytes_;
        }
        return valid;
    };

    auto artifact_snapshot = storage_->createSnapshot();
    if (!artifact_snapshot) {
        return result;
    }
    auto artifact_iterator =
        storage_->newSafeIterator(std::move(artifact_snapshot.value()));
    if (!artifact_iterator) {
        return result;
    }
    auto artifacts = std::move(artifact_iterator.value());
    artifacts.Seek(std::string(kArtifactCollection));
    while (artifacts.Valid() && startsWith(artifacts.key(), kArtifactCollection)) {
        const std::string key(artifacts.key());
        const std::vector<uint8_t> bytes(
            artifacts.value().begin(), artifacts.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto version = readEntityField<std::string>(entity, "version");
            bool oversized = false;
            if (!tenant || !kind || !model || !version ||
                !validate_artifact(
                    key, bytes, {*tenant, *kind, *model, *version}, &oversized)) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            result.oversized_artifacts += oversized ? 1 : 0;
            ++result.artifacts_checked;
        } catch (const std::runtime_error&) {
            result.status = ReconciliationStatus::Corrupt;
            return result;
        }
        artifacts.Next();
    }
    if (!artifacts.statusMessage().empty()) {
        return result;
    }

    auto alias_snapshot = storage_->createSnapshot();
    if (!alias_snapshot) {
        return result;
    }
    auto alias_iterator = storage_->newSafeIterator(std::move(alias_snapshot.value()));
    if (!alias_iterator) {
        return result;
    }
    auto aliases = std::move(alias_iterator.value());
    aliases.Seek(std::string(kAliasCollection));
    while (aliases.Valid() && startsWith(aliases.key(), kAliasCollection)) {
        const std::string key(aliases.key());
        const std::vector<uint8_t> bytes(
            aliases.value().begin(), aliases.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto alias = readEntityField<std::string>(entity, "alias");
            const auto version = readEntityField<std::string>(entity, "version");
            if (!tenant || !kind || !model || !alias || !version) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            const ModelArtifactAliasIdentity identity{
                *tenant, *kind, *model, *alias};
            if (!validAliasIdentity(identity) || aliasKey(identity) != key ||
                !decodeAlias(key, bytes, identity)) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            const ModelArtifactIdentity target{
                *tenant, *kind, *model, *version};
            const auto target_key = artifactKey(target);
            auto target_read = storage_->get(target_key);
            if (!target_read) {
                return result;
            }
            if (!*target_read ||
                !validate_artifact(
                    target_key, std::move(**target_read), target, nullptr)) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            ++result.aliases_checked;
        } catch (const std::runtime_error&) {
            result.status = ReconciliationStatus::Corrupt;
            return result;
        }
        aliases.Next();
    }
    if (!aliases.statusMessage().empty()) {
        return result;
    }

    struct ExpiredLease {
        std::string key;
        ModelArtifactIdentity identity;
        std::string lease_id;
    };
    std::vector<ExpiredLease> expired_leases;
    auto lease_snapshot = storage_->createSnapshot();
    if (!lease_snapshot) {
        return result;
    }
    auto lease_iterator = storage_->newSafeIterator(std::move(lease_snapshot.value()));
    if (!lease_iterator) {
        return result;
    }
    auto leases = std::move(lease_iterator.value());
    leases.Seek(std::string(kLeaseCollection));
    while (leases.Valid() && startsWith(leases.key(), kLeaseCollection)) {
        const std::string key(leases.key());
        const std::vector<uint8_t> bytes(
            leases.value().begin(), leases.value().end());
        try {
            const themis::BaseEntity entity(key, bytes);
            const auto tenant = readEntityField<std::string>(entity, "tenant_id");
            const auto kind = readEntityField<std::string>(entity, "artifact_kind");
            const auto model = readEntityField<std::string>(entity, "model_id");
            const auto version = readEntityField<std::string>(entity, "version");
            const auto lease_id = readEntityField<std::string>(entity, "lease_id");
            if (!tenant || !kind || !model || !version || !lease_id) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            const ModelArtifactIdentity identity{
                *tenant, *kind, *model, *version};
            const auto expires =
                decodeServingLease(key, bytes, identity, *lease_id);
            if (!validIdentity(identity) || !validIdentifier(*lease_id) ||
                makeServingLeaseKey(identity, *lease_id) != key || !expires) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            const auto target_key = artifactKey(identity);
            auto target_read = storage_->get(target_key);
            if (!target_read) {
                return result;
            }
            if (!*target_read ||
                !validate_artifact(
                    target_key, std::move(**target_read), identity, nullptr)) {
                result.status = ReconciliationStatus::Corrupt;
                return result;
            }
            if (*expires <= now) {
                expired_leases.push_back({key, identity, *lease_id});
            } else {
                ++result.live_leases_checked;
            }
        } catch (const std::runtime_error&) {
            result.status = ReconciliationStatus::Corrupt;
            return result;
        }
        leases.Next();
    }
    if (!leases.statusMessage().empty()) {
        return result;
    }

    for (const auto& expired : expired_leases) {
        auto transaction = storage_->beginDurableTransaction(
            themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
        if (!transaction || !transaction->isActive() ||
            !transaction->getForUpdate(expired.key)) {
            if (transaction) transaction->rollback();
            return result;
        }
        auto lease_read = transaction->get(expired.key);
        if (!lease_read) {
            transaction->rollback();
            return result;
        }
        if (!*lease_read) {
            transaction->rollback();
            continue;
        }
        const auto expires = decodeServingLease(
            expired.key, std::move(**lease_read),
            expired.identity, expired.lease_id);
        if (!expires) {
            transaction->rollback();
            result.status = ReconciliationStatus::Corrupt;
            return result;
        }
        if (*expires > now) {
            transaction->rollback();
            ++result.live_leases_checked;
            continue;
        }
        if (!transaction->del(expired.key) || !transaction->commit()) {
            transaction->rollback();
            return result;
        }
        ++result.expired_leases_removed;
    }

    result.status = result.expired_leases_removed > 0
        ? ReconciliationStatus::Repaired
        : ReconciliationStatus::Clean;
    return result;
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

ModelArtifactStore::DatasetSnapshotResult
ModelArtifactStore::captureDatasetSnapshot(
    std::string_view tenant_id,
    std::string_view collection) const {
    DatasetSnapshotResult result;
    if (!isSnapshotNamespaceComponent(tenant_id) ||
        !isSnapshotNamespaceComponent(collection)) {
        result.status = DatasetSnapshotStatus::InvalidInput;
        return result;
    }
    if (!storage_ || !storage_->isOpen()) {
        result.status = DatasetSnapshotStatus::StorageError;
        return result;
    }

    auto snapshot_result = storage_->createSnapshot();
    if (!snapshot_result) {
        result.status = DatasetSnapshotStatus::StorageError;
        return result;
    }
    auto snapshot = std::move(snapshot_result).value();
    auto iterator_result = storage_->newSafeIterator(snapshot);
    if (!iterator_result) {
        result.status = DatasetSnapshotStatus::StorageError;
        return result;
    }
    auto& iterator = iterator_result.value();
    const std::string prefix =
        "tenant:" + std::string(tenant_id) + ":entity:" +
        std::string(collection) + ":";
    std::string canonical;
    uint64_t record_count = 0;
    uint64_t encoded_bytes = 0;
    for (iterator.Seek(prefix); iterator.Valid(); iterator.Next()) {
        const auto key = iterator.key();
        if (key.substr(0, prefix.size()) != prefix) {
            break;
        }
        const auto value = iterator.value();
        if (record_count == kMaxSnapshotRecords ||
            value.size() > max_payload_bytes_ ||
            key.size() > max_payload_bytes_ ||
            encoded_bytes > max_payload_bytes_ ||
            key.size() + value.size() + 16 >
                max_payload_bytes_ - encoded_bytes) {
            result.status = DatasetSnapshotStatus::TooLarge;
            return result;
        }
        try {
            auto entity = themis::BaseEntity::deserialize(
                std::string(key.substr(prefix.size())),
                std::vector<uint8_t>(value.begin(), value.end()));
            if (!entity.isParseSuccessful()) {
                result.status = DatasetSnapshotStatus::Corrupt;
                return result;
            }
        } catch (const std::runtime_error&) {
            result.status = DatasetSnapshotStatus::Corrupt;
            return result;
        }
        appendLengthDelimited(canonical, key);
        appendLengthDelimited(canonical, value);
        encoded_bytes += static_cast<uint64_t>(key.size() + value.size() + 16);
        ++record_count;
    }
    if (!iterator.statusMessage().empty()) {
        result.status = DatasetSnapshotStatus::StorageError;
        return result;
    }
    if (record_count == 0) {
        result.status = DatasetSnapshotStatus::NotFound;
        return result;
    }

    result.snapshot = DatasetSnapshot{
        snapshot.sequenceNumber(), record_count, encoded_bytes,
        sha256Hex(canonical),
        std::vector<uint8_t>(canonical.begin(), canonical.end())};
    result.status = DatasetSnapshotStatus::Captured;
    return result;
}

ModelArtifactStore::TrainingRunCreateStatus ModelArtifactStore::createTrainingRun(
    const TrainingRunIdentity& identity,
    const InternalDatasetRevisionRef& dataset) {
    return createTrainingRun(identity, dataset, DatasetSnapshot{});
}

ModelArtifactStore::TrainingRunCreateStatus ModelArtifactStore::createTrainingRun(
    const TrainingRunIdentity& identity,
    const InternalDatasetRevisionRef& dataset,
    const DatasetSnapshot& snapshot) {
    if (!validRunIdentity(identity) ||
        !validIdentifier(dataset.collection) ||
        !validIdentifier(dataset.revision)) {
        return TrainingRunCreateStatus::InvalidInput;
    }
    const bool verified = !snapshot.sha256.empty();
    if (verified &&
        (snapshot.rocksdb_sequence == 0 ||
         snapshot.rocksdb_sequence >
             static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
         snapshot.record_count == 0 ||
         snapshot.record_count >
             static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
         snapshot.encoded_bytes == 0 ||
         snapshot.encoded_bytes >
             static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
         snapshot.encoded_records.size() != snapshot.encoded_bytes ||
         !isLowercaseSha256(snapshot.sha256) ||
         sha256Hex(byteView(snapshot.encoded_records)) != snapshot.sha256)) {
        return TrainingRunCreateStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return TrainingRunCreateStatus::StorageError;
    }

    const auto key = trainingRunKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return TrainingRunCreateStatus::StorageError;
    }

    auto existing = transaction->get(key);
    if (!existing) {
        transaction->rollback();
        return TrainingRunCreateStatus::StorageError;
    }
    if (*existing) {
        const auto run = decodeTrainingRun(key, std::move(**existing), identity);
        if (!run) {
            transaction->rollback();
            return TrainingRunCreateStatus::Corrupt;
        }
        if (run->dataset.collection == dataset.collection &&
            run->dataset.revision == dataset.revision &&
            run->dataset_revision_verified == verified &&
            (!verified ||
             (run->dataset_snapshot_record_count == snapshot.record_count &&
              run->dataset_snapshot_encoded_bytes == snapshot.encoded_bytes &&
              run->dataset_snapshot_sha256 == snapshot.sha256))) {
            if (verified) {
                const auto snapshot_key = makeTrainingSnapshotKey(identity);
                auto existing_snapshot =
                    transaction->getChecked(snapshot_key, max_payload_bytes_);
                if (!existing_snapshot || !*existing_snapshot ||
                    !decodeTrainingSnapshot(
                        snapshot_key, std::move(**existing_snapshot), identity,
                        max_payload_bytes_)) {
                    transaction->rollback();
                    return TrainingRunCreateStatus::Corrupt;
                }
            }
            transaction->rollback();
            return TrainingRunCreateStatus::Unchanged;
        }
        transaction->rollback();
        return TrainingRunCreateStatus::Conflict;
    }

    const auto now = currentUnixMillis();
    TrainingRunRecord run{
        identity,
        dataset,
        themis::training::JobStatus::Queued,
        now,
        now
    };
    if (verified) {
        run.dataset_revision_verified = true;
        run.dataset_snapshot_sequence = snapshot.rocksdb_sequence;
        run.dataset_snapshot_record_count = snapshot.record_count;
        run.dataset_snapshot_encoded_bytes = snapshot.encoded_bytes;
        run.dataset_snapshot_sha256 = snapshot.sha256;
    }
    const auto entity_bytes = encodeTrainingRun(key, run);
    if (verified) {
        const auto snapshot_key = makeTrainingSnapshotKey(identity);
        if (!transaction->getForUpdate(snapshot_key) ||
            !transaction->put(
                snapshot_key, encodeTrainingSnapshot(snapshot_key, identity, snapshot)) ||
            !transaction->put(key, entity_bytes) || !transaction->commit()) {
            transaction->rollback();
            return TrainingRunCreateStatus::StorageError;
        }
    } else if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return TrainingRunCreateStatus::StorageError;
    }
    return TrainingRunCreateStatus::Created;
}

ModelArtifactStore::TrainingRunReadResult ModelArtifactStore::getTrainingRun(
    const TrainingRunIdentity& identity) const {
    if (!validRunIdentity(identity)) {
        return {TrainingRunReadStatus::InvalidInput, std::nullopt};
    }
    if (!storage_ || !storage_->isOpen()) {
        return {TrainingRunReadStatus::StorageError, std::nullopt};
    }

    const auto key = trainingRunKey(identity);
    auto transaction = storage_->beginTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return {TrainingRunReadStatus::StorageError, std::nullopt};
    }

    auto entity_read = transaction->get(key);
    transaction->rollback();
    if (!entity_read) {
        return {TrainingRunReadStatus::StorageError, std::nullopt};
    }
    if (!*entity_read) {
        return {TrainingRunReadStatus::NotFound, std::nullopt};
    }

    auto run = decodeTrainingRun(key, std::move(**entity_read), identity);
    if (!run) {
        return {TrainingRunReadStatus::Corrupt, std::nullopt};
    }
    return {TrainingRunReadStatus::Found, std::move(run)};
}

ModelArtifactStore::TrainingSnapshotReadResult
ModelArtifactStore::getTrainingSnapshot(
    const TrainingRunIdentity& identity) const {
    if (!validRunIdentity(identity)) {
        return {TrainingSnapshotReadStatus::InvalidInput, std::nullopt};
    }
    if (!storage_ || !storage_->isOpen()) {
        return {TrainingSnapshotReadStatus::StorageError, std::nullopt};
    }
    const auto key = makeTrainingSnapshotKey(identity);
    auto transaction = storage_->beginTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        if (transaction) {
            transaction->rollback();
        }
        return {TrainingSnapshotReadStatus::StorageError, std::nullopt};
    }
    auto bytes = transaction->getChecked(key, max_payload_bytes_);
    transaction->rollback();
    if (!bytes) {
        return {TrainingSnapshotReadStatus::StorageError, std::nullopt};
    }
    if (!*bytes) {
        return {TrainingSnapshotReadStatus::NotFound, std::nullopt};
    }
    auto snapshot = decodeTrainingSnapshot(
        key, std::move(**bytes), identity, max_payload_bytes_);
    if (!snapshot) {
        return {TrainingSnapshotReadStatus::Corrupt, std::nullopt};
    }
    return {TrainingSnapshotReadStatus::Found, std::move(snapshot)};
}

ModelArtifactStore::TrainingRunPage ModelArtifactStore::listTrainingRuns(
    std::string_view tenant_id,
    std::size_t page_size,
    std::string_view after_cursor) const {
    TrainingRunPage page;
    if (!validIdentifier(tenant_id) || page_size == 0 ||
        page_size > max_page_size_) {
        page.status = TrainingRunListStatus::InvalidInput;
        return page;
    }

    std::string prefix(kTrainingRunCollection);
    prefix += encodeKeyComponent(tenant_id);
    prefix.push_back('/');
    if (!after_cursor.empty() &&
        !identityFromTrainingRunKey(after_cursor, prefix, tenant_id)) {
        page.status = TrainingRunListStatus::InvalidInput;
        return page;
    }
    if (!storage_ || !storage_->isOpen()) {
        page.status = TrainingRunListStatus::StorageError;
        return page;
    }

    auto snapshot_result = storage_->createSnapshot();
    if (!snapshot_result) {
        page.status = TrainingRunListStatus::StorageError;
        return page;
    }
    auto snapshot = std::move(snapshot_result.value());
    auto iterator_result = storage_->newSafeIterator(snapshot);
    if (!iterator_result) {
        page.status = TrainingRunListStatus::StorageError;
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
        if (page.runs.size() == page_size) {
            page.next_cursor = std::move(last_key);
            break;
        }

        const auto identity = identityFromTrainingRunKey(key, prefix, tenant_id);
        const auto value = iterator.value();
        std::vector<uint8_t> entity_bytes(value.begin(), value.end());
        const auto run = identity
            ? decodeTrainingRun(key, std::move(entity_bytes), *identity)
            : std::nullopt;
        if (!identity || !run) {
            page.runs.clear();
            page.next_cursor.clear();
            page.status = TrainingRunListStatus::Corrupt;
            return page;
        }

        page.runs.push_back(std::move(*run));
        last_key.assign(key);
        iterator.Next();
    }

    if (!iterator.statusMessage().empty()) {
        page.runs.clear();
        page.next_cursor.clear();
        page.status = TrainingRunListStatus::StorageError;
        return page;
    }
    page.status = TrainingRunListStatus::Ok;
    return page;
}

ModelArtifactStore::TrainingRunTransitionStatus
ModelArtifactStore::transitionTrainingRun(
    const TrainingRunIdentity& identity,
    themis::training::JobStatus expected_status,
    themis::training::JobStatus desired_status) {
    if (!validRunIdentity(identity) ||
        jobStatusName(expected_status).empty() ||
        jobStatusName(desired_status).empty()) {
        return TrainingRunTransitionStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return TrainingRunTransitionStatus::StorageError;
    }

    const auto key = trainingRunKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return TrainingRunTransitionStatus::StorageError;
    }

    auto entity_read = transaction->get(key);
    if (!entity_read) {
        transaction->rollback();
        return TrainingRunTransitionStatus::StorageError;
    }
    if (!*entity_read) {
        transaction->rollback();
        return TrainingRunTransitionStatus::NotFound;
    }

    auto run = decodeTrainingRun(key, std::move(**entity_read), identity);
    if (!run) {
        transaction->rollback();
        return TrainingRunTransitionStatus::Corrupt;
    }
    if (run->status != expected_status) {
        transaction->rollback();
        return TrainingRunTransitionStatus::Conflict;
    }
    if (!permittedRunTransition(run->status, desired_status)) {
        transaction->rollback();
        return TrainingRunTransitionStatus::InvalidTransition;
    }
    if (desired_status == themis::training::JobStatus::Running &&
        run->dataset_revision_verified) {
        const auto snapshot_key = makeTrainingSnapshotKey(identity);
        auto snapshot_bytes =
            transaction->getChecked(snapshot_key, max_payload_bytes_);
        auto snapshot = snapshot_bytes && *snapshot_bytes
            ? decodeTrainingSnapshot(
                  snapshot_key, std::move(**snapshot_bytes), identity,
                  max_payload_bytes_)
            : std::nullopt;
        if (!snapshot ||
            snapshot->rocksdb_sequence != run->dataset_snapshot_sequence ||
            snapshot->record_count != run->dataset_snapshot_record_count ||
            snapshot->encoded_bytes != run->dataset_snapshot_encoded_bytes ||
            snapshot->sha256 != run->dataset_snapshot_sha256) {
            transaction->rollback();
            return TrainingRunTransitionStatus::Corrupt;
        }
    }
    if (run->updated_at_unix_ms == std::numeric_limits<int64_t>::max()) {
        transaction->rollback();
        return TrainingRunTransitionStatus::StorageError;
    }

    run->status = desired_status;
    run->updated_at_unix_ms = std::max(
        currentUnixMillis(), run->updated_at_unix_ms + 1);
    const auto entity_bytes = encodeTrainingRun(key, *run);
    if (!transaction->put(key, entity_bytes) || !transaction->commit()) {
        transaction->rollback();
        return TrainingRunTransitionStatus::StorageError;
    }
    return TrainingRunTransitionStatus::Updated;
}

ModelArtifactStore::TrainingRunFinalizeStatus
ModelArtifactStore::completeTrainingRun(
    const TrainingRunIdentity& identity,
    const ModelArtifactIdentity& output_identity,
    std::string_view serialized_model) {
    if (!validRunIdentity(identity) || !validIdentity(output_identity) ||
        output_identity.tenant_id != identity.tenant_id ||
        serialized_model.empty() || serialized_model.size() > max_payload_bytes_) {
        return TrainingRunFinalizeStatus::InvalidInput;
    }
    if (validateArtifactPayload(
            output_identity.artifact_kind, serialized_model) !=
        PayloadValidation::Valid) {
        return TrainingRunFinalizeStatus::ArtifactIncompatible;
    }
    if (!storage_ || !storage_->isOpen()) {
        return TrainingRunFinalizeStatus::StorageError;
    }

    const auto run_key = trainingRunKey(identity);
    const auto artifact_key = artifactKey(output_identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(run_key) ||
        !transaction->getForUpdate(artifact_key)) {
        if (transaction) {
            transaction->rollback();
        }
        return TrainingRunFinalizeStatus::StorageError;
    }
    auto run_bytes = transaction->getChecked(run_key, max_payload_bytes_);
    if (!run_bytes) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    if (!*run_bytes) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::NotFound;
    }
    auto run = decodeTrainingRun(run_key, std::move(**run_bytes), identity);
    if (!run) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::Corrupt;
    }
    if (run->status != themis::training::JobStatus::Running &&
        run->status != themis::training::JobStatus::Completed) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::InvalidTransition;
    }
    if (run->status == themis::training::JobStatus::Completed &&
        (!run->output_artifact ||
         run->output_artifact->tenant_id != output_identity.tenant_id ||
         run->output_artifact->artifact_kind != output_identity.artifact_kind ||
         run->output_artifact->model_id != output_identity.model_id ||
         run->output_artifact->version != output_identity.version)) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::Conflict;
    }

    const auto digest = sha256Hex(serialized_model);
    if (run->status == themis::training::JobStatus::Completed &&
        run->output_artifact_sha256 != digest) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::Conflict;
    }

    auto existing_bytes =
        transaction->getChecked(artifact_key, max_payload_bytes_);
    if (!existing_bytes) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    bool artifact_unchanged = false;
    if (*existing_bytes) {
        auto existing = decodeArtifact(
            artifact_key, std::move(**existing_bytes), output_identity, true);
        if (!existing || !existing->payload ||
            existing->metadata.state != ArtifactState::Active) {
            transaction->rollback();
            return TrainingRunFinalizeStatus::Conflict;
        }
        artifact_unchanged =
            existing->metadata.sha256 == digest &&
            byteView(*existing->payload) == serialized_model;
        if (!artifact_unchanged) {
            transaction->rollback();
            return TrainingRunFinalizeStatus::Conflict;
        }
    }

    if (run->status == themis::training::JobStatus::Completed) {
        if (!artifact_unchanged) {
            transaction->rollback();
            return TrainingRunFinalizeStatus::Corrupt;
        }
        transaction->rollback();
        return TrainingRunFinalizeStatus::Updated;
    }

    const Metadata metadata{
        static_cast<uint64_t>(serialized_model.size()), digest,
        ArtifactState::Active, std::nullopt};
    if (!transaction->put(
            artifact_key,
            encodeArtifact(
                artifact_key, output_identity, metadata, serialized_model))) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    if (run->updated_at_unix_ms ==
        std::numeric_limits<int64_t>::max()) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    run->status = themis::training::JobStatus::Completed;
    run->updated_at_unix_ms = std::max(
        currentUnixMillis(), run->updated_at_unix_ms + 1);
    run->output_artifact = output_identity;
    run->output_artifact_sha256 = digest;
    run->execution_error.clear();
    if (!transaction->put(run_key, encodeTrainingRun(run_key, *run)) ||
        !transaction->commit()) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    return TrainingRunFinalizeStatus::Updated;
}

ModelArtifactStore::TrainingRunFinalizeStatus
ModelArtifactStore::failTrainingRun(
    const TrainingRunIdentity& identity,
    std::string_view error) {
    if (!validRunIdentity(identity) || error.empty() || error.size() > 4096) {
        return TrainingRunFinalizeStatus::InvalidInput;
    }
    if (!storage_ || !storage_->isOpen()) {
        return TrainingRunFinalizeStatus::StorageError;
    }
    const auto key = trainingRunKey(identity);
    auto transaction = storage_->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return TrainingRunFinalizeStatus::StorageError;
    }
    auto bytes = transaction->getChecked(key, max_payload_bytes_);
    if (!bytes) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    if (!*bytes) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::NotFound;
    }
    auto run = decodeTrainingRun(key, std::move(**bytes), identity);
    if (!run) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::Corrupt;
    }
    if (run->status == themis::training::JobStatus::Failed &&
        run->execution_error == error) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::Updated;
    }
    if (run->status != themis::training::JobStatus::Running ||
        run->updated_at_unix_ms == std::numeric_limits<int64_t>::max()) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::InvalidTransition;
    }
    run->status = themis::training::JobStatus::Failed;
    run->updated_at_unix_ms = std::max(
        currentUnixMillis(), run->updated_at_unix_ms + 1);
    run->execution_error = std::string(error);
    if (!transaction->put(key, encodeTrainingRun(key, *run)) ||
        !transaction->commit()) {
        transaction->rollback();
        return TrainingRunFinalizeStatus::StorageError;
    }
    return TrainingRunFinalizeStatus::Updated;
}

} // namespace themisdb::analytics
