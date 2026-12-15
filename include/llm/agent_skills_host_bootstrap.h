/**
 * @file agent_skills_host_bootstrap.h
 * @brief Configuration and lifecycle helper for an opt-in Agent Skills host.
 */
#pragma once

#include "agent_skills/skill_registry.h"
#include "utils/expected.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

namespace themis::llm {

/**
 * @brief Platform roots supplied by the packaging host.
 *
 * The bootstrap helper never derives or searches fallback roots. A packaged
 * root is selected only when `llm.agent_skills.use_platform_packaged_root`
 * is explicitly true and the current platform's supplied path is non-empty.
 */
struct AgentSkillsPlatformRoots {
    std::filesystem::path windows;
    std::filesystem::path posix;

    /// @brief Return the root for the current compilation platform.
    [[nodiscard]] const std::filesystem::path& current() const noexcept;
};

/** @brief Startup treatment for a configured but unavailable skill catalog. */
enum class AgentSkillsStartupFailurePolicy {
    Required, ///< Failure blocks host readiness.
    Optional  ///< Failure is diagnosed and leaves readiness unavailable without blocking startup.
};

/**
 * @brief Parsed `llm.agent_skills` configuration.
 * @note Defaults are inert: disabled, required startup policy, and no packaged-root override.
 */
struct AgentSkillsHostConfig {
    bool enabled = false;
    std::filesystem::path configured_root;
    bool use_platform_packaged_root = false;
    /// Opt-in production HTTP execution; requires a ready catalog and mode spec.
    bool http_execution_enabled = false;
    /// Maximum admitted entity result bytes; startup rejects values above 1 MiB.
    std::size_t http_max_result_bytes = 256 * 1024;
    std::string http_governance_key_id;
    AgentSkillsStartupFailurePolicy startup_failure_policy =
        AgentSkillsStartupFailurePolicy::Required;
    SkillRegistryOptions registry_options;

    /// @brief Human-readable name of the selected startup failure policy.
    [[nodiscard]] const char* failurePolicyName() const noexcept;
};

/** @brief Lifecycle state of an Agent Skills host catalog. */
enum class AgentSkillsHostState {
    Disabled,
    Ready,
    Unavailable,
    Stopped
};

/**
 * @brief Immutable snapshot of host configuration and lifecycle diagnostics.
 *
 * Paths are reported exactly as accepted by the bootstrap helper. No hidden
 * search or compatibility fallback is represented.
 */
struct AgentSkillsHostDiagnostics {
    bool config_present = false;
    bool enabled = false;
    AgentSkillsHostState state = AgentSkillsHostState::Disabled;
    AgentSkillsStartupFailurePolicy failure_policy =
        AgentSkillsStartupFailurePolicy::Required;
    std::filesystem::path configured_root;
    std::filesystem::path platform_packaged_root;
    std::filesystem::path effective_root;
    bool platform_packaged_root_override = false;
    bool http_execution_enabled = false;
    std::size_t http_max_result_bytes = 256 * 1024;
    std::string http_governance_key_id;
    std::size_t discovered_packages = 0;
    std::size_t successful_refreshes = 0;
    int last_error_code = 0;
    std::string last_error;

    /// @brief A ready catalog has completed at least one successful refresh.
    [[nodiscard]] bool ready() const noexcept {
        return state == AgentSkillsHostState::Ready;
    }

    /// @brief Whether this state blocks the hosting server's readiness.
    [[nodiscard]] bool blocksReadiness() const noexcept {
        return enabled && state == AgentSkillsHostState::Unavailable &&
               failure_policy == AgentSkillsStartupFailurePolicy::Required;
    }
};

struct AgentSkillsHostBootstrapResult;

/**
 * @brief Owns one skill catalog and serializes host-requested refreshes.
 *
 * Construction is performed by `bootstrapAgentSkillsHost()` so readiness can
 * only become true after the initial refresh succeeds. The class creates no
 * watcher, thread, timer, or fallback search.
 *
 * @thread_safety Diagnostics and explicit refresh calls are thread-safe.
 *                Concurrent refresh requests execute serially.
 */
class AgentSkillsHost {
private:
    struct ConstructionTag {};

public:
    /// @internal Construction token is private to the bootstrap factory.
    AgentSkillsHost(ConstructionTag tag,
                    AgentSkillsHostConfig config,
                    AgentSkillsHostDiagnostics diagnostics,
                    std::shared_ptr<SkillRegistry> registry);

