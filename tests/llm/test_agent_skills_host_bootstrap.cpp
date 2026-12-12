#include "llm/agent_skills_host_bootstrap.h"
#include "llm/agent_skills_host_runtime.h"
#include "utils/error_registry.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;
using themis::errors::ErrorCode;
using themis::llm::AgentSkillsHostState;
using themis::llm::AgentSkillsHostRuntimeState;
using themis::llm::AgentSkillsPlatformRoots;
using themis::llm::AgentSkillsStartupFailurePolicy;
using themis::llm::bootstrapAgentSkillsHost;
using themis::llm::bootstrapAgentSkillsHostRuntime;
using nlohmann::json;

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic_uint64_t sequence{0};
        path_ = fs::temp_directory_path() /
                ("themis_agent_skills_host_" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()) +
                 "_" + std::to_string(sequence.fetch_add(1)));
        fs::create_directories(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    [[nodiscard]] const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void writeSkill(const fs::path& root, std::string name) {
    const auto package = root / name;
    fs::create_directories(package);
    std::ofstream manifest(package / "SKILL.md", std::ios::binary);
    manifest << "---\nname: " << name << "\ndescription: Test skill.\n---\n"
             << "Use only authorized host operations.\n";
}

void writeModeSpec(const fs::path& path) {
    std::ofstream mode(path, std::ios::binary);
    mode << R"yaml(
apiVersion: themis.ai/v1
kind: ThemisModePack
metadata:
  name: agent-skills-host-test
  version: "1.0.0"
default_mode: agentic
tools:
  - name: list_skills
    description: List selected skill
    schema: {type: object}
  - name: load_skill
    description: Load selected skill
    schema: {type: object}
  - name: read_skill_resource
    description: Read selected resource
    schema: {type: object}
modes:
  - id: agentic
    model: default
    tools_allowed: [list_skills, load_skill, read_skill_resource]
    budgets: {max_tokens: 128, timeout_ms: 5000}
)yaml";
}

std::string readFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    EXPECT_TRUE(input.is_open());
    return std::string(std::istreambuf_iterator<char>(input), {});
}

json enabledConfig(const fs::path& root) {
    return {
        {"llm",
         {{"agent_skills",
           {{"enabled", true}, {"root", root.string()}}}}}};
}

json enabledRuntimeConfig(
    const fs::path& root,
    const fs::path& mode_spec) {
    return {
        {"llm",
         {{"agent_skills",
           {{"enabled", true}, {"root", root.string()}}},
          {"orchestrator",
           {{"enabled", true},
            {"mode_spec_path", mode_spec.string()}}}}}};
}

themis::llm::SkillSelectionRequest selectionRequest(
    const themis::llm::SkillDescriptor& descriptor) {
    themis::llm::SkillSelectionRequest request;
    request.package_root = descriptor.package_root;
    request.name = descriptor.name;
    request.manifest_revision_sha256 = descriptor.revision_sha256;
    request.authenticated_principal = "principal-1";
    request.tenant = "tenant-1";
    request.resolved_mode = "agentic";
    request.evaluated_at = std::chrono::steady_clock::now();
    request.policy_decision =
        themis::llm::SkillSelectionPolicyDecision::Allow;
    return request;
}

TEST(AgentSkillsHostBootstrapTest, AbsentAndDefaultConfigurationAreDisabled) {
    const auto absent = bootstrapAgentSkillsHost(json::object());
    EXPECT_TRUE(absent.startupAllowed());
    EXPECT_FALSE(absent.host);
    EXPECT_EQ(absent.diagnostics.state, AgentSkillsHostState::Disabled);
    EXPECT_FALSE(absent.diagnostics.config_present);
    EXPECT_FALSE(absent.diagnostics.enabled);

    const auto explicit_default = bootstrapAgentSkillsHost(
        {{"llm", {{"agent_skills", json::object()}}}});
    EXPECT_TRUE(explicit_default.startupAllowed());
    EXPECT_FALSE(explicit_default.host);
    EXPECT_TRUE(explicit_default.diagnostics.config_present);
    EXPECT_FALSE(explicit_default.diagnostics.enabled);
}

