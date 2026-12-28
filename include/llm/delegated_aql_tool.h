/**
 * @file delegated_aql_tool.h
 * @brief Host-bound, read-only AQL execution for delegated Agent Skills.
 */
#pragma once

#include "llm/ai_orchestrator.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace themis::query {
class QueryEngine;
}

namespace themis::llm {

/** Trusted host data needed to bind one collection-specific AQL operation. */
struct DelegatedAqlToolBinding {
    std::shared_ptr<query::QueryEngine> query_engine;
    std::string principal_id;
    std::string tenant_id;
    std::string credential_id;
    std::string collection;
    SkillDelegationContext::PermissionAuthorizer authorize;
    std::function<bool(std::string_view principal_id,
                       std::string_view tenant_id,
                       std::string_view credential_id)> validate_credential;
    std::size_t max_query_bytes = 16 * 1024;
    std::size_t max_rows = 100;
    std::size_t max_result_bytes = 256 * 1024;
    int timeout_ms = 5000;
};

/**
 * Register exactly one read-only `aql_read` tool for a trusted collection.
 *
 * The tool requires exact `tool.invoke:aql_read` and
 * `aql.read:<collection>` grants. Query text is model-provided but the
 * principal, tenant, credential, engine, collection and limits are immutable
 * host bindings. Mutating AQL, another collection, unavailable policy, result
 * limit violations and deadlines are explicit terminal tool errors.
 */
void registerDelegatedAqlTool(
    ToolRegistry& tools,
    DelegatedAqlToolBinding binding);

} // namespace themis::llm
