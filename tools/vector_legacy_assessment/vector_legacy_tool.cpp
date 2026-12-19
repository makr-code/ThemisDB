#include "vector_legacy_tool.h"

#include "index/detail/vector_ownership_schema.h"
#include "utils/rocksdb_open_compat.h"
#include "storage/base_entity.h"

#include <openssl/evp.h>
#include <rocksdb/db.h>
#include <rocksdb/write_batch.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <memory>
#include <map>
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "utils/rocksdb_open_compat.h"

#include <openssl/evp.h>
#include <rocksdb/db.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace themis::vector_migration {
namespace {

using json = nlohmann::json;
constexpr std::string_view kVectorPrefix = "vec:";
constexpr std::string_view kInventoryFormat = "themis.vector.legacy-inventory.v1";
constexpr std::string_view kMappingFormat = "themis.vector.legacy-authority-mapping.v1";

class Sha256 {
public:
    Sha256() : context_(EVP_MD_CTX_new(), EVP_MD_CTX_free) {
        if (!context_ || EVP_DigestInit_ex(context_.get(), EVP_sha256(), nullptr) != 1) {
            throw std::runtime_error("SHA-256 initialization failed");
        }
    }

    void update(std::string_view bytes) {
        if (!bytes.empty() &&
            EVP_DigestUpdate(context_.get(), bytes.data(), bytes.size()) != 1) {
            throw std::runtime_error("SHA-256 update failed");
        }
    }

    std::string finish() {
        std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
        unsigned int size = 0;
        if (EVP_DigestFinal_ex(context_.get(), digest.data(), &size) != 1 ||
            size != 32) {
            throw std::runtime_error("SHA-256 finalization failed");
        }
        std::ostringstream output;
        output << std::hex << std::setfill('0');
        for (unsigned int index = 0; index < size; ++index) {
            output << std::setw(2) << static_cast<unsigned int>(digest[index]);
        }
        return output.str();
    }

private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context_;
};

std::string hash(std::string_view bytes) {
    Sha256 digest;
    digest.update(bytes);
    return digest.finish();
}

void appendLength(Sha256& digest, std::uint64_t size) {
    std::array<char, 8> encoded{};
    for (int index = 7; index >= 0; --index) {
        encoded[static_cast<std::size_t>(index)] = static_cast<char>(size & 0xff);
        size >>= 8;
    }
    digest.update(std::string_view(encoded.data(), encoded.size()));
}

std::string hexEncode(std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 0x0f]);
    }
    return result;
}

std::string hexDecode(std::string_view value) {
    if (value.size() % 2 != 0) {
        throw std::runtime_error("hexadecimal field has odd length");
    }
    const auto nibble = [](unsigned char byte) {
        if (byte >= '0' && byte <= '9') return static_cast<int>(byte - '0');
        if (byte >= 'a' && byte <= 'f') return static_cast<int>(byte - 'a' + 10);
        if (byte >= 'A' && byte <= 'F') return static_cast<int>(byte - 'A' + 10);
        return -1;
    };
    std::string decoded;
    decoded.reserve(value.size() / 2);
    for (std::size_t index = 0; index < value.size(); index += 2) {
        const int high = nibble(static_cast<unsigned char>(value[index]));
        const int low = nibble(static_cast<unsigned char>(value[index + 1]));
        if (high < 0 || low < 0) {
            throw std::runtime_error("hexadecimal field contains a non-hex character");
        }
        decoded.push_back(static_cast<char>((high << 4) | low));
    }
    return decoded;
}

bool startsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

bool isSha256(std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char byte) {
        return (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f');
    });
}

std::filesystem::path canonicalExistingDirectory(const std::filesystem::path& path) {
    std::error_code error;
    const auto canonical = std::filesystem::canonical(path, error);
    if (error || !std::filesystem::is_directory(canonical, error) || error) {
        throw std::runtime_error("source database is not an accessible directory: " +
                                 path.string());
    }
    return canonical;
}

std::filesystem::path normalizedOutputPath(const std::filesystem::path& path) {
    if (path.empty()) {
        throw std::runtime_error("report path is empty");
    }
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) {
        throw std::runtime_error("cannot make report path absolute: " + error.message());
    }
    const auto parent = std::filesystem::weakly_canonical(absolute.parent_path(), error);
    if (error || !std::filesystem::is_directory(parent, error) || error) {
        throw std::runtime_error("report parent is not an accessible directory");
    }
    return (parent / absolute.filename()).lexically_normal();
}

