/**
 * @file aql_runner.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "query/aql_runner.h"
#include <stdexcept>
#include "query/query_compiler.h"
#include "query/query_plan_visualizer.h"
#include "query/runtime_reoptimizer.h"
#include "query/mutation_transaction.h"
#include "storage/base_entity.h"
#include "analytics/nlp_text_analyzer.h"
#include "security/row_level_security.h"
#include "security/access_control_manager.h"
#include "geo/spatial_join.h"
#include "utils/geo/ewkb.h"
#include "utils/logger.h"
#include <chrono>
#include <unordered_set>
#include <fmt/format.h>

namespace themis {

/**
 * @brief Get Jit Compiler.
 * @return Return value.
 * @details Implements getJitCompiler without additional internal calls.
 */
static query::QueryCompiler& getJitCompiler() {
    static query::QueryCompiler compiler;
    return compiler;
}

// Thread-local pointer to the QueryEngine currently executing on this thread.
// Updated at the start of each executeAql() call so that the stored ExecuteFn
// in the static QueryCompiler always operates on the correct engine instance.
static thread_local query::QueryEngine* tl_jit_engine = nullptr;
static thread_local const query::RequestContext* tl_jit_request = nullptr;
static thread_local query::StopReason* tl_jit_stop_reason = nullptr;
static thread_local const query::QueryEngine::AqlDispatchOptions*
    tl_jit_dispatch = nullptr;

/**
 * @brief Get Nlp Analyzer.
 * @return Return value.
 * @details Implements getNlpAnalyzer without additional internal calls.
 */
static themis::analytics::NlpTextAnalyzer& getNlpAnalyzer() {
    static themis::analytics::NlpTextAnalyzer instance;
    return instance;
}

/**
 * @brief Get Reoptimizer.
 * @return Return value.
 * @details Implements getReoptimizer without additional internal calls.
 */
static RuntimeReoptimizer& getReoptimizer() {
    static RuntimeReoptimizer instance;
    return instance;
}

static Result<std::vector<std::pair<std::string, geo::GeometryInfo>>>
collectGeometries(query::QueryEngine& engine,
                  const std::string& collection,
                  const std::string& field,
                  const query::RequestContext* request = nullptr,
                  query::StopReason* stop_reason = nullptr)
{
    query::StopReason local_stop_reason = query::StopReason::None;
    auto* effective_stop_reason = stop_reason ? stop_reason : &local_stop_reason;
    *effective_stop_reason = query::StopReason::None;

    ConjunctiveQuery scan_q;
    scan_q.table = collection;
    auto ents = request
        ? engine.executeAndEntitiesWithFallback(
              scan_q, false, *request, effective_stop_reason)
        : engine.executeAndEntitiesWithFallback(scan_q, false);
    if (!ents) {
        return Err<std::vector<std::pair<std::string, geo::GeometryInfo>>>(
            ents.error().code(), ents.error().context());
    }
    std::vector<std::pair<std::string, geo::GeometryInfo>> out;
    out.reserve(ents.value().size());
    std::size_t skipped = 0;
    for (std::size_t i = 0; i < ents->size(); ++i) {
        if (request && (i & 63U) == 0U) {
            const auto reason = request->stopReason();
            if (reason != query::StopReason::None) {
                *effective_stop_reason = reason;
                return Err<std::vector<std::pair<std::string, geo::GeometryInfo>>>(
                    reason == query::StopReason::Cancelled
                        ? errors::ErrorCode::ERR_QUERY_CANCELLED
                        : errors::ErrorCode::ERR_QUERY_TIMEOUT,
                    reason == query::StopReason::Cancelled
                        ? "Geometry collection cancelled"
                        : "Geometry collection deadline exceeded");
            }
        }
        const auto& e = (*ents)[i];
        try {
            nlohmann::json doc = nlohmann::json::parse(e.toJson());
            if (!doc.contains(field)) { ++skipped; continue; }
            const auto& fv = doc[field];
            geo::GeometryInfo geom;
            if (fv.is_string()) {
                geom = geo::EWKBParser::parseGeoJSON(fv.get<std::string>());
            } else if (fv.is_object()) {
                geom = geo::EWKBParser::parseGeoJSON(fv.dump());
            } else {
                ++skipped;
                continue;
            }
            out.emplace_back(e.getPrimaryKey(), std::move(geom));
        } catch (...) {
            THEMIS_WARN("aql_runner::getReoptimizer: unhandled exception caught");
            return Err<std::vector<std::pair<std::string, geo::GeometryInfo>>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "Cannot parse geometry for primary key '" + e.getPrimaryKey() + "'");
        }
    }
    if (request) {
        const auto reason = request->stopReason();
        if (reason != query::StopReason::None) {
            *effective_stop_reason = reason;
            return Err<std::vector<std::pair<std::string, geo::GeometryInfo>>>(
                reason == query::StopReason::Cancelled
                    ? errors::ErrorCode::ERR_QUERY_CANCELLED
                    : errors::ErrorCode::ERR_QUERY_TIMEOUT,
                reason == query::StopReason::Cancelled
                    ? "Geometry collection cancelled"
                    : "Geometry collection deadline exceeded");
        }
    }
    if (skipped > 0) {
        THEMIS_DEBUG("spatial_join collectGeometries: skipped {} document(s) in "
                     "collection '{}' with missing/unparseable field '{}'",
                     skipped, collection, field);
    }
    return Ok(std::move(out));
}

/**
 * @brief Entity To Result Row.
 * @param[in] entity Input parameter.
 * @return Return value.
 * @details Calls: nlohmann::json::parse(), toJson(), contains(), getPrimaryKey().
 */
static nlohmann::json entityToResultRow(const BaseEntity& entity) {
    nlohmann::json row = nlohmann::json::parse(entity.toJson());
    if (!row.contains("pk")) {
        row["pk"] = entity.getPrimaryKey();
    }
    if (!row.contains("_key")) {
        row["_key"] = entity.getPrimaryKey();
    }
    return row;
}

static Result<nlohmann::json> finalizeAqlDispatchResult(
    Result<nlohmann::json> result,
    const query::RequestContext* request,
    const query::QueryEngine::AqlDispatchOptions& dispatch)
{
    if (!result) {
        return result;
    }
    if (request) {
        const auto reason = request->stopReason();
        if (reason != query::StopReason::None) {
            return Err<nlohmann::json>(
                reason == query::StopReason::Cancelled
                    ? errors::ErrorCode::ERR_QUERY_CANCELLED
                    : errors::ErrorCode::ERR_QUERY_TIMEOUT,
                reason == query::StopReason::Cancelled
                    ? "AQL request cancelled"
                    : "AQL request deadline exceeded");
        }
    }

    auto& doc = *result;
    const auto limit_result =
        query::QueryEngine::validateAqlResultLimits(doc, dispatch.limits);
    if (!limit_result) {
        return Err<nlohmann::json>(
            limit_result.error().code(), limit_result.error().context());
    }

    if (doc.is_object() && !doc.contains("terminal_outcome")) {
        doc["terminal_outcome"] = "exhausted_complete";
        doc["truncated"] = false;
    }
    return result;
}