TEST(AgentSkillsHostBootstrapTest, ExplicitRootRefreshesBeforeReadiness) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "host-safety");

    const auto result = bootstrapAgentSkillsHost(
        enabledConfig(temporary.path()));
    ASSERT_TRUE(result.host);
    EXPECT_TRUE(result.startupAllowed());
    EXPECT_TRUE(result.diagnostics.ready());
    EXPECT_EQ(result.diagnostics.discovered_packages, 1u);
    EXPECT_EQ(result.diagnostics.successful_refreshes, 1u);
    EXPECT_EQ(result.diagnostics.effective_root, temporary.path());
    EXPECT_FALSE(result.diagnostics.platform_packaged_root_override);
    ASSERT_TRUE(result.host->registry()->list());
}

TEST(AgentSkillsHostBootstrapTest, RequiredRefreshFailureBlocksStartup) {
    TemporaryDirectory temporary;
    auto config = enabledConfig(temporary.path() / "missing");

    const auto result = bootstrapAgentSkillsHost(config);
    EXPECT_FALSE(result.startupAllowed());
    EXPECT_FALSE(result.host);
    EXPECT_TRUE(result.diagnostics.blocksReadiness());
    EXPECT_EQ(result.diagnostics.last_error_code,
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_IO_FAILED));
    EXPECT_EQ(result.diagnostics.failure_policy,
              AgentSkillsStartupFailurePolicy::Required);
    EXPECT_EQ(result.diagnostics.effective_root,
              temporary.path() / "missing");
}

TEST(AgentSkillsHostBootstrapTest, OptionalRefreshFailureIsDiagnosedAndRecoverable) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    auto config = enabledConfig(root);
    config["llm"]["agent_skills"]["startup_failure_policy"] = "optional";

    const auto result = bootstrapAgentSkillsHost(config);
    ASSERT_TRUE(result.host);
    EXPECT_TRUE(result.startupAllowed());
    EXPECT_FALSE(result.diagnostics.ready());
    EXPECT_EQ(result.diagnostics.state, AgentSkillsHostState::Unavailable);
    EXPECT_FALSE(result.diagnostics.blocksReadiness());

    writeSkill(root, "recovered");
    const auto refreshed = result.host->refresh();
    ASSERT_TRUE(refreshed);
    EXPECT_EQ(*refreshed, 1u);
    EXPECT_TRUE(result.host->diagnostics().ready());
}

TEST(AgentSkillsHostBootstrapTest, PackagedRootRequiresExplicitOptInAndOneSuppliedPath) {
    TemporaryDirectory configured;
    TemporaryDirectory packaged;
    writeSkill(configured.path(), "configured-only");
    writeSkill(packaged.path(), "packaged-only");

    AgentSkillsPlatformRoots roots;
#ifdef _WIN32
    roots.windows = packaged.path();
#else
    roots.posix = packaged.path();
#endif

    auto without_override = enabledConfig(configured.path());
    const auto configured_result =
        bootstrapAgentSkillsHost(without_override, roots);
    ASSERT_TRUE(configured_result.host);
    EXPECT_EQ(configured_result.diagnostics.effective_root, configured.path());
    EXPECT_EQ(configured_result.host->registry()->list()->front().name,
              "configured-only");

    auto with_override = enabledConfig(configured.path());
    with_override["llm"]["agent_skills"]["use_platform_packaged_root"] = true;
    const auto packaged_result =
        bootstrapAgentSkillsHost(with_override, roots);
    ASSERT_TRUE(packaged_result.host);
    EXPECT_TRUE(packaged_result.diagnostics.platform_packaged_root_override);
    EXPECT_EQ(packaged_result.diagnostics.configured_root, configured.path());
    EXPECT_EQ(packaged_result.diagnostics.platform_packaged_root,
              packaged.path());
    EXPECT_EQ(packaged_result.diagnostics.effective_root, packaged.path());
    EXPECT_EQ(packaged_result.host->registry()->list()->front().name,
              "packaged-only");

    const auto no_supplied_path =
        bootstrapAgentSkillsHost(with_override, AgentSkillsPlatformRoots{});
    EXPECT_FALSE(no_supplied_path.host);
    EXPECT_FALSE(no_supplied_path.startupAllowed());
    EXPECT_EQ(no_supplied_path.diagnostics.last_error_code,
              static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT));
    EXPECT_EQ(no_supplied_path.diagnostics.effective_root, fs::path{});
}

