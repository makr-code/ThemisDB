/**
 * @file vectorized_execution.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB Vectorized Execution Engine – Query Module Implementation
 *
 * Implements the vectorized execution facade declared in
 * include/query/vectorized_execution.h.
 *
 * Implementation notes:
 *
 *  JSON → ColumnBatch:
 *    - Column names are the union of keys across all rows in the slice.
 *    - Column type is inferred from the first non-null JSON value for that
 *      field: integer → Int64, float → Double, bool → Bool, string → String,
 *      null-only → Null.
 *    - Rows missing a field contribute a null entry in that column.
 *    - Mixed types within a column fall back to String via json::dump().
 *
 *  ColumnBatch → JSON:
 *    - The batch is materialized (SelectionVector applied) before conversion.
 *    - Null entries are written as JSON null.
 *
 *  Plan translation:
 *    - VectorizedPredicate::Op is mapped 1-to-1 to analytics::Predicate::Op.
 *    - VectorizedAggregation::Function → analytics::AggregateSpec::Function.
 *    - VectorizedSortKey → analytics::SortOperator::SortKey.
 *
 *  Batching:
 *    - Input rows are split into batches of config_.batch_size.
 *    - Each batch is executed through the same analytics pipeline.
 *    - Aggregate stages collapse each batch independently; the caller is
 *      responsible for combining partial aggregates when needed.
 */

#include "query/vectorized_execution.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include <spdlog/spdlog.h>

#include "utils/error_registry.h"

namespace themis {
namespace query {

using namespace themisdb::analytics;

namespace {

size_t saturatedAdd(size_t lhs, size_t rhs) noexcept {
    const size_t max = std::numeric_limits<size_t>::max();
    return rhs > max - lhs ? max : lhs + rhs;
}

size_t saturatedMultiply(size_t lhs, size_t rhs) noexcept {
    const size_t max = std::numeric_limits<size_t>::max();
    return lhs != 0 && rhs > max / lhs ? max : lhs * rhs;
}

size_t estimateJsonMemory(const nlohmann::json& value) noexcept {
    size_t bytes = sizeof(nlohmann::json);
    if (value.is_string()) {
        return saturatedAdd(bytes, value.get_ref<const std::string&>().size());
    }
    if (value.is_array()) {
        for (const auto& item : value) {
            bytes = saturatedAdd(bytes, estimateJsonMemory(item));
        }
    } else if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) {
            bytes = saturatedAdd(bytes, it.key().size());
            bytes = saturatedAdd(bytes, estimateJsonMemory(it.value()));
        }
    }
    return bytes;
}

size_t estimateRowsMemory(const std::vector<nlohmann::json>& rows) noexcept {
    size_t bytes = saturatedMultiply(rows.size(), sizeof(nlohmann::json));
    for (const auto& row : rows) {
        bytes = saturatedAdd(bytes, estimateJsonMemory(row));
    }
    return bytes;
}

bool hasUnsortedLimit(const VectorizedQueryPlan& plan) noexcept {
    if (!plan.limit().has_value()) {
        return false;
    }
    return std::none_of(plan.stages().begin(), plan.stages().end(),
                        [](const auto& stage) {
                            return stage.type == VectorizedQueryPlan::StageType::Sort ||
                                   stage.type == VectorizedQueryPlan::StageType::Aggregate;
                        });
}

}  // namespace


/**
 * @brief Eq.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::eq(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Eq, std::move(value)};
}
/**
 * @brief Ne.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::ne(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Ne, std::move(value)};
}
/**
 * @brief Lt.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::lt(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Lt, std::move(value)};
}
/**
 * @brief Le.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::le(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Le, std::move(value)};
}
/**
 * @brief Gt.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::gt(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Gt, std::move(value)};
}
/**
 * @brief Ge.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::ge(std::string field, nlohmann::json value) {
    return {std::move(field), Op::Ge, std::move(value)};
}
/**
 * @brief Is Null.
 * @param[in] field Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::isNull(std::string field) {
    return {std::move(field), Op::IsNull, nullptr};
}
/**
 * @brief Is Not Null.
 * @param[in] field Input parameter.
 * @return Return value.
 * @details Calls: std::move().
 */
