/**
 * @file schema_version_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_version_manager.h"
#include "storage/rocksdb_wrapper.h"
#include <spdlog/spdlog.h>
#include <charconv>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace themis {

// ============================================================================
// SchemaChange serialization
// ============================================================================

json SchemaChange::toJSON() const {
    json j;
    j["version"]     = version;
    j["table_name"]  = table_name;
    j["change_type"] = change_type;
    j["author"]      = author;
    j["description"] = description;

    auto tt = std::chrono::system_clock::to_time_t(timestamp);
    char buf[64];
    std::tm tm_buf{};
#ifdef _WIN32
    gmtime_s(&tm_buf, &tt);
#else
    gmtime_r(&tt, &tm_buf);
#endif
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_buf);
    j["timestamp"] = buf;

    j["snapshot"] = snapshot.toJSON();

    return j;
}

/**
 * @brief From JSON.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), std::chrono::system_clock::now(), contains(), is_object(), SchemaManager::parseTableSchema().
 */
SchemaChange SchemaChange::fromJSON(const json& j) {
    SchemaChange sc;
    sc.version     = j.value("version",     uint64_t{0});
    sc.table_name  = j.value("table_name",  std::string{});
    sc.change_type = j.value("change_type", std::string{});
    sc.author      = j.value("author",      std::string{});
    sc.description = j.value("description", std::string{});
    sc.timestamp   = std::chrono::system_clock::now();  // Approximate on reload

    if (j.contains("snapshot") && j["snapshot"].is_object()) {
        sc.snapshot = SchemaManager::parseTableSchema(j["snapshot"]);
    }

    return sc;
}

// ============================================================================
// SchemaVersionManager
// ============================================================================

SchemaVersionManager::SchemaVersionManager(
    RocksDBWrapper& db,
    SchemaManager&  schema_mgr)
    : db_(db)
    , schema_mgr_(schema_mgr)
{}

void SchemaVersionManager::setAuditLog(SchemaAuditLog* audit_log) {
    std::lock_guard<std::mutex> lock(operation_mutex_);
    audit_log_ = audit_log;
}

// ----------------------------------------------------------------------------
// Public API
// ----------------------------------------------------------------------------

/**
 * @brief Create Schema Version.
 * @param[in] table_name Name of the table.
 * @param[in] author Input parameter.
 * @param[in] description Input parameter.
 * @return Return value.
 */
VersionResult<uint64_t> SchemaVersionManager::createSchemaVersion(
    std::string_view table_name,
    std::string_view author,
    std::string_view description)
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    return createSchemaVersionUnlocked(table_name, author, description);
}

VersionResult<uint64_t> SchemaVersionManager::createSchemaVersionUnlocked(
    std::string_view table_name,
    std::string_view author,
    std::string_view description)
{
    if (table_name.empty()) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::TABLE_NOT_FOUND, "Table name cannot be empty");
    }

    // Fetch current schema snapshot
    auto maybe_schema = schema_mgr_.getTable(table_name);
    if (!maybe_schema.has_value()) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::TABLE_NOT_FOUND,
            "Table '" + std::string(table_name) + "' not found in schema manager");
    }

    auto current = readCurrentVersionUnlocked(table_name);
    if (!current.ok) {
        return VersionResult<uint64_t>::failure(
            current.error, current.error_message);
    }
    const uint64_t prev_version = current.value;
    uint64_t new_version  = prev_version + 1;

    SchemaChange change;
    change.version     = new_version;
    change.table_name  = std::string(table_name);
    change.change_type = (prev_version == 0) ? "create" : "update";
    change.author      = std::string(author);
    change.description = std::string(description);
    change.timestamp   = std::chrono::system_clock::now();
    change.snapshot    = *maybe_schema;

    if (!persistChange(change)) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::STORAGE_ERROR,
            "Failed to persist schema version for '" + std::string(table_name) + "'");
    }

    // Emit audit log entry
    if (audit_log_) {
        audit_log_->record(table_name, change.change_type, author, description, new_version);
    }

    spdlog::info("SchemaVersionManager: Recorded version {} for table '{}'",
                 new_version, table_name);

    return VersionResult<uint64_t>::success(new_version);
}

