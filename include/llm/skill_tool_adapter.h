/**
 * @file skill_tool_adapter.h
 * @brief Optional LLM tool adapter for the Agent Skills registry.
 */
#pragma once

#include "agent_skills/skill_registry.h"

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
 *       list/load/resource handlers reject extra JSON fields because the
 *       declared tool schemas set additionalProperties to false.
 */
void registerSkillTools(ToolRegistry& tools,
                        std::shared_ptr<SkillRegistry> skills);

} // namespace themis::llm