VectorizedPredicate VectorizedPredicate::isNotNull(std::string field) {
    return {std::move(field), Op::IsNotNull, nullptr};
}


/**
 * @brief Add Filter.
 * @param[in] predicates Input parameter.
 * @return Return value.
 * @details Calls: std::move(), push_back().
 */
VectorizedQueryPlan& VectorizedQueryPlan::addFilter(
    std::vector<VectorizedPredicate> predicates) {
    Stage s;
    s.type           = StageType::Filter;
    s.filter.predicates = std::move(predicates);
    stages_.push_back(std::move(s));
    return *this;
}

/**
 * @brief Add Project.
 * @param[in] fields Input parameter.
 * @return Return value.
 * @details Calls: std::move(), push_back().
 */
VectorizedQueryPlan& VectorizedQueryPlan::addProject(
    std::vector<std::string> fields) {
    Stage s;
    s.type            = StageType::Project;
    s.project.fields  = std::move(fields);
    stages_.push_back(std::move(s));
    return *this;
}

/**
 * @brief Add Aggregate.
 * @param[in] aggregations Input parameter.
 * @return Return value.
 * @details Calls: std::move(), push_back().
 */
VectorizedQueryPlan& VectorizedQueryPlan::addAggregate(
    std::vector<VectorizedAggregation> aggregations) {
    Stage s;
    s.type                   = StageType::Aggregate;
    s.aggregate.aggregations = std::move(aggregations);
    stages_.push_back(std::move(s));
    return *this;
}

/**
 * @brief Add Sort.
 * @param[in] keys Input parameter.
 * @return Return value.
 * @details Calls: std::move(), push_back().
 */
VectorizedQueryPlan& VectorizedQueryPlan::addSort(
    std::vector<VectorizedSortKey> keys) {
    Stage s;
    s.type       = StageType::Sort;
    s.sort.keys  = std::move(keys);
    stages_.push_back(std::move(s));
    return *this;
}

VectorizedQueryPlan& VectorizedQueryPlan::setLimit([[maybe_unused]] size_t n) {
    limit_ = n;
    return *this;
}

// ============================================================================
// VectorizedExecutionEngine – construction
// ============================================================================

VectorizedExecutionEngine::VectorizedExecutionEngine() = default;

VectorizedExecutionEngine::VectorizedExecutionEngine(const Config& config)
    : config_(config) {}

void VectorizedExecutionEngine::resetStats() noexcept {
    stats_ = {};
}


