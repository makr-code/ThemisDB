/**
 * @file agent_skills_host_runtime.h
 * @brief Process-owned Agent Skills runtime composed from a validated mode pack.
 */
#pragma once

#include "llm/agent_skills_host_bootstrap.h"
#include "llm/ai_orchestrator.h"
#include "llm/mode_spec_bootstrap.h"
#include "llm/skill_selection_association.h"
#include "utils/expected.h"

#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace themis::llm {

/** @brief Lifecycle state of the process-owned Agent Skills runtime. */
enum class AgentSkillsHostRuntimeState {
    Disabled,
    Ready,
    Unavailable,
    Stopped
};

/** @brief Immutable diagnostic copy for Agent Skills catalog and runtime activation. */
struct AgentSkillsHostRuntimeDiagnostics {
    AgentSkillsHostDiagnostics catalog;
    AgentSkillsHostRuntimeState state = AgentSkillsHostRuntimeState::Disabled;
    ModeSpecBootstrapResult::Status mode_spec_status =
        ModeSpecBootstrapResult::Status::NotConfigured;
    ModeSpecBootstrapResult::Source mode_spec_source =
        ModeSpecBootstrapResult::Source::None;
    std::string mode_spec_path;
    std::string mode_spec_error;
    int last_error_code = 0;
    std::string last_error;

    /// @brief True only after a successful initial refresh and mode-spec activation.
    [[nodiscard]] bool ready() const noexcept {
        return state == AgentSkillsHostRuntimeState::Ready;
    }

    /// @brief Whether the configured failure policy blocks process readiness.
    [[nodiscard]] bool blocksReadiness() const noexcept {
        return state == AgentSkillsHostRuntimeState::Unavailable &&
               catalog.failure_policy == AgentSkillsStartupFailurePolicy::Required;
    }
};

struct AgentSkillsHostRuntimeBootstrapResult;

/**
 * @brief Owns a catalog, validated mode pack, issuer, and in-process orchestrators.
 *
 * The base orchestrator is created only from a successfully loaded and validated
 * `ModePack`. Skill tools are never registered on that base orchestrator. A
 * trusted C++ host may activate one selected association through
 * `activateSelection()`, which creates and fully registers a separate
 * orchestrator from the same validated pack before publishing it. Tool JSON does
 * not supply principal, tenant, selected name, root, or revision identity.
 *
 * No network listener or MCP bridge is attached by this class.
 *
 * @thread_safety Bootstrap, refresh, activation, diagnostics, and shutdown are
 *                serialized. Returned orchestrator pointers are borrowed and
 *                remain valid only while the runtime remains alive and active.
 */
class AgentSkillsHostRuntime final {
private:
    struct ConstructionTag {};

public:
    /// @internal Construction token is private to the bootstrap factory.
    AgentSkillsHostRuntime(
        ConstructionTag,
        std::shared_ptr<AgentSkillsHost> host,
        std::optional<ModePack> mode_pack,
        AgentSkillsHostRuntimeDiagnostics diagnostics);

    AgentSkillsHostRuntime(const AgentSkillsHostRuntime&) = delete;
    AgentSkillsHostRuntime& operator=(const AgentSkillsHostRuntime&) = delete;
    AgentSkillsHostRuntime(AgentSkillsHostRuntime&&) = delete;
    AgentSkillsHostRuntime& operator=(AgentSkillsHostRuntime&&) = delete;
    ~AgentSkillsHostRuntime();

    /**
     * @brief Refresh the catalog and activate the base orchestrator if now ready.
     * @return Package count or a typed catalog/runtime error.
     */
    [[nodiscard]] ::themis::Result<std::size_t> refresh();

    /**
     * @brief Create a host-selected read-only skill orchestrator.
     *
     * The request must already originate in authenticated host state. The
     * runtime issues and revalidates the association through its retained
     * `SkillSelectionIssuer`, constructs an AIOrchestrator from the validated
     * pack, registers all three read-only tools, and publishes it only after
     * every step succeeds.
     *
     * @param request Trusted principal/tenant, selection, mode, policy and
     *        monotonic evaluation inputs. Model/tool JSON must not populate it.
     * @return Opaque selection handle, or a typed failure.
     */
    [[nodiscard]] ::themis::Result<SkillSelectionHandle> activateSelection(
        SkillSelectionRequest request);