/**
 * @brief Execute Aql.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 * @details Calls: getNlpAnalyzer(), normalizeQuery(), estimateQueryComplexity(), extractQueryHints(), suggestIndexes(), getReoptimizer(), RuntimeReoptimizer::computeQueryHash(), beginExecutionGuard().
 */
static Result<nlohmann::json> executeAqlImpl(
    const std::string& aql,
    query::QueryEngine& engine,
    const query::RequestContext* request,
    query::StopReason* stop_reason)
{
    const auto dispatch = engine.aqlDispatchOptions();
    query::StopReason local_stop_reason = query::StopReason::None;
    auto* effective_stop_reason = stop_reason ? stop_reason : &local_stop_reason;
    *effective_stop_reason = query::StopReason::None;
    const auto shouldStop = [&]() {
        if (!request) {
            return false;
        }
        const auto reason = request->stopReason();
        if (reason == query::StopReason::None) {
            return false;
        }
        *effective_stop_reason = reason;
        return true;
    };
    const auto stopped = [&]() {
        auto reason = *effective_stop_reason;
        if (reason == query::StopReason::None && request) {
            reason = request->stopReason();
            *effective_stop_reason = reason;
        }
        if (reason == query::StopReason::Cancelled) {
            return Err<nlohmann::json>(
                errors::ErrorCode::ERR_QUERY_CANCELLED,
                "AQL request cancelled");
        }
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_TIMEOUT,
            "AQL request deadline exceeded");
    };
    if (shouldStop()) {
        return stopped();
    }

    // NLP Pre-processing (PR #317 Integration Phase 1)
    // This provides query analysis for optimization and caching
    auto& nlp = getNlpAnalyzer();
    std::string normalized_query = nlp.normalizeQuery(aql);
    [[maybe_unused]] double query_complexity = nlp.estimateQueryComplexity(aql);
    auto query_hints = nlp.extractQueryHints(aql);
    auto suggested_indexes = nlp.suggestIndexes(aql);
    if (shouldStop()) {
        return stopped();
    }

    // Adaptive re-optimization: compute query hash and start tracking
    auto& reoptimizer = getReoptimizer();
    std::string query_hash = RuntimeReoptimizer::computeQueryHash(normalized_query);
    auto reopt_guard = reoptimizer.beginExecutionGuard(query_hash, 0);
    
    // Parse AQL query
    query::AQLParser parser;
    auto parseResult = parser.parse(aql);
    if (!parseResult) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            parseResult.error().message()
        );
    }
    if (shouldStop()) {
        return stopped();
    }
    
    // Translate to internal query representation
    auto query_ptr = parseResult.value();
    auto tr = AQLTranslator::translate(query_ptr);
    if (!tr.success) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            tr.error_message
        );
    }
    if (shouldStop()) {
        return stopped();
    }

    const bool simple_variable_return =
        query_ptr && query_ptr->for_nodes.size() == 1 &&
        query_ptr->return_node && query_ptr->return_node->expression &&
        query_ptr->return_node->expression->getType() ==
            query::ASTNodeType::Variable;
    const bool simple_variable_name =
        simple_variable_return &&
        std::static_pointer_cast<query::VariableExpr>(
            query_ptr->return_node->expression)->name ==
            query_ptr->for_nodes.front().variable;
    if (tr.conjunctive_query.table != "" &&
        (!simple_variable_name || query_ptr->sort || query_ptr->limit)) {
        query::StopReason semantic_stop = query::StopReason::None;
        auto rows = request
            ? engine.executeJoin(
                  query_ptr->for_nodes, query_ptr->filters,
                  query_ptr->let_nodes, query_ptr->return_node,
                  query_ptr->sort,
                  dispatch.ignore_aql_limit
                      ? std::shared_ptr<query::LimitNode>{}
                      : query_ptr->limit,
                  *request,
                  &semantic_stop, nullptr, dispatch.automl_predictor)
            : engine.executeJoin(
                  query_ptr->for_nodes, query_ptr->filters,
                  query_ptr->let_nodes, query_ptr->return_node,
                  query_ptr->sort,
                  dispatch.ignore_aql_limit
                      ? std::shared_ptr<query::LimitNode>{}
                      : query_ptr->limit,
                  nullptr,
                  nullptr, nullptr, dispatch.automl_predictor);
        if (semantic_stop != query::StopReason::None) {
            *effective_stop_reason = semantic_stop;
            return stopped();
        }
        if (!rows) {
            return Err<nlohmann::json>(
                rows.error().code(), rows.error().context());
        }
        return Ok(nlohmann::json{
            {"type", "and"}, {"results", *rows}});
    }

    // Q2: Structured audit event — federation request dispatch telemetry
    // Determine which query type is being dispatched and log it for cross-cluster traceability.
    {
        const char* request_type = "conjunctive";
        int shard_count = 1;
        if      (tr.vector_geo.has_value())   { request_type = "vector_geo";    }
        else if (tr.content_geo.has_value())  { request_type = "content_geo";   }
        else if (tr.disjunctive.has_value())  { request_type = "or_disjunctive";
            shard_count = static_cast<int>(tr.disjunctive->disjuncts.size());   }
        else if (tr.traversal.has_value())    { request_type = "graph_traversal"; }
        else if (tr.join.has_value())         { request_type = "join";           }
        else if (tr.spatial_join.has_value()) { request_type = "spatial_join";   }
        THEMIS_INFO("[audit] {{\"event\":\"federation_dispatch\","
                    "\"request_type\":\"{}\",\"shard_count\":{},"
                    "\"query_hash\":\"{}\"}}",
                    request_type, shard_count, query_hash);
    }
    
    // Vector+Geo hybrid dispatch
    if (tr.vector_geo.has_value()) {
        auto result = request
            ? engine.executeVectorGeoQuery(*tr.vector_geo, *request)
            : engine.executeVectorGeoQuery(*tr.vector_geo);
        if (shouldStop()) {
            return stopped();
        }
        if (!result) {
            return Err<nlohmann::json>(
                result.error().code(), result.error().message());
        }
        auto res = *result;
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& r : res) {
            arr.push_back({
                {"pk", r.pk},
                {"distance", r.vector_distance},
                {"entity", r.entity}
            });
        }
        reopt_guard.finish(res.size());
        return Ok(nlohmann::json({{"type","vector_geo"},{"results", arr}}));
    }
    // Content+Geo hybrid dispatch (FULLTEXT + PROXIMITY)
    if (tr.content_geo.has_value()) {
        auto result = request
            ? engine.executeContentGeoQuery(*tr.content_geo, *request)
            : engine.executeContentGeoQuery(*tr.content_geo);
        if (shouldStop()) {
            return stopped();
        }
        if (!result) {
            return Err<nlohmann::json>(
                result.error().code(),
                result.error().message()
            );
        }
        auto res = *result;
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& r : res) {
            nlohmann::json row = {
                {"pk", r.pk},
                {"bm25", r.bm25_score},
                {"entity", r.entity}
            };
            if (r.geo_distance.has_value()) {
              row["geo_distance"] = *r.geo_distance;
            }
            arr.push_back(std::move(row));
        }
        reopt_guard.finish(res.size());
        return Ok(nlohmann::json::object({{"type","content_geo"},{"results", arr}}));
    }

    // Disjunctive OR query
    if (tr.disjunctive.has_value()) {
        query::StopReason or_stop = query::StopReason::None;
        Result<std::vector<BaseEntity>> result =
            Err<std::vector<BaseEntity>>(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "OR dispatch did not run");
        if (!dispatch.allow_full_scan) {
            std::vector<BaseEntity> merged;
            std::unordered_set<std::string> keys;
            bool or_failed = false;
            for (const auto& disjunct : tr.disjunctive->disjuncts) {
                query::StopReason disjunct_stop = query::StopReason::None;
                auto branch = engine.executeAndEntitiesAql(
                    disjunct, dispatch.optimize, false,
                    request ? *request : query::RequestContext{},
                    request ? &disjunct_stop : nullptr);
                if (disjunct_stop != query::StopReason::None) {
                    or_stop = disjunct_stop;
                    break;
                }
                if (!branch) {
                    result = Err<std::vector<BaseEntity>>(
                        branch.error().code(), branch.error().context());
                    or_failed = true;
                    break;
                }
                for (auto& entity : *branch) {
                    if (keys.insert(entity.getPrimaryKey()).second) {
                        merged.emplace_back(std::move(entity));
                    }
                }
            }
            if (!or_failed && or_stop == query::StopReason::None) {
                std::sort(merged.begin(), merged.end(),
                    [](const BaseEntity& left, const BaseEntity& right) {
                        return left.getPrimaryKey() < right.getPrimaryKey();
                    });
                result = Ok(std::move(merged));
            }
        } else {
            result = request
                ? engine.executeOrEntitiesWithFallback(
                      *tr.disjunctive, dispatch.optimize, *request, &or_stop)
                : engine.executeOrEntitiesWithFallback(
                      *tr.disjunctive, dispatch.optimize);
        }
        if (or_stop != query::StopReason::None) {
            *effective_stop_reason = or_stop;
            return stopped();
        }
        if (shouldStop()) {
            return stopped();
        }
        if (!result) {
            return Err<nlohmann::json>(
                result.error().code(),
                result.error().message()
            );
        }
        auto ents = std::move(*result);
        nlohmann::json arr = nlohmann::json::array();
        for (auto& e : ents) {
            arr.push_back(entityToResultRow(e));
        }
        reopt_guard.finish(ents.size());
        return Ok(nlohmann::json({{"type","or"},{"results", arr}}));
    }

    // Traversal / Shortest Path dispatch
    if (tr.traversal.has_value()) {
        const auto &tv = *tr.traversal;
        if (tv.shortestPath) {
            RecursivePathQuery rq; rq.start_node = tv.startVertex; rq.end_node = tv.endVertex; rq.graph_id = tv.graphName; rq.max_depth = tv.maxDepth; rq.edge_type = tv.edgeType;
            auto result = engine.executeRecursivePathQuery(rq);
            if (shouldStop()) {
                return stopped();
            }
            if (!result) {
                return Err<nlohmann::json>(
                    result.error().code(),
                    result.error().message()
                );
            }
            auto paths = std::move(*result);
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& p : paths) {
              arr.push_back(p);
            }
            reopt_guard.finish(paths.size());
            return Ok(nlohmann::json({{"type","shortest_path"},{"paths", arr}}));
        }
        
        // General traversal (non-shortest path)
        // Convert TraversalQuery::Direction to TraversalDirection
        TraversalDirection dir;
        switch (tv.direction) {
            case AQLTranslator::TranslationResult::TraversalQuery::Direction::Outbound:
                dir = TraversalDirection::OUTBOUND;
                break;
            case AQLTranslator::TranslationResult::TraversalQuery::Direction::Inbound:
                dir = TraversalDirection::INBOUND;
                break;
            case AQLTranslator::TranslationResult::TraversalQuery::Direction::Any:
                dir = TraversalDirection::ANY;
                break;
            default:
                dir = TraversalDirection::OUTBOUND;
                break;
        }
        
        auto result = engine.executeGeneralTraversal(
            tv.startVertex,
            tv.minDepth,
            tv.maxDepth,
            dir,
            tv.graphName.empty() ? "default" : tv.graphName,
            tv.edgeType
        );
        if (shouldStop()) {
            return stopped();
        }
        
        if (!result) {
            return Err<nlohmann::json>(
                result.error().code(),
                result.error().message()
            );
        }
        
        auto results = std::move(*result);
        
        // Format results as JSON array
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& r : results) {
            nlohmann::json item;
            item["vertex"] = r.vertex_pk;
            item["depth"] = r.depth;
            item["path"] = r.path;
            item["edges"] = r.edges;
            item["data"] = r.vertex_data;
            arr.push_back(std::move(item));
        }
        
        reopt_guard.finish(results.size());
        return Ok(nlohmann::json({{"type","traversal"},{"results", arr}}));
    }

    // Spatial JOIN query: FOR a IN colA FOR b IN colB FILTER GEO_DISTANCE(a.f, b.f) <= threshold
    if (tr.spatial_join.has_value()) {
        const auto& sj = *tr.spatial_join;

        auto outer_geoms = collectGeometries(
            engine, sj.outer_collection, sj.outer_field, request,
            effective_stop_reason);
        if (!outer_geoms) {
            return Err<nlohmann::json>(
                outer_geoms.error().code(), outer_geoms.error().context());
        }
        if (shouldStop() ||
            *effective_stop_reason != query::StopReason::None) {
            return stopped();
        }
        auto inner_geoms = collectGeometries(
            engine, sj.inner_collection, sj.inner_field, request,
            effective_stop_reason);
        if (!inner_geoms) {
            return Err<nlohmann::json>(
                inner_geoms.error().code(), inner_geoms.error().context());
        }
        if (shouldStop() ||
            *effective_stop_reason != query::StopReason::None) {
            return stopped();
        }

        geo::SpatialJoinConfig cfg;
        cfg.max_pairs = sj.max_pairs;

        geo::SpatialJoinIterator it(*outer_geoms, *inner_geoms, sj.threshold_m, cfg);

        nlohmann::json arr = nlohmann::json::array();
        while (true) {
            const bool advanced = request
                ? it.advance(*request, *effective_stop_reason)
                : it.advance();
            if (*effective_stop_reason != query::StopReason::None ||
                shouldStop()) {
                return stopped();
            }
            if (!advanced) {
                break;
            }
            const auto& p = it.current();
            arr.push_back({
                {sj.outer_var, p.key_a},
                {sj.inner_var, p.key_b},
                {"distance_m", p.distance_m}
            });
        }

        reopt_guard.finish(arr.size());
        return Ok(nlohmann::json({{"type", "spatial_join"}, {"results", arr}}));
    }

    // Join query
    if (tr.join.has_value()) {
        auto& j = *tr.join;
        query::StopReason join_stop = query::StopReason::None;
        if (j.collect) {
            if (j.for_nodes.size() != 1) {
                return Err<nlohmann::json>(
                    errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
                    "COLLECT currently requires one FOR collection");
            }
            auto rows = request
                ? engine.executeGroupBy(
                    j.for_nodes.front(), j.collect, j.filters,
                    j.return_node, request, &join_stop)
                : engine.executeGroupBy(
                    j.for_nodes.front(), j.collect, j.filters,
                    j.return_node);
            if (join_stop != query::StopReason::None) {
                *effective_stop_reason = join_stop;
                return stopped();
            }
            if (!rows) {
                return Err<nlohmann::json>(
                    rows.error().code(), rows.error().context());
            }
            return Ok(nlohmann::json{
                {"type", "collect"}, {"results", std::move(*rows)}});
        }
        auto result = request
            ? engine.executeJoin(j.for_nodes, j.filters, j.let_nodes, j.return_node,
                                j.sort,
                                dispatch.ignore_aql_limit
                                    ? std::shared_ptr<query::LimitNode>{}
                                    : j.limit,
                                *request, &join_stop, nullptr,
                                dispatch.automl_predictor)
            : engine.executeJoin(j.for_nodes, j.filters, j.let_nodes, j.return_node,
                                j.sort,
                                dispatch.ignore_aql_limit
                                    ? std::shared_ptr<query::LimitNode>{}
                                    : j.limit,
                                nullptr, nullptr, nullptr,
                                dispatch.automl_predictor);
        if (join_stop != query::StopReason::None) {
            *effective_stop_reason = join_stop;
            return stopped();
        }
        if (shouldStop()) {
            return stopped();
        }
        if (!result) {
            return Err<nlohmann::json>(
                result.error().code(),
                result.error().message()
            );
        }
        auto rows = std::move(*result);
        size_t row_count = rows.size();
        reopt_guard.finish(row_count);
        return Ok(nlohmann::json({{"type","join"},{"results", rows}}));
    }

    // Conjunctive (default) query — dispatch through the JIT hot-path compiler
    // (v1.8.0).  The interpreter ExecuteFn captures the translated query text and
    // accesses the current engine via the thread-local tl_jit_engine pointer,
    // which is refreshed at the top of each executeAql() call so the stored
    // executor always operates on the correct engine.  Once call_count reaches
    // Config::hot_threshold the QueryCompiler promotes to the compiled (hot)
    // specialisation for lower-overhead repeated execution of the same query.
    tl_jit_engine = &engine;
    auto& jit = getJitCompiler();

    query::QueryCompiler::ExecuteFn exec_fn =
        [conj_query = tr.conjunctive_query](
            const std::string& /*q*/,
            const query::QueryParams& /*params*/)
        -> Result<query::QueryResult> {
            query::StopReason local_stop = query::StopReason::None;
            auto* stop = tl_jit_stop_reason ? tl_jit_stop_reason : &local_stop;
            const auto active_dispatch = tl_jit_dispatch
                ? *tl_jit_dispatch
                : tl_jit_engine->aqlDispatchOptions();
            Result<std::vector<BaseEntity>> res =
                Err<std::vector<BaseEntity>>(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    "AQL execution dispatch did not run");
            if (tl_jit_request) {
                res = tl_jit_engine->executeAndEntitiesAql(
                    conj_query, active_dispatch.optimize,
                    active_dispatch.allow_full_scan,
                    *tl_jit_request, stop);
            } else if (active_dispatch.allow_full_scan) {
                res = tl_jit_engine->executeAndEntitiesWithFallback(
                    conj_query, active_dispatch.optimize);
            } else {
                res = tl_jit_engine->executeAndEntities(conj_query);
            }
            if (!res) {
                return Err<query::QueryResult>(
                    res.error().code(), res.error().message());
            }
            query::QueryResult qr;
            qr.rows.reserve(res.value().size());
            for (auto& e : *res) {
                try {
                    auto row = entityToResultRow(e);
                    const auto row_bytes = row.dump().size();
                    qr.bytes_examined += row_bytes;
                    qr.bytes_returned += row_bytes;
                    qr.rows.push_back(std::move(row));
                } catch (const std::exception& ex) {
                    return Err<query::QueryResult>(
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "Cannot serialize result for primary key '" +
                            e.getPrimaryKey() + "': " + ex.what());
                }
            }
            qr.rows_examined = qr.rows.size();
            qr.terminal_outcome = qr.truncated
                ? query::TerminalOutcome::TruncatedByCap
                : query::TerminalOutcome::ExhaustedComplete;
            return Ok(std::move(qr));
        };

    tl_jit_request = request;
    tl_jit_stop_reason = stop_reason;
    tl_jit_dispatch = &dispatch;
    struct JitThreadStateReset {
        ~JitThreadStateReset() {
            tl_jit_request = nullptr;
            tl_jit_stop_reason = nullptr;
            tl_jit_dispatch = nullptr;
        }
    } jit_thread_state_reset;
    auto compiled = jit.compile(aql, {}, exec_fn);
    auto jit_result = jit.execute(compiled, {});
    if (!jit_result) {
        if (request && *effective_stop_reason != query::StopReason::None) {
            return stopped();
        }
        return Err<nlohmann::json>(
            jit_result.error().code(), jit_result.error().message());
    }

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& row : jit_result.value().rows) {
      arr.push_back(row);
    }
    reopt_guard.finish(jit_result.value().rows.size());
    // Q2: Structured audit — federated result merge (conjunctive path)
    THEMIS_INFO("[audit] {{\"event\":\"federation_result_merge\","
                "\"result_count\":{},\"truncated\":{},"
                "\"query_hash\":\"{}\"}}",
                (*jit_result).rows.size(), (*jit_result).truncated, query_hash);
    return Ok(nlohmann::json({
        {"type","and"},
        {"results", arr},
        {"terminal_outcome",
         query::terminalOutcomeName((*jit_result).terminal_outcome)},
        {"truncated", (*jit_result).truncated}}));
}

