#include "llm/agent_skills_host_bootstrap.h"
#include "llm/skill_mode_policy.h"
#include "llm/skill_selection_association.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
namespace fs = std::filesystem;
using themis::llm::AgentSkillsHostState;
using themis::llm::AgentSkillsPlatformRoots;
using themis::llm::bootstrapAgentSkillsHost;
using nlohmann::json;

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic_uint64_t sequence{0};
        const auto timestamp = std::chrono::steady_clock::now()
                                   .time_since_epoch().count();
        path_ = fs::temp_directory_path() /
                ("themis_skills_bootstrap_" + std::to_string(timestamp) +
                 "_" + std::to_string(sequence.fetch_add(1)));
        fs::create_directories(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void writeSkill(const fs::path& root) {
    const auto package = root / "example";
    fs::create_directories(package);
    std::ofstream file(package / "SKILL.md", std::ios::binary);
    ASSERT_TRUE(file.is_open());
    file << "---\nname: example\ndescription: Example package.\n---\n"
            "Example guidance.\n";
    ASSERT_TRUE(file.good());
}

std::string utf8Path(const fs::path& path) {
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

json config(const fs::path& root, const char* policy = "required") {
    return {{"llm", {{"agent_skills", {
        {"enabled", true}, {"root", utf8Path(root)},
        {"startup_failure_policy", policy}
    }}}}};
}

TEST(AgentSkillsHostBootstrapTest, DisabledAndInvalidConfigurationFailClosed) {
    auto disabled = bootstrapAgentSkillsHost(json::object());
    EXPECT_TRUE(disabled.startupAllowed());
    EXPECT_FALSE(disabled.host);
    EXPECT_EQ(disabled.diagnostics.state, AgentSkillsHostState::Disabled);

    auto missing_root = bootstrapAgentSkillsHost(
        {{"llm", {{"agent_skills", {{"enabled", true}}}}}});
    EXPECT_FALSE(missing_root.startupAllowed());
    EXPECT_FALSE(missing_root.host);
    EXPECT_FALSE(missing_root.diagnostics.last_error.empty());

    TemporaryDirectory temporary;
    auto invalid_limit = config(temporary.path());
    invalid_limit["llm"]["agent_skills"]["max_entries_scanned"] = 0;
    auto invalid = bootstrapAgentSkillsHost(invalid_limit);
    EXPECT_FALSE(invalid.startupAllowed());
    EXPECT_FALSE(invalid.host);
    EXPECT_FALSE(invalid.diagnostics.last_error.empty());

    auto nul_root = config(temporary.path());
    nul_root["llm"]["agent_skills"]["root"] = std::string("root\0other", 10);
    auto nul = bootstrapAgentSkillsHost(nul_root);
    EXPECT_FALSE(nul.startupAllowed());
    EXPECT_FALSE(nul.host);
}

TEST(AgentSkillsHostBootstrapTest, LoadsCatalogAndRejectsRefreshAfterShutdown) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path());
    auto result = bootstrapAgentSkillsHost(config(temporary.path()));
    ASSERT_TRUE(result.startupAllowed());
    ASSERT_TRUE(result.host);
    EXPECT_TRUE(result.diagnostics.ready());
    EXPECT_EQ(result.diagnostics.discovered_packages, 1u);
    EXPECT_EQ(result.diagnostics.successful_refreshes, 1u);
    const auto loaded = result.host->registry()->load("example");
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->instructions, "Example guidance.\n");

    result.host->shutdown();
    EXPECT_EQ(result.host->diagnostics().state, AgentSkillsHostState::Stopped);
    EXPECT_FALSE(result.host->refresh());
}

TEST(AgentSkillsHostBootstrapTest, HttpExecutionRequiresReadyCatalogAndBoundedLimit) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path());
    auto valid = config(temporary.path());
    valid["llm"]["agent_skills"]["http_execution_enabled"] = true;
    valid["llm"]["agent_skills"]["http_max_result_bytes"] = 65536;
    valid["llm"]["agent_skills"]["http_governance_key_id"] =
        "agent-skills-test-key";
    auto result = bootstrapAgentSkillsHost(valid);
    ASSERT_TRUE(result.startupAllowed());
    ASSERT_TRUE(result.host);
    EXPECT_TRUE(result.diagnostics.http_execution_enabled);
    EXPECT_EQ(result.diagnostics.http_max_result_bytes, 65536u);
    EXPECT_EQ(result.diagnostics.http_governance_key_id,
              "agent-skills-test-key");

    auto missing_key = valid;
    missing_key["llm"]["agent_skills"].erase("http_governance_key_id");
    const auto missing_key_result = bootstrapAgentSkillsHost(missing_key);
    EXPECT_FALSE(missing_key_result.startupAllowed());
    EXPECT_FALSE(missing_key_result.host);

    auto oversized = valid;
    oversized["llm"]["agent_skills"]["http_max_result_bytes"] = 1048577;
    auto rejected = bootstrapAgentSkillsHost(oversized);
    EXPECT_FALSE(rejected.startupAllowed());
    EXPECT_FALSE(rejected.host);

    auto negative = valid;
    negative["llm"]["agent_skills"]["http_max_result_bytes"] = -1;
    const auto rejected_negative = bootstrapAgentSkillsHost(negative);
    EXPECT_FALSE(rejected_negative.startupAllowed());
    EXPECT_FALSE(rejected_negative.host);

    auto disabled = json{{"llm", {{"agent_skills", {
        {"enabled", false}, {"http_execution_enabled", true}
    }}}}};
    EXPECT_FALSE(bootstrapAgentSkillsHost(disabled).startupAllowed());
}

