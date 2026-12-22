/**
 * @file index_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/index_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/adaptive_index.h"
#include "server/auth_middleware.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/input_validator.h"
#include <sstream>
#include <string_view>
#include <unordered_set>

using json = nlohmann::json;

namespace themis {
namespace server {

namespace {
[[nodiscard]] bool validateIdentifier(
    std::string_view value,
    std::string& error
) {
    utils::InputValidator validator;
    if (value.empty() ||
        value.find(':') != std::string_view::npos ||
        !validator.validateStringLength(std::string(value), 256) ||
        !validator.validatePathSegment(std::string(value))) {
        error = "Identifiers must use only alphanumeric, underscore, and hyphen "
                "characters and be at most 256 bytes";
        return false;
    }
    return true;
}

http::status managerFailureStatus(
    SecondaryIndexManager::Status::Outcome outcome
) {
    switch (outcome) {
        case SecondaryIndexManager::Status::Outcome::Success:
            return http::status::ok;
        case SecondaryIndexManager::Status::Outcome::InProgress:
            return http::status::conflict;
        case SecondaryIndexManager::Status::Outcome::Unsupported:
            return http::status::not_implemented;
        case SecondaryIndexManager::Status::Outcome::Failure:
            return http::status::service_unavailable;
    }
    return http::status::service_unavailable;
}
} // namespace

IndexApiHandler::IndexApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<AdaptiveIndexManager> adaptive_index,
    std::shared_ptr<AuthMiddleware> auth
)
    : storage_(std::move(storage))
    , secondary_index_(std::move(secondary_index))
    , adaptive_index_(std::move(adaptive_index))
    , auth_(std::move(auth))
{
}

/**
 * @brief Handle Create.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), validateStringLength(), validatePathSegment(), THEMIS_ERROR(), createRangeIndex().
 */