Result<nlohmann::json> executeAql(
    const std::string& aql,
    query::QueryEngine& engine)
{
    const query::RequestContext request;
    return executeAql(aql, engine, request);
}

Result<nlohmann::json> executeAql(
    const std::string& aql,
    query::QueryEngine& engine,
    const query::RequestContext& request,
    query::StopReason* stop_reason)
{
    try {
        return finalizeAqlDispatchResult(
            executeAqlImpl(aql, engine, &request, stop_reason), &request,
            engine.aqlDispatchOptions());
    } catch (const nlohmann::json::exception& ex) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            std::string("AQL result serialization failed: ") + ex.what());
    }
}

// ── Explain helpers ───────────────────────────────────────────────────────────

namespace {

/**
 * @brief Build Graph Traversal Plan Node.
 * @param[in] tv Input parameter.
 * @return Return value.
 */
query::QueryPlanNode buildGraphTraversalPlanNode(
    const AQLTranslator::TranslationResult::TraversalQuery& tv)
{
    using TQ = AQLTranslator::TranslationResult::TraversalQuery;

    // Direction label
    std::string dir_name = {};
    switch (tv.direction) {
        case TQ::Direction::Outbound: dir_name = "OUTBOUND"; break;
        case TQ::Direction::Inbound:  dir_name = "INBOUND";  break;
        case TQ::Direction::Any:      dir_name = "ANY";       break;
    }

    // Algorithm selection (mirrors GraphQueryOptimizer::selectAlgorithm)
    const int depth = tv.maxDepth > 0 ? tv.maxDepth : 1;
    std::string algo_name = {};
    if (tv.shortestPath) {
        algo_name = (depth > 5) ? "Bidirectional" : "BFS";
    } else {
        algo_name = "BFS";
    }

    // Static cost estimate: branching_factor^depth (default branching = 4)
    constexpr double kBranchingFactor = 4.0;
    double est_nodes = 1.0;
    for (int d = 0; d < depth; ++d) {
      est_nodes *= kBranchingFactor;
    }
    double est_cost = est_nodes;

    query::QueryPlanNode node;
    node.type             = query::PlanNodeType::GraphTraversal;
    node.description      = algo_name + " on GRAPH '" + tv.graphName + "'";
    node.estimated_cost   = est_cost;
    node.estimated_rows   = static_cast<size_t>(est_nodes);

    // Q3: Pre-allocate attributes vector (4 base + 1 optional end vertex)
    node.attributes.reserve(5);
    node.attributes.push_back("start: " + tv.startVertex);
    node.attributes.push_back("depth: " + std::to_string(tv.minDepth) +
                               ".." + std::to_string(tv.maxDepth));
    node.attributes.push_back("direction: " + dir_name);
    node.attributes.push_back("algorithm: " + algo_name);
    if (tv.shortestPath && !tv.endVertex.empty()) {
        node.attributes.push_back("end: " + tv.endVertex);
    }

    return node;
}

/**
 * @brief Build Explain Plan Node.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 */
Result<query::QueryPlanNode> buildExplainPlanNode(
    const std::string& aql, query::QueryEngine& engine)
{
    query::AQLParser parser;
    auto parseResult = parser.parse(aql);
    if (!parseResult) {
        return Err<query::QueryPlanNode>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            parseResult.error().message()
        );
    }
    auto tr = AQLTranslator::translate(parseResult.value());
    if (!tr.success) {
        return Err<query::QueryPlanNode>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            tr.error_message
        );
    }

    // Graph traversal: build a rich GraphTraversal plan node.
    if (tr.traversal.has_value()) {
        return Ok(buildGraphTraversalPlanNode(*tr.traversal));
    }

    // Non-conjunctive forms: synthetic ConjunctiveQuery → SeqScan with type label.
    if (tr.vector_geo.has_value()) {
        ConjunctiveQuery q;
        q.table = "[vector+geo] " + tr.conjunctive_query.table;
        return Ok(engine.buildExplainPlan(q));
    }
    if (tr.content_geo.has_value()) {
        ConjunctiveQuery q;
        q.table = "[content+geo] " + tr.conjunctive_query.table;
        return Ok(engine.buildExplainPlan(q));
    }
    if (tr.disjunctive.has_value()) {
        ConjunctiveQuery q;
        q.table = "[OR] " + tr.disjunctive->table;
        return Ok(engine.buildExplainPlan(q));
    }
    if (tr.join.has_value()) {
        ConjunctiveQuery q;
        q.table = "[join]";
        return Ok(engine.buildExplainPlan(q));
    }
    if (tr.spatial_join.has_value()) {
        ConjunctiveQuery q;
        q.table = "[spatial_join] " + tr.spatial_join->outer_collection
                  + " x " + tr.spatial_join->inner_collection;
        return Ok(engine.buildExplainPlan(q));
    }

    // Conjunctive (default) form.
    return Ok(engine.buildExplainPlan(tr.conjunctive_query));
}

} // anonymous namespace

