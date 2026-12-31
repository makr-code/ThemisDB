/**
 * @file query_engine.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Parallel Query Engine implementation

#define _USE_MATH_DEFINES
#include <atomic>
#include <charconv>
#include <cctype>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>
#include <variant>
#include "query/query_engine.h"
#include "query/query_optimizer.h"
#include "query/query_plan_visualizer.h"
#include "query/aql_parser.h"
#include "query/aql_translator.h"
#include "query/let_evaluator.h"
#include "query/cte_cache.h"
#include "index/secondary_index.h"
#include "index/index_manager.h"
#include "index/graph_index.h"
#include "index/spatial_index.h"
#include "index/vector_index.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/storage_engine.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "metadata/statistics_collector.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/simd_distance.h"
#include "utils/geo/ewkb.h"
#include "geo/spatial_backend.h"
#include "utils/error_registry.h"
#include <sstream>
#include <cmath>
#include <numbers>
#include <limits>
#include <exception>
#include "query/task_group_timeout.h"

#if defined(__has_include)
#if __has_include(<tbb/parallel_invoke.h>)
#define THEMIS_HAS_TBB 1
#include <tbb/parallel_invoke.h>
#include <tbb/task_group.h>
#include <tbb/parallel_sort.h> // v1.1.0: TBB Parallel Sort
#else
#define THEMIS_HAS_TBB 0
#endif
#else
#define THEMIS_HAS_TBB 0
#endif

#include "query/parallel_scan.h"
#include "analytics/process_mining.h"
#include <algorithm>
#include <array>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <map>
#include <mutex>
#include <queue>
#include <thread>
#include <chrono>
#include <type_traits>
#include "utils/audit_logger.h"

namespace geo = themis::geo;

#if !THEMIS_HAS_TBB
namespace tbb {
class task_group {
public:
    template <typename F>
    /**
     * @brief Run.
     * @param[in] f Input parameter.
     * @details Calls: emplace_back().
     */
    void run(F&& f) {
        if (!cancelled_.load(std::memory_order_acquire)) {
            tasks_.emplace_back(std::forward<F>(f));
        }
    }

    /**
     * @brief Wait.
     * @details Calls: task(), clear().
     */
    void wait() {
        for (auto& task : tasks_) {
            if (cancelled_.load(std::memory_order_acquire)) {
                break;
            }
            if (task) {
                task();
            }
        }
        tasks_.clear();
    }

    /**
     * @brief Request cancellation for the fallback task group.
     * @details Marks the group as cancelled so queued work is skipped and
     * timeout-driven cancellation skips queued work after any active task returns.
     * @note The atomic stop flag can be published by the timeout watchdog while
     * the calling thread is executing a task.
     */
    void cancel_group_execution() noexcept {
        cancelled_.store(true, std::memory_order_release);
    }

    /**
     * @brief Compatibility alias for cancel_group_execution().
     * @details Retained for older code paths that still call cancel() on a
     * task_group-like shim. This wrapper delegates to the canonical cancellation
     * method used by the timeout watchdog.
     * @deprecated Use cancel_group_execution() instead.
     */
    [[deprecated("Use cancel_group_execution() instead")]]
    void cancel() noexcept {
        cancel_group_execution();
    }

private:
    std::atomic<bool> cancelled_{false};
    std::vector<std::function<void()>> tasks_;
};

template <typename Iter>
/**
 * @brief Parallel sort.
 * @param[in] first Input parameter.
 * @param[in] last Input parameter.
 * @details Calls: std::sort().
 */
void parallel_sort(Iter first, Iter last) {
    std::sort(first, last);
}

template <typename Iter, typename Compare>
/**
 * @brief Parallel sort.
 * @param[in] first Input parameter.
 * @param[in] last Input parameter.
 * @param[in] comp Input parameter.
 * @details Calls: std::sort().
 */
void parallel_sort(Iter first, Iter last, Compare comp) {
    std::sort(first, last, comp);
}

template <typename F1, typename F2>
/**
 * @brief Parallel invoke.
 * @param[in] f1 Input parameter.
 * @param[in] f2 Input parameter.
 * @details Implements parallel_invoke without additional internal calls.
 */
void parallel_invoke(F1&& f1, F2&& f2) {
    if (f1) {
        std::forward<F1>(f1)();
    }
    if (f2) {
        std::forward<F2>(f2)();
    }
}
} // namespace tbb
#endif

namespace themis {

namespace {
Result<std::optional<std::vector<uint8_t>>> checkedStorageRead(
    RocksDBWrapper& db, std::string_view key) {
    return db.get(key);
}

std::string canonicalPredicateValue(std::string_view value) {
    if (value.size() >= 2 && value[1] == ':' &&
        (value[0] == 's' || value[0] == 'i' ||
         value[0] == 'd' || value[0] == 'b')) {
        return std::string(value);
    }
    return "s:" + std::string(value);
}
} // namespace
namespace query {

namespace {

template <typename T>
Result<T> fulltextStatusError(const SecondaryIndexManager::Status& status,
                              std::string operation) {
    if (status.storage_error) {
        return Err<T>(status.storage_error->code(),
                      operation + ": " + status.storage_error->context());
    }
    if (status.outcome == SecondaryIndexManager::Status::Outcome::Unavailable) {
        return Err<T>(errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
                      operation + ": " + status.message);
    }
    return Err<T>(errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                  operation + ": " + status.message);
}

} // namespace

using errors::ErrorCode;  // Make ErrorCode directly accessible

namespace utils {
namespace geo = ::themis::geo;
}

// ── Q1/Q4: Timeout enforcement helper ────────────────────────────────────────
//
// Wraps a tg.wait() call with deadline-aware telemetry. If the elapsed time
// exceeds `timeout_ms`, a structured audit event and warning are emitted.
// Cancellation does not interrupt already-running morsels.
//
// Usage:
//   tbbWaitWithTimeout(tg, audit_logger_, query_timeout_ms_,
//                      "phase_name", query_id);
//
static void tbbWaitWithTimeout(
    tbb::task_group&               tg,
    ::themis::utils::AuditLogger*  audit_logger,
    std::chrono::milliseconds      timeout_ms,
    const std::string&             phase,
    const std::string&             query_id = "")
{
    const auto elapsed = detail::waitForTaskGroup(tg, timeout_ms, [&tg]() noexcept {
#if THEMIS_HAS_TBB
        tg.cancel();
#else
        tg.cancel_group_execution();
#endif
    });
    if (elapsed > timeout_ms) {
        THEMIS_WARN("Query phase '{}' exceeded timeout: elapsed={}ms limit={}ms query_id='{}'",
                    phase, elapsed.count(), timeout_ms.count(), query_id);
        if (audit_logger) {
            audit_logger->logEvent({
                {"event",      "query_timeout"},
                {"query_id",   query_id},
                {"phase",      phase},
                {"elapsed_ms", elapsed.count()},
                {"timeout_ms", timeout_ms.count()}
            });
        }
    }
}

QueryEngine::QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx)
	: db_(&db), secIdx_(&secIdx) {}

QueryEngine::QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx, GraphIndexManager& graphIdx)
	: db_(&db), secIdx_(&secIdx), graphIdx_(&graphIdx) {}

QueryEngine::QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx, GraphIndexManager& graphIdx,
                         VectorIndexManager* vectorIdx, SpatialIndexManager* spatialIdx)
	: db_(&db), secIdx_(&secIdx), graphIdx_(&graphIdx), vectorIdx_(vectorIdx), spatialIdx_(spatialIdx) {}

QueryEngine::QueryEngine(
    IStorageEnginePtr storage,
    IIndexManagerPtr index_manager
) : storage_(storage), index_manager_(index_manager) {
    interface_mode_ = true;
    // Note: storage can be nullptr for late binding via setStorage()
    if (!index_manager_) {
        throw std::invalid_argument("QueryEngine: index_manager cannot be null");
    }
}

/**
 * @brief Set Storage.
 * @param[in] storage Input parameter.
 * @details Implements setStorage without additional internal calls.
 */
void QueryEngine::setStorage(IStorageEnginePtr storage) {
    storage_ = std::move(storage);
}

void QueryEngine::setAqlDispatchOptions(AqlDispatchOptions options) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    aql_dispatch_options_ = std::move(options);
}

QueryEngine::AqlDispatchOptions QueryEngine::aqlDispatchOptions() const {
    std::lock_guard<std::mutex> lock(config_mutex_);
    return aql_dispatch_options_;
}

Result<void> QueryEngine::validateAqlResultLimits(
	const nlohmann::json& result,
	const QueryResourceLimits& limits) {
	const nlohmann::json* rows = nullptr;
	if (result.is_object() && result.contains("results") &&
		result["results"].is_array()) {
		rows = &result["results"];
	} else if (result.is_object() && result.contains("paths") &&
	           result["paths"].is_array()) {
		rows = &result["paths"];
	} else if (result.is_object() && result.contains("items") &&
	           result["items"].is_array()) {
		rows = &result["items"];
	} else if (result.is_array()) {
		rows = &result;
	}
	if (!rows) {
		return OkVoid();
	}
	if (limits.max_rows > 0 && rows->size() > limits.max_rows) {
		return Err<void>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"result row count " + std::to_string(rows->size()) +
			" exceeds max_rows limit of " + std::to_string(limits.max_rows));
	}
	if (limits.max_memory_bytes > 0) {
		const auto bytes = rows->dump().size();
		if (bytes > limits.max_memory_bytes) {
			return Err<void>(
				errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED,
				"serialized result memory " + std::to_string(bytes) +
				" bytes exceeds max_memory_bytes limit of " +
				std::to_string(limits.max_memory_bytes));
		}
	}
	return OkVoid();
}

std::shared_ptr<QueryEngine> QueryEngine::createDefault() {
    auto storage = StorageEngine::createDefault();
    auto index_manager = IndexManager::createDefault();
    index_manager->setStorage(storage);
    return std::make_shared<QueryEngine>(
        std::static_pointer_cast<IStorageEngine>(storage),
        index_manager);
}

Result<std::optional<std::vector<std::uint8_t>>>
QueryEngine::readStorageBlob_(std::string_view key) const {
    if (!storage_) {
        return Err<std::optional<std::vector<std::uint8_t>>>(
            errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
            "QueryEngine storage provider is unavailable");
    }

    auto read = storage_->get(std::string(key));
    if (read) {
        const auto& value = read.value();
        return Ok(std::make_optional<std::vector<std::uint8_t>>(
            value.begin(), value.end()));
    }
    if (read.error().code() == errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND ||
        read.error().code() == errors::ErrorCode::ERR_DOC_NOT_FOUND) {
        return Ok(std::optional<std::vector<std::uint8_t>>{});
    }
    return Err<std::optional<std::vector<std::uint8_t>>>(
        read.error().code(), read.error().context());
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysInjected_(const ConjunctiveQuery& q) const {
    if (!storage_) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
            "QueryEngine storage provider is unavailable");
    }
    if (!index_manager_) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
            "QueryEngine index provider is unavailable");
    }
    if (q.table.empty()) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
            "Table name cannot be empty");
    }

    const auto access_config = snapshotCollectionAccessConfig();
    if (access_config.checker &&
        !access_config.checker(q.table, access_config.caller_id)) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
            "Access denied for collection: " + q.table);
    }

    if (q.pk_eq) {
        auto read = readStorageBlob_(KeySchema::makeRelationalKey(q.table, *q.pk_eq));
        if (!read) {
            return Err<std::vector<std::string>>(
                read.error().code(), read.error().context());
        }
        if (read.value().has_value()) {
            return Ok(std::vector<std::string>{*q.pk_eq});
        }
        return Ok(std::vector<std::string>{});
    }

    if (!q.rangePredicates.empty() || q.orderBy || q.fulltextPredicate ||
        q.phrasePredicate || q.fuzzyPredicate || q.spatialPredicate) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            "Injected QueryEngine providers do not support this query shape");
    }
    if (q.predicates.empty()) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
            "Injected equality query requires at least one predicate");
    }

    std::vector<std::vector<std::string>> all_lists;
    all_lists.reserve(q.predicates.size());
    for (const auto& predicate : q.predicates) {
        auto keys = index_manager_->lookupSecondaryIndex(
            q.table, predicate.column, predicate.value);
        if (!keys) {
            return Err<std::vector<std::string>>(
                keys.error().code(), keys.error().context());
        }
        std::sort(keys->begin(), keys->end());
        all_lists.emplace_back(std::move(*keys));
        if (all_lists.back().empty()) {
            return Ok(std::vector<std::string>{});
        }
    }
    return Ok(intersectSortedLists_(std::move(all_lists)));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesInjected_(const ConjunctiveQuery& q) const {
    auto keys_result = executeAndKeysInjected_(q);
    if (!keys_result) {
        return Err<std::vector<BaseEntity>>(
            keys_result.error().code(), keys_result.error().context());
    }

    constexpr size_t kMaxResultSetSize = 1'000'000;
    if (keys_result->size() > kMaxResultSetSize) {
        return Err<std::vector<BaseEntity>>(
            errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
            "Query result exceeded the maximum of " +
                std::to_string(kMaxResultSetSize) + " keys");
    }

    std::vector<BaseEntity> entities;
    entities.reserve(keys_result->size());
    for (const auto& key : *keys_result) {
        auto read = readStorageBlob_(
            KeySchema::makeRelationalKey(q.table, key));
        if (!read) {
            return Err<std::vector<BaseEntity>>(
                read.error().code(), read.error().context());
        }
        if (!read.value()) {
            return Err<std::vector<BaseEntity>>(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "Indexed primary key is absent from storage: " + key);
        }
        try {
            auto entity = BaseEntity::deserialize(key, *read.value());
            if (!entity.isParseSuccessful()) {
                return Err<std::vector<BaseEntity>>(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "Cannot deserialize entity '" + key + "': malformed payload");
            }
            entities.emplace_back(std::move(entity));
        } catch (const std::exception& ex) {
            return Err<std::vector<BaseEntity>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                fmt::format("Cannot deserialize entity '{}': {}", key, ex.what()));
        }
    }
    return Ok(std::move(entities));
}

/**
 * @brief Get expression evaluator.
 * @return Return value.
 * @details Implements get_expression_evaluator without additional internal calls.
 */
IExpressionEvaluatorPtr QueryEngine::get_expression_evaluator() {
    return std::make_shared<QueryExpressionEvaluator>(this);
}

Result<std::vector<std::string>> QueryEngine::listCollectionsChecked() const {
    if (interface_mode_) {
        if (!storage_) {
            return Err<std::vector<std::string>>(
                errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
                "QueryEngine storage provider is unavailable");
        }
        std::unordered_set<std::string> seen;
        static constexpr std::array<std::string_view, 2> kCollectionPrefixes{"doc:", "rel:"};
        std::string malformed_key;
        for (const auto prefix : kCollectionPrefixes) {
            const auto scan = storage_->scanPrefix(
                prefix,
                [&](std::string_view key, std::string_view) {
                    const auto parsed = KeySchema::parseKey(key);
                    if (!parsed || (parsed->type != KeySchema::KeyType::DOCUMENT &&
                                    parsed->type != KeySchema::KeyType::RELATIONAL)) {
                        malformed_key = std::string(key);
                        return false;
                    }
                    seen.emplace(parsed->namespace_component);
                    return true;
                });
            if (!scan) {
                return Err<std::vector<std::string>>(
                    scan.error().code(), scan.error().context());
            }
            if (!malformed_key.empty()) {
                return Err<std::vector<std::string>>(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "Collection scan encountered a non-canonical key: " +
                        malformed_key);
            }
        }
        std::vector<std::string> result(seen.begin(), seen.end());
        std::sort(result.begin(), result.end());
        return Ok(std::move(result));
    }
    if (!db_) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
            "QueryEngine storage provider is unavailable");
    }
    std::unordered_set<std::string> seen;
	static constexpr std::array<std::string_view, 2> kCollectionPrefixes{"doc:", "rel:"};
    std::string malformed_key;
    // Key schema: "doc:<collection>:<pk>" or "rel:<table>:<pk>"
    // We scan all keys and extract the second segment.
	for (const auto prefix : kCollectionPrefixes) {
        const auto scan = db_->scanPrefix(prefix, [&](std::string_view key, std::string_view /*value*/) {
            const auto parsed = KeySchema::parseKey(key);
            if (!parsed || (parsed->type != KeySchema::KeyType::DOCUMENT &&
                            parsed->type != KeySchema::KeyType::RELATIONAL)) {
                malformed_key = std::string(key);
                return false;
            }
            seen.emplace(parsed->namespace_component);
            return true;  // continue iteration
        });
        if (!scan) {
            return Err<std::vector<std::string>>(
                scan.error().code(), scan.error().context());
        }
        if (!malformed_key.empty()) {
            return Err<std::vector<std::string>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "Collection scan encountered a non-canonical key: " +
                    malformed_key);
        }
    }
    std::vector<std::string> result(seen.begin(), seen.end());
    std::sort(result.begin(), result.end());
    return Ok(std::move(result));
}

std::vector<std::string> QueryEngine::listCollections() const {
    auto result = listCollectionsChecked();
    if (!result) {
        throw std::runtime_error(
            fmt::format("QueryEngine::listCollections failed: {}",
                        result.error().message()));
    }
    return std::move(*result);
}

// QueryExpressionEvaluator implementation
// Delegates to the AQL parser + QueryEngine::evaluateCondition().
// The opaque `context` pointer may be either a `QueryEngine::EvaluationContext*`
// (preferred) or a `nlohmann::json*` representing the current document binding
// under the variable name "doc".

static const std::string kEvalDocVar = "doc";

/**
 * @brief Stable Json Order Key.
 * @param[in] doc Input parameter.
 * @return Return value.
 * @details Calls: contains(), is_string(), dump().
 */
static std::string stableJsonOrderKey(const nlohmann::json& doc) {
	if (doc.contains("_key") && doc["_key"].is_string()) {
		return doc["_key"].get<std::string>();
	}
	return doc.dump();
}

/**
 * @brief Stable Json Less.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: stableJsonOrderKey(), dump().
 */
static bool stableJsonLess(const nlohmann::json& a, const nlohmann::json& b) {
	const std::string keyA = stableJsonOrderKey(a);
	const std::string keyB = stableJsonOrderKey(b);
	if (keyA == keyB) {
		return a.dump() < b.dump();
	}
	return keyA < keyB;
}

/**
 * @brief Stable Json Ptr Less.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: stableJsonLess().
 */
static bool stableJsonPtrLess(const nlohmann::json* a, const nlohmann::json* b) {
	return stableJsonLess(*a, *b);
}

/**
 * @brief Log Sorted Deserialize Failures.
 * @param[in,out] failed_pks Input/output parameter.
 * @param[in] context Input parameter.
 * @details Calls: empty(), std::sort(), begin(), end(), THEMIS_WARN().
 */
static void logSortedDeserializeFailures(std::vector<std::string>& failed_pks, const char* context) {
	if (failed_pks.empty()) {
		return;
	}
	std::sort(failed_pks.begin(), failed_pks.end());
	for (const auto& pk : failed_pks) {
		THEMIS_WARN("{}: Deserialisierung fehlgeschlagen für PK={}", context, pk);
	}
}

/**
 * @brief Eval Aql Expression.
 * @param[in] expression Input parameter.
 * @param[in] ctx Input parameter.
 * @param[in] engine Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), parseExpression(), evaluateCondition(), THEMIS_WARN().
 */
static bool evalAqlExpression(const std::string& expression,
                               const QueryEngine::EvaluationContext* ctx,
                               const QueryEngine* engine) {
    if (!engine || expression.empty()) {
      return false;
    }
    try {
        query::AQLParser parser;
        auto expr = parser.parseExpression(expression);
        if (!expr) {
          return false;
        }
        if (!ctx) {
          return false;
        }
        return engine->evaluateCondition(expr, *ctx);
    } catch (...) {
        THEMIS_WARN("query_engine::logSortedDeserializeFailures: unhandled exception caught");
        return false;
    }
}

bool QueryEngine::QueryExpressionEvaluator::evaluate(
	const std::string& expression,
	const void* context) const {
    if (!engine_ || expression.empty()) {
      return false;
    }
    // `context` may be a QueryEngine::EvaluationContext* or a nlohmann::json*.
    // We support both: if EvaluationContext*, use it directly; if json*, build
    // a minimal EvaluationContext with the document bound to "doc".
    if (!context) {
      return false;
    }

    // Heuristic: try context as EvaluationContext first (most common caller).
    // Callers that pass a json* must cast it correctly; the layout is opaque.
    const auto* eval_ctx =
        static_cast<const QueryEngine::EvaluationContext*>(context);
    return evalAqlExpression(expression, eval_ctx, engine_);
}

std::string QueryEngine::QueryExpressionEvaluator::get_expression_type() const {
    return "AQL";
}

bool QueryEngine::QueryExpressionEvaluator::evaluateBoolean(
    std::string_view expression,
    const void* context) const {
    if (!engine_ || expression.empty() || !context) {
      return false;
    }
    const auto* eval_ctx =
        static_cast<const QueryEngine::EvaluationContext*>(context);
    return evalAqlExpression(std::string(expression), eval_ctx, engine_);
}

bool QueryEngine::QueryExpressionEvaluator::canEvaluate(std::string_view expression) const {
    if (expression.empty()) {
      return false;
    }
    try {
        query::AQLParser parser;
        auto expr = parser.parseExpression(std::string(expression));
        return expr != nullptr;
    } catch (...) {
        THEMIS_DEBUG("query_engine: unhandled exception caught");
        return false;
    }
}


Result<std::vector<std::string>>
QueryEngine::executeAndKeys(const ConjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeAndKeys");
	span.setAttribute("query.table", q.table);
	if (interface_mode_) {
		return executeAndKeysInjected_(q);
	}
	if (!db_) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
			"Storage backend not available"
		);
	}
	span.setAttribute("query.eq_count", static_cast<int64_t>(q.predicates.size()));
	span.setAttribute("query.range_count", static_cast<int64_t>(q.rangePredicates.size()));
	span.setAttribute("query.order_by", q.orderBy.has_value());
	span.setAttribute("query.fulltext", q.fulltextPredicate.has_value());
	span.setAttribute("query.phrase", q.phrasePredicate.has_value());
	span.setAttribute("query.fuzzy", q.fuzzyPredicate.has_value());
	if (q.table.empty()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"Table name cannot be empty"
		);
	}
	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}

	// ── Primary-key fast path ──────────────────────────────────────────────
	// When pk_eq is set the caller already knows the primary key.  Skip all
	// secondary-index lookups and do a single direct storage existence check.
	// This is the minimal-overhead 1:1 OLTP path (hotpath).
	if (q.pk_eq.has_value()) {
		const std::string& pk = *q.pk_eq;
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, pk));
		if (!blob_result) {
			return Err<std::vector<std::string>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		span.setAttribute("query.pk_fast_path", true);
		span.setStatus(true);
		if (blob.has_value()) {
			return Ok(std::vector<std::string>{pk});
		}
		return Ok(std::vector<std::string>{});
	}

	// Handle phrase search queries
	if (q.phrasePredicate.has_value()) {
		const auto& ph = *q.phrasePredicate;
		auto child = Tracer::startSpan("index.scanPhrase");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", ph.column);
		child.setAttribute("index.phrase", ph.phrase);
		child.setAttribute("index.limit", static_cast<int64_t>(ph.limit));
		
		auto [st, results] = secIdx_->scanFulltextPhrase(q.table, ph.column, ph.phrase, ph.limit);
		if (!st.ok) {
			child.setStatus(false, st.message);
			return fulltextStatusError<std::vector<std::string>>(
				st, "Phrase search failed");
		}
		
		// Extract PKs from results
		std::vector<std::string> phraseKeys = {};

		phraseKeys.reserve(results.size());
		for (const auto& res : results) {
			phraseKeys.emplace_back(res.pk);
		}
		
		child.setAttribute("index.result_count", static_cast<int64_t>(phraseKeys.size()));
		child.setStatus(true);
		
		// If there are additional predicates, intersect
		if (!q.predicates.empty() || !q.rangePredicates.empty()) {
			auto intersectSpan = Tracer::startSpan("query.phrase_and_intersection");
			
			ConjunctiveQuery structuralQuery;
			structuralQuery.table = q.table;
			structuralQuery.predicates = q.predicates;
			structuralQuery.rangePredicates = q.rangePredicates;
			structuralQuery.orderBy = q.orderBy;
			
			auto structResult = executeAndKeysRangeAware_(structuralQuery);
			if (!structResult) {
				intersectSpan.setStatus(false, structResult.error().context());
				return Err<std::vector<std::string>>(structResult.error().code(), structResult.error().context());
			}
			auto structKeys = std::move(*structResult);
			
			tbb::parallel_sort(phraseKeys.begin(), phraseKeys.end());
			tbb::parallel_sort(structKeys.begin(), structKeys.end());
			
			std::vector<std::string> intersection = {};

			intersection.reserve(std::min(phraseKeys.size(), structKeys.size()));
			std::set_intersection(
				phraseKeys.begin(), phraseKeys.end(),
				structKeys.begin(), structKeys.end(),
				std::back_inserter(intersection)
			);
			
			intersectSpan.setStatus(true);
			span.setStatus(true);
			return Ok(std::move(intersection));
		}
		
		span.setStatus(true);
		return Ok(std::move(phraseKeys));
	}
	
	// Handle fuzzy search queries
	if (q.fuzzyPredicate.has_value()) {
		const auto& fz = *q.fuzzyPredicate;
		auto child = Tracer::startSpan("index.scanFuzzy");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", fz.column);
		child.setAttribute("index.query", fz.query);
		child.setAttribute("index.maxDistance", static_cast<int64_t>(fz.maxDistance));
		child.setAttribute("index.limit", static_cast<int64_t>(fz.limit));
		
		auto [st, results] = secIdx_->scanFulltextFuzzy(q.table, fz.column, fz.query, fz.maxDistance, fz.limit);
		if (!st.ok) {
			child.setStatus(false, st.message);
			return fulltextStatusError<std::vector<std::string>>(
				st, "Fuzzy search failed");
		}
		
		// Extract PKs from results
		std::vector<std::string> fuzzyKeys = {};

		fuzzyKeys.reserve(results.size());
		for (const auto& res : results) {
			fuzzyKeys.emplace_back(res.pk);
		}
		
		child.setAttribute("index.result_count", static_cast<int64_t>(fuzzyKeys.size()));
		child.setStatus(true);
		
		// If there are additional predicates, intersect
		if (!q.predicates.empty() || !q.rangePredicates.empty()) {
			auto intersectSpan = Tracer::startSpan("query.fuzzy_and_intersection");
			
			ConjunctiveQuery structuralQuery;
			structuralQuery.table = q.table;
			structuralQuery.predicates = q.predicates;
			structuralQuery.rangePredicates = q.rangePredicates;
			structuralQuery.orderBy = q.orderBy;
			
			auto structResult = executeAndKeysRangeAware_(structuralQuery);
			if (!structResult) {
				intersectSpan.setStatus(false, structResult.error().context());
				return Err<std::vector<std::string>>(structResult.error().code(), structResult.error().context());
			}
			auto structKeys = std::move(*structResult);
			
			tbb::parallel_sort(fuzzyKeys.begin(), fuzzyKeys.end());
			tbb::parallel_sort(structKeys.begin(), structKeys.end());
			
			std::vector<std::string> intersection = {};

			intersection.reserve(std::min(fuzzyKeys.size(), structKeys.size()));
			std::set_intersection(
				fuzzyKeys.begin(), fuzzyKeys.end(),
				structKeys.begin(), structKeys.end(),
				std::back_inserter(intersection)
			);
			
			intersectSpan.setStatus(true);
			span.setStatus(true);
			return Ok(std::move(intersection));
		}
		
		span.setStatus(true);
		return Ok(std::move(fuzzyKeys));
	}
	
	// Handle fulltext queries
	if (q.fulltextPredicate.has_value()) {
		const auto& ft = *q.fulltextPredicate;
		auto child = Tracer::startSpan("index.scanFulltext");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", ft.column);
		child.setAttribute("index.query", ft.query);
		child.setAttribute("index.limit", static_cast<int64_t>(ft.limit));
		
		auto [st, results] = secIdx_->scanFulltextWithScores(q.table, ft.column, ft.query, ft.limit);
		if (!st.ok) {
			child.setStatus(false, st.message);
			return fulltextStatusError<std::vector<std::string>>(
				st, "Fulltext search failed");
		}
		
		// Extract PKs from results
		std::vector<std::string> fulltextKeys = {};

		fulltextKeys.reserve(results.size());
		for (const auto& res : results) {
			fulltextKeys.emplace_back(res.pk);
		}
		
		child.setAttribute("index.result_count", static_cast<int64_t>(fulltextKeys.size()));
		child.setStatus(true);
		
		// If there are additional predicates (AND combination), intersect with fulltext results
		if (!q.predicates.empty() || !q.rangePredicates.empty()) {
			auto intersectSpan = Tracer::startSpan("query.fulltext_and_intersection");
			intersectSpan.setAttribute("fulltext.result_count", static_cast<int64_t>(fulltextKeys.size()));
			intersectSpan.setAttribute("additional.eq_count", static_cast<int64_t>(q.predicates.size()));
			intersectSpan.setAttribute("additional.range_count", static_cast<int64_t>(q.rangePredicates.size()));
			
			// Create a temporary query with only the structural predicates
			ConjunctiveQuery structuralQuery;
			structuralQuery.table = q.table;
			structuralQuery.predicates = q.predicates;
			structuralQuery.rangePredicates = q.rangePredicates;
			structuralQuery.orderBy = q.orderBy;
			
			// Execute structural predicates
			auto structResult = executeAndKeysRangeAware_(structuralQuery);
			if (!structResult) {
				intersectSpan.setStatus(false, structResult.error().context());
				return Err<std::vector<std::string>>(structResult.error().code(), structResult.error().context());
			}
			auto structKeys = std::move(*structResult);
			
			// Intersect fulltext results with structural predicate results
			// Both lists should be sorted for efficient intersection
			tbb::parallel_sort(fulltextKeys.begin(), fulltextKeys.end());
			tbb::parallel_sort(structKeys.begin(), structKeys.end());
			
			std::vector<std::string> intersection = {};

			intersection.reserve(std::min(fulltextKeys.size(), structKeys.size()));
			std::set_intersection(
				fulltextKeys.begin(), fulltextKeys.end(),
				structKeys.begin(), structKeys.end(),
				std::back_inserter(intersection)
			);
			
			intersectSpan.setAttribute("intersection.result_count", static_cast<int64_t>(intersection.size()));
			intersectSpan.setStatus(true);
			span.setAttribute("query.result_count", static_cast<int64_t>(intersection.size()));
			span.setStatus(true);
			return Ok(std::move(intersection));
		}
		
		// Standalone FULLTEXT (no additional predicates)
		span.setAttribute("query.result_count", static_cast<int64_t>(fulltextKeys.size()));
		span.setStatus(true);
		return Ok(std::move(fulltextKeys));
	}
	
	// Handle spatial queries (G3 - AQL Parser Integration)
	if (q.spatialPredicate.has_value()) {
		if (!spatialIdx_) {
			return Err<std::vector<std::string>>(errors::ErrorCode::ERR_INDEX_NOT_FOUND, "Spatial index manager not available");
		}
		
		const auto& sp = *q.spatialPredicate;
		auto child = Tracer::startSpan("index.scanSpatial");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", sp.column);
		child.setAttribute("spatial.operation", static_cast<int64_t>(sp.operation));
		
		// Check if table has spatial index
		if (!spatialIdx_->hasSpatialIndex(q.table)) {
			child.setStatus(false, "No spatial index on table");
			return Err<std::vector<std::string>>(errors::ErrorCode::ERR_INDEX_NOT_FOUND, "Table " + q.table + " has no spatial index");
		}
		
		// Execute spatial query based on operation type
		std::vector<std::string> spatialKeys;
		
		if (sp.bbox_min.has_value() && sp.bbox_max.has_value()) {
			// Use pre-computed bbox for query
			geo::MBR query_bbox(
				sp.bbox_min->first, sp.bbox_min->second,
				sp.bbox_max->first, sp.bbox_max->second
			);
			
			auto results = spatialIdx_->searchIntersects(q.table, query_bbox);
			spatialKeys.reserve(results.size());
			for (const auto& res : results) {
				spatialKeys.emplace_back(res.primary_key);
			}
		} else {
			child.setStatus(false, "Spatial predicate missing bbox");
			return Err<std::vector<std::string>>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT, "Spatial predicate must have computed bbox");
		}
		
		child.setAttribute("index.result_count", static_cast<int64_t>(spatialKeys.size()));
		child.setStatus(true);
		
		// If there are additional predicates (AND combination), intersect with spatial results
		if (!q.predicates.empty() || !q.rangePredicates.empty()) {
			auto intersectSpan = Tracer::startSpan("query.spatial_and_intersection");
			intersectSpan.setAttribute("spatial.result_count", static_cast<int64_t>(spatialKeys.size()));
			intersectSpan.setAttribute("additional.eq_count", static_cast<int64_t>(q.predicates.size()));
			intersectSpan.setAttribute("additional.range_count", static_cast<int64_t>(q.rangePredicates.size()));
			
			// Create a temporary query with only the structural predicates
			ConjunctiveQuery structuralQuery;
			structuralQuery.table = q.table;
			structuralQuery.predicates = q.predicates;
			structuralQuery.rangePredicates = q.rangePredicates;
			structuralQuery.orderBy = q.orderBy;
			
			// Execute structural predicates
			auto structResult = executeAndKeysRangeAware_(structuralQuery);
			if (!structResult) {
				intersectSpan.setStatus(false, structResult.error().context());
				return Err<std::vector<std::string>>(structResult.error().code(), structResult.error().context());
			}
			auto structKeys = std::move(*structResult);
			
			// Intersect spatial results with structural predicate results
			tbb::parallel_sort(spatialKeys.begin(), spatialKeys.end());
			tbb::parallel_sort(structKeys.begin(), structKeys.end());
			
			std::vector<std::string> intersection = {};

			intersection.reserve(std::min(spatialKeys.size(), structKeys.size()));
			std::set_intersection(
				spatialKeys.begin(), spatialKeys.end(),
				structKeys.begin(), structKeys.end(),
				std::back_inserter(intersection)
			);
			
			intersectSpan.setAttribute("intersection.result_count", static_cast<int64_t>(intersection.size()));
			intersectSpan.setStatus(true);
			span.setAttribute("query.result_count", static_cast<int64_t>(intersection.size()));
			span.setStatus(true);
			return Ok(std::move(intersection));
		}
		
		// Standalone SPATIAL (no additional predicates)
		span.setAttribute("query.result_count", static_cast<int64_t>(spatialKeys.size()));
		span.setStatus(true);
		return Ok(std::move(spatialKeys));
	}
	
	// Erlaube ORDER BY ohne weitere Prädikate (liefert die ersten N gemäß Range-Index)
	if (q.predicates.empty() && q.rangePredicates.empty() && !q.orderBy.has_value()) {
		return Err<std::vector<std::string>>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT, "executeAndKeys: keine Prädikate");
	}

	// Wenn Range-Prädikate vorhanden sind, nutze die range-aware Logik (inkl. ORDER BY)
	if (!q.rangePredicates.empty() || q.orderBy.has_value()) {
		return executeAndKeysRangeAware_(q);
	}

	// Parallele Scans pro Prädikat
	std::vector<std::vector<std::string>> all_lists(q.predicates.size());
	std::vector<unsigned char> scans_completed(all_lists.size(), 0);
	std::mutex errors_mutex = {};
	std::vector<std::string> errors = {};

	errors.reserve(q.predicates.size());
	tbb::task_group tg;

	for (size_t i = 0; i <q.predicates.size(); ++i) {
		const auto& p = q.predicates[i];
		tg.run([this, &q, &p, &all_lists, &scans_completed, i, &errors, &errors_mutex]() {
			auto child = Tracer::startSpan("index.scanEqual");
			child.setAttribute("index.table", q.table);
			child.setAttribute("index.column", p.column);
			auto [st, keys] = secIdx_->scanKeysEqual(q.table, p.column, p.value);
			if (!st.ok) {
				THEMIS_ERROR("Parallel scan error ({}={}): {}", p.column, p.value, st.message);
				/**
				 * @brief Lk.
				 * @param[in] errors_mutex Input parameter.
				 * @return Return value.
				 */
				std::lock_guard<std::mutex> lk(errors_mutex);
				errors.push_back(st.message);
				child.setStatus(false, st.message);
				return;
			}
			// Sortieren zur späteren Schnittmenge
			tbb::parallel_sort(keys.begin(), keys.end());
			all_lists[i] = std::move(keys);
			scans_completed[i] = 1;
			child.setAttribute("index.result_count", static_cast<int64_t>(all_lists[i].size()));
			child.setStatus(true);
		});
	}
	
	// Timeout enforcement: tbbWaitWithTimeout replaces bare tg.wait() (Q1/REL-50)
	{
		const auto audit_config = snapshotAuditConfig();
		const auto start_time = std::chrono::high_resolution_clock::now();
		tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "and_keys_scan");
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::high_resolution_clock::now() - start_time);

		// Structured audit event for this phase (Q2)
		if (audit_config.audit_logger) {
			audit_config.audit_logger->logEvent({
				{"event",           "query_execution_phase"},
				{"phase",           "and_keys_scan"},
				{"predicate_count", static_cast<int64_t>(q.predicates.size())},
				{"elapsed_ms",      elapsed.count()},
				{"error_count",     static_cast<int64_t>(errors.size())}
			});
		}
	}

	if (!errors.empty()) {
		std::sort(errors.begin(), errors.end());
		return Err<std::vector<std::string>>(errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED, "executeAndKeys: " + errors.front());
	}
	if (std::find(scans_completed.begin(), scans_completed.end(), 0) != scans_completed.end()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_TIMEOUT,
			"executeAndKeys: parallel scan did not complete; partial results discarded");
	}

	// Leere Listen früh abbrechen
	for (const auto& l : all_lists) {
		if (l.empty()) return Ok(std::vector<std::string>{});
	}

	// Schnittmenge bilden
	auto keys = intersectSortedLists_(std::move(all_lists));
	span.setAttribute("query.result_count", static_cast<int64_t>(keys.size()));
	span.setStatus(true);
	return Ok(std::move(keys));
}

