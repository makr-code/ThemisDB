/**
 * @file schema_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_manager.h"
#include <stdexcept>
#include "cdc/changefeed.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/secondary_index_metadata_cache.h"
#include <spdlog/spdlog.h>
#include <array>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

namespace themis {

namespace {

bool hasValidPersistedSchemaShape(const json& value) {
    if (!value.is_object() || !value.contains("name") ||
        !value["name"].is_string()) {
        return false;
    }

    if ((value.contains("type") && !value["type"].is_string()) ||
        (value.contains("properties") && !value["properties"].is_array()) ||
        (value.contains("indexes") && !value["indexes"].is_array())) {
        return false;
    }
    if (value.contains("estimated_row_count")) {
        const auto& count = value["estimated_row_count"];
        if (!count.is_number_unsigned() && !count.is_number_integer()) {
            return false;
        }
        if (!count.is_number_unsigned() &&
            count.get<json::number_integer_t>() < 0) {
            return false;
        }
    }

    if (value.contains("properties")) {
        for (const auto& property : value["properties"]) {
            if (!property.is_object() || !property.contains("name") ||
                !property["name"].is_string() ||
                (property.contains("type") && !property["type"].is_string()) ||
                (property.contains("indexed") && !property["indexed"].is_boolean()) ||
                (property.contains("nullable") && !property["nullable"].is_boolean()) ||
                (property.contains("index_type") &&
                 !property["index_type"].is_string())) {
                return false;
            }
        }
    }

    if (value.contains("indexes")) {
        for (const auto& index : value["indexes"]) {
            if (!index.is_object() || !index.contains("name") ||
                !index["name"].is_string() ||
                (index.contains("type") && !index["type"].is_string()) ||
                (index.contains("unique") && !index["unique"].is_boolean())) {
                return false;
            }
            if (index.contains("columns")) {
                if (!index["columns"].is_array()) {
                    return false;
                }
                for (const auto& column : index["columns"]) {
                    if (!column.is_string()) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

} // namespace

// ============================================================================
// JSON Serialization Helpers
// ============================================================================

json SchemaManager::PropertyInfo::toJSON() const {
    json j;
    j["name"] = name;
    j["type"] = type;
    j["indexed"] = indexed;
    j["nullable"] = nullable;
    if (!index_type.empty()) {
        j["index_type"] = index_type;
    }
    return j;
}

json SchemaManager::IndexInfo::toJSON() const {
    json j;
    j["name"] = name;
    j["type"] = type;
    j["unique"] = unique;
    if (!columns.empty()) {
        j["columns"] = columns;
    }
    return j;
}

json SchemaManager::TableSchema::toJSON() const {
    json j;
    j["name"] = name;
    j["type"] = type;
    j["estimated_row_count"] = estimated_row_count;
    
    json props = json::array();
    for (const auto& prop : properties) {
        props.push_back(prop.toJSON());
    }
    j["properties"] = props;
    
    json idxs = json::array();
    for (const auto& idx : indexes) {
        idxs.push_back(idx.toJSON());
    }
    j["indexes"] = idxs;
    
    return j;
}

json SchemaManager::RelationshipSchema::toJSON() const {
    json j;
    j["name"] = name;
    j["from_table"] = from_table;
    j["to_table"] = to_table;
    
    json props = json::array();
    for (const auto& prop : properties) {
        props.push_back(prop.toJSON());
    }
    j["properties"] = props;
    
    return j;
}

json SchemaManager::DatabaseMetadata::toJSON() const {
    json j;
    j["version"] = version;
    j["table_count"] = table_count;
    j["total_rows"] = total_rows;
    j["capabilities"] = capabilities;
    
    // Format timestamp using thread-safe localtime conversion.
    const auto ts = std::chrono::system_clock::to_time_t(last_refresh);
    std::tm tm_buf{};
    char buf[100] = {};
#if defined(_WIN32)
    if (::localtime_s(&tm_buf, &ts) == 0) {
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf);
        j["last_refresh"] = buf;
    } else {
        j["last_refresh"] = "1970-01-01 00:00:00";
    }
#else
    if (::localtime_r(&ts, &tm_buf) != nullptr) {
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf);
        j["last_refresh"] = buf;
    } else {
        j["last_refresh"] = "1970-01-01 00:00:00";
    }
#endif
    
    return j;
}

// ============================================================================
// Constructor
// ============================================================================

SchemaManager::SchemaManager(
    RocksDBWrapper& db,
    SecondaryIndexManager* index_mgr
) : db_(db), index_mgr_(index_mgr) {
    if (!loadCustomSchemas()) {
        spdlog::warn("SchemaManager: Persisted schema preload failed");
    }
    spdlog::debug("SchemaManager: Initialized");
}

// ============================================================================
// Public API - Schema Discovery
// ============================================================================

/**
 * @brief Get All Tables.
 * @return Return value.
 * @details Calls: lock(), isCacheValid(), unlock(), write_lock(), buildCache(), reserve(), size(), push_back().
 */
std::vector<SchemaManager::TableSchema> SchemaManager::getAllTables() {
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    
    // Check if cache is valid
    if (!isCacheValid()) {
        // Need to rebuild - upgrade to write lock
        lock.unlock();
        std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
        
        // Double-check after acquiring write lock (another thread might have rebuilt)
        if (!isCacheValid()) {
            buildCache();
        }
        // Read under the write lock — no unlocked read after rebuild.
        std::vector<TableSchema> tables = {};
        tables.reserve(table_cache_.size());
        for (const auto& [name, schema] : table_cache_) {
            tables.push_back(schema);
        }
        spdlog::debug("SchemaManager: getAllTables() returned {} tables",tables.size());
        return tables;
    }
    
    // Extract tables from cache
    std::vector<TableSchema> tables = {};

    tables.reserve(table_cache_.size());
    for (const auto& [name, schema] : table_cache_) {
        tables.push_back(schema);
    }
    
    spdlog::debug("SchemaManager: getAllTables() returned {} tables",tables.size());
    return tables;
}

/**
 * @brief Get Table.
 * @param[in] name Input parameter.
 * @return Return value.
 * @details Calls: lock(), isCacheValid(), unlock(), write_lock(), buildCache(), find(), std::string(), end().
 */
std::optional<SchemaManager::TableSchema> SchemaManager::getTable(std::string_view name) {
    // Optimistic read path: take shared lock first.
    // If the cache is stale, upgrade to a unique (write) lock to rebuild, then
    // read directly under that lock instead of downgrading back to shared — which
    // avoids an unbounded blocking re-lock that has no timeout guarantee.
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    if (!isCacheValid()) {
        lock.unlock();
        std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
        if (!isCacheValid()) {
            buildCache();
        }
        // Read under the write lock (unique_lock grants full access) — no re-lock needed.
        auto it = table_cache_.find(std::string(name));
        if (it != table_cache_.end()) {
            spdlog::debug("SchemaManager: getTable('{}') found", name);
            return it->second;
        }
        spdlog::debug("SchemaManager: getTable('{}') not found", name);
        return std::nullopt;
    }

    auto it = table_cache_.find(std::string(name));
    if (it != table_cache_.end()) {
        spdlog::debug("SchemaManager: getTable('{}') found", name);
        return it->second;
    }
    
    spdlog::debug("SchemaManager: getTable('{}') not found", name);
    return std::nullopt;
}