VersionResult<uint64_t> SchemaVersionManager::getCurrentVersion(
    std::string_view table_name) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    return getCurrentVersionUnlocked(table_name);
}

VersionResult<uint64_t> SchemaVersionManager::getCurrentVersionUnlocked(
    std::string_view table_name) const
{
    if (table_name.empty()) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::TABLE_NOT_FOUND, "Table name cannot be empty");
    }

    auto current = readCurrentVersionUnlocked(table_name);
    if (!current.ok) {
        return VersionResult<uint64_t>::failure(
            current.error, current.error_message);
    }
    if (current.value == 0) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::TABLE_NOT_FOUND,
            "No version history found for table '" + std::string(table_name) + "'");
    }

    return VersionResult<uint64_t>::success(current.value);
}

VersionResult<std::vector<SchemaChange>> SchemaVersionManager::getChangeHistory(
    std::string_view table_name) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    return getChangeHistoryUnlocked(table_name);
}

VersionResult<std::vector<SchemaChange>>
SchemaVersionManager::getChangeHistoryUnlocked(
    std::string_view table_name) const
{
    if (table_name.empty()) {
        return VersionResult<std::vector<SchemaChange>>::failure(
            VersionErrorCode::TABLE_NOT_FOUND, "Table name cannot be empty");
    }

    auto current = readCurrentVersionUnlocked(table_name);
    if (!current.ok) {
        return VersionResult<std::vector<SchemaChange>>::failure(
            current.error, current.error_message);
    }
    if (current.value == 0) {
        // No history yet; return empty list (not an error)
        return VersionResult<std::vector<SchemaChange>>::success({});
    }

    std::vector<SchemaChange> history;
    history.reserve(static_cast<size_t>(current.value));

    for (uint64_t v = 1; v <= current.value; ++v) {
        auto loaded = loadChangeUnlocked(table_name, v);
        if (!loaded.ok) {
            return VersionResult<std::vector<SchemaChange>>::failure(
                loaded.error, loaded.error_message);
        }
        if (!loaded.value.has_value()) {
            return VersionResult<std::vector<SchemaChange>>::failure(
                VersionErrorCode::STORAGE_ERROR,
                "Version " + std::to_string(v) +
                    " is missing for table '" + std::string(table_name) + "'");
        }
        history.push_back(std::move(*loaded.value));
    }

    return VersionResult<std::vector<SchemaChange>>::success(std::move(history));
}

VersionResult<SchemaChange> SchemaVersionManager::getVersion(
    std::string_view table_name,
    uint64_t version) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    return getVersionUnlocked(table_name, version);
}

VersionResult<SchemaChange> SchemaVersionManager::getVersionUnlocked(
    std::string_view table_name,
    uint64_t version) const
{
    if (table_name.empty()) {
        return VersionResult<SchemaChange>::failure(
            VersionErrorCode::TABLE_NOT_FOUND, "Table name cannot be empty");
    }
    if (version == 0) {
        return VersionResult<SchemaChange>::failure(
            VersionErrorCode::INVALID_VERSION, "Version must be >= 1");
    }

    auto loaded = loadChangeUnlocked(table_name, version);
    if (!loaded.ok) {
        return VersionResult<SchemaChange>::failure(
            loaded.error, loaded.error_message);
    }
    if (!loaded.value.has_value()) {
        return VersionResult<SchemaChange>::failure(
            VersionErrorCode::VERSION_NOT_FOUND,
            "Version " + std::to_string(version) +
            " not found for table '" + std::string(table_name) + "'");
    }

    return VersionResult<SchemaChange>::success(std::move(*loaded.value));
}