bool isWithin(const std::filesystem::path& parent, const std::filesystem::path& child) {
    auto parent_part = parent.begin();
    auto child_part = child.begin();
    for (; parent_part != parent.end(); ++parent_part, ++child_part) {
        if (child_part == child.end()) {
            return false;
        }
#ifdef _WIN32
        if (CompareStringOrdinal(parent_part->c_str(),
                                 static_cast<int>(parent_part->native().size()),
                                 child_part->c_str(),
                                 static_cast<int>(child_part->native().size()),
                                 TRUE) != CSTR_EQUAL) {
            return false;
        }
#else
        if (*parent_part != *child_part) {
            return false;
        }
#endif
    }
    return true;
}

void requireSeparateReport(const std::filesystem::path& source,
                           const std::filesystem::path& report) {
    if (isWithin(source, report) || isWithin(report, source)) {
        throw std::runtime_error(
            "report must be outside and separate from the source database");
    }
}

class ReadOnlySource {
public:
    explicit ReadOnlySource(const std::filesystem::path& path) {
        rocksdb::DBOptions options;
        std::vector<std::string> names;
        auto status = rocksdb::DB::ListColumnFamilies(options, path.string(), &names);
        if (!status.ok()) {
            throw std::runtime_error("cannot list source column families: " +
                                     status.ToString());
        }
        const auto default_cf = std::find(names.begin(), names.end(), "default");
        if (default_cf == names.end()) {
            throw std::runtime_error("source database has no default column family");
        }

        std::vector<rocksdb::ColumnFamilyDescriptor> descriptors;
        descriptors.reserve(names.size());
        for (const auto& name : names) {
            descriptors.emplace_back(name, rocksdb::ColumnFamilyOptions{});
        }

        rocksdb::DB* raw_db = nullptr;
        std::vector<rocksdb::ColumnFamilyHandle*> handles;
        status =
            themis::storage::detail::openDbForReadOnlyWithColumnFamiliesCompat(
                options, path.string(), descriptors, &handles, &raw_db);
        std::unique_ptr<rocksdb::DB> db(raw_db);
        if (!status.ok() || !db) {
            if (db) {
                for (auto* handle : handles) {
                    if (handle) {
                        (void)db->DestroyColumnFamilyHandle(handle);
                    }
                }
            }
            throw std::runtime_error(
                "cannot open source with RocksDB read-only API: " + status.ToString());
        }
        db_ = std::move(db);
        handles_ = std::move(handles);
        default_cf_ = handles_[static_cast<std::size_t>(default_cf - names.begin())];
        snapshot_ = db_->GetSnapshot();
        if (!snapshot_) {
            destroyHandles();
            db_.reset();
            throw std::runtime_error("cannot capture source snapshot");
        }
    }

    ReadOnlySource(const ReadOnlySource&) = delete;
    ReadOnlySource& operator=(const ReadOnlySource&) = delete;

    ~ReadOnlySource() {
        if (db_ && snapshot_) {
            db_->ReleaseSnapshot(snapshot_);
        }
        destroyHandles();
    }

    [[nodiscard]] std::uint64_t sequenceNumber() const {
        return snapshot_->GetSequenceNumber();
    }

    [[nodiscard]] std::unique_ptr<rocksdb::Iterator> newIterator() const {
        rocksdb::ReadOptions options;
        options.snapshot = snapshot_;
        std::unique_ptr<rocksdb::Iterator> iterator(
            db_->NewIterator(options, default_cf_));
        if (!iterator) {
            throw std::runtime_error("cannot create source snapshot iterator");
        }
        return iterator;
    }

    [[nodiscard]] std::optional<std::string> get(std::string_view key) const {
        rocksdb::ReadOptions options;
        options.snapshot = snapshot_;
        std::string value;
        const auto status = db_->Get(options, default_cf_, rocksdb::Slice(
            key.data(), key.size()), &value);
        if (status.IsNotFound()) {
            return std::nullopt;
        }
        if (!status.ok()) {
            throw std::runtime_error("cannot read source snapshot value: " +
                                     status.ToString());
        }
        return value;
    }

private:
    void destroyHandles() noexcept {
        if (!db_) {
            return;
        }
        for (auto* handle : handles_) {
            if (handle) {
                (void)db_->DestroyColumnFamilyHandle(handle);
            }
        }
        handles_.clear();
    }

    std::unique_ptr<rocksdb::DB> db_;
    std::vector<rocksdb::ColumnFamilyHandle*> handles_;
    rocksdb::ColumnFamilyHandle* default_cf_ = nullptr;
    const rocksdb::Snapshot* snapshot_ = nullptr;
};