Result<QueryEngine::KeysWithScores>
QueryEngine::executeAndKeysWithScores(const ConjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeAndKeysWithScores");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.fulltext", q.fulltextPredicate.has_value());
	
	// If no FULLTEXT predicate, delegate to standard method (no scores)
	if (!q.fulltextPredicate.has_value()) {
		auto keysResult = executeAndKeys(q);
		if (!keysResult) {
			return Err<KeysWithScores>(keysResult.error().code(), keysResult.error().context());
		}
		KeysWithScores result;
		result.keys = std::move(keysResult.value());
		result.bm25_scores = std::make_shared<std::unordered_map<std::string, double>>();
		return Ok(std::move(result));
	}
	
	// FULLTEXT query: Extract scores
	const auto& ft = *q.fulltextPredicate;
	auto child = Tracer::startSpan("index.scanFulltextWithScores");
	child.setAttribute("index.table", q.table);
	child.setAttribute("index.column", ft.column);
	child.setAttribute("index.query", ft.query);
	child.setAttribute("index.limit", static_cast<int64_t>(ft.limit));
	
	auto [st, results] = secIdx_->scanFulltextWithScores(q.table, ft.column, ft.query, ft.limit);
	if (!st.ok) {
		child.setStatus(false, st.message);
		return fulltextStatusError<KeysWithScores>(
			st, "Fulltext score search failed");
	}
	
	// Build score map and key list
	auto scoreMap = std::make_shared<std::unordered_map<std::string, double>>();
	std::vector<std::string> fulltextKeys = {};

	fulltextKeys.reserve(results.size());
	scoreMap->reserve(results.size());
	
	for (const auto& res : results) {
		fulltextKeys.emplace_back(res.pk);
		scoreMap->emplace(res.pk, res.score);
	}
	
	child.setAttribute("index.result_count", static_cast<int64_t>(fulltextKeys.size()));
	child.setStatus(true);
	
	// If there are additional predicates (AND combination), intersect with fulltext results
	if (!q.predicates.empty() || !q.rangePredicates.empty()) {
		auto intersectSpan = Tracer::startSpan("query.fulltext_and_intersection");
		intersectSpan.setAttribute("fulltext.result_count", static_cast<int64_t>(fulltextKeys.size()));
		intersectSpan.setAttribute("additional.eq_count", static_cast<int64_t>(q.predicates.size()));
		intersectSpan.setAttribute("additional.range_count", static_cast<int64_t>(q.rangePredicates.size()));
		
		// Create a temporary query with only the structural predicates
		ConjunctiveQuery structuralQuery;
		structuralQuery.table = q.table;
		structuralQuery.predicates = q.predicates;
		structuralQuery.rangePredicates = q.rangePredicates;
		structuralQuery.orderBy = q.orderBy;
		
		// Execute structural predicates
		auto structResult = executeAndKeysRangeAware_(structuralQuery);
		if (!structResult) {
			intersectSpan.setStatus(false, structResult.error().context());
			return Err<KeysWithScores>(structResult.error().code(), structResult.error().context());
		}
		auto structKeys = std::move(*structResult);
		
		// Intersect fulltext results with structural predicate results
		tbb::parallel_sort(fulltextKeys.begin(), fulltextKeys.end());
		tbb::parallel_sort(structKeys.begin(), structKeys.end());
		
		std::vector<std::string> intersection = {};

		intersection.reserve(std::min(fulltextKeys.size(), structKeys.size()));
		std::set_intersection(
			fulltextKeys.begin(), fulltextKeys.end(),
			structKeys.begin(), structKeys.end(),
			std::back_inserter(intersection)
		);
		
		// Filter score map to only include intersection keys
		auto filteredScores = std::make_shared<std::unordered_map<std::string, double>>();
		filteredScores->reserve(intersection.size());
		for (const auto& pk : intersection) {
			auto it = scoreMap->find(pk);
			if (it != scoreMap->end()) {
				filteredScores->emplace(pk, it->second);
			}
		}
		
		intersectSpan.setAttribute("intersection.result_count", static_cast<int64_t>(intersection.size()));
		intersectSpan.setStatus(true);
		span.setAttribute("query.result_count", static_cast<int64_t>(intersection.size()));
		span.setStatus(true);
		
		KeysWithScores result;
		result.keys = std::move(intersection);
		result.bm25_scores = std::move(filteredScores);
		return Ok(std::move(result));
	}
	
	// Standalone FULLTEXT (no additional predicates)
	span.setAttribute("query.result_count", static_cast<int64_t>(fulltextKeys.size()));
	span.setStatus(true);
	
	KeysWithScores result;
	result.keys = std::move(fulltextKeys);
	result.bm25_scores = std::move(scoreMap);
	return Ok(std::move(result));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntities(const ConjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeAndEntities");
	span.setAttribute("query.table", q.table);
	if (interface_mode_) {
		return executeAndEntitiesInjected_(q);
	}
	if (!db_) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
			"Storage backend not available"
		);
	}

	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}

	// ── Primary-key fast path ──────────────────────────────────────────────
	// Avoid the double storage round-trip (executeAndKeys checks existence,
	// then this method fetches the blob again).  With pk_eq set we do a single
	// get and deserialise in one step.
	if (q.pk_eq.has_value()) {
		const std::string& pk = *q.pk_eq;
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, pk));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		span.setAttribute("query.pk_fast_path", true);
		span.setStatus(true);
		if (!blob.has_value()) return Ok(std::vector<BaseEntity>{});
		try {
			std::vector<BaseEntity> out;
			auto entity = BaseEntity::deserialize(pk, *blob);
			if (!entity.isParseSuccessful()) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': malformed payload");
			}
			out.emplace_back(std::move(entity));
			return Ok(std::move(out));
		} catch (const std::exception& error) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "': " + error.what());
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "'");
		}
	}

	auto keysResult = executeAndKeys(q);
	if (!keysResult) {
	  return Err<std::vector<BaseEntity>>(keysResult.error().code(), keysResult.error().context());
	}
	auto keys = std::move(keysResult.value());

	// Paralleles Entity-Loading für große Ergebnismengen (Batch-Verarbeitung)
	constexpr size_t PARALLEL_THRESHOLD = 100;
	constexpr size_t BATCH_SIZE = 50;
	constexpr size_t kMaxResultSetSize = 1'000'000;

	if (keys.size() > kMaxResultSetSize) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Query result exceeded the maximum of " +
				std::to_string(kMaxResultSetSize) + " keys");
	}

	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());

	if (keys.size() < PARALLEL_THRESHOLD) {
		// Sequential für kleine Mengen (weniger Overhead)
		for (const auto& pk : keys) {
			auto blob_result = checkedStorageRead(
				*db_, KeySchema::makeRelationalKey(q.table, pk));
			if (!blob_result) {
				return Err<std::vector<BaseEntity>>(
					blob_result.error().code(),
					blob_result.error().context());
			}
			const auto& blob = blob_result.value();
			if (!blob) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Indexed primary key is absent from storage: " + pk);
			}
			try {
				out.emplace_back(BaseEntity::deserialize(pk, *blob));
			} catch (const std::exception& error) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': " + error.what());
			} catch (...) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "'");
			}
		}
	} else {
		// Parallel für große Mengen: Batch-Processing mit TBB
		std::vector<std::vector<BaseEntity>> batches((keys.size() + BATCH_SIZE - 1) / BATCH_SIZE);
		std::vector<unsigned char> batches_completed(batches.size(), 0);
		std::vector<std::string> failed_deserialize_pks = {};

		failed_deserialize_pks.reserve(keys.size() / 10 + 1);
		std::mutex failed_deserialize_mutex = {};
		std::optional<Error> storage_error;
		tbb::task_group tg;

		for (size_t batch_idx = 0; batch_idx < batches.size(); ++batch_idx) {
			tg.run([this, &q, &keys, &batches, &batches_completed, batch_idx, BATCH_SIZE,
				&failed_deserialize_pks, &failed_deserialize_mutex,
				&storage_error]() {
				size_t start = batch_idx * BATCH_SIZE;
				size_t end = std::min(start + BATCH_SIZE, keys.size());
				std::vector<BaseEntity> local_entities;
				local_entities.reserve(end - start);

				for (size_t i = start; i < end; ++i) {
					const auto& pk = keys[i];
					auto blob_result = checkedStorageRead(
						*db_, KeySchema::makeRelationalKey(q.table, pk));
					if (!blob_result) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						if (!storage_error) {
							storage_error.emplace(blob_result.error());
						}
						return;
					}
					const auto& blob = blob_result.value();
					if (!blob) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
						continue;
					}
					try { local_entities.emplace_back(BaseEntity::deserialize(pk, *blob)); }
					catch (...) {
         THEMIS_DEBUG("query_engine: unhandled exception caught");
						/**
						 * @brief Lk.
						 * @param[in] failed_deserialize_mutex Input parameter.
						 * @return Return value.
						 */
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
					}
				}

				batches[batch_idx] = std::move(local_entities);
				batches_completed[batch_idx] = 1;
			});
		}
	
		// Timeout enforcement via helper (Q1/REL-50)
		{
			const auto audit_config = snapshotAuditConfig();
			const auto entity_load_start = std::chrono::high_resolution_clock::now();
			tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "entity_loading");
			const auto entity_load_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::high_resolution_clock::now() - entity_load_start);

			if (audit_config.audit_logger) {
				audit_config.audit_logger->logEvent({
					{"event",                    "query_execution_phase"},
					{"phase",                    "entity_loading"},
					{"batch_count",              static_cast<int64_t>(batches.size())},
					{"total_entities",           static_cast<int64_t>(keys.size())},
					{"failed_deserialize_count", static_cast<int64_t>(failed_deserialize_pks.size())},
					{"elapsed_ms",               entity_load_elapsed.count()}
				});
			}
		}

		if (storage_error) {
			return Err<std::vector<BaseEntity>>(
				storage_error->code(), storage_error->context());
		}
		if (!failed_deserialize_pks.empty()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Entity hydration failed for " +
					std::to_string(failed_deserialize_pks.size()) + " indexed keys");
		}
		if (std::find(batches_completed.begin(), batches_completed.end(), 0) !=
			batches_completed.end()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Entity hydration task group did not complete; partial results discarded");
		}
		logSortedDeserializeFailures(failed_deserialize_pks, "executeAndEntities");

		// Merge batches
		for (auto& batch : batches) {
			out.insert(out.end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
		}
	}
	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeys(
	const ConjunctiveQuery& q,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	const auto stopped = [&](StopReason reason) {
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Query cancelled"
			: "Query deadline exceeded";
		return Err<std::vector<std::string>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	if (!q.fulltextPredicate.has_value() || q.pk_eq.has_value()) {
		auto result = executeAndKeys(q);
		if (request.shouldStop()) {
			return stopped(request.stopReason());
		}
		return result;
	}
	if (!db_) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
			"Storage backend not available");
	}
	if (q.table.empty()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"Table name cannot be empty");
	}
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table);
	}

	const auto& fulltext = *q.fulltextPredicate;
	auto [status, results] = secIdx_->scanFulltextWithScores(
		q.table, fulltext.column, fulltext.query, fulltext.limit, request, stop_reason);
	if (stop_reason && *stop_reason != StopReason::None) {
		return stopped(*stop_reason);
	}
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	if (!status.ok) {
		return fulltextStatusError<std::vector<std::string>>(
			status, "Fulltext search failed");
	}

	std::vector<std::string> fulltext_keys;
	fulltext_keys.reserve(results.size());
	for (size_t i = 0; i < results.size(); ++i) {
		if ((i & 63U) == 0U && request.shouldStop()) {
			return stopped(request.stopReason());
		}
		fulltext_keys.emplace_back(results[i].pk);
	}

	if (q.predicates.empty() && q.rangePredicates.empty()) {
		return Ok(std::move(fulltext_keys));
	}

	ConjunctiveQuery structural_query;
	structural_query.table = q.table;
	structural_query.predicates = q.predicates;
	structural_query.rangePredicates = q.rangePredicates;
	structural_query.orderBy = q.orderBy;
	auto structural_result = executeAndKeysRangeAware_(
		structural_query, &request, stop_reason);
	if (!structural_result) {
		return Err<std::vector<std::string>>(
			structural_result.error().code(), structural_result.error().context());
	}
	auto structural_keys = std::move(*structural_result);
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}

	std::sort(fulltext_keys.begin(), fulltext_keys.end());
	std::sort(structural_keys.begin(), structural_keys.end());
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}

	std::vector<std::string> intersection;
	intersection.reserve(std::min(fulltext_keys.size(), structural_keys.size()));
	size_t fulltext_index = 0;
	size_t structural_index = 0;
	size_t comparisons_since_poll = 0;
	while (fulltext_index < fulltext_keys.size() &&
		   structural_index < structural_keys.size()) {
		if ((comparisons_since_poll++ & 63U) == 0U && request.shouldStop()) {
			return stopped(request.stopReason());
		}
		if (fulltext_keys[fulltext_index] < structural_keys[structural_index]) {
			++fulltext_index;
		} else if (structural_keys[structural_index] < fulltext_keys[fulltext_index]) {
			++structural_index;
		} else {
			intersection.emplace_back(fulltext_keys[fulltext_index]);
			++fulltext_index;
			++structural_index;
		}
	}
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	return Ok(std::move(intersection));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntities(
	const ConjunctiveQuery& q,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	const auto stopped = [&](StopReason reason) {
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Query cancelled"
			: "Query deadline exceeded";
		return Err<std::vector<BaseEntity>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	if (!q.fulltextPredicate.has_value() || q.pk_eq.has_value()) {
		if (!q.pk_eq.has_value() && !q.fulltextPredicate.has_value() &&
			(!q.rangePredicates.empty() || q.orderBy.has_value())) {
			if (!db_) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
					"Storage backend not available");
			}
			if (q.table.empty()) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
					"Table name cannot be empty");
			}
			const auto access_config = snapshotCollectionAccessConfig();
			if (access_config.checker &&
				!access_config.checker(q.table, access_config.caller_id)) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
					"Access denied for collection: " + q.table);
			}
			return executeAndEntitiesRangeAware_(q, request, stop_reason);
		}
		auto result = executeAndEntities(q);
		if (request.shouldStop()) {
			return stopped(request.stopReason());
		}
		return result;
	}

	auto keys_result = executeAndKeys(q, request, stop_reason);
	if (!keys_result) {
		return Err<std::vector<BaseEntity>>(
			keys_result.error().code(), keys_result.error().context());
	}
	auto keys = std::move(*keys_result);
	constexpr size_t kMaxResultSetSize = 1'000'000;
	if (keys.size() > kMaxResultSetSize) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Query result exceeded the maximum of " +
				std::to_string(kMaxResultSetSize) + " keys");
	}
	std::vector<BaseEntity> entities;
	entities.reserve(keys.size());
	for (size_t i = 0; i < keys.size(); ++i) {
		if ((i & 31U) == 0U && request.shouldStop()) {
			return stopped(request.stopReason());
		}
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, keys[i]));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (request.shouldStop()) {
			return stopped(request.stopReason());
		}
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Indexed primary key is absent from storage: " + keys[i]);
		}
		try {
			entities.emplace_back(BaseEntity::deserialize(keys[i], *blob));
		} catch (const std::exception& error) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + keys[i] + "': " + error.what());
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + keys[i] + "'");
		}
	}
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	return Ok(std::move(entities));
}

Result<std::vector<BaseEntity>> QueryEngine::executeAndEntitiesAql(
	const ConjunctiveQuery& q,
	bool optimize,
	bool allow_full_scan,
	const RequestContext& request,
	StopReason* stop_reason) const {
	if (allow_full_scan) {
		return executeAndEntitiesWithFallback(
			q, optimize, request, stop_reason);
	}
	if (optimize && secIdx_ &&
	    q.rangePredicates.empty() && !q.orderBy &&
	    !q.fulltextPredicate && !q.phrasePredicate &&
	    !q.fuzzyPredicate && !q.spatialPredicate) {
		QueryOptimizer optimizer(*secIdx_);
		StopReason planning_stop = StopReason::None;
		auto plan = optimizer.chooseOrderForAndQuery(
			q, request, &planning_stop);
		if (planning_stop != StopReason::None) {
			if (stop_reason) {
				*stop_reason = planning_stop;
			}
			return Err<std::vector<BaseEntity>>(
				planning_stop == StopReason::Cancelled
					? errors::ErrorCode::ERR_QUERY_CANCELLED
					: errors::ErrorCode::ERR_QUERY_TIMEOUT,
				planning_stop == StopReason::Cancelled
					? "AQL planning cancelled"
					: "AQL planning deadline exceeded");
		}
		return optimizer.executeOptimizedEntities(
			const_cast<QueryEngine&>(*this), q, plan, request, stop_reason);
	}
	return executeAndEntities(q, request, stop_reason);
}

std::vector<std::string>
QueryEngine::intersectSortedLists_(std::vector<std::vector<std::string>> lists) {
	// Sortiere nach Größe, beginne mit kleinsten Listen für effiziente Schnittmenge
	tbb::parallel_sort(lists.begin(), lists.end(), [](const auto& a, const auto& b) {
		if (a.size() == b.size()) {
			return a < b;
		}
		return a.size() < b.size();
	});
	if (lists.empty()) return {};
	
	std::vector<std::string> result = lists.front();
	
	for (size_t i = 1; i < lists.size(); ++i) {
		const auto& next = lists[i];
		std::vector<std::string> tmp = {};

		tmp.reserve(std::min(result.size(), next.size()));
		std::set_intersection(result.begin(), result.end(), next.begin(), next.end(), std::back_inserter(tmp));
		result.swap(tmp);
		if (result.empty()) {
		  break;
		}
	}
	return result;
}

std::vector<std::string>
QueryEngine::unionSortedLists_(std::vector<std::vector<std::string>> lists) {
	if (lists.empty()) return {};
	if (lists.size() == 1) {
	  return lists.front();
	}
	
	// Merge all lists using set_union (removes duplicates)
	std::vector<std::string> result = lists.front();
	
	for (size_t i = 1; i < lists.size(); ++i) {
		const auto& next = lists[i];
		std::vector<std::string> tmp = {};

		tmp.reserve(result.size() + next.size() ); // Reserve max possible size
		std::set_union(result.begin(), result.end(), next.begin(), next.end(), std::back_inserter(tmp));
		result.swap(tmp);
	}
	return result;
}

Result<std::vector<std::string>>
QueryEngine::executeOrKeys(const DisjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeOrKeys");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.disjuncts", static_cast<int64_t>(q.disjuncts.size()));
	if (q.table.empty()) {
		return Err<std::vector<std::string>>(
			ErrorCode::ERR_QUERY_INVALID_INPUT,
			"executeOrKeys: table darf nicht leer sein"
		);
	}
	if (q.disjuncts.empty()) {
		return Err<std::vector<std::string>>(
			ErrorCode::ERR_QUERY_INVALID_INPUT,
			"executeOrKeys: keine Disjunkte"
		);
	}
	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}

	// Execute each disjunct (AND-block) and collect results
	std::vector<std::vector<std::string>> all_lists(q.disjuncts.size());
	std::vector<unsigned char> disjuncts_completed(all_lists.size(), 0);
	std::mutex errors_mutex = {};
	std::optional<Error> first_error;
	tbb::task_group tg;

	for (size_t i = 0; i <q.disjuncts.size(); ++i) {
		const auto& disjunct = q.disjuncts[i];
		tg.run([this, &disjunct, &all_lists, &disjuncts_completed, i, &first_error, &errors_mutex]() {
			auto child = Tracer::startSpan("or.disjunct.execute");
			child.setAttribute("disjunct.eq_count", static_cast<int64_t>(disjunct.predicates.size()));
			child.setAttribute("disjunct.range_count", static_cast<int64_t>(disjunct.rangePredicates.size()));
			auto result = executeAndKeys(disjunct);
			if (!result) {
				THEMIS_ERROR("Parallel OR disjunct error: {}", result.error().context());
				/**
				 * @brief Lk.
				 * @param[in] errors_mutex Input parameter.
				 * @return Return value.
				 */
				std::lock_guard<std::mutex> lk(errors_mutex);
				if (!first_error) first_error.emplace(result.error());
				child.setStatus(false, result.error().context());
				return;
			}
			// Sort for later union
			auto keys = std::move(*result);
			tbb::parallel_sort(keys.begin(), keys.end());
			all_lists[i] = std::move(keys);
			disjuncts_completed[i] = 1;
			child.setAttribute("disjunct.result_count", static_cast<int64_t>(all_lists[i].size()));
			child.setStatus(true);
		});
	}
	
	// Timeout enforcement via helper (Q1/REL-50)
	{
		const auto audit_config = snapshotAuditConfig();
		const auto or_query_start = std::chrono::high_resolution_clock::now();
		tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "or_disjuncts");
		const auto or_query_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::high_resolution_clock::now() - or_query_start);

		if (audit_config.audit_logger) {
			audit_config.audit_logger->logEvent({
				{"event",          "query_execution_phase"},
				{"phase",          "or_disjuncts"},
				{"disjunct_count", static_cast<int64_t>(q.disjuncts.size())},
				{"elapsed_ms",     or_query_elapsed.count()},
				{"error_count",    static_cast<int64_t>(first_error ? 1 : 0)}
			});
		}
	}

	if (first_error) {
		return Err<std::vector<std::string>>(
			first_error->code(), "executeOrKeys: " + first_error->message());
	}
	if (std::find(disjuncts_completed.begin(), disjuncts_completed.end(), 0) != disjuncts_completed.end()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_TIMEOUT,
			"executeOrKeys: parallel disjunct did not complete; partial results discarded");
	}

	// Union all result sets
	auto keys = unionSortedLists_(std::move(all_lists));
	span.setAttribute("query.result_count", static_cast<int64_t>(keys.size()));
	span.setStatus(true);
	return Ok(std::move(keys));
}

Result<std::vector<std::string>>
QueryEngine::executeOrKeysWithFallback(const DisjunctiveQuery& q, bool optimize) const {
	auto span = Tracer::startSpan("QueryEngine.executeOrKeysWithFallback");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.disjuncts", static_cast<int64_t>(q.disjuncts.size()));
	if (q.table.empty()) {
		return Err<std::vector<std::string>>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT, "executeOrKeysWithFallback: table darf nicht leer sein");
	}
	if (q.disjuncts.empty()) {
		return Err<std::vector<std::string>>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT, "executeOrKeysWithFallback: keine Disjunkte");
	}
	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}

	std::vector<std::vector<std::string>> all_lists(q.disjuncts.size());
	std::vector<unsigned char> disjuncts_completed(all_lists.size(), 0);
	std::optional<Error> first_error;
	std::mutex error_mutex = {};
	tbb::task_group tg;
	for (size_t i = 0; i <q.disjuncts.size(); ++i) {
		const auto& disjunct = q.disjuncts[i];
		tg.run([this, &disjunct, &all_lists, &disjuncts_completed, i, optimize, &first_error, &error_mutex]() {
			auto child = Tracer::startSpan("or.disjunct.execute_fallback");
			child.setAttribute("disjunct.eq_count", static_cast<int64_t>(disjunct.predicates.size()));
			child.setAttribute("disjunct.range_count", static_cast<int64_t>(disjunct.rangePredicates.size()));
			auto result = executeAndKeysWithFallback(disjunct, optimize);
			if (!result) {
				/**
				 * @brief Eg.
				 * @param[in] error_mutex Input parameter.
				 * @return Return value.
				 */
				std::lock_guard<std::mutex> eg(error_mutex);
				if (!first_error) first_error.emplace(result.error());
				THEMIS_ERROR("Parallel OR (fallback) disjunct error: {}", result.error().message());
				child.setStatus(false, result.error().message());
				return;
			}
			auto keys = std::move(*result);
			tbb::parallel_sort(keys.begin(), keys.end());
			all_lists[i] = std::move(keys);
			disjuncts_completed[i] = 1;
			child.setAttribute("disjunct.result_count", static_cast<int64_t>(all_lists[i].size()));
			child.setStatus(true);
		});
	}
	// Timeout enforcement via helper (Q1/REL-50)
	{
		const auto audit_config = snapshotAuditConfig();
		tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "or_fallback_disjuncts");
	}

	if (first_error) {
		return Err<std::vector<std::string>>(
			first_error->code(),
			"executeOrKeysWithFallback: " + first_error->message());
	}
	if (std::find(disjuncts_completed.begin(), disjuncts_completed.end(), 0) != disjuncts_completed.end()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_TIMEOUT,
			"executeOrKeysWithFallback: parallel disjunct did not complete; partial results discarded");
	}

	auto keys = unionSortedLists_(std::move(all_lists));
	span.setAttribute("query.result_count", static_cast<int64_t>(keys.size()));
	span.setStatus(true);
	return Ok(std::move(keys));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeOrEntitiesWithFallback(const DisjunctiveQuery& q, bool optimize) const {
	auto span = Tracer::startSpan("QueryEngine.executeOrEntitiesWithFallback");
	span.setAttribute("query.table", q.table);
	auto result = executeOrKeysWithFallback(q, optimize);
	if (!result) {
		return Err<std::vector<BaseEntity>>(result.error().code(), result.error().message());
	}

	auto keys = std::move(*result);

	// Parallel entity loading (analog zu executeOrEntities)
	constexpr size_t PARALLEL_THRESHOLD = 100;
	constexpr size_t BATCH_SIZE = 50;
	constexpr size_t kMaxResultSetSize = 1'000'000;

	if (keys.size() > kMaxResultSetSize) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Query result exceeded the maximum of " +
				std::to_string(kMaxResultSetSize) + " keys");
	}

	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());

	if (keys.size() < PARALLEL_THRESHOLD) {
		for (const auto& pk : keys) {
			auto blob_result = checkedStorageRead(
				*db_, KeySchema::makeRelationalKey(q.table, pk));
			if (!blob_result) {
				return Err<std::vector<BaseEntity>>(
					blob_result.error().code(),
					blob_result.error().context());
			}
			const auto& blob = blob_result.value();
			if (!blob) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Indexed primary key is absent from storage: " + pk);
			}
			try {
				out.emplace_back(BaseEntity::deserialize(pk, *blob));
			} catch (const std::exception& error) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': " + error.what());
			} catch (...) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "'");
			}
		}
	} else {
		std::vector<std::vector<BaseEntity>> batches((keys.size() + BATCH_SIZE - 1) / BATCH_SIZE);
		std::vector<unsigned char> batches_completed(batches.size(), 0);
		std::vector<std::string> failed_deserialize_pks = {};

		failed_deserialize_pks.reserve(keys.size() / 10 + 1);
		std::mutex failed_deserialize_mutex = {};
		std::optional<Error> storage_error;
		tbb::task_group tg;
		for (size_t batch_idx = 0; batch_idx < batches.size(); ++batch_idx) {
			tg.run([this, &q, &keys, &batches, &batches_completed, batch_idx, BATCH_SIZE,
				&failed_deserialize_pks, &failed_deserialize_mutex,
				&storage_error]() {
				size_t start = batch_idx * BATCH_SIZE;
				size_t end = std::min(start + BATCH_SIZE, keys.size());
				std::vector<BaseEntity> local_entities;
				local_entities.reserve(end - start);
				for (size_t i = start; i < end; ++i) {
					const auto& pk = keys[i];
					auto blob_result = checkedStorageRead(
						*db_, KeySchema::makeRelationalKey(q.table, pk));
					if (!blob_result) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						if (!storage_error) {
							storage_error.emplace(blob_result.error());
						}
						return;
					}
					const auto& blob = blob_result.value();
					if (!blob) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
						continue;
					}
					try { local_entities.emplace_back(BaseEntity::deserialize(pk, *blob)); }
					catch (...) {
         THEMIS_DEBUG("query_engine: unhandled exception caught");
						/**
						 * @brief Lk.
						 * @param[in] failed_deserialize_mutex Input parameter.
						 * @return Return value.
						 */
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
					}
				}
				batches[batch_idx] = std::move(local_entities);
				batches_completed[batch_idx] = 1;
			});
		}
	
		// Timeout enforcement via helper (Q1/REL-50)
		{
			const auto audit_config = snapshotAuditConfig();
			const auto or_entity_load_start = std::chrono::high_resolution_clock::now();
			tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "or_entity_loading");
			const auto or_entity_load_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::high_resolution_clock::now() - or_entity_load_start);

			if (audit_config.audit_logger) {
				audit_config.audit_logger->logEvent({
					{"event",                    "query_execution_phase"},
					{"phase",                    "or_entity_loading"},
					{"batch_count",              static_cast<int64_t>(batches.size())},
					{"total_entities",           static_cast<int64_t>(keys.size())},
					{"failed_deserialize_count", static_cast<int64_t>(failed_deserialize_pks.size())},
					{"elapsed_ms",               or_entity_load_elapsed.count()}
				});
			}
		}
		if (storage_error) {
			return Err<std::vector<BaseEntity>>(
				storage_error->code(), storage_error->context());
		}
		if (!failed_deserialize_pks.empty()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Entity hydration failed for " +
					std::to_string(failed_deserialize_pks.size()) + " indexed keys");
		}
		if (std::find(batches_completed.begin(), batches_completed.end(), 0) !=
			batches_completed.end()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Entity hydration task group did not complete; partial results discarded");
		}
		logSortedDeserializeFailures(failed_deserialize_pks, "executeOrEntitiesWithFallback");
		for (auto& batch : batches) {
			out.insert(out.end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
		}
	}

	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<std::string>>
QueryEngine::executeOrKeysWithFallback(
	const DisjunctiveQuery& q,
	bool optimize,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	const auto stopped = [&](StopReason reason) {
		if (stop_reason) *stop_reason = reason;
		return Err<std::vector<std::string>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			reason == StopReason::Cancelled
				? "OR query cancelled"
				: "OR query deadline exceeded");
	};
	if (q.disjuncts.empty()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"executeOrKeysWithFallback: no disjuncts");
	}
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	std::vector<std::vector<std::string>> lists;
	lists.reserve(q.disjuncts.size());
	for (const auto& disjunct : q.disjuncts) {
		StopReason disjunct_stop = StopReason::None;
		auto result = executeAndKeysWithFallback(
			disjunct, optimize, request, &disjunct_stop);
		if (disjunct_stop != StopReason::None) {
			return stopped(disjunct_stop);
		}
		if (request.shouldStop()) {
			return stopped(request.stopReason());
		}
		if (!result) {
			return Err<std::vector<std::string>>(
				result.error().code(),
				"executeOrKeysWithFallback: " + result.error().context());
		}
		std::sort(result->begin(), result->end());
		lists.emplace_back(std::move(*result));
	}
	auto keys = unionSortedLists_(std::move(lists));
	constexpr size_t kMaxResultSetSize = 1'000'000;
	if (keys.size() > kMaxResultSetSize) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Query result exceeded the maximum of " +
				std::to_string(kMaxResultSetSize) + " keys");
	}
	return Ok(std::move(keys));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeOrEntitiesWithFallback(
	const DisjunctiveQuery& q,
	bool optimize,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	StopReason keys_stop = StopReason::None;
	auto keys_result = executeOrKeysWithFallback(
		q, optimize, request, &keys_stop);
	if (stop_reason) {
		*stop_reason = keys_stop;
	}
	if (keys_stop != StopReason::None) {
		return Err<std::vector<BaseEntity>>(
			keys_stop == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			keys_stop == StopReason::Cancelled
				? "OR query cancelled"
				: "OR query deadline exceeded");
	}
	if (!keys_result) {
		return Err<std::vector<BaseEntity>>(
			keys_result.error().code(), keys_result.error().context());
	}

	std::vector<BaseEntity> entities;
	entities.reserve(keys_result->size());
	for (const auto& key : *keys_result) {
		ConjunctiveQuery key_query;
		key_query.table = q.table;
		key_query.pk_eq = key;
		StopReason entity_stop = StopReason::None;
		auto entity = executeAndEntities(key_query, request, &entity_stop);
		if (entity_stop != StopReason::None) {
			if (stop_reason) *stop_reason = entity_stop;
		}
		if (!entity) {
			return Err<std::vector<BaseEntity>>(
				entity.error().code(), entity.error().context());
		}
		if (entity->empty()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"Indexed OR primary key is absent from storage: " + key);
		}
		entities.emplace_back(std::move(entity->front()));
	}
	return Ok(std::move(entities));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeOrEntities(const DisjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeOrEntities");
	span.setAttribute("query.table", q.table);
	auto result = executeOrKeys(q);
	if (!result) {
		return Err<std::vector<BaseEntity>>(result.error().code(), result.error().context());
	}
	auto keys = std::move(*result);

	// Parallel entity loading (same logic as executeAndEntities)
	constexpr size_t PARALLEL_THRESHOLD = 100;
	constexpr size_t BATCH_SIZE = 50;

	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());

	if (keys.size() < PARALLEL_THRESHOLD) {
		for (const auto& pk : keys) {
			auto blob_result = checkedStorageRead(
				*db_, KeySchema::makeRelationalKey(q.table, pk));
			if (!blob_result) {
				return Err<std::vector<BaseEntity>>(
					blob_result.error().code(),
					blob_result.error().context());
			}
			const auto& blob = blob_result.value();
			if (!blob) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Indexed primary key is absent from storage: " + pk);
			}
			try {
				out.emplace_back(BaseEntity::deserialize(pk, *blob));
			} catch (const std::exception& error) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': " + error.what());
			} catch (...) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "'");
			}
		}
	} else {
		std::vector<std::vector<BaseEntity>> batches((keys.size() + BATCH_SIZE - 1) / BATCH_SIZE);
		std::vector<unsigned char> batches_completed(batches.size(), 0);
		std::vector<std::string> failed_deserialize_pks = {};

		failed_deserialize_pks.reserve(keys.size() / 10 + 1);
		std::mutex failed_deserialize_mutex = {};
		std::optional<Error> storage_error;
		tbb::task_group tg;

		for (size_t batch_idx = 0; batch_idx < batches.size(); ++batch_idx) {
			tg.run([this, &q, &keys, &batches, &batches_completed, batch_idx, BATCH_SIZE,
				&failed_deserialize_pks, &failed_deserialize_mutex,
				&storage_error]() {
				size_t start = batch_idx * BATCH_SIZE;
				size_t end = std::min(start + BATCH_SIZE, keys.size());
				std::vector<BaseEntity> local_entities;
				local_entities.reserve(end - start);

				for (size_t i = start; i < end; ++i) {
					const auto& pk = keys[i];
					auto blob_result = checkedStorageRead(
						*db_, KeySchema::makeRelationalKey(q.table, pk));
					if (!blob_result) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						if (!storage_error) {
							storage_error.emplace(blob_result.error());
						}
						return;
					}
					const auto& blob = blob_result.value();
					if (!blob) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
						continue;
					}
					try { local_entities.emplace_back(BaseEntity::deserialize(pk, *blob)); }
					catch (...) {
         THEMIS_DEBUG("query_engine: unhandled exception caught");
						/**
						 * @brief Lk.
						 * @param[in] failed_deserialize_mutex Input parameter.
						 * @return Return value.
						 */
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
					}
				}

				batches[batch_idx] = std::move(local_entities);
				batches_completed[batch_idx] = 1;
			});
		}
	
		// Timeout enforcement via helper (Q1/REL-50)
		{
			const auto audit_config = snapshotAuditConfig();
			const auto final_or_entity_start = std::chrono::high_resolution_clock::now();
			tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "final_or_entity_loading");
			const auto final_or_entity_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::high_resolution_clock::now() - final_or_entity_start);

			if (audit_config.audit_logger) {
				audit_config.audit_logger->logEvent({
					{"event",                    "query_execution_phase"},
					{"phase",                    "final_or_entity_loading"},
					{"batch_count",              static_cast<int64_t>(batches.size())},
					{"total_entities",           static_cast<int64_t>(keys.size())},
					{"failed_deserialize_count", static_cast<int64_t>(failed_deserialize_pks.size())},
					{"elapsed_ms",               final_or_entity_elapsed.count()}
				});
			}
		}

		if (storage_error) {
			return Err<std::vector<BaseEntity>>(
				storage_error->code(), storage_error->context());
		}
		if (!failed_deserialize_pks.empty()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Entity hydration failed for " +
					std::to_string(failed_deserialize_pks.size()) + " indexed keys");
		}
		if (std::find(batches_completed.begin(), batches_completed.end(), 0) !=
			batches_completed.end()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Entity hydration task group did not complete; partial results discarded");
		}
		logSortedDeserializeFailures(failed_deserialize_pks, "executeOrEntities");

		for (auto& batch : batches) {
			out.insert(out.end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
		}
	}

	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysSequential(const std::string& table,
									  const std::vector<PredicateEq>& orderedPredicates) const {
	using namespace themis::errors;
	auto span = Tracer::startSpan("QueryEngine.executeAndKeysSequential");
	span.setAttribute("query.table", table);
	span.setAttribute("query.eq_count", static_cast<int64_t>(orderedPredicates.size()));
	if (table.empty()) {
		return Err<std::vector<std::string>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
			"executeAndKeysSequential: table is empty");
	}
	if (orderedPredicates.empty()) {
		return Err<std::vector<std::string>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
			"executeAndKeysSequential: no predicates provided");
	}
	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + table
		);
	}

	// Starte mit erster Liste
	{
		auto child = Tracer::startSpan("index.scanEqual");
		child.setAttribute("index.table", table);
		child.setAttribute("index.column", orderedPredicates[0].column);
		auto [st0, baseTmp] = secIdx_->scanKeysEqual(table, orderedPredicates[0].column, orderedPredicates[0].value);
		if (!st0.ok) { 
			child.setStatus(false, st0.message); 
			return Err<std::vector<std::string>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("executeAndKeysSequential: {}", st0.message));
		}
		std::vector<std::string> base = std::move(baseTmp);
		tbb::parallel_sort(base.begin(), base.end());
		child.setAttribute("index.result_count", static_cast<int64_t>(base.size()));
		child.setStatus(true);
		if (base.empty()) { span.setStatus(true); return Ok(std::vector<std::string>{}); }
        
		std::vector<std::string> current = std::move(base);
		for (size_t i = 1; i < orderedPredicates.size(); ++i) {
			const auto& p = orderedPredicates[i];
			auto child2 = Tracer::startSpan("index.scanEqual");
			child2.setAttribute("index.table", table);
			child2.setAttribute("index.column", p.column);
			auto [st, keys] = secIdx_->scanKeysEqual(table, p.column, p.value);
			if (!st.ok) { 
				child2.setStatus(false, st.message); 
				return Err<std::vector<std::string>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
					fmt::format("executeAndKeysSequential: {}", st.message));
			}
			if (keys.empty()) { child2.setStatus(true); span.setStatus(true); return Ok(std::vector<std::string>{}); }
			tbb::parallel_sort(keys.begin(), keys.end());
			std::vector<std::string> tmp = {};

			tmp.reserve(std::min(current.size(), keys.size()));
			std::set_intersection(current.begin(), current.end(), keys.begin(), keys.end(), std::back_inserter(tmp));
			current.swap(tmp);
			child2.setAttribute("index.result_count", static_cast<int64_t>(current.size()));
			child2.setStatus(true);
			if (current.empty()) {
			  break;
			}
		}
		span.setAttribute("query.result_count", static_cast<int64_t>(current.size()));
		span.setStatus(true);
		return Ok(std::move(current));
	}
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysSequential(
	const std::string& table,
	const std::vector<PredicateEq>& orderedPredicates,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	StopReason local_stop_reason = StopReason::None;
	stop_reason = stop_reason ? stop_reason : &local_stop_reason;
	*stop_reason = StopReason::None;
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (*stop_reason != StopReason::None) {
			observed_stop_reason = *stop_reason;
			return true;
		}
		observed_stop_reason = request.stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = observed_stop_reason;
		}
		return true;
	};
	const auto stopped = [&]() {
		auto reason = observed_stop_reason;
		if (reason == StopReason::None && stop_reason) {
			reason = *stop_reason;
		}
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Sequential query cancelled"
			: "Sequential query deadline exceeded";
		return Err<std::vector<std::string>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (shouldStop()) {
		return stopped();
	}
	if (table.empty()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"executeAndKeysSequential: table is empty");
	}
	if (orderedPredicates.empty()) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"executeAndKeysSequential: no predicates provided");
	}
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + table);
	}
	if (shouldStop()) {
		return stopped();
	}

	auto [base_status, base_keys] = secIdx_->scanKeysEqual(
		table,
		orderedPredicates.front().column,
		orderedPredicates.front().value,
		request,
		stop_reason);
	if (shouldStop()) {
		return stopped();
	}
	if (!base_status.ok) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			fmt::format("executeAndKeysSequential: {}", base_status.message));
	}
	tbb::parallel_sort(base_keys.begin(), base_keys.end());
	if (shouldStop()) {
		return stopped();
	}
	if (base_keys.empty()) {
		return Ok(std::vector<std::string>{});
	}

	auto current = std::move(base_keys);
	for (size_t predicate_index = 1;
		 predicate_index < orderedPredicates.size(); ++predicate_index) {
		if (shouldStop()) {
			return stopped();
		}
		const auto& predicate = orderedPredicates[predicate_index];
		auto [status, keys] = secIdx_->scanKeysEqual(
			table, predicate.column, predicate.value, request, stop_reason);
		if (shouldStop()) {
			return stopped();
		}
		if (!status.ok) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("executeAndKeysSequential: {}", status.message));
		}
		if (keys.empty()) {
			return Ok(std::vector<std::string>{});
		}
		tbb::parallel_sort(keys.begin(), keys.end());
		if (shouldStop()) {
			return stopped();
		}

		std::vector<std::string> intersection;
		intersection.reserve(std::min(current.size(), keys.size()));
		size_t current_index = 0;
		size_t next_index = 0;
		size_t comparisons_since_poll = 0;
		while (current_index < current.size() && next_index < keys.size()) {
			if ((comparisons_since_poll++ & 63U) == 0U && shouldStop()) {
				return stopped();
			}
			if (current[current_index] < keys[next_index]) {
				++current_index;
			} else if (keys[next_index] < current[current_index]) {
				++next_index;
			} else {
				intersection.emplace_back(current[current_index]);
				++current_index;
				++next_index;
			}
		}
		current.swap(intersection);
		if (current.empty()) {
			break;
		}
	}
	if (shouldStop()) {
		return stopped();
	}
	return Ok(std::move(current));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesSequential(const std::string& table,
										  const std::vector<PredicateEq>& orderedPredicates) const {
	using namespace themis::errors;
	auto span = Tracer::startSpan("QueryEngine.executeAndEntitiesSequential");
	span.setAttribute("query.table", table);
	auto keysResult = executeAndKeysSequential(table, orderedPredicates);
	if (!keysResult) {
	  return Err<std::vector<BaseEntity>>(keysResult.error().code(), keysResult.error().message());
	}

	const auto& keys = *keysResult;

	// Paralleles Entity-Loading auch für Sequential-Variant
	constexpr size_t PARALLEL_THRESHOLD = 100;
	constexpr size_t BATCH_SIZE = 50;

	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());

	if (keys.size() < PARALLEL_THRESHOLD) {
		// Sequential für kleine Mengen
		for (const auto& pk : keys) {
			auto blob_result = checkedStorageRead(
				*db_, KeySchema::makeRelationalKey(table, pk));
			if (!blob_result) {
				return Err<std::vector<BaseEntity>>(
					blob_result.error().code(),
					blob_result.error().context());
			}
			const auto& blob = blob_result.value();
			if (!blob) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Indexed primary key is absent from storage: " + pk);
			}
			try {
				out.emplace_back(BaseEntity::deserialize(pk, *blob));
			} catch (const std::exception& error) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': " + error.what());
			} catch (...) {
				return Err<std::vector<BaseEntity>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "'");
			}
		}
	} else {
		// Parallel für große Mengen
		std::vector<std::vector<BaseEntity>> batches((keys.size() + BATCH_SIZE - 1) / BATCH_SIZE);
		std::vector<unsigned char> batches_completed(batches.size(), 0);
		std::vector<std::string> failed_deserialize_pks = {};

		failed_deserialize_pks.reserve(keys.size() / 10 + 1);
		std::mutex failed_deserialize_mutex = {};
		std::optional<Error> storage_error;
		tbb::task_group tg;

		for (size_t batch_idx = 0; batch_idx < batches.size(); ++batch_idx) {
			tg.run([this, &table, &keys, &batches, &batches_completed, batch_idx, BATCH_SIZE,
				&failed_deserialize_pks, &failed_deserialize_mutex,
				&storage_error]() {
				size_t start = batch_idx * BATCH_SIZE;
				size_t end = std::min(start + BATCH_SIZE, keys.size());
				std::vector<BaseEntity> local_entities;
				local_entities.reserve(end - start);

				for (size_t i = start; i < end; ++i) {
					const auto& pk = keys[i];
					auto blob_result = checkedStorageRead(
						*db_, KeySchema::makeRelationalKey(table, pk));
					if (!blob_result) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						if (!storage_error) {
							storage_error.emplace(blob_result.error());
						}
						return;
					}
					const auto& blob = blob_result.value();
					if (!blob) {
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
						continue;
					}
					try { local_entities.emplace_back(BaseEntity::deserialize(pk, *blob)); }
					catch (...) {
         THEMIS_DEBUG("query_engine: unhandled exception caught");
						/**
						 * @brief Lk.
						 * @param[in] failed_deserialize_mutex Input parameter.
						 * @return Return value.
						 */
						std::lock_guard<std::mutex> lk(failed_deserialize_mutex);
						failed_deserialize_pks.push_back(pk);
					}
				}

				batches[batch_idx] = std::move(local_entities);
				batches_completed[batch_idx] = 1;
			});
		}
			// Timeout enforcement via helper (Q1/REL-50)
			{
				const auto audit_config = snapshotAuditConfig();
				tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "sequential_entity_loading");
			}

		if (storage_error) {
			return Err<std::vector<BaseEntity>>(
				storage_error->code(), storage_error->context());
		}
		if (!failed_deserialize_pks.empty()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Entity hydration failed for " +
					std::to_string(failed_deserialize_pks.size()) + " indexed keys");
		}
		if (std::find(batches_completed.begin(), batches_completed.end(), 0) !=
			batches_completed.end()) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Entity hydration task group did not complete; partial results discarded");
		}
		logSortedDeserializeFailures(failed_deserialize_pks, "executeAndEntitiesSequential");

		// Merge batches
		for (auto& batch : batches) {
			out.insert(out.end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
		}
	}

	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesSequential(
	const std::string& table,
	const std::vector<PredicateEq>& orderedPredicates,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	const auto stopped = [&](StopReason reason) {
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Sequential query cancelled"
			: "Sequential query deadline exceeded";
		return Err<std::vector<BaseEntity>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	if (!db_) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"Storage backend not available");
	}

	auto keys_result = executeAndKeysSequential(
		table, orderedPredicates, request, stop_reason);
	if (!keys_result) {
		if (stop_reason && *stop_reason != StopReason::None) {
			return stopped(*stop_reason);
		}
		return Err<std::vector<BaseEntity>>(
			keys_result.error().code(), keys_result.error().context());
	}

	std::vector<BaseEntity> entities;
	entities.reserve(keys_result->size());
	for (size_t i = 0; i < keys_result->size(); ++i) {
		if ((i & 31U) == 0U && request.shouldStop()) {
			return stopped(request.stopReason());
		}
		const auto& pk = (*keys_result)[i];
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(table, pk));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (request.shouldStop()) {
			return stopped(request.stopReason());
		}
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Indexed primary key is absent from storage: " + pk);
		}
		try {
			entities.emplace_back(BaseEntity::deserialize(pk, *blob));
		} catch (const std::exception& error) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "': " + error.what());
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "'");
		}
	}
	if (request.shouldStop()) {
		return stopped(request.stopReason());
	}
	return Ok(std::move(entities));
}