/**
 * @brief Rollback To Version.
 * @param[in] table_name Name of the table.
 * @param[in] version Input parameter.
 * @param[in] author Input parameter.
 * @return Return value.
 */
VersionResult<bool> SchemaVersionManager::rollbackToVersion(
    std::string_view table_name,
    uint64_t version,
    std::string_view author)
{
    std::lock_guard<std::mutex> lock(operation_mutex_);

    if (table_name.empty()) {
        return VersionResult<bool>::failure(
            VersionErrorCode::TABLE_NOT_FOUND, "Table name cannot be empty");
    }
    if (version == 0) {
        return VersionResult<bool>::failure(
            VersionErrorCode::INVALID_VERSION, "Version must be >= 1");
    }

    // Load the target version
    auto loaded = loadChangeUnlocked(table_name, version);
    if (!loaded.ok) {
        return VersionResult<bool>::failure(
            loaded.error, loaded.error_message);
    }
    if (!loaded.value.has_value()) {
        return VersionResult<bool>::failure(
            VersionErrorCode::VERSION_NOT_FOUND,
            "Version " + std::to_string(version) +
            " not found for table '" + std::string(table_name) + "'");
    }

    // Apply the historical snapshot via SchemaManager
    bool applied =
        schema_mgr_.setTableSchema(table_name, loaded.value->snapshot);
    if (!applied) {
        return VersionResult<bool>::failure(
            VersionErrorCode::STORAGE_ERROR,
            "SchemaManager rejected the rollback schema for '" +
            std::string(table_name) + "'");
    }

    // Record the rollback as a new version entry so history is preserved
    std::string rollback_desc =
        "Rollback to version " + std::to_string(version);
    auto new_ver_result = createSchemaVersionUnlocked(
        table_name, author, rollback_desc);
    if (!new_ver_result.ok) {
        spdlog::warn("SchemaVersionManager: Rollback applied but failed to record it: {}",
                     new_ver_result.error_message);
    }

    // Emit dedicated rollback audit entry
    if (audit_log_) {
        audit_log_->record(table_name, "rollback", author, rollback_desc,
                           new_ver_result.ok ? new_ver_result.value : 0,
                           json{{"rolled_back_to", version}});
    }

    spdlog::info("SchemaVersionManager: Rolled back table '{}' to version {}",
                 table_name, version);

    return VersionResult<bool>::success(true);
}

VersionResult<json> SchemaVersionManager::diffVersions(
    std::string_view table_name,
    uint64_t version_a,
    uint64_t version_b) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    return diffVersionsUnlocked(table_name, version_a, version_b);
}

VersionResult<json> SchemaVersionManager::diffVersionsUnlocked(
    std::string_view table_name,
    uint64_t version_a,
    uint64_t version_b) const
{
    auto r_a = getVersionUnlocked(table_name, version_a);
    if (!r_a.ok) {
      return VersionResult<json>::failure(r_a.error, r_a.error_message);
    }

    auto r_b = getVersionUnlocked(table_name, version_b);
    if (!r_b.ok) {
      return VersionResult<json>::failure(r_b.error, r_b.error_message);
    }

    const auto& schema_a = r_a.value.snapshot;
    const auto& schema_b = r_b.value.snapshot;

    // Build property maps for comparison
    std::map<std::string, SchemaManager::PropertyInfo> props_a, props_b;
    for (const auto& p : schema_a.properties) {
      props_a[p.name] = p;
    }
    for (const auto& p : schema_b.properties) {
      props_b[p.name] = p;
    }

    json added   = json::array();
    json removed = json::array();
    json modified = json::array();

    for (const auto& [name, prop] : props_b) {
        if (props_a.find(name) == props_a.end()) {
            added.push_back(prop.toJSON());
        } else {
            const auto& old_prop = props_a.at(name);
            if (old_prop.type != prop.type ||
                old_prop.nullable != prop.nullable ||
                old_prop.indexed  != prop.indexed)
            {
                json change;
                change["column"]  = name;
                change["before"]  = old_prop.toJSON();
                change["after"]   = prop.toJSON();
                modified.push_back(change);
            }
        }
    }
    for (const auto& [name, prop] : props_a) {
        if (props_b.find(name) == props_b.end()) {
            removed.push_back(prop.toJSON());
        }
    }

    json diff;
    diff["table_name"] = std::string(table_name);
    diff["version_a"]  = version_a;
    diff["version_b"]  = version_b;
    diff["added"]      = added;
    diff["removed"]    = removed;
    diff["modified"]   = modified;

    return VersionResult<json>::success(std::move(diff));
}

