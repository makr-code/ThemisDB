#include "legacy_graph_tool.h"

#include "index/detail/graph_key_codec.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/rocksdb_open_compat.h"

#include <openssl/evp.h>
#include <rocksdb/db.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <memory>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace themis::graph_migration {
namespace {

using json = nlohmann::json;
using themis::index::detail::GraphKeyFamily;
using themis::index::detail::GraphKeyKind;
using themis::index::detail::decodeGraphKey;
using themis::index::detail::graphKey;

constexpr std::string_view kInventoryFormat = "themis.graph.legacy-assessment.v1";
constexpr std::string_view kMappingFormat = "themis.graph.legacy-mapping.v1";
constexpr std::string_view kStageFormat = "themis.graph.staging-progress.v1";
constexpr char kStageManifestKeyBytes[] = "\0themis.graph.staging.manifest.v1";
constexpr std::string_view kStageManifestKey{
    kStageManifestKeyBytes, sizeof(kStageManifestKeyBytes) - 1};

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
    for (unsigned char byte : value) {
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 0x0f]);
    }
    return result;
}

std::string hexDecode(std::string_view value) {
    if (value.size() % 2 != 0) {
        throw std::runtime_error("hex byte string has odd length");
    }
    auto nibble = [](char ch) -> unsigned char {
        if (ch >= '0' && ch <= '9') return static_cast<unsigned char>(ch - '0');
        if (ch >= 'a' && ch <= 'f') return static_cast<unsigned char>(ch - 'a' + 10);
        if (ch >= 'A' && ch <= 'F') return static_cast<unsigned char>(ch - 'A' + 10);
        throw std::runtime_error("hex byte string contains a non-hex digit");
    };
    std::string result;
    result.reserve(value.size() / 2);
    for (std::size_t i = 0; i < value.size(); i += 2) {
        result.push_back(static_cast<char>((nibble(value[i]) << 4) | nibble(value[i + 1])));
    }
    return result;
}

bool startsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

std::optional<std::string> legacyKeyClass(std::string_view key) {
    static constexpr std::array<std::string_view, 8> prefixes{
        "graph:out:", "graph:in:", "node:", "edge:",
        "label:", "type:", "graph:v2:", "graph:"
    };
    for (const auto prefix : prefixes) {
        if (!startsWith(key, prefix)) continue;
        if (key.size() == prefix.size()) {
            return "malformed_known_prefix_without_payload";
        }
        if (prefix == "graph:v2:") {
            return "candidate_v2_ownership_unverified";
        }
        if (prefix == "graph:") {
            return "unrecognized_graph_namespace_unresolved";
        }
        return "ambiguous_legacy_key_ownership";
    }
    return std::nullopt;
}

std::filesystem::path canonicalExistingPath(const std::filesystem::path& path) {
    std::error_code error;
    const auto canonical = std::filesystem::canonical(path, error);
    if (error || !std::filesystem::is_directory(canonical, error) || error) {
        throw std::runtime_error("database path is not an accessible directory: " +
                                 path.string());
    }
    return canonical;
}

std::filesystem::path normalizedOutputPath(const std::filesystem::path& path) {
    if (path.empty()) throw std::runtime_error("output path is empty");
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) throw std::runtime_error("cannot make output path absolute: " + error.message());
    auto parent = std::filesystem::weakly_canonical(absolute.parent_path(), error);
    if (error) throw std::runtime_error("cannot resolve output parent: " + error.message());
    return (parent / absolute.filename()).lexically_normal();
}

bool isWithin(const std::filesystem::path& parent, const std::filesystem::path& child) {
    auto equalComponent = [](const std::filesystem::path& left,
                             const std::filesystem::path& right) {
#ifdef _WIN32
        const auto& lhs = left.native();
        const auto& rhs = right.native();
        return CompareStringOrdinal(lhs.c_str(), static_cast<int>(lhs.size()),
                                    rhs.c_str(), static_cast<int>(rhs.size()), TRUE) == CSTR_EQUAL;
#else
        return left == right;
#endif
    };
    auto parentIt = parent.begin();
    auto childIt = child.begin();
    for (; parentIt != parent.end(); ++parentIt, ++childIt) {
        if (childIt == child.end() || !equalComponent(*parentIt, *childIt)) return false;
    }
    return true;
}