Result<size_t>
QueryEngine::executeAndCount(const ConjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeAndCount");
	span.setAttribute("query.table", q.table);

	auto keysResult = executeAndKeys(q);
	if (!keysResult) {
		span.setStatus(false, keysResult.error().context());
		return Err<size_t>(keysResult.error().code(), keysResult.error().context());
	}

	const size_t count = (keysResult.value()).size();
	span.setAttribute("query.result_count", static_cast<int64_t>(count));
	span.setStatus(true);
	return Ok(count);
}

} // namespace query
} // namespace themis

// Out-of-line EvaluationContext CTE helpers
namespace themis {
namespace query {
/**
 * @brief Store CTE.
 * @param[in] name Input parameter.
 * @param[in] results Input parameter.
 * @details Calls: store(), std::move().
 */
void QueryEngine::EvaluationContext::storeCTE(const std::string& name, std::vector<nlohmann::json> results) {
	// Prefer cache if available; fall back to in-memory map
	if (cte_cache) {
		cte_cache->store(name, std::move(results));
		return;
	}

	cte_results[name] = std::move(results);
}

std::optional<std::vector<nlohmann::json>> QueryEngine::EvaluationContext::getCTE(const std::string& name) const {
	// Prefer cache lookup first (may transparently load spilled results)
	if (cte_cache) {
		auto cached = cte_cache->get(name);
		if (cached) {
		  return cached;
		}
	}

	auto it = cte_results.find(name);
	if (it != cte_results.end()) {
	  return it->second;
	}

	if (parent) {
	  return parent->getCTE(name);
	}

	return std::nullopt;
}

/**
 * @brief Qe to Number.
 * @param[in] v Input parameter.
 * @return Return value.
 * @details Calls: is_number(), is_boolean(), is_string(), std::stod().
 */
static double qe_toNumber(const nlohmann::json& v) {
	if (v.is_number()) {
	  return v.get<double>();
	}
	if (v.is_boolean()) {
	  return v.get<bool>() ? 1.0 : 0.0;
	}
	if (v.is_string()) {
		try { return std::stod(v.get<std::string>()); } catch (...) { return 0.0; }
	}
	return 0.0;
}

/**
 * @brief Qe to Bool.
 * @param[in] v Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: is_boolean(), is_number(), is_string(), empty(), is_array(), is_object().
 */
static bool qe_toBool(const nlohmann::json& v) {
	if (v.is_boolean()) {
	  return v.get<bool>();
	}
	if (v.is_number()) {
	  return v.get<double>() != 0.0;
	}
	if (v.is_string()) {
	  return !v.get<std::string>().empty();
	}
	if (v.is_array() || v.is_object()) {
	  return !v.empty();
	}
	return false;
}

/**
 * @brief Qe get Nested.
 * @param[in] base Input parameter.
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: is_object(), find(), end(), is_array(), std::stoull(), size().
 */
static nlohmann::json qe_getNested(const nlohmann::json& base, const std::vector<std::string>& path) {
	const nlohmann::json* current = &base;
	for (const auto& key : path) {
		if (current->is_object()) {
			auto it = current->find(key);
			if (it == current->end()) {
			  return nullptr;
			}
			current = &(*it);
		} else if (current->is_array()) {
			try {
				size_t idx = static_cast<size_t>(std::stoull(key));
				if (idx < current->size()) {
					current = &((*current)[idx]);
				} else {
					return nullptr;
				}
			} catch (...) { return nullptr; }
		} else {
			return nullptr;
		}
	}
	return *current;
}

/**
 * @brief Qe eval Expr.
 * @param[in] expr Input parameter.
 * @param[in] ctx Input parameter.
 * @return Return value.
 */
static Result<nlohmann::json> qe_evalExpr(const std::shared_ptr<themis::query::Expression>& expr,
								  const themis::query::QueryEngine::EvaluationContext& ctx);

/**
 * @brief Qe eval Function.
 * @param[in] funcName Input parameter.
 * @param[in] args Input parameter.
 * @param[in] ctx Input parameter.
 * @return Return value.
 * @details Calls: qe_evalExpr(), size(), fmt::format(), evalArg(), value(), is_string(), Ok(), nlohmann::json().
 */
static Result<nlohmann::json> qe_evalFunction(const std::string& funcName,
									  const std::vector<std::shared_ptr<themis::query::Expression>>& args,
									  const themis::query::QueryEngine::EvaluationContext& ctx) {
	using namespace themis::query;
	using namespace themis::errors;
	auto evalArg = [&]([[maybe_unused]] size_t i) -> Result<nlohmann::json> { return qe_evalExpr(args[i], ctx); };

	// Basic string/number functions (subset, mirroring LetEvaluator)
	if (funcName == "LENGTH") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("LENGTH expects 1 argument, got {}",args.size()));
		}
		auto v = evalArg(0);
		if (!v) {
		  return v;
		}
		if (v.value().is_string()) {
		  return Ok(nlohmann::json(v.value().get<std::string>().length()));
		}
		if (v.value().is_array() || v.value().is_object()) {
		  return Ok(nlohmann::json(v.value().size()));
		}
		return Ok(nlohmann::json(0));
	}
	if (funcName == "CONCAT") {
		std::string out = {};
		for (size_t i = 0; i < args.size(); ++i) {
			auto v = evalArg(i);
			if (!v) {
			  return v;
			}
			out += v.value().is_string() ? v.value().get<std::string>() : v.value().dump();
		}
		return Ok(nlohmann::json(out));
	}
	if (funcName == "SUBSTRING") {
		if (args.size() < 2 || args.size() > 3) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("SUBSTRING expects 2 or 3 arguments, got {}",args.size()));
		}
		auto s = evalArg(0);
		if (!s) {
		  return s;
		}
		auto st = evalArg(1);
		if (!st) {
		  return st;
		}
		if (!s.value().is_string()) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, 
				"SUBSTRING expects string as first argument");
		}
		std::string sv = s.value().get<std::string>();
		// Clamp negative/out-of-range doubles to [0,sv.size()] before narrowing to
		// size_t; a raw static_cast of a negative double is implementation-defined UB.
		const double startD = qe_toNumber(*st);
		size_t startIdx = (startD <= 0.0) ? 0 :
			(startD >= static_cast<double>(sv.size())) ?sv.size() :
			static_cast<size_t>(startD);
		if (startIdx >= sv.size()) {
		  return Ok(nlohmann::json(""));
		}
		if (args.size() == 3) {
			auto lenRes = evalArg(2);
			if (!lenRes) {
			  return lenRes;
			}
			const double lenD = qe_toNumber(*lenRes);
			size_t len = (lenD <= 0.0) ? 0 :
				(lenD >= static_cast<double>(sv.size())) ?sv.size() :
				static_cast<size_t>(lenD);
			return Ok(nlohmann::json(sv.substr(startIdx, len)));
		}
		return Ok(nlohmann::json(sv.substr(startIdx)));
	}
	if (funcName == "UPPER" || funcName == "LOWER") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("{} expects 1 argument, got {}", funcName,args.size()));
		}
		auto v = evalArg(0);
		if (!v) {
		  return v;
		}
		if (!v.value().is_string()) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, 
				fmt::format("{} expects string argument", funcName));
		}
		std::string s = v.value().get<std::string>();
		if (funcName == "UPPER") {
		  std::transform(s.begin(), s.end(), s.begin(), ::toupper);
		}
		else std::transform(s.begin(), s.end(), s.begin(), ::tolower);
		return Ok(nlohmann::json(s));
	}
	if (funcName == "ABS" || funcName == "CEIL" || funcName == "FLOOR" || funcName == "ROUND") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("{} expects 1 argument, got {}", funcName,args.size()));
		}
		auto argRes = evalArg(0);
		if (!argRes) {
		  return argRes;
		}
		double x = qe_toNumber(*argRes);
		if (funcName == "ABS") {
		  return Ok(nlohmann::json(std::abs(x)));
		}
		if (funcName == "CEIL") {
		  return Ok(nlohmann::json(std::ceil(x)));
		}
		if (funcName == "FLOOR") {
		  return Ok(nlohmann::json(std::floor(x)));
		}
		return Ok(nlohmann::json(std::round(x)));
	}
	if (funcName == "MIN" || funcName == "MAX") {
		if (args.empty()) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
				fmt::format("{} expects at least 1 argument", funcName));
		}
		auto arg0 = evalArg(0);
		if (!arg0) {
		  return arg0;
		}
		double val = qe_toNumber(*arg0);
		for (size_t i = 1; i < args.size(); ++i) {
			auto argRes = evalArg(i);
			if (!argRes) {
			  return argRes;
			}
			double x = qe_toNumber(*argRes);
			if (funcName == "MIN") {
				val = std::min(val, x);
			} else {
				val = std::max(val, x);
			}
		}
		return Ok(nlohmann::json(val));
	}

	// ================= SPATIAL (ST_*) =================
	if (funcName == "ST_Point") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Point expects 2 arguments, got {}",args.size()));
		}
		auto arg0 = evalArg(0);
		if (!arg0) {
		  return arg0;
		}
		auto arg1 = evalArg(1);
		if (!arg1) {
		  return arg1;
		}
		double x = qe_toNumber(*arg0);
		double y = qe_toNumber(*arg1);
		nlohmann::json g; g["type"] = "Point"; g["coordinates"] = {x, y};
		return Ok(nlohmann::json(g));
	}

	if (funcName == "ST_AsGeoJSON") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_AsGeoJSON expects 1 argument, got {}",args.size()));
		}
		auto geomRes = evalArg(0);
		if (!geomRes) {
		  return geomRes;
		}
		auto geom = *geomRes;
		// Accept any GeoJSON object (all types: coordinates-based or geometries-based)
		if (geom.is_object() && geom.contains("type")) {
			return Ok(nlohmann::json(geom.dump()));
		}
		if (geom.is_string()) {
			std::string ewkbStr = geom.get<std::string>();
			std::vector<uint8_t> ewkb(ewkbStr.begin(), ewkbStr.end());
			try {
				auto geomInfo = geo::EWKBParser::parse(ewkb);
				return Ok(nlohmann::json(geo::EWKBParser::toGeoJSON(geomInfo)));
			} catch (const std::exception& e) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					fmt::format("ST_AsGeoJSON: Failed to parse EWKB: {}", e.what()));
			}
		}
		return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
			"ST_AsGeoJSON: Argument must be GeoJSON object or EWKB binary");
	}

	if (funcName == "ST_Distance") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Distance expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		auto extractPoint = [](const nlohmann::json& g) -> Result<std::pair<double,double>> {
			if (g.is_object() && g.contains("type") && g["type"]=="Point" && g.contains("coordinates") && g["coordinates"].size()>=2) {
				return Ok(std::pair<double,double>(g["coordinates"][0].get<double>(), g["coordinates"][1].get<double>()));
			}
			return Err<std::pair<double,double>>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Distance: Expected Point geometry");
		};
		auto p1 = extractPoint(g1);
		if (!p1) {
		  return Err<nlohmann::json>(p1.error().code(), p1.error().message());
		}
		auto p2 = extractPoint(g2);
		if (!p2) {
		  return Err<nlohmann::json>(p2.error().code(), p2.error().message());
		}
		auto [x1,y1] = *p1;
		auto [x2,y2] = *p2;
		double dx=x2-x1, dy=y2-y1; double distance = std::sqrt(dx*dx+dy*dy);
		auto looksLikeDegrees = [](double lon, double lat) { return lon >= -180.0 && lon <= 180.0 && lat >= -90.0 && lat <= 90.0; };
		if ((looksLikeDegrees(x1, y1) && looksLikeDegrees(x2, y2)) && (std::abs(dx) > 5.0 || std::abs(dy) > 5.0)) {
			constexpr double kEarthRadiusKm = 6371.0;
			auto deg2rad = []([[maybe_unused]] double d){ return d * std::numbers::pi_v<double> / 180.0; };
			double lat1 = deg2rad(y1), lon1 = deg2rad(x1); double lat2 = deg2rad(y2), lon2 = deg2rad(x2);
			double dlat = lat2 - lat1; double dlon = lon2 - lon1;
			double a = std::sin(dlat/2.0)*std::sin(dlat/2.0) + std::cos(lat1)*std::cos(lat2)*std::sin(dlon/2.0)*std::sin(dlon/2.0);
			double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a)); double km = kEarthRadiusKm * c;
			constexpr double kKmPerDegreeApprox = 59.0;
			return Ok(nlohmann::json(km / kKmPerDegreeApprox));
		}
		return Ok(nlohmann::json(distance));
	}

	if (funcName == "ST_GeomFromGeoJSON") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_GeomFromGeoJSON expects 1 argument, got {}",args.size()));
		}
		auto jsonArgRes = evalArg(0);
		if (!jsonArgRes) {
		  return jsonArgRes;
		}
		auto jsonArg = *jsonArgRes;
		if (jsonArg.is_object() && jsonArg.contains("type") && jsonArg.contains("coordinates")) {
			return Ok(nlohmann::json(jsonArg));
		}
		if (jsonArg.is_string()) {
			std::string jsonStr = jsonArg.get<std::string>();
			try {
				nlohmann::json geojson = nlohmann::json::parse(jsonStr);
				if (!geojson.is_object() || !geojson.contains("type") || !geojson.contains("coordinates")) {
					return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
						"Invalid GeoJSON: must have 'type' and 'coordinates'");
				}
				return Ok(nlohmann::json(geojson));
			} catch (const std::exception& e) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					fmt::format("ST_GeomFromGeoJSON: Failed to parse JSON: {}", e.what()));
			}
		}
		return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
			"ST_GeomFromGeoJSON: Argument must be GeoJSON object or JSON string");
	}

	if (funcName == "ST_Intersects") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Intersects expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		auto extractPoint = [](const nlohmann::json& g) -> Result<std::pair<double,double>> {
			if (g.is_object() && g.contains("type") && g["type"]=="Point" && g.contains("coordinates") && g["coordinates"].size()>=2) {
				return Ok(std::pair<double,double>(g["coordinates"][0].get<double>(), g["coordinates"][1].get<double>()));
			}
			return Err<std::pair<double,double>>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Intersects: Expected Point geometry");
		};
		auto p1 = extractPoint(g1);
		if (!p1) {
		  return Err<nlohmann::json>(p1.error().code(), p1.error().message());
		}
		auto p2 = extractPoint(g2);
		if (!p2) {
		  return Err<nlohmann::json>(p2.error().code(), p2.error().message());
		}
		auto [x1,y1] = *p1;
		auto [x2,y2] = *p2;
		const double eps=1e-5;
		return Ok(nlohmann::json(std::abs(x1-x2)<eps && std::abs(y1-y2)<eps));
	}

	if (funcName == "ST_Within") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Within expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		std::function<Result<std::pair<double,double>>(const nlohmann::json&)> extractPoint = [&]([[maybe_unused]] const nlohmann::json& g) -> Result<std::pair<double,double>> {
			if (g.is_string()) {
				try {
					auto parseRes = nlohmann::json::parse(g.get<std::string>());
					return extractPoint(parseRes);
				} catch (const std::exception& e) {
					// Parse failed, continue to other checks
					spdlog::debug("ST_Within extractPoint: Failed to parse string as JSON - {}", e.what());
				}
			}
			if (g.is_array() && g.size() >= 2) {
				double x = g[0].get<double>();
				double y = g[1].get<double>();
				return Ok(std::pair<double,double>{x,y});
			}
			if (g.is_object() && g.contains("type") && g["type"] == "Point" && g.contains("coordinates")) {
				auto coords = g["coordinates"];
				if (coords.is_array() && coords.size() >= 2) {
					double x = coords[0].get<double>();
					double y = coords[1].get<double>();
					return Ok(std::pair<double,double>{x,y});
				}
			}
			return Err<std::pair<double,double>>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Within: Expected Point geometry");
		};

		std::function<Result<utils::geo::MBR>(const nlohmann::json&)> extractMBR = [&]([[maybe_unused]] const nlohmann::json& g) -> Result<utils::geo::MBR> {
			if (g.is_string()) {
				try {
					auto parsed = nlohmann::json::parse(g.get<std::string>());
					return extractMBR(parsed);
				} catch (const std::exception& e) {
					// Parse failed, log and continue to other checks
					spdlog::debug("ST_Within extractMBR: Failed to parse string as JSON - {}", e.what());
				}
			}
			if (g.is_array() && g.size() == 4) {
				return Ok(utils::geo::MBR{ g[0].get<double>(), g[1].get<double>(), g[2].get<double>(), g[3].get<double>() });
			}
			if (g.is_object() && g.contains("type")) {
				std::string t = g["type"];
				if (t == "Point" && g.contains("coordinates") && g["coordinates"].size() >= 2) {
					double x = g["coordinates"][0].get<double>();
					double y = g["coordinates"][1].get<double>();
					return Ok(utils::geo::MBR{x,y,x,y});
				}
				if (t == "Polygon" && g.contains("coordinates")) {
					const auto& rings = g["coordinates"];
					if (rings.is_array() && !rings.empty()) {
						const auto& ext = rings[0];
						double minx=std::numeric_limits<double>::max(), miny=std::numeric_limits<double>::max();
						double maxx=std::numeric_limits<double>::lowest(), maxy=std::numeric_limits<double>::lowest();
						for (const auto& c : ext) if (c.is_array() && c.size()>=2) {
							double x=c[0].get<double>(), y=c[1].get<double>();
							minx=std::min(minx,x); miny=std::min(miny,y); maxx=std::max(maxx,x); maxy=std::max(maxy,y);
						}
						return Ok(utils::geo::MBR{minx,miny,maxx,maxy});
					}
				}
			}
			return Err<utils::geo::MBR>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Within: Could not extract MBR");
		};

		auto pRes = extractPoint(g1);
		if (!pRes) {
		  return Err<nlohmann::json>(pRes.error().code(), pRes.error().message());
		}
		auto mRes = extractMBR(g2);
		if (!mRes) {
			spdlog::warn("[SECURITY] ST_Within: Failed to extract MBR from geometry arg — "
			             "failing closed (no record passes broken spatial filter). Error: {}",
			             mRes.error().message());
			return Ok(nlohmann::json(false));  // fail-closed: skip record on parse error
		}
		auto p = *pRes;
		auto m = *mRes;
		return Ok(nlohmann::json(p.first>=m.minx && p.first<=m.maxx && p.second>=m.miny && p.second<=m.maxy));
	}

	if (funcName == "ST_Contains") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Contains expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		auto extractMBR = [](const nlohmann::json& g) -> Result<utils::geo::MBR> {
			if (g.is_object() && g.contains("type")) {
				std::string t=g["type"];
				if (t=="Point" && g.contains("coordinates") && g["coordinates"].size()>=2) {
					double x=g["coordinates"][0].get<double>(), y=g["coordinates"][1].get<double>();
					return Ok(utils::geo::MBR{x,y,x,y});
				}
				if (t=="Polygon" && g.contains("coordinates")) {
					const auto& rings=g["coordinates"];
					if (rings.is_array() && !rings.empty()) {
						const auto& ext=rings[0];
						double minx=std::numeric_limits<double>::max(), miny=std::numeric_limits<double>::max();
						double maxx=std::numeric_limits<double>::lowest(), maxy=std::numeric_limits<double>::lowest();
						for (const auto& c : ext) if (c.is_array() && c.size()>=2) {
							double x=c[0].get<double>(), y=c[1].get<double>();
							minx=std::min(minx,x); miny=std::min(miny,y); maxx=std::max(maxx,x); maxy=std::max(maxy,y);
						}
						return Ok(utils::geo::MBR{minx,miny,maxx,maxy});
					}
				}
			}
			return Err<utils::geo::MBR>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Contains: Could not extract MBR");
		};
		auto m1Res = extractMBR(g1);
		if (!m1Res) {
		  return Err<nlohmann::json>(m1Res.error().code(), m1Res.error().message());
		}
		auto m2Res = extractMBR(g2);
		if (!m2Res) {
		  return Err<nlohmann::json>(m2Res.error().code(), m2Res.error().message());
		}
		auto m1 = *m1Res;
		auto m2 = *m2Res;
		return Ok(nlohmann::json(m2.minx>=m1.minx && m2.maxx<=m1.maxx && m2.miny>=m1.miny && m2.maxy<=m1.maxy));
	}

	if (funcName == "ST_DWithin") {
		if (args.size() != 3) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_DWithin expects 3 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto maxdRes = evalArg(2);
		if (!maxdRes) {
		  return maxdRes;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		double maxd = qe_toNumber(*maxdRes);
		auto extractPoint = [](const nlohmann::json& g) -> Result<std::pair<double,double>> {
			if (g.is_object() && g.contains("type") && g["type"]=="Point" && g.contains("coordinates") && g["coordinates"].size()>=2) {
				return Ok(std::pair<double,double>(g["coordinates"][0].get<double>(), g["coordinates"][1].get<double>()));
			}
			return Err<std::pair<double,double>>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_DWithin: Expected Point geometry");
		};
		auto p1 = extractPoint(g1);
		if (!p1) {
		  return Err<nlohmann::json>(p1.error().code(), p1.error().message());
		}
		auto p2 = extractPoint(g2);
		if (!p2) {
		  return Err<nlohmann::json>(p2.error().code(), p2.error().message());
		}
		auto [x1,y1] = *p1;
		auto [x2,y2] = *p2;
		double dx=x2-x1, dy=y2-y1; double d=std::sqrt(dx*dx+dy*dy);
		return Ok(nlohmann::json(d <= maxd));
	}

	if (funcName == "ST_HasZ") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_HasZ expects 1 argument, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto g = *gRes;
		if (g.is_object() && g.contains("type") && g.contains("coordinates")) {
			const auto& c = g["coordinates"]; std::string t = g["type"];
			if (t=="Point" && c.is_array() && c.size()>=3) {
			  return Ok(nlohmann::json(true));
			}
			if (((t=="LineString" || t=="MultiPoint")) && c.is_array() && !c.empty() && c[0].is_array() && c[0].size()>=3) {
			  return Ok(nlohmann::json(true));
			}
			if (t=="Polygon" && c.is_array() && !c.empty() && c[0].is_array() && !c[0].empty() && c[0][0].is_array() && c[0][0].size()>=3) {
			  return Ok(nlohmann::json(true));
			}
		}
		return Ok(nlohmann::json(false));
	}

	if (funcName == "ST_Z") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Z expects 1 argument, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto g = *gRes;
		if (g.is_object() && g.contains("type") && g["type"]=="Point" && g.contains("coordinates") && g["coordinates"].is_array() && g["coordinates"].size()>=3) {
			return Ok(nlohmann::json(g["coordinates"][2]));
		}
		return Ok(nlohmann::json(nullptr));
	}

	if (funcName == "ST_ZMin" || funcName == "ST_ZMax") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("{} expects 1 argument, got {}", funcName,args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto g = *gRes;
		if (!g.is_object() || !g.contains("type") || !g.contains("coordinates")) {
			return Ok(nlohmann::json(nullptr));
		}
		std::string t = g["type"]; const auto& coords = g["coordinates"];
		double acc = (funcName=="ST_ZMin") ? std::numeric_limits<double>::max() : std::numeric_limits<double>::lowest();
		bool hasZ=false;
		auto upd = [&]([[maybe_unused]] double z){ if (funcName=="ST_ZMin") acc = std::min(acc, z); else acc = std::max(acc, z); hasZ=true; };
		if (t=="Point" && coords.is_array() && coords.size()>=3) {
			return Ok(nlohmann::json(coords[2]));
		}
		if (((t=="LineString" || t=="MultiPoint")) && coords.is_array()) {
			for (const auto& pt : coords) {
			  if (pt.is_array() && pt.size()>=3) upd(pt[2].get<double>());
			}
		} else if (t=="Polygon" && coords.is_array()) {
			for (const auto& ring : coords) {
			  if (ring.is_array()) for (const auto& pt : ring) if (pt.is_array() && pt.size()>=3) upd(pt[2].get<double>());
			}
		}
		return Ok(hasZ ? nlohmann::json(acc) : nlohmann::json(nullptr));
	}

	if (funcName == "ST_GeomFromText") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_GeomFromText expects 1 argument, got {}",args.size()));
		}
		auto wRes = evalArg(0);
		if (!wRes) {
		  return wRes;
		}
		auto w = *wRes;
		if (!w.is_string()) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
				"ST_GeomFromText: Argument must be WKT string");
		}
		std::string wkt = w.get<std::string>();
		auto trim = [](std::string s){ s.erase(0, s.find_first_not_of(" \t\n\r")); s.erase(s.find_last_not_of(" \t\n\r")+1); return s; };
		std::string u = trim(wkt); std::string up=u; std::transform(up.begin(), up.end(), up.begin(), ::toupper);
		nlohmann::json geojson;
		if (up.rfind("POINT",0)==0) {
			size_t a=up.find('('), b=up.find(')');
			if (a==std::string::npos||b==std::string::npos) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Invalid POINT WKT");
			}
			std::string coords = u.substr(a+1, b-a-1);
			std::istringstream iss(coords); double x,y,z;
			if (!(iss>>x>>y)) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Invalid POINT coords");
			}
			geojson["type"]="Point"; if (iss>>z) geojson["coordinates"]={x,y,z}; else geojson["coordinates"]={x,y};
			return Ok(nlohmann::json(geojson));
		}
		if (up.rfind("LINESTRING",0)==0) {
			size_t a=up.find('('), b=up.find(')');
			if (a==std::string::npos||b==std::string::npos) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Invalid LINESTRING WKT");
			}
			std::string coordsStr = u.substr(a+1, b-a-1);
			std::replace(coordsStr.begin(), coordsStr.end(), ',', ' ');
			std::istringstream iss(coordsStr); nlohmann::json arr = nlohmann::json::array(); double x,y,z;
			while (iss>>x>>y) { if (iss>>z) arr.emplace_back(nlohmann::json::array({x,y,z})); else arr.emplace_back(nlohmann::json::array({x,y})); }
			geojson["type"]="LineString"; geojson["coordinates"]=arr;
			return Ok(nlohmann::json(geojson));
		}
		if (up.rfind("POLYGON",0)==0) {
			size_t a=up.find("(("), b=up.find("))");
			if (a==std::string::npos||b==std::string::npos || b<=a+1) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Invalid POLYGON WKT");
			}
			std::string inner = u.substr(a+2, b-(a+2));
			nlohmann::json ring = nlohmann::json::array();
			std::stringstream ringStream(inner);
			std::string pointToken = {};
			while (std::getline(ringStream, pointToken, ',')) {
				pointToken = trim(pointToken);
				if (pointToken.empty()) {
				  continue;
				}
				std::istringstream pointIss(pointToken);
				double x, y, z;
				if (!(pointIss >> x >> y)) {
					continue;
				}
				if (pointIss >> z) {
					ring.emplace_back(nlohmann::json::array({x, y, z}));
				} else {
					ring.emplace_back(nlohmann::json::array({x, y}));
				}
			}
			if (ring.empty()) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Invalid POLYGON coords");
			}
			nlohmann::json coords = nlohmann::json::array(); coords.emplace_back(std::move(ring));
			nlohmann::json poly; poly["type"]="Polygon"; poly["coordinates"]=coords;
			return Ok(nlohmann::json(poly));
		}
		return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"ST_GeomFromText: Unsupported WKT (POINT, LINESTRING, POLYGON)");
	}

	if (funcName == "ST_AsText") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_AsText expects 1 argument, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto g = *gRes;
		if (!g.is_object() || !g.contains("type") || !g.contains("coordinates")) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
				"ST_AsText: Invalid geometry object");
		}
		std::string t = g["type"]; const auto& c = g["coordinates"]; std::ostringstream wkt;
		if (t=="Point") {
			if (!c.is_array() || c.size()<2) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_AsText: Invalid Point");
			}
			wkt<<"POINT("<<c[0].get<double>()<<" "<<c[1].get<double>(); if (c.size() >=3) wkt<<" "<<c[2].get<double>(); wkt<<")";
			return Ok(nlohmann::json(wkt.str()));
		} else if (t=="LineString") {
			if (!c.is_array()||c.empty()) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_AsText: Invalid LineString");
			}
			wkt<<"LINESTRING("; for (size_t i = 0; i < c.size();++i){ if(i>0) wkt<<","; const auto& pt=c[i]; wkt<<pt[0].get<double>()<<" "<<pt[1].get<double>(); if (pt.size() >=3) wkt<<" "<<pt[2].get<double>(); } wkt<<")";
			return Ok(nlohmann::json(wkt.str()));
		} else if (t=="Polygon") {
			if (!c.is_array()||c.empty()) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_AsText: Invalid Polygon");
			}
			wkt<<"POLYGON("; for (size_t r = 0; r < c.size();++r){ if(r>0) wkt<<","; wkt<<"("; const auto& ring=c[r]; for (size_t i = 0; i < ring.size();++i){ if(i>0) wkt<<","; const auto& pt=ring[i]; wkt<<pt[0].get<double>()<<" "<<pt[1].get<double>(); if (pt.size() >=3) wkt<<" "<<pt[2].get<double>(); } wkt<<")"; } wkt<<")";
			return Ok(nlohmann::json(wkt.str()));
		}
		return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"ST_AsText: Unsupported geometry type");
	}

	if (funcName == "ST_3DDistance") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_3DDistance expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		auto extract = [](const nlohmann::json& g) -> Result<std::tuple<double,double,double>> {
			if (g.is_object() && g.contains("type") && g["type"]=="Point" && g.contains("coordinates") && g["coordinates"].is_array()) {
				const auto& a=g["coordinates"]; if (a.size() >=2) { double x=a[0].get<double>(), y=a[1].get<double>(); double z = a.size() >=3 ? a[2].get<double>() : 0.0; return Ok(std::tuple<double,double,double>(x,y,z)); }
			}
			return Err<std::tuple<double,double,double>>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_3DDistance: Expected Point");
		};
		auto p1 = extract(g1);
		if (!p1) {
		  return Err<nlohmann::json>(p1.error().code(), p1.error().message());
		}
		auto p2 = extract(g2);
		if (!p2) {
		  return Err<nlohmann::json>(p2.error().code(), p2.error().message());
		}
		auto [x1,y1,z1] = *p1;
		auto [x2,y2,z2] = *p2;
		double dx=x2-x1, dy=y2-y1, dz=z2-z1;
		return Ok(nlohmann::json(std::sqrt(dx*dx+dy*dy+dz*dz)));
	}

	if (funcName == "ST_Force2D") {
		if (args.size() != 1) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Force2D expects 1 argument, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto g = *gRes;
		if (!g.is_object() || !g.contains("type") || !g.contains("coordinates")) {
			return Ok(nlohmann::json(g));
		}
		nlohmann::json result = g; std::string t=g["type"];
		auto strip2D = [](const nlohmann::json& coord){ if (coord.is_array() && coord.size()>=2) return nlohmann::json::array({coord[0], coord[1]}); return coord; };
		if (t=="Point") {
		  result["coordinates"]=strip2D(g["coordinates"]);
		}
		else if (t=="LineString"||t=="MultiPoint") { nlohmann::json nc=nlohmann::json::array(); for (const auto& pt : g["coordinates"]) nc.push_back(strip2D(pt)); result["coordinates"]=nc; }
		else if (t=="Polygon"||t=="MultiLineString") { nlohmann::json nr=nlohmann::json::array(); for (const auto& ring : g["coordinates"]) { nlohmann::json r=nlohmann::json::array(); for (const auto& pt : ring) r.push_back(strip2D(pt)); nr.push_back(r);} result["coordinates"]=nr; }
		return Ok(nlohmann::json(result));
	}

	if (funcName == "ST_ZBetween") {
		if (args.size() != 3) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_ZBetween expects 3 arguments, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto zminRes = evalArg(1);
		if (!zminRes) {
		  return zminRes;
		}
		auto zmaxRes = evalArg(2);
		if (!zmaxRes) {
		  return zmaxRes;
		}
		auto g = *gRes;
		double zmin = qe_toNumber(*zminRes);
		double zmax = qe_toNumber(*zmaxRes);
		if (!g.is_object() || !g.contains("type") || !g.contains("coordinates")) {
			return Ok(nlohmann::json(false));
		}
		std::string t=g["type"]; const auto& c=g["coordinates"]; auto inRange=[&]([[maybe_unused]] double z){ return z>=zmin && z<=zmax; };
		if (t=="Point") { if (c.is_array() && c.size()>=3) return Ok(nlohmann::json(inRange(c[2].get<double>()))); return Ok(nlohmann::json(false)); }
		if ((t=="LineString" || t=="MultiPoint")) { if (c.is_array()) { for (const auto& pt : c) if (pt.is_array() && pt.size()>=3 && inRange(pt[2].get<double>())) return Ok(nlohmann::json(true)); } return Ok(nlohmann::json(false)); }
		if ((t=="Polygon" || t=="MultiLineString")) { if (c.is_array()) { for (const auto& ring : c) if (ring.is_array()) for (const auto& pt : ring) if (pt.is_array() && pt.size()>=3 && inRange(pt[2].get<double>())) return Ok(nlohmann::json(true)); } return Ok(nlohmann::json(false)); }
		return Ok(nlohmann::json(false));
	}

	if (funcName == "ST_Buffer") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Buffer expects 2 arguments, got {}",args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto distRes = evalArg(1);
		if (!distRes) {
		  return distRes;
		}
		auto g = *gRes;
		double dist = qe_toNumber(*distRes);
		if (!g.is_object() || !g.contains("type") || !g.contains("coordinates")) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
				"ST_Buffer: invalid geometry");
		}
		std::string t=g["type"];
		if (t=="Point") {
			const auto& c=g["coordinates"];
			if (!c.is_array()|| c.size()<2) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
					"ST_Buffer: invalid Point");
			}
			double x=c[0].get<double>(), y=c[1].get<double>();
			nlohmann::json ring = nlohmann::json::array({ {x-dist,y-dist},{x+dist,y-dist},{x+dist,y+dist},{x-dist,y+dist},{x-dist,y-dist} });
			nlohmann::json poly; poly["type"]="Polygon"; poly["coordinates"]=nlohmann::json::array({ring});
			return Ok(nlohmann::json(poly));
		}
		if (t=="Polygon") {
			const auto& rings=g["coordinates"];
			if (!rings.is_array()||rings.empty()) {
				return Err<nlohmann::json>(ErrorCode::ERR_QUERY_TYPE_MISMATCH,
					"ST_Buffer: invalid Polygon");
			}
			const auto& ext=rings[0]; double minx=std::numeric_limits<double>::max(), miny=std::numeric_limits<double>::max(); double maxx=std::numeric_limits<double>::lowest(), maxy=std::numeric_limits<double>::lowest();
			for (const auto& pt : ext) if (pt.is_array()&&pt.size() >=2){ double x=pt[0].get<double>(), y=pt[1].get<double>(); minx=std::min(minx,x); miny=std::min(miny,y); maxx=std::max(maxx,x); maxy=std::max(maxy,y);} 
			minx-=dist; miny-=dist; maxx+=dist; maxy+=dist;
			nlohmann::json ring=nlohmann::json::array({ {minx,miny},{maxx,miny},{maxx,maxy},{minx,maxy},{minx,miny} });
			nlohmann::json poly; poly["type"]="Polygon"; poly["coordinates"]=nlohmann::json::array({ring});
			return Ok(nlohmann::json(poly));
		}
		return Ok(nlohmann::json(g));
	}

	if (funcName == "ST_Union") {
		if (args.size() != 2) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("ST_Union expects 2 arguments, got {}",args.size()));
		}
		auto g1Res = evalArg(0);
		if (!g1Res) {
		  return g1Res;
		}
		auto g2Res = evalArg(1);
		if (!g2Res) {
		  return g2Res;
		}
		auto g1 = *g1Res;
		auto g2 = *g2Res;
		auto mbrOf=[](const nlohmann::json& g) -> Result<utils::geo::MBR> {
			if (g.is_object() && g.contains("type")){
				std::string t=g["type"];
				if (t=="Point" && g.contains("coordinates") && g["coordinates"].size()>=2){ double x=g["coordinates"][0].get<double>(), y=g["coordinates"][1].get<double>(); return Ok(utils::geo::MBR{x,y,x,y}); }
				if (t=="Polygon" && g.contains("coordinates")){
					const auto& rings=g["coordinates"]; if (rings.is_array()&&!rings.empty()){
						double minx=std::numeric_limits<double>::max(),miny=std::numeric_limits<double>::max(); double maxx=std::numeric_limits<double>::lowest(),maxy=std::numeric_limits<double>::lowest();
						const auto& ext=rings[0]; for (const auto& pt:ext) if (pt.is_array()&&pt.size() >=2){ double x=pt[0].get<double>(), y=pt[1].get<double>(); minx=std::min(minx,x); miny=std::min(miny,y); maxx=std::max(maxx,x); maxy=std::max(maxy,y);} 
						return Ok(utils::geo::MBR{minx,miny,maxx,maxy});
					}
				}
			}
			return Err<utils::geo::MBR>(ErrorCode::ERR_QUERY_TYPE_MISMATCH, "ST_Union: Unsupported geometry type for MVP");
		};
		auto m1Res = mbrOf(g1);
		if (!m1Res) {
		  return Err<nlohmann::json>(m1Res.error().code(), m1Res.error().message());
		}
		auto m2Res = mbrOf(g2);
		if (!m2Res) {
		  return Err<nlohmann::json>(m2Res.error().code(), m2Res.error().message());
		}
		auto m1 = *m1Res;
		auto m2 = *m2Res;
		utils::geo::MBR u{ std::min(m1.minx,m2.minx), std::min(m1.miny,m2.miny), std::max(m1.maxx,m2.maxx), std::max(m1.maxy,m2.maxy) };
		nlohmann::json ring=nlohmann::json::array({ {u.minx,u.miny},{u.maxx,u.miny},{u.maxx,u.maxy},{u.minx,u.maxy},{u.minx,u.miny} });
		nlohmann::json poly; poly["type"]="Polygon"; poly["coordinates"]=nlohmann::json::array({ring});
		return Ok(nlohmann::json(poly));
	}

	// GEO_BUFFER(geom, distance_m [, arc_points]) — geodesic ST_BUFFER via the CPU-exact backend.
	// ArangoDB-compatible name; distance_m is in metres (geodesic-aware).
	if (funcName == "GEO_BUFFER" || funcName == "ST_BUFFER") {
		if (args.size() < 2 || args.size() > 3) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("{} expects 2 or 3 arguments, got {}", funcName,args.size()));
		}
		auto gRes = evalArg(0);
		if (!gRes) {
		  return gRes;
		}
		auto distRes = evalArg(1);
		if (!distRes) {
		  return distRes;
		}
		const double distance_m = qe_toNumber(*distRes);
		int arc_points = 36;
		if (args.size() == 3) {
			auto apRes = evalArg(2);
			if (!apRes) {
			  return apRes;
			}
			// Clamp the double to [3, 360] BEFORE narrowing to int so that out-of-range
			// floating-point values (e.g. 1e300) cannot trigger undefined behaviour.
			const double ap_d = std::clamp(qe_toNumber(*apRes), 3.0, 360.0);
			arc_points = static_cast<int>(ap_d);
		}
		try {
			const geo::GeometryInfo geom = geo::EWKBParser::parseGeoJSON(gRes.value().dump());
			const geo::GeometryInfo result = geo::getCpuExactBackend()->stBuffer(geom, distance_m, arc_points);
			const std::string json_str = geo::EWKBParser::toGeoJSON(result);
			if (json_str == "{}" || json_str.empty()) {
				nlohmann::json empty; empty["type"]="GeometryCollection"; empty["geometries"]=nlohmann::json::array();
				return Ok(nlohmann::json(empty));
			}
			return Ok(nlohmann::json::parse(json_str));
		} catch (const std::exception& e) {
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				fmt::format("{} error: {}", funcName, e.what()));
		}
	}

	return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED,
		fmt::format("Unknown function: {}", funcName));
}

