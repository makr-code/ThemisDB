#pragma once

/**
 * @file model_router.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/llm_plugin_interface.h"
#include "llm/inference_placement_plan.h"

#include <regex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis {
namespace llm {

struct RoutingRule {
    /**
     * @brief Routing Rule.
     * @return Return value.
     */
    virtual ~RoutingRule() = default;
    std::string id;

    int priority = 0;

    std::string target_model_id;

    std::vector<std::string> prompt_patterns;

    std::vector<std::string> metadata_tags;

    enum class MatchMode {
        ANY, ///< Rule matches when at least one pattern or tag matches.
        ALL  ///< Rule matches only when every pattern and every tag matches.
    };
    MatchMode match_mode = MatchMode::ANY;

    std::string description;
};

struct RoutingResult {
    std::string model_id;
    std::string rule_id;
    bool matched = false;
};

class ModelRouter {
public:
    ModelRouter() = default;

    /**
     * @brief Add Rule.
     * @param[in] rule Input parameter.
     */
    void addRule(const RoutingRule& rule);

    /**
     * @brief Remove Rule.
     * @param[in] rule_id Identifier of the rule.
     * @return True when the operation succeeds.
     */
    bool removeRule(const std::string& rule_id);

    /**
     * @brief Get Rules.
     * @return Return value.
     */
    std::vector<RoutingRule> getRules() const;

    /**
     * @brief Clear Rules.
     */
    void clearRules();

    /**
     * @brief Route.
     * @param[in] prompt Input parameter.
     * @param[in] metadata Input parameter.
     * @return Return value.
     */
    RoutingResult route(const std::string& prompt,
                        const nlohmann::json& metadata) const;

    /**
     * @brief Register one immutable capability manifest.
     * @param manifest_json Strict v1 manifest JSON.
     * @param expected_artifact_sha256 Exact observed artifact digest, when available.
     * @param now_unix_ms Registration time for stale-manifest validation; zero uses the current system time.
     * @throws ModelContractError for malformed, stale, mismatched or duplicate/conflicting data.
     * @thread_safety Serialized with other routing mutations.
     */
    void registerCapabilityManifest(
        const nlohmann::json& manifest_json,
        const std::string& expected_artifact_sha256 = {},
        std::uint64_t now_unix_ms = 0);

    /**
     * @brief Atomically replace the manifest owned by one registration.
     * @param previous_model_id Manifest model ID currently owned by the caller.
     * @param manifest_json New strict v1 manifest JSON.
     * @param expected_artifact_sha256 Exact observed digest, when available.
     * @param now_unix_ms Registration time; zero uses the current system time.
     * @throws ModelContractError if replacement validation or ownership fails.
     */
    void replaceCapabilityManifest(
        const std::string& previous_model_id,
        const nlohmann::json& manifest_json,
        const std::string& expected_artifact_sha256 = {},
        std::uint64_t now_unix_ms = 0);

    /// @return True when the owned manifest was present and removed.
    bool unregisterCapabilityManifest(const std::string& model_id);

    /**
     * @brief Register an immutable named profile usable only as an explicit fallback.
     * @throws ModelContractError for invalid or conflicting profile IDs.
     */
    void registerSelectionProfile(const ModelSelectionProfile& profile);

    /// @return True when the named profile was removed.
    bool unregisterSelectionProfile(const std::string& profile_id);

    /**
     * @brief Register a manifest supplied through a plugin's v1 extension.
     * @param plugin Source-safe v1 capability provider.
     * @param expected_artifact_sha256 Exact observed digest, when known.
     * @throws ModelContractError if the extension is absent, malformed, stale or conflicts.
     * @param now_unix_ms Registration time; zero uses the current system time.
     */
    void registerPluginCapabilityManifest(
        const ILLMPlugin& plugin,
        const std::string& expected_artifact_sha256 = {},
        std::uint64_t now_unix_ms = 0);

    /**
     * @brief Select using a pinned profile and registered immutable manifests.
     * @return Typed success or explicit unsupported/infeasible decision.
     * @note Matching rule routing is only a candidate constraint. A failed rule
     *       target never falls through to another model.
     */
    [[nodiscard]] ModelSelectionDecision select(
        const ModelSelectionProfile& profile,
        const ModelHostInventory& inventory,
        const std::string& prompt,
        const nlohmann::json& metadata) const;

    /**
     * @brief Rule Count.
     * @return Return value.
     */
    size_t ruleCount() const;

private:
    struct CompiledRule {
        RoutingRule             rule;
        std::vector<std::regex> compiled_patterns;
    };

    /**
     * @brief Compile Patterns.
     * @param[in] rule Input parameter.
     * @return Return value.
     */
    static std::vector<std::regex> compilePatterns(const RoutingRule& rule);

    /**
     * @brief Evaluate.
     * @param[in] cr Input parameter.
     * @param[in] prompt Input parameter.
     * @param[in] tags Input parameter.
     * @return True when the operation succeeds.
     */
    static bool evaluate(const CompiledRule& cr,
                         const std::string& prompt,
                         const std::vector<std::string>& tags);

    mutable std::mutex mutex_;
    std::vector<CompiledRule> rules_;
    std::vector<ModelCapabilityManifest> capability_manifests_;
    std::unordered_map<std::string, ModelSelectionProfile> selection_profiles_;
};

} // namespace llm
} // namespace themis