void requireSeparatePath(const std::filesystem::path& source,
                         const std::filesystem::path& output,
                         std::string_view role) {
    if (isWithin(source, output) || isWithin(output, source)) {
        throw std::runtime_error(std::string(role) +
                                 " must be outside and separate from the source database");
    }
}

struct Scan {
    std::string canonical_path;
    std::uint64_t sequence = 0;
    std::uint64_t total_records = 0;
    std::string content_digest;
    std::string snapshot_id;
    json candidates = json::array();
};

class ReadOnlySource {
public:
    explicit ReadOnlySource(const std::filesystem::path& path) {
        rocksdb::DBOptions db_options;
        std::vector<std::string> column_family_names;
        auto status = rocksdb::DB::ListColumnFamilies(
            db_options, path.string(), &column_family_names);
        if (!status.ok()) {
            throw std::runtime_error("cannot list source column families: " +
                                     status.ToString());
        }

        std::vector<rocksdb::ColumnFamilyDescriptor> descriptors;
        descriptors.reserve(column_family_names.size());
        for (const auto& name : column_family_names) {
            descriptors.emplace_back(name, rocksdb::ColumnFamilyOptions{});
        }

        std::vector<rocksdb::ColumnFamilyHandle*> handles;
        rocksdb::DB* db_raw = nullptr;
        status = themis::storage::detail::openDbForReadOnlyWithColumnFamiliesCompat(
            db_options, path.string(), descriptors, &handles, &db_raw);
        std::unique_ptr<rocksdb::DB> db(db_raw);
        if (!status.ok()) {
            throw std::runtime_error("cannot open source with RocksDB read-only API: " +
                                     status.ToString());
        }

        const auto* snapshot = db->GetSnapshot();
        if (!snapshot) {
            for (auto* handle : handles) {
                if (handle) db->DestroyColumnFamilyHandle(handle);
            }
            throw std::runtime_error("cannot capture source snapshot");
        }
        db_ = std::move(db);
        handles_ = std::move(handles);
        snapshot_ = snapshot;
    }

    ReadOnlySource(const ReadOnlySource&) = delete;
    ReadOnlySource& operator=(const ReadOnlySource&) = delete;

    ~ReadOnlySource() {
        if (db_ && snapshot_) db_->ReleaseSnapshot(snapshot_);
        for (auto* handle : handles_) {
            if (handle) db_->DestroyColumnFamilyHandle(handle);
        }
    }

    [[nodiscard]] std::uint64_t sequenceNumber() const {
        return snapshot_->GetSequenceNumber();
    }

    [[nodiscard]] std::unique_ptr<rocksdb::Iterator> newIterator() const {
        rocksdb::ReadOptions options;
        options.snapshot = snapshot_;
        auto iterator = std::unique_ptr<rocksdb::Iterator>(db_->NewIterator(options));
        if (!iterator) throw std::runtime_error("cannot create read-only source iterator");
        return iterator;
    }

    [[nodiscard]] std::optional<std::string> get(std::string_view key) const {
        rocksdb::ReadOptions options;
        options.snapshot = snapshot_;
        std::string value;
        const auto status = db_->Get(
            options, rocksdb::Slice(key.data(), key.size()), &value);
        if (status.IsNotFound()) return std::nullopt;
        if (!status.ok()) {
            throw std::runtime_error("read-only source point read failed: " +
                                     status.ToString());
        }
        return value;
    }

private:
    std::unique_ptr<rocksdb::DB> db_;
    std::vector<rocksdb::ColumnFamilyHandle*> handles_;
    const rocksdb::Snapshot* snapshot_ = nullptr;
};

std::vector<std::uint8_t> asBytes(std::string_view bytes) {
    std::vector<std::uint8_t> result;
    if (!bytes.empty()) {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(bytes.data());
        result.assign(begin, begin + bytes.size());
    }
    return result;
}