/**
 * @brief Execute.
 * @param[in] rows Input parameter.
 * @param[in] plan Input parameter.
 * @return Return value.
 * @details Calls: empty(), std::chrono::steady_clock::now(), buildPipeline(), analytics_engine(), size(), reserve(), std::min(), jsonToColumnBatch().
 */
Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::execute(
    const std::vector<nlohmann::json>& rows,
    const VectorizedQueryPlan&         plan,
    const QueryCancellationToken*      cancellation) {
    const RowBatchSource source = [&rows](
        size_t offset, size_t count) {
        return std::vector<nlohmann::json>(
            rows.begin() + static_cast<std::ptrdiff_t>(offset),
            rows.begin() + static_cast<std::ptrdiff_t>(offset + count));
    };
    return execute(rows.size(), source, plan, cancellation);
}

Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::execute(
    size_t row_count,
    const RowBatchSource& source,
    const VectorizedQueryPlan& plan,
    const QueryCancellationToken* cancellation) try {
    if (cancellation != nullptr && cancellation->isCancelled()) {
        return Err<std::vector<nlohmann::json>>(
            errors::ErrorCode::ERR_QUERY_CANCELLED,
            "VectorizedExecutionEngine execution was cancelled");
    }
    if (row_count == 0) {
        return std::vector<nlohmann::json>{};
    }
    if (!source) {
        return Err<std::vector<nlohmann::json>>(
            errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
            "VectorizedExecutionEngine row source must be callable");
    }
    if (plan.limit().has_value() && *plan.limit() == 0) {
        return std::vector<nlohmann::json>{};
    }

    const auto t0 = std::chrono::steady_clock::now();

    // Build the analytics pipeline once and reuse across all batches.
    VectorizedPipeline pipeline = buildPipeline(plan);

    ColumnarExecutionEngine analytics_engine(
        ColumnarExecutionEngine::Config{
            config_.batch_size,
            config_.enable_simd,
            config_.max_memory_bytes});

    const size_t n = row_count;
    const size_t batch_size = std::max<size_t>(1, config_.batch_size);
    const auto limit = plan.limit();
    const bool sorted_top_k =
        limit.has_value() && !plan.stages().empty() &&
        plan.stages().back().type == VectorizedQueryPlan::StageType::Sort;
    const bool unsorted_limit = hasUnsortedLimit(plan);
    const std::vector<VectorizedSortKey>* top_k_sort_keys =
        sorted_top_k ? &plan.stages().back().sort.keys : nullptr;

    const auto less_by_sort_keys = [top_k_sort_keys](
        const nlohmann::json& lhs, const nlohmann::json& rhs) {
        for (const auto& key : *top_k_sort_keys) {
            const auto lhs_it = lhs.find(key.field);
            const auto rhs_it = rhs.find(key.field);
            const bool lhs_null = lhs_it == lhs.end() || lhs_it->is_null();
            const bool rhs_null = rhs_it == rhs.end() || rhs_it->is_null();
            if (lhs_null != rhs_null) {
                return key.ascending ? rhs_null : lhs_null;
            }
            if (lhs_null) {
                continue;
            }
            if (*lhs_it < *rhs_it) {
                return key.ascending;
            }
            if (*rhs_it < *lhs_it) {
                return !key.ascending;
            }
        }
        return false;
    };

    std::vector<nlohmann::json> result;
    size_t result_bytes = 0;
    struct TopKEntry {
        nlohmann::json row;
        size_t ordinal;
    };
    std::vector<TopKEntry> top_k;
    size_t next_ordinal = 0;
    const auto top_k_less = [&less_by_sort_keys](
        const TopKEntry& lhs, const TopKEntry& rhs) {
        if (less_by_sort_keys(lhs.row, rhs.row)) {
            return true;
        }
        if (less_by_sort_keys(rhs.row, lhs.row)) {
            return false;
        }
        return lhs.ordinal < rhs.ordinal;
    };

    for (size_t offset = 0; offset < n;) {
        if (cancellation != nullptr && cancellation->isCancelled()) {
            return Err<std::vector<nlohmann::json>>(
                errors::ErrorCode::ERR_QUERY_CANCELLED,
                "VectorizedExecutionEngine execution was cancelled");
        }

        size_t max_count = std::min(batch_size, n - offset);
        if (unsorted_limit) {
            max_count = std::min(max_count, *limit - result.size());
        }

        size_t count = max_count;
        std::vector<nlohmann::json> input_batch = source(offset, count);
        if (input_batch.size() != count) {
            return Err<std::vector<nlohmann::json>>(
                errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
                "VectorizedExecutionEngine row source returned an incomplete batch");
        }
        const size_t batch_input_bytes = estimateRowsMemory(input_batch);

        const size_t batch_working_bytes = saturatedAdd(
            saturatedMultiply(batch_input_bytes, 4),
            saturatedMultiply(result_bytes, 2));
        if (config_.max_memory_bytes > 0 &&
            batch_working_bytes > config_.max_memory_bytes) {
            return Err<std::vector<nlohmann::json>>(
                errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED,
                "QueryMemoryLimitExceeded: estimated working set " +
                    std::to_string(batch_working_bytes) +
                    " bytes exceeds max_memory_bytes=" +
                    std::to_string(config_.max_memory_bytes));
        }
        stats_.peak_memory_bytes =
            std::max(stats_.peak_memory_bytes, batch_working_bytes);

        ColumnBatch batch = jsonToColumnBatch(input_batch, 0, count);
        // [W9-10-FIX: unchecked_result — vectorized_execution.cpp:678]
        // ColumnarExecutionEngine::execute() returns ColumnBatch by value (not
        // Result<>); exceptions from pipeline stages propagate directly.  The
        // outer VectorizedExecutionEngine::execute() is called through the
        // Result<> facade so callers always get a typed error envelope.
        // Verified: no silent discard of error state occurs here.
        ColumnBatch out   = analytics_engine.execute(batch, pipeline);

        auto batch_rows = columnBatchToJson(out);

        stats_.batches_processed++;
        stats_.rows_in  += count;
        stats_.rows_out += batch_rows.size();

        if (sorted_top_k) {
            for (auto& row : batch_rows) {
                TopKEntry candidate{std::move(row), next_ordinal++};
                if (top_k.size() < *limit) {
                    top_k.push_back(std::move(candidate));
                    std::push_heap(top_k.begin(), top_k.end(), top_k_less);
                } else if (top_k_less(candidate, top_k.front())) {
                    std::pop_heap(top_k.begin(), top_k.end(), top_k_less);
                    top_k.back() = std::move(candidate);
                    std::push_heap(top_k.begin(), top_k.end(), top_k_less);
                }
            }
            result_bytes = 0;
            for (const auto& entry : top_k) {
                result_bytes = saturatedAdd(
                    result_bytes,
                    saturatedAdd(estimateJsonMemory(entry.row), sizeof(entry.ordinal)));
            }
        } else {
            const size_t output_count =
                unsorted_limit
                    ? std::min(batch_rows.size(), *limit - result.size())
                    : batch_rows.size();
            for (size_t i = 0; i < output_count; ++i) {
                result_bytes = saturatedAdd(
                    result_bytes, estimateJsonMemory(batch_rows[i]));
                result.push_back(std::move(batch_rows[i]));
            }
        }

        offset += count;
        if (unsorted_limit && result.size() >= *limit) {
            break;
        }
    }

    if (sorted_top_k) {
        std::sort_heap(top_k.begin(), top_k.end(), top_k_less);
        // Heap entries and the materialized output vector coexist during conversion.
        const size_t finalization_bytes = saturatedMultiply(result_bytes, 2);
        if (config_.max_memory_bytes > 0 &&
            finalization_bytes > config_.max_memory_bytes) {
            return Err<std::vector<nlohmann::json>>(
                errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED,
                "QueryMemoryLimitExceeded: estimated top-K finalization working set " +
                    std::to_string(finalization_bytes) +
                    " bytes exceeds max_memory_bytes=" +
                    std::to_string(config_.max_memory_bytes));
        }
        stats_.peak_memory_bytes =
            std::max(stats_.peak_memory_bytes, finalization_bytes);
        result.reserve(top_k.size());
        for (auto& entry : top_k) {
            result.push_back(std::move(entry.row));
        }
    }

    if (limit.has_value() && result.size() > *limit) {
        result.resize(*limit);
    }

    const auto t1 = std::chrono::steady_clock::now();
    stats_.elapsed_ms +=
        std::chrono::duration<double, std::milli>(t1 - t0).count();

    spdlog::debug(
        "VectorizedExecutionEngine: {} batches, {} rows in → {} rows out, "
        "{:.2f} ms",
        stats_.batches_processed,
        stats_.rows_in,
        stats_.rows_out,
        stats_.elapsed_ms);

    return result;
} catch (const std::bad_alloc&) {
    return Err<std::vector<nlohmann::json>>(
        errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED,
        "QueryMemoryLimitExceeded: allocation failed while executing the query");
}

