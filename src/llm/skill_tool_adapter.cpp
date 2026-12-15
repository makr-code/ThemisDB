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
        {"properties",
         {
             {"name", {{"type", "string"}}},
             {"revision_sha256",
              {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}},
         }},
        {"required", json::array({"name"})},
        {"additionalProperties", false},
    };
    tools.registerTool(load_spec, [skills](const json& args, const ModeSpec&) {
        if (!hasOnlyKeys(args, {"name", "revision_sha256"}) ||
            (args.size() != 1 && args.size() != 2) ||
            !args.contains("name") ||
            !args["name"].is_string() ||
            (args.contains("revision_sha256") &&
             !args["revision_sha256"].is_string())) {
            return toolError(::themis::Error(
                ErrorCode::ERR_TOOL_INVALID_INPUT,
                "load_skill requires a string name and optional string revision"));
        }
        const auto& name = args["name"].get_ref<const std::string&>();
        auto result = args.contains("revision_sha256")
            ? skills->load(
                  name,
                  args["revision_sha256"].get_ref<const std::string&>())
            : skills->load(name);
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
             {"revision_sha256",
              {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}},
         }},
        {"required", json::array({"name", "path"})},
        {"additionalProperties", false},
    };
    tools.registerTool(resource_spec, [skills](const json& args, const ModeSpec&) {
        if (!hasOnlyKeys(args, {"name", "path", "revision_sha256"}) ||
            (args.size() != 2 && args.size() != 3) ||
            !args.contains("name") ||
            !args["name"].is_string() || !args.contains("path") ||
            !args["path"].is_string() ||
            (args.contains("revision_sha256") &&
             !args["revision_sha256"].is_string())) {
            return toolError(::themis::Error(
                ErrorCode::ERR_TOOL_INVALID_INPUT,
                "read_skill_resource requires string name/path and optional string revision"));
        }
        const auto& name = args["name"].get_ref<const std::string&>();
        const auto& path = args["path"].get_ref<const std::string&>();
        auto result = args.contains("revision_sha256")
            ? skills->readResourceWithRevision(
                  name, path,
                  args["revision_sha256"].get_ref<const std::string&>())
            : skills->readResourceWithRevision(name, path);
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

void registerSelectedSkillTools(
    ToolRegistry& tools,
    std::shared_ptr<SkillRegistry> skills,
    const SkillSelectionIssuer& issuer,
    SkillSelectionAssociation selection) {
    if (!skills) {
        throw std::invalid_argument(
            "registerSelectedSkillTools requires a SkillRegistry");
    }

    constexpr std::array<std::string_view, 3> names{
        "list_skills", "load_skill", "read_skill_resource"};
    for (const auto name : names) {
        if (tools.getSpec(std::string(name)).has_value()) {
            throw std::invalid_argument(
                "registerSelectedSkillTools tool name is already registered");
        }
    }
    const auto issued_content = issuer.revalidate(selection);
    if (!issued_content) {
        throw std::invalid_argument(
            "registerSelectedSkillTools selection is not valid for its issuer");
    }

    ToolSpec list_spec;
    list_spec.name = "list_skills";
    list_spec.description =
        "List metadata for the one Agent Skill selected by the trusted host.";
    list_spec.args_schema = {
        {"type", "object"},
        {"properties", json::object()},
        {"additionalProperties", false},
    };
    tools.registerTool(
        list_spec,
        [skills, issuer, selection](const json& args, const ModeSpec&) {
            if (!hasOnlyKeys(args, {})) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_TOOL_INVALID_INPUT,
                    "list_skills requires an object with no properties"));
            }
            const auto content = issuer.revalidate(selection);
            if (!content) {
                return toolError(content.error());
            }
            const auto catalog = skills->list();
            if (!catalog) {
                return toolError(catalog.error());
            }
            const auto descriptor = std::find_if(
                catalog->begin(), catalog->end(),
                [&](const SkillDescriptor& candidate) {
                    return candidate.name == selection.name() &&
                           candidate.package_root ==
                               selection.packageRoot() &&
                           candidate.revision_sha256 ==
                               selection.manifestRevisionSha256();
                });
            if (descriptor == catalog->end()) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                    "selected skill is no longer in the pinned catalog"));
            }
            json items = json::array();
            items.push_back({
                {"name", descriptor->name},
                {"description", descriptor->description},
                {"revision_sha256", descriptor->revision_sha256},
            });
            return json{{"skills", std::move(items)}};
        });

    ToolSpec load_spec;
    load_spec.name = "load_skill";
    load_spec.description =
        "Load instructions for the Agent Skill already selected by the trusted host.";
    load_spec.args_schema = {
        {"type", "object"},
        {"properties", json::object()},
        {"additionalProperties", false},
    };
    tools.registerTool(
        load_spec,
        [issuer, selection](const json& args, const ModeSpec&) {
            if (!hasOnlyKeys(args, {})) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_TOOL_INVALID_INPUT,
                    "load_skill accepts no caller-selected arguments"));
            }
            const auto content = issuer.revalidate(selection);
            if (!content) {
                return toolError(content.error());
            }
            if (!content->document) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                    "selected skill instructions are unavailable"));
            }
            return json{
                {"name", content->document->descriptor.name},
                {"description", content->document->descriptor.description},
                {"revision_sha256",
                 content->document->descriptor.revision_sha256},
                {"instructions", content->document->instructions},
            };
        });

    ToolSpec resource_spec;
    resource_spec.name = "read_skill_resource";
    resource_spec.description =
        "Read one UTF-8 resource beneath the host-selected Agent Skill package.";
    resource_spec.args_schema = {
        {"type", "object"},
        {"properties", {{"path", {{"type", "string"}}}}},
        {"required", json::array({"path"})},
        {"additionalProperties", false},
    };
    tools.registerTool(
        resource_spec,
        [skills, issuer, selection](const json& args, const ModeSpec&) {
            if (!hasOnlyKeys(args, {"path"}) || args.size() != 1 ||
                !args.contains("path") || !args["path"].is_string()) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_TOOL_INVALID_INPUT,
                    "read_skill_resource requires only a string path"));
            }

            const auto& path = args["path"].get_ref<const std::string&>();
            if (selection.resourcePath() &&
                path != *selection.resourcePath()) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_TOOL_INVALID_INPUT,
                    "read_skill_resource path does not match the host selection"));
            }
            if (selection.resourcePath()) {
                const auto content = issuer.revalidate(selection);
                if (!content) {
                    return toolError(content.error());
                }
                if (!content->resource) {
                    return toolError(::themis::Error(
                        ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                        "selected skill resource is unavailable"));
                }
                return json{
                    {"name", selection.name()},
                    {"path", *selection.resourcePath()},
                    {"content", content->resource->content},
                    {"manifest_sha256", selection.manifestRevisionSha256()},
                    {"resource_sha256",
                     *selection.resourceRevisionSha256()},
                };
            }

            const auto current_resource = skills->readResourceWithRevision(
                selection.name(), path,
                selection.manifestRevisionSha256());
            if (!current_resource) {
                return toolError(current_resource.error());
            }

            SkillSelectionRequest resource_request;
            resource_request.package_root = selection.packageRoot();
            resource_request.name = selection.name();
            resource_request.manifest_revision_sha256 =
                selection.manifestRevisionSha256();
            resource_request.resource_path = path;
            resource_request.resource_revision_sha256 =
                current_resource->resource_sha256;
            resource_request.authenticated_principal =
                selection.authenticatedPrincipal();
            resource_request.tenant = selection.tenant();
            resource_request.resolved_mode = selection.resolvedMode();
            resource_request.policy_decision = selection.policyDecision();
            resource_request.evaluated_at = selection.evaluatedAt();

            const auto resource_selection =
                issuer.issue(std::move(resource_request));
            if (!resource_selection) {
                return toolError(resource_selection.error());
            }
            const auto content = issuer.revalidate(*resource_selection);
            if (!content) {
                return toolError(content.error());
            }
            if (!content->resource) {
                return toolError(::themis::Error(
                    ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                    "selected skill resource is unavailable"));
            }
            return json{
                {"name", selection.name()},
                {"path", *resource_selection->resourcePath()},
                {"content", content->resource->content},
                {"manifest_sha256",
                 selection.manifestRevisionSha256()},
                {"resource_sha256",
                 *resource_selection->resourceRevisionSha256()},
            };
        });
}

} // namespace themis::llm