/**
 * @brief Qe eval Expr.
 * @param[in] expr Input parameter.
 * @param[in] ctx Input parameter.
 * @return Return value.
 * @details Calls: Ok(), nlohmann::json(), getType(), std::visit(), get(), has_value(), value(), is_null().
 */
static Result<nlohmann::json> qe_evalExpr(const std::shared_ptr<themis::query::Expression>& expr,
								  const themis::query::QueryEngine::EvaluationContext& ctx) {
	using namespace themis::query;
	using namespace themis::errors;
	if (!expr) {
	  return Ok(nlohmann::json(nullptr));
	}

	switch (expr->getType()) {
		case ASTNodeType::Literal: {
			auto lit = std::static_pointer_cast<LiteralExpr>(expr);
			nlohmann::json j;
			std::visit([&]([[maybe_unused]] auto&& arg){ j = arg; }, lit->value);
			return Ok(j);
		}
		case ASTNodeType::Variable: {
			auto v = std::static_pointer_cast<VariableExpr>(expr);
			auto bound = ctx.get(v->name);
			return Ok(bound.has_value() ? bound.value() : nlohmann::json(nullptr));
		}
		case ASTNodeType::FieldAccess: {
			auto fa = std::static_pointer_cast<FieldAccessExpr>(expr);
			auto base = qe_evalExpr(fa->object, ctx);
			if (!base) {
			  return base;
			}
			if (base.value().is_null()) {
			  return Ok(nlohmann::json(nullptr));
			}
			return Ok(qe_getNested(*base, {fa->field}));
		}
		case ASTNodeType::ArrayLiteral: {
			auto arr = std::static_pointer_cast<ArrayLiteralExpr>(expr);
			nlohmann::json a = nlohmann::json::array();
			for (const auto& e : arr->elements) {
				auto elemRes = qe_evalExpr(e, ctx);
				if (!elemRes) {
				  return elemRes;
				}
				a.push_back(*elemRes);
			}
			return Ok(a);
		}
		case ASTNodeType::ObjectConstruct: {
			auto obj = std::static_pointer_cast<ObjectConstructExpr>(expr);
			nlohmann::json o = nlohmann::json::object();
			std::vector<std::pair<std::string, std::shared_ptr<Expression>>> sorted_fields;
			sorted_fields.reserve(obj->fields.size());
			for (const auto& [k, e] : obj->fields) {
				sorted_fields.emplace_back(k, e);
			}
			std::stable_sort(sorted_fields.begin(), sorted_fields.end(),
				[](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

			for (const auto& [k, e] : sorted_fields) {
				auto fieldRes = qe_evalExpr(e, ctx);
				if (!fieldRes) {
				  return fieldRes;
				}
				o[k] = *fieldRes;
			}
			return Ok(o);
		}
		case ASTNodeType::UnaryOp: {
			auto u = std::static_pointer_cast<UnaryOpExpr>(expr);
			auto v = qe_evalExpr(u->operand, ctx);
			if (!v) {
			  return v;
			}
			if (u->op == UnaryOperator::Not) {
			  return Ok(nlohmann::json(!qe_toBool(*v)));
			}
			if (u->op == UnaryOperator::Minus) {
			  return Ok(nlohmann::json(-qe_toNumber(*v)));
			}
			if (u->op == UnaryOperator::Plus) {
			  return Ok(nlohmann::json(qe_toNumber(*v)));
			}
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Unknown unary operator");
		}
		case ASTNodeType::BinaryOp: {
			auto b = std::static_pointer_cast<BinaryOpExpr>(expr);
			auto l = qe_evalExpr(b->left, ctx);
			if (!l) {
			  return l;
			}
			auto r = qe_evalExpr(b->right, ctx);
			if (!r) {
			  return r;
			}
			switch (b->op) {
				case BinaryOperator::Add: return Ok(nlohmann::json(qe_toNumber(*l) + qe_toNumber(*r)));
				case BinaryOperator::Sub: return Ok(nlohmann::json(qe_toNumber(*l) - qe_toNumber(*r)));
				case BinaryOperator::Mul: return Ok(nlohmann::json(qe_toNumber(*l) * qe_toNumber(*r)));
				case BinaryOperator::Div: {
					double d = qe_toNumber(*r); 
					if (d==0.0) {
					  return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Division by zero");
					}
					return Ok(nlohmann::json(qe_toNumber(*l)/d));
				}
				case BinaryOperator::Mod: {
					double d = qe_toNumber(*r); 
					if (d==0.0) {
					  return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Modulo by zero");
					}
					return Ok(nlohmann::json(std::fmod(qe_toNumber(*l), d)));
				}
				case BinaryOperator::Eq: return Ok(nlohmann::json(*l == *r));
				case BinaryOperator::Neq: return Ok(nlohmann::json(*l != *r));
				case BinaryOperator::Lt: return Ok(nlohmann::json(l.value().is_number()&&r.value().is_number() ? (l.value().get<double>() < r.value().get<double>()) : (l.value().dump() < r.value().dump())));
				case BinaryOperator::Lte: return Ok(nlohmann::json(l.value().is_number()&&r.value().is_number() ? (l.value().get<double>() <= r.value().get<double>()) : (l.value().dump() <= r.value().dump())));
				case BinaryOperator::Gt: return Ok(nlohmann::json(l.value().is_number()&&r.value().is_number() ? (l.value().get<double>() > r.value().get<double>()) : (l.value().dump() > r.value().dump())));
				case BinaryOperator::Gte: return Ok(nlohmann::json(l.value().is_number()&&r.value().is_number() ? (l.value().get<double>() >= r.value().get<double>()) : (l.value().dump() >= r.value().dump())));
				case BinaryOperator::And: return Ok(nlohmann::json(qe_toBool(*l) && qe_toBool(*r)));
				case BinaryOperator::Or: return Ok(nlohmann::json(qe_toBool(*l) || qe_toBool(*r)));
				case BinaryOperator::Xor: return Ok(nlohmann::json(qe_toBool(*l) ^ qe_toBool(*r)));
				case BinaryOperator::In: {
					// Membership: left IN right (right can be array or string)
					if (r.value().is_array()) {
						for (const auto& e : *r) {
							if (e == *l) {
							  return Ok(nlohmann::json(true));
							}
						}
						return Ok(nlohmann::json(false));
					}
					if (r.value().is_string() && l.value().is_string()) {
						return Ok(nlohmann::json(r.value().get<std::string>().find(l.value().get<std::string>()) != std::string::npos));
					}
					return Ok(nlohmann::json(false));
				}
			}
			return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, "Unknown binary operator");
		}
		case ASTNodeType::FunctionCall: {
			auto f = std::static_pointer_cast<FunctionCallExpr>(expr);
			return qe_evalFunction(f->name, f->arguments, ctx);
		}
		default: break;
	}
	return Err<nlohmann::json>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, 
		fmt::format("Unknown expression type in QueryEngine evaluator: {}", static_cast<int>(expr->getType())));
}

Result<nlohmann::json> QueryEngine::evaluateExpression(
	const std::shared_ptr<query::Expression>& expr,
	const EvaluationContext& ctx
) const {
	return qe_evalExpr(expr, ctx);
}

bool QueryEngine::evaluateCondition(
	const std::shared_ptr<query::Expression>& expr,
	const EvaluationContext& ctx
) const {
	auto result = qe_evalExpr(expr, ctx);
	if (!result) {
	  return false;
	}
	return qe_toBool(*result);
}

} // namespace query
} // namespace themis

namespace themis {
namespace query {

namespace {

struct ParsedRangeNumber {
	bool negative = false;
	bool zero = false;
	std::string digits;
	int64_t decimal_position = 0;
};

bool parseRangeNumber(std::string_view value, ParsedRangeNumber& parsed) {
	if (value.empty()) {
		return false;
	}

	size_t position = 0;
	if (value[position] == '-' || value[position] == '+') {
		parsed.negative = value[position] == '-';
		if (++position == value.size()) {
			return false;
		}
	}

	const size_t integer_start = position;
	while (position < value.size() && value[position] >= '0' && value[position] <= '9') {
		parsed.digits.push_back(value[position++]);
	}
	if (position == integer_start) {
		return false;
	}

	int64_t fractional_digits = 0;
	if (position < value.size() && value[position] == '.') {
		++position;
		const size_t fraction_start = position;
		while (position < value.size() && value[position] >= '0' && value[position] <= '9') {
			parsed.digits.push_back(value[position++]);
		}
		if (position == fraction_start ||
			position - fraction_start > static_cast<size_t>(std::numeric_limits<int64_t>::max())) {
			return false;
		}
		fractional_digits = static_cast<int64_t>(position - fraction_start);
	}

	int64_t exponent = 0;
	if (position < value.size() && (value[position] == 'e' || value[position] == 'E')) {
		++position;
		bool exponent_negative = false;
		if (position < value.size() && (value[position] == '-' || value[position] == '+')) {
			exponent_negative = value[position] == '-';
			++position;
		}
		const size_t exponent_start = position;
		uint64_t magnitude = 0;
		const auto [end, error] = std::from_chars(
			value.data() + position, value.data() + value.size(), magnitude);
		if (position == exponent_start || error != std::errc{} || end != value.data() + value.size()) {
			return false;
		}
		constexpr uint64_t kMinMagnitude =
			static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1U;
		if (exponent_negative) {
			if (magnitude > kMinMagnitude) {
				return false;
			}
			exponent = magnitude == kMinMagnitude
				? std::numeric_limits<int64_t>::min()
				: -static_cast<int64_t>(magnitude);
		} else {
			if (magnitude > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
				return false;
			}
			exponent = static_cast<int64_t>(magnitude);
		}
		position = value.size();
	}
	if (position != value.size() ||
		parsed.digits.size() > static_cast<size_t>(std::numeric_limits<int64_t>::max())) {
		return false;
	}

	const auto first_significant = parsed.digits.find_first_not_of('0');
	if (first_significant == std::string::npos) {
		parsed.negative = false;
		parsed.zero = true;
		parsed.digits = "0";
		parsed.decimal_position = 0;
		return true;
	}
	parsed.digits.erase(0, first_significant);

	if (exponent < std::numeric_limits<int64_t>::min() + fractional_digits) {
		return false;
	}
	exponent -= fractional_digits;
	while (parsed.digits.size() > 1 && parsed.digits.back() == '0') {
		if (exponent == std::numeric_limits<int64_t>::max()) {
			return false;
		}
		parsed.digits.pop_back();
		++exponent;
	}

	const auto digit_count = static_cast<int64_t>(parsed.digits.size());
	if (exponent > std::numeric_limits<int64_t>::max() - digit_count) {
		return false;
	}
	parsed.decimal_position = exponent + digit_count;
	return true;
}

int compareRangeValues(std::string_view left, std::string_view right) {
	const auto unwrap_index_scalar = [](std::string_view value) {
		if (value.size() >= 2 && value[1] == ':' &&
			(value[0] == 's' || value[0] == 'i' ||
			 value[0] == 'd' || value[0] == 'b')) {
			return value.substr(2);
		}
		return value;
	};
	left = unwrap_index_scalar(left);
	right = unwrap_index_scalar(right);

	// Bounded decimal literals compare exactly; ordinary text follows numbers.
	ParsedRangeNumber left_number;
	ParsedRangeNumber right_number;
	const bool left_is_number = parseRangeNumber(left, left_number);
	const bool right_is_number = parseRangeNumber(right, right_number);
	if (left_is_number != right_is_number) {
		return left_is_number ? -1 : 1;
	}
	if (!left_is_number) {
		const int comparison = left.compare(right);
		return (comparison > 0) - (comparison < 0);
	}
	if (left_number.zero || right_number.zero) {
		if (left_number.zero == right_number.zero) {
			return 0;
		}
		return left_number.zero
			? (right_number.negative ? 1 : -1)
			: (left_number.negative ? -1 : 1);
	}
	if (left_number.negative != right_number.negative) {
		return left_number.negative ? -1 : 1;
	}

	int magnitude_comparison = 0;
	if (left_number.decimal_position != right_number.decimal_position) {
		magnitude_comparison =
			left_number.decimal_position < right_number.decimal_position ? -1 : 1;
	} else {
		const size_t digits = std::max(left_number.digits.size(), right_number.digits.size());
		for (size_t i = 0; i < digits; ++i) {
			const char left_digit = i < left_number.digits.size() ? left_number.digits[i] : '0';
			const char right_digit = i < right_number.digits.size() ? right_number.digits[i] : '0';
			if (left_digit != right_digit) {
				magnitude_comparison = left_digit < right_digit ? -1 : 1;
				break;
			}
		}
	}
	return left_number.negative ? -magnitude_comparison : magnitude_comparison;
}

std::optional<std::string> extractRangeField(
	const BaseEntity& entity,
	const std::string& column
) {
	if (column == "_key") {
		return entity.getPrimaryKey();
	}
	const auto field = entity.getField(column);
	if (!field) {
		return std::nullopt;
	}
	return std::visit([](const auto& value) -> std::optional<std::string> {
		using T = std::decay_t<decltype(value)>;
		if constexpr (std::is_same_v<T, std::string>) {
			return value;
		} else if constexpr (std::is_same_v<T, int64_t>) {
			return std::to_string(value);
		} else if constexpr (std::is_same_v<T, double>) {
			std::array<char, 128> buffer{};
			const auto [end, error] = std::to_chars(
				buffer.data(), buffer.data() + buffer.size(), value,
				std::chars_format::general, std::numeric_limits<double>::max_digits10);
			if (error != std::errc{}) {
				THEMIS_ERROR("Range query could not format a floating-point field");
				return std::nullopt;
			}
			return std::string(buffer.data(), end);
		} else if constexpr (std::is_same_v<T, bool>) {
			return value ? "true" : "false";
		} else {
			return std::nullopt;
		}
	}, *field);
}

} // namespace

Result<std::vector<std::string>> QueryEngine::fullScanAndFilter_(
	const ConjunctiveQuery& q,
	const RequestContext* request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (!request) {
			return false;
		}
		observed_stop_reason = request->stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = observed_stop_reason;
		}
		return true;
	};
	if (shouldStop()) {
		return Err<std::vector<std::string>>(
			observed_stop_reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			observed_stop_reason == StopReason::Cancelled
				? "Full scan cancelled"
				: "Full scan deadline exceeded");
	}
	auto span = Tracer::startSpan("QueryEngine.fullScan");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.eq_count", static_cast<int64_t>(q.predicates.size()));
	span.setAttribute("query.range_count", static_cast<int64_t>(q.rangePredicates.size()));
	std::vector<std::string> out = {};

	if (q.table.empty()) {
	  return Ok(std::move(out));
	}
	const std::string prefix = KeySchema::makeRelationalKey(q.table, "");

	// Predicate evaluation helper – called from both sequential and parallel paths.
	// q and the range comparison contract are shared by both scan paths.
	const auto extractPredicateField = [](const BaseEntity& entity, const std::string& column) {
		if (column == "_key") {
			return std::optional<std::string>{entity.getPrimaryKey()};
		}
		return entity.extractField(column);
	};
	auto matchesPredicates = [&]([[maybe_unused]] const BaseEntity& e) -> bool {
		for (const auto& p : q.predicates) {
			auto v = extractPredicateField(e, p.column);
			if (!v || *v != canonicalPredicateValue(p.value)) {
			  return false;
			}
		}
		for (const auto& r : q.rangePredicates) {
			auto v = extractRangeField(e, r.column);
			if (!v) {
			  return false;
			}
			if (r.lower.has_value()) {
				const int cmp = compareRangeValues(*v, *r.lower);
				if ((cmp < 0) || ((cmp == 0) && (!r.includeLower))) {
				  return false;
				}
			}
			if (r.upper.has_value()) {
				const int cmp = compareRangeValues(*v, *r.upper);
				if ((cmp > 0) || ((cmp == 0) && (!r.includeUpper))) {
				  return false;
				}
			}
		}
		return true;
	};

	// ── Phase 1: Collect raw entries (sequential I/O) ──────────────────────────
	// Each entry stores the primary key and the raw serialized blob.
	struct RawEntry { std::string pk; std::vector<uint8_t> blob; };
	if (request) {
		std::vector<std::string> results;
		size_t scanned_entries = 0;
		const size_t scan_limit = request->fullScanEntryLimit();
		bool scan_limit_exceeded = false;
		bool deserialization_failed = false;
		span.setAttribute("fullscan.mode", "request_aware_streaming");
		auto scan_result = db_->scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
			if ((scanned_entries & 63U) == 0U && shouldStop()) {
				return false;
			}
			if (scan_limit != 0 && scanned_entries >= scan_limit) {
				if (!shouldStop()) {
					scan_limit_exceeded = true;
				}
				return false;
			}
			++scanned_entries;
			const auto parsed_key = KeySchema::parseKey(key);
			if (!parsed_key) {
				deserialization_failed = true;
				return false;
			}
			const std::string pk(parsed_key->primary_key);
			std::vector<uint8_t> blob(value.begin(), value.end());
			try {
				auto entity = BaseEntity::deserialize(pk, blob);
				if (matchesPredicates(entity)) {
					results.emplace_back(std::move(pk));
				}
			} catch (...) {
				deserialization_failed = true;
				return false;
			}
			return true;
		});
		if (observed_stop_reason != StopReason::None) {
			return Err<std::vector<std::string>>(
				observed_stop_reason == StopReason::Cancelled
					? errors::ErrorCode::ERR_QUERY_CANCELLED
					: errors::ErrorCode::ERR_QUERY_TIMEOUT,
				observed_stop_reason == StopReason::Cancelled
					? "Full scan cancelled"
					: "Full scan deadline exceeded");
		}
		if (!scan_result) {
			return Err<std::vector<std::string>>(
				scan_result.error().code(), scan_result.error().context());
		}
		if (scan_limit_exceeded) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
				"Full scan exceeded max scan entries of " + std::to_string(scan_limit));
		}
		if (deserialization_failed) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Full scan incomplete: entity deserialization failed");
		}
		if (shouldStop()) {
			return Err<std::vector<std::string>>(
				observed_stop_reason == StopReason::Cancelled
					? errors::ErrorCode::ERR_QUERY_CANCELLED
					: errors::ErrorCode::ERR_QUERY_TIMEOUT,
				observed_stop_reason == StopReason::Cancelled
					? "Full scan cancelled"
					: "Full scan deadline exceeded");
		}
		span.setAttribute("fullscan.scanned", static_cast<int64_t>(scanned_entries));
		span.setAttribute("query.result_count", static_cast<int64_t>(results.size()));
		span.setStatus(true);
		return Ok(std::move(results));
	}

	std::vector<RawEntry> raw_entries;

	bool key_parse_failed = false;
	auto scan_result = db_->scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		const auto parsed_key = KeySchema::parseKey(key);
		if (!parsed_key) {
			key_parse_failed = true;
			return false;
		}
		raw_entries.emplace_back(
			RawEntry{std::string(parsed_key->primary_key), {value.begin(), value.end()}});
		return true;
	});
	if (!scan_result) {
		return Err<std::vector<std::string>>(
			scan_result.error().code(), scan_result.error().context());
	}
	if (key_parse_failed) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"Full scan encountered a non-canonical storage key");
	}

	const size_t n = raw_entries.size();
	span.setAttribute("fullscan.scanned", static_cast<int64_t>(n));
	out.reserve(n);

	static const ParallelScanConfig kScanConfig;

	if (n < kScanConfig.parallel_threshold) {
		// ── Sequential path (small collection) ────────────────────────────────
		span.setAttribute("fullscan.mode", "sequential");
		for (auto& entry : raw_entries) {
			try {
				BaseEntity e = BaseEntity::deserialize(entry.pk, entry.blob);
				if (matchesPredicates(e)) {
				  out.emplace_back(std::move(entry.pk));
				}
			} catch (...) {
				return Err<std::vector<std::string>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					"Full scan incomplete: entity deserialization failed for " +
					entry.pk);
			}
		}
	} else {
		// ── Parallel path (large collection – morsel-driven) ──────────────────
		// Split the collected entries into fixed-size morsels; each TBB task
		// processes one morsel independently and writes its matches into a
		// per-morsel result bucket.  Results are merged after tg.wait().
		span.setAttribute("fullscan.mode", "parallel");
		const size_t morsel_size = kScanConfig.morsel_size;
		const size_t num_morsels = (n + morsel_size - 1) / morsel_size;
		/**
		 * @brief Morsel results.
		 * @param[in] num_morsels Input parameter.
		 * @return Return value.
		 */
		std::vector<std::vector<std::string>> morsel_results(num_morsels);
		// Separate bytes (not vector<bool>) permit concurrent writes by distinct
		// morsels. An empty bucket alone cannot distinguish no matches from a
		// task skipped by task-group cancellation.
		std::vector<uint8_t> morsel_completed(num_morsels, 0);
		std::atomic<bool> deserialization_failed{false};

		tbb::task_group tg;
		for (size_t m = 0; m < num_morsels; ++m) {
			tg.run([&, m]() {
				const size_t start = m * morsel_size;
				const size_t end   = std::min(start + morsel_size, n);
				std::vector<std::string> local;
				local.reserve(end - start);
				for (size_t i = start; i < end; ++i) {
					auto& entry = raw_entries[i];
					try {
						BaseEntity e = BaseEntity::deserialize(entry.pk, entry.blob);
						if (matchesPredicates(e)) {
						  local.emplace_back(std::move(entry.pk));
						}
					} catch (...) {
						deserialization_failed.store(true, std::memory_order_relaxed);
					}
				}
				morsel_results[m] = std::move(local);
				morsel_completed[m] = 1;
			});
		}
			// Timeout enforcement via helper (Q1/REL-50): morsel-driven full scan
			{
				const auto audit_config = snapshotAuditConfig();
				tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "fullscan_parallel_morsels");
			}

		if (std::find(morsel_completed.begin(), morsel_completed.end(), 0) != morsel_completed.end()) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Full scan parallel task did not complete; partial results discarded");
		}
		if (deserialization_failed.load(std::memory_order_relaxed)) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Full scan incomplete: entity deserialization failed");
		}

		// Merge per-morsel results into the output vector.
		for (auto& bucket : morsel_results) {
			out.insert(out.end(),
			           std::make_move_iterator(bucket.begin()),
			           std::make_move_iterator(bucket.end()));
		}
	}

	span.setAttribute("query.result_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysWithFallback(const ConjunctiveQuery& q, bool optimize) const {
	return executeAndKeysWithFallbackImpl_(q, optimize, nullptr, nullptr);
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysWithFallback(
	const ConjunctiveQuery& q,
	bool optimize,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	return executeAndKeysWithFallbackImpl_(q, optimize, &request, stop_reason);
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysWithFallbackImpl_(
	const ConjunctiveQuery& q,
	bool optimize,
	const RequestContext* request,
	StopReason* stop_reason
) const {
	StopReason local_stop_reason = StopReason::None;
	auto* effective_stop_reason = stop_reason ? stop_reason : &local_stop_reason;
	*effective_stop_reason = StopReason::None;
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (*effective_stop_reason != StopReason::None) {
			observed_stop_reason = *effective_stop_reason;
			return true;
		}
		if (!request) {
			return false;
		}
		observed_stop_reason = request->stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		*effective_stop_reason = observed_stop_reason;
		return true;
	};
	const auto stopped = [&]() {
		const auto reason = observed_stop_reason != StopReason::None
			? observed_stop_reason
			: (*effective_stop_reason != StopReason::None
				? *effective_stop_reason
				: (request ? request->stopReason() : StopReason::None));
		const auto message = reason == StopReason::Cancelled
			? "Full scan cancelled"
			: "Full scan deadline exceeded";
		return Err<std::vector<std::string>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (shouldStop()) {
		return stopped();
	}
	if (interface_mode_) {
		auto result = executeAndKeysInjected_(q);
		if (shouldStop()) {
			return stopped();
		}
		return result;
	}
	auto span = Tracer::startSpan("QueryEngine.executeAndKeysWithFallback");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.eq_count", static_cast<int64_t>(q.predicates.size()));
	span.setAttribute("query.range_count", static_cast<int64_t>(q.rangePredicates.size()));
	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<std::string>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}
	if (shouldStop()) {
		return stopped();
	}
	if (request &&
		(q.phrasePredicate.has_value() ||
		 q.fuzzyPredicate.has_value() ||
		 q.spatialPredicate.has_value())) {
		auto result = executeAndKeys(q);
		if (shouldStop()) {
			return stopped();
		}
		return result;
	}
	if (request && q.fulltextPredicate.has_value()) {
		return executeAndKeys(q, *request, effective_stop_reason);
	}
	// If no predicates at all, must do full scan
	if (q.predicates.empty() && q.rangePredicates.empty() && !q.orderBy.has_value()) {
		auto keys = fullScanAndFilter_(q, request, effective_stop_reason);
		if (*effective_stop_reason != StopReason::None) {
			return stopped();
		}
		if (!keys) {
			return Err<std::vector<std::string>>(keys.error().code(), keys.error().context());
		}
		if (shouldStop()) {
			return stopped();
		}
		span.setAttribute("query.exec_mode", "full_scan");
		span.setAttribute("query.result_count", static_cast<int64_t>(keys->size()));
		span.setStatus(true);
		return keys;
	}
	
	// Try index-based path; on failure due to missing index, fallback to full scan
	bool missingIndex = false;

	try {
		// Prüfe Gleichheitsindizes
		if (!q.predicates.empty()) {
			size_t bestIdx = 0; size_t bestEst = SIZE_MAX; [[maybe_unused]] bool bestCapped=false;
			for (size_t i=0;i<q.predicates.size();++i) {
				if (shouldStop()) {
					return stopped();
				}
				bool capped=false; size_t est = secIdx_->estimateCountEqual(q.table, q.predicates[i].column, q.predicates[i].value, 16, &capped);
				if (shouldStop()) {
					return stopped();
				}
				size_t eff = capped ? 16 : est;
				if (eff < bestEst) { bestEst = eff; bestIdx = i; bestCapped = capped; }
			}
			if (shouldStop()) {
				return stopped();
			}
			const auto& best_predicate = q.predicates[bestIdx];
			const bool has_equality_index =
				secIdx_->hasIndex(q.table, best_predicate.column) ||
				secIdx_->hasSparseIndex(q.table, best_predicate.column);
			if (shouldStop()) {
				return stopped();
			}
			if (!has_equality_index) {
				missingIndex = true;
			}
		}

		// Prüfe Range-Indizes
		for (const auto& r : q.rangePredicates) {
			if (shouldStop()) {
				return stopped();
			}
			const bool has_range_index = secIdx_->hasRangeIndex(q.table, r.column);
			if (shouldStop()) {
				return stopped();
			}
			if (!has_range_index) { missingIndex = true; break; }
		}
	} catch (const StorageReadException& error) {
		return Err<std::vector<std::string>>(
			error.error().code(), error.error().context());
	}

	if (!missingIndex) {
		if (!q.rangePredicates.empty() || q.orderBy.has_value()) {
			auto result = executeAndKeysRangeAware_(q, request, effective_stop_reason);
			if (shouldStop()) {
				return stopped();
			}
			if (!result) {
				if (*effective_stop_reason != StopReason::None) {
					return stopped();
				}
				span.setStatus(false, result.error().message());
				return Err<std::vector<std::string>>(result.error().code(), result.error().context());
			}
			span.setAttribute("query.exec_mode", "range_aware");
			span.setAttribute("query.result_count", static_cast<int64_t>(result.value().size()));
			span.setStatus(true);
			return Ok(std::move(result.value()));
		}
		if (optimize) {
			if (shouldStop()) {
				return stopped();
			}
			QueryOptimizer opt(*secIdx_);  // Dereference pointer to reference
			auto plan = opt.chooseOrderForAndQuery(q);
			if (shouldStop()) {
				return stopped();
			}
			auto keysResult = request
				? executeAndKeysSequential(
					q.table, plan.orderedPredicates, *request, effective_stop_reason)
				: executeAndKeysSequential(q.table, plan.orderedPredicates);
			if (shouldStop()) {
				return stopped();
			}
			if (!keysResult) { 
				span.setStatus(false, keysResult.error().message()); 
				return Err<std::vector<std::string>>(keysResult.error().code(), keysResult.error().context());
			}
			span.setAttribute("query.exec_mode", "index_optimized");
			span.setAttribute("query.result_count", static_cast<int64_t>(keysResult.value().size()));
			span.setStatus(true);
			return Ok(std::move(keysResult.value()));
		}
		if (shouldStop()) {
			return stopped();
		}
		auto result = request
			? executeAndKeysSequential(
				q.table, q.predicates, *request, effective_stop_reason)
			: executeAndKeys(q);
		if (shouldStop()) {
			return stopped();
		}
		if (!result) {
			span.setStatus(false, result.error().message());
			return Err<std::vector<std::string>>(result.error().code(), result.error().context());
		}
		span.setAttribute("query.exec_mode", "index_parallel");
		span.setAttribute("query.result_count", static_cast<int64_t>(result.value().size()));
		span.setStatus(true);
		return Ok(std::move(result.value()));
	}

	// Fallback: full scan (inkl. Range-Prädikate)
	auto keys = fullScanAndFilter_(q, request, effective_stop_reason);
	if (*effective_stop_reason != StopReason::None) {
		return stopped();
	}
	if (!keys) {
		return Err<std::vector<std::string>>(keys.error().code(), keys.error().context());
	}
	if (shouldStop()) {
		return stopped();
	}
	span.setAttribute("query.exec_mode", "full_scan_fallback");
	span.setAttribute("query.result_count", static_cast<int64_t>(keys->size()));
	span.setStatus(true);
	return keys;
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesWithFallback(const ConjunctiveQuery& q, bool optimize) const {
	if (interface_mode_) {
		return executeAndEntities(q);
	}
	auto span = Tracer::startSpan("QueryEngine.executeAndEntitiesWithFallback");
	span.setAttribute("query.table", q.table);
	auto result = executeAndKeysWithFallback(q, optimize);
	if (!result) {
		return Err<std::vector<BaseEntity>>(result.error().code(), result.error().message());
	}
	auto keys = std::move(*result);
	std::vector<BaseEntity> out; out.reserve(keys.size());
	for (const auto& pk : keys) {
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, pk));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"executeAndEntitiesWithFallback: entity missing for primary key " + pk);
		}
		try {
			out.emplace_back(BaseEntity::deserialize(pk, *blob));
		}
		catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"executeAndEntitiesWithFallback: failed to deserialize primary key " + pk);
		}
	}
	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesWithFallback(
	const ConjunctiveQuery& q,
	bool optimize,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (observed_stop_reason == StopReason::None) {
			observed_stop_reason = request.stopReason();
		}
		return observed_stop_reason != StopReason::None;
	};
	const auto stopped = [&](StopReason reason) {
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Full scan cancelled"
			: "Full scan deadline exceeded";
		return Err<std::vector<BaseEntity>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (shouldStop()) {
		return stopped(observed_stop_reason);
	}
	if (interface_mode_) {
		return executeAndEntities(q, request, stop_reason);
	}

	StopReason key_stop_reason = StopReason::None;
	auto keys_result = executeAndKeysWithFallback(
		q, optimize, request, &key_stop_reason);
	if (key_stop_reason != StopReason::None) {
		return stopped(key_stop_reason);
	}
	if (!keys_result) {
		return Err<std::vector<BaseEntity>>(
			keys_result.error().code(), keys_result.error().context());
	}

	const auto& keys = *keys_result;
	std::vector<BaseEntity> entities;
	entities.reserve(keys.size());
	for (size_t i = 0; i < keys.size(); ++i) {
		if ((i & 31U) == 0U && shouldStop()) {
			return stopped(observed_stop_reason);
		}
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, keys[i]));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (shouldStop()) {
			return stopped(observed_stop_reason);
		}
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"executeAndEntitiesWithFallback: entity missing for primary key " + keys[i]);
		}
		try {
			entities.emplace_back(BaseEntity::deserialize(keys[i], *blob));
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"executeAndEntitiesWithFallback: failed to deserialize primary key " + keys[i]);
		}
	}
	if (shouldStop()) {
		return stopped(observed_stop_reason);
	}
	return Ok(std::move(entities));
}

// ===== Range-aware Ausführung =====
namespace {
/**
 * @brief Big Limit.
 * @return Return value.
 * @details Implements bigLimit without additional internal calls.
 */
static inline size_t bigLimit() { return static_cast<size_t>(1000000000); }
}