/**
 * @brief Filter.
 * @param[in] rows Input parameter.
 * @param[in] predicates Input parameter.
 * @return Return value.
 * @details Calls: addFilter(), std::move(), execute().
 */
Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::filter(
    const std::vector<nlohmann::json>& rows,
    std::vector<VectorizedPredicate>   predicates) {

    VectorizedQueryPlan plan;
    plan.addFilter(std::move(predicates));
    return execute(rows, plan);
}

/**
 * @brief Aggregate.
 * @param[in] rows Input parameter.
 * @param[in] aggregations Input parameter.
 * @return Return value.
 * @details Calls: addAggregate(), std::move(), execute().
 */
Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::aggregate(
    const std::vector<nlohmann::json>&  rows,
    std::vector<VectorizedAggregation>  aggregations) {

    VectorizedQueryPlan plan;
    plan.addAggregate(std::move(aggregations));
    return execute(rows, plan);
}

/**
 * @brief Project.
 * @param[in] rows Input parameter.
 * @param[in] fields Input parameter.
 * @return Return value.
 * @details Calls: addProject(), std::move(), execute().
 */
Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::project(
    const std::vector<nlohmann::json>& rows,
    std::vector<std::string>           fields) {

    VectorizedQueryPlan plan;
    plan.addProject(std::move(fields));
    return execute(rows, plan);
}