/**
 * @brief Get All Relationships.
 * @return Return value.
 * @details Calls: lock(), isCacheValid(), unlock(), write_lock(), buildCache(), reserve(), size(), push_back().
 */
std::vector<SchemaManager::RelationshipSchema> SchemaManager::getAllRelationships() {
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    if (!isCacheValid()) {
        lock.unlock();
        std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
        if (!isCacheValid()) {
            buildCache();
        }
        // Read under the write lock — no re-lock needed.
        std::vector<RelationshipSchema> relationships = {};

        relationships.reserve(rel_cache_.size());
        for (const auto& [name, schema] : rel_cache_) {
            relationships.push_back(schema);
        }
        spdlog::debug("SchemaManager: getAllRelationships() returned {} relationships",relationships.size());
        return relationships;
    }
    
    std::vector<RelationshipSchema> relationships = {};

    relationships.reserve(rel_cache_.size());
    for (const auto& [name, schema] : rel_cache_) {
        relationships.push_back(schema);
    }
    
    spdlog::debug("SchemaManager: getAllRelationships() returned {} relationships",relationships.size());
    return relationships;
}

/**
 * @brief Get Database Metadata.
 * @return Return value.
 * @details Calls: lock(), isCacheValid(), unlock(), write_lock(), buildCache(), size(), push_back(), spdlog::debug().
 */
SchemaManager::DatabaseMetadata SchemaManager::getDatabaseMetadata() {
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_, std::defer_lock);
    if (!isCacheValid()) {
        lock.unlock();
        write_lock.lock();
        if (!isCacheValid()) {
            buildCache();
        }
        // write_lock stays held for the cache reads below.
    }
    
    return makeDatabaseMetadataLocked();
}

SchemaManager::DatabaseMetadata SchemaManager::makeDatabaseMetadataLocked() const {
    DatabaseMetadata metadata;

    // Version from compile-time constant
    #ifdef THEMIS_VERSION_STRING
    metadata.version = THEMIS_VERSION_STRING;
    #else
    metadata.version = "1.5.0";
    #endif
    
    metadata.table_count = table_cache_.size();
    metadata.total_rows = 0;
    for (const auto& [name, schema] : table_cache_) {
        metadata.total_rows += schema.estimated_row_count;
    }
    
    metadata.last_refresh = last_refresh_;
    
    // Capabilities based on build flags
    std::vector<std::string> caps;
    #ifdef THEMIS_LLM_ENABLED
    caps.push_back("llm");
    #endif
    #ifdef THEMIS_GEO_ENABLED
    caps.push_back("geo");
    #endif
    #ifdef THEMIS_ENABLE_GPU
    caps.push_back("gpu");
    #endif
    #ifdef THEMIS_ENABLE_GRPC
    caps.push_back("grpc");
    #endif
    #ifdef THEMIS_ENABLE_MCP
    caps.push_back("mcp");
    #endif
    #ifdef THEMIS_ENABLE_GRAPHQL
    caps.push_back("graphql");
    #endif
    caps.push_back("multi-model");
    caps.push_back("transactions");
    caps.push_back("secondary-indexes");
    caps.push_back("fulltext-search");
    
    metadata.capabilities = caps;
    
    spdlog::debug("SchemaManager: getDatabaseMetadata() - {} tables, {} rows",
                  metadata.table_count, metadata.total_rows);
    
    return metadata;
}

/**
 * @brief Refresh Cache.
 * @details Calls: lock(), buildCache(), spdlog::info().
 */
void SchemaManager::refreshCache() {
    std::unique_lock<std::shared_mutex> lock(cache_mutex_);
    buildCache();
    spdlog::info("SchemaManager: Cache manually refreshed");
}

/**
 * @brief Set Cache TTL.
 * @param[in] ttl Input parameter.
 * @details Calls: spdlog::debug(), count().
 */
void SchemaManager::setCacheTTL(std::chrono::seconds ttl) {
    std::lock_guard<std::mutex> lock(mutation_mutex_);
    cache_ttl_ = ttl;
    spdlog::debug("SchemaManager: Cache TTL set to {} seconds", ttl.count());
}

/**
 * @brief Set Changefeed.
 * @param[in,out] changefeed Input/output parameter.
 * @details Calls: spdlog::info(), spdlog::debug().
 */
void SchemaManager::setChangefeed(Changefeed* changefeed) {
    changefeed_ = changefeed;
    if (changefeed_) {
        spdlog::info("SchemaManager: Changefeed registered for schema change notifications");
    } else {
        spdlog::debug("SchemaManager: Changefeed deregistered");
    }
}

/**
 * @brief Record Mutation.
 * @param[in] table_name Name of the table.
 * @details Calls: lock(), std::chrono::system_clock::now(), std::string(), push_back(), empty(), front(), pop_front(), spdlog::debug().
 */
void SchemaManager::recordMutation(std::string_view table_name) {
    std::lock_guard<std::mutex> lock(mutation_mutex_);
    auto now = std::chrono::system_clock::now();
    auto& log = mutation_log_[std::string(table_name)];
    log.push_back(now);

    // Prune timestamps that have fallen outside the measurement window
    auto cutoff = now - adaptive_ttl_config_.window;
    while (!log.empty() && log.front() < cutoff) {
        log.pop_front();
    }

    spdlog::debug("SchemaManager: Mutation recorded for table '{}' (window count: {})",
                  table_name,log.size());
}

/**
 * @brief Enable Adaptive TTL.
 * @param[in] config Input parameter.
 * @details Calls: lock(), clear(), spdlog::info(), count().
 */
void SchemaManager::enableAdaptiveTTL(AdaptiveTTLConfig config) {
    std::lock_guard<std::mutex> lock(mutation_mutex_);
    adaptive_ttl_config_ = config;
    mutation_log_.clear();
    adaptive_ttl_enabled_ = true;
    spdlog::info("SchemaManager: Adaptive TTL enabled (min={}s, max={}s, window={}s, scale={})",
                 config.min_ttl.count(), config.max_ttl.count(),
                 config.window.count(), config.scale_factor);
}

/**
 * @brief Disable Adaptive TTL.
 * @details Calls: lock(), spdlog::info(), count().
 */
void SchemaManager::disableAdaptiveTTL() {
    std::lock_guard<std::mutex> lock(mutation_mutex_);
    adaptive_ttl_enabled_ = false;
    spdlog::info("SchemaManager: Adaptive TTL disabled; using fixed TTL of {}s",
                 cache_ttl_.count());
}

std::chrono::seconds SchemaManager::getEffectiveTTL() const {
    std::lock_guard<std::mutex> lock(mutation_mutex_);
    if (!adaptive_ttl_enabled_) {
        return cache_ttl_;
    }
    return computeAdaptiveTTL();
}