std::string asString(const std::vector<std::uint8_t>& bytes) {
    if (bytes.empty()) return {};
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Scan scanDatabase(const std::filesystem::path& sourcePath) {
    const auto canonical = canonicalExistingPath(sourcePath);
    ReadOnlySource source(canonical);
    auto iterator = source.newIterator();

    Sha256 content;
    content.update("themis.graph.legacy-assessment.scan.v1");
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
        if (const auto classification = legacyKeyClass(key)) {
            scan.candidates.push_back({
                {"key_hex", hexEncode(key)},
                {"key_sha256", hash(key)},
                {"value_sha256", hash(value)},
                {"value_size", value.size()},
                {"classification", *classification},
                {"status", "unresolved"},
                {"reasons", json::array({
                    "legacy_key_ownership_is_not_proven_by_delimiter_parsing",
                    "record_value_format_and_graph_relationships_are_not_verified"
                })}
            });
        }
        iterator->Next();
    }
    const auto iteratorStatus = iterator->status();
    if (!iteratorStatus.ok()) {
        throw std::runtime_error("source snapshot scan incomplete: " +
                             iteratorStatus.ToString());
    }

    scan.content_digest = content.finish();
    Sha256 identity;
    identity.update("themis.graph.legacy-assessment.snapshot.v1");
    appendLength(identity, scan.canonical_path.size());
    identity.update(scan.canonical_path);
    appendLength(identity, scan.sequence);
    identity.update(scan.content_digest);
    scan.snapshot_id = identity.finish();
    return scan;
}

json inventoryBody(const Scan& scan) {
    return {
        {"format", kInventoryFormat},
        {"mode", "read_only_assessment"},
        {"source", {
            {"canonical_path", scan.canonical_path},
            {"snapshot_sequence", scan.sequence},
            {"snapshot_id", scan.snapshot_id},
            {"total_records", scan.total_records},
            {"scan_sha256", scan.content_digest}
        }},
        {"graph_candidate_count", scan.candidates.size()},
        {"records", scan.candidates},
        {"limitations", json::array({
            "a snapshot identifies only bytes visible at its captured sequence",
            "overwritten historical values and missing records cannot be reconstructed from this scan",
            "no key ownership is inferred and no record is automatically repaired",
            "relationship completeness and cross-family conflicts cannot be proven from opaque values",
            "the reviewer field is an operator assertion, not a cryptographic signature",
            "this tool does not activate a runtime graph generation"
        })},
        {"remaining_blockers", json::array({
            "authoritative recovery is required for values already overwritten by legacy collisions",
            "graph readers, writers, and deletes have no common cross-process fencing boundary",
            "the candidate v2 codec is not used by runtime graph readers or writers",
            "no validated activation or rollback/serving protocol is included"
        })}
    };
}

std::string digestJson(const json& value, std::string_view digestField) {
    auto body = value;
    body.erase(std::string(digestField));
    return hash(body.dump());
}

json makeInventory(const Scan& scan) {
    auto result = inventoryBody(scan);
    result["inventory_sha256"] = digestJson(result, "inventory_sha256");
    return result;
}

void writeTextFile(const std::filesystem::path& path, std::string_view bytes) {
    const auto output = normalizedOutputPath(path);
    std::error_code error;
    std::filesystem::create_directories(output.parent_path(), error);
    if (error) throw std::runtime_error("cannot create report directory: " + error.message());
    if (std::filesystem::exists(output, error)) {
        if (error) throw std::runtime_error("cannot inspect existing assessment report");
        std::ifstream existing(output, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(existing)),
                                   std::istreambuf_iterator<char>());
        if (existing.bad()) throw std::runtime_error("cannot read existing assessment report");
        if (contents == bytes) return;
        throw std::runtime_error("existing assessment report differs; refusing to replace it");
    }
    if (error) throw std::runtime_error("cannot inspect assessment report path");
    const auto temporary = output.string() + ".tmp";
    if (std::filesystem::exists(temporary, error) || error) {
        throw std::runtime_error("report temporary path already exists or cannot be inspected");
    }
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::out);
        if (!file) throw std::runtime_error("cannot create report temporary file");
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        file.flush();
        if (!file) {
            file.close();
            std::filesystem::remove(temporary, error);
            throw std::runtime_error("cannot write complete assessment report");
        }
    }
    std::filesystem::rename(temporary, output, error);
    if (error) {
        std::filesystem::remove(temporary);
        throw std::runtime_error("cannot publish assessment report: " + error.message());
    }
}

json readJson(const std::filesystem::path& path, std::string_view description) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + std::string(description));
    json value;
    try {
        input >> value;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(description) + " is invalid JSON: " + error.what());
    }
    if (!input.eof() && input.fail()) {
        throw std::runtime_error("failed while reading " + std::string(description));
    }
    return value;
}