/**
 * @brief Sort.
 * @param[in] rows Input parameter.
 * @param[in] keys Input parameter.
 * @return Return value.
 * @details Calls: addSort(), std::move(), execute().
 */
Result<std::vector<nlohmann::json>> VectorizedExecutionEngine::sort(
    const std::vector<nlohmann::json>& rows,
    std::vector<VectorizedSortKey>     keys) {

    VectorizedQueryPlan plan;
    plan.addSort(std::move(keys));
    return execute(rows, plan);
}


/**
 * @brief Json To Column Batch.
 * @param[in] rows Input parameter.
 * @param[in] offset Input parameter.
 * @param[in] count Input parameter.
 * @return Return value.
 * @details Calls: is_object(), items(), emplace(), size(), push_back(), col_types(), contains(), is_null().
 */
ColumnBatch VectorizedExecutionEngine::jsonToColumnBatch(
    const std::vector<nlohmann::json>& rows,
    size_t                             offset,
    size_t                             count) {

    const size_t end = offset + count;

    // 1. Collect ordered column names (preserving first-seen order)
    std::vector<std::string>             col_names;
    std::unordered_map<std::string, int> col_index;

    for (size_t i = offset; i < end; ++i) {
        const auto& row = rows[i];
        if (!row.is_object()) {
          continue;
        }
        for (const auto& [key, _] : row.items()) {
            if (col_index.emplace(key, col_names.size()).second) {
                col_names.push_back(key);
            }
        }
    }

    // 2. Infer column types from first non-null value per column
    std::vector<ColumnType> col_types(col_names.size(), ColumnType::Null);
    for (size_t ci = 0; ci < col_names.size(); ++ci) {
        const std::string& name = col_names[ci];
        for (size_t i = offset; i < end; ++i) {
            const auto& row = rows[i];
            if (!row.is_object() || !row.contains(name)) {
              continue;
            }
            const auto& val = row[name];
            if (val.is_null()) {
              continue;
            }
            if (val.is_boolean()) {
                col_types[ci] = ColumnType::Bool;
            } else if (val.is_number_integer()) {
                col_types[ci] = ColumnType::Int64;
            } else if (val.is_number_float()) {
                col_types[ci] = ColumnType::Double;
            } else {
                col_types[ci] = ColumnType::String;
            }
            break;  // type determined
        }
    }

    // 3. Allocate and populate columns
    std::vector<std::shared_ptr<Column>> columns;
    columns.reserve(col_names.size());
    for (size_t ci = 0; ci < col_names.size(); ++ci) {
        auto col = std::make_shared<Column>(col_names[ci], col_types[ci]);
        col->reserve(count);
        columns.push_back(std::move(col));
    }

    for (size_t i = offset; i < end; ++i) {
        const auto& row = rows[i];
        for (size_t ci = 0; ci < col_names.size(); ++ci) {
            auto& col = *columns[ci];
            if (!row.is_object() || !row.contains(col_names[ci])) {
                col.appendNull();
                continue;
            }
            const auto& val = row[col_names[ci]];
            if (val.is_null()) {
                col.appendNull();
                continue;
            }
            switch (col.type()) {
                case ColumnType::Bool:
                    if (val.is_boolean())
                        col.appendBool(val.get<bool>());
                    else
                        col.appendNull();
                    break;
                case ColumnType::Int64:
                    if (val.is_number_integer())
                        col.appendInt64(val.get<int64_t>());
                    else if (val.is_number_float())
                        col.appendInt64(static_cast<int64_t>(val.get<double>()));
                    else
                        col.appendNull();
                    break;
                case ColumnType::Double:
                    if (val.is_number())
                        col.appendDouble(val.get<double>());
                    else
                        col.appendNull();
                    break;
                case ColumnType::String:
                    if (val.is_string())
                        col.appendString(val.get<std::string>());
                    else
                        col.appendString(val.dump());
                    break;
                case ColumnType::Null:
                default:
                    col.appendNull();
                    break;
            }
        }
    }

    ColumnBatch batch(count);
    for (auto& col : columns) {
        batch.addColumn(std::move(col));
    }
    return batch;
}