struct Scan {
    std::uint64_t sequence = 0;
    std::uint64_t total_records = 0;
    std::uint64_t vector_records = 0;
    std::uint64_t valid_owner_claims = 0;
    std::uint64_t missing_owner_claims = 0;
    std::uint64_t invalid_owner_claims = 0;
    std::uint64_t malformed_entities = 0;
    std::string content_sha256;
    std::string snapshot_id;
    json records = json::array();
};

std::string classifyOwner(std::string_view key, std::string_view value,
                          std::string& owner_hash) {
    themis::BaseEntity::Blob blob;
    blob.reserve(value.size());
    for (const unsigned char byte : value) {
        blob.push_back(byte);
    }
    try {
        const auto entity = themis::BaseEntity::deserialize(key, blob);
        if (!entity.isParseSuccessful()) {
            return "entity_malformed";
        }
        const auto owner = entity.getFieldAsString("vector_ownership");
        if (!owner) {
            return "owner_missing";
        }
        owner_hash = hash(*owner);
        return themis::index::detail::decodeVectorOwnership(*owner)
            ? "valid_tvown_v1_unverified"
            : "owner_malformed_or_unsupported";
    } catch (const std::exception&) {
        return "entity_malformed";
    }
}

Scan scanDatabase(const std::filesystem::path& source_path) {
    const auto canonical = canonicalExistingDirectory(source_path);
    ReadOnlySource source(canonical);
    auto iterator = source.newIterator();

    Scan scan;
    scan.sequence = source.sequenceNumber();
    Sha256 content;
    content.update("themis.vector.legacy-inventory.scan.v1");
    iterator->SeekToFirst();
    while (iterator->Valid()) {
        const auto key = iterator->key().ToString();
        const auto value = iterator->value().ToString();
        appendLength(content, key.size());
        content.update(key);
        appendLength(content, value.size());
        content.update(value);
        ++scan.total_records;

        if (startsWith(key, kVectorPrefix)) {
            ++scan.vector_records;
            std::string owner_hash;
            const auto classification = classifyOwner(key, value, owner_hash);
            if (classification == "valid_tvown_v1_unverified") {
                ++scan.valid_owner_claims;
            } else if (classification == "owner_missing") {
                ++scan.missing_owner_claims;
            } else if (classification == "owner_malformed_or_unsupported") {
                ++scan.invalid_owner_claims;
            } else {
                ++scan.malformed_entities;
            }

            json record = {
                {"key_hex", hexEncode(key)},
                {"key_sha256", hash(key)},
                {"value_sha256", hash(value)},
                {"value_size", value.size()},
                {"classification", classification},
                {"status", "unresolved"}
            };
            if (!owner_hash.empty()) {
                record["owner_metadata_sha256"] = owner_hash;
            }
            scan.records.push_back(std::move(record));
        }
        iterator->Next();
    }
    if (!iterator->status().ok()) {
        throw std::runtime_error("source snapshot scan incomplete: " +
                                 iterator->status().ToString());
    }

    scan.content_sha256 = content.finish();
    Sha256 identity;
    identity.update("themis.vector.legacy-inventory.snapshot.v1");
    appendLength(identity, canonical.string().size());
    identity.update(canonical.string());
    appendLength(identity, scan.sequence);
    identity.update(scan.content_sha256);
    scan.snapshot_id = identity.finish();
    return scan;
}

json makeInventory(const Scan& scan) {
    return {
        {"format", kInventoryFormat},
        {"mode", "read_only_assessment"},
        {"source", {
            {"snapshot_sequence", scan.sequence},
            {"snapshot_id", scan.snapshot_id},
            {"total_records", scan.total_records},
            {"scan_sha256", scan.content_sha256}
        }},
        {"vector_record_count", scan.vector_records},
        {"owner_claim_counts", {
            {"valid_tvown_v1_unverified", scan.valid_owner_claims},
            {"missing", scan.missing_owner_claims},
            {"malformed_or_unsupported", scan.invalid_owner_claims},
            {"entity_malformed", scan.malformed_entities}
        }},
        {"records", scan.records},
        {"limitations", json::array({
            "report key identifiers may be sensitive and must be protected",
            "all vector records remain unresolved; ownership metadata is not authority",
            "keys are selected only by the exact legacy vec: prefix and are not parsed for scope",
            "only the default column family is inventoried",
            "the read-only snapshot does not fence live writers; use a closed database or isolated checkpoint",
            "no authoritative ownership, migration, recovery, cutover, rollback, or gRPC readiness is established",
            "no vector payloads are included"
        })}
    };
}

