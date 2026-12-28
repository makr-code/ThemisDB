/**
 * @file selected_skill_tool_adapter.h
 * @brief Delegated access to one host-selected Agent Skill artifact.
 */
#pragma once

#include "llm/ai_orchestrator.h"
#include "llm/skill_selection_association.h"

#include <atomic>
#include <functional>
#include <span>
#include <string_view>

namespace themis::llm {

/**
 * @brief Register a delegated tool for one pinned host-selected artifact.
 *
 * A manifest selection registers `load_skill`; a resource selection registers
 * `read_skill_resource`. Neither accepts model-selected names or paths.
 *
 * @param tools Request-scoped registry; its mode must allow the registered tool.
 * @param issuer Issuer that created the selection; retained by the handler.
 * @param selection Exact host-issued manifest or resource selection.
 * @param authorize Current host policy callback, invoked for every required
 *        grant, including `tool.invoke`, at registration and before and after
 *        each bounded read;
 *        it must check revocation and host lifecycle and bind the selected
 *        package root and revisions to the request.
 * @throws std::invalid_argument If policy denies or fails, the callback is
 *         missing, the selection is invalid for the issuer, or the tool name
 *         is already registered.
 * @note Dispatch requires an exact `tool.invoke` grant and an exact
 *       `skill.read` grant for the selected name. A resource also requires
 *       `skill.resource.read` on `<name>/<normalized-relative-path>`.
 *       Principal, tenant and mode must match the selection. This adapter
 *       does not authorize database access. The caller must keep the callback
 *       and its dependencies valid and thread-safe, and register before
 *       publishing the registry to concurrent callers.
 *       Content bytes are charged after bounded registry reads and before
 *       returning data, not as physical storage-I/O admission. Policy checks
 *       are snapshots; atomic revocation requires host-side synchronization.
 */
void registerSelectedSkillTool(
    ToolRegistry& tools,
    SkillSelectionIssuer issuer,
    SkillSelectionAssociation selection,
    SkillDelegationContext::PermissionAuthorizer authorize);

/**
 * @brief Request-scoped one-shot execution of a host-selected skill manifest.
 *
 * This execution never exposes its internal tool registry to model input.
 * The host must authenticate identity, issue the selection and delegation,
 * validate the mode pack, and bind the policy callback to the active host,
 * current credentials and exact selected revisions. The base factory registers
 * no database tool; a host may use the explicit additional-tool factory to
 * compose an exact, mode-admitted delegated provider.
 */
class SelectedSkillExecution final {
private:
    struct ConstructionTag {};

public:
    /// @internal Constructed by create().
    SelectedSkillExecution(ConstructionTag, std::unique_ptr<AIOrchestrator> orchestrator,
                           SkillSelectionAssociation selection,
                           std::shared_ptr<const SkillDelegationContext> context,
                           SkillDelegationContext::PermissionAuthorizer authorize,
                           std::string runtime_slot_id,
                           std::vector<std::string> additional_tools);

    /**
     * @brief Create an isolated, mode-attenuated execution.
     * @param pack Host-validated mode pack containing one Agentic mode.
     * @param issuer Issuer of the manifest selection.
     * @param selection Host-issued manifest selection, not a resource selection.
     * @param context Host-issued exact grants and shared budgets.
     * @param authorize Current host policy callback, valid for the execution.
     * @param runtime Runtime-slot owner retained for exact model routing.
     * @param runtime_slot_id Exact host-selected runtime slot.
     * @return Execution or typed error; never widens the configured mode.
     * @throws std::bad_alloc If allocating the execution fails.
     * @note The mode must already allow `load_skill`. No network route or
     *       database authorization is created by this function.
     */
    [[nodiscard]] static Result<std::unique_ptr<SelectedSkillExecution>> create(
        const ModePack& pack, SkillSelectionIssuer issuer,
        SkillSelectionAssociation selection,
        std::shared_ptr<const SkillDelegationContext> context,
        SkillDelegationContext::PermissionAuthorizer authorize,
        std::shared_ptr<RuntimeSlotManager> runtime,
        std::string runtime_slot_id);

    /**
     * @brief Create an execution with exact, host-registered delegated data tools.
     * @param additional_tools Exact names that the original mode must explicitly
     *        allow and not deny.
     * @param register_tools Trusted host callback registering exactly those
     *        names; ordinary undelegated handlers are not an approved admission.
     * @return Execution or typed error; no rights are widened.
     * @throws std::bad_alloc If allocating the execution fails.
     * @note The context must contain `tool.invoke` for every additional name.
     *       The callback must not add names outside `additional_tools`; detected
     *       name expansion or an ordinary registration fails closed. Current
     *       host policy is rechecked for every admitted tool after inference.
     */
    using DelegatedToolRegistrar = std::function<void(ToolRegistry&)>;
    [[nodiscard]] static Result<std::unique_ptr<SelectedSkillExecution>> create(
        const ModePack& pack, SkillSelectionIssuer issuer,
        SkillSelectionAssociation selection,
        std::shared_ptr<const SkillDelegationContext> context,
        SkillDelegationContext::PermissionAuthorizer authorize,
        std::shared_ptr<RuntimeSlotManager> runtime,
        std::string runtime_slot_id,
        std::span<const std::string_view> additional_tools,
        DelegatedToolRegistrar register_tools);

    /**
     * @brief Run one inference using the current pinned, authorized manifest.
     * @param prompt Nonempty untrusted user request, at most 32 KiB.
     * @param request_id Optional correlation identifier, at most 128 bytes.
     * @return Inference result or explicit failure with no generated content.
     * @note The mode token budget and delegation expiry cannot be overridden
     *       by the caller. The backend receives a deadline but must cooperate
     *       to interrupt inference; late responses are discarded. Skill text
     *       and model output are untrusted and do not confer permissions.
     *       Only the first call is admitted, including on failure.
     */
    [[nodiscard]] OrchestratorResult run(
        std::string_view prompt, std::string_view request_id = {}) const;

private:
    std::unique_ptr<AIOrchestrator> orchestrator_;
    SkillSelectionAssociation selection_;
    std::shared_ptr<const SkillDelegationContext> context_;
    SkillDelegationContext::PermissionAuthorizer authorize_;
    std::string runtime_slot_id_;
    std::vector<std::string> additional_tools_;
    mutable std::atomic_bool used_{false};
};

} // namespace themis::llm