Result<std::vector<std::string>>
QueryEngine::executeAndKeysRangeAware_(
	const ConjunctiveQuery& q,
	const RequestContext* request,
	StopReason* stop_reason
) const {
	StopReason local_stop_reason = StopReason::None;
	stop_reason = stop_reason ? stop_reason : &local_stop_reason;
	*stop_reason = StopReason::None;
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (*stop_reason != StopReason::None) {
			observed_stop_reason = *stop_reason;
			return true;
		}
		if (!request) {
			return false;
		}
		observed_stop_reason = request->stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = observed_stop_reason;
		}
		return true;
	};
	const auto stopped = [&]() {
		const auto reason = observed_stop_reason != StopReason::None
			? observed_stop_reason
			: (stop_reason && *stop_reason != StopReason::None
				? *stop_reason
				: (request ? request->stopReason() : StopReason::None));
		const auto message = reason == StopReason::Cancelled
			? "Structural query cancelled"
			: "Structural query deadline exceeded";
		return Err<std::vector<std::string>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (shouldStop()) {
		return stopped();
	}
	auto span = Tracer::startSpan("QueryEngine.executeAndKeysRangeAware");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.range_count", static_cast<int64_t>(q.rangePredicates.size()));

	const bool allEqualityIndexesExist = std::all_of(
		q.predicates.begin(), q.predicates.end(),
		[this, &q](const PredicateEq& predicate) {
			return secIdx_->hasIndex(q.table, predicate.column) ||
				secIdx_->hasSparseIndex(q.table, predicate.column);
		});
	const bool allRangeIndexesExist = std::all_of(
		q.rangePredicates.begin(), q.rangePredicates.end(),
		[this, &q](const PredicateRange& predicate) {
			return secIdx_->hasRangeIndex(q.table, predicate.column);
		});
	if (!q.rangePredicates.empty() && !q.orderBy.has_value() &&
		allEqualityIndexesExist && allRangeIndexesExist) {
		// The persisted range key format is not numerically order-preserving for
		// negative or decimal values, so it cannot safely prune query candidates.
		auto keys = fullScanAndFilter_(q, request, stop_reason);
		if (shouldStop()) {
			return stopped();
		}
		if (!keys) {
			return Err<std::vector<std::string>>(keys.error().code(), keys.error().context());
		}
		span.setAttribute("query.range_filter_mode", "exact_full_scan");
		span.setAttribute("query.result_count", static_cast<int64_t>(keys->size()));
		span.setStatus(true);
		return keys;
	}
	if (q.orderBy.has_value()) {
		const auto& order = *q.orderBy;
		if (!secIdx_->hasRangeIndex(q.table, order.column)) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_INDEX_NOT_FOUND,
				"ORDER BY requires range index on column: " + order.column);
		}
		if (!allEqualityIndexesExist || !allRangeIndexesExist) {
			return Err<std::vector<std::string>>(
				errors::ErrorCode::ERR_INDEX_NOT_FOUND,
				"ORDER BY requires all query indexes to exist");
		}
		if (order.limit == 0) {
			span.setAttribute("query.range_filter_mode", "exact_full_scan_sort");
			span.setAttribute("query.ordered_count", static_cast<int64_t>(0));
			span.setStatus(true);
			return Ok(std::vector<std::string>{});
		}

		auto matching_keys = fullScanAndFilter_(q, request, stop_reason);
		if (shouldStop()) {
			return stopped();
		}
		if (!matching_keys) {
			return Err<std::vector<std::string>>(
				matching_keys.error().code(), matching_keys.error().context());
		}
		struct OrderedKey {
			std::string pk;
			std::string value;
		};
		std::vector<OrderedKey> ordered_keys;
		ordered_keys.reserve(matching_keys->size());
		for (size_t i = 0; i < matching_keys->size(); ++i) {
			if ((i & 63U) == 0U && shouldStop()) {
				return stopped();
			}
			const auto& pk = (*matching_keys)[i];
			auto blob_result = checkedStorageRead(
				*db_, KeySchema::makeRelationalKey(q.table, pk));
			if (!blob_result) {
				return Err<std::vector<std::string>>(
					blob_result.error().code(),
					blob_result.error().context());
			}
			const auto& blob = blob_result.value();
			if (!blob) {
				return Err<std::vector<std::string>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Indexed primary key is absent from storage: " + pk);
			}
			try {
				auto entity = BaseEntity::deserialize(pk, *blob);
				auto value = extractRangeField(entity, order.column);
				if (!value) {
					continue;
				}
				if (order.cursor_value && order.cursor_pk) {
					const int value_comparison = compareRangeValues(*value, *order.cursor_value);
					const bool after_cursor = order.desc
						? (value_comparison < 0 ||
							(value_comparison == 0 && pk < *order.cursor_pk))
						: (value_comparison > 0 ||
							(value_comparison == 0 && pk > *order.cursor_pk));
					if (!after_cursor) {
						continue;
					}
				}
				ordered_keys.push_back({pk, std::move(*value)});
			} catch (const std::exception& error) {
				return Err<std::vector<std::string>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "': " + error.what());
			} catch (...) {
				return Err<std::vector<std::string>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize entity '" + pk + "'");
			}
		}
		if (shouldStop()) {
			return stopped();
		}
		std::sort(ordered_keys.begin(), ordered_keys.end(),
			[&order](const OrderedKey& left, const OrderedKey& right) {
				const int comparison = compareRangeValues(left.value, right.value);
				if (comparison == 0) {
					return order.desc ? left.pk > right.pk : left.pk < right.pk;
				}
				return order.desc ? comparison > 0 : comparison < 0;
			});
		if (shouldStop()) {
			return stopped();
		}

		std::vector<std::string> ordered;
		ordered.reserve(std::min(order.limit, ordered_keys.size()));
		for (size_t i = 0; i < ordered_keys.size() && i < order.limit; ++i) {
			if ((i & 63U) == 0U && shouldStop()) {
				return stopped();
			}
			ordered.emplace_back(std::move(ordered_keys[i].pk));
		}
		span.setAttribute("query.range_filter_mode", "exact_full_scan_sort");
		span.setAttribute("query.ordered_count", static_cast<int64_t>(ordered.size()));
		span.setStatus(true);
		return Ok(std::move(ordered));
	}

	// Cardinality-based predicate reordering: if statistics are available,
	// sort equality predicates by ascending selectivity (most selective first)
	// so that early intersection cuts down the candidate set as fast as possible.
	std::vector<PredicateEq> ordered_predicates = q.predicates;
	StatisticsCollector* stats_collector = nullptr;
	{
		std::lock_guard<std::mutex> lock(config_mutex_);
		stats_collector = stats_collector_;
	}
	if (stats_collector && !ordered_predicates.empty()) {
		auto stats_result = stats_collector->getStats(q.table);
		if (stats_result.ok) {
			const auto& tbl_stats = stats_result.value;
			std::stable_sort(ordered_predicates.begin(), ordered_predicates.end(),
				[&tbl_stats](const PredicateEq& a, const PredicateEq& b) {
					double sel_a = 1.0, sel_b = 1.0;
					auto it_a = tbl_stats.column_stats.find(a.column);
					if (it_a != tbl_stats.column_stats.end()) {
					  sel_a = it_a->second.selectivity;
					}
					auto it_b = tbl_stats.column_stats.find(b.column);
					if (it_b != tbl_stats.column_stats.end()) {
					  sel_b = it_b->second.selectivity;
					}
					constexpr double kSelEps = 1e-9;
					if (std::abs(sel_a - sel_b) < kSelEps) {
						if (a.column != b.column) {
							return a.column < b.column;
						}
						return a.value < b.value;
					}
					return sel_a < sel_b;  // lower selectivity = more discriminating
				});
		}
	}
	if (shouldStop()) {
		return stopped();
	}

	// 1) Hole Listen für alle Gleichheitsprädikate
	std::vector<std::vector<std::string>> lists;
	lists.reserve(ordered_predicates.size() + q.rangePredicates.size() );

	for (const auto& p : ordered_predicates) {
		if (shouldStop()) {
			return stopped();
		}
		auto child = Tracer::startSpan("index.scanEqual");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", p.column);
		auto [st, keys] = request
			? secIdx_->scanKeysEqual(
				q.table, p.column, p.value, *request, stop_reason)
			: secIdx_->scanKeysEqual(q.table, p.column, p.value);
		if (shouldStop()) {
			return stopped();
		}
		if (!st.ok) {
		  return fulltextStatusError<std::vector<std::string>>(
			  st, "Equality index scan failed");
		}
		tbb::parallel_sort(keys.begin(), keys.end());
		if (shouldStop()) {
			return stopped();
		}
		lists.emplace_back(std::move(keys));
		child.setAttribute("index.result_count", static_cast<int64_t>(lists.back().size()));
		child.setStatus(true);
	}

	// 2) Range-Prädikate
	for (const auto& r : q.rangePredicates) {
		if (shouldStop()) {
			return stopped();
		}
		if (!secIdx_->hasRangeIndex(q.table, r.column)) {
			return Err<std::vector<std::string>>(errors::ErrorCode::ERR_INDEX_NOT_FOUND, "Missing range index for column: " + r.column);
		}
		auto child = Tracer::startSpan("index.scanRange");
		child.setAttribute("index.table", q.table);
		child.setAttribute("index.column", r.column);
		child.setAttribute("range.has_lower", r.lower.has_value());
		child.setAttribute("range.has_upper", r.upper.has_value());
		child.setAttribute("range.includeLower", r.includeLower);
		child.setAttribute("range.includeUpper", r.includeUpper);
		auto [st, keys] = request
			? secIdx_->scanKeysRange(
				q.table,
				r.column,
				r.lower,
				r.upper,
				r.includeLower,
				r.includeUpper,
				bigLimit(),
				false,
				*request,
				stop_reason)
			: secIdx_->scanKeysRange(
				q.table,
				r.column,
				r.lower,
				r.upper,
				r.includeLower,
				r.includeUpper,
				bigLimit(),
				false);
		if (shouldStop()) {
			return stopped();
		}
		if (!st.ok) {
		  return fulltextStatusError<std::vector<std::string>>(
			  st, "Range index scan failed");
		}
		tbb::parallel_sort(keys.begin(), keys.end());
		if (shouldStop()) {
			return stopped();
		}
		lists.emplace_back(std::move(keys));
		child.setAttribute("index.result_count", static_cast<int64_t>(lists.back().size()));
		child.setStatus(true);
	}

	// Wenn keine Prädikate aber nur ORDER BY: initial candidates leer => special case
	std::vector<std::string> candidates = {};

	if (lists.empty()) {
		candidates.clear();
	} else {
		// 3) Schnittmenge
		if (request) {
			tbb::parallel_sort(lists.begin(), lists.end(), [](const auto& a, const auto& b) {
				if (a.size() == b.size()) {
					return a < b;
				}
				return a.size() < b.size();
			});
			if (shouldStop()) {
				return stopped();
			}
			candidates.reserve(lists.front().size());
			size_t copied = 0;
			for (const auto& candidate : lists.front()) {
				if ((copied++ & 63U) == 0U && shouldStop()) {
					return stopped();
				}
				candidates.emplace_back(candidate);
			}
			for (size_t list_index = 1; list_index < lists.size(); ++list_index) {
				const auto& next = lists[list_index];
				std::vector<std::string> intersection;
				intersection.reserve(std::min(candidates.size(), next.size()));
				size_t candidate_index = 0;
				size_t next_index = 0;
				size_t comparisons_since_poll = 0;
				while (candidate_index < candidates.size() && next_index < next.size()) {
					if ((comparisons_since_poll++ & 63U) == 0U && shouldStop()) {
						return stopped();
					}
					if (candidates[candidate_index] < next[next_index]) {
						++candidate_index;
					} else if (next[next_index] < candidates[candidate_index]) {
						++next_index;
					} else {
						intersection.emplace_back(candidates[candidate_index]);
						++candidate_index;
						++next_index;
					}
				}
				candidates.swap(intersection);
				if (candidates.empty()) {
					break;
				}
			}
		} else {
			candidates = intersectSortedLists_(std::move(lists));
		}
	}
	if (shouldStop()) {
		return stopped();
	}

	// 4) ORDER BY
	if (q.orderBy.has_value()) {
		const auto& ob = q.orderBy.value();
		if (!secIdx_->hasRangeIndex(q.table, ob.column)) {
			return Err<std::vector<std::string>>(errors::ErrorCode::ERR_INDEX_NOT_FOUND, "ORDER BY requires range index on column: " + ob.column);
		}
		// Bestimme Bounds aus passendem Range-Prädikat, falls vorhanden
		std::optional<std::string> lb; std::optional<std::string> ub; bool il=true, iu=true;
		for (const auto& r : q.rangePredicates) {
			if (r.column == ob.column) { lb = r.lower; ub = r.upper; il = r.includeLower; iu = r.includeUpper; break; }
		}
		// Erzeuge Kandidaten-Set für schnelles Membership-Checking (falls es Prädikate gab)
		std::unordered_set<std::string> candSet = {};

		if (!candidates.empty()) {
			candSet.reserve(candidates.size());
			size_t moved = 0;
			for (auto& candidate : candidates) {
				if ((moved++ & 63U) == 0U && shouldStop()) {
					return stopped();
				}
				candSet.emplace(std::move(candidate));
			}
		}

		std::vector<std::string> ordered;
		ordered.reserve(ob.limit);
		// Cursor-unterstützte Range-Scans: starte nach (value, pk), falls vorhanden
		std::optional<std::pair<std::string,std::string>> anchor;
		if (ob.cursor_value.has_value() && ob.cursor_pk.has_value()) {
			anchor = std::make_pair(ob.cursor_value.value(), ob.cursor_pk.value());
		}
		auto [st, scan] = secIdx_->scanKeysRangeAnchored(q.table, ob.column, lb, ub, il, iu, bigLimit(), ob.desc, anchor);
		if (shouldStop()) {
			return stopped();
		}
		if (!st.ok) {
		  return fulltextStatusError<std::vector<std::string>>(
			  st, "Anchored range index scan failed");
		}
		size_t scanned = 0;
		for (auto& k : scan) {
			if ((scanned++ & 63U) == 0U && shouldStop()) {
				return stopped();
			}
			if (!candSet.empty() && candSet.find(k) == candSet.end()) continue; // filter
			ordered.emplace_back(std::move(k));
			if (ordered.size() >= ob.limit) {
			  break;
			}
		}
		span.setAttribute("query.ordered_count", static_cast<int64_t>(ordered.size()));
		if (shouldStop()) {
			return stopped();
		}
		span.setStatus(true);
		return Ok(std::move(ordered));
	}
	if (shouldStop()) {
		return stopped();
	}
	span.setAttribute("query.result_count", static_cast<int64_t>(candidates.size()));
	span.setStatus(true);
	return Ok(std::move(candidates));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesRangeAware_(const ConjunctiveQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeAndEntitiesRangeAware");
	span.setAttribute("query.table", q.table);
	auto keysResult = executeAndKeysRangeAware_(q);
	if (!keysResult) {
	  return Err<std::vector<BaseEntity>>(keysResult.error().code(), keysResult.error().context());
	}
	auto& keys = *keysResult;
	std::vector<BaseEntity> out; out.reserve(keys.size());
	for (const auto& pk : keys) {
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, pk));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Indexed primary key is absent from storage: " + pk);
		}
		try {
			out.emplace_back(BaseEntity::deserialize(pk, *blob));
		} catch (const std::exception& error) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "': " + error.what());
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + pk + "'");
		}
	}
	span.setAttribute("query.entities_count", static_cast<int64_t>(out.size()));
	span.setStatus(true);
	return Ok(std::move(out));
}

Result<std::vector<BaseEntity>>
QueryEngine::executeAndEntitiesRangeAware_(
	const ConjunctiveQuery& q,
	const RequestContext& request,
	StopReason* stop_reason
) const {
	StopReason local_stop_reason = StopReason::None;
	stop_reason = stop_reason ? stop_reason : &local_stop_reason;
	*stop_reason = StopReason::None;
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		if (*stop_reason != StopReason::None) {
			observed_stop_reason = *stop_reason;
			return true;
		}
		observed_stop_reason = request.stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = observed_stop_reason;
		}
		return true;
	};
	const auto stopped = [&]() {
		auto reason = observed_stop_reason;
		if (reason == StopReason::None && stop_reason) {
			reason = *stop_reason;
		}
		if (reason == StopReason::None) {
			reason = request.stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Structural query cancelled"
			: "Structural query deadline exceeded";
		return Err<std::vector<BaseEntity>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			message);
	};
	if (shouldStop()) {
		return stopped();
	}

	auto keys_result = executeAndKeysRangeAware_(q, &request, stop_reason);
	if (!keys_result) {
		if (shouldStop() || (stop_reason && *stop_reason != StopReason::None)) {
			return stopped();
		}
		return Err<std::vector<BaseEntity>>(
			keys_result.error().code(), keys_result.error().context());
	}
	if (shouldStop()) {
		return stopped();
	}

	auto keys = std::move(*keys_result);
	constexpr size_t kMaxResultSetSize = 1'000'000;
	if (keys.size() > kMaxResultSetSize) {
		return Err<std::vector<BaseEntity>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Query result exceeded the maximum of " +
				std::to_string(kMaxResultSetSize) + " keys");
	}

	std::vector<BaseEntity> entities;
	entities.reserve(keys.size());
	for (size_t i = 0; i < keys.size(); ++i) {
		if ((i & 31U) == 0U && shouldStop()) {
			return stopped();
		}
		auto blob_result = checkedStorageRead(
			*db_, KeySchema::makeRelationalKey(q.table, keys[i]));
		if (!blob_result) {
			return Err<std::vector<BaseEntity>>(
				blob_result.error().code(),
				blob_result.error().context());
		}
		const auto& blob = blob_result.value();
		if (shouldStop()) {
			return stopped();
		}
		if (!blob) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Indexed primary key is absent from storage: " + keys[i]);
		}
		try {
			entities.emplace_back(BaseEntity::deserialize(keys[i], *blob));
		} catch (const std::exception& error) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + keys[i] + "': " + error.what());
		} catch (...) {
			return Err<std::vector<BaseEntity>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize entity '" + keys[i] + "'");
		}
	}
	if (shouldStop()) {
		return stopped();
	}
	return Ok(std::move(entities));
}

/**
 * @brief Collect Variables.
 * @param[in] expr Input parameter.
 * @param[in,out] vars Input/output parameter.
 * @details Calls: getType(), insert().
 */
static void collectVariables(
	const std::shared_ptr<query::Expression>& expr,
	std::set<std::string>& vars
) {
	if (!expr) {
	  return;
	}
	
	switch (expr->getType()) {
		case query::ASTNodeType::Variable: {
			auto varExpr = std::static_pointer_cast<query::VariableExpr>(expr);
			vars.insert(varExpr->name);
			break;
		}
		case query::ASTNodeType::FieldAccess: {
			auto fa = std::static_pointer_cast<query::FieldAccessExpr>(expr);
			collectVariables(fa->object, vars);
			break;
		}
		case query::ASTNodeType::BinaryOp: {
			auto bin = std::static_pointer_cast<query::BinaryOpExpr>(expr);
			collectVariables(bin->left, vars);
			collectVariables(bin->right, vars);
			break;
		}
		case query::ASTNodeType::UnaryOp: {
			auto un = std::static_pointer_cast<query::UnaryOpExpr>(expr);
			collectVariables(un->operand, vars);
			break;
		}
		case query::ASTNodeType::FunctionCall: {
			auto fn = std::static_pointer_cast<query::FunctionCallExpr>(expr);
			for (const auto& arg : fn->arguments) {
				collectVariables(arg, vars);
			}
			break;
		}
		case query::ASTNodeType::ArrayLiteral: {
			auto arr = std::static_pointer_cast<query::ArrayLiteralExpr>(expr);
			for (const auto& elem : arr->elements) {
				collectVariables(elem, vars);
			}
			break;
		}
		case query::ASTNodeType::ObjectConstruct: {
			auto obj = std::static_pointer_cast<query::ObjectConstructExpr>(expr);
			for (const auto& [key, val] : obj->fields) {
				collectVariables(val, vars);
			}
			break;
		}
		default:
			// Literal: no variables
			break;
	}
}

Result<std::vector<nlohmann::json>> QueryEngine::loadAqlForRows_(
	const query::ForNode& for_node,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::shared_ptr<query::SortNode>& sort,
	const RequestContext* request,
	StopReason* stop_reason) const {
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	const auto stopError = [&]() -> std::optional<Result<std::vector<nlohmann::json>>> {
		const auto reason = request ? request->stopReason() : StopReason::None;
		if (reason == StopReason::None) {
			return std::nullopt;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return Err<std::vector<nlohmann::json>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			reason == StopReason::Cancelled
				? "AQL source cancelled"
				: "AQL source deadline exceeded");
	};
	const auto literalString = [](const query::LiteralValue& value) {
		return std::visit([](const auto& literal) -> std::string {
			using T = std::decay_t<decltype(literal)>;
			if constexpr (std::is_same_v<T, std::nullptr_t>) return "null";
			else if constexpr (std::is_same_v<T, bool>) return literal ? "true" : "false";
			else if constexpr (std::is_same_v<T, std::string>) return literal;
			else if constexpr (std::is_arithmetic_v<T>) return std::to_string(literal);
			else return nlohmann::json(literal).dump();
		}, value);
	};

	ConjunctiveQuery source_query;
	source_query.table = for_node.collection;
	std::function<void(const std::shared_ptr<query::Expression>&)> visit;
	visit = [&](const std::shared_ptr<query::Expression>& expr) {
		auto bin = std::dynamic_pointer_cast<query::BinaryOpExpr>(expr);
		if (!bin) return;
		if (bin->op == query::BinaryOperator::And) {
			visit(bin->left);
			visit(bin->right);
			return;
		}
		auto lf = std::dynamic_pointer_cast<query::FieldAccessExpr>(bin->left);
		auto rf = std::dynamic_pointer_cast<query::FieldAccessExpr>(bin->right);
		auto ll = std::dynamic_pointer_cast<query::LiteralExpr>(bin->left);
		auto rl = std::dynamic_pointer_cast<query::LiteralExpr>(bin->right);
		auto lv = lf ? std::dynamic_pointer_cast<query::VariableExpr>(lf->object) : nullptr;
		auto rv = rf ? std::dynamic_pointer_cast<query::VariableExpr>(rf->object) : nullptr;
		if (bin->op == query::BinaryOperator::Eq &&
		    lf && lv && lv->name == for_node.variable && rl) {
			source_query.predicates.push_back({lf->field, literalString(rl->value)});
		} else if (bin->op == query::BinaryOperator::Eq &&
		           rf && rv && rv->name == for_node.variable && ll) {
			source_query.predicates.push_back({rf->field, literalString(ll->value)});
		} else if (lf && lv && lv->name == for_node.variable && rl &&
		           (bin->op == query::BinaryOperator::Gt ||
		            bin->op == query::BinaryOperator::Gte ||
		            bin->op == query::BinaryOperator::Lt ||
		            bin->op == query::BinaryOperator::Lte)) {
			PredicateRange range;
			range.column = lf->field;
			for (auto& existing : source_query.rangePredicates) {
				if (existing.column == range.column) {
					range = existing;
					break;
				}
			}
			const auto value = literalString(rl->value);
			if (bin->op == query::BinaryOperator::Gt ||
			    bin->op == query::BinaryOperator::Gte) {
				range.lower = value;
				range.includeLower = bin->op == query::BinaryOperator::Gte;
			} else {
				range.upper = value;
				range.includeUpper = bin->op == query::BinaryOperator::Lte;
			}
			auto existing = std::find_if(
				source_query.rangePredicates.begin(),
				source_query.rangePredicates.end(),
				[&](const PredicateRange& candidate) {
					return candidate.column == range.column;
				});
			if (existing == source_query.rangePredicates.end()) {
				source_query.rangePredicates.emplace_back(std::move(range));
			} else {
				*existing = std::move(range);
			}
		}
	};
	for (const auto& filter : filters) {
		visit(filter->condition);
	}
	if (sort && !sort->specifications.empty()) {
		auto field = std::dynamic_pointer_cast<query::FieldAccessExpr>(
			sort->specifications.front().expression);
		auto var = field
			? std::dynamic_pointer_cast<query::VariableExpr>(field->object)
			: nullptr;
		if (!interface_mode_ && field && var &&
		    var->name == for_node.variable) {
			source_query.orderBy =
				OrderBy{field->field, !sort->specifications.front().ascending, 1000000};
		}
	}

	const auto options = aqlDispatchOptions();
	std::vector<nlohmann::json> rows;
	if (!options.allow_full_scan) {
		if (source_query.predicates.empty() &&
		    source_query.rangePredicates.empty() && !source_query.orderBy) {
			return Err<std::vector<nlohmann::json>>(
				errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
				"AQL source requires an index; full scan is disabled");
		}
		auto entities = executeAndEntitiesAql(
			source_query, options.optimize, false,
			request ? *request : RequestContext{}, stop_reason);
		if (!entities) {
			return Err<std::vector<nlohmann::json>>(
				entities.error().code(), entities.error().context());
		}
		rows.reserve(entities->size());
		for (const auto& entity : *entities) {
			if (auto stopped = stopError()) return std::move(*stopped);
			try {
				auto row = nlohmann::json::parse(entity.toJson());
				row["_key"] = entity.getPrimaryKey();
				rows.emplace_back(std::move(row));
			} catch (const std::exception& ex) {
				return Err<std::vector<nlohmann::json>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot serialize source row '" + entity.getPrimaryKey() +
						"': " + ex.what());
			}
		}
		return Ok(std::move(rows));
	}

	const std::string prefix =
		KeySchema::makeRelationalKey(for_node.collection, "");
	const size_t scan_limit =
		request ? request->fullScanEntryLimit() : 0;
	size_t scanned_entries = 0;
	bool scan_limit_exceeded = false;
	bool corrupt = false;
	std::string corrupt_pk;
	auto consume = [&](std::string_view key, std::string_view value) -> bool {
		if (request && request->shouldStop()) return false;
		if (scan_limit != 0 && scanned_entries >= scan_limit) {
			scan_limit_exceeded = true;
			return false;
		}
		++scanned_entries;
		const auto parsed_key = KeySchema::parseKey(key);
		if (!parsed_key) {
			corrupt = true;
			corrupt_pk = std::string(key);
			return false;
		}
		const std::string pk(parsed_key->primary_key);
		try {
			auto entity = BaseEntity::deserialize(
				pk, std::vector<std::uint8_t>(value.begin(), value.end()));
			auto row = nlohmann::json::parse(entity.toJson());
			row["_key"] = pk;
			rows.emplace_back(std::move(row));
			return true;
		} catch (...) {
			corrupt = true;
			corrupt_pk = pk;
			return false;
		}
	};
	const auto scan = db_
		? db_->scanPrefix(prefix, consume)
		: (storage_
			? storage_->scanPrefix(prefix, consume)
			: ErrVoid(errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
			          "AQL source storage provider is unavailable"));
	if (!scan) {
		if (scan_limit_exceeded) {
			return Err<std::vector<nlohmann::json>>(
				errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
				"Semantic AQL scan exceeded max scan entries of " +
					std::to_string(scan_limit));
		}
		return Err<std::vector<nlohmann::json>>(
			scan.error().code(), scan.error().context());
	}
	if (auto stopped = stopError()) return std::move(*stopped);
	if (scan_limit_exceeded) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
			"Semantic AQL scan exceeded max scan entries of " +
				std::to_string(scan_limit));
	}
	if (corrupt) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"Cannot deserialize AQL source row '" + corrupt_pk + "'");
	}
	return Ok(std::move(rows));
}

// Helper: Analyze if filters contain equi-join condition for hash-join optimization
struct EquiJoinCondition {
	bool found = false;
	std::string left_var;
	std::string left_field;
	std::string right_var;
	std::string right_field;
};

/**
 * @brief Analyze Equi Join.
 * @param[in] filters Input parameter.
 * @param[in] var1 Input parameter.
 * @param[in] var2 Input parameter.
 * @return Return value.
 * @details Calls: getType(), checkFieldAccess(), empty().
 */
static EquiJoinCondition analyzeEquiJoin(
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::string& var1,
	const std::string& var2
) {
	EquiJoinCondition result;
	
	for (const auto& filter : filters) {
		auto expr = filter->condition;
		if (expr->getType() != query::ASTNodeType::BinaryOp) {
		  continue;
		}
		
		auto bin = std::static_pointer_cast<query::BinaryOpExpr>(expr);
		if (bin->op != query::BinaryOperator::Eq) {
		  continue;
		}
		
		// Check if left is var.field and right is var.field
		auto checkFieldAccess = [](const std::shared_ptr<query::Expression>& e) -> std::pair<std::string, std::string> {
			if (e->getType() != query::ASTNodeType::FieldAccess) return {"", ""};
			auto fa = std::static_pointer_cast<query::FieldAccessExpr>(e);
			if (fa->object->getType() != query::ASTNodeType::Variable) return {"", ""};
			auto varExpr = std::static_pointer_cast<query::VariableExpr>(fa->object);
			return {varExpr->name, fa->field};
		};
		
		auto [lvar, lfield] = checkFieldAccess(bin->left);
		auto [rvar, rfield] = checkFieldAccess(bin->right);
		
		if (lvar.empty() || rvar.empty()) {
		  continue;
		}
		
		// Check if this matches our two variables
		if ((lvar == var1 && rvar == var2) || (lvar == var2 && rvar == var1)) {
			result.found = true;
			result.left_var = lvar;
			result.left_field = lfield;
			result.right_var = rvar;
			result.right_field = rfield;
			return result;
		}
	}
	
	return result;
}

Result<std::vector<nlohmann::json>> QueryEngine::executeJoin(
	const std::vector<query::ForNode>& for_nodes,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::vector<query::LetNode>& let_nodes,
	const std::shared_ptr<query::ReturnNode>& return_node,
	const std::shared_ptr<query::SortNode>& sort,
	const std::shared_ptr<query::LimitNode>& limit,
	const RequestContext& request,
	StopReason* stop_reason,
	const EvaluationContext* parent_context
) const {
	return executeJoin(for_nodes, filters, let_nodes, return_node, sort, limit,
	                   request, stop_reason, parent_context, {});
}

Result<std::vector<nlohmann::json>> QueryEngine::executeJoin(
	const std::vector<query::ForNode>& for_nodes,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::vector<query::LetNode>& let_nodes,
	const std::shared_ptr<query::ReturnNode>& return_node,
	const std::shared_ptr<query::SortNode>& sort,
	const std::shared_ptr<query::LimitNode>& limit,
	const RequestContext& request,
	StopReason* stop_reason,
	const EvaluationContext* parent_context,
	AutoMLPredictor automl_predictor
) const {
	return executeJoin(for_nodes, filters, let_nodes, return_node, sort, limit,
	                   parent_context, &request, stop_reason,
	                   std::move(automl_predictor));
}

Result<std::vector<nlohmann::json>> QueryEngine::executeJoin(
	const std::vector<query::ForNode>& for_nodes,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::vector<query::LetNode>& let_nodes,
	const std::shared_ptr<query::ReturnNode>& return_node,
	const std::shared_ptr<query::SortNode>& sort,
	const std::shared_ptr<query::LimitNode>& limit,
	const EvaluationContext* parent_context,
	const RequestContext* request,
	StopReason* stop_reason
) const {
	return executeJoin(for_nodes, filters, let_nodes, return_node, sort, limit,
	                   parent_context, request, stop_reason, {});
}