json SchemaVersionManager::historyToJSON(std::string_view table_name) const {
    std::lock_guard<std::mutex> lock(operation_mutex_);
    auto r = getChangeHistoryUnlocked(table_name);
    json arr = json::array();
    if (!r.ok) {
      return arr;
    }
    for (const auto& change : r.value) {
        arr.push_back(change.toJSON());
    }
    return arr;
}

// ----------------------------------------------------------------------------
// Internal helpers
// ----------------------------------------------------------------------------

/**
 * @brief Version Key.
 * @param[in] table_name Name of the table.
 * @param[in] version Input parameter.
 * @return Return value.
 */
std::string SchemaVersionManager::versionKey(
    std::string_view table_name, uint64_t version)
{
    // Zero-padded 10-digit version for lexicographic ordering
    std::ostringstream oss = {};
    oss << "config:schema_version:"
        << table_name << ":"
        << std::setw(10) << std::setfill('0') << version;
    return oss.str();
}

/**
 * @brief Current Version Key.
 * @param[in] table_name Name of the table.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SchemaVersionManager::currentVersionKey(std::string_view table_name) {
    return "config:schema_version:" + std::string(table_name) + ":current";
}

VersionResult<uint64_t> SchemaVersionManager::readCurrentVersionUnlocked(
    std::string_view table_name) const {
    try {
        std::string key = currentVersionKey(table_name);
        auto result = db_.get(key);
        if (!result) {
            return VersionResult<uint64_t>::failure(
                VersionErrorCode::STORAGE_ERROR,
                "Failed to read current version for table '" +
                    std::string(table_name) + "': " +
                    result.error().message());
        }
        if (!result.value() || result.value()->empty()) {
            return VersionResult<uint64_t>::success(0);
        }
        std::string raw(result.value()->begin(), result.value()->end());
        uint64_t version = 0;
        const auto parsed = std::from_chars(
            raw.data(), raw.data() + raw.size(), version);
        if (parsed.ec != std::errc{} ||
            parsed.ptr != raw.data() + raw.size()) {
            return VersionResult<uint64_t>::failure(
                VersionErrorCode::SERIALIZATION_ERROR,
                "Stored current version is invalid for table '" +
                    std::string(table_name) + "'");
        }
        return VersionResult<uint64_t>::success(version);
    } catch (const std::exception& exception) {
        return VersionResult<uint64_t>::failure(
            VersionErrorCode::STORAGE_ERROR,
            "Failed to read current version for table '" +
                std::string(table_name) + "': " + exception.what());
    }
}

/**
 * @brief Persist Change.
 * @param[in] change Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: versionKey(), toJSON(), dump(), data(), begin(), end(), put(), spdlog::error().
 */
bool SchemaVersionManager::persistChange(const SchemaChange& change) {
    try {
        // Persist the version record
        std::string key   = versionKey(change.table_name, change.version);
        std::string value = change.toJSON().dump();
        std::vector<uint8_t> data(value.begin(), value.end());

        if (!db_.put(key, data)) {
            spdlog::error("SchemaVersionManager: Failed to write version record '{}'", key);
            return false;
        }

        // Update the "current version" counter
        std::string cur_key   = currentVersionKey(change.table_name);
        std::string cur_value = std::to_string(change.version);
        std::vector<uint8_t> cur_data(cur_value.begin(), cur_value.end());

        if (!db_.put(cur_key, cur_data)) {
            spdlog::error("SchemaVersionManager: Failed to update current version counter");
            return false;
        }

        return true;
    } catch (const std::exception& e) {
        spdlog::error("SchemaVersionManager: Exception persisting change: {}", e.what());
        return false;
    }
}

