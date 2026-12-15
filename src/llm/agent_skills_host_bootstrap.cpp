/**
 * @file agent_skills_host_bootstrap.cpp
 * @brief Configuration and lifecycle implementation for Agent Skills hosts.
 */

#include "llm/agent_skills_host_bootstrap.h"

#include "utils/error_registry.h"

#include <exception>
#include <limits>
#include <optional>
#include <utility>

namespace themis::llm {
namespace {

using ::themis::errors::ErrorCode;

[[nodiscard]] ::themis::Error configError(std::string message) {
    return ::themis::Error(
        ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
        "llm.agent_skills: " + std::move(message));
}

[[nodiscard]] bool parsePositiveSize(
    const nlohmann::json& config,
    const char* key,
    std::size_t& destination,
    std::string& error) {
    const auto iterator = config.find(key);
    if (iterator == config.end() || iterator->is_null()) {
        return true;
    }
    if (!iterator->is_number_unsigned() && !iterator->is_number_integer()) {
        error = std::string(key) + " must be a positive integer";
        return false;
    }
    std::uint64_t value = 0;
    if (iterator->is_number_unsigned()) {
        value = iterator->get<std::uint64_t>();
    } else {
        const auto signed_value = iterator->get<std::int64_t>();
        if (signed_value <= 0) {
            error = std::string(key) + " must be a positive integer";
            return false;
        }
        value = static_cast<std::uint64_t>(signed_value);
    }
    if (value > std::numeric_limits<std::size_t>::max()) {
        error = std::string(key) + " exceeds the host size limit";
        return false;
    }
    destination = static_cast<std::size_t>(value);
    if (destination == 0) {
        error = std::string(key) + " must be a positive integer";
        return false;
    }
    return true;
}

struct ParsedConfig {
    AgentSkillsHostConfig config;
    AgentSkillsHostDiagnostics diagnostics;
    std::optional<::themis::Error> error;
};

[[nodiscard]] ParsedConfig parseConfig(
    const nlohmann::json& server_config) {
    ParsedConfig parsed;
    if (!server_config.is_object()) {
        parsed.error = configError("top-level configuration must be an object");
        parsed.diagnostics.enabled = true;
        parsed.diagnostics.state = AgentSkillsHostState::Unavailable;
        parsed.diagnostics.last_error_code =
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
        parsed.diagnostics.last_error = parsed.error->message();
        return parsed;
    }

    const auto llm_iterator = server_config.find("llm");
    if (llm_iterator == server_config.end() || llm_iterator->is_null()) {
        return parsed;
    }
    if (!llm_iterator->is_object()) {
        parsed.error = configError("llm must be an object");
    } else {
        const auto skills_iterator = llm_iterator->find("agent_skills");
        if (skills_iterator == llm_iterator->end() ||
            skills_iterator->is_null()) {
            return parsed;
        }
        parsed.diagnostics.config_present = true;
        if (!skills_iterator->is_object()) {
            parsed.error = configError("llm.agent_skills must be an object");
        } else {
            const auto& skills = *skills_iterator;
            if (const auto iterator = skills.find("enabled");
                iterator != skills.end()) {
                if (!iterator->is_boolean()) {
                    parsed.error = configError("enabled must be a boolean");
                } else {
                    parsed.config.enabled = iterator->get<bool>();
                }
            }
            if (!parsed.error) {
                parsed.diagnostics.enabled = parsed.config.enabled;
            }
            if (!parsed.error) {
                if (const auto iterator =
                        skills.find("http_execution_enabled");
                    iterator != skills.end()) {
                    if (!iterator->is_boolean()) {
                        parsed.error = configError(
                            "http_execution_enabled must be a boolean");
                    } else {
                        parsed.config.http_execution_enabled =
                            iterator->get<bool>();
                    }
                }
                parsed.diagnostics.http_execution_enabled =
                    parsed.config.http_execution_enabled;
                if (parsed.config.http_execution_enabled &&
                    !parsed.config.enabled) {
                    parsed.error = configError(
                        "http_execution_enabled requires enabled=true");
                }
            }
            if (!parsed.error) {
                std::string limit_error;
                (void)parsePositiveSize(
                    skills, "http_max_result_bytes",
                    parsed.config.http_max_result_bytes, limit_error);
                if (!limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                } else if (parsed.config.http_max_result_bytes > 1024 * 1024) {
                    parsed.error = configError(
                        "http_max_result_bytes must not exceed 1048576");
                }
                parsed.diagnostics.http_max_result_bytes =
                    parsed.config.http_max_result_bytes;
            }
            if (!parsed.error) {
                if (const auto iterator =
                        skills.find("http_governance_key_id");
                    iterator != skills.end()) {
                    if (!iterator->is_string()) {
                        parsed.error = configError(
                            "http_governance_key_id must be a string");
                    } else {
                        parsed.config.http_governance_key_id =
                            iterator->get<std::string>();
                    }
                }
                parsed.diagnostics.http_governance_key_id =
                    parsed.config.http_governance_key_id;
                if (parsed.config.http_execution_enabled &&
                    parsed.config.http_governance_key_id.empty()) {
                    parsed.error = configError(
                        "http_execution_enabled requires a non-empty http_governance_key_id");
                }
            }
            if (parsed.config.enabled && !parsed.error) {
                if (const auto iterator =
                        skills.find("startup_failure_policy");
                    iterator != skills.end()) {
                    if (!iterator->is_string()) {
                        parsed.error = configError(
                            "startup_failure_policy must be 'required' or 'optional'");
                    } else if (*iterator == "optional") {
                        parsed.config.startup_failure_policy =
                            AgentSkillsStartupFailurePolicy::Optional;
                    } else if (*iterator != "required") {
                        parsed.error = configError(
                            "startup_failure_policy must be 'required' or 'optional'");
                    }
                }

                if (parsed.error) {
                    parsed.diagnostics.failure_policy =
                        parsed.config.startup_failure_policy;
                }
                if (const auto iterator = skills.find("root");
                    !parsed.error &&
                    (iterator == skills.end() ||
                     !iterator->is_string() ||
                     iterator->get_ref<const std::string&>().empty())) {
                    parsed.error =
                        configError("enabled is true but root is not a non-empty string");
                } else if (!parsed.error) {
                    const auto& root = iterator->get_ref<const std::string&>();
                    if (root.find('\0') != std::string::npos) {
                        parsed.error = configError("root must not contain NUL");
                    } else {
                        try {
                            parsed.config.configured_root =
                                std::filesystem::path(
                                    std::u8string(root.begin(), root.end()));
                            parsed.config.registry_options.roots = {
                                parsed.config.configured_root};
                            parsed.diagnostics.configured_root =
                                parsed.config.configured_root;
                        } catch (const std::filesystem::filesystem_error&) {
                            parsed.error = configError("root is not a valid UTF-8 path");
                        }
                    }
                }

                if (!parsed.error) {
                    if (const auto iterator =
                            skills.find("use_platform_packaged_root");
                        iterator != skills.end()) {
                        if (!iterator->is_boolean()) {
                            parsed.error = configError(
                                "use_platform_packaged_root must be a boolean");
                        } else {
                            parsed.config.use_platform_packaged_root =
                                iterator->get<bool>();
                        }
                    }
                }

                std::string limit_error;
                if (!parsed.error) {
                    (void)parsePositiveSize(
                        skills, "max_frontmatter_bytes",
                        parsed.config.registry_options.max_frontmatter_bytes,
                        limit_error);
                }
                if (!parsed.error && !limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                }
                if (!parsed.error) {
                    (void)parsePositiveSize(
                        skills, "max_instruction_bytes",
                        parsed.config.registry_options.max_instruction_bytes,
                        limit_error);
                }
                if (!parsed.error && !limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                }
                if (!parsed.error) {
                    (void)parsePositiveSize(
                        skills, "max_resource_bytes",
                        parsed.config.registry_options.max_resource_bytes,
                        limit_error);
                }
                if (!parsed.error && !limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                }
                if (!parsed.error) {
                    (void)parsePositiveSize(
                        skills, "max_entries_scanned",
                        parsed.config.registry_options.max_entries_scanned,
                        limit_error);
                }
                if (!parsed.error && !limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                }
                if (!parsed.error) {
                    (void)parsePositiveSize(
                        skills, "max_total_manifest_bytes",
                        parsed.config.registry_options.max_total_manifest_bytes,
                        limit_error);
                }
                if (!parsed.error && !limit_error.empty()) {
                    parsed.error = configError(std::move(limit_error));
                }
            }
        }
    }

    parsed.diagnostics.failure_policy =
        parsed.config.startup_failure_policy;
    parsed.diagnostics.platform_packaged_root_override =
        parsed.config.use_platform_packaged_root;
    if (parsed.error) {
        parsed.diagnostics.state = AgentSkillsHostState::Unavailable;
        parsed.diagnostics.last_error_code =
            static_cast<int>(parsed.error->code());
        parsed.diagnostics.last_error = parsed.error->message();
        // Malformed agent-skills-related configuration is a host readiness
        // failure, even when the enabled flag itself could not be parsed.
        parsed.diagnostics.enabled = true;
    }
    return parsed;
}

} // namespace

const std::filesystem::path& AgentSkillsPlatformRoots::current() const noexcept {
#ifdef _WIN32
    return windows;
#else
    return posix;
#endif
}

const char* AgentSkillsHostConfig::failurePolicyName() const noexcept {
    switch (startup_failure_policy) {
        case AgentSkillsStartupFailurePolicy::Optional:
            return "optional";
        case AgentSkillsStartupFailurePolicy::Required:
        default:
            return "required";
    }
}

AgentSkillsHost::AgentSkillsHost(
    ConstructionTag,
    AgentSkillsHostConfig config,
    AgentSkillsHostDiagnostics diagnostics,
    std::shared_ptr<SkillRegistry> registry)
    : config_(std::move(config)),
      registry_(std::move(registry)),
      diagnostics_(std::move(diagnostics)) {
}

AgentSkillsHost::~AgentSkillsHost() {
    shutdown();
}

std::shared_ptr<AgentSkillsHost> AgentSkillsHost::make(
    AgentSkillsHostConfig config,
    AgentSkillsHostDiagnostics diagnostics,
    std::shared_ptr<SkillRegistry> registry) {
    return std::make_shared<AgentSkillsHost>(
        ConstructionTag{}, std::move(config), std::move(diagnostics),
        std::move(registry));
}

::themis::Result<std::size_t> AgentSkillsHost::refresh() {
    std::lock_guard lock(mutex_);
    if (diagnostics_.state == AgentSkillsHostState::Stopped) {
        return ::themis::Err<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "llm.agent_skills: host is stopped");
    }
    auto refreshed = registry_->refresh();
    if (!refreshed) {
        diagnostics_.state = AgentSkillsHostState::Unavailable;
        diagnostics_.last_error_code =
            static_cast<int>(refreshed.error().code());
        diagnostics_.last_error = refreshed.error().message();
        return ::tl::unexpected(refreshed.error());
    }
    diagnostics_.state = AgentSkillsHostState::Ready;
    diagnostics_.discovered_packages = *refreshed;
    ++diagnostics_.successful_refreshes;
    diagnostics_.last_error_code = 0;
    diagnostics_.last_error.clear();
    return refreshed;
}