json readJsonFile(const std::filesystem::path& path, std::string_view label) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open " + std::string(label) + ": " +
                                 path.string());
    }
    try {
        json value;
        file >> value;
        return value;
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error("cannot parse " + std::string(label) + ": " +
                                 error.what());
    }
}

void writeTemporaryFileExclusive(const std::filesystem::path& path,
                                 const std::string& bytes) {
#ifdef _WIN32
    std::FILE* raw_file = nullptr;
    const bool opened = _wfopen_s(&raw_file, path.c_str(), L"wbx") == 0;
#else
    std::FILE* raw_file = std::fopen(path.c_str(), "wbx");
    const bool opened = raw_file != nullptr;
#endif
    if (!opened || !raw_file) {
        throw std::runtime_error("cannot create exclusive temporary report: " +
                                 path.string());
    }
    const bool wrote = std::fwrite(bytes.data(), 1, bytes.size(), raw_file) ==
                       bytes.size();
    const bool flushed = wrote && std::fflush(raw_file) == 0;
    const bool closed = std::fclose(raw_file) == 0;
    if (!wrote || !flushed || !closed) {
        std::error_code cleanup;
        std::filesystem::remove(path, cleanup);
        throw std::runtime_error("failed to write temporary report: " + path.string());
    }
}

bool validAuthorityComponent(std::string_view value) {
    if (value.empty() || value.size() > 4096) {
        return false;
    }
    for (const unsigned char byte : value) {
        if (byte == 0 || byte < 0x20 || byte == 0x7f) {
            return false;
        }
    }
    return true;
}

std::string authorityTarget(const json& record) {
    Sha256 digest;
    for (const char* field : {
             "tenant_id", "collection", "logical_index_name", "logical_pk"}) {
        const auto value = record[field].get<std::string>();
        appendLength(digest, value.size());
        digest.update(value);
    }
    return digest.finish();
}

std::string namespaceId(const json& value) {
    std::string encoded;
    for (const char* field : {
             "tenant_id", "collection", "logical_index_name"}) {
        const auto component = value.at(field).get<std::string>();
        encoded += std::to_string(component.size());
        encoded.push_back(':');
        encoded += component;
        encoded.push_back(';');
    }
    return encoded;
}

std::string buildAnnBackend() {
#ifdef THEMIS_HNSW_ENABLED
    return "hnsw";
#else
    return "brute-force";
#endif
}

themis::VectorIndexManager::Metric parseMetric(const std::string& value) {
    if (value == "COSINE") return themis::VectorIndexManager::Metric::COSINE;
    if (value == "L2") return themis::VectorIndexManager::Metric::L2;
    if (value == "DOT") return themis::VectorIndexManager::Metric::DOT;
    throw std::runtime_error("plan metric must be COSINE, L2, or DOT");
}

struct StageNamespace {
    std::string tenant_id;
    std::string collection;
    std::string logical_index_name;
    std::uint32_t dimension = 0;
    std::string metric_name;
    themis::VectorIndexManager::Metric metric =
        themis::VectorIndexManager::Metric::COSINE;
    std::string vector_field;
    themis::VectorGenerationContract contract;
    std::vector<std::size_t> mapping_indexes;
};

void requirePlanComponent(const json& object, const char* field) {
    if (!object.contains(field) || !object[field].is_string() ||
        !validAuthorityComponent(object[field].get<std::string>())) {
        throw std::runtime_error("stage plan namespace has invalid " +
                                 std::string(field));
    }
}