TEST(AgentSkillsHostBootstrapTest, OptionalMissingRootCanRecover) {
    TemporaryDirectory temporary;
    const auto missing = temporary.path() / "not-yet-present";
    auto required = bootstrapAgentSkillsHost(config(missing));
    EXPECT_FALSE(required.startupAllowed());
    EXPECT_FALSE(required.host);

    auto optional = bootstrapAgentSkillsHost(config(missing, "optional"));
    ASSERT_TRUE(optional.startupAllowed());
    ASSERT_TRUE(optional.host);
    EXPECT_EQ(optional.diagnostics.state, AgentSkillsHostState::Unavailable);
    writeSkill(missing);
    ASSERT_TRUE(optional.host->refresh());
    EXPECT_TRUE(optional.host->diagnostics().ready());
    EXPECT_EQ(optional.host->diagnostics().discovered_packages, 1u);
}

TEST(AgentSkillsHostBootstrapTest, PackagedRootRequiresExplicitOptIn) {
    TemporaryDirectory temporary;
    const auto configured = temporary.path() / "configured";
    const auto packaged = temporary.path() / "packaged";
    writeSkill(configured);
    fs::create_directories(packaged);
    AgentSkillsPlatformRoots roots{packaged, packaged};

    auto ordinary = bootstrapAgentSkillsHost(config(configured), roots);
    ASSERT_TRUE(ordinary.host);
    EXPECT_EQ(ordinary.diagnostics.discovered_packages, 1u);
    EXPECT_EQ(ordinary.diagnostics.effective_root, configured);

    auto overridden_config = config(configured);
    overridden_config["llm"]["agent_skills"]["use_platform_packaged_root"] = true;
    auto overridden = bootstrapAgentSkillsHost(overridden_config, roots);
    ASSERT_TRUE(overridden.host);
    EXPECT_EQ(overridden.diagnostics.discovered_packages, 0u);
    EXPECT_EQ(overridden.diagnostics.effective_root, packaged);
}

TEST(AgentSkillsHostBootstrapTest, PinnedSelectionRejectsChangesAndOtherIssuers) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path());
    const auto resource_path = temporary.path() / "example" / "guide.md";
    {
        std::ofstream file(resource_path, std::ios::binary);
        file << "First revision.\n";
        ASSERT_TRUE(file.good());
    }
    auto host = bootstrapAgentSkillsHost(config(temporary.path()));
    ASSERT_TRUE(host.host);
    const auto listed = host.host->registry()->list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed->size(), 1u);
    const auto resource = host.host->registry()->readResourceWithRevision(
        "example", "guide.md", listed->front().revision_sha256);
    ASSERT_TRUE(resource);

    themis::llm::SkillSelectionRequest request;
    request.package_root = listed->front().package_root;
    request.name = "example";
    request.manifest_revision_sha256 = listed->front().revision_sha256;
    request.resource_path = "guide.md";
    request.resource_revision_sha256 = resource->resource_sha256;
    request.authenticated_principal = "principal";
    request.tenant = "tenant";
    request.resolved_mode = "agentic";
    request.policy_decision = themis::llm::SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();

    themis::llm::SkillSelectionIssuer issuer(host.host->registry());
    auto selection = issuer.issue(request);
    ASSERT_TRUE(selection);
    auto selected = issuer.revalidate(*selection);
    ASSERT_TRUE(selected);
    ASSERT_TRUE(selected->resource);
    EXPECT_EQ(selected->resource->content, "First revision.\n");

    themis::llm::SkillSelectionIssuer other(host.host->registry());
    EXPECT_FALSE(other.revalidate(*selection));
    request.policy_decision = themis::llm::SkillSelectionPolicyDecision::Deny;
    EXPECT_FALSE(issuer.issue(request));

    {
        std::ofstream file(resource_path, std::ios::binary | std::ios::trunc);
        file << "Changed revision.\n";
        ASSERT_TRUE(file.good());
    }
    EXPECT_FALSE(issuer.revalidate(*selection));
}

