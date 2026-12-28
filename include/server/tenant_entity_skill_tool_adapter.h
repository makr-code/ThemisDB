/**
 * @file tenant_entity_skill_tool_adapter.h
 * @brief Delegated, tenant-bound single-entity read tool for Agent Skills.
 */
#pragma once

#include "llm/skill_delegation_context.h"
#include "llm/selected_skill_tool_adapter.h"
#include "server/tenant_entity_operation_service.h"

#include <cstddef>
#include <memory>

namespace themis::llm {
class ToolRegistry;
}

namespace themis::server {

/**
 * @brief Register a read-only delegated entity tool with fixed identity.
 * @param tools Trusted tool registry owned by one orchestrator execution.
 * @param operations Tenant operation service retained for handler lifetime.
 * @param identity Trusted identity from the same authenticated request as the
 *        delegation context, including its credential revision handle.
 * @param max_result_bytes Per-result storage and JSON byte ceiling; must be
 *        between 1 and 1 MiB.
 * @param authorize Current host policy callback. It is checked with the exact
 *        tool invocation and canonical collection resource before and after the
 *        provider read.
 * @throws std::invalid_argument for unavailable dependencies, malformed
 *         identity, a zero/oversized limit or a registered tool-name conflict.
 * @note The model supplies only `collection` and `primary_key`; it cannot
 *       select principal, tenant, credential or limits. The handler checks an
 *       exact `entity.read` capability for the canonical tenant collection and
 *       charges candidate/content budgets. It is not registered by the server
 *       bootstrap and creates no HTTP route.
 */
void registerTenantEntityReadSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<TenantEntityOperationService> operations,
    TenantEntityOperationService::Identity identity,
    std::size_t max_result_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize);

/**
 * @brief Register a delegated tool that exposes one entity's field shape only.
 * @param tools Trusted request-scoped registry.
 * @param operations Tenant operation service retained for handler lifetime.
 * @param identity Fixed authenticated identity and credential revision.
 * @param max_result_bytes Maximum source JSON and shape-result bytes.
 * @param authorize Current host policy callback checked around the source read.
 * @throws std::invalid_argument for invalid dependencies, bounds or conflicts.
 * @note The result contains sorted field names and JSON type names only. Scalar
 *       and encrypted values are never copied into the tool response.
 */
void registerTenantEntityDescriptionSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<TenantEntityOperationService> operations,
    TenantEntityOperationService::Identity identity,
    std::size_t max_result_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize);

/**
 * @brief Register a bounded, tenant-prefix collection shape discovery tool.
 * @param db Open database; only the exact tenant/collection relational prefix is scanned.
 * @param tenant_id Fixed authenticated tenant.
 * @param collection Fixed authorized logical collection.
 * @param authorize Current exact `tool.invoke` and `entity.read` authorizer.
 * @param max_source_bytes Aggregate source-value byte ceiling, at most 1 MiB.
 * @throws std::invalid_argument for invalid dependencies, bounds or conflicts.
 * @note Scans at most 64 entities, accepts only valid JSON/BaseEntity values,
 *       and returns sorted field/type metadata without values or ciphertext.
 */
void registerTenantCollectionDescriptionSkillTool(
    llm::ToolRegistry& tools,
    std::shared_ptr<RocksDBWrapper> db,
    TenantEntityOperationService::Identity identity,
    std::string collection,
    std::size_t max_source_bytes,
    llm::SkillDelegationContext::PermissionAuthorizer authorize);

/**
 * @brief Compose a one-shot selected-skill execution with the fixed entity tool.
 * @param pack Host-validated mode pack; `read_tenant_entity` must be explicitly
 *        allowed and not denied in its single Agentic mode.
 * @param identity Trusted middleware identity. It must equal selection and context.
 * @param operations Tenant operation service retained by the execution.
 * @return Execution or an explicit mode, policy, identity or registration error.
 * @throws std::bad_alloc If execution allocation fails.
 * @note This helper does not bind the server to an HTTP route, acquire an
 *       inference plugin lease beyond the supplied shared owner, or authorize
 *       any collection by itself. The delegation must already contain exact
 *       `tool.invoke:read_tenant_entity` and collection `entity.read` grants.
 */
[[nodiscard]] Result<std::unique_ptr<llm::SelectedSkillExecution>>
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
    std::string schema_collection = {},
    std::shared_ptr<RocksDBWrapper> db = {});

} // namespace themis::server