TEST(AgentSkillsHostBootstrapTest, InvalidConfigurationAndPathsAreDiagnostic) {
    EXPECT_FALSE(bootstrapAgentSkillsHost(json::array()).startupAllowed());
    EXPECT_FALSE(bootstrapAgentSkillsHost(
                     {{"llm", json::array()}}).startupAllowed());

    const auto missing_root = bootstrapAgentSkillsHost(
        {{"llm", {{"agent_skills", {{"enabled", true}}}}}});
    EXPECT_FALSE(missing_root.startupAllowed());
    EXPECT_NE(missing_root.diagnostics.last_error.find("root"),
              std::string::npos);

    const auto optional_missing_root = bootstrapAgentSkillsHost(
        {{"llm",
          {{"agent_skills",
            {{"enabled", true},
             {"startup_failure_policy", "optional"}}}}}});
    EXPECT_TRUE(optional_missing_root.startupAllowed());
    EXPECT_EQ(optional_missing_root.diagnostics.failure_policy,
              AgentSkillsStartupFailurePolicy::Optional);

    TemporaryDirectory temporary;
    auto bad_limit = enabledConfig(temporary.path());
    bad_limit["llm"]["agent_skills"]["max_entries_scanned"] = 0;
    const auto rejected_limit = bootstrapAgentSkillsHost(bad_limit);
    EXPECT_FALSE(rejected_limit.startupAllowed());
    EXPECT_EQ(rejected_limit.diagnostics.last_error_code,
              static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT));
    EXPECT_NE(rejected_limit.diagnostics.last_error.find(
                  "max_entries_scanned"),
              std::string::npos);
}

TEST(AgentSkillsHostBootstrapTest, MainSchemaAdvertisesOrchestratorAtLlmLevel) {
    const fs::path schema_path =
        fs::path(THEMIS_TEST_REPO_ROOT) /
        "config/schema/themisdb.config.schema.json";
    std::ifstream input(schema_path);
    ASSERT_TRUE(input.is_open());
    const json schema = json::parse(input);
    ASSERT_TRUE(schema["properties"]["llm"]["properties"].contains(
        "orchestrator"));
    EXPECT_TRUE(schema["properties"]["llm"]["properties"]["orchestrator"]
                    ["properties"]
                    .contains("mode_spec_path"));

    const auto& skills =
        schema["properties"]["llm"]["properties"]["agent_skills"];
    for (const auto& clause : skills["allOf"]) {
        EXPECT_FALSE(clause.contains("orchestrator"));
    }
}