/**
 * @brief Explain Aql.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in] analyze Input parameter.
 * @return Return value.
 * @details Calls: buildExplainPlanNode(), error(), code(), message(), Ok(), query::QueryPlanVisualizer::toJSON().
 */
Result<nlohmann::json> explainAql(const std::string& aql, query::QueryEngine& engine, bool analyze) {
    auto pn = buildExplainPlanNode(aql, engine);
    if (!pn) {
        return Err<nlohmann::json>(pn.error().code(), pn.error().message());
    }
    return Ok(query::QueryPlanVisualizer::toJSON(*pn, analyze));
}

/**
 * @brief Explain Aql Text.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in] analyze Input parameter.
 * @return Return value.
 * @details Calls: buildExplainPlanNode(), error(), code(), message(), Ok(), query::QueryPlanVisualizer::toText().
 */
Result<std::string> explainAqlText(const std::string& aql, query::QueryEngine& engine, bool analyze) {
    auto pn = buildExplainPlanNode(aql, engine);
    if (!pn) {
        return Err<std::string>(pn.error().code(), pn.error().message());
    }
    return Ok(query::QueryPlanVisualizer::toText(*pn, analyze));
}

/**
 * @brief Explain Aql Dot.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 * @details Calls: buildExplainPlanNode(), error(), code(), message(), Ok(), query::QueryPlanVisualizer::toDOT().
 */