std::chrono::seconds SchemaManager::computeAdaptiveTTL() const {
    // Caller must hold mutation_mutex_
    auto now = std::chrono::system_clock::now();
    auto window_secs = static_cast<double>(adaptive_ttl_config_.window.count());
    auto cutoff = now - adaptive_ttl_config_.window;

    double max_rate = 0.0;
    for (auto& [table, log] : mutation_log_) {
        // Prune stale entries so subsequent calls and .size() are accurate
        while (!log.empty() && log.front() < cutoff) {
            log.pop_front();
        }
        double rate = (window_secs > 0.0) ? static_cast<double>(log.size()) / window_secs : 0.0;
        if (rate > max_rate) {
          max_rate = rate;
        }
    }

    // effective_ttl = base_ttl / (1 + scale * max_rate), clamped to [min_ttl, max_ttl]
    double base = static_cast<double>(cache_ttl_.count());
    double effective = base / (1.0 + adaptive_ttl_config_.scale_factor * max_rate);
    double min_s = static_cast<double>(adaptive_ttl_config_.min_ttl.count());
    double max_s = static_cast<double>(adaptive_ttl_config_.max_ttl.count());
    int64_t clamped = static_cast<int64_t>(std::round(std::max(min_s, std::min(max_s, effective))));

    spdlog::debug("SchemaManager: Adaptive TTL computed: {}s (max_rate={:.4f} mut/s)",
                  clamped, max_rate);
    return std::chrono::seconds(clamped);
}

/**
 * @brief Notify Schema Change.
 * @param[in] table_name Name of the table.
 * @param[in] event_kind Input parameter.
 * @details Calls: std::string(), std::chrono::system_clock::now(), time_since_epoch(), count(), recordEvent(), std::move(), spdlog::debug(), spdlog::warn().
 */
void SchemaManager::notifySchemaChange(std::string_view table_name, std::string_view event_kind) {
    if (!changefeed_) {
        return;
    }
    try {
        Changefeed::ChangeEvent ev;
        ev.key = "schema:" + std::string(table_name);
        ev.type = (event_kind == "schema_deleted")
                    ? Changefeed::ChangeEventType::EVENT_DELETE
                    : Changefeed::ChangeEventType::EVENT_PUT;
        ev.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        ev.metadata = {
            {"table", std::string(table_name)},
            {"event", std::string(event_kind)}
        };
        changefeed_->recordEvent(std::move(ev));
        spdlog::debug("SchemaManager: Emitted '{}' notification for table '{}'", event_kind, table_name);
    } catch (const std::exception& e) {
        spdlog::warn("SchemaManager: Failed to emit schema change notification: {}", e.what());
    }
}

// ============================================================================
// JSON Export API
// ============================================================================

/**
 * @brief To JSON.
 * @return Return value.
 * @details Copies one locked cache generation into the returned JSON value.
 */
json SchemaManager::toJSON() {
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    if (!isCacheValid()) {
        lock.unlock();
        std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
        if (!isCacheValid()) {
            buildCache();
        }

        json result;
        result["status"] = "success";
        result["metadata"] = makeDatabaseMetadataLocked().toJSON();

        json tables_json = json::array();
        for (const auto& [name, table] : table_cache_) {
            tables_json.push_back(table.toJSON());
        }
        result["tables"] = std::move(tables_json);

        json rels_json = json::array();
        for (const auto& [name, relationship] : rel_cache_) {
            rels_json.push_back(relationship.toJSON());
        }
        result["relationships"] = std::move(rels_json);
        return result;
    }
    
    json result;
    result["status"] = "success";
    result["metadata"] = makeDatabaseMetadataLocked().toJSON();
    
    json tables_json = json::array();
    for (const auto& [name, table] : table_cache_) {
        tables_json.push_back(table.toJSON());
    }
    result["tables"] = std::move(tables_json);
    
    json rels_json = json::array();
    for (const auto& [name, relationship] : rel_cache_) {
        rels_json.push_back(relationship.toJSON());
    }
    result["relationships"] = std::move(rels_json);
    
    return result;
}

/**
 * @brief Table To JSON.
 * @param[in] table_name Name of the table.
 * @return Return value.
 * @details Calls: getTable(), toJSON(), std::string().
 */
json SchemaManager::tableToJSON(std::string_view table_name) {
    auto table_opt = getTable(table_name);
    
    if (table_opt) {
        json result;
        result["status"] = "success";
        result["table"] = table_opt->toJSON();
        return result;
    } else {
        json result;
        result["status"] = "error";
        result["message"] = std::string("Table not found: ") + std::string(table_name);
        return result;
    }
}

/**
 * @brief Get Capabilities JSON.
 * @return Return value.
 * @details Calls: getDatabaseMetadata().
 */
json SchemaManager::getCapabilitiesJSON() {
    auto metadata = getDatabaseMetadata();
    
    json result;
    result["status"] = "success";
    result["version"] = metadata.version;
    result["capabilities"] = metadata.capabilities;
    
    return result;
}

// ============================================================================
// Internal Implementation
// ============================================================================

/**
 * @brief Discover Table Names.
 * @return Return value.
 * @details Calls: newIterator(), spdlog::warn(), error(), message(), std::move(), value(), SeekToFirst(), Valid().
 */
std::vector<std::string> SchemaManager::discoverTableNames() {
    std::set<std::string> table_names;
    
    try {
        // Scan all keys and extract table names from key prefixes
        auto it_result = db_.newIterator();
        if (!it_result) {
            spdlog::warn("SchemaManager: Failed to create iterator: {}", it_result.error().message());
            return {};
        }
        auto it = std::move(it_result.value());
        
        it->SeekToFirst();
        while (it->Valid()) {
            std::string key = it->key().ToString();
            
            // Parse key to extract table name
            // Key formats:
            // - "table_name:pk" (relational)
            // - "collection:pk" (document)
            // - "node:pk" (graph node)
            // - "edge:pk" (graph edge)
            // - "idx:table:column:value:pk" (index - skip)
            // - "graph:out:pk:edge" (outdex - skip)
            // - "graph:in:pk:edge" (index - skip)
            
            static const std::array<std::string_view, 18> kInternalPrefixes = {
                "idx:", "ridx:", "sidx:", "gidx:", "ttlidx:", "ftidx:", "pidx:", "cidx:",
                "idxmeta:", "ridxmeta:", "sidxmeta:", "gidxmeta:", "ttlidxmeta:", "ftidxmeta:", "pidxmeta:", "cidxmeta:",
                "graph:", "config:"
            };

            const bool is_internal = std::any_of(kInternalPrefixes.begin(), kInternalPrefixes.end(),
                [&](std::string_view prefix) {
                    return key.rfind(prefix, 0) == 0;
                });

            if (is_internal) {
                // Skip index, graph and config internal keys
                it->Next();
                continue;
            }
            
            // Extract table name (everything before first ':')
            size_t colon_pos = key.find(':');
            if (colon_pos != std::string::npos && colon_pos > 0) {
                std::string table_name = key.substr(0, colon_pos);
                table_names.insert(table_name);
            }
            
            it->Next();
        }
        
        spdlog::debug("SchemaManager: Discovered {} table names",table_names.size());
        
    } catch (const std::exception& e) {
        spdlog::error("SchemaManager: Exception during table discovery: {}", e.what());
    }
    
    return std::vector<std::string>(table_names.begin(), table_names.end());
}