http::response<http::string_body> IndexApiHandler::handleCreate(
    const http::request<http::string_body>& req
) {
    try {
        auto body = json::parse(req.body());
        if (!secondary_index_) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Secondary index service is unavailable", req);
        }
        if (!body.contains("table") || !body["table"].is_string()) {
            return makeErrorResponse(http::status::bad_request, "Missing 'table'", req);
        }
        std::string table = body["table"].get<std::string>();
        
        std::string identifier_error;
        if (!validateIdentifier(table, identifier_error)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid table: " + identifier_error, req);
        }

        if (body.contains("field")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'field' is not supported; use 'column' or 'columns'", req);
        }
        if (body.contains("unique") && !body["unique"].is_boolean()) {
            return makeErrorResponse(
                http::status::bad_request, "'unique' must be a boolean", req);
        }
        if (body.contains("type") && !body["type"].is_string()) {
            return makeErrorResponse(
                http::status::bad_request, "'type' must be a string", req);
        }
        const bool unique = body.value("unique", false);
        const std::string type = body.value(
            "type", body.contains("columns") ? "composite" : "regular");
        const std::unordered_set<std::string> supported_types = {
            "regular", "hash", "range", "sparse", "geo", "ttl",
            "fulltext", "partial", "composite"
        };
        if (!supported_types.contains(type)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Unsupported index type: " + type, req);
        }
        if (type != "regular" && type != "hash" &&
            type != "sparse" && type != "partial" &&
            type != "composite" && body.contains("unique")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'unique' is not supported for " + type + " indexes", req);
        }
        if (type != "ttl" && body.contains("ttl_seconds")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'ttl_seconds' is only valid for TTL indexes", req);
        }
        if (type != "partial" && body.contains("predicate")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'predicate' is only valid for partial indexes", req);
        }
        if (type != "fulltext" && body.contains("config")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'config' is only valid for full-text indexes", req);
        }

        if (type == "composite") {
            if (body.contains("column")) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "Composite indexes use 'columns', not 'column'", req);
            }
            if (!body.contains("columns") ||
                !body["columns"].is_array() ||
                body["columns"].size() < 2) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "'columns' must contain at least two strings", req);
            }
            std::vector<std::string> columns;
            std::unordered_set<std::string> seen_columns;
            for (const auto& value : body["columns"]) {
                if (!value.is_string()) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "'columns' must contain only strings", req);
                }
                auto column = value.get<std::string>();
                if (!validateIdentifier(column, identifier_error)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "Invalid column: " + identifier_error, req);
                }
                if (!seen_columns.insert(column).second) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "Composite 'columns' must not contain duplicates", req);
                }
                columns.push_back(std::move(column));
            }
            const auto status =
                secondary_index_->createCompositeIndex(table, columns, unique);
            if (!status.ok) {
                return makeErrorResponse(
                    managerFailureStatus(status.outcome), status.message, req);
            }
            const json response = {
                {"success", true}, {"table", table}, {"columns", columns},
                {"type", "composite"}, {"unique", unique}
            };
            return makeResponse(http::status::ok, response.dump(), req);
        }

        if (body.contains("columns")) {
            return makeErrorResponse(
                http::status::bad_request,
                type + " indexes use 'column', not 'columns'", req);
        }
        if (!body.contains("column") || !body["column"].is_string()) {
            return makeErrorResponse(
                http::status::bad_request,
                "Missing 'column' for " + type + " index", req);
        }
        auto column = body["column"].get<std::string>();
        if (!validateIdentifier(column, identifier_error)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid column: " + identifier_error, req);
        }

        SecondaryIndexManager::Status status;
        json response = {
            {"success", true}, {"table", table},
            {"column", column}, {"type", type}
        };
        if (type == "regular" || type == "hash") {
            status = secondary_index_->createIndex(table, column, unique);
            response["unique"] = unique;
        } else if (type == "range") {
            status = secondary_index_->createRangeIndex(table, column);
        } else if (type == "sparse") {
            status = secondary_index_->createSparseIndex(table, column, unique);
            response["unique"] = unique;
        } else if (type == "geo") {
            status = secondary_index_->createGeoIndex(table, column);
        } else if (type == "ttl") {
            if (!body.contains("ttl_seconds") ||
                !body["ttl_seconds"].is_number_integer() ||
                body["ttl_seconds"].get<int64_t>() <= 0) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "TTL indexes require positive integer 'ttl_seconds'", req);
            }
            const auto ttl_seconds = body["ttl_seconds"].get<int64_t>();
            status = secondary_index_->createTTLIndex(
                table, column, ttl_seconds);
            response["ttl_seconds"] = ttl_seconds;
        } else if (type == "partial") {
            if (!body.contains("predicate") ||
                !body["predicate"].is_string() ||
                body["predicate"].get<std::string>().empty()) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "Partial indexes require non-empty string 'predicate'", req);
            }
            const auto predicate = body["predicate"].get<std::string>();
            status = secondary_index_->createPartialIndex(
                table, column, predicate, unique);
            response["predicate"] = predicate;
            response["unique"] = unique;
        } else if (type == "fulltext") {
            SecondaryIndexManager::FulltextConfig config;
            if (body.contains("config") && !body["config"].is_object()) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "'config' must be an object for full-text indexes", req);
            }
            if (body.contains("config")) {
                const auto config_object = body["config"];
                config.stemming_enabled =
                    config_object.value("stemming_enabled", false);
                config.language = config_object.value("language", "none");
                config.stopwords_enabled =
                    config_object.value("stopwords_enabled", false);
                config.normalize_umlauts =
                    config_object.value("normalize_umlauts", false);
                if (config_object.contains("stopwords")) {
                    if (!config_object["stopwords"].is_array()) {
                        return makeErrorResponse(
                            http::status::bad_request,
                            "'config.stopwords' must be an array", req);
                    }
                    for (const auto& stopword : config_object["stopwords"]) {
                        if (!stopword.is_string()) {
                            return makeErrorResponse(
                                http::status::bad_request,
                                "'config.stopwords' must contain only strings",
                                req);
                        }
                        config.stopwords.push_back(
                            stopword.get<std::string>());
                    }
                }
            }
            status = secondary_index_->createFulltextIndex(
                table, column, config);
            response["config"] = {
                {"stemming_enabled", config.stemming_enabled},
                {"language", config.language},
                {"stopwords_enabled", config.stopwords_enabled},
                {"stopwords", config.stopwords},
                {"normalize_umlauts", config.normalize_umlauts}
            };
        }
        if (!status.ok) {
            return makeErrorResponse(
                managerFailureStatus(status.outcome), status.message, req);
        }
        return makeResponse(http::status::ok, response.dump(), req);
    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Drop.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), validateStringLength(), validatePathSegment(), THEMIS_ERROR(), is_string().
 */
