/**
 * @file model_router.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/model_router.h"
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <spdlog/spdlog.h>

namespace themis {
namespace llm {

// ═══════════════════════════════════════════════════════════
// Private helpers
// ═══════════════════════════════════════════════════════════

/**
 * @brief static
 * @param[in] rule Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: reserve(), size(), emplace_back(), what().
 */
std::vector<std::regex> ModelRouter::compilePatterns(const RoutingRule& rule) {
    std::vector<std::regex> compiled = {};

    compiled.reserve(rule.prompt_patterns.size());
    for (const auto& pattern : rule.prompt_patterns) {
        try {
            compiled.emplace_back(pattern,
                std::regex_constants::ECMAScript | std::regex_constants::icase);
        } catch (const std::regex_error& e) {
            throw std::invalid_argument(
                "Invalid regex in routing rule '" + rule.id + "': " + e.what());
        }
    }
    return compiled;
}

/**
 * @brief static
 * @param[in] cr Input parameter.
 * @param[in] prompt Input parameter.
 * @param[in] tags Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::regex_search(), empty(), matchesAnyPattern(), matchesAnyTag(), matchesAllPatterns(), matchesAllTags().
 */
bool ModelRouter::evaluate(const CompiledRule& cr,
                            const std::string& prompt,
                            const std::vector<std::string>& tags) {
    const RoutingRule& rule = cr.rule;
    const bool any_mode = (rule.match_mode == RoutingRule::MatchMode::ANY);

    // Helper: check prompt patterns
    auto matchesAnyPattern = [&]() -> bool {
        for (const auto& re : cr.compiled_patterns) {
            if (std::regex_search(prompt, re)) {
              return true;
            }
        }
        return false;
    };
    auto matchesAllPatterns = [&]() -> bool {
        for (const auto& re : cr.compiled_patterns) {
            if (!std::regex_search(prompt, re)) {
              return false;
            }
        }
        return true;
    };

    // Helper: check metadata tags
    auto matchesAnyTag = [&]() -> bool {
        for (const auto& required : rule.metadata_tags) {
            for (const auto& t : tags) {
                if (t == required) {
                  return true;
                }
            }
        }
        return false;
    };
    auto matchesAllTags = [&]() -> bool {
        for (const auto& required : rule.metadata_tags) {
            bool found = false;
            for (const auto& t : tags) {
                if (t == required) { found = true; break; }
            }
            if (!found) {
              return false;
            }
        }
        return true;
    };

    const bool has_patterns = !cr.compiled_patterns.empty();
    const bool has_tags     = !rule.metadata_tags.empty();

    if (any_mode) {
        if (has_patterns && matchesAnyPattern()) {
          return true;
        }
        if (has_tags     && matchesAnyTag()) {
          return true;
        }
        return false;
    } else {
        // ALL mode: every non-empty criterion group must fully match
        if (has_patterns && !matchesAllPatterns()) {
          return false;
        }
        if (has_tags     && !matchesAllTags()) {
          return false;
        }
        return true;
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Public API ═══════════════════════════════════════════════════════════
 * @param[in] rule Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), compilePatterns(), lk(), std::move(), std::stable_sort(), begin(), end(), spdlog::debug().
 */

void ModelRouter::addRule(const RoutingRule& rule) {
    if (rule.id.empty()) {
        throw std::invalid_argument("RoutingRule::id must not be empty");
    }
    if (rule.target_model_id.empty()) {
        throw std::invalid_argument("RoutingRule::target_model_id must not be empty");
    }
    if (rule.prompt_patterns.empty() && rule.metadata_tags.empty()) {
        throw std::invalid_argument(
            "RoutingRule '" + rule.id + "' must specify at least one prompt_pattern or metadata_tag");
    }

    // Compile before acquiring the lock (throws on invalid regex)
    std::vector<std::regex> compiled = compilePatterns(rule);

    std::lock_guard<std::mutex> lk(mutex_);

    // Replace existing rule with the same id
    for (auto& cr : rules_) {
        if (cr.rule.id == rule.id) {
            cr.rule = rule;
            cr.compiled_patterns = std::move(compiled);
            // Re-sort to account for possible priority change
            std::stable_sort(rules_.begin(), rules_.end(),
                [](const CompiledRule& a, const CompiledRule& b) {
                    return a.rule.priority > b.rule.priority;
                });
            spdlog::debug("ModelRouter: updated rule '{}' -> model '{}'",
                          rule.id, rule.target_model_id);
            return;
        }
    }

    // Insert new rule and keep sorted by priority (descending, stable)
    CompiledRule cr{ rule, std::move(compiled) };
    auto pos = std::lower_bound(rules_.begin(), rules_.end(), cr,
        [](const CompiledRule& a, const CompiledRule& b) {
            return a.rule.priority > b.rule.priority;
        });
    rules_.insert(pos, std::move(cr));

    spdlog::debug("ModelRouter: added rule '{}' (priority={}) -> model '{}'",
                  rule.id, rule.priority, rule.target_model_id);
}

/**
 * @brief Remove Rule.
 * @param[in] rule_id Identifier of the rule.
 * @return True when the operation succeeds.
 * @details Calls: lk(), std::find_if(), begin(), end(), erase(), spdlog::debug().
 */
bool ModelRouter::removeRule(const std::string& rule_id) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = std::find_if(rules_.begin(), rules_.end(),
        [&](const CompiledRule& cr) { return cr.rule.id == rule_id; });
    if (it == rules_.end()) {
      return false;
    }
    rules_.erase(it);
    spdlog::debug("ModelRouter: removed rule '{}'", rule_id);
    return true;
}

