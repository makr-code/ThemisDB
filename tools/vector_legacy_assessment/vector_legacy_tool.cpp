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
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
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
constexpr std::string_view kMappingFormat = "themis.vector.legacy-migration-mapping.v1";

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
        if (EVP_DigestFinal_ex(context_.get(), digest.data(), &size) != 1) {
            throw std::runtime_error("SHA-256 finalization failed");
        }
        std::ostringstream result;
        result << std::hex << std::setfill('0');
        for (unsigned int i = 0; i < size; ++i) {
            result << std::setw(2) << static_cast<unsigned int>(digest[i]);
        }
        return result.str();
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
    for (int i = 7; i >= 0; --i) {
        encoded[static_cast<std::size_t>(i)] = static_cast<char>(size & 0xff);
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

std::vector<unsigned char> hexDecode(std::string_view value) {
    if (value.size() % 2 != 0) {
        throw std::runtime_error("mapping key_sha256 must be hexadecimal");
    }
    const auto nibble = [](unsigned char byte) -> int {
        if (byte >= '0' && byte <= '9') return byte - '0';
        if (byte >= 'a' && byte <= 'f') return byte - 'a' + 10;
        if (byte >= 'A' && byte <= 'F') return byte - 'A' + 10;
        return -1;
    };
    std::vector<unsigned char> decoded;
    decoded.reserve(value.size() / 2);
    for (size_t i = 0; i < value.size(); i += 2) {
        const int high = nibble(static_cast<unsigned char>(value[i]));
        const int low = nibble(static_cast<unsigned char>(value[i + 1]));
        if (high < 0 || low < 0) {
            throw std::runtime_error("mapping key_sha256 must be hexadecimal");
        }
        decoded.push_back(static_cast<unsigned char>((high << 4) | low));
    }
    return decoded;
}

void appendLength(std::string& output, std::string_view value) {
    const auto size = static_cast<std::uint32_t>(value.size());
    output.push_back(static_cast<char>((size >> 24) & 0xff));
    output.push_back(static_cast<char>((size >> 16) & 0xff));
    output.push_back(static_cast<char>((size >> 8) & 0xff));
    output.push_back(static_cast<char>(size & 0xff));
    output.append(value.data(), value.size());
}

std::string makeScopedPrefix(std::string_view tenant,
                             std::string_view collection,
                             std::string_view logical_index) {
    std::string prefix("v2:vec:", 7);
    appendLength(prefix, tenant);
    appendLength(prefix, collection);
    appendLength(prefix, logical_index);
    return prefix;
}

std::string makeScopedKey(std::string_view tenant,
                          std::string_view collection,
                          std::string_view logical_index,
                          std::string_view logical_pk) {
    auto key = makeScopedPrefix(tenant, collection, logical_index);
    appendLength(key, logical_pk);
    return key;
}

std::string makeScopedManifestKey(std::string_view tenant,
                                  std::string_view collection,
                                  std::string_view logical_index) {
    std::string key("v2:vec-meta:", 12);
    appendLength(key, tenant);
    appendLength(key, collection);
    appendLength(key, logical_index);
    return key;
}

bool startsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

std::filesystem::path canonicalExistingPath(const std::filesystem::path& path) {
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
    const auto sameComponent = [](const std::filesystem::path& left,
                                  const std::filesystem::path& right) {
#ifdef _WIN32
        const auto& lhs = left.native();
        const auto& rhs = right.native();
        return CompareStringOrdinal(lhs.c_str(), static_cast<int>(lhs.size()),
                                    rhs.c_str(), static_cast<int>(rhs.size()), TRUE) ==
               CSTR_EQUAL;
#else
        return left == right;
#endif
    };
    auto parent_part = parent.begin();
    auto child_part = child.begin();
    for (; parent_part != parent.end(); ++parent_part, ++child_part) {
        if (child_part == child.end() || !sameComponent(*parent_part, *child_part)) {
            return false;
        }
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
        status = themis::storage::detail::openForReadOnlyWithColumnFamiliesCompat(
            options, path.string(), descriptors, &handles, &raw_db);
        std::unique_ptr<rocksdb::DB> db(raw_db);
        if (!status.ok() || !db) {
            if (db) {
                for (auto* handle : handles) {
                    if (handle) {
                        db->DestroyColumnFamilyHandle(handle);
                    }
                }
            }
            throw std::runtime_error("cannot open source with RocksDB read-only API: " +
                                     status.ToString());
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
        auto iterator = std::unique_ptr<rocksdb::Iterator>(
            db_->NewIterator(options, default_cf_));
        if (!iterator) {
            throw std::runtime_error("cannot create source snapshot iterator");
        }
        return iterator;
    }

private:
    void destroyHandles() noexcept {
        if (!db_) {
            return;
        }
        for (auto* handle : handles_) {
            if (handle) {
                db_->DestroyColumnFamilyHandle(handle);
            }
        }
        handles_.clear();
    }

    std::unique_ptr<rocksdb::DB> db_;
    std::vector<rocksdb::ColumnFamilyHandle*> handles_;
    rocksdb::ColumnFamilyHandle* default_cf_ = nullptr;
    const rocksdb::Snapshot* snapshot_ = nullptr;
};

struct Scan final {
    std::string canonical_path;
    std::uint64_t sequence = 0;
    std::uint64_t total_records = 0;
    std::uint64_t vector_records = 0;
    std::uint64_t valid_owner_claims = 0;
    std::uint64_t missing_owner_claims = 0;
    std::uint64_t invalid_owner_claims = 0;
    std::uint64_t malformed_entities = 0;
    std::string content_digest;
    std::string snapshot_id;
    json records = json::array();
};

std::string ownerClassification(std::string_view key,
                               std::string_view value,
                               std::string& owner_digest) {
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
        const auto encoded_owner = entity.getFieldAsString("vector_ownership");
        if (!encoded_owner) {
            return "owner_missing";
        }
        owner_digest = hash(*encoded_owner);
        const auto decoded =
            themis::index::detail::decodeVectorOwnership(*encoded_owner);
        return decoded ? "valid_tvown_v1_unverified" : "owner_malformed_or_unsupported";
    } catch (const std::runtime_error&) {
        return "entity_malformed";
    }
}

Scan scanDatabase(const std::filesystem::path& source_path) {
    const auto canonical = canonicalExistingPath(source_path);
    ReadOnlySource source(canonical);
    auto iterator = source.newIterator();

    Sha256 content;
    content.update("themis.vector.legacy-inventory.scan.v1");
    Scan scan;
    scan.canonical_path = canonical.string();
    scan.sequence = source.sequenceNumber();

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
            std::string owner_digest;
            const auto classification = ownerClassification(key, value, owner_digest);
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
            if (!owner_digest.empty()) {
                record["owner_metadata_sha256"] = owner_digest;
            }
            scan.records.push_back(std::move(record));
        }
        iterator->Next();
    }
    const auto iterator_status = iterator->status();
    if (!iterator_status.ok()) {
        throw std::runtime_error("source snapshot scan incomplete: " +
                                 iterator_status.ToString());
    }

    scan.content_digest = content.finish();
    Sha256 identity;
    identity.update("themis.vector.legacy-inventory.snapshot.v1");
    appendLength(identity, scan.canonical_path.size());
    identity.update(scan.canonical_path);
    appendLength(identity, scan.sequence);
    identity.update(scan.content_digest);
    scan.snapshot_id = identity.finish();
    return scan;
}