Result<std::vector<nlohmann::json>> QueryEngine::executeJoin(
	const std::vector<query::ForNode>& for_nodes,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::vector<query::LetNode>& let_nodes,
	const std::shared_ptr<query::ReturnNode>& return_node,
	const std::shared_ptr<query::SortNode>& sort,
	const std::shared_ptr<query::LimitNode>& limit,
	const EvaluationContext* parent_context,  // Phase 4.1
	const RequestContext* request,
	StopReason* stop_reason,
	AutoMLPredictor automl_predictor
) const {
	auto span = Tracer::startSpan("QueryEngine.executeJoin");
	span.setAttribute("join.for_count", static_cast<int64_t>(for_nodes.size()));
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	StopReason observed_join_stop = StopReason::None;
	const auto shouldStopJoin = [&]() {
		if (observed_join_stop == StopReason::None && request) {
			observed_join_stop = request->stopReason();
		}
		return observed_join_stop != StopReason::None;
	};
	const auto stopped = [&](StopReason reason) {
		if (observed_join_stop != StopReason::None) {
			reason = observed_join_stop;
		} else if (reason == StopReason::None && request) {
			reason = request->stopReason();
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		span.setStatus(false, reason == StopReason::Cancelled ? "cancelled" : "deadline");
		return Err<std::vector<nlohmann::json>>(
			reason == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			reason == StopReason::Cancelled ? "Join cancelled" : "Join deadline exceeded");
	};
	if (shouldStopJoin()) {
		return stopped(observed_join_stop);
	}
	
	if (for_nodes.empty()) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"executeJoin: No FOR clauses provided"
		);
	}
	
	std::vector<nlohmann::json> results;
	std::vector<nlohmann::json> result_sort_values;
	bool join_corruption_observed = false;
	std::string join_corruption_pk;
	const auto join_limits = aqlDispatchOptions().limits;
	bool join_resource_exhausted = false;
	errors::ErrorCode join_resource_code =
		errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED;
	std::string join_resource_message;
	const auto appendJoinResult =
		[&](nlohmann::json row, const EvaluationContext& source) {
		if (sort && !sort->specifications.empty()) {
			auto sort_value = evaluateExpression(
				sort->specifications.front().expression, source);
			if (!sort_value) {
				join_resource_exhausted = true;
				join_resource_code =
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED;
				join_resource_message =
					"Cannot evaluate SORT on source row: " +
					sort_value.error().message();
				return false;
			}
			result_sort_values.emplace_back(std::move(*sort_value));
		}
		results.emplace_back(std::move(row));
		return true;
	};
	std::function<bool(const nlohmann::json&)> contains_automl_call;
	contains_automl_call = [&](const nlohmann::json& node) {
		if (node.is_object()) {
			const auto type = node.find("type");
			if (type != node.end() && type->is_string() && *type == "function_call") {
				const auto name = node.find("name");
				auto function_name = name != node.end() && name->is_string()
					? name->get<std::string>() : std::string{};
				std::transform(function_name.begin(), function_name.end(),
					function_name.begin(), [](unsigned char ch) {
						return static_cast<char>(std::toupper(ch));
					});
				if (function_name == "AUTOML_PREDICT") {
					return true;
				}
			}
			for (const auto& [key, value] : node.items()) {
				(void)key;
				if (contains_automl_call(value)) {
					return true;
				}
			}
		} else if (node.is_array()) {
			for (const auto& value : node) {
				if (contains_automl_call(value)) {
					return true;
				}
			}
		}
		return false;
	};
	const bool query_uses_automl_predict = std::any_of(
		let_nodes.begin(), let_nodes.end(), [&](const query::LetNode& let) {
			return let.expression &&
				contains_automl_call(let.expression->toJSON());
		});
	if (query_uses_automl_predict && !automl_predictor) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"AUTOML_PREDICT requires an authorized request-scoped provider");
	}
	if (query_uses_automl_predict &&
		(!request || request->fullScanEntryLimit() == 0)) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"AUTOML_PREDICT requires a nonzero request scan budget");
	}
	bool automl_let_evaluation_failed = false;

	// A query-local engine keeps the borrowed ProcessMining pointer valid for every
	// LET evaluation without introducing shared mutable state on QueryEngine.
	std::unique_ptr<themis::ProcessMining> process_mining;
	if (db_ != nullptr && !let_nodes.empty()) {
		process_mining = std::make_unique<themis::ProcessMining>(*db_);
	}

	std::function<bool(const std::string&, const std::string&)> access_checker;
	std::string access_caller_id;
	const auto access_config = snapshotCollectionAccessConfig();
	access_checker = access_config.checker;
	access_caller_id = access_config.caller_id;
	const auto configureLetEvaluator = [&](query::LetEvaluator& evaluator) {
		if (secIdx_) {
			evaluator.setSecondaryIndexManager(secIdx_);
		}
		if (process_mining) {
			evaluator.setProcessMining(process_mining.get());
		}
		if (access_checker) {
			evaluator.setCollectionAccessChecker(
				[access_checker, access_caller_id](const std::string& collection) {
					return access_checker(collection, access_caller_id);
				});
		}
		if (automl_predictor) {
			evaluator.setAutoMLPredictor(automl_predictor);
		}
	};
	
	// Phase 4.1: Initialize context with parent CTEs if provided
	EvaluationContext initial_context = {};
	if (parent_context) {
		initial_context.cte_results = parent_context->cte_results;
		initial_context.bm25_scores = parent_context->bm25_scores;
		initial_context.cte_cache = parent_context->cte_cache;
	}
	
	// Phase 4.3: Initialize CTE cache if not inherited from parent
	if (!initial_context.cte_cache) {
		query::CTECache::Config cache_config;
		cache_config.max_memory_bytes = 100 * 1024 * 1024; // 100MB default
		cache_config.spill_directory = "./themis_cte_spill";
		cache_config.enable_compression = false;
		cache_config.auto_cleanup = true;
		initial_context.cte_cache = std::make_shared<query::CTECache>(cache_config);
	}
	
	// OPTIMIZATION: Predicate Push-down
	// Classify filters by which variables they reference
	std::map<std::string, std::vector<std::shared_ptr<query::FilterNode>>> single_var_filters;
	std::vector<std::shared_ptr<query::FilterNode>> multi_var_filters;
	
	for (const auto& filter : filters) {
		std::set<std::string> vars;
		collectVariables(filter->condition, vars);
		
		if (vars.size() == 1) {
			// Single-variable filter: can be pushed down
			single_var_filters[*vars.begin()].push_back(filter);
			span.setAttribute("join.pushed_filters", static_cast<int64_t>(single_var_filters.size()));
		} else {
			// Multi-variable filter: must be applied after join
			multi_var_filters.push_back(filter);
		}
	}
	
	// OPTIMIZATION: Hash-Join for 2-way equi-joins
	if (for_nodes.size() == 2) {
		auto equiJoin = analyzeEquiJoin(multi_var_filters, for_nodes[0].variable, for_nodes[1].variable);
		if (equiJoin.found) {
			span.setAttribute("join.algorithm", "hash_join");
			THEMIS_DEBUG("Using hash-join for {} = {}", 
				equiJoin.left_var + "." + equiJoin.left_field,
				equiJoin.right_var + "." + equiJoin.right_field);
			
			// Build phase: Create hash table from first collection
			std::unordered_map<std::string, std::vector<nlohmann::json>> hash_table;
			const auto& build_for = for_nodes[0];
			
			// Phase 4.4: Check if build side is a CTE
			auto build_cte = initial_context.getCTE(build_for.collection);
			if (build_cte.has_value()) {
				// Build from CTE results
				for (const auto& doc : build_cte.value()) {
					if (shouldStopJoin()) {
						return stopped(observed_join_stop);
					}
					// Apply pushed-down filters
					auto build_filters = single_var_filters.find(build_for.variable);
					if (build_filters != single_var_filters.end()) {
						EvaluationContext filter_ctx = initial_context;
						filter_ctx.bind(build_for.variable, doc);
						bool pass = true;
						for (const auto& filter : build_filters->second) {
							if (!evaluateCondition(filter->condition, filter_ctx)) {
								pass = false;
								break;
							}
						}
						if (!pass) {
						  continue;
						}
					}
					
					// Extract join key
					std::string join_key_field = (equiJoin.left_var == build_for.variable) 
						? equiJoin.left_field 
						: equiJoin.right_field;
					
					if (doc.contains(join_key_field)) {
						std::string join_key = doc[join_key_field].dump();
						auto [bucket_it, inserted] = hash_table.try_emplace(std::move(join_key));
						bucket_it->second.push_back(doc);
					}
				}
			} else {
				// Load the build side through the canonical indexed-or-explicit-scan source.
				auto build_filters = single_var_filters.find(build_for.variable);
				auto build_rows = loadAqlForRows_(
					build_for, filters, sort, request, stop_reason);
				if (!build_rows) {
					return Err<std::vector<nlohmann::json>>(
						build_rows.error().code(), build_rows.error().context());
				}
				for (const auto& doc : *build_rows) {
						// Apply pushed-down filters
						if (build_filters != single_var_filters.end()) {
							EvaluationContext filter_ctx = initial_context;
							filter_ctx.bind(build_for.variable, doc);
							bool pass = true;
							for (const auto& filter : build_filters->second) {
								if (!evaluateCondition(filter->condition, filter_ctx)) {
									pass = false;
									break;
								}
							}
							if (!pass) continue;
						}
						
						// Extract join key
						std::string join_key_field = (equiJoin.left_var == build_for.variable) 
							? equiJoin.left_field 
							: equiJoin.right_field;
						
						if (doc.contains(join_key_field)) {
							std::string join_key = doc[join_key_field].dump();
							auto [bucket_it, inserted] = hash_table.try_emplace(std::move(join_key));
							bucket_it->second.push_back(doc);
						}
				}
				if (shouldStopJoin()) {
					return stopped(observed_join_stop);
				}
				if (join_resource_exhausted) {
					return Err<std::vector<nlohmann::json>>(
						join_resource_code, join_resource_message);
				}
				if (join_corruption_observed) {
					return Err<std::vector<nlohmann::json>>(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"Cannot deserialize JOIN build row '" +
							join_corruption_pk + "'");
				}
			}
			
			// Probe phase: Scan second collection and probe hash table
			const auto& probe_for = for_nodes[1];
			
			// Apply pushed-down filters for probe side
			auto probe_filters = single_var_filters.find(probe_for.variable);
			
			// Phase 4.4: Check if probe side is a CTE
			auto probe_cte = initial_context.getCTE(probe_for.collection);

			for (auto& [join_key, bucket] : hash_table) {
				std::sort(bucket.begin(), bucket.end(), stableJsonLess);
			}
		
			auto processProbeDoc = [&]([[maybe_unused]] const nlohmann::json& doc) {
				if (shouldStopJoin() || automl_let_evaluation_failed) {
					return;
				}
				// Apply pushed-down filters
				if (probe_filters != single_var_filters.end()) {
					EvaluationContext filter_ctx = initial_context;
					filter_ctx.bind(probe_for.variable, doc);
					bool pass = true;
					for (const auto& filter : probe_filters->second) {
						if (!evaluateCondition(filter->condition, filter_ctx)) {
							pass = false;
							break;
						}
					}
					if (!pass) {
						return;
					}
				}
			
				// Extract join key
				const std::string join_key_field = (equiJoin.right_var == probe_for.variable)
					? equiJoin.right_field
					: equiJoin.left_field;
				if (!doc.contains(join_key_field)) {
					return;
				}
				const std::string join_key = doc[join_key_field].dump();
			
				// Probe hash table
				auto it = hash_table.find(join_key);
				if (it == hash_table.end()) {
					return;
				}
			
				for (const auto& build_doc : it->second) {
					if (shouldStopJoin()) {
						return;
					}
					EvaluationContext ctx = initial_context;
					ctx.bind(build_for.variable, build_doc);
					ctx.bind(probe_for.variable, doc);
				
					// Process LET bindings using LetEvaluator to ensure nested references resolve correctly
					query::LetEvaluator letEval;
					configureLetEvaluator(letEval);
					nlohmann::json currentDoc;
					currentDoc.emplace(build_for.variable, build_doc);
					currentDoc.emplace(probe_for.variable, doc);
					for (const auto& let : let_nodes) {
						if (!letEval.evaluateLet(let, currentDoc)) {
							THEMIS_WARN("LET evaluation failed for variable '{}' in hash-join", let.variable);
							if (query_uses_automl_predict) {
								automl_let_evaluation_failed = true;
								return;
							}
							continue;
						}
						auto letVal = letEval.resolveVariable(let.variable);
						if (letVal.has_value()) {
							ctx.bind(let.variable, letVal.value());
							currentDoc[let.variable] = letVal.value();
						}
					}
				
					bool passFilters = true;
					for (const auto& filter : multi_var_filters) {
						// Skip the equi-join condition that we already handled via hash table lookup
						if (filter->condition->getType() == query::ASTNodeType::BinaryOp) {
							auto bin = std::static_pointer_cast<query::BinaryOpExpr>(filter->condition);
							if (bin->op == query::BinaryOperator::Eq) {
								const bool isJoinPredicate = [&]() {
									if (bin->left->getType() != query::ASTNodeType::FieldAccess) {
									  return false;
									}
									if (bin->right->getType() != query::ASTNodeType::FieldAccess) {
									  return false;
									}
									auto lfa = std::static_pointer_cast<query::FieldAccessExpr>(bin->left);
									auto rfa = std::static_pointer_cast<query::FieldAccessExpr>(bin->right);
									if (lfa->object->getType() != query::ASTNodeType::Variable) {
									  return false;
									}
									if (rfa->object->getType() != query::ASTNodeType::Variable) {
									  return false;
									}
									auto lvar = std::static_pointer_cast<query::VariableExpr>(lfa->object)->name;
									auto rvar = std::static_pointer_cast<query::VariableExpr>(rfa->object)->name;
									return (lvar == equiJoin.left_var && lfa->field == equiJoin.left_field &&
									        rvar == equiJoin.right_var && rfa->field == equiJoin.right_field);
								}();
								if (isJoinPredicate) {
									continue;
								}
							}
						}
					
						if (!evaluateCondition(filter->condition, ctx)) {
							passFilters = false;
							break;
						}
					}
				
					if (!passFilters) {
						continue;
					}
				
					if (return_node) {
						auto result_or_err = evaluateExpression(return_node->expression, ctx);
						if (!result_or_err) {
							// Expression evaluation failed - log and skip this result
							THEMIS_WARN("Expression evaluation failed in join: {}", result_or_err.error().message());
							continue;
						}
						if (!appendJoinResult(std::move(*result_or_err), ctx)) {
							return;
						}
					}
				}
			};
			
			// Execute probe based on CTE or table
			if (probe_cte.has_value()) {
				// Probe from CTE
				auto ordered_probe_docs = probe_cte.value();
				std::sort(ordered_probe_docs.begin(), ordered_probe_docs.end(), stableJsonLess);
				for (const auto& doc : ordered_probe_docs) {
					processProbeDoc(doc);
					if (shouldStopJoin() || automl_let_evaluation_failed) {
						break;
					}
				}
			} else {
				auto probe_rows = loadAqlForRows_(
					probe_for, filters, sort, request, stop_reason);
				if (!probe_rows) {
					return Err<std::vector<nlohmann::json>>(
						probe_rows.error().code(), probe_rows.error().context());
				}
				auto ordered_probe_docs = std::move(*probe_rows);
				if (shouldStopJoin()) {
					return stopped(observed_join_stop);
				}
				if (join_resource_exhausted) {
					return Err<std::vector<nlohmann::json>>(
						join_resource_code, join_resource_message);
				}
				if (join_corruption_observed) {
					return Err<std::vector<nlohmann::json>>(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"Cannot deserialize JOIN probe row '" +
							join_corruption_pk + "'");
				}
				std::sort(ordered_probe_docs.begin(), ordered_probe_docs.end(), stableJsonLess);
				for (const auto& doc : ordered_probe_docs) {
					processProbeDoc(doc);
					if (shouldStopJoin() || automl_let_evaluation_failed ||
					    join_resource_exhausted) {
						break;
					}
				}
			}
			if (join_resource_exhausted) {
				return Err<std::vector<nlohmann::json>>(
					join_resource_code, join_resource_message);
			}
			if (automl_let_evaluation_failed) {
				return Err<std::vector<nlohmann::json>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					"AUTOML_PREDICT LET evaluation failed; result set discarded");
			}
			if (shouldStopJoin()) {
				return stopped(observed_join_stop);
			}
			
			// Apply SORT/LIMIT and return
			goto apply_sort_limit;
		}
	}
	
	// FALLBACK: Nested-loop join implementation
	{
		span.setAttribute("join.algorithm", "nested_loop");

		// FOR var1 IN coll1 FOR var2 IN coll2 FILTER var1.x == var2.y RETURN {v1: var1, v2: var2}
		bool join_stopped = false;
		bool nested_scan_failed = false;
		errors::ErrorCode nested_scan_code = errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED;
		std::string nested_scan_context;
		std::function<void(size_t, EvaluationContext)> nestedLoop;
		nestedLoop = [&](size_t depth, EvaluationContext ctx) {
			if (join_stopped || shouldStopJoin()) {
				join_stopped = true;
				return;
			}
			if (depth >= for_nodes.size()) {
				// Process LET bindings using LetEvaluator
				query::LetEvaluator letEval;
				configureLetEvaluator(letEval);
				nlohmann::json currentDoc; // Aggregate all bindings for LET evaluation
				std::vector<std::pair<std::string, nlohmann::json>> sorted_bindings;
				sorted_bindings.reserve(ctx.bindings.size());
				for (const auto& [var, val] : ctx.bindings) {
					sorted_bindings.emplace_back(var, val);
				}
				std::sort(sorted_bindings.begin(), sorted_bindings.end(),
					[](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
				for (const auto& [var, val] : sorted_bindings) {
					currentDoc.emplace(var, val);
				}
				
				for (const auto& let : let_nodes) {
					// Evaluate LET with LetEvaluator for proper variable resolution
					if (!letEval.evaluateLet(let, currentDoc)) {
						THEMIS_WARN("LET evaluation failed for variable '{}', skipping result", let.variable);
						if (query_uses_automl_predict) {
							automl_let_evaluation_failed = true;
							join_stopped = true;
						}
						return;
					}
					// Bind LET variable to context for downstream use
					auto letVal = letEval.resolveVariable(let.variable);
					if (letVal.has_value()) {
						ctx.bind(let.variable, letVal.value());
						currentDoc[let.variable] = letVal.value(); // Update for subsequent LETs
					}
				}
				
				// Apply multi-variable FILTER conditions
				bool passFilters = true;
				for (const auto& filter : multi_var_filters) {
					if (!evaluateCondition(filter->condition, ctx)) {
						passFilters = false;
						break;
					}
				}
				
				if (!passFilters) {
				  return;
				}
				
				// Evaluate RETURN expression
				if (return_node) {
					auto result_or_err = evaluateExpression(return_node->expression, ctx);
					if (!result_or_err) {
						// Expression evaluation failed - log and skip this result
						THEMIS_WARN("Expression evaluation failed in nested loop join: {}", result_or_err.error().message());
						return;
					}
					if (!appendJoinResult(std::move(*result_or_err), ctx)) {
						join_stopped = true;
						return;
					}
				}
				return;
			}
			
			// Load all documents from current collection
			const auto& for_node = for_nodes[depth];
			
			// Phase 4.4: Check if collection is a CTE
			auto cte_data = ctx.getCTE(for_node.collection);
			if (cte_data.has_value()) {
				// Iterate over CTE results instead of table scan
				auto ordered_cte_docs = cte_data.value();
				std::sort(ordered_cte_docs.begin(), ordered_cte_docs.end(), stableJsonLess);
				for (const auto& doc : ordered_cte_docs) {
					if (shouldStopJoin() || join_resource_exhausted) {
						join_stopped = true;
						return;
					}
					// Apply pushed-down filters
					auto push_filters = single_var_filters.find(for_node.variable);
					if (push_filters != single_var_filters.end()) {
						EvaluationContext filter_ctx = ctx;
						filter_ctx.bind(for_node.variable, doc);
						bool pass = true;
						for (const auto& filter : push_filters->second) {
							if (!evaluateCondition(filter->condition, filter_ctx)) {
								pass = false;
								break;
							}
						}
						if (!pass) continue; // Skip this result
					}
					
					// Bind current variable
					EvaluationContext newCtx = ctx;
					newCtx.bind(for_node.variable, doc);
					
					// Recurse to next FOR level
					nestedLoop(depth + 1, newCtx);
				}
				return; // CTE iteration complete
			}
			
			auto push_filters = single_var_filters.find(for_node.variable);
			auto loaded_rows = loadAqlForRows_(
				for_node, filters, sort, request, stop_reason);
			if (!loaded_rows) {
				join_stopped = true;
				nested_scan_failed = true;
				nested_scan_code = loaded_rows.error().code();
				nested_scan_context = loaded_rows.error().context();
				return;
			}
			auto ordered_scan_docs = std::move(*loaded_rows);
			for (auto it = ordered_scan_docs.begin();
			     it != ordered_scan_docs.end();) {
				EvaluationContext filter_ctx = ctx;
				filter_ctx.bind(for_node.variable, *it);
				bool pass = true;
				if (push_filters != single_var_filters.end()) {
					for (const auto& filter : push_filters->second) {
						if (!evaluateCondition(filter->condition, filter_ctx)) {
							pass = false;
							break;
						}
					}
				}
				if (!pass) it = ordered_scan_docs.erase(it);
				else ++it;
			}
			if (shouldStopJoin()) {
				join_stopped = true;
			}
			if (join_stopped) {
				return;
			}

			std::sort(ordered_scan_docs.begin(), ordered_scan_docs.end(), stableJsonLess);

			for (const auto& doc : ordered_scan_docs) {
				if (join_stopped || shouldStopJoin() ||
				    join_resource_exhausted) {
					join_stopped = true;
					break;
				}
				// Bind current variable
				EvaluationContext newCtx = ctx;
				newCtx.bind(for_node.variable, doc);

				// Recurse to next FOR level
				nestedLoop(depth + 1, newCtx);
			}
		};
		
		nestedLoop(0, initial_context);
		if (join_resource_exhausted) {
			return Err<std::vector<nlohmann::json>>(
				join_resource_code, join_resource_message);
		}
		if (automl_let_evaluation_failed) {
			return Err<std::vector<nlohmann::json>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"AUTOML_PREDICT LET evaluation failed; result set discarded");
		}
		if (nested_scan_failed) {
			return Err<std::vector<nlohmann::json>>(nested_scan_code, nested_scan_context);
		}
		if (join_stopped) {
			if (request) {
				return stopped(observed_join_stop);
			}
			return Err<std::vector<nlohmann::json>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Join parallel task did not complete; partial results discarded");
		}
	}
	
apply_sort_limit:
	if (shouldStopJoin()) {
		return stopped(observed_join_stop);
	}
	// Apply SORT if specified
	if (sort && !sort->specifications.empty()) {
		const auto& spec = sort->specifications[0];
		if (result_sort_values.size() != results.size()) {
			return Err<std::vector<nlohmann::json>>(
				errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
				"SORT source values do not match result rows");
		}
		std::vector<size_t> order(results.size());
		std::iota(order.begin(), order.end(), 0);
		std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
			const auto& left = result_sort_values[a];
			const auto& right = result_sort_values[b];
			if (left == right) return stableJsonLess(results[a], results[b]);
			return spec.ascending ? left < right : left > right;
		});
		std::vector<nlohmann::json> sorted;
		sorted.reserve(results.size());
		for (const auto index : order) {
			sorted.emplace_back(std::move(results[index]));
		}
		results = std::move(sorted);
	} else {
		std::sort(results.begin(), results.end(), stableJsonLess);
	}
	
	// Apply LIMIT if specified
	if (limit) {
		// Guard against negative int64_t values: cast to size_t only after clamping.
		size_t offset = (limit->offset <= 0) ? 0 : static_cast<size_t>(limit->offset);
		size_t count  = (limit->count  <= 0) ? 0 : static_cast<size_t>(limit->count);
		if (offset >= results.size()) {
			results.clear();
		} else {
			size_t end = std::min(offset + count, results.size());
			results = std::vector<nlohmann::json>(
				results.begin() + offset,
				results.begin() + end
			);
		}
	}

	const auto limit_result =
		validateAqlResultLimits(results, join_limits);
	if (!limit_result) {
		return Err<std::vector<nlohmann::json>>(
			limit_result.error().code(), limit_result.error().context());
	}
	
	span.setAttribute("join.result_count", static_cast<int64_t>(results.size()));
	span.setStatus(true);
	return Ok(std::move(results));
}

Result<std::vector<nlohmann::json>> QueryEngine::executeGroupBy(
	const query::ForNode& for_node,
	const std::shared_ptr<query::CollectNode>& collect,
	const std::vector<std::shared_ptr<query::FilterNode>>& filters,
	const std::shared_ptr<query::ReturnNode>& return_node,
	const RequestContext* request,
	StopReason* stop_reason
) const {
	auto span = Tracer::startSpan("QueryEngine.executeGroupBy");
	
	if (!collect) {
		return Err<std::vector<nlohmann::json>>(
			errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
			"executeGroupBy: No GROUP BY clause provided"
		);
	}
	
	// Hash-based grouping
	std::unordered_map<std::string, std::vector<nlohmann::json>> groups;
	
	auto source = loadAqlForRows_(
		for_node, filters, nullptr, request, stop_reason);
	if (!source) {
		return Err<std::vector<nlohmann::json>>(
			source.error().code(), source.error().context());
	}
	for (const auto& doc : *source) {
		if (request && request->shouldStop()) {
			const auto reason = request->stopReason();
			if (stop_reason) *stop_reason = reason;
			return Err<std::vector<nlohmann::json>>(
				reason == StopReason::Cancelled
					? errors::ErrorCode::ERR_QUERY_CANCELLED
					: errors::ErrorCode::ERR_QUERY_TIMEOUT,
				reason == StopReason::Cancelled
					? "COLLECT cancelled"
					: "COLLECT deadline exceeded");
		}
		EvaluationContext ctx;
		ctx.bind(for_node.variable, doc);
			
			// Apply FILTER conditions
			bool passFilters = true;
			for (const auto& filter : filters) {
				if (!evaluateCondition(filter->condition, ctx)) {
					passFilters = false;
					break;
				}
			}
			if (!passFilters) continue;
			
			nlohmann::json group_key = nlohmann::json::array();
			if (!collect->groups.empty()) {
				auto group_key_result =
					evaluateExpression(collect->groups[0].second, ctx);
				if (!group_key_result) {
					THEMIS_WARN("Failed to evaluate group key: {}",
						group_key_result.error().message());
					continue;
				}
				group_key = std::move(*group_key_result);
			}
			const std::string key_str = group_key.dump();
			
			auto [group_it, inserted] = groups.try_emplace(std::move(key_str));
			group_it->second.push_back(doc);
	}
	
	// Compute aggregations
	std::vector<nlohmann::json> results = {};

	results.reserve(groups.size());
	std::vector<std::string> sorted_group_keys = {};

	sorted_group_keys.reserve(groups.size());
	for (const auto& [group_key, _] : groups) {
		sorted_group_keys.push_back(group_key);
	}
	std::sort(sorted_group_keys.begin(), sorted_group_keys.end());
	
	for (const auto& key_str : sorted_group_keys) {
		const auto& docs = groups.at(key_str);
		std::vector<const nlohmann::json*> ordered_docs = {};

		ordered_docs.reserve(docs.size());
		for (const auto& doc : docs) {
			ordered_docs.push_back(&doc);
		}
		std::sort(ordered_docs.begin(), ordered_docs.end(), stableJsonPtrLess);
		EvaluationContext ctx;
		
		// Bind group key variable
		if (!collect->groups.empty()) {
			auto groupKey = nlohmann::json::parse(key_str);
			ctx.bind(collect->groups[0].first, groupKey);
		}
		
		// Compute aggregations
		for (const auto& agg : collect->aggregations) {
			nlohmann::json aggValue = nullptr;
			
			std::string funcUpper = agg.funcName;
			std::transform(funcUpper.begin(), funcUpper.end(), funcUpper.begin(), ::toupper);
			
			if (funcUpper == "COUNT") {
				aggValue = static_cast<int64_t>(docs.size());
			} else if (funcUpper == "SUM") {
				double sum = 0.0;
				for (const auto* doc : ordered_docs) {
					EvaluationContext docCtx;
					docCtx.bind(for_node.variable, *doc);
					auto val_or_err = evaluateExpression(agg.argument, docCtx);
					if (val_or_err && val_or_err.value().is_number()) {
						sum += val_or_err.value().get<double>();
					}
				}
				aggValue = sum;
			} else if (funcUpper == "AVG") {
				double sum = 0.0;
				int count = 0;
				for (const auto* doc : ordered_docs) {
					EvaluationContext docCtx;
					docCtx.bind(for_node.variable, *doc);
					auto val_or_err = evaluateExpression(agg.argument, docCtx);
					if (val_or_err && val_or_err.value().is_number()) {
						sum += val_or_err.value().get<double>();
						count++;
					}
				}
				aggValue = (count > 0) ? (sum / count) : 0.0;
			} else if (funcUpper == "MIN") {
				double minVal = std::numeric_limits<double>::max();
				for (const auto* doc : ordered_docs) {
					EvaluationContext docCtx;
					docCtx.bind(for_node.variable, *doc);
					auto val_or_err = evaluateExpression(agg.argument, docCtx);
					if (val_or_err && val_or_err.value().is_number()) {
						minVal = std::min(minVal, val_or_err.value().get<double>());
					}
				}
				aggValue = minVal;
			} else if (funcUpper == "MAX") {
				double maxVal = std::numeric_limits<double>::lowest();
				for (const auto* doc : ordered_docs) {
					EvaluationContext docCtx;
					docCtx.bind(for_node.variable, *doc);
					auto val_or_err = evaluateExpression(agg.argument, docCtx);
					if (val_or_err && val_or_err.value().is_number()) {
						maxVal = std::max(maxVal, val_or_err.value().get<double>());
					}
				}
				aggValue = maxVal;
			}
			
			ctx.bind(agg.varName, std::move(aggValue));
		}
		
		// Evaluate RETURN expression
		if (return_node) {
			auto result_or_err = evaluateExpression(return_node->expression, ctx);
			if (!result_or_err) {
				// Expression evaluation failed - log and skip this group
				THEMIS_WARN("Expression evaluation failed in group-by return: {}", result_or_err.error().message());
				continue;
			}
			results.emplace_back(std::move(*result_or_err));
		}
	}
	
	span.setAttribute("groupby.group_count", static_cast<int64_t>(results.size()));
	span.setStatus(true);
	return Ok(std::move(results));
}

/**
 * @brief Extract BBox From Filter.
 * @param[in] expr Input parameter.
 * @return Return value.
 */
static std::optional<utils::geo::MBR> extractBBoxFromFilter(
    const std::shared_ptr<themis::query::Expression>& expr
);

// Recursive Path Query Implementation (Multi-Hop Traversal with Temporal Support)
Result<std::vector<std::vector<std::string>>>
QueryEngine::executeRecursivePathQuery(const RecursivePathQuery& q) const {
	auto span = Tracer::startSpan("QueryEngine.executeRecursivePathQuery");
	span.setAttribute("query.start_node", q.start_node);
	span.setAttribute("query.end_node", q.end_node);
	span.setAttribute("query.max_depth", static_cast<int64_t>(q.max_depth));
	constexpr size_t kMaxTraversalDepth = 100;
	const size_t boundedDepth = std::min(q.max_depth, kMaxTraversalDepth);
	const int bfsDepth = static_cast<int>(
		std::min(boundedDepth, static_cast<size_t>(std::numeric_limits<int>::max())));
	span.setAttribute("query.max_depth_effective", static_cast<int64_t>(boundedDepth));
	
	if (!graphIdx_) {
		return Err<std::vector<std::vector<std::string>>>(ErrorCode::ERR_INDEX_NOT_FOUND, "GraphIndexManager nicht verfügbar");
	}
	
	if (q.start_node.empty()) {
		return Err<std::vector<std::vector<std::string>>>(ErrorCode::ERR_QUERY_INVALID_INPUT, "start_node darf nicht leer sein");
	}
	
	// Dynamische Branching-Faktor Schätzung (Sampling über erste 2 Tiefen)
	size_t sampledEdges = 0; size_t sampledVertices = 0; double branchingEstimate = 0.0;
	{
		std::unordered_set<std::string> frontier{q.start_node};
		for (size_t depth=0; depth<2 && !frontier.empty(); ++depth) {
			std::unordered_set<std::string> next = {};

			for (const auto &v : frontier) {
				auto [st, adj] = graphIdx_->outAdjacency(v);
				if (!st.ok) {
				  continue;
				}
				// Optional edge type filter
				for (auto &ai : adj) {
					if (!q.edge_type.empty() && ai.graphId != q.edge_type) continue; // simplistic match, adjust if edge_type stored differently
					next.insert(ai.targetPk);
				}
				sampledVertices++;
				sampledEdges += adj.size();
			}
			frontier.swap(next);
		}
		if (sampledVertices>0) {
		  branchingEstimate = static_cast<double>(sampledEdges) / static_cast<double>(sampledVertices);
		}
	}
	if (branchingEstimate <= 0.0) {
	  branchingEstimate = 1.0;
	}
	// Räumliche Selektivität schätzen wenn Constraint vorhanden (vereinfachte Annahme: bboxRatio falls extrahierbar)
	double spatialSelectivity = 1.0;
	if (q.spatial_constraint && q.spatial_constraint->spatial_filter) {
		auto bbox = extractBBoxFromFilter(q.spatial_constraint->spatial_filter);
		if (bbox && spatialIdx_ && spatialIdx_->hasSpatialIndex("vertices")) { // Tabelle "vertices" hypothetisch
			auto stats = spatialIdx_->getStats("vertices");
			double totalArea = (std::max)((stats.total_bounds.maxx - stats.total_bounds.minx) * (stats.total_bounds.maxy - stats.total_bounds.miny), 1e-9);
			double bboxArea = (std::max)((bbox->maxx - bbox->minx) * (bbox->maxy - bbox->miny), 0.0);
			spatialSelectivity = (std::min)((std::max)(bboxArea / totalArea, 0.0), 1.0);
		}
	}
	QueryOptimizer::GraphPathCostInput gci; gci.maxDepth = boundedDepth; gci.branchingFactor = static_cast<size_t>(std::ceil(branchingEstimate)); gci.hasSpatialConstraint = q.spatial_constraint.has_value(); gci.spatialSelectivity = spatialSelectivity;
	auto gcr = QueryOptimizer::estimateGraphPath(gci);
	span.setAttribute("optimizer.graph.branching_estimate", static_cast<int64_t>(branchingEstimate));
	span.setAttribute("optimizer.graph.expanded_estimate", static_cast<int64_t>(gcr.estimatedExpandedVertices));
	span.setAttribute("optimizer.graph.time_ms_estimate", gcr.estimatedTimeMs);
	// Frühabbruch bei sehr großer Expansion
	const double ABORT_THRESHOLD = 1e6; // heuristisch
	if (gcr.estimatedExpandedVertices > ABORT_THRESHOLD) {
		span.setAttribute("optimizer.graph.aborted", true);
		span.setStatus(true);
		return Ok(std::vector<std::vector<std::string>>{}); // leere Pfadliste als Schutz vor Explosion
	}
	// Temporal filter setup
	// REL-20: wrap stoll() calls in try/catch — valid_from/valid_to are user-supplied
	// strings; malformed or out-of-range values must not propagate an unhandled exception.
	auto parseTimestampMs = [](const std::string& s) -> std::optional<int64_t> {
		try {
			return std::stoll(s);
		} catch (...) {
      THEMIS_DEBUG("query_engine: unhandled exception caught");
			return std::nullopt;
		}
	};
	std::optional<int64_t> timestamp_ms = {};

	if (q.valid_from.has_value() && q.valid_to.has_value()) {
		auto from = parseTimestampMs(*q.valid_from);
		auto to   = parseTimestampMs(*q.valid_to);
		if (from.has_value() && to.has_value()) {
			// Use midpoint of time window as query timestamp
			timestamp_ms = (*from + *to) / 2;
		}
	} else if (q.valid_from.has_value()) {
		timestamp_ms = parseTimestampMs(*q.valid_from);
	} else if (q.valid_to.has_value()) {
		timestamp_ms = parseTimestampMs(*q.valid_to);
	}
	
	std::vector<std::vector<std::string>> allPaths;
	
	// If end_node is specified, use Dijkstra for single shortest path (early exit optimizations)
	if (!q.end_node.empty()) {
		GraphIndexManager::PathResult pathResult;
		GraphIndexManager::Status st;
		
	// Use edge_type filtering if specified
	bool hasTypeFilter = !q.edge_type.empty();
	std::string graphId = q.graph_id.empty() ? std::string("default") : q.graph_id;
		
		if (timestamp_ms.has_value()) {
			auto [status, result] = graphIdx_->dijkstraAtTime(
				q.start_node, q.end_node, *timestamp_ms, bfsDepth);
			st = status;
			pathResult = result;
		} else if (hasTypeFilter) {
			GraphIndexManager::PathConstraints constraints;
			constraints.max_edge_count = bfsDepth;
			constraints.unique_vertices = true;
			auto [status, result] = graphIdx_->dijkstraWithConstraints(
				q.start_node, q.end_node, constraints, q.edge_type, graphId);
			st = status;
			pathResult = result;
		} else {
			GraphIndexManager::PathConstraints constraints;
			constraints.max_edge_count = bfsDepth;
			constraints.unique_vertices = true;
			auto [status, result] = graphIdx_->dijkstraWithConstraints(
				q.start_node, q.end_node, constraints, {}, graphId);
			st = status;
			pathResult = result;
		}
		
		// "No path found" is not an error, just an empty result
		if (!st.ok && st.message.find("Kein Pfad gefunden") == std::string::npos
			&& st.message.find("No path found") == std::string::npos) {
			span.setStatus(false, st.message);
			return Err<std::vector<std::vector<std::string>>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, st.message);
		}
		// Early exit: if shortestPath flag set (from AQL sugar) and path found, skip spatial filtering unless required
		// bool needSpatial = q.spatial_constraint.has_value(); // unused currently
		if (q.end_node == q.start_node) {
			// Trivial path
			allPaths.emplace_back(std::vector<std::string>{q.start_node});
			span.setAttribute("query.path_count", static_cast<int64_t>(1));
			span.setStatus(true);
			return Ok(std::move(allPaths));
		}
		if (pathResult.path.size() > boundedDepth + 1) {
			span.setAttribute("query.path_count", static_cast<int64_t>(0));
			span.setStatus(true);
			return Ok(std::move(allPaths));
		}
		
		// Graph + Geo: Apply spatial filter to path vertices
		if (!pathResult.path.empty() && q.spatial_constraint.has_value()) {
			auto spatialSpan = Tracer::startSpan("spatial_filter_path");
			const auto& sc = *q.spatial_constraint;
			
			std::vector<std::string> filteredPath;
			bool pathValid = true;
			
			std::vector<std::optional<std::vector<std::uint8_t>>> vertexDataList;
			vertexDataList.reserve(pathResult.path.size());
			for (const auto& vertexPk : pathResult.path) {
				const auto [readStatus, value] =
					graphIdx_->readNodeDocument(vertexPk, graphId);
				if (!readStatus.ok) {
					return Err<std::vector<std::vector<std::string>>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						readStatus.message);
				}
				vertexDataList.emplace_back(std::move(value));
			}
			
			// Evaluate spatial filter for each vertex
			for (size_t i = 0; i <pathResult.path.size(); ++i) {
				const auto& vertexPk = pathResult.path[i];
				const auto& vertexDataOpt = vertexDataList[i];
				
				if (!vertexDataOpt.has_value()) {
					pathValid = false;
					break;
				}
				
				nlohmann::json vertex;
				try {
					auto entity = BaseEntity::deserialize(vertexPk, *vertexDataOpt);
					vertex = nlohmann::json::parse(entity.toJson());
				} catch (...) {
        THEMIS_DEBUG("query_engine: unhandled exception caught");
					pathValid = false;
					break;
				}
				
				// Evaluate spatial filter
				EvaluationContext ctx;
				ctx.bind("v", vertex);
				
				if (!evaluateCondition(sc.spatial_filter, ctx)) {
					pathValid = false; // Vertex outside spatial constraint
					break;
				}
				
				filteredPath.push_back(vertexPk);
			}
			
			if (pathValid && !filteredPath.empty()) {
				allPaths.emplace_back(std::move(filteredPath));
			}
			
			spatialSpan.setAttribute("path_valid", pathValid);
			spatialSpan.setAttribute("batch_loaded", static_cast<int64_t>(pathResult.path.size()));
			spatialSpan.setStatus(true);
		} else if (!pathResult.path.empty()) {
			allPaths.emplace_back(std::move(pathResult.path));
		}
	} else {
		// No end_node: BFS to find all reachable nodes up to max_depth; optimize with optional spatial constraint pruning
		std::vector<std::string> reachableNodes;
		GraphIndexManager::Status st;
		
	// Use edge_type filtering if specified
	bool hasTypeFilter = !q.edge_type.empty();
	std::string graphId = q.graph_id.empty() ? std::string("default") : q.graph_id;
		
		if (timestamp_ms.has_value()) {
			auto [status, nodes] = graphIdx_->bfsAtTime(q.start_node, *timestamp_ms, bfsDepth);
			st = status;
			reachableNodes = std::move(nodes);
		} else if (hasTypeFilter) {
			auto [status, nodes] = graphIdx_->bfs(q.start_node, bfsDepth, q.edge_type, graphId);
			st = status;
			reachableNodes = std::move(nodes);
		} else {
			auto [status, nodes] =
				graphIdx_->bfs(q.start_node, bfsDepth, "", graphId);
			st = status;
			reachableNodes = std::move(nodes);
		}
		
		if (!st.ok) {
			span.setStatus(false, st.message);
			return Err<std::vector<std::vector<std::string>>>(ErrorCode::ERR_QUERY_EXECUTION_FAILED, st.message);
		}
		
		// Graph + Geo: Apply spatial filter to reachable nodes (early pruning)
		if (q.spatial_constraint.has_value()) {
			auto spatialSpan = Tracer::startSpan("spatial_filter_nodes");
			const auto& sc = *q.spatial_constraint;
			std::vector<std::string> filteredNodes;
			
			std::vector<std::optional<std::vector<std::uint8_t>>> vertexDataList;
			vertexDataList.reserve(reachableNodes.size());
			for (const auto& vertexPk : reachableNodes) {
				const auto [readStatus, value] =
					graphIdx_->readNodeDocument(vertexPk, graphId);
				if (!readStatus.ok) {
					return Err<std::vector<std::vector<std::string>>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						readStatus.message);
				}
				vertexDataList.emplace_back(std::move(value));
			}
			
			// Evaluate spatial filter for each vertex (parallel)
			const size_t n = reachableNodes.size();
			const size_t T = std::max<unsigned>(1, std::thread::hardware_concurrency());
			const size_t CHUNK = std::max<std::size_t>(128, (n + T - 1) / T);
			std::vector<std::vector<std::string>> buckets((n + CHUNK - 1) / CHUNK);
			tbb::task_group tg3;
			for (size_t bi = 0; bi < buckets.size(); ++bi) {
				tg3.run([&, bi]() {
					size_t start = bi * CHUNK;
					size_t end = std::min(start + CHUNK, n);
					std::vector<std::string> buf;
					buf.reserve(end - start);
					for (size_t i = start; i < end; ++i) {
						const auto& vertexPk = reachableNodes[i];
						const auto& vertexDataOpt = vertexDataList[i];
						if (!vertexDataOpt.has_value()) {
						  continue;
						}
						nlohmann::json vertex;
						try { auto entity = BaseEntity::deserialize(vertexPk, *vertexDataOpt); vertex = nlohmann::json::parse(entity.toJson()); }
						catch (...) { continue; }
						EvaluationContext ctx; ctx.bind("v", vertex);
						if (evaluateCondition(sc.spatial_filter, ctx)) {
						  buf.push_back(vertexPk);
						}
					}
					buckets[bi] = std::move(buf);
				});
			}
				// Timeout enforcement via helper (Q1/REL-50): graph spatial filter
				{
					const auto audit_config = snapshotAuditConfig();
					tbbWaitWithTimeout(tg3, audit_config.audit_logger, audit_config.query_timeout_ms, "graph_spatial_filter");
				}
			for (auto& b : buckets) {
				filteredNodes.insert(filteredNodes.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
			}
			
			reachableNodes = std::move(filteredNodes);
			spatialSpan.setAttribute("filtered_nodes", static_cast<int64_t>(reachableNodes.size()));
			spatialSpan.setAttribute("batch_loaded", static_cast<int64_t>(vertexDataList.size()));
			spatialSpan.setStatus(true);
		}

		std::sort(reachableNodes.begin(), reachableNodes.end());
		
		// Reconstruct actual multi-hop paths from start_node to each reachable
		// node using Dijkstra.  For large result sets we cap the number of
		// individual path lookups to avoid O(N²) worst-case runtime; nodes
		// beyond the cap are represented as trivial 2-hop paths.
		static constexpr size_t kMaxPathLookups = 500;
		for (size_t i = 0; i < reachableNodes.size(); ++i) {
			const auto& node = reachableNodes[i];
			if (node == q.start_node) {
				continue;
			}
			if (i < kMaxPathLookups) {
				// Attempt to reconstruct the full path via Dijkstra.
				GraphIndexManager::PathResult pathResult;
				if (!q.edge_type.empty()) {
					std::string graphIdForPath = q.graph_id.empty() ? std::string("default") : q.graph_id;
					auto dijkstraResult = graphIdx_->dijkstra(q.start_node, node, q.edge_type, graphIdForPath);
					st = dijkstraResult.first;
					pathResult = std::move(dijkstraResult.second);
				} else {
					auto dijkstraResult = graphIdx_->dijkstra(
						q.start_node, node, "", graphId);
					st = dijkstraResult.first;
					pathResult = std::move(dijkstraResult.second);
				}
				if (st.ok && !pathResult.path.empty()) {
					allPaths.emplace_back(std::move(pathResult.path));
				} else {
					// Dijkstra unavailable for this pair — fall back to 2-hop
					allPaths.emplace_back(std::vector<std::string>{q.start_node, node});
				}
			} else {
				// Beyond lookup cap: emit a minimal reachability path
				allPaths.emplace_back(std::vector<std::string>{q.start_node, node});
			}
		}
	}
	
	span.setAttribute("query.path_count", static_cast<int64_t>(allPaths.size()));
	span.setStatus(true);
	return Ok(std::move(allPaths));
}

// ============================================================================
// General Graph Traversal (Non-Shortest Path)
// ============================================================================