VersionResult<std::optional<SchemaChange>>
SchemaVersionManager::loadChangeUnlocked(
    std::string_view table_name,
    uint64_t version) const
{
    try {
        std::string key = versionKey(table_name, version);
        auto result = db_.get(key);
        if (!result) {
            return VersionResult<std::optional<SchemaChange>>::failure(
                VersionErrorCode::STORAGE_ERROR,
                "Failed to read version " + std::to_string(version) +
                    " for table '" + std::string(table_name) + "': " +
                    result.error().message());
        }
        if (!result.value() || result.value()->empty()) {
            return VersionResult<std::optional<SchemaChange>>::success(
                std::nullopt);
        }

        std::string raw(result.value()->begin(), result.value()->end());
        json j = json::parse(raw);
        return VersionResult<std::optional<SchemaChange>>::success(
            SchemaChange::fromJSON(j));

    } catch (const std::exception& e) {
        spdlog::warn("SchemaVersionManager: Failed to load version {} for '{}': {}",
                     version, table_name, e.what());
        return VersionResult<std::optional<SchemaChange>>::failure(
            VersionErrorCode::SERIALIZATION_ERROR,
            "Failed to decode version " + std::to_string(version) +
                " for table '" + std::string(table_name) + "'");
    }
}

// ============================================================================
// Dry-run validation
// ============================================================================

VersionResult<bool> SchemaVersionManager::validateMigration(
    std::string_view table_name,
    const SchemaManager::TableSchema& new_schema) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);

    // 1. Schema must have a non-empty name
    if (new_schema.name.empty()) {
        return VersionResult<bool>::failure(
            VersionErrorCode::INVALID_VERSION,
            "Migration validation failed: schema name must not be empty");
    }

    // 2. Schema must define at least one column/property
    if (new_schema.properties.empty()) {
        return VersionResult<bool>::failure(
            VersionErrorCode::INVALID_VERSION,
            "Migration validation failed: schema must have at least one column");
    }

    // 3. Column names must be unique within the new schema
    std::set<std::string> seen_columns = {};

    for (const auto& col : new_schema.properties) {
        if (col.name.empty()) {
            return VersionResult<bool>::failure(
                VersionErrorCode::INVALID_VERSION,
                "Migration validation failed: column name must not be empty");
        }
        if (!seen_columns.insert(col.name).second) {
            return VersionResult<bool>::failure(
                VersionErrorCode::INVALID_VERSION,
                "Migration validation failed: duplicate column '" + col.name + "'");
        }
    }

    // 4. If a current version exists, the new schema must differ from it
    auto current = readCurrentVersionUnlocked(table_name);
    if (!current.ok) {
        return VersionResult<bool>::failure(
            current.error, current.error_message);
    }
    if (current.value > 0) {
        auto current_change =
            loadChangeUnlocked(table_name, current.value);
        if (!current_change.ok) {
            return VersionResult<bool>::failure(
                current_change.error, current_change.error_message);
        }
        if (current_change.value.has_value()) {
            const auto& existing = current_change.value->snapshot;
            if (existing.name == new_schema.name &&
                existing.properties.size() == new_schema.properties.size())
            {
                bool identical = true;
                for (size_t i = 0; i <existing.properties.size() && identical; ++i) {
                    if (existing.properties[i].name != new_schema.properties[i].name ||
                        existing.properties[i].type != new_schema.properties[i].type) {
                        identical = false;
                    }
                }
                if (identical) {
                    return VersionResult<bool>::failure(
                        VersionErrorCode::INVALID_VERSION,
                        "Migration validation failed: new schema is identical to current version "
                        + std::to_string(current.value));
                }
            }
        }
    }

    spdlog::info("SchemaVersionManager: dry-run validation passed for table '{}' ({} columns)",
                 table_name,new_schema.properties.size());
    return VersionResult<bool>::success(true);
}