json inventory(const Scan& scan) {
    return {
        {"format", kInventoryFormat},
        {"mode", "read_only_assessment"},
        {"source", {
            {"snapshot_sequence", scan.sequence},
            {"snapshot_id", scan.snapshot_id},
            {"total_records", scan.total_records},
            {"scan_sha256", scan.content_digest}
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
            "all vector records remain unresolved; metadata is not proof of authorized ownership",
            "keys are identified only by the exact legacy vec: prefix and are not parsed for scope",
            "the scan covers the default column family, not other column families",
            "overwritten historical values cannot be reconstructed from a present-day snapshot",
            "the tool does not fence live writers; use a closed database or isolated checkpoint",
            "no records are repaired, migrated, or written to the source database"
        })}
    };
}

} // namespace

nlohmann::json assess(const std::filesystem::path& source_database) {
    return inventory(scanDatabase(source_database));
}

void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file) {
    const auto source = canonicalExistingPath(source_database);
    const auto report = normalizedOutputPath(report_file);
    requireSeparateReport(source, report);
    if (std::filesystem::exists(report)) {
        throw std::runtime_error("report already exists; refusing to overwrite it");
    }
    auto temporary = report;
    temporary += ".tmp";
    if (std::filesystem::exists(temporary)) {
        throw std::runtime_error("temporary report already exists");
    }

    const auto output = inventory(scanDatabase(source));
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::out);
        if (!file) {
            throw std::runtime_error("cannot create temporary report: " +
                                     temporary.string());
        }
        file << output.dump(2) << '\n';
        file.flush();
        if (!file) {
            file.close();
            std::error_code cleanup_error;
            std::filesystem::remove(temporary, cleanup_error);
            throw std::runtime_error("failed to write report: " + temporary.string());
        }
        file.close();
        if (!file) {
            std::error_code cleanup_error;
            std::filesystem::remove(temporary, cleanup_error);
            throw std::runtime_error("failed to close report: " + temporary.string());
        }
    }

    std::error_code error;
    std::filesystem::create_hard_link(temporary, report, error);
    if (error) {
        std::error_code cleanup_error;
        std::filesystem::remove(temporary, cleanup_error);
        throw std::runtime_error("cannot publish report without overwriting: " +
                                 error.message());
    }
    std::error_code cleanup_error;
    std::filesystem::remove(temporary, cleanup_error);
}

