/**
 * @file skill_tool_adapter.h
 * @brief Optional LLM tool adapter for the Agent Skills registry.
 */
#pragma once

#include "agent_skills/skill_registry.h"
#include "llm/skill_selection_association.h"

#include <memory>

namespace themis::llm {

class ToolRegistry;

/**
 * @brief Register optional skill discovery/loading tools with a ToolRegistry.
 * @param tools Registry that applies the active ModeSpec allow/deny lists.
 * @param skills Shared registry retained by the registered callbacks.
 * @throws std::invalid_argument if skills is null or a skill tool name is
 *         already registered. No tools are registered on a detected conflict.
 * @note The active mode must allow the tools; skill content grants no permissions.
 *       Each list_skills entry includes the discovered manifest's
 *       revision_sha256; it does not pin resources or create an atomic package.
 *       load_skill and read_skill_resource accept that value as an optional
 *       revision_sha256 and reject stale or malformed selections.
 *       list/load/resource handlers reject extra JSON fields because the
 *       declared tool schemas set additionalProperties to false.
 */
void registerSkillTools(ToolRegistry& tools,
                        std::shared_ptr<SkillRegistry> skills);

/**
 * @brief Register read-only skill tools bound to one trusted host selection.
 * @param tools Registry that applies the mode's exact allow/deny list.
 * @param skills Registry used for bounded, revision-pinned package reads.
 * @param issuer The same host-owned issuer that created `selection`.
 * @param selection Host-issued association; package name, root, manifest
 *        revision, principal, and tenant are captured from this value and are
 *        never accepted as tool arguments.
 * @throws std::invalid_argument if `skills` is null or any skill tool name is
 *         already registered. No tools are registered on a detected conflict.
 * @note `list_skills` exposes only the selected package, `load_skill` has no
 *       caller-selected identity, and `read_skill_resource` accepts only a
 *       package-relative path under the same pinned package. If the host
 *       selection binds `resource_path`, the caller path must exactly match
 *       that value and stale bytes are rejected before return. All tools
 *       perform reads only; the mode allowlist remains authoritative.
 */
void registerSelectedSkillTools(
    ToolRegistry& tools,
    std::shared_ptr<SkillRegistry> skills,
    const SkillSelectionIssuer& issuer,
    SkillSelectionAssociation selection);

} // namespace themis::llm