Result<std::optional<std::pair<std::string, std::int64_t>>> QueryEngine::readContentChunkText(
    std::string_view exact_source_key, std::string_view expected_content_id) const {
	if (!db_) {
		return Err<std::optional<std::pair<std::string, std::int64_t>>>(
			errors::ErrorCode::ERR_INDEX_NOT_FOUND,
			"Content chunk source lookup requires the concrete RocksDB backend");
	}
	constexpr std::string_view chunk_prefix{"chunk:"};
	if (exact_source_key.size() <= chunk_prefix.size() ||
	    exact_source_key.substr(0, chunk_prefix.size()) != chunk_prefix ||
	    expected_content_id.empty()) {
		return Err<std::optional<std::pair<std::string, std::int64_t>>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"Invalid exact ContentManager chunk source reference");
	}

	const auto stored = db_->get(exact_source_key);
	if (!stored) {
		return tl::unexpected(stored.error());
	}
	if (!stored.value()) {
		return Ok(std::optional<std::pair<std::string, std::int64_t>>{});
	}

	try {
		const std::string serialized(
			stored.value()->begin(), stored.value()->end());
		const auto chunk = nlohmann::json::parse(serialized);
		if (!chunk.is_object()) {
			return Err<std::optional<std::pair<std::string, std::int64_t>>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"ContentManager chunk source record is not an object");
		}
		const auto id = chunk.find("id");
		const auto content_id = chunk.find("content_id");
		const auto text = chunk.find("text");
		const auto created_at = chunk.find("created_at");
		const auto expected_chunk_id = exact_source_key.substr(chunk_prefix.size());
		if (id == chunk.end() || !id->is_string() ||
		    id->get_ref<const std::string&>() != expected_chunk_id ||
		    content_id == chunk.end() || !content_id->is_string() ||
		    content_id->get_ref<const std::string&>() != expected_content_id ||
		    text == chunk.end() || !text->is_string() ||
		    created_at == chunk.end() || !created_at->is_number_integer()) {
			return Ok(std::optional<std::pair<std::string, std::int64_t>>{});
		}
		auto source_text = text->get<std::string>();
		if (source_text.find_first_not_of(" \t\r\n") == std::string::npos) {
			return Ok(std::optional<std::pair<std::string, std::int64_t>>{});
		}
		return Ok(std::optional<std::pair<std::string, std::int64_t>>{
			std::make_pair(std::move(source_text), created_at->get<std::int64_t>())});
	} catch (const nlohmann::json::exception&) {
		return Err<std::optional<std::pair<std::string, std::int64_t>>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"Malformed ContentManager chunk source record");
	}
}

Result<std::optional<std::string>> QueryEngine::readIngestionSourceText(
    std::string_view exact_source_key, std::string_view expected_source_file_id) const {
	if (!db_) {
		return Err<std::optional<std::string>>(
			errors::ErrorCode::ERR_INDEX_NOT_FOUND,
			"Ingestion source lookup requires the concrete RocksDB backend");
	}
	if (exact_source_key.empty() || expected_source_file_id.empty()) {
		return Err<std::optional<std::string>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"Invalid exact ingestion source reference");
	}

	const auto storage_key = KeySchema::makeRelationalKey("ingestion_sources", exact_source_key);
	const auto stored = db_->get(storage_key);
	if (!stored) {
		return tl::unexpected(stored.error());
	}
	if (!stored.value()) {
		return Ok(std::optional<std::string>{});
	}

	try {
		const auto source = BaseEntity::deserialize(
			std::string(exact_source_key), *stored.value());
		const auto source_file_id_field = source.getField("source_file_id");
		const auto source_text_field = source.getField("content");
		const auto* source_file_id = source_file_id_field
			? std::get_if<std::string>(&*source_file_id_field)
			: nullptr;
		const auto* source_text = source_text_field
			? std::get_if<std::string>(&*source_text_field)
			: nullptr;
		if (!source_file_id || !source_text) {
			return Err<std::optional<std::string>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Incomplete ingestion source record");
		}
		if (*source_file_id != expected_source_file_id ||
		    source_text->find_first_not_of(" \t\r\n") == std::string::npos) {
			return Ok(std::optional<std::string>{});
		}
		return Ok(std::optional<std::string>{*source_text});
	} catch (const std::exception&) {
		return Err<std::optional<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"Malformed ingestion source record");
	}
}

Result<std::vector<TraversalResult>>
QueryEngine::executeGeneralTraversal(
    const std::string& startVertex,
    int minDepth,
    int maxDepth,
    TraversalDirection direction,
    const std::string& graphId,
    const std::string& edgeTypeFilter
) const {
	return executeGeneralTraversal(startVertex, minDepth, maxDepth, direction,
	                               graphId, edgeTypeFilter, {});
}

Result<std::vector<TraversalResult>>
QueryEngine::executeGeneralTraversal(
    const std::string& startVertex,
    int minDepth,
    int maxDepth,
    TraversalDirection direction,
    const std::string& graphId,
    const std::string& edgeTypeFilter,
    const std::function<bool(const std::string&)>& authorizeCollection
) const {
	return executeGeneralTraversal(startVertex, minDepth, maxDepth, direction,
	                               graphId, edgeTypeFilter, authorizeCollection, {});
}

Result<std::vector<TraversalResult>>
QueryEngine::executeGeneralTraversal(
    const std::string& startVertex,
    int minDepth,
    int maxDepth,
    TraversalDirection direction,
    const std::string& graphId,
    const std::string& edgeTypeFilter,
    const std::function<bool(const std::string&)>& authorizeCollection,
    const std::function<bool(const std::string&, const nlohmann::json&)>& authorizeVertex
) const {
	auto span = Tracer::startSpan("QueryEngine.executeGeneralTraversal");
	span.setAttribute("query.start_vertex", startVertex);
	span.setAttribute("query.min_depth", static_cast<int64_t>(minDepth));
	span.setAttribute("query.max_depth", static_cast<int64_t>(maxDepth));
	span.setAttribute("query.graph_id", graphId);
	if (!edgeTypeFilter.empty()) {
		span.setAttribute("query.edge_type_filter", edgeTypeFilter);
	}
	
	if (!graphIdx_) {
		return Err<std::vector<TraversalResult>>(ErrorCode::ERR_INDEX_NOT_FOUND, "GraphIndexManager not available");
	}
	
	if (startVertex.empty()) {
		return Err<std::vector<TraversalResult>>(ErrorCode::ERR_QUERY_INVALID_INPUT, "startVertex cannot be empty");
	}
	
	if (minDepth < 0 || maxDepth < minDepth) {
		return Err<std::vector<TraversalResult>>(ErrorCode::ERR_QUERY_INVALID_INPUT, "Invalid depth range: minDepth=" + std::to_string(minDepth) + 
		                      ", maxDepth=" + std::to_string(maxDepth));
	}
	
	// Safety limit to prevent excessive memory consumption
	const size_t MAX_RESULTS = 100000;  // Configurable limit
	
	std::vector<TraversalResult> results;
	
	// BFS with depth tracking
	struct VisitInfo {
		std::string vertex = {};
		int depth;
		std::vector<std::string> path;   // vertex PKs from start
		std::vector<std::string> edges;  // edge IDs traversed
	};
	
	std::queue<VisitInfo> queue;
	std::unordered_set<std::string> visited;
	
	// Start with the initial vertex
	queue.push({startVertex, 0, {startVertex}, {}});
	visited.insert(startVertex);
	
	while (!queue.empty()) {
		VisitInfo current = std::move(queue.front());
		queue.pop();

		const auto slashPos = current.vertex.find('/');
		const std::string table = slashPos == std::string::npos
			? "vertices" : current.vertex.substr(0, slashPos);
		const auto access_config = snapshotCollectionAccessConfig();
		if (access_config.checker &&
		    !access_config.checker(table, access_config.caller_id)) {
			return Err<std::vector<TraversalResult>>(
				errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
				"Access denied for collection: " + table);
		}
		if (authorizeCollection) {
			bool authorized = false;
			try {
				authorized = authorizeCollection(table);
			} catch (...) {
				authorized = false;
			}
			if (!authorized) {
				return Err<std::vector<TraversalResult>>(
					errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
					"Access denied for collection: " + table);
			}
		}

		const auto load_vertex = [&]() -> Result<std::optional<std::vector<uint8_t>>> {
			const auto [status, value] =
				graphIdx_->readNodeDocument(current.vertex, graphId);
			if (!status.ok) {
				return Err<std::optional<std::vector<uint8_t>>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					status.message);
			}
			return Ok(value);
		};

		nlohmann::json authorized_vertex_data;
		if (authorizeVertex) {
			auto vertex_read = load_vertex();
			if (!vertex_read) {
				return Err<std::vector<TraversalResult>>(
					vertex_read.error().code(),
					vertex_read.error().context());
			}
			const auto& vertex_data = vertex_read.value();

			authorized_vertex_data = nlohmann::json{{"_key", current.vertex}};
			if (vertex_data.has_value()) {
				try {
					const auto entity = BaseEntity::deserialize(current.vertex, *vertex_data);
					authorized_vertex_data = nlohmann::json::parse(entity.toJson());
				} catch (...) {
					THEMIS_DEBUG("query_engine: unhandled exception caught");
				}
			}

			bool authorized = false;
			try {
				authorized = authorizeVertex(current.vertex, authorized_vertex_data);
			} catch (...) {
				authorized = false;
			}
			if (!authorized) {
				return Err<std::vector<TraversalResult>>(
					errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
					"Access denied for graph vertex");
			}
		}
		
		// Add to results if within depth range
		if (current.depth >= minDepth && current.depth <= maxDepth) {
			TraversalResult result;
			result.vertex_pk = current.vertex;
			result.depth = current.depth;
			result.path = current.path;
			result.edges = current.edges;
			
			if (authorizeVertex) {
				result.vertex_data = std::move(authorized_vertex_data);
			} else {
				auto vertex_read = load_vertex();
				if (!vertex_read) {
					return Err<std::vector<TraversalResult>>(
						vertex_read.error().code(),
						vertex_read.error().context());
				}
				const auto& vertexDataOpt = vertex_read.value();
				if (vertexDataOpt.has_value()) {
					try {
						const auto entity = BaseEntity::deserialize(current.vertex, *vertexDataOpt);
						result.vertex_data = nlohmann::json::parse(entity.toJson());
					} catch (...) {
						THEMIS_DEBUG("query_engine: unhandled exception caught");
						// If parsing fails, create minimal JSON
						result.vertex_data = nlohmann::json{{"_key", current.vertex}};
					}
				} else {
					// Vertex not found in storage, create minimal JSON
					result.vertex_data = nlohmann::json{{"_key", current.vertex}};
				}
			}
			
			results.emplace_back(std::move(result));
			
			// Check result size limit to prevent memory exhaustion
			if (results.size() >= MAX_RESULTS) {
				span.setAttribute("query.result_limit_reached", true);
				span.setStatus(true);
				return Ok(std::move(results));
			}
		}
		
		// Don't expand beyond maxDepth
		if (current.depth >= maxDepth) {
			continue;
		}
		
		// Get neighbors based on direction
		std::vector<GraphIndexManager::AdjacencyInfo> neighbors;
		
		switch (direction) {
			case TraversalDirection::OUTBOUND: {
				auto [st, adj] = graphIdx_->outAdjacency(current.vertex);
				if (!st.ok) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED, st.message);
				}
				neighbors = std::move(adj);
				break;
			}
			case TraversalDirection::INBOUND: {
				auto [st, adj] = graphIdx_->inAdjacency(current.vertex);
				if (!st.ok) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED, st.message);
				}
				neighbors = std::move(adj);
				break;
			}
			case TraversalDirection::ANY: {
				// Get both outbound and inbound neighbors
				auto [st1, adj1] = graphIdx_->outAdjacency(current.vertex);
				auto [st2, adj2] = graphIdx_->inAdjacency(current.vertex);
				if (!st1.ok) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED, st1.message);
				}
				if (!st2.ok) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED, st2.message);
				}
				neighbors = std::move(adj1);
				neighbors.insert(neighbors.end(),
					std::make_move_iterator(adj2.begin()),
					std::make_move_iterator(adj2.end()));
				break;
			}
		}
		
		// Filter by graph ID and optional edge type
		std::sort(neighbors.begin(), neighbors.end(), [](const auto& a, const auto& b) {
			if (a.targetPk != b.targetPk) {
				return a.targetPk < b.targetPk;
			}
			if (a.edgeId != b.edgeId) {
				return a.edgeId < b.edgeId;
			}
			return a.graphId < b.graphId;
		});
		for (const auto& adj : neighbors) {
			const std::string adjacencyGraph =
				adj.graphId.empty() ? "default" : adj.graphId;
			if (adjacencyGraph != graphId) {
				continue;
			}

			if (!edgeTypeFilter.empty()) {
				const auto [readStatus, edgeBytes] =
					graphIdx_->readEdgeDocument(adj.edgeId, adjacencyGraph);
				if (!readStatus.ok) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						readStatus.message);
				}
				if (!edgeBytes) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						"Graph traversal edge document is missing");
				}
				std::optional<std::string> storedType;
				try {
					const auto edge =
						BaseEntity::deserialize(adj.edgeId, *edgeBytes);
					storedType = edge.getFieldAsString("_type");
				} catch (const std::exception&) {
					return Err<std::vector<TraversalResult>>(
						ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						"Graph traversal edge document is malformed");
				}
				if (!storedType || *storedType != edgeTypeFilter) {
					continue;
				}
			}
			
			// Skip already visited vertices (cycle prevention)
			if (visited.find(adj.targetPk) != visited.end()) {
				continue;
			}
			
			// Add to queue
			VisitInfo next;
			next.vertex = adj.targetPk;
			next.depth = current.depth + 1;
			next.path = current.path;
			next.path.push_back(adj.targetPk);
			next.edges = current.edges;
			next.edges.push_back(adj.edgeId);
			
			queue.push(std::move(next));
			visited.insert(adj.targetPk);
		}
	}
	
	span.setAttribute("query.result_count", static_cast<int64_t>(results.size()));
	span.setStatus(true);
	return Ok(std::move(results));
}

/**
 * @brief ============================================================================ Hybrid Multi-Model Query Implementations ============================================================================
 * @param[in] expr Input parameter.
 * @return Return value.
 * @details Calls: getType(), size(), rfind(), find(), substr(), std::replace(), begin(), end().
 */