Result<std::string> explainAqlDot(const std::string& aql, query::QueryEngine& engine) {
    auto pn = buildExplainPlanNode(aql, engine);
    if (!pn) {
        return Err<std::string>(pn.error().code(), pn.error().message());
    }
    return Ok(query::QueryPlanVisualizer::toDOT(*pn));
}

/**
 * @brief Execute Multi Statement Aql.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 * @details Calls: parseTransactionBlock(), error(), code(), message(), Ok(), nlohmann::json(), size(), nlohmann::json::array().
 */
Result<nlohmann::json> executeMultiStatementAql(const std::string& aql, query::QueryEngine& engine) {
    // Parse the multi-statement transaction block
    query::AQLParser parser;
    auto blockResult = parser.parseTransactionBlock(aql);
    if (!blockResult) {
        return Err<nlohmann::json>(blockResult.error().code(), blockResult.error().message());
    }
    const auto& block = *blockResult;

    // ROLLBACK: do not execute any statement; return metadata only
    if (block.action == query::AqlTransactionAction::Rollback) {
        return Ok(nlohmann::json({
            {"type", "rollback"},
            {"statements",block.statements.size()}
        }));
    }

    // COMMIT: execute each statement in sequence and collect results
    nlohmann::json results = nlohmann::json::array();
    for (std::size_t i = 0; i <block.statements.size(); ++i) {
        const auto& stmt = block.statements[i];
        if (!stmt) {
            return Err<nlohmann::json>(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                fmt::format("Statement {} in transaction block is null", i + 1)
            );
        }

        // Translate and dispatch through the same path as executeAql()
        auto tr = AQLTranslator::translate(stmt);
        if (!tr.success) {
            return Err<nlohmann::json>(
                errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                fmt::format("Translation error for statement {} in transaction block: {}",
                            i + 1, tr.error_message)
            );
        }

        // Dispatch through the engine using the already-translated result,
        // following the same pattern as executeAql().
        nlohmann::json stmtResult;

        if (tr.vector_geo.has_value()) {
            auto res = engine.executeVectorGeoQuery(*tr.vector_geo);
            if (!res) {
                return Err<nlohmann::json>(res.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, res.error().message()));
            }
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& r : *res) {
                arr.push_back({{"pk", r.pk}, {"distance", r.vector_distance}, {"entity", r.entity}});
            }
            stmtResult = {{"type", "vector_geo"}, {"results", arr}};
        } else if (tr.content_geo.has_value()) {
            auto res = engine.executeContentGeoQuery(*tr.content_geo);
            if (!res) {
                return Err<nlohmann::json>(res.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, res.error().message()));
            }
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& r : *res) {
                nlohmann::json row = {{"pk", r.pk}, {"bm25", r.bm25_score}, {"entity", r.entity}};
                if (r.geo_distance.has_value()) {
                  row["geo_distance"] = *r.geo_distance;
                }
                arr.push_back(std::move(row));
            }
            stmtResult = {{"type", "content_geo"}, {"results", arr}};
        } else if (tr.disjunctive.has_value()) {
            auto res = engine.executeOrEntitiesWithFallback(*tr.disjunctive, true);
            if (!res) {
                return Err<nlohmann::json>(res.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, res.error().message()));
            }
            nlohmann::json arr = nlohmann::json::array();
            for (auto& e : *res) {
              arr.push_back(entityToResultRow(e));
            }
            stmtResult = {{"type", "or"}, {"results", arr}};
        } else if (tr.traversal.has_value()) {
            const auto& tv = *tr.traversal;
            if (tv.shortestPath) {
                RecursivePathQuery rq;
                rq.start_node = tv.startVertex;
                rq.end_node   = tv.endVertex;
                rq.graph_id   = tv.graphName;
                rq.max_depth  = tv.maxDepth;
                rq.edge_type  = tv.edgeType;
                auto res = engine.executeRecursivePathQuery(rq);
                if (!res) {
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& p : *res) {
                  arr.push_back(p);
                }
                stmtResult = {{"type", "shortest_path"}, {"paths", arr}};
            } else {
                TraversalDirection dir;
                switch (tv.direction) {
                    case AQLTranslator::TranslationResult::TraversalQuery::Direction::Outbound:
                        dir = TraversalDirection::OUTBOUND; break;
                    case AQLTranslator::TranslationResult::TraversalQuery::Direction::Inbound:
                        dir = TraversalDirection::INBOUND; break;
                    case AQLTranslator::TranslationResult::TraversalQuery::Direction::Any:
                        dir = TraversalDirection::ANY; break;
                    default:
                        dir = TraversalDirection::OUTBOUND; break;
                }
                auto res = engine.executeGeneralTraversal(
                    tv.startVertex, tv.minDepth, tv.maxDepth, dir,
                    tv.graphName.empty() ? "default" : tv.graphName,
                    tv.edgeType);
                if (!res) {
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& r : *res) {
                    arr.push_back({{"vertex", r.vertex_pk}, {"depth", r.depth},
                                   {"path", r.path}, {"edges", r.edges}, {"data", r.vertex_data}});
                }
                stmtResult = {{"type", "traversal"}, {"results", arr}};
            }
        } else if (tr.join.has_value()) {
            auto& j = *tr.join;
            auto res = engine.executeJoin(j.for_nodes, j.filters, j.let_nodes, j.return_node, j.sort, j.limit);
            if (!res) {
                return Err<nlohmann::json>(res.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, res.error().message()));
            }
            stmtResult = {{"type", "join"}, {"results", *res}};
        } else if (tr.spatial_join.has_value()) {
            const auto& sj = *tr.spatial_join;
            auto outer_g = collectGeometries(engine, sj.outer_collection, sj.outer_field);
            if (!outer_g) {
                return Err<nlohmann::json>(
                    outer_g.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, outer_g.error().context()));
            }
            auto inner_g = collectGeometries(engine, sj.inner_collection, sj.inner_field);
            if (!inner_g) {
                return Err<nlohmann::json>(
                    inner_g.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, inner_g.error().context()));
            }
            geo::SpatialJoinConfig cfg; cfg.max_pairs = sj.max_pairs;
            geo::SpatialJoinIterator sit(*outer_g, *inner_g, sj.threshold_m, cfg);
            nlohmann::json arr = nlohmann::json::array();
            while (sit.advance()) {
                const auto& p = sit.current();
                arr.push_back({{sj.outer_var, p.key_a}, {sj.inner_var, p.key_b}, {"distance_m", p.distance_m}});
            }
            stmtResult = {{"type", "spatial_join"}, {"results", arr}};
        } else {
            auto res = engine.executeAndEntitiesWithFallback(tr.conjunctive_query, true);
            if (!res) {
                return Err<nlohmann::json>(res.error().code(),
                    fmt::format("Execution error for statement {} in transaction block: {}",
                                i + 1, res.error().message()));
            }
            nlohmann::json arr = nlohmann::json::array();
            for (auto& e : *res) {
              arr.push_back(entityToResultRow(e));
            }
            stmtResult = {{"type", "and"}, {"results", arr}};
        }

        results.push_back(std::move(stmtResult));
    }

    return Ok(nlohmann::json({{"type", "commit"}, {"results", results}}));
}


