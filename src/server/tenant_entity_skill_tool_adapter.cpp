/**
 * @file tenant_entity_skill_tool_adapter.cpp
 * @brief Delegated tenant entity read admission for Agent Skills.
 */
#include "server/tenant_entity_skill_tool_adapter.h"

#include "llm/ai_orchestrator.h"
#include "server/policy_engine.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <array>
#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace themis::server {
namespace {

using json = nlohmann::json;

constexpr const char* kToolName = "read_tenant_entity";
constexpr const char* kDescriptionToolName = "describe_tenant_entity";
constexpr const char* kCollectionToolName = "describe_tenant_collection";
constexpr std::size_t kMaximumResultBytes = 1024 * 1024;

json error(const char* message, errors::ErrorCode code) {
    return {{"error", message}, {"error_code", static_cast<int>(code)}};
}

} // namespace

void registerTenantEntityReadSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<TenantEntityOperationService> operations,
    TenantEntityOperationService::Identity identity,
    std::size_t max_result_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize) {
    if (!operations || identity.principal.empty() || identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty() || max_result_bytes == 0 ||
        max_result_bytes > kMaximumResultBytes ||
        !authorize || tools.getSpec(kToolName).has_value()) {
        throw std::invalid_argument("invalid tenant entity skill tool binding");
    }

    llm::ToolSpec spec;
    spec.name = kToolName;
    spec.description =
        "Read one entity from the host-fixed authenticated tenant.";
    spec.args_schema = {
        {"type", "object"},
        {"required", json::array({"collection", "primary_key"})},
        {"properties", {
            {"collection", {{"type", "string"}, {"minLength", 1}, {"maxLength", 1024}}},
            {"primary_key", {{"type", "string"}, {"minLength", 1}, {"maxLength", 1024}}}}},
        {"additionalProperties", false},
    };

    tools.registerDelegatedTool(
        spec,
        [operations = std::move(operations), identity = std::move(identity),
         max_result_bytes, authorize = std::move(authorize)](
            const json& args, const llm::ModeSpec&,
            const llm::SkillDelegationContext& context) {
            if (context.principalId() != identity.principal ||
                context.tenantId() != identity.tenant_id) {
                return error("tenant entity authorization denied",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            if (!args.is_object() || args.size() != 2 ||
                !args.contains("collection") || !args["collection"].is_string() ||
                !args.contains("primary_key") || !args["primary_key"].is_string()) {
                return error("tenant entity request is invalid",
                             errors::ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            const auto collection = args["collection"].get<std::string>();
            const auto primary_key = args["primary_key"].get<std::string>();
            if (collection.empty() || collection.size() > 1024 ||
                primary_key.empty() || primary_key.size() > 1024) {
                return error("tenant entity request exceeds field limits",
                             errors::ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            const auto resource = PolicyEngine::canonicalTenantCollectionResource(
                identity.tenant_id, collection);
            if (!resource ||
                !context.allows("entity.read", *resource) ||
                !context.consumeBudget({0, 1, 0})) {
                return error("tenant entity authorization or budget denied",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }

            const auto policy_allows = [&] {
                return authorize(
                           context.principalId(), context.tenantId(),
                           llm::SkillPermission{"tool.invoke", kToolName}) &&
                       authorize(
                           context.principalId(), context.tenantId(),
                           llm::SkillPermission{"entity.read", *resource});
            };
            try {
                if (!policy_allows()) {
                    return error("tenant entity policy denied",
                                 errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant entity policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }

            const auto result =
                operations->read(identity, collection, primary_key, max_result_bytes);
            if (!context.isActive()) {
                return error("tenant entity delegation expired",
                             errors::ErrorCode::ERR_QUERY_CANCELLED);
            }
            if (!result.ok()) {
                const auto denied = result.failure ==
                    TenantEntityOperationService::Failure::AuthenticationRequired ||
                    result.failure ==
                    TenantEntityOperationService::Failure::AuthorizationDenied ||
                    result.failure ==
                    TenantEntityOperationService::Failure::TenantUnavailable;
                const auto code =
                    denied ? errors::ErrorCode::ERR_QUERY_ACCESS_DENIED
                    : result.failure ==
                            TenantEntityOperationService::Failure::ResultTooLarge
                        ? errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED
                        : errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED;
                return error("tenant entity read rejected", code);
            }
            const auto bytes = result.entity_json
                ? result.entity_json->size()
                : static_cast<std::size_t>(0);
            if (!context.consumeBudget({0, 0, bytes})) {
                return error("tenant entity content budget exhausted",
                             errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            try {
                if (!policy_allows() || !context.isActive()) {
                    return error("tenant entity policy changed or delegation expired",
                                 errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant entity policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            return json{
                {"found", result.entity_json.has_value()},
                {"entity", result.entity_json.value_or("")}};
        });
}

void registerTenantEntityDescriptionSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<TenantEntityOperationService> operations,
    TenantEntityOperationService::Identity identity,
    std::size_t max_result_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize) {
    if (!operations || identity.principal.empty() || identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty() || max_result_bytes == 0 ||
        max_result_bytes > kMaximumResultBytes ||
        !authorize || tools.getSpec(kDescriptionToolName).has_value()) {
        throw std::invalid_argument(
            "invalid tenant entity description skill tool binding");
    }

    llm::ToolSpec spec;
    spec.name = kDescriptionToolName;
    spec.description =
        "Describe one entity's field names and JSON types without returning values.";
    spec.args_schema = {
        {"type", "object"},
        {"required", json::array({"collection", "primary_key"})},
        {"properties", {
            {"collection", {{"type", "string"}, {"minLength", 1}, {"maxLength", 1024}}},
            {"primary_key", {{"type", "string"}, {"minLength", 1}, {"maxLength", 1024}}}}},
        {"additionalProperties", false},
    };

    tools.registerDelegatedTool(
        spec,
        [operations = std::move(operations), identity = std::move(identity),
         max_result_bytes, authorize = std::move(authorize)](
            const json& args, const llm::ModeSpec&,
            const llm::SkillDelegationContext& context) {
            if (context.principalId() != identity.principal ||
                context.tenantId() != identity.tenant_id) {
                return error("tenant entity authorization denied",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            if (!args.is_object() || args.size() != 2 ||
                !args.contains("collection") ||
                !args["collection"].is_string() ||
                !args.contains("primary_key") ||
                !args["primary_key"].is_string()) {
                return error("tenant entity description request is invalid",
                             errors::ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            const auto collection = args["collection"].get<std::string>();
            const auto primary_key = args["primary_key"].get<std::string>();
            if (collection.empty() || collection.size() > 1024 ||
                primary_key.empty() || primary_key.size() > 1024) {
                return error("tenant entity request exceeds field limits",
                             errors::ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            const auto resource = PolicyEngine::canonicalTenantCollectionResource(
                identity.tenant_id, collection);
            if (!resource ||
                !context.allows("entity.read", *resource) ||
                !context.consumeBudget({0, 1, 0})) {
                return error("tenant entity authorization or budget denied",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }

            try {
                if (!authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{
                            "tool.invoke", kDescriptionToolName}) ||
                    !authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{"entity.read", *resource})) {
                    return error("tenant entity policy denied",
                                 errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant entity policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }

            const auto result =
                operations->read(identity, collection, primary_key,
                                 max_result_bytes);
            if (!context.isActive()) {
                return error("tenant entity delegation expired",
                             errors::ErrorCode::ERR_QUERY_CANCELLED);
            }
            if (!result.ok()) {
                return error(
                    "tenant entity description read rejected",
                    result.failure ==
                            TenantEntityOperationService::Failure::ResultTooLarge
                        ? errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED
                        : errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED);
            }
            if (!result.entity_json) {
                return json{{"found", false}, {"fields", json::array()}};
            }

            json document;
            try {
                document = json::parse(*result.entity_json);
            } catch (const json::exception&) {
                return error("tenant entity description is corrupt",
                             errors::ErrorCode::ERR_STORAGE_CORRUPTION);
            }
            if (!document.is_object() ||
                document.size() > 4096) {
                return error("tenant entity shape exceeds field limit",
                             errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }

            std::vector<std::pair<std::string, std::string>> fields;
            fields.reserve(document.size());
            for (auto iterator = document.begin();
                 iterator != document.end(); ++iterator) {
                fields.emplace_back(iterator.key(), iterator.value().type_name());
            }
            std::sort(fields.begin(), fields.end());
            json output = json::array();
            for (const auto& [name, type] : fields) {
                output.push_back({{"name", name}, {"type", type}});
            }
            const auto bytes = output.dump().size();
            if (bytes > max_result_bytes ||
                !context.consumeBudget({0, 0, bytes})) {
                return error("tenant entity description budget exhausted",
                             errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            try {
                if (!authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{
                            "tool.invoke", kDescriptionToolName}) ||
                    !authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{"entity.read", *resource}) ||
                    !context.isActive()) {
                    return error(
                        "tenant entity description policy changed or expired",
                        errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant entity policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            return json{{"found", true}, {"fields", std::move(output)}};
        });
}

void registerTenantCollectionDescriptionSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<RocksDBWrapper> db,
    TenantEntityOperationService::Identity identity,
    std::string collection,
    std::size_t max_source_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize) {
    if (!db || !db->isOpen() || identity.principal.empty() ||
        identity.tenant_id.empty() ||
        identity.credential_revision_handle.empty() || collection.empty() ||
        collection.size() > 1024 || max_source_bytes == 0 ||
        max_source_bytes > kMaximumResultBytes || !authorize ||
        tools.getSpec(kCollectionToolName).has_value()) {
        throw std::invalid_argument(
            "invalid tenant collection description skill tool binding");
    }

    const auto resource = PolicyEngine::canonicalTenantCollectionResource(
        identity.tenant_id, collection);
    if (!resource) {
        throw std::invalid_argument(
            "invalid tenant collection policy resource");
    }
    const auto namespaced_table =
        "tenant:" + identity.tenant_id + ":" + collection;
    const auto prefix = KeySchema::makeRelationalKey(namespaced_table, "");

    llm::ToolSpec spec;
    spec.name = kCollectionToolName;
    spec.description =
        "Describe tenant collection field names and JSON types without values.";
    spec.args_schema = {
        {"type", "object"},
        {"properties", json::object()},
        {"additionalProperties", false},
    };
    tools.registerDelegatedTool(
        spec,
        [db = std::move(db), identity = std::move(identity),
         prefix = std::move(prefix), resource = *resource,
         max_source_bytes, authorize = std::move(authorize)](
            const json& args, const llm::ModeSpec&,
            const llm::SkillDelegationContext& context) {
            if (!args.is_object() || !args.empty()) {
                return error("tenant collection description accepts no arguments",
                             errors::ErrorCode::ERR_TOOL_INVALID_INPUT);
            }
            if (context.principalId() != identity.principal ||
                context.tenantId() != identity.tenant_id ||
                !context.allows("entity.read", resource) ||
                !context.consumeBudget({0, 1, 0})) {
                return error("tenant collection authorization denied",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            try {
                if (!authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{
                            "tool.invoke", kCollectionToolName}) ||
                    !authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{
                            "entity.read", resource})) {
                    return error("tenant collection policy denied",
                                 errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant collection policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }

            std::map<std::string, std::set<std::string>> fields;
            std::size_t entities = 0;
            std::size_t source_bytes = 0;
            bool limit_exceeded = false;
            const auto scan = db->scanPrefix(
                prefix,
                [&](std::string_view key, std::string_view value) {
                    if (++entities > 64 || value.size() > 64 * 1024 ||
                        value.size() > max_source_bytes - source_bytes) {
                        limit_exceeded = true;
                        return false;
                    }
                    source_bytes += value.size();
                    if (!context.consumeBudget({0, 1, value.size()}) ||
                        !context.isActive()) {
                        limit_exceeded = true;
                        return false;
                    }
                    const auto primary_key =
                        key.substr(prefix.size());
                    try {
                        const auto entity = BaseEntity::deserialize(
                            primary_key,
                            std::vector<std::uint8_t>(
                                value.begin(), value.end()));
                        const auto document =
                            json::parse(entity.toJson());
                        if (!document.is_object()) {
                            limit_exceeded = true;
                            return false;
                        }
                        for (auto it = document.begin();
                             it != document.end(); ++it) {
                            fields[it.key()].insert(it.value().type_name());
                        }
                    } catch (const std::exception&) {
                        limit_exceeded = true;
                        return false;
                    }
                    return true;
                });
            if (!scan) {
                return error("tenant collection scan failed",
                             errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED);
            }
            if (limit_exceeded) {
                return error("tenant collection schema exceeds bounded scan",
                             errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            json output = json::array();
            for (const auto& [name, types] : fields) {
                output.push_back({
                    {"name", name},
                    {"types", json(types)}});
            }
            if (!context.consumeBudget({0, 0, output.dump().size()})) {
                return error("tenant collection schema budget exhausted",
                             errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            }
            try {
                if (!authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{
                            "tool.invoke", kCollectionToolName}) ||
                    !authorize(
                        context.principalId(), context.tenantId(),
                        llm::SkillPermission{"entity.read", resource}) ||
                    !context.isActive()) {
                    return error("tenant collection policy changed or expired",
                                 errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
                }
            } catch (const std::exception&) {
                return error("tenant collection policy evaluation failed",
                             errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);
            }
            return json{{"entities_sampled", entities},
                        {"fields", std::move(output)}};
        });
}

Result<std::unique_ptr<llm::SelectedSkillExecution>>
createTenantEntitySelectedSkillExecution(
    const llm::ModePack& pack,
    llm::SkillSelectionIssuer issuer,
    llm::SkillSelectionAssociation selection,
    std::shared_ptr<const llm::SkillDelegationContext> context,
    llm::SkillDelegationContext::PermissionAuthorizer authorize,
    std::shared_ptr<llm::RuntimeSlotManager> runtime,
    std::string runtime_slot_id,
    std::shared_ptr<TenantEntityOperationService> operations,
    TenantEntityOperationService::Identity identity,
    std::size_t max_result_bytes,
    std::string schema_collection,
    std::shared_ptr<RocksDBWrapper> db) {
    if (!context || context->principalId() != identity.principal ||
        context->tenantId() != identity.tenant_id ||
        selection.authenticatedPrincipal() != identity.principal ||
        selection.tenant() != identity.tenant_id) {
        return Err<std::unique_ptr<llm::SelectedSkillExecution>>(
            errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
            "tenant entity skill execution identity does not match the host binding");
    }
    const auto include_schema =
        !schema_collection.empty() && db != nullptr;
    std::vector<std::string_view> additional_tools{
        kToolName, kDescriptionToolName};
    if (include_schema) {
        additional_tools.emplace_back(kCollectionToolName);
    }
    auto tool_authorize = authorize;
    return llm::SelectedSkillExecution::create(
        pack, std::move(issuer), std::move(selection), std::move(context),
        std::move(authorize), std::move(runtime), std::move(runtime_slot_id),
        additional_tools,
        [operations = std::move(operations), tool_authorize = std::move(tool_authorize),
         identity = std::move(identity), max_result_bytes,
         include_schema, schema_collection = std::move(schema_collection),
         db = std::move(db)](llm::ToolRegistry& tools) {
            registerTenantEntityReadSkillTool(
                tools, operations, identity, max_result_bytes, tool_authorize);
            registerTenantEntityDescriptionSkillTool(
                tools, operations, identity, max_result_bytes,
                tool_authorize);
            if (include_schema) {
                registerTenantCollectionDescriptionSkillTool(
                    tools, db, identity, schema_collection,
                    max_result_bytes, tool_authorize);
            }
        });
}

} // namespace themis::server