std::vector<StageNamespace> validatePlan(const json& plan,
                                         const json& mapping) {
    if (!plan.is_object() ||
        plan.value("format", "") != "themis.vector.legacy-stage-plan.v1" ||
        !plan.contains("namespaces") || !plan["namespaces"].is_array() ||
        plan["namespaces"].empty()) {
        throw std::runtime_error("stage plan format is invalid or has no namespaces");
    }

    std::vector<StageNamespace> result;
    std::unordered_map<std::string, std::size_t> by_namespace;
    for (const auto& entry : plan["namespaces"]) {
        if (!entry.is_object()) {
            throw std::runtime_error("stage plan namespace is malformed");
        }
        for (const char* field :
             {"tenant_id", "collection", "logical_index_name", "vector_field"}) {
            requirePlanComponent(entry, field);
        }
        if (!entry.contains("dimension") ||
            !entry["dimension"].is_number_unsigned() ||
            entry["dimension"].get<std::uint64_t>() == 0 ||
            entry["dimension"].get<std::uint64_t>() >
                static_cast<std::uint64_t>(std::numeric_limits<int>::max()) ||
            !entry.contains("metric") || !entry["metric"].is_string() ||
            !entry.contains("generation_contract") ||
            !entry["generation_contract"].is_object()) {
            throw std::runtime_error("stage plan namespace is incomplete");
        }

        StageNamespace value;
        value.tenant_id = entry["tenant_id"].get<std::string>();
        value.collection = entry["collection"].get<std::string>();
        value.logical_index_name = entry["logical_index_name"].get<std::string>();
        value.dimension = entry["dimension"].get<std::uint32_t>();
        value.metric_name = entry["metric"].get<std::string>();
        value.metric = parseMetric(value.metric_name);
        value.vector_field = entry["vector_field"].get<std::string>();
        if (value.vector_field != "embedding") {
            throw std::runtime_error(
                "stage plan vector_field is unsupported; schema-v2 staging requires embedding");
        }

        const auto& contract = entry["generation_contract"];
        const auto require_contract_string = [&contract](const char* field) {
            if (!contract.contains(field) || !contract[field].is_string() ||
                contract[field].get<std::string>().empty()) {
                throw std::runtime_error(
                    "stage plan generation contract has invalid " +
                    std::string(field));
            }
            return contract[field].get<std::string>();
        };
        value.contract.embedding_model_id =
            require_contract_string("embedding_model_id");
        value.contract.embedding_model_hash =
            require_contract_string("embedding_model_hash");
        value.contract.chunking_profile_id =
            require_contract_string("chunking_profile_id");
        value.contract.chunking_profile_hash =
            require_contract_string("chunking_profile_hash");
        value.contract.index_schema_version =
            require_contract_string("index_schema_version");
        value.contract.ann_backend = require_contract_string("ann_backend");
        if (!contract.contains("embedding_dim") ||
            !contract["embedding_dim"].is_number_unsigned()) {
            throw std::runtime_error(
                "stage plan generation contract has invalid embedding_dim");
        }
        value.contract.embedding_dim =
            contract["embedding_dim"].get<std::uint32_t>();
        if (!value.contract.isBound() ||
            value.contract.embedding_dim != value.dimension ||
            value.contract.index_schema_version != "2.0" ||
            value.contract.ann_backend != buildAnnBackend()) {
            throw std::runtime_error(
                "stage plan generation contract does not match schema v2 or this build");
        }

        if (!by_namespace.emplace(namespaceId(entry), result.size()).second) {
            throw std::runtime_error("stage plan contains a duplicate namespace");
        }
        result.push_back(std::move(value));
    }

    for (std::size_t index = 0; index < mapping["records"].size(); ++index) {
        const auto& record = mapping["records"][index];
        const auto found = by_namespace.find(namespaceId(record));
        if (found == by_namespace.end()) {
            throw std::runtime_error(
                "mapping record does not resolve to exactly one plan namespace");
        }
        result[found->second].mapping_indexes.push_back(index);
    }
    for (const auto& stage_namespace : result) {
        if (stage_namespace.mapping_indexes.empty()) {
            throw std::runtime_error("stage plan contains an unused namespace");
        }
    }
    return result;
}

struct StageRecord {
    std::size_t plan_index = 0;
    std::size_t mapping_index = 0;
    themis::BaseEntity entity;
    std::vector<float> vector;
};

void requireSupportedRepresentation(const themis::BaseEntity& entity) {
    for (const char* field : {
             "embedding_encrypted", "embedding_q", "embedding_scale",
             "compression_method", "embedding_csr", "embedding_varint",
             "embedding_dict", "embedding_dict_indices"}) {
        if (entity.hasField(field)) {
            throw std::runtime_error(
                "source record uses an unsupported vector representation: " +
                std::string(field));
        }
    }
}

