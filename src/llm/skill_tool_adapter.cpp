/**
 * @file skill_tool_adapter.cpp
 * @brief Expose explicitly selected skill packages through the LLM tool registry.
 */
#include "llm/skill_tool_adapter.h"
#include "llm/ai_orchestrator.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <stdexcept>

namespace themis::llm {
namespace {
using ::themis::errors::ErrorCode;

[[nodiscard]] nlohmann::json toolError(const ::themis::Error& error) {
    return {
        {"error", error.message()},
        {"error_code", static_cast<int>(error.code())},
    };
}

[[nodiscard]] bool hasOnlyKeys(
    const nlohmann::json& args,
    std::initializer_list<std::string_view> allowed_keys) {
    if (!args.is_object()) {
        return false;
    }
    for (auto iterator = args.begin(); iterator != args.end(); ++iterator) {
        if (std::none_of(
                allowed_keys.begin(), allowed_keys.end(),
                [&](std::string_view key) {
                    return iterator.key() == key;
                })) {
            return false;
        }
    }
    return true;
}
} // namespace

void registerSkillTools(ToolRegistry& tools,
                        std::shared_ptr<SkillRegistry> skills) {
    if (!skills) {
        throw std::invalid_argument("registerSkillTools requires a SkillRegistry");
    }

    constexpr std::array<std::string_view, 3> names{
        "list_skills", "load_skill", "read_skill_resource"};
    for (const auto name : names) {
        if (tools.getSpec(std::string(name)).has_value()) {
            throw std::invalid_argument(
                "registerSkillTools tool name is already registered");
        }
    }

    ToolSpec list_spec;
    list_spec.name = "list_skills";
    list_spec.description =
        "List available Agent Skill names and descriptions without loading instructions.";
    list_spec.args_schema = {
        {"type", "object"},
        {"properties", json::object()},
        {"additionalProperties", false},
    };
    tools.registerTool(list_spec, [skills](const json& args, const ModeSpec&) {
        if (!hasOnlyKeys(args, {})) {
            return toolError(::themis::Error(
                ErrorCode::ERR_TOOL_INVALID_INPUT,
                "list_skills requires an object with no properties"));
        }
        auto result = skills->list();
        if (!result) {
            return toolError(result.error());
        }
        json items = json::array();
        for (const auto& skill : *result) {
            items.push_back({
                {"name", skill.name},
                {"description", skill.description},
                {"revision_sha256", skill.revision_sha256},
            });
        }
        return json{{"skills", std::move(items)}};
    });

    ToolSpec load_spec;
    load_spec.name = "load_skill";
    load_spec.description =
        "Load the full instructions for one discovered Agent Skill by exact name.";
    load_spec.args_schema = {
        {"type", "object"},
        {"properties", {{"name", {{"type", "string"}}}}},
        {"required", json::array({"name"})},
        {"additionalProperties", false},
    };
    tools.registerTool(load_spec, [skills](const json& args, const ModeSpec&) {
        if (!hasOnlyKeys(args, {"name"}) || args.size() != 1 ||
            !args.contains("name") ||
            !args["name"].is_string()) {
            return toolError(::themis::Error(
                ErrorCode::ERR_TOOL_INVALID_INPUT, "load_skill requires a string name"));
        }
        const auto& name = args["name"].get_ref<const std::string&>();
        auto result = skills->load(name);
        if (!result) {
            return toolError(result.error());
        }
        return json{
            {"name", result->descriptor.name},
            {"description", result->descriptor.description},
            {"revision_sha256", result->descriptor.revision_sha256},
            {"instructions", result->instructions},
        };
    });

    ToolSpec resource_spec;
    resource_spec.name = "read_skill_resource";
    resource_spec.description =
        "Read one UTF-8 resource file beneath a discovered Agent Skill package.";
    resource_spec.args_schema = {
        {"type", "object"},
        {"properties",
         {
             {"name", {{"type", "string"}}},
             {"path", {{"type", "string"}}},
         }},
        {"required", json::array({"name", "path"})},
        {"additionalProperties", false},
    };
    tools.registerTool(resource_spec, [skills](const json& args, const ModeSpec&) {
        if (!hasOnlyKeys(args, {"name", "path"}) || args.size() != 2 ||
            !args.contains("name") ||
            !args["name"].is_string() || !args.contains("path") ||
            !args["path"].is_string()) {
            return toolError(::themis::Error(
                ErrorCode::ERR_TOOL_INVALID_INPUT,
                "read_skill_resource requires string name and path"));
        }
        const auto& name = args["name"].get_ref<const std::string&>();
        const auto& path = args["path"].get_ref<const std::string&>();
        auto result = skills->readResourceWithRevision(name, path);
        if (!result) {
            return toolError(result.error());
        }
        return json{
            {"name", name},
            {"path", path},
            {"content", result->content},
            {"manifest_sha256", result->manifest_sha256},
            {"resource_sha256", result->resource_sha256},
        };
    });
}

} // namespace themis::llm