/**
 * @brief Discover Properties.
 * @param[in] table_name Name of the table.
 * @param[in] sample_size Input parameter.
 * @return Return value.
 * @details Calls: contains(), std::string(), spdlog::debug(), newIterator(), spdlog::warn(), error(), message(), std::move().
 */
std::vector<SchemaManager::PropertyInfo> SchemaManager::discoverProperties(
    std::string_view table_name,
    size_t sample_size
) {
    static const std::set<std::string> kInternalBinaryKeyspaces = {
        "dek",
        "kek"
    };
    if (kInternalBinaryKeyspaces.contains(std::string(table_name))) {
        spdlog::debug("SchemaManager: Skipping property sampling for internal keyspace '{}'", table_name);
        return {};
    }

    std::map<std::string, PropertyInfo> property_map;
    
    try {
        // Build key prefix for this table
        std::string prefix = std::string(table_name) + ":";
        
        auto it_result = db_.newIterator();
        if (!it_result) {
            spdlog::warn("SchemaManager: Failed to create iterator for properties: {}", it_result.error().message());
            return {};
        }
        auto it = std::move(it_result.value());
        
        it->Seek(prefix);
        
        size_t sampled = 0;
        while (it->Valid() && sampled < sample_size) {
            std::string key = it->key().ToString();
            
            // Check if key matches our table prefix
            if (key.find(prefix) != 0) {
                break;  // No more keys for this table
            }
            
            // Parse entity to discover properties
            try {
                std::string pk = key.substr(prefix.length());
                const auto value = it->value();
                std::vector<uint8_t> blob(value.data(), value.data() + value.size() );
                
                // Try to deserialize as BaseEntity
                BaseEntity entity = BaseEntity::deserialize(pk, blob);
                
                // Get all fields
                auto fields = entity.getAllFields();
                
                for (const auto& [field_name, field_value] : fields) {
                    // Determine type
                    std::string type_str = "null";
                    
                    if (std::holds_alternative<bool>(field_value)) {
                        type_str = "boolean";
                    } else if (std::holds_alternative<int64_t>(field_value)) {
                        type_str = "integer";
                    } else if (std::holds_alternative<double>(field_value)) {
                        type_str = "double";
                    } else if (std::holds_alternative<std::string>(field_value)) {
                        type_str = "string";
                    } else if (std::holds_alternative<std::vector<float>>(field_value)) {
                        type_str = "vector";
                    } else if (std::holds_alternative<std::vector<uint8_t>>(field_value)) {
                        type_str = "binary";
                    }
                    
                    // Update or create property info
                    auto& prop = property_map[field_name];
                    if (prop.name.empty()) {
                        prop.name = field_name;
                        prop.type = type_str;
                    } else {
                        // If types differ, mark as mixed (use "string" as fallback)
                        if (prop.type != type_str && type_str != "null") {
                            if (prop.type != "null") {
                                prop.type = "string";  // Mixed types -> string
                            } else {
                                prop.type = type_str;
                            }
                        }
                    }
                }
                
                sampled++;
                
            } catch (const std::exception& e) {
                spdlog::debug("SchemaManager: Failed to parse entity: {}", e.what());
            }
            
            it->Next();
        }
        
        spdlog::debug("SchemaManager: Discovered {} properties from {} samples for table '{}'",
                      property_map.size(), sampled, table_name);
        
    } catch (const std::exception& e) {
        spdlog::error("SchemaManager: Exception during property discovery: {}", e.what());
    }
    
    // Convert to vector
    std::vector<PropertyInfo> properties = {};

    properties.reserve(property_map.size());
    for (const auto& [name, prop] : property_map) {
        properties.push_back(prop);
    }
    
    return properties;
}

/**
 * @brief Discover Indexes.
 * @param[in] table_name Name of the table.
 * @return Return value.
 * @details Calls: spdlog::debug(), db_.secondaryIndexMetadataCache(), get(), push_back(), find(), end(), size(), spdlog::error().
 */
std::vector<SchemaManager::IndexInfo> SchemaManager::discoverIndexes(
    std::string_view table_name
) {
    std::vector<IndexInfo> indexes;
    
    if (!index_mgr_) {
        spdlog::debug("SchemaManager: No index manager available");
        return indexes;
    }
    
    try {
        // Try to get from metadata cache
        auto& cache = db_.secondaryIndexMetadataCache();
        auto metadata_opt = cache.get(table_name);
        
        if (metadata_opt) {
            const auto& metadata = *metadata_opt;
            
            // Regular indexes
            for (const auto& col : metadata.regular_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "regular";
                idx.columns.push_back(col);
                
                auto it = metadata.regular_unique.find(col);
                if (it != metadata.regular_unique.end()) {
                    idx.unique = it->second;
                }
                
                indexes.push_back(idx);
            }
            
            // Range indexes
            for (const auto& col : metadata.range_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "range";
                idx.columns.push_back(col);
                indexes.push_back(idx);
            }
            
            // Sparse indexes
            for (const auto& col : metadata.sparse_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "sparse";
                idx.columns.push_back(col);
                
                auto it = metadata.sparse_unique.find(col);
                if (it != metadata.sparse_unique.end()) {
                    idx.unique = it->second;
                }
                
                indexes.push_back(idx);
            }
            
            // Geo indexes
            for (const auto& col : metadata.geo_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "geo";
                idx.columns.push_back(col);
                indexes.push_back(idx);
            }
            
            // TTL indexes
            for (const auto& col : metadata.ttl_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "ttl";
                idx.columns.push_back(col);
                indexes.push_back(idx);
            }
            
            // Fulltext indexes
            for (const auto& col : metadata.fulltext_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "fulltext";
                idx.columns.push_back(col);
                indexes.push_back(idx);
            }

            // Partial indexes
            for (const auto& col : metadata.partial_indexes) {
                IndexInfo idx;
                idx.name = col;
                idx.type = "partial";
                idx.columns.push_back(col);

                auto it = metadata.partial_unique.find(col);
                if (it != metadata.partial_unique.end()) {
                    idx.unique = it->second;
                }

                indexes.push_back(idx);
            }
        }

        spdlog::debug("SchemaManager: Discovered {} indexes for table '{}'",
                      indexes.size(), table_name);
        
    } catch (const std::exception& e) {
        spdlog::error("SchemaManager: Exception during index discovery: {}", e.what());
    }
    
    return indexes;
}

/**
 * @brief Estimate Row Count.
 * @param[in] table_name Name of the table.
 * @return Return value.
 * @details Calls: std::string(), newIterator(), std::move(), value(), Seek(), Valid(), key(), ToString().
 */