std::vector<StageRecord> readStageRecords(
    const json& mapping, const std::vector<StageNamespace>& namespaces,
    const ReadOnlySource& source) {
    std::vector<StageRecord> records;
    records.reserve(mapping["records"].size());
    for (std::size_t plan_index = 0; plan_index < namespaces.size(); ++plan_index) {
        const auto& stage_namespace = namespaces[plan_index];
        for (const auto mapping_index : stage_namespace.mapping_indexes) {
            const auto& mapped = mapping["records"][mapping_index];
            const auto key = hexDecode(mapped["key_hex"].get<std::string>());
            const auto value = source.get(key);
            if (!value ||
                hash(*value) != mapped["value_sha256"].get<std::string>()) {
                throw std::runtime_error(
                    "source snapshot value is missing or differs from the validated mapping");
            }
            themis::BaseEntity::Blob bytes(value->begin(), value->end());
            auto entity = themis::BaseEntity::deserialize(key, bytes);
            if (!entity.isParseSuccessful() || entity.getPrimaryKey() != key) {
                // deserialize() does not derive a semantic PK from a legacy key;
                // replace it with the exact authoritative mapped PK below.
                if (!entity.isParseSuccessful()) {
                    throw std::runtime_error("source legacy record is not a BaseEntity");
                }
            }
            requireSupportedRepresentation(entity);
            const auto vector = entity.getFieldAsVector(stage_namespace.vector_field);
            if (!vector || vector->size() != stage_namespace.dimension) {
                throw std::runtime_error(
                    "source vector field is missing or has the wrong dimension");
            }
            for (const float component : *vector) {
                if (!std::isfinite(component)) {
                    throw std::runtime_error("source vector contains a nonfinite value");
                }
            }

            auto fields = entity.getAllFields();
            const auto encoded_owner =
                themis::index::detail::encodeVectorOwnership({
                    themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
                    stage_namespace.tenant_id, stage_namespace.collection,
                    mapped["logical_pk"].get<std::string>()});
            if (!encoded_owner) {
                throw std::runtime_error("cannot encode mapped TVOWN v1 ownership");
            }
            fields["vector_ownership"] = *encoded_owner;
            auto staged = themis::BaseEntity::fromFields(
                mapped["logical_pk"].get<std::string>(), fields);
            records.push_back(
                StageRecord{plan_index, mapping_index, std::move(staged), *vector});
        }
    }
    return records;
}

} // namespace

json assess(const std::filesystem::path& source_database) {
    return makeInventory(scanDatabase(source_database));
}

void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file) {
    const auto source = canonicalExistingDirectory(source_database);
    const auto report = normalizedOutputPath(report_file);
    requireSeparateReport(source, report);
    if (std::filesystem::exists(report)) {
        throw std::runtime_error("report already exists; refusing to overwrite it");
    }

    const auto timestamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    auto temporary = report;
    temporary += ".tmp-" + std::to_string(timestamp);
    if (std::filesystem::exists(temporary)) {
        throw std::runtime_error("temporary report already exists");
    }

    const auto output = makeInventory(scanDatabase(source));
    writeTemporaryFileExclusive(temporary, output.dump(2) + '\n');

    std::error_code error;
    std::filesystem::create_hard_link(temporary, report, error);
    if (error) {
        std::error_code cleanup;
        std::filesystem::remove(temporary, cleanup);
        throw std::runtime_error("cannot publish report without overwriting: " +
                                 error.message());
    }
    std::error_code cleanup;
    std::filesystem::remove(temporary, cleanup);
}