TEST(AgentSkillsHostBootstrapTest, RefreshCallsAreSerializedAndShutdownIsTerminal) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "one");
    const auto result =
        bootstrapAgentSkillsHost(enabledConfig(temporary.path()));
    ASSERT_TRUE(result.host);

    std::atomic_size_t failures{0};
    std::vector<std::thread> workers;
    for (std::size_t worker = 0; worker < 8; ++worker) {
        workers.emplace_back([host = result.host, &failures] {
            for (std::size_t attempt = 0; attempt < 10; ++attempt) {
                if (!host->refresh()) {
                    failures.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_EQ(failures.load(std::memory_order_relaxed), 0u);
    EXPECT_EQ(result.host->diagnostics().successful_refreshes, 81u);

    result.host->shutdown();
    EXPECT_EQ(result.host->diagnostics().state, AgentSkillsHostState::Stopped);
    EXPECT_FALSE(result.host->refresh());
    EXPECT_FALSE(result.host->diagnostics().ready());
}

TEST(AgentSkillsHostRuntimeTest, DisabledByDefaultDoesNotRequireModeSpec) {
    const auto runtime = bootstrapAgentSkillsHostRuntime(
        {{"llm",
          {{"agent_skills", {{"enabled", false}}},
           {"orchestrator",
            {{"enabled", true},
             {"mode_spec_path", "missing-mode-spec.yaml"}}}}}});
    EXPECT_TRUE(runtime.startupAllowed());
    EXPECT_FALSE(runtime.runtime);
    EXPECT_EQ(runtime.diagnostics.state,
              AgentSkillsHostRuntimeState::Disabled);
}

TEST(AgentSkillsHostRuntimeTest,
     RequiredRefreshOrModeActivationFailureBlocksReadiness) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "host-safety");
    const auto mode_path = temporary.path() / "mode.yaml";
    writeModeSpec(mode_path);

    auto missing_catalog = enabledRuntimeConfig(
        temporary.path() / "missing", mode_path);
    const auto refresh_failure =
        bootstrapAgentSkillsHostRuntime(missing_catalog);
    EXPECT_FALSE(refresh_failure.startupAllowed());
    EXPECT_FALSE(refresh_failure.runtime);
    EXPECT_TRUE(refresh_failure.diagnostics.blocksReadiness());

    const auto missing_mode = bootstrapAgentSkillsHostRuntime(
        enabledConfig(temporary.path()));
    EXPECT_FALSE(missing_mode.startupAllowed());
    EXPECT_FALSE(missing_mode.runtime);
    EXPECT_EQ(missing_mode.diagnostics.mode_spec_status,
              themis::llm::ModeSpecBootstrapResult::Status::NotConfigured);
}

TEST(AgentSkillsHostRuntimeTest,
     OptionalActivationFailureRemainsUnavailableAndCanContinue) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "host-safety");
    auto config = enabledConfig(temporary.path());
    config["llm"]["agent_skills"]["startup_failure_policy"] = "optional";

    const auto result = bootstrapAgentSkillsHostRuntime(config);
    EXPECT_TRUE(result.startupAllowed());
    ASSERT_TRUE(result.runtime);
    EXPECT_FALSE(result.diagnostics.ready());
    EXPECT_EQ(result.diagnostics.state,
              AgentSkillsHostRuntimeState::Unavailable);
    EXPECT_TRUE(result.runtime->catalogHost());
    EXPECT_EQ(result.runtime->orchestrator(), nullptr);
}

