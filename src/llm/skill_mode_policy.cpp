/**
 * @file skill_mode_policy.cpp
 * @brief Attenuation of an existing orchestrator mode for skill execution.
 */
#include "llm/skill_mode_policy.h"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace themis::llm {

::themis::Result<ModePack> restrictToSkillMode(const ModePack& pack) {
    return restrictToSkillMode(pack, {});
}

::themis::Result<ModePack> restrictToSkillMode(
    const ModePack& pack,
    std::span<const std::string_view> additional_tools) {
    const ModeSpec* selected = nullptr;
    for (const auto& mode : pack.modes) {
        if (mode.mode_id != ModeId::Agentic) {
            continue;
        }
        if (selected != nullptr) {
            return ::themis::Err<ModePack>(
                errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
                "skill execution requires exactly one Agentic mode");
        }
        selected = &mode;
    }
    if (selected == nullptr || selected->id.empty() ||
        selected->budgets.max_tokens <= 0 ||
        selected->budgets.timeout_ms <= 0 ||
        selected->budgets.max_retries < 0) {
        return ::themis::Err<ModePack>(
            errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "skill execution requires a unique Agentic mode with valid budgets");
    }

    constexpr std::array<std::string_view, 3> skill_tools{
        "list_skills", "load_skill", "read_skill_resource"};
    auto mode = *selected;
    mode.tools_allowed.clear();
    const auto contains = [](const auto& values, std::string_view name) {
        return std::any_of(values.begin(), values.end(),
                           [name](const auto& value) { return value == name; });
    };
    for (const auto name : skill_tools) {
        if (!contains(selected->tools_denied, name) &&
            (contains(selected->tools_allowed, "*") ||
             contains(selected->tools_allowed, name))) {
            mode.tools_allowed.emplace_back(name);
        }
    }
    std::set<std::string_view> admitted;
    for (const auto name : additional_tools) {
        if (name.empty() || name == "*" ||
            !admitted.insert(name).second ||
            contains(skill_tools, name) ||
            contains(selected->tools_denied, name) ||
            !contains(selected->tools_allowed, name)) {
            return ::themis::Err<ModePack>(
                errors::ErrorCode::ERR_QUERY_ACCESS_DENIED,
                "skill execution requested an additional tool outside the mode policy");
        }
        mode.tools_allowed.emplace_back(name);
    }
    mode.retrieval.enabled = false;
    mode.budgets.max_tokens = std::min(mode.budgets.max_tokens, 512);

    auto restricted = pack;
    restricted.default_mode = mode.id;
    restricted.modes = {std::move(mode)};
    std::erase_if(restricted.tools, [&](const ToolSpec& tool) {
        return !contains(restricted.modes.front().tools_allowed, tool.name);
    });
    return restricted;
}

} // namespace themis::llm