nlohmann::json validateMapping(
    const std::filesystem::path& inventory_path,
    const std::filesystem::path& mapping_path) {
    if (inventory_path.empty() || mapping_path.empty()) {
        throw std::runtime_error("inventory and mapping paths are required");
    }
    std::ifstream inventory_file(inventory_path, std::ios::binary);
    if (!inventory_file) {
        throw std::runtime_error("cannot open legacy inventory");
    }
    json inventory;
    inventory_file >> inventory;

    std::ifstream mapping_file(mapping_path, std::ios::binary);
    if (!mapping_file) {
        throw std::runtime_error("cannot open legacy mapping");
    }
    json mapping;
    mapping_file >> mapping;

    if (!inventory.is_object() ||
        inventory.value("format", "") != kInventoryFormat ||
        !inventory.contains("source") ||
        !inventory["source"].is_object() ||
        !inventory["source"].contains("snapshot_id") ||
        !inventory.contains("records") ||
        !inventory["records"].is_array()) {
        throw std::runtime_error("legacy inventory format is invalid");
    }
    if (!mapping.is_object() ||
        mapping.value("format", "") != kMappingFormat ||
        mapping.value("source_snapshot_id", "") !=
            inventory["source"]["snapshot_id"].get<std::string>() ||
        !mapping.contains("records") ||
        !mapping["records"].is_array()) {
        throw std::runtime_error("mapping does not match the exact inventory snapshot");
    }

    std::unordered_map<std::string, json> inventory_records;
    for (const auto& record : inventory["records"]) {
        if (!record.is_object() ||
            !record.contains("key_hex") ||
            !record["key_hex"].is_string() ||
            !record.contains("key_sha256") ||
            !record["key_sha256"].is_string() ||
            !record.contains("value_sha256") ||
            !record["value_sha256"].is_string()) {
            throw std::runtime_error("inventory contains a malformed record");
        }
        const auto key = record["key_sha256"].get<std::string>();
        if (inventory_records.contains(key)) {
            throw std::runtime_error("inventory contains duplicate key hashes");
        }
        inventory_records.emplace(key, record);
    }
    if (mapping["records"].size() != inventory_records.size()) {
        throw std::runtime_error("mapping must cover every inventoried vector exactly once");
    }

    json normalized = {
        {"format", kMappingFormat},
        {"source_snapshot_id", inventory["source"]["snapshot_id"]},
        {"records", json::array()}
    };
    std::unordered_map<std::string, bool> mapped;
    for (const auto& record : mapping["records"]) {
        if (!record.is_object() ||
            !record.contains("key_hex") ||
            !record["key_hex"].is_string() ||
            !record.contains("key_sha256") ||
            !record["key_sha256"].is_string() ||
            !record.contains("value_sha256") ||
            !record["value_sha256"].is_string() ||
            !record.contains("tenant_id") ||
            !record["tenant_id"].is_string() ||
            !record.contains("collection") ||
            !record["collection"].is_string() ||
            !record.contains("logical_index_name") ||
            !record["logical_index_name"].is_string() ||
            !record.contains("logical_pk") ||
            !record["logical_pk"].is_string()) {
            throw std::runtime_error("mapping record is malformed");
        }
        const auto key_sha =
            record["key_sha256"].get<std::string>();
        const auto value_sha =
            record["value_sha256"].get<std::string>();
        const auto key_hex =
            record["key_hex"].get<std::string>();
        const auto found = inventory_records.find(key_sha);
        if (found == inventory_records.end() ||
            found->second["value_sha256"].get<std::string>() != value_sha ||
            found->second["key_hex"].get<std::string>() != key_hex ||
            mapped.contains(key_sha)) {
            throw std::runtime_error(
                "mapping record is unknown, stale, conflicting or duplicated");
        }
        const auto tenant =
            record["tenant_id"].get<std::string>();
        const auto collection =
            record["collection"].get<std::string>();
        const auto logical_index =
            record["logical_index_name"].get<std::string>();
        const auto logical_pk =
            record["logical_pk"].get<std::string>();
        const auto validComponent = [](std::string_view value) {
            if (value.empty() || value.size() > 4096) return false;
            for (const unsigned char byte : value) {
                if (byte == 0 || byte < 0x20 || byte == 0x7f) return false;
            }
            return true;
        };
        if (!validComponent(tenant) || !validComponent(collection) ||
            !validComponent(logical_index) || !validComponent(logical_pk) ||
            collection.find(':') != std::string::npos) {
            throw std::runtime_error("mapping authority components are invalid");
        }
        const auto decoded_key = hexDecode(key_hex);
        const std::string_view decoded_key_view(
            reinterpret_cast<const char*>(decoded_key.data()),
            decoded_key.size());
        if (!startsWith(decoded_key_view, kVectorPrefix)) {
            throw std::runtime_error(
                "mapping key is not an exact legacy vector key");
        }
        mapped.emplace(key_sha, true);
        normalized["records"].push_back(record);
    }
    if (mapped.size() != inventory_records.size()) {
        throw std::runtime_error("mapping does not cover every inventoried record");
    }
    return normalized;
}