/**
 * @brief Execute Multi Statement Aql.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in,out] storage Input/output parameter.
 * @return Return value.
 * @details Calls: parseTransactionBlock(), error(), code(), message(), empty(), size(), Ok(), nlohmann::json().
 */
Result<nlohmann::json> executeMultiStatementAql(const std::string&                            aql,
                                                 query::QueryEngine&                            engine,
                                                 query::MutationExecutor::StorageContext*       storage) {
    // Parse the multi-statement transaction block
    query::AQLParser parser;
    auto blockResult = parser.parseTransactionBlock(aql);
    if (!blockResult) {
        return Err<nlohmann::json>(blockResult.error().code(), blockResult.error().message());
    }
    const auto& block = *blockResult;

    // Count total statements across both query and mutation slots
    const std::size_t total = block.ordered_statements.empty()
                                  ?block.statements.size()
                                  : block.ordered_statements.size();

    // ROLLBACK: do not execute any statement; return metadata only
    if (block.action == query::AqlTransactionAction::Rollback) {
        return Ok(nlohmann::json({{"type", "rollback"}, {"statements", total}}));
    }

    // If no ordered_statements, fall back to the read-only 2-argument path
    if (block.ordered_statements.empty()) {
        return executeMultiStatementAql(aql, engine);
    }

    // Phase 4 path: execute ordered_statements atomically
    // Wrap the provided StorageContext in a transactional proxy so that
    // mutations can be rolled back if a later statement fails.
    std::unique_ptr<query::MutationTransactionContext> txn_ctx = {};

    if (storage) {
        txn_ctx = std::make_unique<query::MutationTransactionContext>(*storage);
    }

    AqlMutationTranslator mutationTranslator;
    query::MutationExecutor      mutationExecutor;

    nlohmann::json results = nlohmann::json::array();

    for (std::size_t i = 0; i <block.ordered_statements.size(); ++i) {
        const auto& s = block.ordered_statements[i];
        nlohmann::json stmtResult;

        if (s.kind == query::AqlStatement::Kind::Mutation) {
            if (!txn_ctx) {
                // No storage context was provided — skip mutation silently and
                // record a no-op result so the caller can detect the gap.
                stmtResult = {{"type", "mutation_skipped"}, {"reason", "no_storage_context"}};
                results.push_back(std::move(stmtResult));
                continue;
            }

            if (!s.mutation) {
                // Null mutation node — roll back and abort
                txn_ctx->rollback();
                return Err<nlohmann::json>(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("Mutation statement {} in transaction block is null", i + 1));
            }

            auto plan = mutationTranslator.translate(s.mutation);
            auto res  = mutationExecutor.execute(plan, *txn_ctx);
            if (!res.success) {
                // Atomicity: roll back all mutations applied so far
                txn_ctx->rollback();
                return Err<nlohmann::json>(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("Mutation statement {} failed ({}): {}",
                                i + 1,
                                res.error_code.empty() ? "MUTATION_FAILED" : res.error_code,
                                res.errors.empty() ? "unknown error" : res.errors.front()));
            }

            stmtResult = {{"type", "mutation"},
                          {"affected_count", res.affected_count},
                          {"ids", res.inserted_ids}};
        } else {
            // Read query — dispatch through QueryEngine
            const auto& stmt = s.query;
            if (!stmt) {
                if (txn_ctx) {
                  txn_ctx->rollback();
                }
                return Err<nlohmann::json>(
                    errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                    fmt::format("Statement {} in transaction block is null", i + 1));
            }

            auto tr = AQLTranslator::translate(stmt);
            if (!tr.success) {
                if (txn_ctx) {
                  txn_ctx->rollback();
                }
                return Err<nlohmann::json>(
                    errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                    fmt::format("Translation error for statement {} in transaction block: {}",
                                i + 1, tr.error_message));
            }

            if (tr.vector_geo.has_value()) {
                auto res = engine.executeVectorGeoQuery(*tr.vector_geo);
                if (!res) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& r : *res) {
                    arr.push_back({{"pk", r.pk}, {"distance", r.vector_distance}, {"entity", r.entity}});
                }
                stmtResult = {{"type", "vector_geo"}, {"results", arr}};
            } else if (tr.content_geo.has_value()) {
                auto res = engine.executeContentGeoQuery(*tr.content_geo);
                if (!res) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& r : *res) {
                    nlohmann::json row = {{"pk", r.pk}, {"bm25", r.bm25_score}, {"entity", r.entity}};
                    if (r.geo_distance.has_value()) {
                      row["geo_distance"] = *r.geo_distance;
                    }
                    arr.push_back(std::move(row));
                }
                stmtResult = {{"type", "content_geo"}, {"results", arr}};
            } else if (tr.disjunctive.has_value()) {
                auto res = engine.executeOrEntitiesWithFallback(*tr.disjunctive, true);
                if (!res) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (auto& e : *res) {
                  arr.push_back(entityToResultRow(e));
                }
                stmtResult = {{"type", "or"}, {"results", arr}};
            } else if (tr.traversal.has_value()) {
                const auto& tv = *tr.traversal;
                if (tv.shortestPath) {
                    RecursivePathQuery rq;
                    rq.start_node = tv.startVertex;
                    rq.end_node   = tv.endVertex;
                    rq.graph_id   = tv.graphName;
                    rq.max_depth  = tv.maxDepth;
                    rq.edge_type  = tv.edgeType;
                    auto res = engine.executeRecursivePathQuery(rq);
                    if (!res) {
                        if (txn_ctx) {
                          txn_ctx->rollback();
                        }
                        return Err<nlohmann::json>(res.error().code(),
                            fmt::format("Execution error for statement {} in transaction block: {}",
                                        i + 1, res.error().message()));
                    }
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& p : *res) {
                      arr.push_back(p);
                    }
                    stmtResult = {{"type", "shortest_path"}, {"paths", arr}};
                } else {
                    TraversalDirection dir;
                    switch (tv.direction) {
                        case AQLTranslator::TranslationResult::TraversalQuery::Direction::Outbound:
                            dir = TraversalDirection::OUTBOUND; break;
                        case AQLTranslator::TranslationResult::TraversalQuery::Direction::Inbound:
                            dir = TraversalDirection::INBOUND; break;
                        case AQLTranslator::TranslationResult::TraversalQuery::Direction::Any:
                            dir = TraversalDirection::ANY; break;
                        default:
                            dir = TraversalDirection::OUTBOUND; break;
                    }
                    auto res = engine.executeGeneralTraversal(
                        tv.startVertex, tv.minDepth, tv.maxDepth, dir,
                        tv.graphName.empty() ? "default" : tv.graphName,
                        tv.edgeType);
                    if (!res) {
                        if (txn_ctx) {
                          txn_ctx->rollback();
                        }
                        return Err<nlohmann::json>(res.error().code(),
                            fmt::format("Execution error for statement {} in transaction block: {}",
                                        i + 1, res.error().message()));
                    }
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& r : *res) {
                        arr.push_back({{"vertex", r.vertex_pk}, {"depth", r.depth},
                                       {"path", r.path}, {"edges", r.edges}, {"data", r.vertex_data}});
                    }
                    stmtResult = {{"type", "traversal"}, {"results", arr}};
                }
            } else if (tr.join.has_value()) {
                auto& j = *tr.join;
                auto res = engine.executeJoin(j.for_nodes, j.filters, j.let_nodes, j.return_node, j.sort, j.limit);
                if (!res) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                stmtResult = {{"type", "join"}, {"results", *res}};
            } else if (tr.spatial_join.has_value()) {
                const auto& sj = *tr.spatial_join;
                auto outer_g = collectGeometries(engine, sj.outer_collection, sj.outer_field);
                if (!outer_g) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(
                        outer_g.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, outer_g.error().context()));
                }
                auto inner_g = collectGeometries(engine, sj.inner_collection, sj.inner_field);
                if (!inner_g) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(
                        inner_g.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, inner_g.error().context()));
                }
                geo::SpatialJoinConfig cfg; cfg.max_pairs = sj.max_pairs;
                geo::SpatialJoinIterator sit(*outer_g, *inner_g, sj.threshold_m, cfg);
                nlohmann::json arr = nlohmann::json::array();
                while (sit.advance()) {
                    const auto& p = sit.current();
                    arr.push_back({{sj.outer_var, p.key_a}, {sj.inner_var, p.key_b}, {"distance_m", p.distance_m}});
                }
                stmtResult = {{"type", "spatial_join"}, {"results", arr}};
            } else {
                auto res = engine.executeAndEntitiesWithFallback(tr.conjunctive_query, true);
                if (!res) {
                    if (txn_ctx) {
                      txn_ctx->rollback();
                    }
                    return Err<nlohmann::json>(res.error().code(),
                        fmt::format("Execution error for statement {} in transaction block: {}",
                                    i + 1, res.error().message()));
                }
                nlohmann::json arr = nlohmann::json::array();
                for (auto& e : *res) {
                  arr.push_back(entityToResultRow(e));
                }
                stmtResult = {{"type", "and"}, {"results", arr}};
            }
        }

        results.push_back(std::move(stmtResult));
    }

    return Ok(nlohmann::json({{"type", "commit"}, {"results", results}}));
}