// ============================================================================
// Migration script generation
// ============================================================================

/**
 * @brief To Sql Type.
 * @param[in] themis_type Input parameter.
 * @return Return value.
 * @details Implements toSqlType without additional internal calls.
 */
static std::string toSqlType(const std::string& themis_type) {
    if (themis_type == "string") {
      return "VARCHAR";
    }
    if (themis_type == "integer") {
      return "INTEGER";
    }
    if (themis_type == "double") {
      return "DOUBLE PRECISION";
    }
    if (themis_type == "boolean") {
      return "BOOLEAN";
    }
    if (themis_type == "vector") {
      return "VECTOR";
    }
    if (themis_type == "binary") {
      return "BYTEA";
    }
    return "TEXT";
}

VersionResult<std::string> SchemaVersionManager::generateMigrationScript(
    std::string_view table_name,
    uint64_t version_from,
    uint64_t version_to) const
{
    std::lock_guard<std::mutex> lock(operation_mutex_);
    auto diff_result =
        diffVersionsUnlocked(table_name, version_from, version_to);
    if (!diff_result.ok) {
        return VersionResult<std::string>::failure(
            diff_result.error, diff_result.error_message);
    }

    const json& diff  = diff_result.value;
    const std::string tbl = std::string(table_name);
    std::ostringstream script = {};

    script << "-- Migration: " << tbl
           << " from version " << version_from
           << " to version "   << version_to << "\n";

    // ADD COLUMN statements
    for (const auto& col : diff["added"]) {
        const std::string col_name = col.value("name", std::string{});
        const std::string col_type = col.value("type", std::string{});
        const bool nullable        = col.value("nullable", true);

        script << "ALTER TABLE " << tbl
               << " ADD COLUMN " << col_name
               << " " << toSqlType(col_type);
        if (!nullable) {
            script << " NOT NULL";
        }
        script << ";\n";
    }

    // DROP COLUMN statements
    for (const auto& col : diff["removed"]) {
        const std::string col_name = col.value("name", std::string{});
        script << "ALTER TABLE " << tbl
               << " DROP COLUMN " << col_name << ";\n";
    }

    // ALTER COLUMN statements (type or nullability changes)
    for (const auto& change : diff["modified"]) {
        const std::string col_name    = change.value("column", std::string{});
        const json&       before      = change["before"];
        const json&       after       = change["after"];
        const std::string new_type    = after.value("type",     std::string{});
        const std::string old_type    = before.value("type",    std::string{});
        const bool        new_nullable = after.value("nullable", true);
        const bool        old_nullable = before.value("nullable", true);

        if (new_type != old_type) {
            script << "ALTER TABLE " << tbl
                   << " ALTER COLUMN " << col_name
                   << " TYPE " << toSqlType(new_type) << ";\n";
        }
        if (new_nullable != old_nullable) {
            if (!new_nullable) {
                script << "ALTER TABLE " << tbl
                       << " ALTER COLUMN " << col_name << " SET NOT NULL;\n";
            } else {
                script << "ALTER TABLE " << tbl
                       << " ALTER COLUMN " << col_name << " DROP NOT NULL;\n";
            }
        }
    }

    spdlog::info(
        "SchemaVersionManager: Generated migration script for '{}' v{} → v{} "
        "({} add, {} drop, {} modify)",
        table_name, version_from, version_to,
        diff["added"].size(), diff["removed"].size(), diff["modified"].size());

    return VersionResult<std::string>::success(script.str());
}

} // namespace themis