std::vector<RoutingRule> ModelRouter::getRules() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<RoutingRule> out = {};

    out.reserve(rules_.size());
    for (const auto& cr : rules_) {
      out.push_back(cr.rule);
    }
    return out;
}

/**
 * @brief Clear Rules.
 * @details Calls: lk(), clear(), spdlog::debug().
 */
void ModelRouter::clearRules() {
    std::lock_guard<std::mutex> lk(mutex_);
    rules_.clear();
    spdlog::debug("ModelRouter: all rules cleared");
}

size_t ModelRouter::ruleCount() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return rules_.size();
}

RoutingResult ModelRouter::route(const std::string& prompt,
                                  const nlohmann::json& metadata) const {
    // Extract tags from metadata["tags"] (array of strings)
    std::vector<std::string> tags = {};

    if (metadata.is_object() && metadata.contains("tags")) {
        const auto& jtags = metadata.at("tags");
        if (jtags.is_array()) {
            for (const auto& t : jtags) {
                if (t.is_string()) {
                  tags.push_back(t.get<std::string>());
                }
            }
        }
    }

    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    for (const auto& cr : rules_) {
        if (evaluate(cr, prompt, tags)) {
            spdlog::debug("ModelRouter: rule '{}' matched -> model '{}'",
                          cr.rule.id, cr.rule.target_model_id);
            return { cr.rule.target_model_id, cr.rule.id, true };
        }
    }
    return {};  // no match
}

void ModelRouter::registerCapabilityManifest(
    const nlohmann::json& manifest_json,
    const std::string& expected_artifact_sha256,
    std::uint64_t now_unix_ms) {
    if (now_unix_ms == 0) {
        now_unix_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }
    auto manifest =
        ModelCapabilityManifest::fromJson(manifest_json, now_unix_ms);
    if (!expected_artifact_sha256.empty() &&
        expected_artifact_sha256 != manifest.artifact_sha256) {
        throw ModelContractError(ModelContractErrorCode::DigestMismatch,
                                 "Registered model artifact digest does not match the manifest");
    }

    std::lock_guard<std::mutex> lk(mutex_);
    for (const auto& existing : capability_manifests_) {
        if (existing.model_id == manifest.model_id) {
            const auto same = existing.toJson() == manifest.toJson();
            throw ModelContractError(
                same ? ModelContractErrorCode::DuplicateModelId
                     : ModelContractErrorCode::ConflictingManifest,
                same ? "Duplicate capability manifest model ID"
                     : "Conflicting capability manifests for model ID '" +
                           manifest.model_id + "'");
        }
    }
    capability_manifests_.push_back(std::move(manifest));
}

void ModelRouter::replaceCapabilityManifest(
    const std::string& previous_model_id,
    const nlohmann::json& manifest_json,
    const std::string& expected_artifact_sha256,
    std::uint64_t now_unix_ms) {
    if (now_unix_ms == 0) {
        now_unix_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }
    auto replacement =
        ModelCapabilityManifest::fromJson(manifest_json, now_unix_ms);
    if (!expected_artifact_sha256.empty() &&
        expected_artifact_sha256 != replacement.artifact_sha256) {
        throw ModelContractError(ModelContractErrorCode::DigestMismatch,
                                 "Registered model artifact digest does not match the manifest");
    }

    std::lock_guard<std::mutex> lk(mutex_);
    const auto previous = std::find_if(
        capability_manifests_.begin(), capability_manifests_.end(),
        [&](const auto& manifest) { return manifest.model_id == previous_model_id; });
    if (previous == capability_manifests_.end()) {
        throw ModelContractError(ModelContractErrorCode::UnsupportedCapability,
                                 "Previous capability manifest is not registered");
    }
    for (const auto& existing : capability_manifests_) {
        if (&existing == &*previous) continue;
        if (existing.model_id == replacement.model_id) {
            throw ModelContractError(
                ModelContractErrorCode::ConflictingManifest,
                "Conflicting capability manifests for model ID '" +
                    replacement.model_id + "'");
        }
    }
    *previous = std::move(replacement);
}