TEST(AgentSkillsHostBootstrapTest, PinnedSelectionHandlesUnicodeAndRejectsTraversal) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / fs::path(u8"\u65e5\u672c\u8a9e");
    writeSkill(root);
    const std::u8string name = u8"\u65e5\u672c\u8a9e.md";
    {
        std::ofstream file(root / "example" / fs::path(name), std::ios::binary);
        file << "Unicode resource.\n";
        ASSERT_TRUE(file.good());
    }
    auto host = bootstrapAgentSkillsHost(config(root));
    ASSERT_TRUE(host.host);
    const auto listed = host.host->registry()->list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed->size(), 1u);
    const std::string resource_name(name.begin(), name.end());
    const auto resource = host.host->registry()->readResourceWithRevision(
        "example", resource_name, listed->front().revision_sha256);
    ASSERT_TRUE(resource);

    themis::llm::SkillSelectionRequest request;
    request.package_root = listed->front().package_root;
    request.name = "example";
    request.manifest_revision_sha256 = listed->front().revision_sha256;
    request.resource_path = resource_name;
    request.resource_revision_sha256 = resource->resource_sha256;
    request.authenticated_principal = "principal";
    request.tenant = "tenant";
    request.resolved_mode = "agentic";
    request.policy_decision = themis::llm::SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();

    themis::llm::SkillSelectionIssuer issuer(host.host->registry());
    const auto selection = issuer.issue(request);
    ASSERT_TRUE(selection);
    const auto content = issuer.revalidate(*selection);
    ASSERT_TRUE(content);
    ASSERT_TRUE(content->resource);
    EXPECT_EQ(content->resource->content, "Unicode resource.\n");

    request.resource_path = "../outside.md";
    EXPECT_FALSE(issuer.issue(request));
}

TEST(AgentSkillsHostBootstrapTest, SkillModeNeverExpandsConfiguredPermissions) {
    themis::llm::ModePack pack;
    themis::llm::ModeSpec mode;
    mode.id = "agentic";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"*", "query"};
    mode.tools_denied = {"load_skill"};
    mode.retrieval.enabled = true;
    mode.budgets.max_tokens = 4096;
    pack.modes.push_back(mode);
    themis::llm::ModeSpec other;
    other.id = "ask";
    other.tools_allowed = {"*"};
    pack.modes.push_back(other);
    pack.tools = {
        {"list_skills", "", {}, 5000},
        {"load_skill", "", {}, 5000},
        {"read_skill_resource", "", {}, 5000},
        {"query", "", {}, 5000},
    };

    const auto restricted = themis::llm::restrictToSkillMode(pack);
    ASSERT_TRUE(restricted);
    ASSERT_EQ(restricted->modes.size(), 1u);
    const auto& result = restricted->modes.front();
    EXPECT_EQ(result.tools_allowed,
              (std::vector<std::string>{"list_skills", "read_skill_resource"}));
    EXPECT_EQ(result.tools_denied, (std::vector<std::string>{"load_skill"}));
    EXPECT_FALSE(result.retrieval.enabled);
    EXPECT_EQ(result.budgets.max_tokens, 512);
    EXPECT_EQ(restricted->default_mode, "agentic");
    ASSERT_EQ(restricted->tools.size(), 2u);
    EXPECT_EQ(restricted->tools[0].name, "list_skills");
    EXPECT_EQ(restricted->tools[1].name, "read_skill_resource");
    EXPECT_TRUE(pack.modes.front().retrieval.enabled);
    EXPECT_EQ(pack.modes.front().budgets.max_tokens, 4096);
    EXPECT_EQ(pack.modes.size(), 2u);
}

TEST(AgentSkillsHostBootstrapTest, SkillModeRejectsAmbiguousAndUnboundedModes) {
    themis::llm::ModePack pack;
    EXPECT_FALSE(themis::llm::restrictToSkillMode(pack));

    themis::llm::ModeSpec mode;
    mode.id = "agentic";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"query"};
    mode.budgets.max_tokens = 128;
    pack.modes = {mode};
    auto restricted = themis::llm::restrictToSkillMode(pack);
    ASSERT_TRUE(restricted);
    EXPECT_TRUE(restricted->modes.front().tools_allowed.empty());
    EXPECT_EQ(restricted->modes.front().budgets.max_tokens, 128);

    pack.modes.front().tools_allowed = {"load_skill", "query"};
    restricted = themis::llm::restrictToSkillMode(pack);
    ASSERT_TRUE(restricted);
    EXPECT_EQ(restricted->modes.front().tools_allowed,
              (std::vector<std::string>{"load_skill"}));

    pack.modes.front().budgets.timeout_ms = 0;
    EXPECT_FALSE(themis::llm::restrictToSkillMode(pack));
    pack.modes.front().budgets.timeout_ms = 100;
    pack.modes.front().budgets.max_tokens = 0;
    EXPECT_FALSE(themis::llm::restrictToSkillMode(pack));
    pack.modes.front().budgets.max_tokens = 128;
    pack.modes.push_back(pack.modes.front());
    EXPECT_FALSE(themis::llm::restrictToSkillMode(pack));
}
} // namespace