json validatedInventory(const json& inventory) {
    if (!inventory.is_object() ||
        inventory.value("format", std::string{}) != std::string(kInventoryFormat) ||
        !inventory.contains("inventory_sha256") ||
        inventory["inventory_sha256"].get<std::string>() !=
            digestJson(inventory, "inventory_sha256") ||
        !inventory.contains("records") || !inventory["records"].is_array() ||
        !inventory.contains("source") || !inventory["source"].is_object()) {
        throw std::runtime_error("inventory format or checksum is invalid");
    }
    return inventory;
}

struct Mapping {
    std::string source_key;
    std::string source_value_hash;
    std::string target_key;
};

GraphKeyFamily parseFamily(const json& value) {
    if (!value.is_string()) throw std::runtime_error("mapping family must be a string");
    if (value == "index") return GraphKeyFamily::index;
    if (value == "property") return GraphKeyFamily::property;
    throw std::runtime_error("mapping family must be index or property");
}

GraphKeyKind parseKind(const json& value) {
    if (!value.is_string()) throw std::runtime_error("mapping kind must be a string");
    const auto name = value.get<std::string>();
    if (name == "node") return GraphKeyKind::node;
    if (name == "edge") return GraphKeyKind::edge;
    if (name == "out") return GraphKeyKind::out;
    if (name == "in") return GraphKeyKind::in;
    if (name == "label") return GraphKeyKind::label;
    if (name == "type") return GraphKeyKind::type;
    throw std::runtime_error("mapping kind is unsupported");
}

std::vector<Mapping> validateMapping(const json& input,
                                     const json& inventory,
                                     const Scan& currentScan) {
    if (!input.is_object() ||
        input.value("format", std::string{}) != std::string(kMappingFormat) ||
        input.value("reviewed", false) != true ||
        input.value("reviewer", std::string{}).empty() ||
        input.value("inventory_sha256", std::string{}) !=
            inventory.at("inventory_sha256").get<std::string>() ||
        input.value("snapshot_id", std::string{}) != currentScan.snapshot_id ||
        !input.contains("records") || !input["records"].is_array() ||
        !input.contains("mapping_sha256") ||
        input["mapping_sha256"].get<std::string>() != digestJson(input, "mapping_sha256")) {
        throw std::runtime_error("mapping is not reviewed or is not bound to this exact inventory/snapshot");
    }

    std::map<std::string, const json*> assessed;
    for (const auto& record : inventory["records"]) {
        if (!record.is_object()) throw std::runtime_error("inventory record is malformed");
        const auto key = hexDecode(record.at("key_hex").get<std::string>());
        if (!assessed.emplace(key, &record).second) {
            throw std::runtime_error("inventory contains duplicate source keys");
        }
    }

    std::vector<Mapping> result;
    std::set<std::string> seenSources;
    std::set<std::string> seenTargets;
    for (const auto& entry : input["records"]) {
        if (!entry.is_object() || !entry.contains("source_key_hex") ||
            !entry.contains("source_value_sha256") || !entry.contains("family") ||
            !entry.contains("kind") || !entry.contains("components_hex") ||
            !entry["components_hex"].is_array()) {
            throw std::runtime_error("mapping record is incomplete");
        }
        Mapping mapping;
        mapping.source_key = hexDecode(entry.at("source_key_hex").get<std::string>());
        mapping.source_value_hash = entry.at("source_value_sha256").get<std::string>();
        const auto source = assessed.find(mapping.source_key);
        if (source == assessed.end() || !seenSources.insert(mapping.source_key).second) {
            throw std::runtime_error("mapping source key is absent from inventory or duplicated");
        }
        if (source->second->at("value_sha256").get<std::string>() != mapping.source_value_hash) {
            throw std::runtime_error("mapping source value hash does not match the reviewed inventory");
        }
        std::vector<std::string> components;
        components.reserve(entry["components_hex"].size());
        for (const auto& component : entry["components_hex"]) {
            if (!component.is_string()) throw std::runtime_error("mapping components must be hex strings");
            components.push_back(hexDecode(component.get<std::string>()));
        }
        std::vector<std::string_view> views;
        views.reserve(components.size());
        for (const auto& component : components) views.emplace_back(component);
        try {
            mapping.target_key = graphKey(parseFamily(entry.at("family")),
                                          parseKind(entry.at("kind")), views);
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string("invalid candidate v2 target key: ") + error.what());
        }
        const auto decoded = decodeGraphKey(mapping.target_key);
        if (!decoded || !seenTargets.insert(mapping.target_key).second) {
            throw std::runtime_error("mapping contains an invalid or duplicate destination key");
        }
        result.push_back(std::move(mapping));
    }

    if (seenSources.size() != assessed.size()) {
        throw std::runtime_error("reviewed mapping must explicitly account for every assessed graph candidate");
    }
    std::sort(result.begin(), result.end(), [](const Mapping& left, const Mapping& right) {
        return left.source_key < right.source_key;
    });
    return result;
}