size_t SchemaManager::estimateRowCount(std::string_view table_name) {
    size_t count = 0;
    
    try {
        std::string prefix = std::string(table_name) + ":";
        
        auto it_result = db_.newIterator();
        if (!it_result) {
            return 0;
        }
        auto it = std::move(it_result.value());
        
        it->Seek(prefix);
        
        while (it->Valid()) {
            std::string key = it->key().ToString();
            
            if (key.find(prefix) != 0) {
                break;  // No more keys for this table
            }
            
            count++;
            it->Next();
        }
        
    } catch (const std::exception& e) {
        spdlog::error("SchemaManager: Exception during row count: {}", e.what());
    }
    
    return count;
}

/**
 * @brief Determine Table Type.
 * @param[in] table_name Name of the table.
 * @return Return value.
 * @details Calls: name_lower(), std::transform(), begin(), end(), std::tolower(), find().
 */
std::string SchemaManager::determineTableType(std::string_view table_name) {
    std::string name_lower(table_name);
    std::transform(name_lower.begin(), name_lower.end(), name_lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    
    // Heuristics based on naming conventions
    if (name_lower == "node" || name_lower == "nodes") {
        return "graph_node";
    } else if (name_lower == "edge" || name_lower == "edges") {
        return "graph_edge";
    } else if (name_lower.find("vector") != std::string::npos ||
               name_lower.find("embedding") != std::string::npos) {
        return "vector";
    } else if (name_lower.find("collection") != std::string::npos ||
               name_lower.find("document") != std::string::npos) {
        return "document";
    }
    
    // Default to relational
    return "relational";
}

/// Keep the relationship cache coherent with a published override.
/// Caller must hold the cache write lock.
static void publishRelationLocked(
    std::map<std::string, SchemaManager::RelationshipSchema>& rel_cache,
    std::string_view table_name,
    const SchemaManager::TableSchema& schema) {
    const std::string key(table_name);
    if (schema.type == "graph_edge") {
        SchemaManager::RelationshipSchema rel;
        rel.name = key;
        rel.from_table = "node";
        rel.to_table = "node";
        rel.properties = schema.properties;
        rel_cache[key] = std::move(rel);
    } else {
        rel_cache.erase(key);
    }
}

bool SchemaManager::isCacheValid() const {
    // A zero last_refresh_ means no successful rebuild has completed. This
    // distinguishes an uninitialized cache from a successfully cached empty
    // result without changing SchemaManager's object layout.
    if (last_refresh_ == std::chrono::system_clock::time_point{}) {
        return false;
    }

    auto now = std::chrono::system_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_refresh_);

    std::lock_guard<std::mutex> lock(mutation_mutex_);
    if (adaptive_ttl_enabled_) {
        return elapsed < computeAdaptiveTTL();
    }

    return elapsed < cache_ttl_;
}

/**
 * @brief Build Cache.
 * @details Calls: spdlog::debug(), std::chrono::steady_clock::now(), clear(), discoverTableNames(), determineTableType(), discoverProperties(), discoverIndexes(), std::getenv().
 */
void SchemaManager::buildCache() {
    spdlog::debug("SchemaManager: Building cache...");
    
    auto start = std::chrono::steady_clock::now();

    // Storage is authoritative for custom descriptors. Reload on every rebuild
    // so separate managers converge on the next TTL expiry or explicit refresh.
    if (!loadCustomSchemas()) {
        spdlog::warn("SchemaManager: Keeping the previous cache after schema reload failure");
        return;
    }

    // Clear existing cache
    table_cache_.clear();
    rel_cache_.clear();
    
    // Discover all tables
    auto table_names = discoverTableNames();
    
    // Build schema for each discovered table
    for (const auto& table_name : table_names) {
        TableSchema schema;
        schema.name = table_name;
        schema.type = determineTableType(table_name);
        schema.properties = discoverProperties(table_name);
        schema.indexes = discoverIndexes(table_name);

        // Optional fallback probing is disabled by default because some builds
        // may expose unsafe index-manager states for arbitrary discovered keys.
        // Re-enable only for controlled diagnostics via env toggle.
        const bool enable_fallback_index_probe = [] {
            const char* raw = std::getenv("THEMIS_SCHEMA_INDEX_FALLBACK_PROBE");
            return raw != nullptr && std::string_view(raw) == "1";
        }();
        if (schema.indexes.empty() && index_mgr_ && enable_fallback_index_probe) {
            std::set<std::string> seen;
            auto add_index = [&](const std::string& col, const std::string& type, bool unique) {
                const std::string key = type + ":" + col;
                if (!seen.insert(key).second) {
                    return;
                }
                IndexInfo idx;
                idx.name = col;
                idx.type = type;
                idx.unique = unique;
                idx.columns.push_back(col);
                schema.indexes.push_back(std::move(idx));
            };

            for (const auto& prop : schema.properties) {
                const std::string& col = prop.name;
                if (col.empty()) {
                    continue;
                }

                if (index_mgr_->hasIndex(table_name, col)) {
                    add_index(col, "regular", false);
                }
                if (index_mgr_->hasRangeIndex(table_name, col)) {
                    add_index(col, "range", false);
                }
                if (index_mgr_->hasSparseIndex(table_name, col)) {
                    add_index(col, "sparse", false);
                }
                if (index_mgr_->hasGeoIndex(table_name, col)) {
                    add_index(col, "geo", false);
                }
                if (index_mgr_->hasTTLIndex(table_name, col)) {
                    add_index(col, "ttl", false);
                }
                if (index_mgr_->hasFulltextIndex(table_name, col)) {
                    add_index(col, "fulltext", false);
                }
                if (index_mgr_->hasPartialIndex(table_name, col)) {
                    add_index(col, "partial", false);
                }
            }
        }

        for (const auto& idx : schema.indexes) {
            for (const auto& col : idx.columns) {
                auto it = std::find_if(schema.properties.begin(), schema.properties.end(),
                                       [&](const PropertyInfo& prop) {
                                           return prop.name == col;
                                       });
                if (it != schema.properties.end()) {
                    it->indexed = true;
                    it->index_type = idx.type;
                }
            }
        }

        schema.estimated_row_count = estimateRowCount(table_name);
        
        table_cache_[table_name] = schema;
        
        // If it's an edge table, also add to relationships
        if (schema.type == "graph_edge") {
            RelationshipSchema rel;
            rel.name = table_name;
            rel.from_table = "node";  // Default - could be enhanced
            rel.to_table = "node";
            rel.properties = schema.properties;
            
            rel_cache_[table_name] = rel;
        }
    }
    
    // Merge custom schemas (override discovered schemas)
    for (const auto& [table_name, custom_schema] : custom_schemas_) {
        table_cache_[table_name] = custom_schema;
        
        // Also add to relationships if it's an edge type
        if (custom_schema.type == "graph_edge") {
            RelationshipSchema rel;
            rel.name = table_name;
            rel.from_table = "node";
            rel.to_table = "node";
            rel.properties = custom_schema.properties;
            
            rel_cache_[table_name] = rel;
        }
    }
    
    last_refresh_ = std::chrono::system_clock::now();
    
    auto end = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    spdlog::info("SchemaManager: Cache built in {}ms - {} tables ({} custom), {} relationships",
                 duration.count(),table_cache_.size(),custom_schemas_.size(),rel_cache_.size());
}