    AgentSkillsHost(const AgentSkillsHost&) = delete;
    AgentSkillsHost& operator=(const AgentSkillsHost&) = delete;
    AgentSkillsHost(AgentSkillsHost&&) = delete;
    AgentSkillsHost& operator=(AgentSkillsHost&&) = delete;
    /** @brief Stop the host when its owner releases it. */
    ~AgentSkillsHost();

    /**
     * @brief Perform one explicit, serialized catalog refresh.
     * @return Discovered package count or a typed registry/lifecycle error.
     * @post On success readiness becomes true; on failure a previous successful
     *       registry snapshot remains usable.
     */
    [[nodiscard]] ::themis::Result<std::size_t> refresh();

    /** @brief Mark the host stopped and reject subsequent refresh requests. */
    void shutdown() noexcept;

    /// @brief Return the shared registry for explicit future host-tool wiring.
    [[nodiscard]] std::shared_ptr<SkillRegistry> registry() const noexcept;

    /// @brief Return a copy of current configuration and lifecycle diagnostics.
    [[nodiscard]] AgentSkillsHostDiagnostics diagnostics() const;

private:
    friend AgentSkillsHostBootstrapResult bootstrapAgentSkillsHost(
        const nlohmann::json&, const AgentSkillsPlatformRoots&);

    [[nodiscard]] static std::shared_ptr<AgentSkillsHost> make(
        AgentSkillsHostConfig config,
        AgentSkillsHostDiagnostics diagnostics,
        std::shared_ptr<SkillRegistry> registry);

    const AgentSkillsHostConfig config_;
    std::shared_ptr<SkillRegistry> registry_;
    mutable std::mutex mutex_;
    AgentSkillsHostDiagnostics diagnostics_;
};

/**
 * @brief Result of applying `llm.agent_skills` and the initial refresh.
 *
 * A disabled or optional-unavailable result never blocks startup. A required
 * failure blocks readiness and retains its config/path diagnostic. The host
 * is absent for disabled or configuration/required failures and present for a
 * ready or optional-unavailable catalog.
 */
struct AgentSkillsHostBootstrapResult {
    AgentSkillsHostDiagnostics diagnostics;
    std::shared_ptr<AgentSkillsHost> host;

    /// @brief True when the caller may continue host startup.
    [[nodiscard]] bool startupAllowed() const noexcept {
        return !diagnostics.blocksReadiness();
    }
};

/**
 * @brief Parse and bootstrap the configured Agent Skills catalog.
 *
 * Configuration contract:
 * - absent `llm` or `llm.agent_skills`: disabled;
 * - `enabled` is boolean and defaults to false;
 * - when enabled, `root` is a required non-empty explicit UTF-8 path without NUL;
 * - `use_platform_packaged_root` defaults to false and, only when true,
 *   replaces the canonical root with the current host-supplied packaged path;
 * - `startup_failure_policy` is `required` (default) or `optional`;
 * - registry byte/scan limits are accepted only as positive JSON integers.
 *
 * The initial `SkillRegistry::refresh()` completes synchronously. No readiness
 * transition occurs before it succeeds. Invalid configuration is reported as
 * `ERR_UTIL_INVALID_ARGUMENT`; registry refresh failures retain their typed
 * error code in diagnostics.
 *
 * @param server_config Parsed top-level ThemisDB configuration.
 * @param platform_roots Canonical packaging locations supplied by the host;
 *        they are consulted only after an explicit opt-in.
 * @return Bootstrap status; configuration and registry errors are reported in
 *         diagnostics.
 * @throws std::bad_alloc if allocation fails.
 * @note The caller must protect the configured root against untrusted writes.
 *       A successful bootstrap does not authorize or expose any tools.
 */
[[nodiscard]] AgentSkillsHostBootstrapResult bootstrapAgentSkillsHost(
    const nlohmann::json& server_config,
    const AgentSkillsPlatformRoots& platform_roots = {});

} // namespace themis::llm