/**
 * @brief Execute Aql With RLS.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in,out] rls Input/output parameter.
 * @param[in] ctx Input parameter.
 * @return Return value.
 * @details Calls: executeAql(), parse(), AQLTranslator::translate(), value(), has_value(), empty(), front(), is_object().
 */
Result<nlohmann::json> executeAqlWithRLS(
    const std::string& aql,
    query::QueryEngine& engine,
    security::RLSManager& rls,
    const security::SecurityContext& ctx
) {
    // Execute the AQL query normally first.
    auto result = executeAql(aql, engine);
    if (!result) {
        return result;
    }

    nlohmann::json& doc = *result;

    // Determine the queried collection from the translated query so that
    // the correct RLS policies are applied.  We re-parse the AQL to get
    // the table name.  This is cheap because parseAndTranslateForExplain()
    // is already called for EXPLAIN paths.
    std::string collection = {};
    {
        query::AQLParser parser;
        auto pr = parser.parse(aql);
        if (pr) {
            auto tr = AQLTranslator::translate(pr.value());
            if (tr.success) {
                if (tr.vector_geo.has_value()) {
                    collection = tr.vector_geo->table;
                } else if (tr.content_geo.has_value()) {
                    collection = tr.content_geo->table;
                } else if (tr.traversal.has_value()) {
                    collection = tr.traversal->graphName;
                } else if (tr.join.has_value()) {
                    // For joins, apply RLS against the primary (first) FOR target.
                    if (!tr.join->for_nodes.empty()) {
                        collection = tr.join->for_nodes.front().collection;
                    }
                } else if (tr.spatial_join.has_value()) {
                    collection = tr.spatial_join->outer_collection;
                } else if (tr.disjunctive.has_value()) {
                    collection = tr.disjunctive->table;
                } else {
                    collection = tr.conjunctive_query.table;
                }
            }
        }
    }

    // Apply RLS filtering to the "results" array inside the response object.
    if (doc.is_object() && doc.contains("results") && doc["results"].is_array()) {
        doc["results"] = rls.filterRows(collection, ctx, doc["results"]);
    }

    return Ok(std::move(doc));
}