void checkReadResult(themis::RocksDBWrapper& db, std::string_view key,
                     std::optional<std::vector<std::uint8_t>>& value) {
    auto result = db.getWithStatus(key);
    if (!result) throw std::runtime_error("staging database read failed");
    value = std::move(result).value();
}

std::optional<std::string> snapshotGet(rocksdb::Iterator& iterator,
                                       std::string_view key) {
    iterator.Seek(rocksdb::Slice(key.data(), key.size()));
    if (!iterator.Valid()) {
        const auto status = iterator.status();
        if (!status.ok()) {
            throw std::runtime_error("snapshot point read failed: " +
                                     status.ToString());
        }
        return std::nullopt;
    }
    if (iterator.key().ToStringView() != key) return std::nullopt;
    return iterator.value().ToString();
}

std::optional<std::string> snapshotGet(themis::RocksDBWrapper::SafeIterator& iterator,
                                       std::string_view key) {
    iterator.Seek(std::string(key));
    if (!iterator.Valid()) {
        const auto error = iterator.statusMessage();
        if (!error.empty()) throw std::runtime_error("snapshot point read failed: " + error);
        return std::nullopt;
    }
    if (iterator.key() != key) return std::nullopt;
    return std::string(iterator.value());
}

json readManifest(themis::RocksDBWrapper& db) {
    std::optional<std::vector<std::uint8_t>> bytes;
    checkReadResult(db, kStageManifestKey, bytes);
    if (!bytes) return nullptr;
    try {
        return json::parse(bytes->begin(), bytes->end());
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("staging progress manifest is corrupt: ") + error.what());
    }
}

void writeManifest(themis::RocksDBWrapper& db, const json& manifest) {
    const auto serialized = manifest.dump();
    if (!db.put(kStageManifestKey, serialized)) {
        throw std::runtime_error("cannot persist staging progress manifest");
    }
}

void verifyCompletedPrefix(themis::RocksDBWrapper& staging,
                           const ReadOnlySource& source,
                           const std::vector<Mapping>& mappings,
                           std::size_t completed) {
    auto stagingSnapshotResult = staging.createSnapshot();
    if (!stagingSnapshotResult) throw std::runtime_error("cannot snapshot staged progress");
    auto stagingSnapshot = std::move(stagingSnapshotResult).value();
    auto stagingIteratorResult = staging.newSafeIterator(stagingSnapshot);
    if (!stagingIteratorResult) throw std::runtime_error("cannot create staging resume iterator");
    auto stagingIterator = std::move(stagingIteratorResult).value();
    for (std::size_t i = 0; i < completed; ++i) {
        const auto sourceValue = source.get(mappings[i].source_key);
        if (!sourceValue || hash(*sourceValue) !=
                mappings[i].source_value_hash) {
            throw std::runtime_error("source bytes changed for an already staged mapping");
        }
        const auto destinationValue = snapshotGet(stagingIterator, mappings[i].target_key);
        if (!destinationValue || *destinationValue != *sourceValue) {
            throw std::runtime_error("staging destination differs from the reviewed source bytes");
        }
    }
}

