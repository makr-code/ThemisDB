/**
 * @file skill_mode_policy.h
 * @brief Restrict an orchestrator mode pack for a selected-skill execution.
 */
#pragma once

#include "llm/ai_orchestrator.h"
#include "utils/expected.h"

#include <span>
#include <string_view>

namespace themis::llm {

/**
 * @brief Restrict a validated mode pack to one read-only skill mode.
 *
 * The result contains only the unique Agentic mode. Its allowed tools are
 * the intersection of its original allow/deny policy and the three skill
 * catalog tools; retrieval is disabled and the existing token budget is
 * capped at 512. The deny list and stricter existing budgets are retained.
 * Additional tools are available only through the explicit overload.
 *
 * @param pack Host-validated mode pack; not modified or retained.
 * @return Restricted copy, or an invalid-argument error if the pack has no
 *         unique Agentic mode, an empty mode ID, or invalid execution budgets.
 * @note This restriction does not register tools, authenticate a caller,
 *       issue grants, or revalidate policy. The host must enforce those
 *       separately. `OrchestratorContext::max_tokens` can override the mode
 *       budget; the host must also bound or omit that override. The function
 *       is safe to call concurrently with immutable input and does not
 *       execute inference or access storage.
 */
[[nodiscard]] ::themis::Result<ModePack> restrictToSkillMode(
    const ModePack& pack);

/**
 * @brief Restrict a mode and admit only named, already-authorized data tools.
 * @param pack Host-validated mode pack; not modified or retained.
 * @param additional_tools Exact delegated tool names requested by a trusted
 *        host adapter. They are admitted only if the original mode allows them
 *        and does not deny them.
 * @return Restricted copy, or an error when a requested tool is duplicate,
 *         a catalog tool, not specifically allowed, denied, or invalid.
 * @note This does not register a handler or grant a delegation capability.
 *       Wildcard syntax in `additional_tools` is rejected.
 */
[[nodiscard]] ::themis::Result<ModePack> restrictToSkillMode(
    const ModePack& pack,
    std::span<const std::string_view> additional_tools);

} // namespace themis::llm
