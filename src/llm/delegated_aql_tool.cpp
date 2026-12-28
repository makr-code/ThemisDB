/**
 * @file delegated_aql_tool.cpp
 * @brief Host-bound read-only delegated AQL tool.
 */
#include "llm/delegated_aql_tool.h"

#include "query/aql_runner.h"
#include "query/aql_safety_validator.h"
#include "query/query_engine.h"
#include "query/request_context.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <chrono>
#include <regex>
#include <stdexcept>

namespace themis::llm {
namespace {

using errors::ErrorCode;

json toolError(const char* outcome, const char* message, ErrorCode code) {
    return {{"outcome", outcome},
            {"error", message},
            {"error_code", static_cast<int>(code)}};
}

std::string stripAqlCommentsAndLiterals(const std::string& query) {
    std::string result;
    result.reserve(query.size());
    for (std::size_t i = 0; i < query.size(); ++i) {
        if (i + 1 < query.size() && query[i] == '/' && query[i + 1] == '/') {
            i += 2;
            while (i < query.size() && query[i] != '\n') ++i;
            result.push_back(' ');
            continue;
        }
        if (i + 1 < query.size() && query[i] == '/' && query[i + 1] == '*') {
            const auto close = query.find("*/", i + 2);
            if (close == std::string::npos) throw std::invalid_argument(
                "unterminated AQL comment");
            i = close + 1;
            result.push_back(' ');
            continue;
        }
        if (query[i] == '\'' || query[i] == '"') {
            const char delimiter = query[i];
            for (++i; i < query.size(); ++i) {
                if (query[i] == '\\') {
                    if (++i >= query.size()) throw std::invalid_argument(
                        "unterminated AQL escape");
                    continue;
                }
                if (query[i] == delimiter) break;
            }
            if (i >= query.size()) throw std::invalid_argument(
                "unterminated AQL string literal");
            result.push_back(' ');
            continue;
        }
        result.push_back(query[i]);
    }
    return result;
}

bool collectionIsBound(const std::string& query,
                       const std::string& expected) {
    const auto executable = stripAqlCommentsAndLiterals(query);
    static const std::regex forbidden_access(
        R"(\b(DOCUMENT|COLLECTION|GRAPH|OUTBOUND|INBOUND|SHORTEST_PATH|K_SHORTEST_PATHS)\b)",
        std::regex::icase);
    if (std::regex_search(executable, forbidden_access)) return false;

    static const std::regex collection_pattern(
        R"(\bFOR\s+[A-Za-z_][A-Za-z0-9_]*(?:\s*,\s*[A-Za-z_][A-Za-z0-9_]*){0,2}\s+IN\s+(?:`([^`]+)`|([A-Za-z_][A-Za-z0-9_.:/-]*)))",
        std::regex::icase);
    std::sregex_iterator current(
        executable.begin(), executable.end(), collection_pattern);
    const std::sregex_iterator end;
    if (current == end) return false;
    for (; current != end; ++current) {
        const auto collection = (*current)[1].matched
            ? (*current)[1].str()
            : (*current)[2].str();
        if (collection != expected) return false;
    }
    return true;
}

} // namespace

void registerDelegatedAqlTool(
    ToolRegistry& tools,
    DelegatedAqlToolBinding binding) {
    if (!binding.query_engine || binding.principal_id.empty() ||
        binding.tenant_id.empty() || binding.credential_id.empty() ||
        binding.collection.empty() || !binding.authorize ||
        !binding.validate_credential || binding.max_query_bytes == 0 ||
        binding.max_rows == 0 || binding.max_result_bytes == 0 ||
        binding.timeout_ms <= 0 || tools.getSpec("aql_read").has_value()) {
        throw std::invalid_argument("invalid delegated AQL binding");
    }
    const SkillPermission invocation{"tool.invoke", "aql_read"};
    const SkillPermission read{"aql.read", binding.collection};
    try {
        if (!binding.validate_credential(
                binding.principal_id, binding.tenant_id,
                binding.credential_id) ||
            !binding.authorize(
                binding.principal_id, binding.tenant_id, invocation) ||
            !binding.authorize(
                binding.principal_id, binding.tenant_id, read)) {
            throw std::invalid_argument("delegated AQL policy denied");
        }
    } catch (const std::exception&) {
        throw std::invalid_argument("delegated AQL policy denied or unavailable");
    }

    ToolSpec spec;
    spec.name = "aql_read";
    spec.description =
        "Execute a bounded read-only AQL query against the host-bound collection.";
    spec.timeout_ms = binding.timeout_ms;
    spec.args_schema = {
        {"type", "object"},
        {"properties", {
            {"query", {{"type", "string"}}},
            {"collection", {{"type", "string"}}}}},
        {"required", {"query", "collection"}},
        {"additionalProperties", false}};

    tools.registerDelegatedTool(
        spec,
        [binding = std::move(binding), invocation, read](
            const json& args, const ModeSpec&,
            const SkillDelegationContext& context) {
            if (!context.isActive() ||
                context.principalId() != binding.principal_id ||
                context.tenantId() != binding.tenant_id ||
                !context.allows(invocation.action, invocation.resource) ||
                !context.allows(read.action, read.resource)) {
                return toolError(
                    "denied",
                    "delegated AQL authorization denied",
                    ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            const auto deadline = std::min(
                context.expiresAt(),
                std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(binding.timeout_ms));
            if (!args.is_object() || args.size() != 2 ||
                !args.contains("query") || !args["query"].is_string() ||
                !args.contains("collection") ||
                !args["collection"].is_string()) {
                return toolError(
                    "denied",
                    "delegated AQL requires exact query and collection fields",
                    ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            if (args["collection"].get<std::string>() != binding.collection) {
                return toolError(
                    "denied",
                    "delegated AQL collection is denied",
                    ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            const auto query = args["query"].get<std::string>();
            if (query.empty() || query.size() > binding.max_query_bytes) {
                return toolError(
                    "denied",
                    "delegated AQL query size is out of bounds",
                    ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            bool bound = false;
            try {
                bound = collectionIsBound(query, binding.collection);
            } catch (const std::invalid_argument&) {
            }
            if (!bound) {
                return toolError(
                    "denied",
                    "delegated AQL query is not bound to the authorized collection",
                    ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            const query::AqlSafetyValidator validator(
                query::AqlSafetyValidator::ValidationMode::ReadOnly);
            if (const auto violation = validator.validate(query)) {
                return toolError(
                    "denied",
                    "delegated AQL rejected a mutating operation",
                    ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            try {
                if (!binding.validate_credential(
                        context.principalId(), context.tenantId(),
                        binding.credential_id) ||
                    !binding.authorize(
                        context.principalId(), context.tenantId(), invocation) ||
                    !binding.authorize(
                        context.principalId(), context.tenantId(), read)) {
                    return toolError(
                        "denied",
                        "delegated AQL policy changed or denied",
                        ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return toolError(
                    "unavailable",
                    "delegated AQL policy is unavailable",
                    ErrorCode::ERR_QUERY_EXECUTION_FAILED);
            }
            if (!context.consumeBudget({1, 1, 0})) {
                return toolError(
                    "denied",
                    "delegated AQL budget exhausted",
                    ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }

            query::RequestContext request(
                {}, deadline);
            request = request.withFullScanEntryLimit(binding.max_rows);
            query::StopReason stop = query::StopReason::None;
            const auto result = executeAql(
                query, *binding.query_engine, request, &stop);
            if (!result) {
                if (result.error().code() == ErrorCode::ERR_QUERY_TIMEOUT ||
                    stop == query::StopReason::DeadlineExceeded) {
                    return toolError(
                        "timeout",
                        "delegated AQL timed out",
                        ErrorCode::ERR_QUERY_TIMEOUT);
                }
                return json{{"outcome", "unavailable"},
                            {"error", "delegated AQL execution failed"},
                            {"error_code",
                             static_cast<int>(result.error().code())},
                            {"detail", result.error().message()}};
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return toolError(
                    "timeout",
                    "delegated AQL timed out",
                    ErrorCode::ERR_QUERY_TIMEOUT);
            }
            try {
                if (!binding.validate_credential(
                            context.principalId(), context.tenantId(),
                            binding.credential_id) ||
                    !binding.authorize(
                            context.principalId(), context.tenantId(), invocation) ||
                    !binding.authorize(
                            context.principalId(), context.tenantId(), read) ||
                    !context.isActive()) {
                    return toolError(
                            "denied",
                            "delegated AQL policy changed or expired",
                            ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return toolError(
                    "unavailable",
                    "delegated AQL policy is unavailable",
                    ErrorCode::ERR_QUERY_EXECUTION_FAILED);
            }
            json rows;
            if (result->is_object() && result->contains("results")) {
                rows = (*result)["results"];
            } else {
                rows = *result;
            }
            if (rows.is_array() && rows.size() > binding.max_rows) {
                return toolError(
                    "denied",
                    "delegated AQL row limit exceeded",
                    ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            const auto serialized = result->dump();
            if (serialized.size() > binding.max_result_bytes ||
                !context.consumeBudget({0, rows.is_array() ? rows.size() : 1,
                                        serialized.size()})) {
                return toolError(
                    "denied",
                    "delegated AQL result budget exceeded",
                    ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            return *result;
        });
}

} // namespace themis::llm