/**
 * @brief ============================================================================ Schema Management API (PUT/PATCH) ============================================================================
 * @param[in] table_name Name of the table.
 * @param[in] schema Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: setTableSchemaWithResult(), succeeded().
 */

bool SchemaManager::setTableSchema(std::string_view table_name, const TableSchema& schema) {
    return setTableSchemaWithResult(table_name, schema).succeeded();
}

SchemaManager::SchemaMutationResult SchemaManager::setTableSchemaWithResult(
    std::string_view table_name,
    const TableSchema& schema) {
    // Validate schema
    std::string validation_error = validateSchema(schema);
    if (!validation_error.empty()) {
        spdlog::error("SchemaManager: Invalid schema for table '{}': {}", 
                      table_name, validation_error);
        return {SchemaMutationError::invalid_input, std::move(validation_error)};
    }
    if (schema.name != table_name) {
        spdlog::error("SchemaManager: Schema name '{}' does not match table key '{}'",
                      schema.name, table_name);
        return {SchemaMutationError::invalid_input,
                "Schema name does not match table key"};
    }

    std::unique_lock<std::shared_mutex> lock(cache_mutex_);
    const std::string key = "config:schema:" + std::string(table_name);
    auto transaction = db_.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return {SchemaMutationError::storage_failure,
                "Failed to lock schema for persistence"};
    }
    try {
        const std::string value = schema.toJSON().dump();
        if (!transaction->put(
                key, std::vector<uint8_t>(value.begin(), value.end()))) {
            transaction->rollback();
            return {SchemaMutationError::storage_failure,
                    "Failed to persist schema"};
        }
    } catch (const std::exception& e) {
        transaction->rollback();
        spdlog::error("SchemaManager: Failed to encode schema for '{}': {}",
                      table_name, e.what());
        return {SchemaMutationError::storage_failure,
                "Failed to encode schema"};
    }
    // Persistence is the acknowledgement boundary. Publish the override only
    // after the durable record is accepted.
    if (transaction->commitWithOutcome() !=
        RocksDBWrapper::CommitOutcome::Committed) {
        transaction->rollback();
        return {SchemaMutationError::storage_failure,
                "Failed to commit schema"};
    }
    custom_schemas_[std::string(table_name)] = schema;
    
    // Also update the cache so it's immediately available
    table_cache_[std::string(table_name)] = schema;
    publishRelationLocked(rel_cache_, table_name, schema);
    lock.unlock();
    
    spdlog::info("SchemaManager: Stored custom schema for table '{}'", table_name);
    notifySchemaChange(table_name, "schema_created");
    return {};
}

/**
 * @brief Patch Table Schema.
 * @param[in] table_name Name of the table.
 * @param[in] updates Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: patchTableSchemaWithResult(), succeeded().
 */
bool SchemaManager::patchTableSchema(std::string_view table_name, const json& updates) {
    return patchTableSchemaWithResult(table_name, updates).succeeded();
}

SchemaManager::SchemaMutationResult SchemaManager::patchTableSchemaWithResult(
    std::string_view table_name,
    const json& updates) {
    if (!updates.is_object()) {
        spdlog::warn("SchemaManager: Patch for table '{}' is not an object", table_name);
        return {SchemaMutationError::invalid_input,
                "Schema patch must be a JSON object"};
    }

    std::unique_lock<std::shared_mutex> lock(cache_mutex_);
    TableSchema candidate;
    const std::string key = "config:schema:" + std::string(table_name);
    auto transaction = db_.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        return {SchemaMutationError::storage_failure,
                "Failed to lock schema patch"};
    }

    const auto persisted_result = transaction->get(key);
    if (!persisted_result) {
        transaction->rollback();
        return {SchemaMutationError::storage_failure,
                "Failed to read schema for patch"};
    }
    const auto& persisted = persisted_result.value();
    if (persisted.has_value()) {
        try {
            const std::string schema_json(persisted->begin(), persisted->end());
            const json persisted_json = json::parse(schema_json);
            if (!hasValidPersistedSchemaShape(persisted_json)) {
                return {SchemaMutationError::invalid_input,
                        "Persisted schema has invalid JSON shape"};
            }
            candidate = parseTableSchema(persisted_json);
            const std::string persisted_error = validateSchema(candidate);
            if (candidate.name != table_name || !persisted_error.empty()) {
                return {SchemaMutationError::invalid_input,
                        "Persisted schema is invalid for table"};
            }
        } catch (const std::exception& e) {
            return {SchemaMutationError::invalid_input,
                    std::string("Failed to parse persisted schema: ") + e.what()};
        }
    } else {
        auto custom_it = custom_schemas_.find(std::string(table_name));
        if (custom_it == custom_schemas_.end()) {
            // Check if table exists in discovered schemas.
            auto cache_it = table_cache_.find(std::string(table_name));
            if (cache_it == table_cache_.end()) {
                spdlog::warn("SchemaManager: Table '{}' not found for patch", table_name);
                return {SchemaMutationError::table_not_found,
                        "Table not found for schema patch"};
            }
            candidate = cache_it->second;
        } else {
            candidate = custom_it->second;
        }
    }

    auto& schema = candidate;
    
    // Apply updates. Wrong JSON kinds are rejected rather than silently ignored.
    if (updates.contains("type") && !updates["type"].is_string()) {
        return {SchemaMutationError::invalid_input,
                "Schema type must be a string"};
    }
    if (updates.contains("properties") && !updates["properties"].is_array()) {
        return {SchemaMutationError::invalid_input,
                "Schema properties must be an array"};
    }
    if (updates.contains("indexes") && !updates["indexes"].is_array()) {
        return {SchemaMutationError::invalid_input,
                "Schema indexes must be an array"};
    }
    if (updates.contains("type")) {
        schema.type = updates["type"].get<std::string>();
    }
    
    if (updates.contains("properties")) {
        // Merge or replace properties
        std::map<std::string, PropertyInfo> prop_map = {};

        for (const auto& prop : schema.properties) {
            prop_map[prop.name] = prop;
        }
        
        for (const auto& upd_prop : updates["properties"]) {
            if (!upd_prop.is_object() || !upd_prop.contains("name") ||
                !upd_prop["name"].is_string()) {
                spdlog::warn("SchemaManager: Patch property is missing a string name for '{}'",
                             table_name);
                return {SchemaMutationError::invalid_input,
                        "Each patched property must have a string name"};
            }
            
            std::string prop_name = upd_prop["name"].get<std::string>();
            PropertyInfo& info = prop_map[prop_name];
            info.name = prop_name;
            
            if (upd_prop.contains("type")) {
                if (!upd_prop["type"].is_string()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched property type must be a string"};
                }
                info.type = upd_prop["type"].get<std::string>();
            }
            if (upd_prop.contains("indexed")) {
                if (!upd_prop["indexed"].is_boolean()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched property indexed value must be a boolean"};
                }
                info.indexed = upd_prop["indexed"].get<bool>();
            }
            if (upd_prop.contains("nullable")) {
                if (!upd_prop["nullable"].is_boolean()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched property nullable value must be a boolean"};
                }
                info.nullable = upd_prop["nullable"].get<bool>();
            }
            if (upd_prop.contains("index_type")) {
                if (!upd_prop["index_type"].is_string()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched property index_type must be a string"};
                }
                info.index_type = upd_prop["index_type"].get<std::string>();
            }
        }
        
        schema.properties.clear();
        for (const auto& [name, prop] : prop_map) {
            schema.properties.push_back(prop);
        }
    }
    
    if (updates.contains("indexes")) {
        // Similar merge logic for indexes
        std::map<std::string, IndexInfo> idx_map = {};

        for (const auto& idx : schema.indexes) {
            idx_map[idx.name] = idx;
        }
        
        for (const auto& upd_idx : updates["indexes"]) {
            if (!upd_idx.is_object() || !upd_idx.contains("name") ||
                !upd_idx["name"].is_string()) {
                spdlog::warn("SchemaManager: Patch index is missing a string name for '{}'",
                             table_name);
                return {SchemaMutationError::invalid_input,
                        "Each patched index must have a string name"};
            }
            
            std::string idx_name = upd_idx["name"].get<std::string>();
            IndexInfo& info = idx_map[idx_name];
            info.name = idx_name;
            
            if (upd_idx.contains("type")) {
                if (!upd_idx["type"].is_string()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched index type must be a string"};
                }
                info.type = upd_idx["type"].get<std::string>();
            }
            if (upd_idx.contains("unique")) {
                if (!upd_idx["unique"].is_boolean()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched index unique value must be a boolean"};
                }
                info.unique = upd_idx["unique"].get<bool>();
            }
            if (upd_idx.contains("columns")) {
                if (!upd_idx["columns"].is_array()) {
                    return {SchemaMutationError::invalid_input,
                            "Patched index columns must be an array"};
                }
                info.columns.clear();
                for (const auto& col : upd_idx["columns"]) {
                    if (!col.is_string()) {
                        return {SchemaMutationError::invalid_input,
                                "Patched index columns must contain only strings"};
                    }
                    info.columns.push_back(col.get<std::string>());
                }
            }
        }
        
        schema.indexes.clear();
        for (const auto& [name, idx] : idx_map) {
            schema.indexes.push_back(idx);
        }
    }
    
    // Validate updated schema
    std::string validation_error = validateSchema(schema);
    if (!validation_error.empty()) {
        spdlog::error("SchemaManager: Invalid patched schema for table '{}': {}", 
                      table_name, validation_error);
        return {SchemaMutationError::invalid_input, std::move(validation_error)};
    }

    try {
        const std::string value = schema.toJSON().dump();
        if (!transaction->put(
                key, std::vector<uint8_t>(value.begin(), value.end()))) {
            transaction->rollback();
            return {SchemaMutationError::storage_failure,
                    "Failed to persist schema patch"};
        }
    } catch (const std::exception& e) {
        transaction->rollback();
        spdlog::error("SchemaManager: Failed to encode patched schema for '{}': {}",
                      table_name, e.what());
        return {SchemaMutationError::storage_failure,
                "Failed to encode schema patch"};
    }
    if (transaction->commitWithOutcome() !=
        RocksDBWrapper::CommitOutcome::Committed) {
        transaction->rollback();
        return {SchemaMutationError::storage_failure,
                "Failed to commit schema patch"};
    }

    custom_schemas_[std::string(table_name)] = schema;
    table_cache_[std::string(table_name)] = schema;
    publishRelationLocked(rel_cache_, table_name, schema);
    lock.unlock();
    
    spdlog::info("SchemaManager: Patched schema for table '{}'", table_name);
    notifySchemaChange(table_name, "schema_updated");
    return {};
}