void validateDestination(themis::RocksDBWrapper& staging,
                         const std::vector<Mapping>& mappings,
                         const std::vector<std::vector<std::uint8_t>>& sourceValues) {
    std::set<std::string> expected;
    for (const auto& mapping : mappings) expected.insert(mapping.target_key);
    auto snapshotResult = staging.createSnapshot();
    if (!snapshotResult) throw std::runtime_error("cannot snapshot staging destination for validation");
    auto snapshot = std::move(snapshotResult).value();
    auto iteratorResult = staging.newSafeIterator(snapshot);
    if (!iteratorResult) throw std::runtime_error("cannot scan staging destination for validation");
    auto iterator = std::move(iteratorResult).value();
    std::set<std::string> actual;
    iterator.SeekToFirst();
    while (iterator.Valid()) {
        const std::string key(iterator.key());
        if (key != kStageManifestKey) actual.insert(key);
        iterator.Next();
    }
    const auto error = iterator.statusMessage();
    if (!error.empty()) throw std::runtime_error("staging validation scan incomplete: " + error);
    if (actual != expected) throw std::runtime_error("staging destination contains missing or unexpected records");

    for (std::size_t i = 0; i < mappings.size(); ++i) {
        const auto value = snapshotGet(iterator, mappings[i].target_key);
        if (!value || *value != asString(sourceValues[i]) ||
            hash(*value) != mappings[i].source_value_hash) {
            throw std::runtime_error("staging destination value validation failed");
        }
        if (!decodeGraphKey(mappings[i].target_key)) {
            throw std::runtime_error("staging destination key is not valid candidate v2 encoding");
        }
    }
}

} // namespace

json assess(const std::filesystem::path& source_database) {
    return makeInventory(scanDatabase(source_database));
}

void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file) {
    const auto source = canonicalExistingPath(source_database);
    const auto output = normalizedOutputPath(report_file);
    requireSeparatePath(source, output, "assessment report");
    const auto report = makeInventory(scanDatabase(source));
    writeTextFile(output, report.dump(2) + "\n");
}