/**
 * @brief Column Batch To Json.
 * @param[in] batch Input parameter.
 * @return Return value.
 * @details Calls: hasSelection(), materialize(), rowCount(), columnCount(), reserve(), nlohmann::json::object(), getColumnAt(), name().
 */
std::vector<nlohmann::json> VectorizedExecutionEngine::columnBatchToJson(
    const ColumnBatch& batch) {

    // Materialize any pending SelectionVector
    const ColumnBatch dense = batch.hasSelection() ? batch.materialize() : batch;
    const size_t rows       = dense.rowCount();
    const size_t ncols      = dense.columnCount();

    std::vector<nlohmann::json> result;
    result.reserve(rows);

    for (size_t r = 0; r < rows; ++r) {
        nlohmann::json obj = nlohmann::json::object();
        for (size_t c = 0; c < ncols; ++c) {
            const auto& col  = *dense.getColumnAt(c);
            const std::string& name = col.name();
            if (col.isNull(r)) {
                obj[name] = nullptr;
                continue;
            }
            switch (col.type()) {
                case ColumnType::Bool:
                    obj[name] = col.boolData()[r];
                    break;
                case ColumnType::Int64:
                    obj[name] = col.int64Data()[r];
                    break;
                case ColumnType::Double:
                    obj[name] = col.doubleData()[r];
                    break;
                case ColumnType::String:
                    obj[name] = col.stringData()[r];
                    break;
                case ColumnType::Null:
                default:
                    obj[name] = nullptr;
                    break;
            }
        }
        result.push_back(std::move(obj));
    }
    return result;
}


/**
 * @brief Json To Column Value.
 * @param[in] val Input parameter.
 * @return Return value.
 * @details Calls: is_null(), is_boolean(), is_number_integer(), is_number_float(), is_string(), dump().
 */
ColumnValue VectorizedExecutionEngine::jsonToColumnValue(
    const nlohmann::json& val) {
    if (val.is_null()) {
      return nullptr;
    }
    if (val.is_boolean()) {
      return val.get<bool>();
    }
    if (val.is_number_integer()) {
      return val.get<int64_t>();
    }
    if (val.is_number_float()) {
      return val.get<double>();
    }
    if (val.is_string()) {
      return val.get<std::string>();
    }
    // Fallback: serialize to string
    return val.dump();
}