static std::optional<utils::geo::MBR> extractBBoxFromFilter(
    const std::shared_ptr<themis::query::Expression>& expr
) {
    using namespace themis::query;
    if (!expr) {
      return std::nullopt;
    }
    
    // Handle ST_Within(geom, POLYGON(...))
    if (expr->getType() == ASTNodeType::FunctionCall) {
        auto funcCall = std::static_pointer_cast<FunctionCallExpr>(expr);
        
        if (funcCall->name == "ST_Within" && funcCall->arguments.size() == 2) {
            // Second argument should be ST_GeomFromText("POLYGON(...)")
            auto arg2 = funcCall->arguments[1];
            if (arg2->getType() == ASTNodeType::FunctionCall) {
                auto geomFunc = std::static_pointer_cast<FunctionCallExpr>(arg2);
                if (geomFunc->name == "ST_GeomFromText" && geomFunc->arguments.size() == 1) {
                    auto litExpr = geomFunc->arguments[0];
                    if (litExpr->getType() == ASTNodeType::Literal) {
                        auto lit = std::static_pointer_cast<LiteralExpr>(litExpr);
                        if (std::holds_alternative<std::string>(lit->value)) {
                            std::string wkt = std::get<std::string>(lit->value);
                            // Parse POLYGON((minx miny, maxx miny, maxx maxy, minx maxy, minx miny))
                            if (wkt.rfind("POLYGON", 0) == 0) {
                                size_t start = wkt.find("((");
                                size_t end = wkt.find("))");
                                if (start != std::string::npos && end != std::string::npos) {
                                    std::string coords = wkt.substr(start + 2, end - start - 2);
                                    std::replace(coords.begin(), coords.end(), ',', ' ');
                                    std::istringstream iss(coords);
                                    double minx = std::numeric_limits<double>::max();
                                    double miny = std::numeric_limits<double>::max();
                                    double maxx = std::numeric_limits<double>::lowest();
                                    double maxy = std::numeric_limits<double>::lowest();
                                    double x, y;
                                    while (iss >> x >> y) {
                                        minx = std::min(minx, x); miny = std::min(miny, y);
                                        maxx = std::max(maxx, x); maxy = std::max(maxy, y);
                                    }
                                    if (minx <= maxx && miny <= maxy) {
                                        return utils::geo::MBR{minx, miny, maxx, maxy};
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        
        // Handle ST_DWithin(geom, ST_Point(x,y), distance)
        if (funcCall->name == "ST_DWithin" && funcCall->arguments.size() == 3) {
            auto arg2 = funcCall->arguments[1];
            auto arg3 = funcCall->arguments[2];
            
            if (arg2->getType() == ASTNodeType::FunctionCall && arg3->getType() == ASTNodeType::Literal) {
                auto pointFunc = std::static_pointer_cast<FunctionCallExpr>(arg2);
                auto distLit = std::static_pointer_cast<LiteralExpr>(arg3);
                
                if (pointFunc->name == "ST_Point" && pointFunc->arguments.size() == 2) {
                    if (pointFunc->arguments[0]->getType() == ASTNodeType::Literal &&
                        pointFunc->arguments[1]->getType() == ASTNodeType::Literal) {
                        
                        auto xLit = std::static_pointer_cast<LiteralExpr>(pointFunc->arguments[0]);
                        auto yLit = std::static_pointer_cast<LiteralExpr>(pointFunc->arguments[1]);
                        
                        double x = std::holds_alternative<double>(xLit->value) ? std::get<double>(xLit->value) : 0.0;
                        double y = std::holds_alternative<double>(yLit->value) ? std::get<double>(yLit->value) : 0.0;
                        double d = std::holds_alternative<double>(distLit->value) ? std::get<double>(distLit->value) : 0.0;
                        
                        return utils::geo::MBR{x - d, y - d, x + d, y + d};
                    }
                }
            }
        }
    }
    
    return std::nullopt;
}

// Hybrid plan tuning read from DB config; defaults are safe
struct HybridVGConfig {
	size_t overfetch = 5;              // multiplier for vector-first plan
	double bbox_ratio_threshold = 0.25; // when bbox covers >= threshold of total area → prefer vector-first
	size_t min_chunk_spatial_eval = 64; // parallel chunk size for spatial eval
	size_t min_chunk_vector_bf = 128;   // parallel chunk size for brute-force vector
};

/**
 * @brief Load Hybrid Config.
 * @param[in,out] db Input/output parameter.
 * @return Return value.
 * @details Calls: get(), has_value(), nlohmann::json::parse(), value(), contains(), THEMIS_WARN().
 */
static Result<HybridVGConfig> loadHybridConfig_(RocksDBWrapper& db) {
	HybridVGConfig cfg;
	auto result = db.get("config:hybrid_query");
	if (!result) {
		return tl::unexpected(result.error());
	}
	if (result.value()) {
		try {
			auto j = nlohmann::json::parse(*result.value());
			if (j.contains("vector_first_overfetch")) {
			  cfg.overfetch = (std::max)(static_cast<size_t>(1), static_cast<size_t>(j.value("vector_first_overfetch", static_cast<int64_t>(cfg.overfetch))));
			}
			if (j.contains("bbox_ratio_threshold")) {
			  cfg.bbox_ratio_threshold = (std::min)(1.0, (std::max)(0.0, j.value("bbox_ratio_threshold", cfg.bbox_ratio_threshold)));
			}
			if (j.contains("min_chunk_spatial_eval")) {
			  cfg.min_chunk_spatial_eval = (std::max)(static_cast<size_t>(16), static_cast<size_t>(j.value("min_chunk_spatial_eval", static_cast<int64_t>(cfg.min_chunk_spatial_eval))));
			}
			if (j.contains("min_chunk_vector_bf")) {
			  cfg.min_chunk_vector_bf = (std::max)(static_cast<size_t>(64), static_cast<size_t>(j.value("min_chunk_vector_bf", static_cast<int64_t>(cfg.min_chunk_vector_bf))));
			}
		} catch (const nlohmann::json::exception& e) {
			return Err<HybridVGConfig>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				std::string("Malformed hybrid query config: ") + e.what());
		}
	}
	return Ok(std::move(cfg));
}

// Simple cost model for Vector+Geo: decide whether to run spatial pre-filter first
// or vector-first then spatial filter. Uses bbox/total_bounds ratio if available.
enum class VGPlan { SpatialThenVector, VectorThenSpatial };

[[maybe_unused]] static VGPlan chooseVGPlan(
	const VectorGeoQuery& q,
	const index::SpatialIndexManager* spatialIdx,
	const VectorIndexManager* vectorIdx,
	double bbox_ratio_threshold,
	const std::optional<std::vector<std::string>>& eqPrefilter
) {
	if (!vectorIdx) {
	  return VGPlan::SpatialThenVector;
	}
	// If we cannot parse a bbox, prefer vector-first (no good spatial mask)
	auto bbox = extractBBoxFromFilter(q.spatial_filter);
	if (!bbox.has_value()) {
	  return VGPlan::VectorThenSpatial;
	}
	if (!spatialIdx || !spatialIdx->hasSpatialIndex(q.table)) {
	  return VGPlan::SpatialThenVector;
	}
	// Estimate selectivity via bbox area ratio
	auto stats = spatialIdx->getStats(q.table);
	const auto& tb = stats.total_bounds;
	double totalArea = std::max((tb.maxx - tb.minx) * (tb.maxy - tb.miny), 1e-9);
	double bboxArea = std::max((bbox->maxx - bbox->minx) * (bbox->maxy - bbox->miny), 0.0);
	double ratio = std::min(std::max(bboxArea / totalArea, 0.0), 1.0);
	// Integrate equality prefilter cardinality: if strongly selective (< 5% of table estimated) prefer vector-first even if bbox small.
		if (eqPrefilter && !eqPrefilter->empty()) {
			// crude heuristic: treat prefilter size as candidate universe
			if (eqPrefilter->size() < stats.entry_count * 0.05) {
			  return VGPlan::VectorThenSpatial;
			}
		}
	// Heuristic: configurable threshold on bbox ratio
	if (ratio >= bbox_ratio_threshold) {
	  return VGPlan::VectorThenSpatial;
	}
	return VGPlan::SpatialThenVector;
}

namespace {

// Hybrid access paths use only canonical key namespaces.
Result<std::vector<std::optional<std::vector<uint8_t>>>> readHybridEntityBlobs(
    RocksDBWrapper& db, const std::string& table, const std::vector<std::string>& pks,
    const VectorIndexManager* vector_index = nullptr) {
	std::vector<std::string> keys;
	keys.reserve(pks.size());
	for (const auto& pk : pks) {
		keys.push_back(KeySchema::makeRelationalKey(table, pk));
	}
	auto batch = db.multiGet(keys);
	if (!batch) {
		return tl::unexpected(batch.error());
	}
	std::vector<std::optional<std::vector<uint8_t>>> blobs;
	blobs.reserve(pks.size());
	for (const auto& read : batch.value()) {
		if (!read) {
			return tl::unexpected(read.error());
		}
		blobs.push_back(read.value());
	}
	for (std::size_t i = 0; i < pks.size(); ++i) {
		if (!blobs[i] && vector_index && vector_index->getObjectName() == table) {
			auto vector = checkedStorageRead(
				db, KeySchema::makeVectorKey(table, pks[i]));
			if (!vector) return tl::unexpected(vector.error());
			blobs[i] = std::move(vector.value());
		}
	}
	return Ok(std::move(blobs));
}

Result<void> scanHybridEntities(
    RocksDBWrapper& db, const std::string& table,
    const std::function<bool(const std::string&, std::string_view)>& visit) {
    const auto prefix = KeySchema::makeRelationalKey(table, "");
    bool malformed_key = false;
    const auto scan = db.scanPrefix(
        prefix, [&](std::string_view key, std::string_view value) {
        const auto parsed = KeySchema::parseKey(key);
        if (!parsed || parsed->type != KeySchema::KeyType::RELATIONAL ||
            parsed->namespace_component != table) {
            malformed_key = true;
            return false;
        }
        return visit(std::string(parsed->primary_key), value);
    });
    if (!scan) {
        return tl::unexpected(scan.error());
    }
    if (malformed_key) {
        return Err<void>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "Hybrid scan encountered a non-canonical storage key");
    }
    return OkVoid();
}

} // namespace

// Vector + Geo: Spatial-filtered ANN search
Result<std::vector<QueryEngine::VectorGeoResult>>
QueryEngine::executeVectorGeoQuery(const VectorGeoQuery& q) const {
	return executeVectorGeoQuery(q, ::themis::query::RequestContext{});
}

Result<std::vector<QueryEngine::VectorGeoResult>>
QueryEngine::executeVectorGeoQuery(
	const VectorGeoQuery& q,
	const ::themis::query::RequestContext& request) const {
	auto span = Tracer::startSpan("QueryEngine.executeVectorGeoQuery");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.k", static_cast<int64_t>(q.k));
	if (!db_ || !secIdx_) {
		return Err<std::vector<VectorGeoResult>>(
			!db_ ? errors::ErrorCode::ERR_STORAGE_NOT_OPEN
			     : errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
			"Vector+Geo execution provider is unavailable");
	}
	std::atomic<bool> hybrid_corruption{false};

	const auto request_error = [&request]()
		-> std::optional<Result<std::vector<VectorGeoResult>>> {
		const auto reason = request.stopReason();
		if (reason == ::themis::query::StopReason::Cancelled) {
			return Err<std::vector<VectorGeoResult>>(
				errors::ErrorCode::ERR_QUERY_CANCELLED,
				"Vector query cancelled");
		}
		if (reason == ::themis::query::StopReason::DeadlineExceeded) {
			return Err<std::vector<VectorGeoResult>>(
				errors::ErrorCode::ERR_QUERY_TIMEOUT,
				"Vector query deadline exceeded");
		}
		return std::nullopt;
	};
	if (auto stopped = request_error()) {
		return std::move(*stopped);
	}

	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<VectorGeoResult>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}
	if (vectorIdx_ && !vectorIdx_->getObjectName().empty() &&
	    vectorIdx_->getObjectName() != q.table) {
		return Err<std::vector<VectorGeoResult>>(
			errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
			"Vector index namespace does not match query collection"
		);
	}

	// Erweiterte Index-basierte Vorselektion (Equality, Range, Composite)
	std::optional<std::vector<std::string>> indexPrefilter;
	if (!q.extra_filters.empty()) {
		std::vector<std::string> current; bool first=true;
		// Hilfsstrukturen für Range Zusammenführung: column -> (lower, includeLower, upper, includeUpper)
		struct RangeAcc { std::optional<std::string> lower; bool includeLower=true; std::optional<std::string> upper; bool includeUpper=true; };
		std::unordered_map<std::string, RangeAcc> rangeMap;
		// Gleichheits-Map für Composite Index Auswertung
		std::unordered_map<std::string, std::string> equalityMap = {};

		// Sammle einfache Gleichheiten + Ranges
		for (auto &ef : q.extra_filters) {
			if (!ef) {
			  continue;
			}
			auto *bin = dynamic_cast<query::BinaryOpExpr*>(ef.get());
			if (!bin) {
			  continue;
			}
			auto *fa = dynamic_cast<query::FieldAccessExpr*>(bin->left.get());
			auto *lit = dynamic_cast<query::LiteralExpr*>(bin->right.get());
			if (!fa || !lit) {
			  continue;
			}
			auto *var = dynamic_cast<query::VariableExpr*>(fa->object.get()); if (!var) continue;
			// Preserve the literal JSON type in the persisted index lookup.
			const auto encoded_value = std::visit(
				[](const auto& literal) -> std::optional<std::string> {
					using T = std::decay_t<decltype(literal)>;
					if constexpr (std::is_same_v<T, std::nullptr_t> ||
					              std::is_same_v<T, nlohmann::json>) {
						return std::nullopt;
					} else {
						return BaseEntity::encodeScalarIndexValue(
							Value{literal});
					}
				}, lit->value);
			if (!encoded_value) {
				continue;
			}
			const std::string& value = *encoded_value;
			// Equality
			if (bin->op == query::BinaryOperator::Eq && secIdx_->hasIndex(q.table, fa->field)) {
				auto [st, keys] = secIdx_->scanKeysEqual(q.table, fa->field, value);
				if (!st.ok) {
					return Err<std::vector<VectorGeoResult>>(
						errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
						"VectorGeo equality prefilter failed: " + st.message);
				}
				tbb::parallel_sort(keys.begin(), keys.end());
				if (first) { current = std::move(keys); first=false; }
				else {
					std::vector<std::string> intersected; intersected.reserve(std::min(current.size(), keys.size()));
					auto it1=current.begin(); auto it2=keys.begin();
					while(it1!=current.end() && it2!=keys.end()) { if(*it1<*it2) ++it1; else if(*it2<*it1) ++it2; else { intersected.push_back(*it1); ++it1; ++it2; } }
					current.swap(intersected);
				}
				// In Equality-Map eintragen (für mögliche Composite Nutzung)
				equalityMap[fa->field] = value;
				continue;
			}
			// Range via RangeIndex
			if (((bin->op == query::BinaryOperator::Gt || bin->op == query::BinaryOperator::Gte || bin->op == query::BinaryOperator::Lt || bin->op == query::BinaryOperator::Lte)) && secIdx_->hasRangeIndex(q.table, fa->field)) {
				auto &acc = rangeMap[fa->field];
				if (bin->op == query::BinaryOperator::Gt) { acc.lower = value; acc.includeLower=false; }
				else if (bin->op == query::BinaryOperator::Gte) { acc.lower = value; acc.includeLower=true; }
				else if (bin->op == query::BinaryOperator::Lt) { acc.upper = value; acc.includeUpper=false; }
				else if (bin->op == query::BinaryOperator::Lte) { acc.upper = value; acc.includeUpper=true; }
				continue;
			}
		}
		// Composite Index Nutzung: prüfe vorhandene Equality Map gegen definierte Composite Indizes
		if (!equalityMap.empty()) {
			try {
				auto allStats = secIdx_->getAllIndexStats(q.table);
				for (const auto &st : allStats) {
					// Heuristik: Spaltenliste enthält '+' => Composite
					if (st.column.find('+') == std::string::npos) {
					  continue;
					}
					// Zerlege Spalten
					std::vector<std::string> cols; cols.reserve(4);
					{
						std::string tmp = st.column; size_t pos=0; while(true){ size_t n = tmp.find('+', pos); if(n==std::string::npos){ cols.push_back(tmp.substr(pos)); break; } cols.push_back(tmp.substr(pos, n-pos)); pos = n+1; }
					}
					// Prüfe ob alle Spalten Gleichheit haben
					std::vector<std::string> vals; vals.reserve(cols.size()); bool all=true;
					for (auto &c : cols) { auto it = equalityMap.find(c); if (it==equalityMap.end()) { all=false; break; } vals.push_back(it->second); }
					if (!all) {
					  continue;
					}
					// Prüfe Existenz des Composite Index explizit
					if (!secIdx_->hasCompositeIndex(q.table, cols)) {
					  continue;
					}
					auto [cst, keys] = secIdx_->scanKeysEqualComposite(q.table, cols, vals);
					if (!cst.ok) {
						return Err<std::vector<VectorGeoResult>>(
							errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
							"VectorGeo composite prefilter failed: " + cst.message);
					}
					tbb::parallel_sort(keys.begin(), keys.end());
					if (first) { current = std::move(keys); first=false; }
					else {
						std::vector<std::string> intersected; intersected.reserve(std::min(current.size(), keys.size()));
						auto it1=current.begin(); auto it2=keys.begin();
						while(it1!=current.end() && it2!=keys.end()) { if(*it1<*it2) ++it1; else if(*it2<*it1) ++it2; else { intersected.push_back(*it1); ++it1; ++it2; } }
						current.swap(intersected);
					}
					span.setAttribute("composite_prefilter_applied", true);
				}
			} catch (const std::exception& error) {
				return Err<std::vector<VectorGeoResult>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					"VectorGeo composite prefilter failed: " + std::string(error.what()));
			} catch (...) {
				return Err<std::vector<VectorGeoResult>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					"VectorGeo composite prefilter failed with an unknown error");
			}
		}
		// Wende Range-Prädikate an (intersect) in stabiler Reihenfolge an,
		// damit Tracing/Debugging nicht von unordered_map-Iteration abhängt.
		std::vector<std::string> sortedRangeColumns = {};

		sortedRangeColumns.reserve(rangeMap.size());
		for (const auto& kv : rangeMap) {
			sortedRangeColumns.push_back(kv.first);
		}
		std::sort(sortedRangeColumns.begin(), sortedRangeColumns.end());
		for (const auto& column : sortedRangeColumns) {
			const auto itRange = rangeMap.find(column);
			if (itRange == rangeMap.end()) {
				continue;
			}
			const auto& range = itRange->second;
			auto [st, keys] = secIdx_->scanKeysRange(q.table, column, range.lower, range.upper, range.includeLower, range.includeUpper, 100000, false);
			if (!st.ok) {
				return Err<std::vector<VectorGeoResult>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					"VectorGeo range prefilter failed: " + st.message);
			}
			tbb::parallel_sort(keys.begin(), keys.end());
			if (first) { current = std::move(keys); first=false; }
			else {
				std::vector<std::string> intersected; intersected.reserve(std::min(current.size(), keys.size()));
				auto it1=current.begin(); auto it2=keys.begin();
				while(it1!=current.end() && it2!=keys.end()) { if(*it1<*it2) ++it1; else if(*it2<*it1) ++it2; else { intersected.push_back(*it1); ++it1; ++it2; } }
				current.swap(intersected);
			}
		}
		if (!first) {
			indexPrefilter = std::move(current);
			span.setAttribute("index_prefilter_size", static_cast<int64_t>(indexPrefilter->size()));
			if (indexPrefilter->empty()) { span.setAttribute("result_count", static_cast<int64_t>(0)); span.setStatus(true); return Ok(std::vector<VectorGeoResult>{}); }
		}
	}
	
	// Strategy: Two-phase filtering
	// 1. Execute spatial filter to get candidate PKs (whitelist)
	// 2. Execute vector search with whitelist
	
	std::vector<VectorGeoResult> results;
	
	if (!q.spatial_filter) {
		// Erlaube reine Vektorabfrage mittels Syntax-Sugar (SIMILARITY ohne Spatial)
		// Fallback: direkter ANN/Brute-Force Pfad (ohne Hybrid-Plan-Auswahl)
		size_t k = q.k;
		if (vectorIdx_) {
			if (k == 0) {
				return Ok(std::move(results));
			}
			size_t candidate_ceiling = 0;
			try {
				candidate_ceiling = indexPrefilter
					? indexPrefilter->size()
					: vectorIdx_->getVectorCount();
			} catch (const std::exception& error) {
				return Err<std::vector<VectorGeoResult>>(
					errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
					std::string("Cannot determine vector candidate bound: ") + error.what());
			}
			if (candidate_ceiling == 0) {
				return Ok(std::move(results));
			}
			const size_t initial_count = q.extra_filters.empty()
				? k
				: (k > std::numeric_limits<size_t>::max() / 4
					? candidate_ceiling
					: std::min(candidate_ceiling, k * 4));
			size_t candidate_count = std::min(
				candidate_ceiling, std::max(k, initial_count));
			// Re-query with a geometrically growing prefix. The index cardinality
			// is the hard ceiling, so even fully selective predicates remain bounded.
			for (;;) {
				::themis::query::StopReason stop_reason =
					::themis::query::StopReason::None;
				auto [st, vr] = vectorIdx_->searchKnn(
					q.query_vector, candidate_count,
					indexPrefilter ? &*indexPrefilter : nullptr,
					request, &stop_reason);
				if (stop_reason != ::themis::query::StopReason::None) {
					if (auto stopped = request_error()) {
						return std::move(*stopped);
					}
				}
				if (!st.ok) {
					return Err<std::vector<VectorGeoResult>>(
						errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED, st.message);
				}
				if (q.extra_filters.empty()) {
					// No entity post-filtering: retain the index's exact prefix.
					vr.resize(std::min(k, vr.size()));
				}

				std::vector<std::string> keys;
				keys.reserve(vr.size());
				for (const auto& candidate : vr) {
					keys.emplace_back(candidate.pk);
				}
				auto blobs_result =
					readHybridEntityBlobs(*db_, q.table, keys, vectorIdx_);
				if (!blobs_result) {
					return Err<std::vector<VectorGeoResult>>(
						blobs_result.error().code(),
						blobs_result.error().context());
				}
				const auto& blobs = blobs_result.value();
				results.clear();
				results.reserve(std::min(k, vr.size()));
				for (size_t i = 0; i < vr.size(); ++i) {
					if (auto stopped = request_error()) {
						return std::move(*stopped);
					}
					if (!blobs[i].has_value()) {
						continue;
					}
					nlohmann::json doc;
					try {
						const auto entity =
							BaseEntity::deserialize(vr[i].pk, *blobs[i]);
						doc = nlohmann::json::parse(entity.toJson());
					} catch (const std::exception& error) {
						THEMIS_WARN("VectorGeo: cannot decode entity '{}': {}",
							vr[i].pk, error.what());
						continue;
					}
					bool matches = true;
					EvaluationContext ctx;
					ctx.bind("doc", doc);
					for (const auto& extra_filter : q.extra_filters) {
						if (!evaluateCondition(extra_filter, ctx)) {
							matches = false;
							break;
						}
					}
					if (matches) {
						VectorGeoResult result;
						result.pk = vr[i].pk;
						result.vector_distance = vr[i].distance;
						result.entity = std::move(doc);
						results.emplace_back(std::move(result));
						if (results.size() == k) {
							break;
						}
					}
				}
				if (results.size() >= k || q.extra_filters.empty() ||
					candidate_count >= candidate_ceiling) {
					std::sort(results.begin(), results.end(),
						[](const VectorGeoResult& left,
						   const VectorGeoResult& right) {
							if (left.vector_distance == right.vector_distance) {
								return left.pk < right.pk;
							}
							return left.vector_distance < right.vector_distance;
						});
					return Ok(std::move(results));
				}
				if (candidate_count > candidate_ceiling / 2) {
					candidate_count = candidate_ceiling;
				} else {
					candidate_count *= 2;
				}
			}
		}
		// Brute-force Scan
		std::vector<std::pair<std::string,float>> tmp;
		const auto scan = scanHybridEntities(
			*db_, q.table, [&](const std::string& pk, std::string_view value) {
			if (request.shouldStop()) {
				return false;
			}
			nlohmann::json doc;
			try {
				std::vector<uint8_t> blob(value.begin(), value.end());
				BaseEntity entity = BaseEntity::deserialize(pk, blob);
				doc = nlohmann::json::parse(entity.toJson());
			} catch (...) {
				hybrid_corruption.store(true, std::memory_order_relaxed);
				return false;
			}
			if (!doc.contains(q.vector_field) || !doc[q.vector_field].is_array()) {
			  return true;
			}
			std::vector<float> vec = doc[q.vector_field].get<std::vector<float>>();
			if (vec.size() != q.query_vector.size()) {
			  return true;
			}
			EvaluationContext ctx; ctx.bind("doc", doc);
			bool ok = true;
			for (auto& ef : q.extra_filters) {
				if (!evaluateCondition(ef, ctx)) { ok = false; break; }
			}
			if (!ok) {
			  return true;
			}
			float d = simd::l2_distance(vec.data(), q.query_vector.data(),vec.size());
			tmp.emplace_back(pk, d);
			return true;
		});
		if (!scan) {
			return Err<std::vector<VectorGeoResult>>(
				scan.error().code(), scan.error().context());
		}
		if (hybrid_corruption.load(std::memory_order_relaxed)) {
			return Err<std::vector<VectorGeoResult>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize Vector+Geo candidate row");
		}
		if (auto stopped = request_error()) {
			return std::move(*stopped);
		}
		tbb::parallel_sort(tmp.begin(), tmp.end(), [](auto& a, auto& b) {
			if (a.second == b.second) {
				return a.first < b.first;
			}
			return a.second < b.second;
		});
		for (size_t i=0;i<std::min(tmp.size(),k);++i) {
			VectorGeoResult r;
			r.pk = tmp[i].first;
			r.vector_distance = tmp[i].second;
			auto blobs_result = readHybridEntityBlobs(
				*db_, q.table, {tmp[i].first}, vectorIdx_);
			if (!blobs_result) {
				return Err<std::vector<VectorGeoResult>>(
					blobs_result.error().code(),
					blobs_result.error().context());
			}
			const auto& val_opt = blobs_result.value().front();
			if (val_opt) {
				try {
					const auto entity = BaseEntity::deserialize(r.pk, *val_opt);
					r.entity = nlohmann::json::parse(entity.toJson());
				} catch (const std::exception& error) {
					return Err<std::vector<VectorGeoResult>>(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"Cannot decode Vector+Geo entity '" + r.pk +
							"': " + error.what());
				}
			}
			results.emplace_back(std::move(r));
		}
		return Ok(std::move(results));
	}
	
	// Optional: choose plan when vector index is available
	auto cfg_result = loadHybridConfig_(*db_);
	if (!cfg_result) {
		return Err<std::vector<VectorGeoResult>>(
			cfg_result.error().code(), cfg_result.error().context());
	}
	const auto& cfg = cfg_result.value();
	VGPlan plan = VGPlan::SpatialThenVector;
	if (vectorIdx_) {
		// Use cost model via QueryOptimizer
		QueryOptimizer::VectorGeoCostInput ci; 
		ci.hasVectorIndex = true; 
		ci.hasSpatialIndex = (spatialIdx_ && spatialIdx_->hasSpatialIndex(q.table));
		if (spatialIdx_ && q.spatial_filter) {
			auto bbox = extractBBoxFromFilter(q.spatial_filter); 
			if (bbox) {
					try {
						auto stats = spatialIdx_->getStats(q.table); 
						double totalArea = std::max((stats.total_bounds.maxx - stats.total_bounds.minx) * (stats.total_bounds.maxy - stats.total_bounds.miny), 1e-9);
						double bboxArea = std::max((bbox->maxx - bbox->minx) * (bbox->maxy - bbox->miny), 0.0); 
						ci.bboxRatio = std::min(std::max(bboxArea / totalArea, 0.0), 1.0); 
						ci.spatialIndexEntries = stats.entry_count;
					} catch (...) {
         THEMIS_WARN("query_engine: unhandled exception caught");
					}
			}
		}
		ci.prefilterSize = indexPrefilter ? indexPrefilter->size() : 0; ci.k = q.k; ci.vectorDim = q.query_vector.size(); ci.overfetch = cfg.overfetch;
		auto cr = QueryOptimizer::chooseVectorGeoPlan(ci);
		plan = (cr.plan == QueryOptimizer::VectorGeoPlan::SpatialThenVector) ? VGPlan::SpatialThenVector : VGPlan::VectorThenSpatial;
		span.setAttribute("optimizer.plan", plan == VGPlan::SpatialThenVector ? "spatial_then_vector" : "vector_then_spatial");
		span.setAttribute("optimizer.cost_spatial_first", cr.costSpatialFirst);
		span.setAttribute("optimizer.cost_vector_first", cr.costVectorFirst);
	}

	// Vector-first plan: run vector search over full index with overfetch, then spatial filter
	if (plan == VGPlan::VectorThenSpatial && vectorIdx_) {
		auto child0 = Tracer::startSpan("phase0.vector_first");
		size_t overfetch = std::max<std::size_t>(q.k * cfg.overfetch, q.k);
		child0.setAttribute("overfetch", static_cast<int64_t>(overfetch));
		// Wenn Index-Prefilter vorhanden: Suchraum einschränken
		::themis::query::StopReason stop_reason =
			::themis::query::StopReason::None;
		auto [st, vr] = vectorIdx_->searchKnn(
			q.query_vector, overfetch,
			indexPrefilter ? &*indexPrefilter : nullptr, request, &stop_reason);
		if (stop_reason != ::themis::query::StopReason::None) {
			if (auto stopped = request_error()) {
				return std::move(*stopped);
			}
		}
		if (!st.ok) {
			child0.setStatus(false, st.message);
		} else {
			// Load entities in batch
			std::vector<std::string> keys = {};

			keys.reserve(vr.size());
			for (const auto& r : vr) {
			  keys.emplace_back(r.pk);
			}
			auto blobs_result =
				readHybridEntityBlobs(*db_, q.table, keys, vectorIdx_);
			if (!blobs_result) {
				return Err<std::vector<VectorGeoResult>>(
					blobs_result.error().code(),
					blobs_result.error().context());
			}
			const auto& blobs = blobs_result.value();

			// Evaluate spatial filter in parallel
			std::vector<VectorGeoResult> local = {};

			local.reserve(vr.size());
			const size_t n = vr.size();
			const size_t T = std::max<unsigned>(1, std::thread::hardware_concurrency());
			const size_t CHUNK = std::max<std::size_t>(cfg.min_chunk_spatial_eval, (n + T - 1) / T);
			std::vector<std::vector<VectorGeoResult>> buckets((n + CHUNK - 1) / CHUNK);
			tbb::task_group tg;
			for (size_t bi = 0; bi < buckets.size(); ++bi) {
				tg.run([&, bi]() {
					size_t start = bi * CHUNK;
					size_t end = std::min(start + CHUNK, n);
					std::vector<VectorGeoResult> buf;
					buf.reserve(end - start);
					for (size_t i = start; i < end; ++i) {
						if (!blobs[i].has_value()) {
						  continue;
						}
						nlohmann::json doc;
						try {
							// Deserialize MessagePack blob to BaseEntity, then convert to JSON
							BaseEntity entity = BaseEntity::deserialize(vr[i].pk, *blobs[i]);
							doc = nlohmann::json::parse(entity.toJson());
						}
						catch (...) {
							hybrid_corruption.store(
								true, std::memory_order_relaxed);
							continue;
						}
						EvaluationContext ctx; ctx.bind("doc", doc);
						bool matches = evaluateCondition(q.spatial_filter, ctx);
						for (const auto& extra_filter : q.extra_filters) {
							if (!matches) {
								break;
							}
							matches = evaluateCondition(extra_filter, ctx);
						}
						if (matches) {
							VectorGeoResult r; r.pk = vr[i].pk; r.vector_distance = vr[i].distance; r.entity = std::move(doc);
							buf.emplace_back(std::move(r));
						}
					}
					buckets[bi] = std::move(buf);
				});
			}
				// Timeout enforcement via helper (Q1/REL-50): vector-geo spatial filter
				{
					const auto audit_config = snapshotAuditConfig();
					tbbWaitWithTimeout(tg, audit_config.audit_logger, audit_config.query_timeout_ms, "vector_geo_spatial_filter");
				}
			for (auto& b : buckets) {
				results.insert(results.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
			}
			if (request.shouldStop()) {
				if (auto stopped = request_error()) {
					return std::move(*stopped);
				}
			}
			if (hybrid_corruption.load(std::memory_order_relaxed)) {
				return Err<std::vector<VectorGeoResult>>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"Cannot deserialize Vector+Geo spatial result row");
			}
			// Sort by vector distance and keep top-k
			tbb::parallel_sort(results.begin(), results.end(), [](const auto& a, const auto& b){
				if (a.vector_distance == b.vector_distance) {
					return a.pk < b.pk;
				}
				return a.vector_distance < b.vector_distance;
			});
			if (results.size() > q.k) {
			  results.resize(q.k);
			}
			child0.setAttribute("vector_first_after_spatial", static_cast<int64_t>(results.size()));
			child0.setStatus(true);
			span.setAttribute("result_count", static_cast<int64_t>(results.size()));
			span.setStatus(true);
			return Ok(std::move(results));
		}
		// If vector-first failed, fall through to spatial-first plan
	}

	// Phase 1: Spatial pre-filtering (default plan)
	// Get all entities from table and filter by spatial constraint
	auto child1 = Tracer::startSpan("phase1.spatial_filter");
	
	std::vector<std::string> spatialCandidates;
	std::unordered_map<std::string, nlohmann::json> entityCache;
	bool usedSpatialIndex = false;
	
	// Optimized: Use SpatialIndexManager if available
	if (spatialIdx_) {
		auto bbox = extractBBoxFromFilter(q.spatial_filter);
		if (bbox.has_value()) {
			usedSpatialIndex = true;
			child1.setAttribute("method", "spatial_index");
			child1.setAttribute("bbox_minx", bbox->minx);
			child1.setAttribute("bbox_miny", bbox->miny);
			child1.setAttribute("bbox_maxx", bbox->maxx);
			child1.setAttribute("bbox_maxy", bbox->maxy);
			THEMIS_INFO("VectorGeo: spatial_index searchWithin table='{}' bbox=[{},{}]-[{},{}]", q.table, bbox->minx, bbox->miny, bbox->maxx, bbox->maxy);
			
			// Use R-Tree range query
			auto indexResults = spatialIdx_->searchWithin(q.table, *bbox);
			THEMIS_INFO("VectorGeo: spatial_index returned {} candidates",indexResults.size());
			// Batch-load entities for candidates
			std::vector<std::string> keys; keys.reserve(indexResults.size());
			for (const auto& r : indexResults) {
			  keys.emplace_back(r.primary_key);
			}
			auto blobs_result =
				readHybridEntityBlobs(*db_, q.table, keys, vectorIdx_);
			if (!blobs_result) {
				return Err<std::vector<VectorGeoResult>>(
					blobs_result.error().code(),
					blobs_result.error().context());
			}
			const auto& blobs = blobs_result.value();
			for (size_t i = 0; i < indexResults.size(); ++i) {
				const auto& r = indexResults[i];
				if (!blobs[i].has_value()) {
				  continue;
				}
				try {
					// Deserialize MessagePack blob to BaseEntity, then convert to JSON
					BaseEntity entity = BaseEntity::deserialize(r.primary_key, *blobs[i]);
					nlohmann::json doc = nlohmann::json::parse(entity.toJson());
					EvaluationContext ctx;
					ctx.bind("doc", doc);
					bool matches = evaluateCondition(q.spatial_filter, ctx);
					for (const auto& extra_filter : q.extra_filters) {
						if (!matches) {
							break;
						}
						matches = evaluateCondition(extra_filter, ctx);
					}
					if (!matches) {
						continue;
					}
					spatialCandidates.push_back(r.primary_key);
					entityCache.try_emplace(r.primary_key, std::move(doc));
				} catch (...) {
					hybrid_corruption.store(
						true, std::memory_order_relaxed);
				}
			}
		} else {
			THEMIS_WARN("SpatialIndexManager available but could not extract BBox from filter, falling back to full scan");
		}
	}
	
	// Fallback: Full scan with spatial filter (+ extra predicates)
	if (!usedSpatialIndex) {
		child1.setAttribute("method", "full_scan");
		const auto scan = scanHybridEntities(
			*db_, q.table, [&](const std::string& pk, std::string_view value) {
			
			try {
				std::vector<uint8_t> blob(value.begin(), value.end());
				BaseEntity ent = BaseEntity::deserialize(pk, blob);
				nlohmann::json entity = nlohmann::json::parse(ent.toJson());
				
				// Evaluate spatial filter
				EvaluationContext ctx;
				ctx.bind("doc", entity);
				
				bool spatialOK = evaluateCondition(q.spatial_filter, ctx);
				bool extraOK = true;
				if (spatialOK && !q.extra_filters.empty()) {
					for (auto& ef : q.extra_filters) {
						if (!evaluateCondition(ef, ctx)) { extraOK=false; break; }
					}
				}
				if (spatialOK && extraOK) {
					spatialCandidates.push_back(pk);
					entityCache.try_emplace(pk, std::move(entity));
				}
			} catch (...) {
				hybrid_corruption.store(true, std::memory_order_relaxed);
				return false;
			}
			return true;
		});
		if (!scan) {
			return Err<std::vector<VectorGeoResult>>(
				scan.error().code(), scan.error().context());
		}
		if (hybrid_corruption.load(std::memory_order_relaxed)) {
			return Err<std::vector<VectorGeoResult>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize Vector+Geo full-scan row");
		}
	}
	
	child1.setAttribute("spatial_candidates", static_cast<int64_t>(spatialCandidates.size()));
	child1.setStatus(true);

	// Fallback: if spatial index produced zero candidates, try full-scan evaluation
	if (usedSpatialIndex && spatialCandidates.empty()) {
		THEMIS_WARN("VectorGeo: spatial index returned 0 candidates, falling back to full-scan spatial evaluation");
		std::unordered_map<std::string, nlohmann::json> tmpCache;
		const auto scan = scanHybridEntities(
			*db_, q.table, [&](const std::string& pk, std::string_view value) {
			try {
				std::vector<uint8_t> blob(value.begin(), value.end());
				BaseEntity ent = BaseEntity::deserialize(pk, blob);
				nlohmann::json entity = nlohmann::json::parse(ent.toJson());
				EvaluationContext ctx; ctx.bind("doc", entity);
				bool spatialOK = evaluateCondition(q.spatial_filter, ctx);
				THEMIS_DEBUG("VectorGeo fallback: pk='{}' spatialOK={} ", pk, spatialOK);
				bool extraOK = true;
				if (spatialOK && !q.extra_filters.empty()) {
					for (auto& ef : q.extra_filters) { if (!evaluateCondition(ef, ctx)) { extraOK=false; break; } }
				}
				if (spatialOK && extraOK) { spatialCandidates.push_back(pk); tmpCache.try_emplace(pk, std::move(entity)); }
			} catch (...) {
				hybrid_corruption.store(true, std::memory_order_relaxed);
				return false;
			}
			return true;
		});
		if (!scan) {
			return Err<std::vector<VectorGeoResult>>(
				scan.error().code(), scan.error().context());
		}
		if (hybrid_corruption.load(std::memory_order_relaxed)) {
			return Err<std::vector<VectorGeoResult>>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"Cannot deserialize Vector+Geo fallback row");
		}
		// merge cache
		for (auto &kv : tmpCache) { entityCache.try_emplace(kv.first, std::move(kv.second)); }
		child1.setAttribute("spatial_candidates_fallback", static_cast<int64_t>(spatialCandidates.size()));
	}

	if (spatialCandidates.empty()) {
		span.setAttribute("result_count", static_cast<int64_t>(0));
		span.setStatus(true);
		return Ok(std::vector<VectorGeoResult>{});
	}
	
	// Phase 2: Vector search with whitelist
	// Phase 2: Vector search with whitelist
	auto child2 = Tracer::startSpan("phase2.vector_search");
	
	// Optimized: Use VectorIndexManager if available
	if (vectorIdx_) {
		child2.setAttribute("method", "hnsw_with_whitelist");
		
		::themis::query::StopReason stop_reason =
			::themis::query::StopReason::None;
		auto [st, indexResults] = vectorIdx_->searchKnn(
			q.query_vector, q.k, &spatialCandidates, request, &stop_reason);
		if (stop_reason != ::themis::query::StopReason::None) {
			if (auto stopped = request_error()) {
				return std::move(*stopped);
			}
		}
		if (st.ok) {
			// Convert VectorIndexManager::Result to VectorGeoResult
			for (const auto& r : indexResults) {
				VectorGeoResult vgr;
				vgr.pk = r.pk;
				vgr.vector_distance = r.distance;
				const auto cached = entityCache.find(r.pk);
				if (cached == entityCache.end()) {
					THEMIS_WARN("VectorGeo: missing cached entity for pk {}", r.pk);
					continue;
				}
				vgr.entity = cached->second;
				results.emplace_back(std::move(vgr));
			}
			
			child2.setAttribute("vector_results", static_cast<int64_t>(results.size()));
			child2.setStatus(true);
			span.setAttribute("result_count", static_cast<int64_t>(results.size()));
			span.setStatus(true);
			return Ok(std::move(results));
		} else {
			THEMIS_WARN("VectorIndexManager::searchKnn failed: {}, falling back to brute-force", st.message);
		}
	}
	
	// Fallback: brute-force over spatial candidates if no VectorIndexManager
	child2.setAttribute("method", "brute_force");
	std::vector<std::pair<std::string, float>> vectorResults;
	vectorResults.reserve(spatialCandidates.size());
	const size_t n = spatialCandidates.size();
	const size_t T = std::max<unsigned>(1, std::thread::hardware_concurrency());
	const size_t CHUNK = std::max<std::size_t>(cfg.min_chunk_vector_bf, (n + T - 1) / T);
	std::vector<std::vector<std::pair<std::string, float>>> buckets((n + CHUNK - 1) / CHUNK);
	tbb::task_group tg2;
	for (size_t bi = 0; bi < buckets.size(); ++bi) {
		tg2.run([&, bi]() {
			size_t start = bi * CHUNK;
			size_t end = std::min(start + CHUNK, n);
			std::vector<std::pair<std::string, float>> buf;
			buf.reserve(end - start);
			for (size_t i = start; i < end; ++i) {
				const auto& pk = spatialCandidates[i];
				const auto it = entityCache.find(pk);
				if (it == entityCache.end()) {
				  continue;
				}
				const auto& entity = it->second;
				if (!entity.contains(q.vector_field) || !entity[q.vector_field].is_array()) {
				  continue;
				}
				// Evaluate extra filters again (not cached in brute force vector phase for spatial-first plan)
				if (!q.extra_filters.empty()) {
					EvaluationContext ctx; ctx.bind("doc", entity);
					bool ok = true; for (auto& ef : q.extra_filters) { if (!evaluateCondition(ef, ctx)) { ok=false; break; } }
					if (!ok) {
					  continue;
					}
				}
				std::vector<float> vec = entity[q.vector_field].get<std::vector<float>>();
				if (vec.size() != q.query_vector.size()) {
				  continue;
				}
				float d = simd::l2_distance(vec.data(), q.query_vector.data(),vec.size());
				buf.emplace_back(pk, d);
			}
			buckets[bi] = std::move(buf);
		});
	}
		// Timeout enforcement via helper (Q1/REL-50): brute-force vector search
		{
			const auto audit_config = snapshotAuditConfig();
			tbbWaitWithTimeout(tg2, audit_config.audit_logger, audit_config.query_timeout_ms, "bruteforce_vector_search");
		}
	for (auto& b : buckets) {
		vectorResults.insert(vectorResults.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
	}
	
	// Sort by distance and take top-k
	tbb::parallel_sort(vectorResults.begin(), vectorResults.end(),
	          [](const auto& a, const auto& b) {
			  if (a.second == b.second) {
				  return a.first < b.first;
			  }
			  return a.second < b.second;
		  });
	
	size_t resultCount = std::min(vectorResults.size(), q.k);
	for (size_t i = 0; i < resultCount; ++i) {
		VectorGeoResult r;
		r.pk = vectorResults[i].first;
		r.vector_distance = vectorResults[i].second;
		const auto cached = entityCache.find(r.pk);
		if (cached == entityCache.end()) {
			THEMIS_WARN("VectorGeo: missing cached entity for pk {} in brute-force phase", r.pk);
			continue;
		}
		r.entity = cached->second;
		results.emplace_back(std::move(r));
	}
	
	child2.setAttribute("vector_results", static_cast<int64_t>(results.size()));
	child2.setStatus(true);
	
	span.setAttribute("result_count", static_cast<int64_t>(results.size()));
	span.setStatus(true);
	return Ok(std::move(results));
}

// Content + Geo: Fulltext + Spatial hybrid search
Result<std::vector<QueryEngine::ContentGeoResult>>
QueryEngine::executeContentGeoQuery(const ContentGeoQuery& q) const {
	return executeContentGeoQuery(q, RequestContext{});
}

Result<std::vector<QueryEngine::ContentGeoResult>>
QueryEngine::executeContentGeoQuery(
	const ContentGeoQuery& q,
	const RequestContext& request) const {
	auto span = Tracer::startSpan("QueryEngine.executeContentGeoQuery");
	span.setAttribute("query.table", q.table);
	span.setAttribute("query.fulltext", q.fulltext_query);
	if (!db_ || !secIdx_) {
		return Err<std::vector<ContentGeoResult>>(
			!db_ ? errors::ErrorCode::ERR_STORAGE_NOT_OPEN
			     : errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
			"Content+Geo execution provider is unavailable");
	}
	const auto stopped = request.stopReason();
	if (stopped != StopReason::None) {
		return Err<std::vector<ContentGeoResult>>(
			stopped == StopReason::Cancelled
				? errors::ErrorCode::ERR_QUERY_CANCELLED
				: errors::ErrorCode::ERR_QUERY_TIMEOUT,
			stopped == StopReason::Cancelled
				? "Content+Geo query cancelled"
				: "Content+Geo query deadline exceeded");
	}

	// QE-2: enforce collection-level access control before any I/O
	const auto access_config = snapshotCollectionAccessConfig();
	if (access_config.checker &&
		!access_config.checker(q.table, access_config.caller_id)) {
		return Err<std::vector<ContentGeoResult>>(
			errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
			"Access denied for collection: " + q.table
		);
	}

	std::vector<ContentGeoResult> results = {};
	std::atomic<bool> content_corruption{false};

	if (!q.spatial_filter) {
		return Err<std::vector<ContentGeoResult>>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT, "Content+Geo query requires spatial_filter");
	}

	// Kostenmodell: wähle Reihenfolge (Fulltext->Spatial oder Spatial->Fulltext)
	bool hasFT = secIdx_->hasFulltextIndex(q.table, q.text_field);
	bool hasSpatial = (spatialIdx_ && spatialIdx_->hasSpatialIndex(q.table));
	double bboxRatio = 1.0;
	if (hasSpatial) {
		auto bbox = extractBBoxFromFilter(q.spatial_filter); if (bbox) {
			auto stats = spatialIdx_->getStats(q.table); double totalArea = std::max((stats.total_bounds.maxx - stats.total_bounds.minx) * (stats.total_bounds.maxy - stats.total_bounds.miny), 1e-9);
			double bboxArea = std::max((bbox->maxx - bbox->minx) * (bbox->maxy - bbox->miny), 0.0);
			bboxRatio = std::min(std::max(bboxArea / totalArea, 0.0), 1.0);
		}
	}
	QueryOptimizer::ContentGeoCostInput ci; ci.hasFulltextIndex = hasFT; ci.hasSpatialIndex = hasSpatial; ci.bboxRatio = bboxRatio; ci.limit = q.limit; ci.fulltextHits = q.limit; // grobe Schätzung
	auto cr = QueryOptimizer::estimateContentGeo(ci);
	bool fulltextFirst = cr.chooseFulltextFirst || !hasSpatial || !hasFT;
	span.setAttribute("optimizer.cg.plan", fulltextFirst ? "fulltext_then_spatial" : "spatial_then_fulltext");
	span.setAttribute("optimizer.cg.cost_fulltext_first", cr.costFulltextThenSpatial);
	span.setAttribute("optimizer.cg.cost_spatial_first", cr.costSpatialThenFulltext);

	if (fulltextFirst) {
		// Phase 1: Fulltext search
		auto child1 = Tracer::startSpan("phase1.fulltext_search");
		StopReason fulltext_stop = StopReason::None;
		auto [st, ftResults] = secIdx_->scanFulltextWithScores(
			q.table, q.text_field, q.fulltext_query, q.limit,
			request, &fulltext_stop);
		if (fulltext_stop != StopReason::None) {
			return Err<std::vector<ContentGeoResult>>(
				fulltext_stop == StopReason::Cancelled
					? errors::ErrorCode::ERR_QUERY_CANCELLED
					: errors::ErrorCode::ERR_QUERY_TIMEOUT,
				fulltext_stop == StopReason::Cancelled
					? "Content+Geo query cancelled"
					: "Content+Geo query deadline exceeded");
		}
		if (!st.ok) {
			child1.setStatus(false, st.message);
			span.setStatus(false, st.message);
			return fulltextStatusError<std::vector<ContentGeoResult>>(
				st, "Content/fulltext search failed");
		}
		child1.setAttribute("fulltext_results", static_cast<int64_t>(ftResults.size())); child1.setStatus(true);
		if (ftResults.empty()) { span.setAttribute("result_count", static_cast<int64_t>(0)); span.setStatus(true); return Ok(std::vector<ContentGeoResult>{}); }
		results.reserve(ftResults.size());
		// Phase 2: Spatial filtering
		auto child2 = Tracer::startSpan("phase2.spatial_filter");
		std::vector<std::string> keys; keys.reserve(ftResults.size());
		std::vector<std::string> pks; pks.reserve(ftResults.size());
		std::unordered_map<std::string,double> bm25; bm25.reserve(ftResults.size());
		for (const auto &kv : ftResults) { keys.emplace_back(kv.pk); pks.emplace_back(kv.pk); bm25.try_emplace(kv.pk, kv.score); }
		auto blobs_result = readHybridEntityBlobs(*db_, q.table, keys);
		if (!blobs_result) {
			return Err<std::vector<ContentGeoResult>>(
				blobs_result.error().code(),
				blobs_result.error().context());
		}
		const auto& blobs = blobs_result.value();
		const size_t n = pks.size(); const size_t T = std::max<unsigned>(1, std::thread::hardware_concurrency()); const size_t CHUNK = std::max<std::size_t>(64,(n+T-1)/T);
		std::vector<std::vector<ContentGeoResult>> buckets((n+CHUNK-1)/CHUNK); tbb::task_group tg;
		for (size_t bi = 0; bi < buckets.size(); ++bi){ tg.run([&,bi](){ size_t start=bi*CHUNK; size_t end=std::min(start+CHUNK,n); std::vector<ContentGeoResult> buf; buf.reserve(end-start); for(size_t i=start;i<end;++i){ if ((i & 63U) == 0U && request.shouldStop()) return; if(!blobs[i].has_value()) { content_corruption.store(true, std::memory_order_relaxed); continue; } nlohmann::json doc; try { auto entity = BaseEntity::deserialize(pks[i], *blobs[i]); doc = nlohmann::json::parse(entity.toJson()); } catch (...) { content_corruption.store(true, std::memory_order_relaxed); continue; } EvaluationContext ctx; ctx.bind("doc", doc); if(!evaluateCondition(q.spatial_filter, ctx)) continue; ContentGeoResult r; r.pk=pks[i]; const auto bm25_it = bm25.find(pks[i]); r.bm25_score = (bm25_it != bm25.end()) ? bm25_it->second : 0.0; r.entity=std::move(doc); if(q.boost_by_distance && q.center_point){ const auto& docRef=r.entity; if(docRef.contains(q.geom_field)){ nlohmann::json geom; if(docRef[q.geom_field].is_string()){ try { geom=nlohmann::json::parse(docRef[q.geom_field].get<std::string>()); } catch (...) {} } else if(docRef[q.geom_field].is_object()){ geom=docRef[q.geom_field]; } if(!geom.is_null() && geom.contains("type") && geom["type"]=="Point" && geom.contains("coordinates") && geom["coordinates"].is_array() && geom["coordinates"].size()>=2){ double x=geom["coordinates"][0].get<double>(); double y=geom["coordinates"][1].get<double>(); double cx=(*q.center_point)[0]; double cy=(*q.center_point)[1]; double dx=x-cx; double dy=y-cy; r.geo_distance=std::sqrt(dx*dx+dy*dy); } } } buf.emplace_back(std::move(r)); } buckets[bi]=std::move(buf); }); }
		// [WAVE3B-FIX: blocking_no_timeout — query_engine.cpp inline tg.wait()]
		// Replace inline tg.wait() (advisory post-fact) with tbbWaitWithTimeout()
		// so stalled content-geo morsels are cancelled within the query timeout.
		const auto audit_config = snapshotAuditConfig();
		tbbWaitWithTimeout(tg, audit_config.audit_logger,
		                   audit_config.query_timeout_ms,
		                   "content_geo_spatial_filter");
		if (request.shouldStop()) { return Err<std::vector<ContentGeoResult>>(request.stopReason() == StopReason::Cancelled ? errors::ErrorCode::ERR_QUERY_CANCELLED : errors::ErrorCode::ERR_QUERY_TIMEOUT, request.stopReason() == StopReason::Cancelled ? "Content+Geo query cancelled" : "Content+Geo query deadline exceeded"); }
		if (content_corruption.load(std::memory_order_relaxed)) { return Err<std::vector<ContentGeoResult>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION, "Cannot deserialize Content+Geo result row"); }
		for(auto &b : buckets){ results.insert(results.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end())); }
		child2.setAttribute("spatial_results", static_cast<int64_t>(results.size())); child2.setStatus(true);
	} else {
		// Spatial-first Plan: verwende SpatialIndex zur Kandidatenmenge, dann naive Fulltext-Evaluation
		auto childS = Tracer::startSpan("phase1.spatial_first_candidates");
		std::vector<std::string> spatialCandidates;
		std::unordered_map<std::string,nlohmann::json> cache = {};

		if (spatialIdx_) {
			auto bbox = extractBBoxFromFilter(q.spatial_filter);
			if (bbox) {
				childS.setAttribute("method","spatial_index");
				auto indexResults = spatialIdx_->searchWithin(q.table, *bbox);
				spatialCandidates.reserve(indexResults.size());
				cache.reserve(indexResults.size());
				std::vector<std::string> keys; keys.reserve(indexResults.size());
				for (auto &r : indexResults) {
				  keys.emplace_back(r.primary_key);
				}
				auto blobs_result =
					readHybridEntityBlobs(*db_, q.table, keys);
				if (!blobs_result) {
					return Err<std::vector<ContentGeoResult>>(
						blobs_result.error().code(),
						blobs_result.error().context());
				}
				const auto& blobs = blobs_result.value();
				for (size_t i = 0; i < indexResults.size();++i){ if(!blobs[i].has_value()) continue; try { auto entity = BaseEntity::deserialize(indexResults[i].primary_key, *blobs[i]); nlohmann::json doc = nlohmann::json::parse(entity.toJson()); spatialCandidates.emplace_back(indexResults[i].primary_key); cache.emplace(indexResults[i].primary_key, std::move(doc));} catch (...) { content_corruption.store(true, std::memory_order_relaxed); } }
				if (request.shouldStop()) { return Err<std::vector<ContentGeoResult>>(request.stopReason() == StopReason::Cancelled ? errors::ErrorCode::ERR_QUERY_CANCELLED : errors::ErrorCode::ERR_QUERY_TIMEOUT, request.stopReason() == StopReason::Cancelled ? "Content+Geo query cancelled" : "Content+Geo query deadline exceeded"); }
				if (content_corruption.load(std::memory_order_relaxed)) { return Err<std::vector<ContentGeoResult>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION, "Cannot deserialize Content+Geo spatial candidate"); }
			} else {
				childS.setAttribute("method","bbox_extract_failed_fallback_scan");
			}
		}
		childS.setAttribute("spatial_candidates", static_cast<int64_t>(spatialCandidates.size())); childS.setStatus(true);
		if (spatialCandidates.empty()) { span.setAttribute("result_count", static_cast<int64_t>(0)); span.setStatus(true); return Ok(std::vector<ContentGeoResult>{}); }
		std::sort(spatialCandidates.begin(), spatialCandidates.end());
		// Fulltext-Evaluation (naiv) über Kandidaten: AND aller Tokens
		auto childFT = Tracer::startSpan("phase2.fulltext_eval");
		auto tokens = SecondaryIndexManager::tokenize(q.fulltext_query);
		std::unordered_set<std::string> tokenSet(tokens.begin(), tokens.end());
		for (auto &pk : spatialCandidates) {
			const auto it = cache.find(pk); if (it==cache.end()) continue;
			const auto &doc = it->second;
			if (!doc.contains(q.text_field)) {
			  continue;
			}
			std::string text = {};
			try { if (doc[q.text_field].is_string()) text = doc[q.text_field].get<std::string>(); else continue; } catch (...) { continue; }
			auto docTokens = SecondaryIndexManager::tokenize(text); std::unordered_set<std::string> docSet(docTokens.begin(), docTokens.end());
			bool all=true; for(auto &t : tokenSet){ if(docSet.find(t)==docSet.end()){ all=false; break; } }
			if (!all) {
			  continue;
			}
			ContentGeoResult r; r.pk = pk; r.entity = doc; r.bm25_score = static_cast<double>(tokenSet.size());
			if (q.boost_by_distance && q.center_point){ if (doc.contains(q.geom_field)){ nlohmann::json geom; if(doc[q.geom_field].is_string()){ try { geom=nlohmann::json::parse(doc[q.geom_field].get<std::string>()); } catch (...) {} } else if(doc[q.geom_field].is_object()){ geom=doc[q.geom_field]; } if(!geom.is_null() && geom.contains("type") && geom["type"]=="Point" && geom.contains("coordinates") && geom["coordinates"].is_array() && geom["coordinates"].size()>=2){ double x=geom["coordinates"][0].get<double>(); double y=geom["coordinates"][1].get<double>(); double cx=(*q.center_point)[0]; double cy=(*q.center_point)[1]; double dx=x-cx; double dy=y-cy; r.geo_distance=std::sqrt(dx*dx+dy*dy); } } }
			results.emplace_back(std::move(r));
		}
		childFT.setAttribute("fulltext_matches", static_cast<int64_t>(results.size())); childFT.setStatus(true);
	}
	// Ranking
	if (q.boost_by_distance) {
		tbb::parallel_sort(results.begin(), results.end(), [](const auto& a, const auto& b){
			double sa = a.bm25_score - (a.geo_distance.value_or(0.0)*0.1);
			double sb = b.bm25_score - (b.geo_distance.value_or(0.0)*0.1);
			constexpr double kScoreEps = 1e-9;
			if (std::abs(sa - sb) < kScoreEps) {
				return a.pk < b.pk;
			}
			return sa > sb;
		});
	} else {
		tbb::parallel_sort(results.begin(), results.end(), [](const auto& a, const auto& b){
			constexpr double kBm25Eps = 1e-9;
			if (std::abs(a.bm25_score - b.bm25_score) < kBm25Eps) {
				return a.pk < b.pk;
			}
			return a.bm25_score > b.bm25_score;
		});
	}
	if (results.size() > q.limit) {
	  results.resize(q.limit);
	}
	span.setAttribute("result_count", static_cast<int64_t>(results.size())); span.setStatus(true); return Ok(std::move(results));
}

// Phase 4.1: Execute CTEs and store results in context
// GAP-002: Migrated from Status to Result<void> for unified error handling
Result<void> QueryEngine::executeCTEs(
	const std::vector<QueryEngine::CTESpec>& ctes,
    EvaluationContext& context
) const {
    auto span = Tracer::startSpan("QueryEngine.executeCTEs");
    span.setAttribute("cte_count", static_cast<int64_t>(ctes.size()));
    
    // Execute CTEs in order (to support CTEs referencing previous CTEs)
    for (const auto& cte : ctes) {
        auto cteSpan = Tracer::startSpan("QueryEngine.executeCTE");
        cteSpan.setAttribute("cte_name", cte.name);
        cteSpan.setAttribute("should_materialize", cte.should_materialize);
        
        if (!cte.subquery) {
            cteSpan.setStatus(false);
            span.setStatus(false);
            return ErrVoid(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                fmt::format("CTE '{}' has null subquery", cte.name)
            );
        }
        
        // Translate CTE subquery to executable form
        auto translation = AQLTranslator::translate(cte.subquery);
        if (!translation.success) {
            cteSpan.setStatus(false);
            span.setStatus(false);
            return ErrVoid(
                errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                fmt::format("CTE '{}' translation failed: {}", cte.name, translation.error_message)
            );
        }
        
        // Execute CTE based on query type
        std::vector<nlohmann::json> cte_results;
        
        if (translation.join.has_value()) {
            // JOIN query
            auto& join = translation.join.value();
            auto result = executeJoin(
                join.for_nodes,
                join.filters,
                join.let_nodes,
                join.return_node,
                join.sort,
                join.limit
            );
            if (!result) {
                cteSpan.setStatus(false);
                span.setStatus(false);
                return ErrVoid(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("CTE '{}' JOIN execution failed: {}", cte.name, result.error().message())
                );
            }
            cte_results = std::move(*result);
            
        } else if (translation.success && !translation.join.has_value() && !translation.disjunctive.has_value() && !translation.traversal.has_value()) {
			// Conjunctive query (default query field)
			auto result = executeAndEntitiesWithFallback(translation.conjunctive_query);
            if (!result) {
                cteSpan.setStatus(false);
                span.setStatus(false);
                return ErrVoid(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("CTE '{}' conjunctive execution failed: {}", cte.name, result.error().message())
                );
            }
            auto entities = std::move(*result);
            cte_results.reserve(entities.size());
            for (auto& entity : entities) {
                cte_results.push_back(entity.toJson());
            }
            
        } else if (translation.disjunctive.has_value()) {
            // Disjunctive query
            auto result = executeOrEntitiesWithFallback(translation.disjunctive.value());
            if (!result) {
                cteSpan.setStatus(false);
                span.setStatus(false);
                return ErrVoid(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("CTE '{}' disjunctive execution failed: {}", cte.name, result.error().message())
                );
            }
            auto entities = std::move(*result);
            cte_results.reserve(entities.size());
            for (auto& entity : entities) {
                cte_results.push_back(entity.toJson());
            }
            
        } else if (translation.traversal.has_value()) {
            // Graph traversal - not typically used in CTEs but supported
            cteSpan.setStatus(false);
            span.setStatus(false);
            return ErrVoid(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                fmt::format("CTE '{}': Graph traversal queries not yet supported in CTEs", cte.name)
            );
            
		} else if (translation.vector_geo.has_value()) {
            // Vector+Geo hybrid
			auto vgResult = executeVectorGeoQuery(translation.vector_geo.value());
            if (!vgResult) {
                cteSpan.setStatus(false);
                span.setStatus(false);
                return ErrVoid(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("CTE '{}' vector+geo execution failed: {}", cte.name, vgResult.error().message())
                );
            }
            auto& results = *vgResult;
            cte_results.reserve(results.size());
            for (auto& result : results) {
                cte_results.push_back(result.entity);
            }
            
		} else if (translation.content_geo.has_value()) {
            // Content+Geo hybrid
			auto cgResult = executeContentGeoQuery(translation.content_geo.value());
            if (!cgResult) {
                cteSpan.setStatus(false);
                span.setStatus(false);
                return ErrVoid(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("CTE '{}' content+geo execution failed: {}", cte.name, cgResult.error().message())
                );
            }
            auto& results = *cgResult;
            cte_results.reserve(results.size());
            for (auto& result : results) {
                cte_results.push_back(result.entity);
            }
            
        } else {
            cteSpan.setStatus(false);
            span.setStatus(false);
            return ErrVoid(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                fmt::format("CTE '{}': Unknown query type", cte.name)
            );
        }
        
        // Store CTE results in context
        cteSpan.setAttribute("result_count", static_cast<int64_t>(cte_results.size()));
        context.storeCTE(cte.name, std::move(cte_results));
        cteSpan.setStatus(true);
    }
    
    span.setStatus(true);
    return OkVoid();
}

// ============================================================================
// Query Plan Visualisation
// ============================================================================

query::QueryPlanNode QueryEngine::buildExplainPlan(const ConjunctiveQuery& q) const {
    QueryOptimizer::Plan plan;
    if (secIdx_ != nullptr) {
        StatisticsCollector* stats_collector = nullptr;
        {
            std::lock_guard<std::mutex> lk(config_mutex_);
            stats_collector = stats_collector_;
        }
        QueryOptimizer opt(*secIdx_, stats_collector);
        plan = opt.chooseOrderForAndQuery(q);
    } else {
        // No index manager: emit an un-optimised plan with the original predicate order.
        for (const auto& pred : q.predicates) {
            plan.orderedPredicates.push_back(pred);
            QueryOptimizer::Estimation est;
            est.pred = pred;
            est.estimatedCount = 0;
            plan.details.push_back(est);
        }
    }
    return query::QueryPlanVisualizer::buildPlan(q, plan);
}

} // namespace query
} // namespace themis