/**
 * @brief Delete Table Schema.
 * @param[in] table_name Name of the table.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), std::string(), end(), spdlog::debug(), erase(), del(), spdlog::warn().
 */
bool SchemaManager::deleteTableSchema(std::string_view table_name) {
    std::unique_lock<std::shared_mutex> lock(cache_mutex_);
    // Storage deletion is the acknowledgement boundary. Use a synchronous WAL
    // so an acknowledged deletion remains recoverable after abrupt process exit.
    // Keep the live override intact if it cannot be removed.
    std::string key = "config:schema:" + std::string(table_name);
    auto transaction = db_.beginDurableTransaction();
    if (!transaction || !transaction->isActive() ||
        !transaction->getForUpdate(key)) {
        if (transaction) {
            transaction->rollback();
        }
        spdlog::warn("SchemaManager: Failed to lock schema deletion for table '{}'", table_name);
        return false;
    }
    const auto persisted = transaction->get(key);
    if (!persisted || !persisted.value().has_value()) {
        transaction->rollback();
        spdlog::warn("SchemaManager: Persisted schema missing during deletion for table '{}'",
                     table_name);
        return false;
    }
    if (!transaction->del(key)) {
        transaction->rollback();
        spdlog::warn("SchemaManager: Failed to delete schema from storage for table '{}'",
                     table_name);
        return false;
    }
    if (transaction->commitWithOutcome() !=
        RocksDBWrapper::CommitOutcome::Committed) {
        transaction->rollback();
        spdlog::warn("SchemaManager: Failed to commit schema deletion for table '{}'", table_name);
        return false;
    }

    custom_schemas_.erase(std::string(table_name));
    
    // Rebuild cache to reflect discovered schema (if any)
    buildCache();
    lock.unlock();
    
    spdlog::info("SchemaManager: Deleted custom schema for table '{}'", table_name);
    notifySchemaChange(table_name, "schema_deleted");
    return true;
}

std::string SchemaManager::validateSchema(const TableSchema& schema) const {
    // Check required fields
    if (schema.name.empty()) {
        return "Table name is required";
    }
    
    // Validate table name (alphanumeric, underscores, hyphens only)
    for (char c : schema.name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
            return "Table name contains invalid characters (use alphanumeric, _, -)";
        }
    }
    
    // Validate type
    static const std::set<std::string> valid_types = {
        "relational", "document", "graph_node", "graph_edge", "vector"
    };
    if (valid_types.find(schema.type) == valid_types.end()) {
        return "Invalid table type (must be: relational, document, graph_node, graph_edge, or vector)";
    }
    
    // Validate properties
    std::set<std::string> prop_names = {};

    for (const auto& prop : schema.properties) {
        if (prop.name.empty()) {
            return "Property name cannot be empty";
        }
        
        // Check for duplicate property names
        if (prop_names.count(prop.name) > 0) {
            return "Duplicate property name: " + prop.name;
        }
        prop_names.insert(prop.name);
        
        // Validate property type
        static const std::set<std::string> valid_prop_types = {
            "string", "integer", "double", "boolean", "vector", "binary", "null"
        };
        if (valid_prop_types.find(prop.type) == valid_prop_types.end()) {
            return "Invalid property type for '" + prop.name + "' (must be: string, integer, double, boolean, vector, binary, or null)";
        }
        
        // Validate index_type if present
        if (!prop.index_type.empty()) {
            static const std::set<std::string> valid_index_types = {
                "regular", "range", "sparse", "geo", "ttl", "fulltext"
            };
            if (valid_index_types.find(prop.index_type) == valid_index_types.end()) {
                return "Invalid index_type for '" + prop.name + "'";
            }
        }
    }
    
    // Validate indexes
    std::set<std::string> idx_names = {};

    for (const auto& idx : schema.indexes) {
        if (idx.name.empty()) {
            return "Index name cannot be empty";
        }
        
        // Check for duplicate index names
        if (idx_names.count(idx.name) > 0) {
            return "Duplicate index name: " + idx.name;
        }
        idx_names.insert(idx.name);
        
        // Validate index type
        static const std::set<std::string> valid_idx_types = {
            "regular", "range", "sparse", "geo", "ttl", "fulltext", "composite"
        };
        if (valid_idx_types.find(idx.type) == valid_idx_types.end()) {
            return "Invalid index type for '" + idx.name + "'";
        }
        
        // Validate columns exist
        if (idx.columns.empty()) {
            return "Index '" + idx.name + "' must have at least one column";
        }
        
        for (const auto& col : idx.columns) {
            if (prop_names.find(col) == prop_names.end()) {
                return "Index '" + idx.name + "' references non-existent property: " + col;
            }
        }
    }
    
    return "";  // Valid
}