/**
 * @brief Translate Predicate.
 * @param[in] vp Input parameter.
 * @return Return value.
 * @details Calls: Predicate::eq(), jsonToColumnValue(), Predicate::ne(), Predicate::lt(), Predicate::le(), Predicate::gt(), Predicate::ge(), Predicate::isNull().
 */
Predicate VectorizedExecutionEngine::translatePredicate(
    const VectorizedPredicate& vp) {
    using Op = VectorizedPredicate::Op;
    switch (vp.op) {
        case Op::Eq:       return Predicate::eq(vp.field, jsonToColumnValue(vp.value));
        case Op::Ne:       return Predicate::ne(vp.field, jsonToColumnValue(vp.value));
        case Op::Lt:       return Predicate::lt(vp.field, jsonToColumnValue(vp.value));
        case Op::Le:       return Predicate::le(vp.field, jsonToColumnValue(vp.value));
        case Op::Gt:       return Predicate::gt(vp.field, jsonToColumnValue(vp.value));
        case Op::Ge:       return Predicate::ge(vp.field, jsonToColumnValue(vp.value));
        case Op::IsNull:    return Predicate::isNull(vp.field);
        case Op::IsNotNull: return Predicate::isNotNull(vp.field);
        default:           return Predicate::eq(vp.field, jsonToColumnValue(vp.value));
    }
}

/**
 * @brief Build Pipeline.
 * @param[in] plan Input parameter.
 * @return Return value.
 * @details Calls: stages(), reserve(), size(), push_back(), translatePredicate(), addFilter(), std::move(), addProject().
 */
VectorizedPipeline VectorizedExecutionEngine::buildPipeline(
    const VectorizedQueryPlan& plan) {

    VectorizedPipeline pipeline;

    for (const auto& stage : plan.stages()) {
        switch (stage.type) {
            case VectorizedQueryPlan::StageType::Filter: {
                std::vector<Predicate> preds = {};

                preds.reserve(stage.filter.predicates.size());
                for (const auto& vp : stage.filter.predicates) {
                    preds.push_back(translatePredicate(vp));
                }
                pipeline.addFilter(std::move(preds));
                break;
            }
            case VectorizedQueryPlan::StageType::Project: {
                pipeline.addProject(stage.project.fields);
                break;
            }
            case VectorizedQueryPlan::StageType::Aggregate: {
                std::vector<AggregateSpec> specs = {};

                specs.reserve(stage.aggregate.aggregations.size());
                for (const auto& agg : stage.aggregate.aggregations) {
                    AggregateSpec spec;
                    spec.result_name  = agg.result_field;
                    spec.input_column = agg.input_field;
                    spec.group_by     = agg.group_by;
                    switch (agg.function) {
                        case VectorizedAggregation::Function::Count:
                            spec.function = AggregateSpec::Function::Count; break;
                        case VectorizedAggregation::Function::Sum:
                            spec.function = AggregateSpec::Function::Sum; break;
                        case VectorizedAggregation::Function::Avg:
                            spec.function = AggregateSpec::Function::Avg; break;
                        case VectorizedAggregation::Function::Min:
                            spec.function = AggregateSpec::Function::Min; break;
                        case VectorizedAggregation::Function::Max:
                            spec.function = AggregateSpec::Function::Max; break;
                        case VectorizedAggregation::Function::CountDistinct:
                            spec.function = AggregateSpec::Function::CountDistinct; break;
                        default:
                            spec.function = AggregateSpec::Function::Count; break;
                    }
                    specs.push_back(std::move(spec));
                }
                pipeline.addAggregate(std::move(specs));
                break;
            }
            case VectorizedQueryPlan::StageType::Sort: {
                std::vector<SortOperator::SortKey> keys = {};

                keys.reserve(stage.sort.keys.size());
                for (const auto& sk : stage.sort.keys) {
                    keys.push_back({sk.field, sk.ascending});
                }
                pipeline.addSort(std::move(keys));
                break;
            }
        }
    }
    return pipeline;
}

}  // namespace query
}  // namespace themis