TEST(AgentSkillsHostRuntimeTest,
     SelectionToolsArePublishedAtomicallyAndCauseNoEffects) {
    TemporaryDirectory temporary;
    const auto package = temporary.path() / "host-safety";
    writeSkill(temporary.path(), "host-safety");
    fs::create_directories(package / "references");
    std::ofstream resource(package / "references" / "scope.md",
                           std::ios::binary);
    resource << "Read-only scope.\n";
    resource.close();
    const auto mode_path = temporary.path() / "mode.yaml";
    writeModeSpec(mode_path);
    const auto manifest_before = readFile(package / "SKILL.md");
    const auto resource_before =
        readFile(package / "references" / "scope.md");

    const auto result = bootstrapAgentSkillsHostRuntime(
        enabledRuntimeConfig(temporary.path(), mode_path));
    ASSERT_TRUE(result.runtime);
    ASSERT_TRUE(result.diagnostics.ready());
    ASSERT_NE(result.runtime->orchestrator(), nullptr);
    EXPECT_TRUE(result.runtime->orchestrator()->toolRegistry().listTools().empty());
    EXPECT_EQ(result.runtime->selectedOrchestrator(), nullptr);

    const auto catalog =
        result.runtime->catalogHost()->registry()->list();
    ASSERT_TRUE(catalog);
    ASSERT_EQ(catalog->size(), 1u);
    auto request = selectionRequest(catalog->front());
    request.policy_decision =
        themis::llm::SkillSelectionPolicyDecision::Deny;

    EXPECT_FALSE(result.runtime->activateSelection(request));
    EXPECT_EQ(result.runtime->selectedOrchestrator(), nullptr);

    request.policy_decision =
        themis::llm::SkillSelectionPolicyDecision::Allow;
    const auto activated =
        result.runtime->activateSelection(std::move(request));
    ASSERT_TRUE(activated);
    auto* orchestrator = result.runtime->selectedOrchestrator();
    ASSERT_NE(orchestrator, nullptr);
    EXPECT_EQ(
        orchestrator->toolRegistry().listTools(),
        (std::vector<std::string>{
            "list_skills", "load_skill", "read_skill_resource"}));
    EXPECT_FALSE(orchestrator->toolRegistry().getSpec("effect_tool"));
    const auto* mode = orchestrator->findMode("agentic");
    ASSERT_NE(mode, nullptr);

    const json spoofed_identity = {
        {"name", "other-skill"},
        {"revision_sha256", std::string(64, '0')},
        {"package_root", "/spoofed/root"},
        {"authenticated_principal", "mallory"},
        {"tenant", "foreign-tenant"},
        {"resolved_mode", "ask"},
    };
    const auto spoofed_list = orchestrator->toolRegistry().invokeTool(
        "list_skills", spoofed_identity, *mode);
    EXPECT_TRUE(spoofed_list.contains("error_code"));
    const auto spoofed_load = orchestrator->toolRegistry().invokeTool(
        "load_skill", spoofed_identity, *mode);
    EXPECT_TRUE(spoofed_load.contains("error_code"));
    const auto loaded = orchestrator->toolRegistry().invokeTool(
        "load_skill", nlohmann::json::object(), *mode);
    ASSERT_TRUE(loaded.contains("instructions"));
    EXPECT_EQ(loaded["name"], "host-safety");

    const auto spoofed_resource =
        orchestrator->toolRegistry().invokeTool(
            "read_skill_resource",
            {{"name", "other-skill"},
             {"revision_sha256", std::string(64, '0')},
             {"package_root", "/spoofed/root"},
             {"authenticated_principal", "mallory"},
             {"tenant", "foreign-tenant"},
             {"resolved_mode", "ask"},
             {"path", "references/scope.md"}},
            *mode);
    EXPECT_TRUE(spoofed_resource.contains("error_code"));
    const auto resource_read = orchestrator->toolRegistry().invokeTool(
        "read_skill_resource", {{"path", "references/scope.md"}}, *mode);
    ASSERT_TRUE(resource_read.contains("content"));
    EXPECT_EQ(resource_read["content"], "Read-only scope.\n");
    EXPECT_EQ(readFile(package / "SKILL.md"), manifest_before);
    EXPECT_EQ(readFile(package / "references" / "scope.md"),
              resource_before);

    auto denied_mode = *mode;
    denied_mode.tools_denied.push_back("load_skill");
    const auto denied = orchestrator->toolRegistry().invokeTool(
        "load_skill", json::object(), denied_mode);
    EXPECT_TRUE(denied.contains("error"));
    EXPECT_EQ(denied["error"],
              "tool 'load_skill' is not permitted for mode 'agentic'");

    std::atomic_size_t handler_calls{0};
    themis::llm::ToolSpec gated_spec;
    gated_spec.name = "gated_effect";
    orchestrator->toolRegistry().registerDelegatedTool(
        gated_spec,
        [&handler_calls](const json&, const themis::llm::ModeSpec&,
                         const themis::llm::SkillDelegationContext&) {
            handler_calls.fetch_add(1, std::memory_order_relaxed);
            return json{{"unexpected", true}};
        });
    auto grant_mode = *mode;
    grant_mode.tools_allowed = {"gated_effect"};
    const auto delegation =
        themis::llm::SkillDelegationContext::createRoot(
            "principal-1", "tenant-1",
            {{"read", "different-resource"}},
            std::chrono::steady_clock::now() + std::chrono::minutes(1),
            {1, 0, 0},
            [](std::string_view, std::string_view,
               const themis::llm::SkillPermission&) {
                return true;
            });
    ASSERT_TRUE(delegation);
    const auto denied_grant = orchestrator->toolRegistry().invokeTool(
        "gated_effect", json::object(), grant_mode, *delegation);
    EXPECT_TRUE(denied_grant.contains("error"));
    EXPECT_EQ(handler_calls.load(std::memory_order_relaxed), 0u);
}