json validateMapping(const std::filesystem::path& inventory_path,
                     const std::filesystem::path& mapping_path) {
    if (inventory_path.empty() || mapping_path.empty()) {
        throw std::runtime_error("inventory and mapping paths are required");
    }
    const auto inventory = readJsonFile(inventory_path, "legacy inventory");
    const auto mapping = readJsonFile(mapping_path, "authority mapping");

    if (!inventory.is_object() ||
        inventory.value("format", "") != kInventoryFormat ||
        !inventory.contains("source") || !inventory["source"].is_object() ||
        !inventory["source"].contains("snapshot_id") ||
        !inventory["source"]["snapshot_id"].is_string() ||
        !isSha256(inventory["source"]["snapshot_id"].get<std::string>()) ||
        !inventory.contains("vector_record_count") ||
        !inventory["vector_record_count"].is_number_unsigned() ||
        !inventory.contains("records") || !inventory["records"].is_array()) {
        throw std::runtime_error("legacy inventory format is invalid");
    }
    if (inventory["records"].size() != inventory["vector_record_count"].get<std::size_t>()) {
        throw std::runtime_error("legacy inventory record count is inconsistent");
    }

    std::unordered_map<std::string, json> inventoried;
    for (const auto& record : inventory["records"]) {
        if (!record.is_object() ||
            !record.contains("key_hex") || !record["key_hex"].is_string() ||
            !record.contains("key_sha256") || !record["key_sha256"].is_string() ||
            !record.contains("value_sha256") || !record["value_sha256"].is_string() ||
            !record.contains("status") ||
            record.value("status", "") != "unresolved") {
            throw std::runtime_error("legacy inventory contains a malformed record");
        }
        const auto key_hex = record["key_hex"].get<std::string>();
        const auto key = hexDecode(key_hex);
        const auto key_sha256 = record["key_sha256"].get<std::string>();
        const auto value_sha256 = record["value_sha256"].get<std::string>();
        if (!startsWith(key, kVectorPrefix) ||
            !isSha256(key_sha256) || hash(key) != key_sha256 ||
            !isSha256(value_sha256) ||
            !inventoried.emplace(key_sha256, record).second) {
            throw std::runtime_error("legacy inventory record identity is invalid or duplicate");
        }
    }

    const auto snapshot_id = inventory["source"]["snapshot_id"].get<std::string>();
    if (!mapping.is_object() ||
        mapping.value("format", "") != kMappingFormat ||
        !mapping.contains("source_snapshot_id") ||
        !mapping["source_snapshot_id"].is_string() ||
        mapping["source_snapshot_id"].get<std::string>() != snapshot_id ||
        !mapping.contains("records") || !mapping["records"].is_array()) {
        throw std::runtime_error("mapping does not match the exact inventory snapshot");
    }
    if (mapping["records"].size() != inventoried.size()) {
        throw std::runtime_error("mapping must cover every inventoried vector exactly once");
    }

    json normalized = {
        {"format", kMappingFormat},
        {"source_snapshot_id", snapshot_id},
        {"records", json::array()}
    };
    std::unordered_set<std::string> mapped_records;
    std::unordered_set<std::string> authority_targets;
    for (const auto& record : mapping["records"]) {
        if (!record.is_object() ||
            !record.contains("key_hex") || !record["key_hex"].is_string() ||
            !record.contains("key_sha256") || !record["key_sha256"].is_string() ||
            !record.contains("value_sha256") || !record["value_sha256"].is_string() ||
            !record.contains("tenant_id") || !record["tenant_id"].is_string() ||
            !record.contains("collection") || !record["collection"].is_string() ||
            !record.contains("logical_index_name") ||
            !record["logical_index_name"].is_string() ||
            !record.contains("logical_pk") || !record["logical_pk"].is_string()) {
            throw std::runtime_error("authority mapping record is malformed");
        }

        const auto key_sha256 = record["key_sha256"].get<std::string>();
        const auto found = inventoried.find(key_sha256);
        if (!isSha256(key_sha256) ||
            !isSha256(record["value_sha256"].get<std::string>()) ||
            found == inventoried.end() ||
            found->second["key_hex"] != record["key_hex"] ||
            found->second["key_sha256"] != record["key_sha256"] ||
            found->second["value_sha256"] != record["value_sha256"] ||
            !mapped_records.insert(key_sha256).second) {
            throw std::runtime_error(
                "mapping record is unknown, stale, conflicting, or duplicated");
        }

        for (const char* field : {
                 "tenant_id", "collection", "logical_index_name", "logical_pk"}) {
            if (!validAuthorityComponent(record[field].get<std::string>())) {
                throw std::runtime_error(
                    "authority mapping contains an invalid component: " +
                    std::string(field));
            }
        }
        if (!authority_targets.insert(authorityTarget(record)).second) {
            throw std::runtime_error("authority mapping contains a duplicate target");
        }
        normalized["records"].push_back(record);
    }
    return normalized;
}