void AgentSkillsHost::shutdown() noexcept {
    std::lock_guard lock(mutex_);
    diagnostics_.state = AgentSkillsHostState::Stopped;
}

std::shared_ptr<SkillRegistry> AgentSkillsHost::registry() const noexcept {
    return registry_;
}

AgentSkillsHostDiagnostics AgentSkillsHost::diagnostics() const {
    std::lock_guard lock(mutex_);
    return diagnostics_;
}

AgentSkillsHostBootstrapResult bootstrapAgentSkillsHost(
    const nlohmann::json& server_config,
    const AgentSkillsPlatformRoots& platform_roots) {
    auto parsed = parseConfig(server_config);
    AgentSkillsHostBootstrapResult result;
    result.diagnostics = parsed.diagnostics;
    if (parsed.error || !parsed.config.enabled) {
        return result;
    }

    auto config = parsed.config;
    if (config.use_platform_packaged_root) {
        result.diagnostics.platform_packaged_root = platform_roots.current();
        if (result.diagnostics.platform_packaged_root.empty()) {
            const auto error = configError(
                "use_platform_packaged_root is true but the current platform packaged root was not supplied");
            result.diagnostics.state = AgentSkillsHostState::Unavailable;
            result.diagnostics.last_error_code = static_cast<int>(error.code());
            result.diagnostics.last_error = error.message();
            return result;
        }
        result.diagnostics.effective_root =
            result.diagnostics.platform_packaged_root;
        config.registry_options.roots = {result.diagnostics.effective_root};
    } else {
        result.diagnostics.effective_root = config.configured_root;
    }

    auto registry =
        std::make_shared<SkillRegistry>(std::move(config.registry_options));
    result.host = AgentSkillsHost::make(
        std::move(config), result.diagnostics, std::move(registry));
    if (!result.host) {
        result.diagnostics.state = AgentSkillsHostState::Unavailable;
        result.diagnostics.last_error_code =
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
        result.diagnostics.last_error =
            "llm.agent_skills: could not allocate the host";
        return result;
    }
    const auto refreshed = result.host->refresh();
    result.diagnostics = result.host->diagnostics();
    if (!refreshed &&
        result.diagnostics.failure_policy ==
            AgentSkillsStartupFailurePolicy::Required) {
        result.host.reset();
    }
    return result;
}

} // namespace themis::llm