    /**
     * @brief Create an isolated orchestrator for one authenticated skill request.
     * @param request Host-owned selection, principal, tenant, and allow decision.
     *        The runtime resolves the sole configured Agentic mode itself.
     * @return A fresh orchestrator, or a typed error if the runtime, mode,
     *         selected package, or read-only tool registration is unavailable.
     * @note The returned orchestrator is owned by the caller and is not
     *       published as shared runtime state. Its mode disables retrieval,
     *       allows only `list_skills`, `load_skill`, and
     *       `read_skill_resource`, and caps output at 512 tokens. Concurrent
     *       callers receive independent tool registries and selections.
     */
    [[nodiscard]] ::themis::Result<std::unique_ptr<AIOrchestrator>>
    createSelectionOrchestrator(SkillSelectionRequest request);

    /** @brief Borrow the validated-pack base orchestrator; null while unavailable. */
    [[nodiscard]] AIOrchestrator* orchestrator() const;

    /** @brief Borrow the currently active selection-bound orchestrator; null if absent. */
    [[nodiscard]] AIOrchestrator* selectedOrchestrator() const;

    /// @brief Borrow the retained host-owned selection issuer.
    [[nodiscard]] SkillSelectionIssuer& selectionIssuer() noexcept;

    /// Bind the exact process runtime provider used by selected skills.
    void setRuntimeSlotManager(
        std::shared_ptr<RuntimeSlotManager> runtime,
        std::string runtime_slot_id);
    [[nodiscard]] std::shared_ptr<RuntimeSlotManager>
    runtimeSlotManager() const noexcept;

    /** @brief Return the process-owned catalog host, which is never network-exposed. */
    [[nodiscard]] std::shared_ptr<AgentSkillsHost> catalogHost() const noexcept;

    /// @brief Return a copy of current runtime and catalog diagnostics.
    [[nodiscard]] AgentSkillsHostRuntimeDiagnostics diagnostics() const;

    /** @brief Stop the host and destroy process-owned orchestrators. */
    void shutdown() noexcept;

private:
    friend AgentSkillsHostRuntimeBootstrapResult bootstrapAgentSkillsHostRuntime(
        const nlohmann::json&, const AgentSkillsPlatformRoots&,
        const std::optional<std::string>&);

    void activateBaseOrchestratorLocked();
    std::shared_ptr<AgentSkillsHost> host_;
    std::optional<ModePack> mode_pack_;
    std::unique_ptr<AIOrchestrator> base_orchestrator_;
    std::unique_ptr<AIOrchestrator> selected_orchestrator_;
    std::optional<SkillSelectionAssociation> selection_;
    std::unique_ptr<SkillSelectionIssuer> issuer_;
    std::shared_ptr<RuntimeSlotManager> runtime_slot_manager_;
    std::string runtime_slot_id_;
    mutable std::mutex mutex_;
    AgentSkillsHostRuntimeDiagnostics diagnostics_;
    bool stopped_ = false;
};

/**
 * @brief Result of catalog bootstrap plus validated mode-spec activation.
 *
 * Disabled configuration is inert. Required catalog or mode-spec activation
 * failures return no runtime and block startup. Optional failures retain an
 * unavailable host for diagnostics and explicit retry, without blocking startup.
 */
struct AgentSkillsHostRuntimeBootstrapResult {
    AgentSkillsHostRuntimeDiagnostics diagnostics;
    std::shared_ptr<AgentSkillsHostRuntime> runtime;

    /// @brief True when the caller may continue process startup.
    [[nodiscard]] bool startupAllowed() const noexcept {
        return !diagnostics.blocksReadiness();
    }
};

/**
 * @brief Bootstrap the process-owned Agent Skills host from explicit config.
 *
 * The function first applies `bootstrapAgentSkillsHost()`, including its
 * synchronous initial refresh. For an enabled host it then resolves, loads and
 * validates the mode spec through `loadModeSpecForServer()`. A required failure
 * leaves no runtime; an optional failure may retain an unavailable runtime.
 *
 * @param server_config Parsed top-level ThemisDB configuration.
 * @param platform_roots Explicit packaging paths; no fallback roots are searched.
 * @param mode_spec_cli_override Optional `--mode-spec` value.
 * @return Runtime activation state. No network or MCP exposure is performed.
 */
[[nodiscard]] AgentSkillsHostRuntimeBootstrapResult
bootstrapAgentSkillsHostRuntime(
    const nlohmann::json& server_config,
    const AgentSkillsPlatformRoots& platform_roots = {},
    const std::optional<std::string>& mode_spec_cli_override = std::nullopt);

} // namespace themis::llm