StageResult stage(const StageOptions& options) {
    if (options.source_database.empty() || options.inventory_file.empty() ||
        options.mapping_file.empty() || options.plan_file.empty() ||
        options.destination_database.empty()) {
        throw std::runtime_error(
            "source, inventory, mapping, plan, and destination paths are required");
    }

    // The validated authoritative mapping is the first gate for every stage.
    const auto mapping =
        validateMapping(options.inventory_file, options.mapping_file);
    const auto inventory =
        readJsonFile(options.inventory_file, "legacy inventory");
    const auto plan = readJsonFile(options.plan_file, "stage plan");
    const auto namespaces = validatePlan(plan, mapping);

    const auto source_path =
        canonicalExistingDirectory(options.source_database);
    auto destination =
        normalizedOutputPath(options.destination_database);
    requireSeparateReport(source_path, destination);

    if (makeInventory(scanDatabase(source_path)) != inventory) {
        throw std::runtime_error(
            "source differs from the reviewed inventory; refusing staging");
    }
    if (std::filesystem::exists(destination)) {
        throw std::runtime_error(
            "destination already exists; refusing to overwrite or adopt it");
    }

    const ReadOnlySource source(source_path);
    const auto records = readStageRecords(mapping, namespaces, source);

    std::error_code error;
    if (!std::filesystem::create_directory(destination, error) || error) {
        throw std::runtime_error(
            "cannot exclusively create the new destination database: " +
            error.message());
    }
    bool complete = false;
    try {
        destination = std::filesystem::canonical(destination);
        requireSeparateReport(source_path, destination);

        {
            themis::RocksDBWrapper::Config config;
            config.db_path = destination.string();
            config.create_if_missing = true;
            config.force_sync_on_write = true;
            themis::RocksDBWrapper database(config);
            if (!database.open()) {
                throw std::runtime_error("cannot open new destination database");
            }

            for (std::size_t plan_index = 0;
                 plan_index < namespaces.size(); ++plan_index) {
                const auto& stage_namespace = namespaces[plan_index];
                themis::VectorIndexManager manager(database);
                const auto init = manager.initScoped(
                    {stage_namespace.tenant_id, stage_namespace.collection},
                    stage_namespace.logical_index_name,
                    static_cast<int>(stage_namespace.dimension),
                    stage_namespace.metric, 16, 200, 64, "",
                    stage_namespace.contract);
                if (!init.ok) {
                    throw std::runtime_error(
                        "cannot initialize staged namespace: " + init.message);
                }
                for (const auto& record : records) {
                    if (record.plan_index != plan_index) {
                        continue;
                    }
                    const auto added = manager.addEntity(
                        record.entity, stage_namespace.vector_field);
                    if (!added.ok) {
                        throw std::runtime_error(
                            "cannot stage mapped vector record: " + added.message);
                    }
                }
                const auto shutdown = manager.shutdown();
                if (!shutdown.ok) {
                    throw std::runtime_error(
                        "cannot shut down initial staged manager: " +
                        shutdown.message);
                }
            }
            database.close();
        }

        {
            themis::RocksDBWrapper::Config config;
            config.db_path = destination.string();
            config.create_if_missing = false;
            config.force_sync_on_write = true;
            themis::RocksDBWrapper database(config);
            if (!database.open()) {
                throw std::runtime_error("cannot reopen staged destination");
            }
            for (std::size_t plan_index = 0;
                 plan_index < namespaces.size(); ++plan_index) {
                const auto& stage_namespace = namespaces[plan_index];
                themis::VectorIndexManager manager(database);
                const auto init = manager.initScoped(
                    {stage_namespace.tenant_id, stage_namespace.collection},
                    stage_namespace.logical_index_name,
                    static_cast<int>(stage_namespace.dimension),
                    stage_namespace.metric, 16, 200, 64, "",
                    stage_namespace.contract);
                if (!init.ok) {
                    throw std::runtime_error(
                        "staged namespace failed exact-contract reopen: " +
                        init.message);
                }
                const auto rebuilt = manager.rebuildFromStorage();
                if (!rebuilt.ok) {
                    throw std::runtime_error(
                        "staged namespace rebuild validation failed: " +
                        rebuilt.message);
                }
                if (manager.getVectorCount() !=
                    stage_namespace.mapping_indexes.size()) {
                    throw std::runtime_error(
                        "staged namespace count validation failed");
                }
                for (const auto& record : records) {
                    if (record.plan_index != plan_index) {
                        continue;
                    }
                    const auto [search_status, found] =
                        manager.searchKnn(
                            record.vector,
                            stage_namespace.mapping_indexes.size());
                    const auto record_found = std::any_of(
                        found.begin(), found.end(),
                        [&record](const themis::VectorIndexManager::Result& item) {
                            return item.pk == record.entity.getPrimaryKey();
                        });
                    if (!search_status.ok || !record_found) {
                        throw std::runtime_error(
                            "staged namespace search validation failed: " +
                            search_status.message);
                    }
                }
                const auto shutdown = manager.shutdown();
                if (!shutdown.ok) {
                    throw std::runtime_error(
                        "cannot shut down reopened staged manager: " +
                        shutdown.message);
                }
            }
            database.close();
        }
        complete = true;
    } catch (...) {
        std::exception_ptr failure = std::current_exception();
        std::error_code cleanup_error;
        std::filesystem::remove_all(destination, cleanup_error);
        if (cleanup_error) {
            throw std::runtime_error(
                "staging failed and explicit destination cleanup failed: " +
                cleanup_error.message());
        }
        std::rethrow_exception(failure);
    }

    if (!complete) {
        throw std::runtime_error("staging did not complete");
    }
    StageResult result;
    result.staged_records = records.size();
    result.status = {
        {"format", "themis.vector.legacy-stage-report.v1"},
        {"mode", "staging_only_not_runtime_cutover"},
        {"status", "complete_reopen_validated"},
        {"source_snapshot_id", inventory["source"]["snapshot_id"]},
        {"destination", destination.string()},
        {"namespace_count", namespaces.size()},
        {"record_count", records.size()},
        {"remaining_gates", json::array({
            "source live-writer fencing and source replacement",
            "runtime adoption and reader/writer conversion",
            "dual-read parity, cutover, rollback, and serving readiness"
        })}
    };
    return result;
}

} // namespace themis::vector_migration