StageResult stage(const StageOptions& options) {
    if (options.source_database.empty() || options.inventory_file.empty() ||
        options.mapping_file.empty() || options.staging_database.empty()) {
        throw std::runtime_error("source, inventory, mapping, and staging paths are required");
    }
    const auto sourcePath = canonicalExistingPath(options.source_database);
    auto stagingPath = normalizedOutputPath(options.staging_database);
    requireSeparatePath(sourcePath, stagingPath, "staging database");

    const auto inventory = validatedInventory(readJson(options.inventory_file, "inventory"));
    const auto scan = scanDatabase(sourcePath);
    const auto currentInventory = makeInventory(scan);
    if (currentInventory != inventory) {
        throw std::runtime_error("source snapshot differs from the reviewed inventory; refusing staging");
    }
    const auto mappingInput = readJson(options.mapping_file, "reviewed mapping");
    const auto mappings = validateMapping(mappingInput, inventory, scan);
    const auto mappingDigest = mappingInput.at("mapping_sha256").get<std::string>();

    std::error_code pathError;
    const bool existed = std::filesystem::exists(stagingPath, pathError);
    if (pathError) throw std::runtime_error("cannot inspect staging path: " + pathError.message());
    if (!existed) {
        std::filesystem::create_directories(stagingPath.parent_path(), pathError);
        if (pathError || !std::filesystem::create_directory(stagingPath, pathError) || pathError) {
            throw std::runtime_error("cannot exclusively create staging generation");
        }
    } else if (!std::filesystem::is_directory(stagingPath, pathError) || pathError) {
        throw std::runtime_error("staging path is not a directory");
    }
    stagingPath = std::filesystem::canonical(stagingPath, pathError);
    if (pathError) throw std::runtime_error("cannot resolve staging generation path");
    requireSeparatePath(sourcePath, stagingPath, "staging database");

    themis::RocksDBWrapper::Config stagingConfig;
    stagingConfig.db_path = stagingPath.string();
    stagingConfig.create_if_missing = true;
    stagingConfig.force_sync_on_write = true;
    themis::RocksDBWrapper staging(stagingConfig);
    if (!staging.open()) throw std::runtime_error("cannot open separate staging generation");

    json manifest = readManifest(staging);
    if (manifest.is_null()) {
        auto iteratorResult = staging.newSafeIterator();
        if (!iteratorResult) throw std::runtime_error("cannot inspect uninitialized staging generation");
        auto iterator = std::move(iteratorResult).value();
        iterator.SeekToFirst();
        if (iterator.Valid()) throw std::runtime_error("unmarked staging database is not empty");
        const auto scanError = iterator.statusMessage();
        if (!scanError.empty()) throw std::runtime_error("staging initialization scan failed: " + scanError);
        manifest = {
            {"format", kStageFormat},
            {"mode", "staging_only_not_runtime_cutover"},
            {"phase", "in_progress"},
            {"source_snapshot_id", scan.snapshot_id},
            {"inventory_sha256", inventory["inventory_sha256"]},
            {"mapping_sha256", mappingDigest},
            {"staging_path", stagingPath.string()},
            {"record_count", mappings.size()},
            {"next_record", 0},
            {"remaining_blockers", json::array({
                "source snapshot cannot reveal historical values already overwritten by collisions",
                "runtime graph readers and writers are not fenced or converted to candidate v2",
                "activation and rollback/serving validation remain out of scope"
            })}
        };
        writeManifest(staging, manifest);
    } else if (!manifest.is_object() ||
               manifest.value("format", std::string{}) != std::string(kStageFormat) ||
               manifest.value("mode", "") != "staging_only_not_runtime_cutover" ||
               manifest.value("source_snapshot_id", "") != scan.snapshot_id ||
               manifest.value("inventory_sha256", std::string{}) !=
                   inventory.at("inventory_sha256").get<std::string>() ||
               manifest.value("mapping_sha256", "") != mappingDigest ||
               manifest.value("staging_path", "") != stagingPath.string() ||
               manifest.value("record_count", std::size_t{0}) != mappings.size() ||
               !manifest.contains("next_record")) {
        throw std::runtime_error("existing staging generation belongs to a different source or mapping");
    }

    auto completed = manifest.at("next_record").get<std::size_t>();
    if (completed > mappings.size()) throw std::runtime_error("staging progress is out of range");
    if (manifest.value("phase", "") != "in_progress" &&
        manifest.value("phase", "") != "paused" &&
        manifest.value("phase", "") != "staging_complete_validated") {
        throw std::runtime_error("staging progress phase is invalid");
    }

    std::vector<std::vector<std::uint8_t>> sourceValues;
    sourceValues.reserve(mappings.size());
    ReadOnlySource source(sourcePath);
    if (source.sequenceNumber() != scan.sequence) {
        throw std::runtime_error("source changed after assessment snapshot; refusing staging");
    }
    for (const auto& mapping : mappings) {
        const auto value = source.get(mapping.source_key);
        if (!value || hash(*value) != mapping.source_value_hash) {
            throw std::runtime_error("exact source value no longer matches reviewed mapping");
        }
        sourceValues.push_back(asBytes(*value));
    }

    verifyCompletedPrefix(staging, source, mappings, completed);
    if (manifest.value("phase", "") != "staging_complete_validated") {
        const auto remaining = mappings.size() - completed;
        const auto limit = options.max_records == 0 ? remaining
                                                    : std::min(options.max_records, remaining);
        const auto stop = completed + limit;

        if (source.sequenceNumber() != scan.sequence) {
            throw std::runtime_error("source changed during staging; refusing further writes");
        }

        for (; completed < stop; ++completed) {
            auto guard = staging.acquireGraphWriteGuard();
            std::optional<std::vector<std::uint8_t>> existing;
            checkReadResult(staging, mappings[completed].target_key, existing);
            if (existing) throw std::runtime_error("refusing to overwrite an existing staging key");
            auto nextManifest = manifest;
            nextManifest["next_record"] = completed + 1;
            nextManifest["phase"] = completed + 1 == mappings.size() ? "in_progress" : "paused";
            auto batch = staging.createGraphWriteBatch(guard);
            if (!batch) throw std::runtime_error("cannot acquire staging graph batch");
            batch->putGraph(mappings[completed].target_key, sourceValues[completed]);
            const auto serialized = nextManifest.dump();
            batch->put(kStageManifestKey, asBytes(serialized));
            if (!batch->commit()) {
                throw std::runtime_error("staging record/progress atomic batch failed");
            }
            manifest = std::move(nextManifest);
        }
    }

    completed = manifest.at("next_record").get<std::size_t>();
    if (completed == mappings.size()) {
        validateDestination(staging, mappings, sourceValues);
        manifest["phase"] = "staging_complete_validated";
        writeManifest(staging, manifest);
    } else {
        manifest["phase"] = "paused";
        writeManifest(staging, manifest);
    }

    return {completed == mappings.size(), completed, manifest};
}

} // namespace themis::graph_migration