http::response<http::string_body> IndexApiHandler::handleDrop(
    const http::request<http::string_body>& req
) {
    try {
        auto body = json::parse(req.body());
        if (!secondary_index_) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Secondary index service is unavailable", req);
        }
        if (!body.contains("table") || !body["table"].is_string()) {
            return makeErrorResponse(
                http::status::bad_request, "Missing 'table'", req);
        }
        std::string table = body["table"].get<std::string>();
        
        std::string identifier_error;
        if (!validateIdentifier(table, identifier_error)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid table: " + identifier_error, req);
        }
        if (body.contains("field")) {
            return makeErrorResponse(
                http::status::bad_request,
                "'field' is not supported; use 'column' or 'columns'", req);
        }
        if (body.contains("type") && !body["type"].is_string()) {
            return makeErrorResponse(
                http::status::bad_request, "'type' must be a string", req);
        }
        const auto type = body.value(
            "type", body.contains("columns") ? "composite" : "regular");
        const std::unordered_set<std::string> supported_types = {
            "regular", "hash", "range", "sparse", "geo",
            "ttl", "fulltext", "partial", "composite"
        };
        if (!supported_types.contains(type)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Unsupported index type: " + type, req);
        }
        SecondaryIndexManager::Status status;
        json response = {
            {"success", true}, {"table", table}, {"type", type}
        };
        if (type == "composite") {
            if (body.contains("column")) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "Composite index drops use 'columns', not 'column'", req);
            }
            if (!body.contains("columns") ||
                !body["columns"].is_array() ||
                body["columns"].size() < 2) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "Composite drop requires at least two 'columns'",
                    req);
            }
            std::vector<std::string> columns;
            std::unordered_set<std::string> seen_columns;
            for (const auto& value : body["columns"]) {
                if (!value.is_string()) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "'columns' must contain only strings", req);
                }
                auto column = value.get<std::string>();
                if (!validateIdentifier(column, identifier_error)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "Invalid column: " + identifier_error, req);
                }
                if (!seen_columns.insert(column).second) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "Composite 'columns' must not contain duplicates", req);
                }
                columns.push_back(std::move(column));
            }
            status = secondary_index_->dropCompositeIndex(table, columns);
            response["columns"] = columns;
        } else {
            if (body.contains("columns")) {
                return makeErrorResponse(
                    http::status::bad_request,
                    type + " index drops use 'column', not 'columns'", req);
            }
            if (!body.contains("column") || !body["column"].is_string()) {
                return makeErrorResponse(
                    http::status::bad_request, "Missing 'column'", req);
            }
            auto column = body["column"].get<std::string>();
            if (!validateIdentifier(column, identifier_error)) {
                return makeErrorResponse(
                    http::status::bad_request,
                    "Invalid column: " + identifier_error, req);
            }
            response["column"] = column;
            if (type == "regular" || type == "hash") {
                status = secondary_index_->dropIndex(table, column);
            } else if (type == "range") {
                status = secondary_index_->dropRangeIndex(table, column);
            } else if (type == "sparse") {
                status = secondary_index_->dropSparseIndex(table, column);
            } else if (type == "geo") {
                status = secondary_index_->dropGeoIndex(table, column);
            } else if (type == "ttl") {
                status = secondary_index_->dropTTLIndex(table, column);
            } else if (type == "fulltext") {
                status = secondary_index_->dropFulltextIndex(table, column);
            } else {
                status = secondary_index_->dropPartialIndex(table, column);
            }
        }

        if (!status.ok) {
            return makeErrorResponse(
                managerFailureStatus(status.outcome), status.message, req);
        }
        return makeResponse(http::status::ok, response.dump(), req);
    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Stats.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: body(), empty(), json::parse(), contains(), std::string(), target(), find(), substr().
 */