/**
 * @brief Execute Aql Annotated.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 */
Result<query::AnnotatedQueryResult> executeAqlAnnotated(
    const std::string& aql,
    query::QueryEngine& engine)
{
    auto result = executeAql(aql, engine);
    if (!result) {
        return Err<query::AnnotatedQueryResult>(
            result.error().code(),
            result.error().message()
        );
    }

    nlohmann::json doc = std::move(*result);

    // Determine query_type label from the "type" field when present.
    std::string query_type = "unknown";
    if (doc.is_object() && doc.contains("type") && doc["type"].is_string()) {
        query_type = doc["type"].get<std::string>();
    }

    // Infer schema from the "results" array when present; otherwise treat
    // the whole document as a single-row result for schema inference.
    nlohmann::json rows = nlohmann::json::array();
    if (doc.is_object() && doc.contains("results") && doc["results"].is_array()) {
        rows = doc["results"];
    } else if (doc.is_array()) {
        rows = doc;
    }

    query::AnnotatedQueryResult annotated;
    annotated.result = std::move(doc);
    annotated.schema = query::inferResultSchema(rows, query_type);

    return Ok(std::move(annotated));
}


/**
 * @brief Execute Aql With Limits.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in] limits Input parameter.
 * @return Return value.
 */
Result<nlohmann::json> executeAqlWithLimits(
    const std::string& aql,
    query::QueryEngine& engine,
    const query::QueryResourceLimits& limits)
{
    const auto previous_dispatch = engine.aqlDispatchOptions();
    auto dispatch = previous_dispatch;
    dispatch.limits = limits;
    engine.setAqlDispatchOptions(dispatch);

    Result<nlohmann::json> result = [&]() -> Result<nlohmann::json> {
        if (limits.timeout_ms > 0) {
            query::StopReason stop_reason = query::StopReason::None;
            const auto request = query::RequestContext::withTimeout(
                std::chrono::milliseconds(limits.timeout_ms));
            return executeAql(aql, engine, request, &stop_reason);
        }
        return executeAql(aql, engine);
    }();

    engine.setAqlDispatchOptions(previous_dispatch);
    return result;
}


/**
 * @brief Execute SQL.
 * @param[in] sql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @return Return value.
 * @details Calls: parse(), error(), message(), transpile(), value(), executeAql().
 */
Result<nlohmann::json> executeSQL(const std::string& sql, query::QueryEngine& engine) {
    // Parse the SQL statement into an AST.
    query::SQLParser parser;
    auto parse_result = parser.parse(sql);
    if (!parse_result) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            parse_result.error().message()
        );
    }

    // Transpile the SQL AST to an AQL query string.
    query::SQLToAQLTranspiler transpiler;
    auto transpile_result = transpiler.transpile(parse_result.value());
    if (!transpile_result) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            transpile_result.error().message()
        );
    }

    // Execute the generated AQL query through the standard pipeline.
    return executeAql(transpile_result.value(), engine);
}


/**
 * @brief Execute Aql Cancellable.
 * @param[in] aql Input parameter.
 * @param[in,out] engine Input/output parameter.
 * @param[in] request_id Identifier of the request.
 * @param[in,out] canceller Input/output parameter.
 * @return Return value.
 */
Result<nlohmann::json> executeAqlCancellable(
    const std::string& aql,
    query::QueryEngine& engine,
    const std::string& request_id,
    query::QueryCanceller& canceller)
{
    // registerQuery inserts a fresh token into the canceller map and returns
    // the strong shared_ptr.  ScopedRegistration only stores the request_id
    // for cleanup; it does NOT call registerQuery again (no double registration).
    auto token = canceller.registerQuery(request_id);
    /**
     * @brief Guard.
     * @param[in] request_id Identifier of the request.
     * @param[in] canceller Input parameter.
     * @return Return value.
     */
    query::QueryCanceller::ScopedRegistration guard(request_id, canceller);

    // Pre-execution cancellation check: the token may have been cancelled
    // between registration and reaching this point.
    if (token->isCancelled()) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_CANCELLED,
            request_id
        );
    }

    const query::RequestContext request(token);
    query::StopReason stop_reason = query::StopReason::None;
    auto result = executeAql(aql, engine, request, &stop_reason);

    // Post-execution cancellation check: if the query was cancelled while
    // running, report the cancellation rather than a partial result.
    if (token->isCancelled()) {
        return Err<nlohmann::json>(
            errors::ErrorCode::ERR_QUERY_CANCELLED,
            request_id
        );
    }

    return result;
}

} // namespace themis