/**
 * @brief Parse Table Schema.
 * @param[in] j Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: contains(), is_string(), is_array(), is_boolean(), push_back(), is_number().
 */
SchemaManager::TableSchema SchemaManager::parseTableSchema(const json& j) {
    TableSchema schema = {};
    
    if (!j.contains("name") || !j["name"].is_string()) {
        throw std::runtime_error("Schema must contain 'name' field");
    }
    schema.name = j["name"].get<std::string>();
    
    if (j.contains("type") && j["type"].is_string()) {
        schema.type = j["type"].get<std::string>();
    } else {
        schema.type = "relational";  // Default
    }
    
    if (j.contains("properties") && j["properties"].is_array()) {
        for (const auto& prop_json : j["properties"]) {
            PropertyInfo prop = {};
            
            if (!prop_json.contains("name") || !prop_json["name"].is_string()) {
                throw std::runtime_error("Property must have 'name' field");
            }
            prop.name = prop_json["name"].get<std::string>();
            
            if (prop_json.contains("type") && prop_json["type"].is_string()) {
                prop.type = prop_json["type"].get<std::string>();
            } else {
                prop.type = "string";  // Default
            }
            
            if (prop_json.contains("indexed") && prop_json["indexed"].is_boolean()) {
                prop.indexed = prop_json["indexed"].get<bool>();
            }
            
            if (prop_json.contains("nullable") && prop_json["nullable"].is_boolean()) {
                prop.nullable = prop_json["nullable"].get<bool>();
            }
            
            if (prop_json.contains("index_type") && prop_json["index_type"].is_string()) {
                prop.index_type = prop_json["index_type"].get<std::string>();
            }
            
            schema.properties.push_back(prop);
        }
    }
    
    if (j.contains("indexes") && j["indexes"].is_array()) {
        for (const auto& idx_json : j["indexes"]) {
            IndexInfo idx = {};
            
            if (!idx_json.contains("name") || !idx_json["name"].is_string()) {
                throw std::runtime_error("Index must have 'name' field");
            }
            idx.name = idx_json["name"].get<std::string>();
            
            if (idx_json.contains("type") && idx_json["type"].is_string()) {
                idx.type = idx_json["type"].get<std::string>();
            } else {
                idx.type = "regular";  // Default
            }
            
            if (idx_json.contains("unique") && idx_json["unique"].is_boolean()) {
                idx.unique = idx_json["unique"].get<bool>();
            }
            
            if (idx_json.contains("columns") && idx_json["columns"].is_array()) {
                for (const auto& col : idx_json["columns"]) {
                    if (col.is_string()) {
                        idx.columns.push_back(col.get<std::string>());
                    }
                }
            } else {
                // Default: use index name as column
                idx.columns.push_back(idx.name);
            }
            
            schema.indexes.push_back(idx);
        }
    }
    
    if (j.contains("estimated_row_count") && j["estimated_row_count"].is_number()) {
        schema.estimated_row_count = j["estimated_row_count"].get<size_t>();
    }
    
    return schema;
}

// ============================================================================
// Internal Helper Methods
// ============================================================================

/**
 * @brief Load Custom Schemas.
 * @details Calls: newIterator(), spdlog::warn(), std::move(), value(), Seek(), Valid(), key(), ToString().
 */
bool SchemaManager::loadCustomSchemas() {
    try {
        // Scan RocksDB for config:schema:* keys
        auto it_result = db_.newIterator();
        if (!it_result) {
            spdlog::warn("SchemaManager: Failed to create iterator for loading schemas");
            return false;
        }
        auto it = std::move(it_result.value());
        std::map<std::string, TableSchema> loaded_schemas;
        
        std::string prefix = "config:schema:";
        it->Seek(prefix);
        
        int loaded = 0;
        while (it->Valid()) {
            std::string key = it->key().ToString();
            
            if (key.find(prefix) != 0) {
                break;  // No more schema configs
            }
            
            // Extract table name
            std::string table_name = key.substr(prefix.length());
            
            // Parse schema JSON
            try {
                const auto value = it->value();
                std::string schema_json(value.data(), value.data() + value.size() );
                json j = json::parse(schema_json);
                if (!hasValidPersistedSchemaShape(j)) {
                    spdlog::warn(
                        "SchemaManager: Ignoring custom schema for '{}': invalid JSON shape",
                        table_name);
                    it->Next();
                    continue;
                }
                TableSchema schema = parseTableSchema(j);

                if (table_name.empty() || schema.name != table_name) {
                    spdlog::warn(
                        "SchemaManager: Ignoring custom schema for '{}': key/name mismatch",
                        table_name);
                    it->Next();
                    continue;
                }

                const std::string validation_error = validateSchema(schema);
                if (!validation_error.empty()) {
                    spdlog::warn(
                        "SchemaManager: Ignoring invalid custom schema for '{}': {}",
                        table_name, validation_error);
                    it->Next();
                    continue;
                }

                loaded_schemas[table_name] = std::move(schema);
                loaded++;
                
            } catch (const std::exception& e) {
                spdlog::warn("SchemaManager: Failed to parse custom schema for '{}': {}", 
                            table_name, e.what());
            }
            
            it->Next();
        }

        const auto iterator_status = it->status();
        if (!iterator_status.ok()) {
            spdlog::warn("SchemaManager: Failed while loading schemas: {}",
                         iterator_status.ToString());
            return false;
        }

        custom_schemas_.swap(loaded_schemas);
        if (loaded > 0) {
            spdlog::info("SchemaManager: Loaded {} custom schemas", loaded);
        }
        return true;
    } catch (const std::exception& e) {
        spdlog::error("SchemaManager: Exception loading custom schemas: {}", e.what());
        return false;
    }
}

} // namespace themis