http::response<http::string_body> IndexApiHandler::handleStats(
    const http::request<http::string_body>& req
) {
    try {
        std::string table = {};
        std::string column = {};

        // Try parsing JSON body first
        if (!req.body().empty()) {
            json body = json::parse(req.body());
            if (body.contains("table")) {
                table = body["table"];
            }
            if (body.contains("column")) {
                column = body["column"];
            }
        }

        // If no JSON, try query parameters from target
        if (table.empty()) {
            std::string target = std::string(req.target());
            size_t query_start = target.find('?');
            if (query_start != std::string::npos) {
                std::string query = target.substr(query_start + 1);
                // Simple query parser: table=X&column=Y
                size_t pos = 0;
                while (pos < query.size()) {
                    size_t eq = query.find('=', pos);
                    if (eq == std::string::npos) {
                      break;
                    }
                    size_t amp = query.find('&', eq);
                    if (amp == std::string::npos) {
                      amp = query.size();
                    }
                    
                    std::string key = query.substr(pos, eq - pos);
                    std::string value = query.substr(eq + 1, amp - eq - 1);
                    
                    if (key == "table") {
                      table = value;
                    }
                    else if (key == "column") column = value;
                    
                    pos = amp + 1;
                }
            }
        }

        if (table.empty()) {
            return makeErrorResponse(http::status::bad_request, "Missing 'table' parameter", req);
        }
        
        // QW-46 Guard: Fail-closed collection name validation
        {
            utils::InputValidator validator;
            if (!validator.validateStringLength(table, 256) || !validator.validatePathSegment(table)) {
                THEMIS_ERROR("QW-46 Guard: Invalid table name in handleStats; only alphanumeric, underscore, and hyphen allowed");
                return makeErrorResponse(http::status::bad_request,
                    "Invalid table name: only alphanumeric, underscore, and hyphen allowed; max 256 characters", req);
            }
        }

        // If column specified, get single index stats
        if (!column.empty()) {
            auto stats = secondary_index_->getIndexStats(table, column);
            json resp = {
                {"type", stats.type},
                {"table", stats.table},
                {"column", stats.column},
                {"entry_count", stats.entry_count},
                {"estimated_size_bytes", stats.estimated_size_bytes},
                {"unique", stats.unique}
            };
            if (!stats.additional_info.empty()) {
                resp["additional_info"] = stats.additional_info;
            }
            return makeResponse(http::status::ok, resp.dump(), req);
        } else {
            // Get all index stats for table
            auto all_stats = secondary_index_->getAllIndexStats(table);
            json resp = json::array();
            for (const auto& stats : all_stats) {
                json stat_obj = {
                    {"type", stats.type},
                    {"table", stats.table},
                    {"column", stats.column},
                    {"entry_count", stats.entry_count},
                    {"estimated_size_bytes", stats.estimated_size_bytes},
                    {"unique", stats.unique}
                };
                if (!stats.additional_info.empty()) {
                    stat_obj["additional_info"] = stats.additional_info;
                }
                resp.push_back(stat_obj);
            }
            return makeResponse(http::status::ok, resp.dump(), req);
        }
    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Rebuild.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), value(), rebuildIndexOnline(), getIndexStats().
 */
http::response<http::string_body> IndexApiHandler::handleRebuild(
    const http::request<http::string_body>& req
) {
    try {
        json body = json::parse(req.body());
        
        if (!body.contains("table") || !body.contains("column")) {
            return makeErrorResponse(http::status::bad_request, "Missing 'table' or 'column'", req);
        }

        std::string table = body["table"];
        std::string column = body["column"];

        // Always use the atomic, status-bearing rebuild path. The accepted
        // legacy `online` field can no longer select the success-shaped,
        // void-returning implementation.
        const uint32_t throttle_us = body.value("throttle_us", 0U);
        const auto rebuild = secondary_index_->rebuildIndexOnline(
            table, column, throttle_us);
        json outcome_body = {
            {"success", false},
            {"table", table},
            {"column", column},
            {"online", true},
            {"message", rebuild.message}
        };
        switch (rebuild.outcome) {
        case SecondaryIndexManager::Status::Outcome::Success:
            break;
        case SecondaryIndexManager::Status::Outcome::InProgress:
            outcome_body["outcome"] = "in_progress";
            return makeResponse(
                http::status::conflict, outcome_body.dump(), req);
        case SecondaryIndexManager::Status::Outcome::Unsupported:
            outcome_body["outcome"] = "unsupported";
            return makeResponse(
                http::status::not_implemented, outcome_body.dump(), req);
        case SecondaryIndexManager::Status::Outcome::Failure:
            outcome_body["outcome"] = "failure";
            return makeResponse(
                http::status::internal_server_error, outcome_body.dump(), req);
        }

        // Get updated stats
        auto stats = secondary_index_->getIndexStats(table, column);
        
        json resp = {
            {"success", true},
            {"outcome", "success"},
            {"table", table},
            {"column", column},
            {"online", true},
            {"entry_count", stats.entry_count},
            {"estimated_size_bytes", stats.estimated_size_bytes}
        };
        return makeResponse(http::status::ok, resp.dump(), req);
    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Reindex.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), reindexTable(), getAllIndexStats(), size(), json::array().
 */
http::response<http::string_body> IndexApiHandler::handleReindex(
    const http::request<http::string_body>& req
) {
    try {
        json body = json::parse(req.body());
        
        if (!body.contains("table")) {
            return makeErrorResponse(http::status::bad_request, "Missing 'table'", req);
        }

        std::string table = body["table"];

        // Reindex the entire table
        secondary_index_->reindexTable(table);

        // Get all index stats
        auto all_stats = secondary_index_->getAllIndexStats(table);
        
        json resp = {
            {"success", true},
            {"table", table},
            {"indexes_rebuilt",all_stats.size()}
        };
        
        // Include stats for each index
        json stats_array = json::array();
        for (const auto& stats : all_stats) {
            stats_array.push_back({
                {"column", stats.column},
                {"type", stats.type},
                {"entry_count", stats.entry_count}
            });
        }
        resp["indexes"] = stats_array;
        
        return makeResponse(http::status::ok, resp.dump(), req);
    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Suggestions.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), std::string(), target(), find(), substr(), iss(), std::getline(), std::stod().
 */
http::response<http::string_body> IndexApiHandler::handleSuggestions(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("handleIndexSuggestions");
    
    try {
        auto target = std::string(req.target());
        
        // Parse query parameters
        std::string collection = {};
        double min_score = 0.5;
        size_t limit = 10;
        
        // Extract query params from URL
        auto query_pos = target.find('?');
        if (query_pos != std::string::npos) {
            std::string query_string = target.substr(query_pos + 1);
            std::istringstream iss(query_string);
            std::string param = {};
            
            while (std::getline(iss, param, '&')) {
                auto eq_pos = param.find('=');
                if (eq_pos != std::string::npos) {
                    std::string key = param.substr(0, eq_pos);
                    std::string value = param.substr(eq_pos + 1);
                    
                    if (key == "collection") {
                        collection = value;
                    } else if (key == "min_score") {
                        min_score = std::stod(value);
                    } else if (key == "limit") {
                        limit = std::stoull(value);
                    }
                }
            }
        }
        
        span.setAttribute("collection", collection);
        span.setAttribute("min_score", min_score);
        span.setAttribute("limit", static_cast<int64_t>(limit));
        
        auto suggestions = adaptive_index_->getSuggestions(collection, min_score, limit);
        
        json response = json::array();
        for (const auto& suggestion : suggestions) {
            response.push_back(suggestion.toJson());
        }
        
        span.setAttribute("suggestions.count", static_cast<int64_t>(suggestions.size()));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
        
    } catch (const std::exception& e) {
        span.setStatus(false, "error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Patterns.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), std::string(), target(), find(), substr(), setAttribute(), getPatterns(), json::array().
 */
http::response<http::string_body> IndexApiHandler::handlePatterns(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("handleIndexPatterns");
    
    try {
        auto target = std::string(req.target());
        
        // Parse collection from query params
        std::string collection = {};
        auto query_pos = target.find('?');
        if (query_pos != std::string::npos) {
            std::string query_string = target.substr(query_pos + 1);
            auto coll_pos = query_string.find("collection=");
            if (coll_pos != std::string::npos) {
                collection = query_string.substr(coll_pos + 11);
                auto amp_pos = collection.find('&');
                if (amp_pos != std::string::npos) {
                    collection = collection.substr(0, amp_pos);
                }
            }
        }
        
        span.setAttribute("collection", collection);
        
        auto patterns = adaptive_index_->getPatterns(collection);
        
        json response = json::array();
        for (const auto& pattern : patterns) {
            response.push_back(pattern.toJson());
        }
        
        span.setAttribute("patterns.count", static_cast<int64_t>(patterns.size()));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
        
    } catch (const std::exception& e) {
        span.setStatus(false, "error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Record Pattern.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), json::parse(), body(), value(), int64_t(), empty(), setStatus(), makeErrorResponse().
 */
http::response<http::string_body> IndexApiHandler::handleRecordPattern(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("handleIndexRecordPattern");
    
    try {
        json body = json::parse(req.body());
        
        std::string collection = body.value("collection", "");
        std::string field = body.value("field", "");
        std::string operation = body.value("operation", "eq");
        int64_t execution_time_ms = body.value("execution_time_ms", int64_t(0));
        
        // Validate required fields
        if (collection.empty() || field.empty()) {
            span.setStatus(false, "missing_fields");
            return makeErrorResponse(http::status::bad_request, 
                "Missing required fields: collection, field", req);
        }
        
        span.setAttribute("collection", collection);
        span.setAttribute("field", field);
        span.setAttribute("operation", operation);
        
        adaptive_index_->getPatternTracker()->recordPattern(
            collection, field, operation, execution_time_ms
        );
        
        json response = {
            {"status", "recorded"},
            {"collection", collection},
            {"field", field},
            {"operation", operation}
        };
        
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
        
    } catch (const json::exception& e) {
        span.setStatus(false, "json_error");
        return makeErrorResponse(http::status::bad_request, "JSON error: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        span.setStatus(false, "error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Clear Patterns.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), getPatternTracker(), size(), clear(), setAttribute(), setStatus(), makeResponse(), dump().
 */
http::response<http::string_body> IndexApiHandler::handleClearPatterns(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("handleIndexClearPatterns");
    
    try {
        size_t count_before = adaptive_index_->getPatternTracker()->size();
        
        adaptive_index_->getPatternTracker()->clear();
        
        json response = {
            {"status", "cleared"},
            {"patterns_removed", count_before}
        };
        
        span.setAttribute("patterns.removed", static_cast<int64_t>(count_before));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
        
    } catch (const std::exception& e) {
        span.setStatus(false, "error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> IndexApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    json error_body = {
        {"error", true},
        {"message", message},
        {"status_code", static_cast<int>(status)}
    };
    return makeResponse(status, error_body.dump(), req);
}

/**
 * @brief Make Response.
 * @param[in] status Input parameter.
 * @param[in] body Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: version(), set(), keep_alive(), body(), prepare_payload().
 */
http::response<http::string_body> IndexApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    res.prepare_payload();
    return res;
}

} // namespace server
} // namespace themis