TEST(AgentSkillsHostRuntimeTest,
     StaleManifestAndSelectedResourceFailRevalidationBeforeUse) {
    TemporaryDirectory temporary;
    const auto package = temporary.path() / "host-safety";
    writeSkill(temporary.path(), "host-safety");
    fs::create_directories(package / "references");
    std::ofstream resource(package / "references" / "scope.md",
                           std::ios::binary);
    resource << "Pinned resource.\n";
    resource.close();
    const auto mode_path = temporary.path() / "mode.yaml";
    writeModeSpec(mode_path);

    const auto result = bootstrapAgentSkillsHostRuntime(
        enabledRuntimeConfig(temporary.path(), mode_path));
    ASSERT_TRUE(result.runtime);
    auto manifest_request = selectionRequest(
        result.runtime->catalogHost()->registry()->list()->front());
    const auto manifest_handle =
        result.runtime->activateSelection(manifest_request);
    ASSERT_TRUE(manifest_handle);
    auto* orchestrator = result.runtime->selectedOrchestrator();
    ASSERT_NE(orchestrator, nullptr);
    const auto* mode = orchestrator->findMode("agentic");
    ASSERT_NE(mode, nullptr);

    std::ofstream changed_manifest(package / "SKILL.md",
                                   std::ios::binary | std::ios::trunc);
    changed_manifest
        << "---\nname: host-safety\ndescription: Stale.\n---\n"
        << "Untrusted replacement.\n";
    changed_manifest.close();
    const auto stale_load = orchestrator->toolRegistry().invokeTool(
        "load_skill", json::object(), *mode);
    EXPECT_TRUE(stale_load.contains("error_code"));
    EXPECT_FALSE(stale_load.contains("instructions"));

    const auto refreshed = result.runtime->refresh();
    ASSERT_TRUE(refreshed);
    const auto refreshed_catalog =
        result.runtime->catalogHost()->registry()->list();
    ASSERT_TRUE(refreshed_catalog);
    ASSERT_EQ(refreshed_catalog->size(), 1u);
    auto exact_resource_request =
        selectionRequest(refreshed_catalog->front());
    const auto pinned_resource =
        result.runtime->catalogHost()->registry()
            ->readResourceWithRevision(
                "host-safety", "references/scope.md",
                refreshed_catalog->front().revision_sha256);
    ASSERT_TRUE(pinned_resource);
    exact_resource_request.resource_path = "references/scope.md";
    exact_resource_request.resource_revision_sha256 =
        pinned_resource->resource_sha256;
    const auto resource_handle =
        result.runtime->activateSelection(exact_resource_request);
    ASSERT_TRUE(resource_handle);
    orchestrator = result.runtime->selectedOrchestrator();
    ASSERT_NE(orchestrator, nullptr);
    mode = orchestrator->findMode("agentic");
    ASSERT_NE(mode, nullptr);
    const auto wrong_path = orchestrator->toolRegistry().invokeTool(
        "read_skill_resource", {{"path", "references/other.md"}}, *mode);
    EXPECT_TRUE(wrong_path.contains("error_code"));

    std::ofstream changed_resource(
        package / "references" / "scope.md",
        std::ios::binary | std::ios::trunc);
    changed_resource << "Replacement resource.\n";
    changed_resource.close();
    const auto stale_resource = orchestrator->toolRegistry().invokeTool(
        "read_skill_resource", {{"path", "references/scope.md"}}, *mode);
    EXPECT_TRUE(stale_resource.contains("error_code"));
    EXPECT_FALSE(stale_resource.contains("content"));
    const auto stale_renewal =
        result.runtime->activateSelection(exact_resource_request);
    EXPECT_FALSE(stale_renewal);
    EXPECT_EQ(result.runtime->selectedOrchestrator(), orchestrator);
}