bool ModelRouter::unregisterCapabilityManifest(const std::string& model_id) {
    std::lock_guard<std::mutex> lk(mutex_);
    const auto it = std::find_if(
        capability_manifests_.begin(), capability_manifests_.end(),
        [&](const auto& manifest) { return manifest.model_id == model_id; });
    if (it == capability_manifests_.end()) return false;
    capability_manifests_.erase(it);
    return true;
}

void ModelRouter::registerSelectionProfile(const ModelSelectionProfile& profile) {
    profile.validate();
    std::lock_guard<std::mutex> lk(mutex_);
    const auto [it, inserted] =
        selection_profiles_.emplace(profile.profile_id, profile);
    if (!inserted) {
        if (it->second.toJson() == profile.toJson()) {
            throw ModelContractError(ModelContractErrorCode::DuplicateModelId,
                                     "Duplicate selection profile ID");
        }
        throw ModelContractError(ModelContractErrorCode::ConflictingManifest,
                                 "Conflicting selection profiles for ID '" +
                                     profile.profile_id + "'");
    }
}

bool ModelRouter::unregisterSelectionProfile(const std::string& profile_id) {
    std::lock_guard<std::mutex> lk(mutex_);
    return selection_profiles_.erase(profile_id) != 0;
}

void ModelRouter::registerPluginCapabilityManifest(
    const ILLMPlugin& plugin,
    const std::string& expected_artifact_sha256,
    std::uint64_t now_unix_ms) {
    if (now_unix_ms == 0) {
        now_unix_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }
    const auto extension = parsePluginCapabilityManifestV1(plugin, now_unix_ms);
    if (!extension) {
        throw ModelContractError(
            ModelContractErrorCode::UnsupportedCapability,
            "Plugin does not implement ILLMPluginCapabilityExtensionV1");
    }
    registerCapabilityManifest(
        extension->toJson(), expected_artifact_sha256, now_unix_ms);
}

ModelSelectionDecision ModelRouter::select(
    const ModelSelectionProfile& profile,
    const ModelHostInventory& inventory,
    const std::string& prompt,
    const nlohmann::json& metadata) const {
    const auto rule = route(prompt, metadata);
    std::optional<std::string> rule_model_id;
    if (rule.matched) {
        rule_model_id = rule.model_id;
    }

    std::vector<ModelCapabilityManifest> manifests;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        manifests = capability_manifests_;
    }
    auto decision =
        ModelSelectionPolicy::select(profile, inventory, manifests, rule_model_id);
    if (decision.selected || profile.fallback_profile_id.empty()) {
        return decision;
    }

    ModelSelectionProfile fallback;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        const auto it = selection_profiles_.find(profile.fallback_profile_id);
        if (it == selection_profiles_.end()) {
            decision.attempted_fallback_profile_id = profile.fallback_profile_id;
            decision.fallback_reason =
                "named fallback profile is not registered: " +
                profile.fallback_profile_id;
            decision.reason += "; " + decision.fallback_reason;
            return decision;
        }
        fallback = it->second;
    }
    if (fallback.profile_id != profile.fallback_profile_id) {
        decision.attempted_fallback_profile_id = profile.fallback_profile_id;
        decision.fallback_reason = "named fallback profile identity mismatch";
        decision.reason += "; " + decision.fallback_reason;
        return decision;
    }

    // A primary routing rule constrains only the primary profile.  The
    // explicitly named fallback has its own pinned candidate set and must not
    // inherit a rule target that it did not authorize.
    auto fallback_decision =
        ModelSelectionPolicy::select(fallback, inventory, manifests);
    const auto primary_reason =
        toString(decision.reason_code) + std::string(": ") + decision.reason;
    fallback_decision.attempted_fallback_profile_id = profile.fallback_profile_id;
    fallback_decision.fallback_reason = primary_reason;
    if (fallback_decision.selected && fallback_decision.plan) {
        fallback_decision.plan->fallback_from_profile_id = profile.profile_id;
        fallback_decision.plan->fallback_reason = primary_reason;
        fallback_decision.reason =
            "selected explicitly named fallback profile '" +
            fallback.profile_id + "' after " + primary_reason;
    } else {
        fallback_decision.reason =
            primary_reason + "; named fallback '" + fallback.profile_id +
            "' rejected: " + fallback_decision.reason;
    }
    return fallback_decision;
}

} // namespace llm
} // namespace themis