void stageMapping(const std::filesystem::path& source_database,
                  const std::filesystem::path& inventory_path,
                  const std::filesystem::path& mapping_path,
                  const std::filesystem::path& destination_database) {
    const auto source = canonicalExistingPath(source_database);
    const auto inventory = inventory_path;
    const auto mapping = mapping_path;
    if (destination_database.empty()) {
        throw std::runtime_error("staging destination is empty");
    }
    std::error_code error;
    const auto absolute_destination =
        std::filesystem::absolute(destination_database, error);
    if (error) {
        throw std::runtime_error("cannot make staging destination absolute");
    }
    if (std::filesystem::exists(absolute_destination, error) || error) {
        throw std::runtime_error(
            "staging destination must not exist; refusing overwrite");
    }

    const auto validated = validateMapping(inventory, mapping);
    const auto source_inventory = inventory;
    (void)source_inventory;
    const auto live_inventory = scanDatabase(source);
    if (live_inventory.snapshot_id !=
        validated["source_snapshot_id"].get<std::string>()) {
        throw std::runtime_error(
            "source snapshot changed since the inventory was created");
    }

    std::filesystem::create_directories(
        absolute_destination.parent_path(), error);
    if (error) {
        throw std::runtime_error("cannot create staging destination parent");
    }

    ReadOnlySource read_source(source);
    auto iterator = read_source.newIterator();
    rocksdb::Options db_options;
    db_options.create_if_missing = true;
    db_options.create_missing_column_families = true;
    std::unique_ptr<rocksdb::DB> destination;
    auto status = rocksdb::DB::Open(
        db_options, absolute_destination.string(), &destination);
    if (!status.ok() || !destination) {
        std::error_code cleanup_error;
        std::filesystem::remove_all(absolute_destination, cleanup_error);
        throw std::runtime_error(
            "cannot create staging RocksDB: " + status.ToString());
    }

    rocksdb::WriteBatch batch;
    std::map<std::string, std::vector<uint8_t>> staged_records;
    struct NamespaceBatch {
        std::string tenant;
        std::string collection;
        std::string logical_index;
        std::map<std::string, std::vector<uint8_t>> records;
    };
    std::map<std::string, NamespaceBatch> namespace_batches;
    for (const auto& record : validated["records"]) {
        const auto key_bytes =
            hexDecode(record["key_hex"].get<std::string>());
        const std::string legacy_key(
            reinterpret_cast<const char*>(key_bytes.data()),
            key_bytes.size());
        if (!startsWith(legacy_key, kVectorPrefix)) {
            throw std::runtime_error("mapping record is not a legacy vector key");
        }

        bool found = false;
        std::string legacy_value;
        iterator->Seek(legacy_key);
        if (iterator->Valid() && iterator->key().ToString() == legacy_key) {
            found = true;
            legacy_value = iterator->value().ToString();
        }
        if (!found ||
            hash(legacy_value) != record["value_sha256"].get<std::string>() ||
            hash(legacy_key) != record["key_sha256"].get<std::string>()) {
            throw std::runtime_error(
                "source value/key changed or mapping record is stale");
        }

        const std::string tenant = record["tenant_id"].get<std::string>();
        const std::string collection = record["collection"].get<std::string>();
        const std::string logical_index =
            record["logical_index_name"].get<std::string>();
        const std::string logical_pk =
            record["logical_pk"].get<std::string>();
        const std::string v2_key =
            makeScopedKey(tenant, collection, logical_index, logical_pk);
        std::vector<uint8_t> entity_bytes(
            legacy_value.begin(), legacy_value.end());
        const auto entity =
            themis::BaseEntity::deserialize(logical_pk, entity_bytes);
        const auto existing_vector =
            entity.getFieldAsVector("embedding");
        if (!existing_vector || existing_vector->empty()) {
            throw std::runtime_error(
                "legacy entity has no plaintext embedding field");
        }
        themis::index::detail::VectorOwnership ownership;
        ownership.tenant_id = tenant;
        ownership.collection = collection;
        ownership.logical_pk = logical_pk;
        const auto encoded =
            themis::index::detail::encodeVectorOwnership(ownership);
        if (!encoded) {
            throw std::runtime_error("cannot encode staged vector ownership");
        }
        auto staged_entity = entity;
        staged_entity.setField("vector_ownership", *encoded);
        const auto staged_bytes = staged_entity.serialize();
        batch.Put(v2_key,
                  rocksdb::Slice(
                      reinterpret_cast<const char*>(staged_bytes.data()),
                      staged_bytes.size()));
        staged_records.emplace(v2_key, staged_bytes);
        const auto manifest_key =
            makeScopedManifestKey(tenant, collection, logical_index);
        auto& namespace_batch =
            namespace_batches.try_emplace(
                manifest_key,
                NamespaceBatch{tenant, collection, logical_index, {}})
                .first->second;
        namespace_batch.records.emplace(v2_key, staged_bytes);
    }

    for (const auto& [manifest_key, namespace_batch] : namespace_batches) {
        Sha256 digest;
        digest.update("themis.scoped-vector-staging:v1");
        for (const auto& [key, value] : namespace_batch.records) {
            appendLength(digest, key.size());
            digest.update(key);
            appendLength(digest, value.size());
            digest.update(std::string_view(
                reinterpret_cast<const char*>(value.data()), value.size()));
        }
        const auto content_digest = digest.finish();
        const json manifest = {
            {"format", "themis.scoped-vector-namespace"},
            {"schema_version", 2},
            {"tenant_id", namespace_batch.tenant},
            {"collection", namespace_batch.collection},
            {"logical_index", namespace_batch.logical_index},
            {"dimension", 0},
            {"metric", "UNBOUND"},
            {"entry_count", namespace_batch.records.size()},
            {"content_sha256", content_digest},
            {"generation_contract",
             {
                 {"embedding_model_id", ""},
                 {"embedding_model_hash", ""},
                 {"embedding_dim", 0},
                 {"chunking_profile_id", ""},
                 {"chunking_profile_hash", ""},
                 {"index_schema_version", "2.0"},
                 {"ann_backend", ""},
             }}
        };
        const auto manifest_value = manifest.dump();
        batch.Put(manifest_key,
                  rocksdb::Slice(manifest_value.data(), manifest_value.size()));
        const std::string generation_key = manifest_key + ":generation";
        constexpr std::string_view generation_prefix =
            "themis.scoped-vector-generation:v1:";
        const std::string generation_value =
            std::string(generation_prefix) + "0";
        batch.Put(generation_key, rocksdb::Slice(generation_value));
    }

    const auto commit_status =
        destination->Write(rocksdb::WriteOptions(), &batch);
    if (!commit_status.ok()) {
        destination.reset();
        std::error_code cleanup_error;
        std::filesystem::remove_all(absolute_destination, cleanup_error);
        throw std::runtime_error(
            "cannot publish staged scoped database: " +
            commit_status.ToString());
    }
}

} // namespace themis::vector_migration