TEST(AgentSkillsHostRuntimeTest,
     ConcurrentActivationAndRefreshAreSerialized) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "host-safety");
    const auto mode_path = temporary.path() / "mode.yaml";
    writeModeSpec(mode_path);
    const auto result = bootstrapAgentSkillsHostRuntime(
        enabledRuntimeConfig(temporary.path(), mode_path));
    ASSERT_TRUE(result.runtime);
    const auto catalog =
        result.runtime->catalogHost()->registry()->list();
    ASSERT_TRUE(catalog);
    const auto request = selectionRequest(catalog->front());

    std::atomic_size_t failures{0};
    std::vector<std::thread> workers;
    for (std::size_t worker = 0; worker < 6; ++worker) {
        workers.emplace_back(
            [runtime = result.runtime, request, &failures, worker] {
                for (std::size_t attempt = 0; attempt < 12; ++attempt) {
                    const bool succeeded = worker % 2 == 0
                        ? static_cast<bool>(
                              runtime->activateSelection(request))
                        : static_cast<bool>(runtime->refresh());
                    if (!succeeded) {
                        failures.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    EXPECT_EQ(failures.load(std::memory_order_relaxed), 0u);

    // Do not retain a borrowed orchestrator pointer across mutation threads;
    // obtain it only after all activation/replacement operations have joined.
    auto* stable_orchestrator =
        result.runtime->selectedOrchestrator();
    ASSERT_NE(stable_orchestrator, nullptr);
    EXPECT_EQ(stable_orchestrator->toolRegistry().listTools().size(), 3u);
}

TEST(AgentSkillsHostRuntimeTest, ShutdownDestroysOwnedOrchestratorsAndIsTerminal) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "host-safety");
    const auto mode_path = temporary.path() / "mode.yaml";
    writeModeSpec(mode_path);
    const auto result = bootstrapAgentSkillsHostRuntime(
        enabledRuntimeConfig(temporary.path(), mode_path));
    ASSERT_TRUE(result.runtime);
    ASSERT_TRUE(result.diagnostics.ready());
    ASSERT_NE(result.runtime->orchestrator(), nullptr);
    const auto catalog =
        result.runtime->catalogHost()->registry()->list();
    ASSERT_TRUE(catalog);
    const auto request = selectionRequest(catalog->front());
    ASSERT_TRUE(result.runtime->activateSelection(request));
    ASSERT_NE(result.runtime->selectedOrchestrator(), nullptr);

    result.runtime->shutdown();
    EXPECT_EQ(result.runtime->orchestrator(), nullptr);
    EXPECT_EQ(result.runtime->selectedOrchestrator(), nullptr);
    EXPECT_EQ(result.runtime->diagnostics().state,
              AgentSkillsHostRuntimeState::Stopped);
    EXPECT_FALSE(result.runtime->refresh());
    EXPECT_FALSE(result.runtime->activateSelection(request));
    EXPECT_FALSE(result.runtime->catalogHost()->refresh());
    EXPECT_FALSE(result.runtime->diagnostics().ready());
}

} // namespace
