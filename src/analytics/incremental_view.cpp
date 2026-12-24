/**
 * @file incremental_view.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.32
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * Incremental Materialized Views - Implementation
 *
 * Delta-maintenance algorithm for GROUP BY + aggregation views:
 *
 *   INSERT(row)  → for each dimension group:  agg.add(row, +1)
 *   DELETE(row)  → for each dimension group:  agg.add(row, -1)
 *   UPDATE(r,r') → DELETE(before) + INSERT(after)  (rewrite rule)
 *
 * MIN/MAX use std::multiset so removal of the current extremum gives the
 * correct next value in O(log n).
 *
 * STDDEV/VARIANCE use Welford's online algorithm adapted for removals via
 * Chan's parallel formula when count > 0.
 *
 * COUNT_DISTINCT uses a std::set<string> — removals decrement a reference
 * counter per distinct value.
 */

#include "analytics/incremental_view.h"
#include "utils/logger.h"

#include <nlohmann/json.hpp>

#include <cassert>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifdef DELETE
#undef DELETE
#endif

namespace themisdb {
namespace analytics {

// ============================================================================
// Utility
// ============================================================================

/**
 * @brief Field Value To Str.
 * @param[in] v Input parameter.
 * @return Return value.
 * @details Calls: std::to_string().
 */
std::string fieldValueToStr(const FieldValue &v) {
    if (std::holds_alternative<std::nullptr_t>(v)) {
        return "";
    }
    if (auto *s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (auto *i = std::get_if<int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (auto *d = std::get_if<double>(&v)) {
        return std::to_string(*d);
    }
    if (auto *b = std::get_if<bool>(&v)) {
        return *b ? "true" : "false";
    }
    return "";
}

namespace {

/**
 * @brief Field Value To Double.
 * @param[in] v Input parameter.
 * @return Return value.
 * @details Implements fieldValueToDouble without additional internal calls.
 */
double fieldValueToDouble(const FieldValue &v) {
    if (auto *d = std::get_if<double>(&v)) {
        return *d;
    }
    if (auto *i = std::get_if<int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (auto *b = std::get_if<bool>(&v)) {
        return *b ? 1.0 : 0.0;
    }
    return 0.0;
}

constexpr int kIncrementalViewSnapshotVersion = 1;
constexpr const char* kIncrementalViewSnapshotFormat =
    "themis.analytics.incremental-view";

[[nodiscard]] nlohmann::json parseStrictSnapshot(
    std::string_view snapshot,
    const char* context) {
    bool duplicate = false;
    std::vector<std::set<std::string>> object_keys;
    const nlohmann::json::parser_callback_t callback =
        [&object_keys, &duplicate](
            int,
            nlohmann::json::parse_event_t event,
            nlohmann::json& value) {
            if (event == nlohmann::json::parse_event_t::object_start) {
                object_keys.emplace_back();
            } else if (event == nlohmann::json::parse_event_t::key) {
                if (object_keys.empty() ||
                    !object_keys.back()
                         .insert(value.template get<std::string>())
                         .second) {
                    duplicate = true;
                }
            } else if (
                event == nlohmann::json::parse_event_t::object_end &&
                !object_keys.empty()) {
                object_keys.pop_back();
            }
            return true;
        };
    try {
        auto parsed = nlohmann::json::parse(
            snapshot.begin(), snapshot.end(), callback, false);
        if (duplicate || parsed.is_discarded()) {
            throw std::invalid_argument(
                std::string(context) + " contains duplicate JSON fields");
        }
        return parsed;
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const nlohmann::json::exception& error) {
        throw std::invalid_argument(
            std::string(context) + ": " + error.what());
    }
}

void requireObjectFields(
    const nlohmann::json& value,
    std::initializer_list<const char*> fields,
    const char* context) {
    if (!value.is_object() || value.size() != fields.size()) {
        throw std::invalid_argument(
            std::string(context) + " has an invalid object shape");
    }
    for (const auto field : fields) {
        if (!value.contains(field)) {
            throw std::invalid_argument(
                std::string(context) + " is missing field " + field);
        }
    }
}

std::string viewAggFuncName(ViewAggFunc value) {
    const char* name = viewAggFuncToString(value);
    if (std::string_view(name) == "UNKNOWN") {
        throw std::runtime_error(
            "IncrementalView snapshot contains an unknown aggregate");
    }
    return name;
}

ViewAggFunc parseViewAggFunc(const nlohmann::json& value) {
    if (!value.is_string()) {
        throw std::invalid_argument(
            "incremental-view aggregate function must be a string");
    }
    const auto name = value.template get<std::string>();
    if (name == "COUNT") return ViewAggFunc::COUNT;
    if (name == "SUM") return ViewAggFunc::SUM;
    if (name == "AVG") return ViewAggFunc::AVG;
    if (name == "MIN") return ViewAggFunc::MIN;
    if (name == "MAX") return ViewAggFunc::MAX;
    if (name == "STDDEV") return ViewAggFunc::STDDEV;
    if (name == "VARIANCE") return ViewAggFunc::VARIANCE;
    if (name == "COUNT_DISTINCT") return ViewAggFunc::COUNT_DISTINCT;
    if (name == "FIRST") return ViewAggFunc::FIRST;
    if (name == "LAST") return ViewAggFunc::LAST;
    throw std::invalid_argument(
        "incremental-view snapshot has an unsupported aggregate function");
}

const char* viewFilterOpName(ViewFilter::Op value) {
    switch (value) {
        case ViewFilter::Op::EQ: return "EQ";
        case ViewFilter::Op::NE: return "NE";
        case ViewFilter::Op::LT: return "LT";
        case ViewFilter::Op::LE: return "LE";
        case ViewFilter::Op::GT: return "GT";
        case ViewFilter::Op::GE: return "GE";
        case ViewFilter::Op::IS_NULL: return "IS_NULL";
        case ViewFilter::Op::IS_NOT_NULL: return "IS_NOT_NULL";
    }
    throw std::runtime_error(
        "IncrementalView snapshot contains an unknown filter operator");
}

ViewFilter::Op parseViewFilterOp(const nlohmann::json& value) {
    if (!value.is_string()) {
        throw std::invalid_argument(
            "incremental-view filter operator must be a string");
    }
    const auto name = value.template get<std::string>();
    if (name == "EQ") return ViewFilter::Op::EQ;
    if (name == "NE") return ViewFilter::Op::NE;
    if (name == "LT") return ViewFilter::Op::LT;
    if (name == "LE") return ViewFilter::Op::LE;
    if (name == "GT") return ViewFilter::Op::GT;
    if (name == "GE") return ViewFilter::Op::GE;
    if (name == "IS_NULL") return ViewFilter::Op::IS_NULL;
    if (name == "IS_NOT_NULL") return ViewFilter::Op::IS_NOT_NULL;
    throw std::invalid_argument(
        "incremental-view snapshot has an unsupported filter operator");
}

nlohmann::json fieldValueJson(const FieldValue& value) {
    if (std::holds_alternative<std::nullptr_t>(value)) {
        return {{"type", "null"}};
    }
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return {{"type", "bool"}, {"value", *boolean}};
    }
    if (const auto* integer = std::get_if<int64_t>(&value)) {
        return {{"type", "int64"}, {"value", *integer}};
    }
    if (const auto* number = std::get_if<double>(&value)) {
        if (!std::isfinite(*number)) {
            throw std::runtime_error(
                "IncrementalView snapshot contains a non-finite number");
        }
        return {{"type", "double"}, {"value", *number}};
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return {{"type", "string"}, {"value", *text}};
    }
    throw std::runtime_error(
        "IncrementalView snapshot contains an unsupported field value");
}

FieldValue parseFieldValue(const nlohmann::json& value) {
    if (!value.is_object() || !value.contains("type") ||
        !value["type"].is_string()) {
        throw std::invalid_argument(
            "incremental-view field value is malformed");
    }
    const auto type = value["type"].template get<std::string>();
    if (type == "null") {
        requireObjectFields(
            value, {"type"}, "incremental-view null field value");
        return FieldValue{nullptr};
    }
    requireObjectFields(
        value, {"type", "value"}, "incremental-view field value");
    if (type == "bool" && value["value"].is_boolean()) {
        return FieldValue{value["value"].template get<bool>()};
    }
    if (type == "int64" &&
        (value["value"].is_number_integer() ||
         value["value"].is_number_unsigned())) {
        return FieldValue{value["value"].template get<int64_t>()};
    }
    if (type == "double" && value["value"].is_number()) {
        const auto number = value["value"].template get<double>();
        if (std::isfinite(number)) {
            return FieldValue{number};
        }
    }
    if (type == "string" && value["value"].is_string()) {
        return FieldValue{value["value"].template get<std::string>()};
    }
    throw std::invalid_argument(
        "incremental-view field value has an invalid type or payload");
}

nlohmann::json viewDefinitionJson(const ViewDefinition& definition) {
    if (definition.name.empty() || definition.source_collection.empty()) {
        throw std::runtime_error(
            "IncrementalView snapshot requires nonempty identity fields");
    }
    nlohmann::json aggregations = nlohmann::json::array();
    std::set<std::string> output_names;
    for (const auto& aggregation : definition.aggregations) {
        if (aggregation.output_name.empty() ||
            !output_names.insert(aggregation.output_name).second) {
            throw std::runtime_error(
                "IncrementalView snapshot requires unique nonempty aggregate names");
        }
        aggregations.push_back({
            {"output_name", aggregation.output_name},
            {"func", viewAggFuncName(aggregation.func)},
            {"source_field", aggregation.source_field}});
    }
    nlohmann::json filters = nlohmann::json::array();
    for (const auto& filter : definition.base_filters) {
        filters.push_back({
            {"field", filter.field},
            {"op", viewFilterOpName(filter.op)},
            {"value", fieldValueJson(filter.value)}});
    }
    return {
        {"name", definition.name},
        {"source_collection", definition.source_collection},
        {"dimensions", definition.dimensions},
        {"aggregations", std::move(aggregations)},
        {"base_filters", std::move(filters)},
        {"staleness_seconds", definition.staleness_seconds}};
}

ViewDefinition parseViewDefinition(const nlohmann::json& value) {
    requireObjectFields(
        value,
        {"name", "source_collection", "dimensions", "aggregations",
         "base_filters", "staleness_seconds"},
        "incremental-view definition");
    if (!value["name"].is_string() ||
        !value["source_collection"].is_string() ||
        !value["dimensions"].is_array() ||
        !value["aggregations"].is_array() ||
        !value["base_filters"].is_array() ||
        !value["staleness_seconds"].is_number_integer()) {
        throw std::invalid_argument(
            "incremental-view definition fields have invalid types");
    }

    ViewDefinition definition;
    definition.name = value["name"].template get<std::string>();
    definition.source_collection =
        value["source_collection"].template get<std::string>();
    if (definition.name.empty() || definition.source_collection.empty()) {
        throw std::invalid_argument(
            "incremental-view definition requires nonempty identity fields");
    }
    std::set<std::string> dimensions;
    for (const auto& dimension : value["dimensions"]) {
        if (!dimension.is_string()) {
            throw std::invalid_argument(
                "incremental-view dimensions must be strings");
        }
        const auto name = dimension.template get<std::string>();
        if (name.empty() || !dimensions.insert(name).second) {
            throw std::invalid_argument(
                "incremental-view dimensions must be unique and nonempty");
        }
        definition.dimensions.push_back(name);
    }
    std::set<std::string> output_names;
    for (const auto& aggregation : value["aggregations"]) {
        requireObjectFields(
            aggregation,
            {"output_name", "func", "source_field"},
            "incremental-view aggregation");
        if (!aggregation["output_name"].is_string() ||
            !aggregation["source_field"].is_string()) {
            throw std::invalid_argument(
                "incremental-view aggregation fields have invalid types");
        }
        ViewAggSpec spec;
        spec.output_name =
            aggregation["output_name"].template get<std::string>();
        spec.func = parseViewAggFunc(aggregation["func"]);
        spec.source_field =
            aggregation["source_field"].template get<std::string>();
        if (spec.output_name.empty() ||
            !output_names.insert(spec.output_name).second) {
            throw std::invalid_argument(
                "incremental-view aggregate names must be unique and nonempty");
        }
        definition.aggregations.push_back(std::move(spec));
    }
    for (const auto& filter : value["base_filters"]) {
        requireObjectFields(
            filter, {"field", "op", "value"},
            "incremental-view base filter");
        if (!filter["field"].is_string()) {
            throw std::invalid_argument(
                "incremental-view filter field must be a string");
        }
        ViewFilter parsed;
        parsed.field = filter["field"].template get<std::string>();
        parsed.op = parseViewFilterOp(filter["op"]);
        parsed.value = parseFieldValue(filter["value"]);
        definition.base_filters.push_back(std::move(parsed));
    }
    definition.staleness_seconds =
        value["staleness_seconds"].template get<int64_t>();
    return definition;
}

/**
 * @brief Apply Filter Op.
 * @param[in] field_val Input parameter.
 * @param[in] op Input parameter.
 * @param[in] filter_val Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: fieldValueToStr(), fieldValueToDouble().
 */
bool applyFilterOp(const FieldValue &field_val, ViewFilter::Op op, const FieldValue &filter_val) {
    std::string fs  = fieldValueToStr(field_val);
    std::string fvs = fieldValueToStr(filter_val);
    double fd       = fieldValueToDouble(field_val);
    double fvd      = fieldValueToDouble(filter_val);

    switch (op) {
        case ViewFilter::Op::EQ:
            return fs == fvs;
        case ViewFilter::Op::NE:
            return fs != fvs;
        case ViewFilter::Op::LT:
            return fd < fvd;
        case ViewFilter::Op::LE:
            return fd <= fvd;
        case ViewFilter::Op::GT:
            return fd > fvd;
        case ViewFilter::Op::GE:
            return fd >= fvd;
        case ViewFilter::Op::IS_NULL:
            return std::holds_alternative<std::nullptr_t>(field_val);
        case ViewFilter::Op::IS_NOT_NULL:
            return !std::holds_alternative<std::nullptr_t>(field_val);
        default: break;
    }
    return false;
}

/**
 * @brief Now Micros.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count().
 */
int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // anonymous namespace

// ============================================================================
// AggState
// ============================================================================

/**
 * @brief Add.
 * @param[in] v Input parameter.
 * @param[in] sign Input parameter.
 * @details Calls: fieldValueToDouble(), fieldValueToStr(), insert(), find(), end(), erase().
 */
void IncrementalView::AggState::add(const FieldValue &v, int sign) {
    double d      = fieldValueToDouble(v);
    std::string s = fieldValueToStr(v);

    if (sign > 0) {
        // Insert
        count++;
        sum += d;

        // MIN/MAX sorted structure
        min_max_values.insert(d);

        // COUNT_DISTINCT: reference-counted so duplicate field values
        // don't disappear prematurely on a single DELETE.
        distinct_ref_counts[s]++;

        // FIRST/LAST
        last_val = v;
        if (!has_first) {
            first_val = v;
            has_first = true;
        }

        // Welford online update
        if (count >= 1) {
            double delta = d - welford_mean;
            welford_mean += delta / static_cast<double>(count);
            double delta2 = d - welford_mean;
            welford_m2 += delta * delta2;
        }
    } else if (sign < 0 && count > 0) {
        // Remove
        count--;
        sum -= d;

        // MIN/MAX: remove one copy of d
        auto it = min_max_values.find(d);
        if (it != min_max_values.end()) {
            min_max_values.erase(it);
        }

        // COUNT_DISTINCT: decrement ref count; erase when it reaches 0
        auto rit = distinct_ref_counts.find(s);
        if (rit != distinct_ref_counts.end()) {
            if (--rit->second <= 0) {
                distinct_ref_counts.erase(rit);
            }
        }

        // Welford: Chan's update for removal (numerically stable)
        if (count > 0) {
            double old_mean = welford_mean;
            double new_mean = (welford_mean * static_cast<double>(count + 1) - d) / static_cast<double>(count);
            welford_m2 -= (d - old_mean) * (d - new_mean);
            if (welford_m2 < 0.0)
                welford_m2 = 0.0; // numerical floor
            welford_mean = new_mean;
        } else {
            welford_mean = 0.0;
            welford_m2   = 0.0;
        }
    }
}

FieldValue IncrementalView::AggState::result(ViewAggFunc func) const {
    switch (func) {
        case ViewAggFunc::COUNT:
            return static_cast<int64_t>(count);
        case ViewAggFunc::SUM:
            return sum;
        case ViewAggFunc::AVG:
            return (count > 0) ? sum / static_cast<double>(count) : 0.0;
        case ViewAggFunc::MIN:
            return min_max_values.empty() ? FieldValue{nullptr} : FieldValue{*min_max_values.begin()};
        case ViewAggFunc::MAX:
            return min_max_values.empty() ? FieldValue{nullptr} : FieldValue{*min_max_values.rbegin()};
        case ViewAggFunc::STDDEV:
            return (count >= 2) ? std::sqrt(welford_m2 / static_cast<double>(count - 1)) : 0.0;
        case ViewAggFunc::VARIANCE:
            return (count >= 2) ? welford_m2 / static_cast<double>(count - 1) : 0.0;
        case ViewAggFunc::COUNT_DISTINCT:
            return static_cast<int64_t>(distinct_ref_counts.size());
        case ViewAggFunc::FIRST:
            return has_first ? first_val : FieldValue{nullptr};
        case ViewAggFunc::LAST:
            return last_val;
        default: break;
    }
    return FieldValue{nullptr};
}

// ============================================================================
// IncrementalView
// ============================================================================

IncrementalView::IncrementalView(const ViewDefinition &def) : def_(def) {}
IncrementalView::~IncrementalView() = default;

std::string IncrementalView::snapshotState() const {
    std::shared_lock lock(rw_mutex_);
    nlohmann::json groups = nlohmann::json::array();
    for (const auto& [group_key, aggregate_map] : groups_) {
        std::vector<std::string> aggregate_names;
        aggregate_names.reserve(aggregate_map.size());
        for (const auto& [output_name, state] : aggregate_map) {
            static_cast<void>(state);
            aggregate_names.push_back(output_name);
        }
        std::sort(aggregate_names.begin(), aggregate_names.end());

        nlohmann::json aggregates = nlohmann::json::array();
        for (const auto& output_name : aggregate_names) {
            const auto& state = aggregate_map.at(output_name);
            if (!std::isfinite(state.sum) ||
                !std::isfinite(state.welford_mean) ||
                !std::isfinite(state.welford_m2)) {
                throw std::runtime_error(
                    "IncrementalView snapshot contains non-finite aggregate state");
            }
            nlohmann::json min_max_values = nlohmann::json::array();
            for (const auto number : state.min_max_values) {
                if (!std::isfinite(number)) {
                    throw std::runtime_error(
                        "IncrementalView snapshot contains a non-finite min/max value");
                }
                min_max_values.push_back(number);
            }
            nlohmann::json distinct_ref_counts = nlohmann::json::array();
            for (const auto& [field_value, count] :
                 state.distinct_ref_counts) {
                distinct_ref_counts.push_back({
                    {"value", field_value},
                    {"count", count}});
            }
            aggregates.push_back({
                {"output_name", output_name},
                {"count", static_cast<uint64_t>(state.count)},
                {"sum", state.sum},
                {"min_max_values", std::move(min_max_values)},
                {"welford_mean", state.welford_mean},
                {"welford_m2", state.welford_m2},
                {"distinct_ref_counts", std::move(distinct_ref_counts)},
                {"first_value", fieldValueJson(state.first_val)},
                {"last_value", fieldValueJson(state.last_val)},
                {"has_first", state.has_first}});
        }
        groups.push_back({
            {"key", group_key},
            {"aggregates", std::move(aggregates)}});
    }

    const nlohmann::json snapshot = {
        {"format", kIncrementalViewSnapshotFormat},
        {"version", kIncrementalViewSnapshotVersion},
        {"definition", viewDefinitionJson(def_)},
        {"groups", std::move(groups)},
        {"dirty", dirty_.load(std::memory_order_relaxed)},
        {"change_count", change_count_.load(std::memory_order_relaxed)},
        {"last_update_us", last_update_us_.load(std::memory_order_relaxed)}};
    return snapshot.dump();
}

std::unique_ptr<IncrementalView> IncrementalView::restoreState(
    std::string_view snapshot) {
    const auto parsed = parseStrictSnapshot(
        snapshot, "incremental-view snapshot");
    requireObjectFields(
        parsed,
        {"format", "version", "definition", "groups", "dirty",
         "change_count", "last_update_us"},
        "incremental-view snapshot");
    if (!parsed["format"].is_string() ||
        parsed["format"].template get<std::string>() !=
            kIncrementalViewSnapshotFormat ||
        !parsed["version"].is_number_integer() ||
        parsed["version"].template get<int>() !=
            kIncrementalViewSnapshotVersion ||
        !parsed["groups"].is_array() ||
        !parsed["dirty"].is_boolean() ||
        !parsed["change_count"].is_number_unsigned() ||
        !parsed["last_update_us"].is_number_integer()) {
        throw std::invalid_argument(
            "incremental-view snapshot header is invalid");
    }

    auto restored =
        std::make_unique<IncrementalView>(
            parseViewDefinition(parsed["definition"]));
    std::set<std::string> expected_output_names;
    for (const auto& aggregation : restored->def_.aggregations) {
        expected_output_names.insert(aggregation.output_name);
    }

    std::set<std::string> restored_group_keys;
    for (const auto& group : parsed["groups"]) {
        requireObjectFields(
            group, {"key", "aggregates"}, "incremental-view group");
        if (!group["key"].is_string() ||
            !group["aggregates"].is_array() ||
            !restored_group_keys
                 .insert(group["key"].template get<std::string>())
                 .second) {
            throw std::invalid_argument(
                "incremental-view group identity is invalid or duplicated");
        }
        auto& aggregate_map =
            restored->groups_[group["key"].template get<std::string>()];
        std::set<std::string> output_names;
        for (const auto& aggregate : group["aggregates"]) {
            requireObjectFields(
                aggregate,
                {"output_name", "count", "sum", "min_max_values",
                 "welford_mean", "welford_m2", "distinct_ref_counts",
                 "first_value", "last_value", "has_first"},
                "incremental-view aggregate");
            if (!aggregate["output_name"].is_string() ||
                !aggregate["count"].is_number_unsigned() ||
                !aggregate["sum"].is_number() ||
                !aggregate["min_max_values"].is_array() ||
                !aggregate["welford_mean"].is_number() ||
                !aggregate["welford_m2"].is_number() ||
                !aggregate["distinct_ref_counts"].is_array() ||
                !aggregate["has_first"].is_boolean()) {
                throw std::invalid_argument(
                    "incremental-view aggregate fields have invalid types");
            }

            const auto output_name =
                aggregate["output_name"].template get<std::string>();
            if (!expected_output_names.contains(output_name) ||
                !output_names.insert(output_name).second) {
                throw std::invalid_argument(
                    "incremental-view aggregate identity is invalid");
            }
            AggState state;
            const auto count =
                aggregate["count"].template get<uint64_t>();
            if (count == 0 ||
                count > static_cast<uint64_t>(
                    std::numeric_limits<int64_t>::max())) {
                throw std::invalid_argument(
                    "incremental-view aggregate count is invalid");
            }
            state.count = static_cast<int64_t>(count);
            state.sum = aggregate["sum"].template get<double>();
            state.welford_mean =
                aggregate["welford_mean"].template get<double>();
            state.welford_m2 =
                aggregate["welford_m2"].template get<double>();
            if (!std::isfinite(state.sum) ||
                !std::isfinite(state.welford_mean) ||
                !std::isfinite(state.welford_m2) ||
                state.welford_m2 < 0.0) {
                throw std::invalid_argument(
                    "incremental-view aggregate arithmetic state is invalid");
            }

            double previous = -std::numeric_limits<double>::infinity();
            for (const auto& value : aggregate["min_max_values"]) {
                if (!value.is_number()) {
                    throw std::invalid_argument(
                        "incremental-view min/max values must be numbers");
                }
                const auto number = value.template get<double>();
                if (!std::isfinite(number) || number < previous) {
                    throw std::invalid_argument(
                        "incremental-view min/max values are invalid");
                }
                state.min_max_values.insert(number);
                previous = number;
            }
            if (state.min_max_values.size() !=
                static_cast<size_t>(state.count)) {
                throw std::invalid_argument(
                    "incremental-view min/max cardinality is inconsistent");
            }

            uint64_t distinct_cardinality = 0;
            for (const auto& ref_count :
                 aggregate["distinct_ref_counts"]) {
                requireObjectFields(
                    ref_count, {"value", "count"},
                    "incremental-view distinct reference");
                if (!ref_count["value"].is_string() ||
                    !ref_count["count"].is_number_integer()) {
                    throw std::invalid_argument(
                        "incremental-view distinct reference is malformed");
                }
                const auto field_value =
                    ref_count["value"].template get<std::string>();
                const auto reference_count =
                    ref_count["count"].template get<int64_t>();
                if (reference_count <= 0 ||
                    reference_count >
                        static_cast<int64_t>(
                            std::numeric_limits<int>::max()) ||
                    static_cast<uint64_t>(reference_count) >
                        static_cast<uint64_t>(state.count) -
                            distinct_cardinality ||
                    !state.distinct_ref_counts
                         .emplace(field_value, static_cast<int>(reference_count))
                         .second) {
                    throw std::invalid_argument(
                        "incremental-view distinct reference is inconsistent");
                }
                distinct_cardinality +=
                    static_cast<uint64_t>(reference_count);
            }
            if (distinct_cardinality !=
                static_cast<uint64_t>(state.count)) {
                throw std::invalid_argument(
                    "incremental-view distinct cardinality is inconsistent");
            }
            state.first_val =
                parseFieldValue(aggregate["first_value"]);
            state.last_val =
                parseFieldValue(aggregate["last_value"]);
            state.has_first =
                aggregate["has_first"].template get<bool>();
            if (!state.has_first) {
                throw std::invalid_argument(
                    "incremental-view aggregate is missing FIRST state");
            }
            aggregate_map.emplace(
                std::move(output_name), std::move(state));
        }
        if (output_names != expected_output_names) {
            throw std::invalid_argument(
                "incremental-view group is missing aggregate outputs");
        }
    }

    const auto last_update_us =
        parsed["last_update_us"].template get<int64_t>();
    if (last_update_us < 0) {
        throw std::invalid_argument(
            "incremental-view last update time is negative");
    }
    restored->dirty_.store(
        parsed["dirty"].template get<bool>(), std::memory_order_relaxed);
    restored->change_count_.store(
        parsed["change_count"].template get<uint64_t>(),
        std::memory_order_relaxed);
    restored->last_update_us_.store(
        last_update_us, std::memory_order_relaxed);
    return restored;
}

std::string IncrementalView::makeGroupKey(const ChangeRecord::Row &row) const {
    std::ostringstream oss = {};
    for (const auto &dim : def_.dimensions) {
        auto it = row.find(dim);
        oss << (it != row.end() ? fieldValueToStr(it->second) : "") << '\0';
    }
    return oss.str();
}

std::unordered_map<std::string, std::string> IncrementalView::parseGroupKey(const GroupKey &gk) const {
    std::unordered_map<std::string, std::string> result;
    /**
     * @brief Iss.
     * @param[in] gk Input parameter.
     * @return Return value.
     */
    std::istringstream iss(gk);
    std::string token = {};
    for (const auto &dim : def_.dimensions) {
        if (std::getline(iss, token, '\0')) {
            result[dim] = token;
        }
    }
    return result;
}

bool IncrementalView::passesBaseFilters(const ChangeRecord::Row &row) const {
    for (const auto &f : def_.base_filters) {
        auto it = row.find(f.field);
        FieldValue fv{nullptr};
        if (it != row.end()) {
            fv = it->second;
        }
        if (!applyFilterOp(fv, f.op, f.value)) {
            return false;
        }
    }
    return true;
}

bool IncrementalView::passesRuntimeFilters(const std::unordered_map<std::string, std::string> &gk,
                                           const std::vector<ViewFilter> &filters) const {
    for (const auto &f : filters) {
        auto it         = gk.find(f.field);
        std::string val = (it != gk.end()) ? it->second : "";
        FieldValue fv{val};
        if (!applyFilterOp(fv, f.op, f.value)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Apply Row.
 * @param[in] row Input parameter.
 * @param[in] sign Input parameter.
 * @details Calls: makeGroupKey(), empty(), find(), end(), add().
 */
void IncrementalView::applyRow(const ChangeRecord::Row &row, int sign) {
    GroupKey gk = makeGroupKey(row);
    auto &group = groups_[gk];

    for (const auto &spec : def_.aggregations) {
        auto &state = group[spec.output_name];

        FieldValue fv{nullptr};
        if (!spec.source_field.empty()) {
            auto it = row.find(spec.source_field);
            if (it != row.end()) {
                fv = it->second;
            }
        } else {
            // COUNT(*) — use a sentinel value of 1
            fv = 1.0;
        }
        state.add(fv, sign);
    }
}

/**
 * @brief Prune Empty Group.
 * @param[in] gk Input parameter.
 * @details Calls: find(), end(), erase().
 */
void IncrementalView::pruneEmptyGroup(const GroupKey &gk) {
    auto git = groups_.find(gk);
    if (git == groups_.end()) {
        return;
    }
    for (const auto &[name, state] : git->second) {
        if (state.count > 0) {
            return;
        }
    }
    groups_.erase(git);
}

/**
 * @brief Apply Change.
 * @param[in] change Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: passesBaseFilters(), lk(), applyRow(), pruneEmptyGroup(), makeGroupKey(), store(), nowMicros().
 */
bool IncrementalView::applyChange(const ChangeRecord &change) {
    if (change.collection != def_.source_collection) {
        return false;
    }

    // Pre-compute filter results outside the write lock.
    // passesBaseFilters() only reads def_ (immutable after construction) and
    // the caller-supplied const row — no synchronisation required.
    bool before_passes = false;
    bool after_passes  = false;
    switch (change.type) {
        case ChangeType::INSERT:
            after_passes = passesBaseFilters(change.after_row);
            if (!after_passes) {
                return false;
            }
            break;
        case static_cast<ChangeType>(2):
            before_passes = passesBaseFilters(change.before_row);
            if (!before_passes) {
                return false;
            }
            break;
        case ChangeType::UPDATE:
            before_passes = passesBaseFilters(change.before_row);
            after_passes  = passesBaseFilters(change.after_row);
            if (!before_passes && !after_passes) {
                return false;
            }
            break;
        default: break;
    }

    // Only applyRow() and pruneEmptyGroup() mutate shared state and need
    // the exclusive lock.
    std::unique_lock lk(rw_mutex_);

    bool applied = false;
    switch (change.type) {
        case ChangeType::INSERT:
            applyRow(change.after_row, +1);
            applied = true;
            break;
        case static_cast<ChangeType>(2):
            applyRow(change.before_row, -1);
            pruneEmptyGroup(makeGroupKey(change.before_row));
            applied = true;
            break;
        case ChangeType::UPDATE:
            // UPDATE = DELETE before + INSERT after
            if (before_passes) {
                applyRow(change.before_row, -1);
            }
            if (after_passes) {
                applyRow(change.after_row, +1);
            }
            if (before_passes) {
                pruneEmptyGroup(makeGroupKey(change.before_row));
            }
            applied = before_passes || after_passes; // at least one is true (early-return guard above)
            break;
        default: break;
    }

    if (applied) {
        dirty_.store(true);
        last_update_us_.store(nowMicros());
        ++change_count_;
    }
    return applied;
}

/**
 * @brief Apply Changes.
 * @param[in] changes Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), passesBaseFilters(), push_back(), std::min(), lk(), applyRow(), pruneEmptyGroup().
 */
int IncrementalView::applyChanges(const std::vector<ChangeRecord> &changes) {
    static constexpr size_t kMicroBatchSize = 256;

    // Pre-compute filter results outside the write lock.
    // passesBaseFilters() only reads def_ (immutable after construction) and
    // the caller-supplied const rows — no synchronisation required.
    struct PreFiltered {
        size_t index = 0;
        bool before_passes = {};
        bool after_passes = {};
    };

    std::vector<PreFiltered> filtered = {};

    filtered.reserve(changes.size());

    for (size_t i = 0; i < changes.size(); ++i) {
        const auto &change = changes[i];
        if (change.collection != def_.source_collection) {
            continue;
        }

        bool bp = false, ap = false;
        switch (change.type) {
            case ChangeType::INSERT:
                ap = passesBaseFilters(change.after_row);
                if (!ap) {
                    continue;
                }
                break;
            case static_cast<ChangeType>(2):
                bp = passesBaseFilters(change.before_row);
                if (!bp) {
                    continue;
                }
                break;
            case ChangeType::UPDATE:
                bp = passesBaseFilters(change.before_row);
                ap = passesBaseFilters(change.after_row);
                if (!bp && !ap) {
                    continue;
                }
                break;
            default: break;
        }
        filtered.push_back({i, bp, ap});
    }

    int total_applied = 0;

    // Process pre-filtered records in micro-batches of ≤ kMicroBatchSize rows.
    // The exclusive lock is acquired and released once per micro-batch so that
    // concurrent readers (query()) can slip in between batches.
    for (size_t batch_start = 0; batch_start < filtered.size(); batch_start += kMicroBatchSize) {
        const size_t batch_end = std::min(batch_start + kMicroBatchSize, filtered.size());
        int batch_applied      = 0;

        {
            std::unique_lock lk(rw_mutex_);

            for (size_t j = batch_start; j < batch_end; ++j) {
                const auto &pf     = filtered[j];
                const auto &change = changes[pf.index];

                switch (change.type) {
                    case ChangeType::INSERT:
                        applyRow(change.after_row, +1);
                        ++batch_applied;
                        break;
                    case static_cast<ChangeType>(2):
                        applyRow(change.before_row, -1);
                        pruneEmptyGroup(makeGroupKey(change.before_row));
                        ++batch_applied;
                        break;
                    case ChangeType::UPDATE:
                        if (pf.before_passes) {
                            applyRow(change.before_row, -1);
                        }
                        if (pf.after_passes) {
                            applyRow(change.after_row, +1);
                        }
                        if (pf.before_passes) {
                            pruneEmptyGroup(makeGroupKey(change.before_row));
                        }
                        ++batch_applied;
                        break;
                    default: break;
                }
            }

            if (batch_applied > 0) {
                dirty_.store(true);
                last_update_us_.store(nowMicros());
                change_count_ += static_cast<uint64_t>(batch_applied);
            }
        } // exclusive lock released here

        total_applied += batch_applied;

        // Yield between micro-batches so concurrent readers can acquire the
        // shared lock without waiting for the entire batch to complete.
        if (filtered.size() > batch_end) {
            std::this_thread::yield();
        }
    }

    return total_applied;
}

ViewQueryResult IncrementalView::query(const std::vector<ViewFilter> &filters, int64_t limit, int64_t offset) const {
    /**
     * @brief Lk.
     * @param[in] rw_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(rw_mutex_);

    ViewQueryResult result;
    result.is_stale    = isStale();
    int64_t last_us    = last_update_us_.load();
    result.last_update = (last_us > 0) ? std::chrono::system_clock::time_point(std::chrono::microseconds(last_us))
                                       : std::chrono::system_clock::time_point{};

    int64_t row_idx = 0;
    for (const auto &[gk, agg_map] : groups_) {
        auto group_dims = parseGroupKey(gk);

        // Apply runtime dimension filters
        if (!passesRuntimeFilters(group_dims, filters)) {
            continue;
        }

        ++result.total_rows;

        // Pagination
        if (offset > 0 && row_idx < offset) {
            ++row_idx;
            continue;
        }
        if (limit > 0 && static_cast<int64_t>(result.rows.size()) >= limit) {
            continue;
        }

        ViewRow row;
        row.group_key = group_dims;
        for (const auto &spec : def_.aggregations) {
            auto it = agg_map.find(spec.output_name);
            if (it != agg_map.end()) {
                row.values[spec.output_name] = it->second.result(spec.func);
            }
        }
        result.rows.push_back(std::move(row));
        ++row_idx;
    }

    return result;
}

/**
 * @brief Clear.
 * @details Calls: lk(), store().
 */
void IncrementalView::clear() {
    std::unique_lock lk(rw_mutex_);
    groups_.clear();
    dirty_.store(false);
    last_update_us_.store(0);
}

int64_t IncrementalView::groupCount() const {
    /**
     * @brief Lk.
     * @param[in] rw_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(rw_mutex_);
    return static_cast<int64_t>(groups_.size());
}

bool IncrementalView::isStale() const {
    if (def_.staleness_seconds <= 0) {
        return false;
    }
    int64_t last_us = last_update_us_.load();
    if (last_us == 0) {
        return true; // never updated
    }
    int64_t now_us = nowMicros();
    int64_t age_s  = (now_us - last_us) / 1'000'000LL;
    return age_s > def_.staleness_seconds;
}

std::chrono::system_clock::time_point IncrementalView::lastUpdateTime() const {
    int64_t us = last_update_us_.load();
    if (us <= 0) {
        return {};
    }
    return std::chrono::system_clock::time_point(std::chrono::microseconds(us));
}

// ============================================================================
// IncrementalViewManager
// ============================================================================

IncrementalViewManager::IncrementalViewManager()  = default;
IncrementalViewManager::~IncrementalViewManager() = default;

std::string IncrementalViewManager::snapshotState() const {
    std::unique_lock lock(views_mutex_);
    std::vector<std::string> names;
    names.reserve(views_.size());
    for (const auto& [name, view] : views_) {
        static_cast<void>(view);
        names.push_back(name);
    }
    std::sort(names.begin(), names.end());

    nlohmann::json views = nlohmann::json::array();
    for (const auto& name : names) {
        views.push_back({
            {"name", name},
            {"snapshot", views_.at(name)->snapshotState()}});
    }
    const nlohmann::json snapshot = {
        {"format", "themis.analytics.incremental-view-manager"},
        {"version", kIncrementalViewSnapshotVersion},
        {"views", std::move(views)},
        {"total_changes", total_changes_.load(
            std::memory_order_relaxed)}};
    return snapshot.dump();
}

void IncrementalViewManager::restoreState(std::string_view snapshot) {
    const auto parsed = parseStrictSnapshot(
        snapshot, "incremental-view manager snapshot");
    requireObjectFields(
        parsed,
        {"format", "version", "views", "total_changes"},
        "incremental-view manager snapshot");
    if (!parsed["format"].is_string() ||
        parsed["format"].template get<std::string>() !=
            "themis.analytics.incremental-view-manager" ||
        !parsed["version"].is_number_integer() ||
        parsed["version"].template get<int>() !=
            kIncrementalViewSnapshotVersion ||
        !parsed["views"].is_array() ||
        !parsed["total_changes"].is_number_unsigned()) {
        throw std::invalid_argument(
            "incremental-view manager snapshot header is invalid");
    }

    std::unordered_map<std::string, std::shared_ptr<IncrementalView>>
        restored_views;
    restored_views.reserve(parsed["views"].size());
    for (const auto& entry : parsed["views"]) {
        requireObjectFields(
            entry, {"name", "snapshot"},
            "incremental-view manager entry");
        if (!entry["name"].is_string() || !entry["snapshot"].is_string()) {
            throw std::invalid_argument(
                "incremental-view manager entry has invalid types");
        }
        const auto name = entry["name"].template get<std::string>();
        auto view = IncrementalView::restoreState(
            entry["snapshot"].template get_ref<const std::string&>());
        if (name.empty() || view->definition().name != name ||
            !restored_views.emplace(name, std::move(view)).second) {
            throw std::invalid_argument(
                "incremental-view manager entry identity is inconsistent");
        }
    }

    std::unique_lock lock(views_mutex_);
    views_.swap(restored_views);
    total_changes_.store(
        parsed["total_changes"].template get<uint64_t>(),
        std::memory_order_relaxed);
}

/**
 * @brief Create View.
 * @param[in] def Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lk(), count(), THEMIS_WARN(), THEMIS_INFO().
 */
bool IncrementalViewManager::createView(const ViewDefinition &def) {
    std::unique_lock lk(views_mutex_);
    if (views_.count(def.name)) {
        THEMIS_WARN("IncrementalViewManager: view '{}' already exists", def.name);
        return false;
    }
    views_[def.name] = std::make_shared<IncrementalView>(def);
    THEMIS_INFO("IncrementalViewManager: created view '{}'", def.name);
    return true;
}

/**
 * @brief Drop View.
 * @param[in] name Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lk(), count(), erase(), THEMIS_INFO().
 */
bool IncrementalViewManager::dropView(const std::string &name) {
    std::unique_lock lk(views_mutex_);
    if (!views_.count(name)) {
        return false;
    }
    views_.erase(name);
    THEMIS_INFO("IncrementalViewManager: dropped view '{}'", name);
    return true;
}

bool IncrementalViewManager::hasView(const std::string &name) const {
    /**
     * @brief Lk.
     * @param[in] views_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(views_mutex_);
    return views_.count(name) > 0;
}

std::shared_ptr<IncrementalView> IncrementalViewManager::getView(const std::string &name) const {
    /**
     * @brief Lk.
     * @param[in] views_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(views_mutex_);
    auto it = views_.find(name);
    return (it != views_.end()) ? it->second : nullptr;
}

std::vector<std::string> IncrementalViewManager::listViews() const {
    /**
     * @brief Lk.
     * @param[in] views_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(views_mutex_);
    std::vector<std::string> names = {};

    names.reserve(views_.size());
    for (const auto &[n, _] : views_) {
        names.push_back(n);
    }
    return names;
}

/**
 * @brief Apply Change.
 * @param[in] change Input parameter.
 * @details Calls: lk().
 */
void IncrementalViewManager::applyChange(const ChangeRecord &change) {
    std::shared_lock lk(views_mutex_);
    uint64_t applied = 0;
    for (const auto &[name, view] : views_) {
        if (view->applyChange(change)) {
            ++applied;
        }
    }
    total_changes_ += applied;
}

/**
 * @brief Apply Changes.
 * @param[in] changes Input parameter.
 * @details Calls: lk().
 */
void IncrementalViewManager::applyChanges(const std::vector<ChangeRecord> &changes) {
    std::shared_lock lk(views_mutex_);
    uint64_t applied = 0;
    for (const auto &[name, view] : views_) {
        applied += static_cast<uint64_t>(view->applyChanges(changes));
    }
    total_changes_ += applied;
}

ViewQueryResult IncrementalViewManager::query(const std::string &view_name, const std::vector<ViewFilter> &filters,
                                              int64_t limit, int64_t offset) const {
    /**
     * @brief Lk.
     * @param[in] views_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock lk(views_mutex_);
    auto it = views_.find(view_name);
    if (it == views_.end()) {
        THEMIS_WARN("IncrementalViewManager: view '{}' not found", view_name);
        return {};
    }
    return it->second->query(filters, limit, offset);
}

} // namespace analytics
} // namespace themisdb

