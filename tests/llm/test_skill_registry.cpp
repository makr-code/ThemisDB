#include "llm/ai_orchestrator.h"
#include "llm/skill_delegation_context.h"
#include "llm/skill_mode_policy.h"
#include "llm/selected_skill_tool_adapter.h"
#include "llm/llm_plugin_interface.h"
#include "llm/skill_tool_adapter.h"
#include "runtime_slot_test_support.h"
#ifdef THEMIS_TEST_NATIVE_TIMESERIES_SKILL
#include "index/graph_index.h"
#include "index/property_graph.h"
#include "llm/asset_impact_analysis_tool.h"
#include "llm/timeseries_analysis_tool.h"
#include "storage/base_entity.h"
#endif

#include <gtest/gtest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

namespace {

namespace fs = std::filesystem;
using themis::errors::ErrorCode;
using themis::llm::ModeSpec;
using themis::llm::SkillBudgetLimits;
using themis::llm::SkillBudgetUsage;
using themis::llm::SkillDelegationContext;
using themis::llm::SkillPermission;
using themis::llm::SkillPermissionSet;
using themis::llm::SkillRegistry;
using themis::llm::SkillRegistryOptions;
using themis::llm::ToolRegistry;
using themis::llm::json;
using themis::llm::registerSkillTools;

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic_uint64_t sequence{0};
        const auto timestamp = std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count();
        path_ = fs::temp_directory_path() /
                ("themis_skill_registry_" + std::to_string(timestamp) + "_" +
                 std::to_string(sequence.fetch_add(1)));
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

void writeFile(const fs::path& path, const std::string& contents) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    if (!output.is_open()) {
        throw std::runtime_error("test fixture could not be written");
    }
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

fs::path writeSkill(const fs::path& root,
                    const std::string& name,
                    const std::string& instructions = "Use the documented process.\n") {
    const auto package = root / name;
    writeFile(package / "SKILL.md",
              "---\nname: " + name + "\ndescription: Guide for " + name +
                  ".\n---\n" + instructions);
    return package;
}

SkillRegistryOptions optionsFor(const fs::path& root) {
    SkillRegistryOptions options;
    options.roots = {root};
    return options;
}

SkillDelegationContext::PermissionAuthorizer allowTestPermissions() {
    return [](std::string_view principal_id,
              std::string_view tenant_id,
              const SkillPermission&) {
        return principal_id == "principal-1" && tenant_id == "tenant-1";
    };
}

void registerTestEntityTool(ToolRegistry& tools) {
    themis::llm::ToolSpec tool_spec;
    tool_spec.name = "read_tenant_entity";
    tools.registerDelegatedTool(
        tool_spec,
        [](const json& args, const ModeSpec&,
           const SkillDelegationContext&) {
            return json{{"collection", args["collection"]},
                        {"primary_key", args["primary_key"]}};
        });
}

class RecordingSkillPlugin final : public themis::llm::ILLMPlugin {
public:
    bool loadModel(const std::string&, const json&) override { return true; }
    void unloadModel() override {}
    std::optional<themis::llm::ModelInfo> getModelInfo() const override {
        return std::nullopt;
    }
    bool isModelLoaded() const override { return true; }
    themis::llm::InferenceResponse generate(
        const themis::llm::InferenceRequest& request) override {
        last_request = request;
        if (on_generate) {
            on_generate();
        }
        themis::llm::InferenceResponse response;
        response.success = next_success;
        response.text = next_text;
        response.tokens_generated = reported_tokens;
        if (!next_success) {
            response.error_message = failure_message;
        }
        return response;
    }
    themis::llm::InferenceResponse generateRAG(
        const themis::llm::RAGContext&,
        const themis::llm::InferenceRequest& request) override {
        return generate(request);
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    themis::llm::LLMCapabilities getCapabilities() const override { return {}; }
    json getMemoryStats() const override { return {}; }
    json getPerformanceStats() const override { return {}; }
    bool loadLoRA(const std::string&, const std::string&, float) override { return true; }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<themis::llm::LoRAInfo> listLoRAs() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }

    std::optional<themis::llm::InferenceRequest> last_request;
    std::string next_text = "answer";
    std::string failure_message = "inference unavailable";
    bool next_success = true;
    int reported_tokens = 0;
    std::function<void()> on_generate;
};

TEST(SkillDelegationContextTest, ChildCanOnlyRemoveExactPermissions) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    SkillPermissionSet parent_permissions{
        {"read", "collection:cases"},
        {"read", "collection:reports"},
    };
    auto root = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", parent_permissions, expiry,
        SkillBudgetLimits{4, 100, 4096}, allowTestPermissions());
    ASSERT_TRUE(root);

    SkillPermissionSet child_permissions{{"read", "collection:cases"}};
    auto child = root->attenuate(child_permissions, expiry);
    ASSERT_TRUE(child);
    EXPECT_EQ(child->principalId(), "principal-1");
    EXPECT_EQ(child->tenantId(), "tenant-1");
    EXPECT_TRUE(child->allows("read", "collection:cases"));
    EXPECT_FALSE(child->allows("read", "collection:reports"));
    EXPECT_FALSE(child->allows("write", "collection:cases"));

    auto grandchild = child->attenuate(
        SkillPermissionSet{{"read", "collection:cases"}}, expiry);
    ASSERT_TRUE(grandchild);
    auto escalated_grandchild = child->attenuate(
        SkillPermissionSet{{"read", "collection:reports"}}, expiry);
    ASSERT_FALSE(escalated_grandchild);
    EXPECT_EQ(escalated_grandchild.error().code(),
              ErrorCode::ERR_QUERY_ACCESS_DENIED);
}

TEST(SkillDelegationContextTest, DelegatedDispatchDoesNotLogUntrustedContent) {
    auto context = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", SkillPermissionSet{{"tool.invoke", "safe_tool"}},
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{2, 2, 1024}, allowTestPermissions());
    ASSERT_TRUE(context);
    ToolRegistry tools;
    themis::llm::ToolSpec spec;
    spec.name = "safe_tool";
    tools.registerDelegatedTool(
        spec, [](const json&, const ModeSpec&, const SkillDelegationContext&) -> json {
            throw std::runtime_error("private_exception_content");
        });

    std::ostringstream stream;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(stream);
    auto capture = std::make_shared<spdlog::logger>("skill_capture", sink);
    capture->set_pattern("%v");
    capture->flush_on(spdlog::level::warn);
    struct RestoreLogger {
        std::shared_ptr<spdlog::logger> previous;
        ~RestoreLogger() { spdlog::set_default_logger(std::move(previous)); }
    } restore{spdlog::default_logger()};
    spdlog::set_default_logger(capture);

    ModeSpec mode;
    mode.id = "agent";
    EXPECT_TRUE(tools.invokeTool("private_denied_content", json::object(), mode,
                                 *context).contains("error"));
    mode.tools_allowed = {"*"};
    EXPECT_TRUE(tools.invokeTool("private_missing_content", json::object(), mode,
                                 *context).contains("error"));
    EXPECT_TRUE(tools.invokeTool("safe_tool", json::object(), mode,
                                 *context).contains("error"));
    const auto output = stream.str();
    EXPECT_NE(output.find("not permitted"), std::string::npos);
    EXPECT_NE(output.find("not registered"), std::string::npos);
    EXPECT_NE(output.find("threw"), std::string::npos);
    EXPECT_EQ(output.find("private_denied_content"), std::string::npos);
    EXPECT_EQ(output.find("private_missing_content"), std::string::npos);
    EXPECT_EQ(output.find("private_exception_content"), std::string::npos);
}

TEST(SkillDelegationContextTest, RejectsPermissionAndExpiryExpansion) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    auto root = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"read", "collection:cases"}}, expiry,
        SkillBudgetLimits{4, 100, 4096}, allowTestPermissions());
    ASSERT_TRUE(root);

    auto extra_permission = root->attenuate(
        SkillPermissionSet{{"read", "collection:cases"},
                           {"write", "collection:cases"}},
        expiry);
    ASSERT_FALSE(extra_permission);
    EXPECT_EQ(extra_permission.error().code(),
              ErrorCode::ERR_QUERY_ACCESS_DENIED);

    auto later_expiry = root->attenuate(
        SkillPermissionSet{{"read", "collection:cases"}},
        expiry + std::chrono::seconds(1));
    ASSERT_FALSE(later_expiry);
    EXPECT_EQ(later_expiry.error().code(),
              ErrorCode::ERR_QUERY_ACCESS_DENIED);
}

TEST(SkillDelegationContextTest, RejectsInvalidRootIdentityAndWildcardGrant) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    auto missing_identity = SkillDelegationContext::createRoot(
        "", "tenant-1", {}, expiry, SkillBudgetLimits{},
        allowTestPermissions());
    ASSERT_FALSE(missing_identity);
    EXPECT_EQ(missing_identity.error().code(),
              ErrorCode::ERR_UTIL_INVALID_ARGUMENT);

    auto wildcard = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"read", "collection:*"}}, expiry,
        SkillBudgetLimits{}, allowTestPermissions());
    ASSERT_FALSE(wildcard);
    EXPECT_EQ(wildcard.error().code(), ErrorCode::ERR_UTIL_INVALID_ARGUMENT);

    auto expired = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", {},
        SkillDelegationContext::TimePoint::min(), SkillBudgetLimits{},
        allowTestPermissions());
    ASSERT_FALSE(expired);
    EXPECT_EQ(expired.error().code(), ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
}

TEST(SkillDelegationContextTest, DescendantsShareAtomicNonResettableBudget) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    auto root = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", {}, expiry,
        SkillBudgetLimits{2, 4, 10}, allowTestPermissions());
    ASSERT_TRUE(root);
    auto child = root->attenuate({}, expiry);
    ASSERT_TRUE(child);

    EXPECT_TRUE(child->consumeBudget(SkillBudgetUsage{1, 3, 7}));
    EXPECT_FALSE(root->consumeBudget(SkillBudgetUsage{1, 2, 4}));
    EXPECT_EQ(root->remainingBudget().max_tool_calls, 1);
    EXPECT_EQ(root->remainingBudget().max_candidates, 1);
    EXPECT_EQ(root->remainingBudget().max_content_bytes, 3);

    EXPECT_TRUE(root->consumeBudget(SkillBudgetUsage{1, 1, 3}));
    EXPECT_FALSE(child->consumeBudget(SkillBudgetUsage{1, 0, 0}));
    EXPECT_EQ(child->remainingBudget().max_tool_calls, 0);
    EXPECT_EQ(child->remainingBudget().max_candidates, 0);
    EXPECT_EQ(child->remainingBudget().max_content_bytes, 0);
}

TEST(SkillDelegationContextTest, ConcurrentDescendantsCannotOverspendBudget) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    auto root = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", {}, expiry,
        SkillBudgetLimits{64, 64, 64}, allowTestPermissions());
    ASSERT_TRUE(root);
    auto child = root->attenuate({}, expiry);
    ASSERT_TRUE(child);

    std::atomic_size_t accepted{0};
    std::vector<std::thread> workers;
    workers.reserve(8);
    for (std::size_t worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&child, &accepted] {
            for (std::size_t attempt = 0; attempt < 50; ++attempt) {
                if (child->consumeBudget(SkillBudgetUsage{1, 1, 1})) {
                    accepted.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_EQ(accepted.load(std::memory_order_relaxed), 64);
    EXPECT_EQ(root->remainingBudget().max_tool_calls, 0);
    EXPECT_EQ(root->remainingBudget().max_candidates, 0);
    EXPECT_EQ(root->remainingBudget().max_content_bytes, 0);
}

TEST(SkillDelegationContextTest, ExpiredContextCannotAuthorizeOrConsumeBudget) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::milliseconds(1);
    auto root = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"read", "collection:cases"}}, expiry,
        SkillBudgetLimits{2, 4, 10}, allowTestPermissions());
    ASSERT_TRUE(root);

    std::this_thread::sleep_until(expiry + std::chrono::milliseconds(1));
    EXPECT_FALSE(root->isActive());
    EXPECT_FALSE(root->allows("read", "collection:cases"));
    EXPECT_FALSE(root->consumeBudget(SkillBudgetUsage{1, 1, 1}));
    auto child = root->attenuate({}, expiry);
    ASSERT_FALSE(child);
    EXPECT_EQ(child.error().code(), ErrorCode::ERR_QUERY_ACCESS_DENIED);
    EXPECT_EQ(root->remainingBudget().max_tool_calls, 2);
}

TEST(SkillDelegationContextTest, RootIssuanceRequiresPolicyApproval) {
    const auto expiry = SkillDelegationContext::Clock::now() +
                        std::chrono::minutes(5);
    auto missing_authorizer = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", {}, expiry, SkillBudgetLimits{},
        SkillDelegationContext::PermissionAuthorizer{});
    ASSERT_FALSE(missing_authorizer);
    EXPECT_EQ(missing_authorizer.error().code(),
              ErrorCode::ERR_UTIL_INVALID_ARGUMENT);

    std::size_t authorization_checks = 0;
    SkillDelegationContext::PermissionAuthorizer deny_write =
        [&authorization_checks](std::string_view principal_id,
                                std::string_view tenant_id,
                                const SkillPermission& permission) {
            ++authorization_checks;
            return principal_id == "principal-1" &&
                   tenant_id == "tenant-1" &&
                   permission.action == "read";
        };
    auto denied = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"read", "collection:cases"},
                           {"write", "collection:cases"}},
        expiry, SkillBudgetLimits{1, 1, 1}, deny_write);
    ASSERT_FALSE(denied);
    EXPECT_EQ(denied.error().code(), ErrorCode::ERR_QUERY_ACCESS_DENIED);
    EXPECT_EQ(authorization_checks, 2u);

    auto identity_mismatch = SkillDelegationContext::createRoot(
        "different-principal", "tenant-1",
        SkillPermissionSet{{"read", "collection:cases"}},
        expiry, SkillBudgetLimits{1, 1, 1}, allowTestPermissions());
    ASSERT_FALSE(identity_mismatch);
    EXPECT_EQ(identity_mismatch.error().code(),
              ErrorCode::ERR_QUERY_ACCESS_DENIED);

    auto policy_failure = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"read", "collection:cases"}},
        expiry, SkillBudgetLimits{1, 1, 1},
        [](std::string_view, std::string_view,
           const SkillPermission&) -> bool {
            throw std::runtime_error("policy backend unavailable");
        });
    ASSERT_FALSE(policy_failure);
    EXPECT_EQ(policy_failure.error().code(),
              ErrorCode::ERR_QUERY_ACCESS_DENIED);
}

TEST(SkillRegistryTest, DiscoversAndLoadsShippedSkillsAndReference) {
    constexpr const char* expected_names[] = {
        "aql-mutation-draft", "aql-plan-analysis", "aql-query-review",
        "aql-read-query", "asset-impact-analysis", "automl-artifact-inference",
        "evidence-answer", "excerpt-knowledge-entity", "file-edit",
        "file-import-planning", "file-inspection", "geo-density-clustering",
        "geo-historical-location", "geo-proximity-join",
        "graph-exploration", "hybrid-search-diagnostics", "log-analysis",
        "ml-model-comparison", "process-bpmn-mining",
        "rag-evaluation", "rag-retrieval", "similar-case-research",
        "themisdb-data-tool-guidelines", "themisdb-yaml-config",
        "timeseries-anomaly-analysis", "timeseries-forecast-backtest",
        "timeseries-rollup-verification", "timeseries-window-analysis",
        "trace-correlation",
    };
    constexpr auto expected_count = sizeof(expected_names) / sizeof(expected_names[0]);
    const auto repo_root =
        fs::path(__FILE__).parent_path().parent_path().parent_path();
    auto skills = std::make_shared<SkillRegistry>(
        optionsFor(repo_root / "config" / "agent_skills"));
    const auto refreshed = skills->refresh();
    ASSERT_TRUE(refreshed);
    EXPECT_EQ(*refreshed, expected_count);

    ToolRegistry tools;
    registerSkillTools(tools, skills);
    ModeSpec mode;
    mode.tools_allowed = {"list_skills", "load_skill", "read_skill_resource"};
    const auto catalog = tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(catalog.contains("skills"));
    ASSERT_EQ(catalog["skills"].size(), expected_count);
    for (std::size_t i = 0; i < expected_count; ++i) {
        const auto& entry = catalog["skills"][i];
        ASSERT_TRUE(entry.contains("name"));
        EXPECT_EQ(entry["name"], expected_names[i]);
        ASSERT_TRUE(entry.contains("revision_sha256"));
        EXPECT_EQ(entry["revision_sha256"].get<std::string>().size(), 64u);
        const auto loaded = tools.invokeTool(
            "load_skill", {{"name", entry["name"]}}, mode);
        ASSERT_TRUE(loaded.contains("instructions"));
        ASSERT_TRUE(loaded.contains("revision_sha256"));
        EXPECT_EQ(loaded["revision_sha256"], entry["revision_sha256"]);
        EXPECT_FALSE(loaded["instructions"].get<std::string>().empty());
    }

    const auto reference = tools.invokeTool(
        "read_skill_resource",
        {{"name", "evidence-answer"}, {"path", "references/source-checklist.md"}},
        mode);
    ASSERT_TRUE(reference.contains("content"));
    EXPECT_NE(reference["content"].get<std::string>().find("authorized scope"),
              std::string::npos);

    const auto entity_reference = tools.invokeTool(
        "read_skill_resource",
        {{"name", "excerpt-knowledge-entity"},
         {"path", "references/entity-contract-checklist.md"}},
        mode);
    ASSERT_TRUE(entity_reference.contains("content"));
    EXPECT_FALSE(entity_reference["content"].get<std::string>().empty());
    EXPECT_TRUE(entity_reference.contains("manifest_sha256"));
    EXPECT_EQ(entity_reference["manifest_sha256"].get<std::string>().size(), 64u);
    EXPECT_TRUE(entity_reference.contains("resource_sha256"));
    EXPECT_EQ(entity_reference["resource_sha256"].get<std::string>().size(), 64u);

    mode.tools_denied = {"load_skill"};
    const auto denied =
        tools.invokeTool("load_skill", {{"name", "aql-read-query"}}, mode);
    EXPECT_TRUE(denied.contains("error"));
}

#ifdef THEMIS_TEST_NATIVE_TIMESERIES_SKILL
TEST(SkillRegistryTest, NativeTimeseriesToolReadsScopedDataWithOptionalGeo) {
    TemporaryDirectory temporary;
    themis::RocksDBWrapper::Config config;
    config.db_path = (temporary.path() / "data").string();
    config.enable_blobdb = false;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    auto store = std::make_shared<themis::TSStore>(db->getRawDB());
    const auto putEntity = [&](const char* collection, const char* key, std::string_view document) {
        const auto entity = themis::BaseEntity::fromJson(key, document);
        return db->put(themis::KeySchema::makeRelationalKey(collection, key), entity.serialize());
    };
    ASSERT_TRUE(putEntity("assets", "finance", "{}"));
    ASSERT_TRUE(putEntity("assets", "local", R"({"location":{"type":"Point","coordinates":[10,50]}})"));
    ASSERT_TRUE(putEntity("assets", "remote", R"({"location":{"type":"Point","coordinates":[20,50]}})"));
    ASSERT_TRUE(putEntity("outside", "secret", "{}"));
    const std::tuple<const char*, int, double> samples[] = {
        {"local", 1000, 20.0}, {"local", 1999, 40.0}, {"local", 2000, 50.0},
        {"local", 3000, 999.0}, {"finance", 2000, 75.0}, {"secret", 2000, 99.0},
    };
    for (const auto& [entity, timestamp, value] : samples) {
        themis::TSStore::DataPoint point{};
        point.metric = "reading";
        point.entity = entity;
        point.timestamp_ms = timestamp;
        point.value = value;
        ASSERT_TRUE(store->putDataPoint(point));
    }

    ToolRegistry tools;
    themis::llm::registerTimeseriesAnalysisTool(tools, db, store, "assets", "reading");
    ModeSpec mode;
    auto invoke = [&](const themis::llm::json& args) {
        return tools.invokeTool("compare_timeseries_windows", args, mode);
    };
    themis::llm::json args = {
        {"baseline_start_ms", 1000}, {"current_start_ms", 2000}, {"duration_ms", 1000}
    };
    EXPECT_TRUE(invoke(args).contains("error"));
    mode.tools_allowed = {"compare_timeseries_windows"};
    auto result = invoke(args);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    ASSERT_EQ(result["entities"].size(), 3u);
    EXPECT_EQ(result["entities"][0]["entity"], "finance");
    EXPECT_TRUE(result["entities"][0]["delta"].is_null());
    EXPECT_EQ(result["entities"][0]["current_mean"], 75.0);
    EXPECT_EQ(result["entities"][1]["baseline_count"], 2u);
    EXPECT_EQ(result["entities"][1]["baseline_mean"], 30.0);
    EXPECT_EQ(result["entities"][1]["current_count"], 1u);
    EXPECT_EQ(result["entities"][1]["delta"], 20.0);

    args["geo"] = {{"lon", 10}, {"lat", 50}, {"radius_m", 1000}};
    result = invoke(args);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    ASSERT_EQ(result["entities"].size(), 1u);
    EXPECT_EQ(result["entities"][0]["entity"], "local");
    EXPECT_EQ(result["entities"][0]["distance_m"], 0.0);
    EXPECT_EQ(result["missing_location"], 1u);
    args["collection"] = "outside";
    EXPECT_TRUE(invoke(args).contains("error"));
    args.erase("collection");
    args["current_start_ms"] = 1999;
    EXPECT_TRUE(invoke(args).contains("error"));
    args["current_start_ms"] = 2000;
    args["geo"]["radius_m"] = 1'000'001;
    EXPECT_TRUE(invoke(args).contains("error"));
    args["geo"]["radius_m"] = 1000;
    ASSERT_TRUE(putEntity("assets", "invalid", R"({"location":{"type":"Point","coordinates":[10,95]}})"));
    EXPECT_TRUE(invoke(args).contains("error"));
    args.erase("geo");
    for (int i = 0; i < 61; ++i) {
        ASSERT_TRUE(putEntity("assets", ("extra" + std::to_string(i)).c_str(), "{}"));
    }
    const auto limited = invoke(args);
    EXPECT_EQ(limited.value("error", ""), "Entity collection exceeds the 64-document analysis limit");
}
#endif

#ifdef THEMIS_TEST_NATIVE_TIMESERIES_SKILL
TEST(SkillRegistryTest, NativeAssetImpactToolCombinesScopedGraphAndTimeSeries) {
    TemporaryDirectory temporary;
    themis::RocksDBWrapper::Config config;
    config.db_path = (temporary.path() / "data").string();
    config.enable_blobdb = false;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());

    constexpr auto graphId = "assets";
    constexpr auto edgeType = "DEPENDS_ON";
    constexpr auto metric = "temperature";
    auto graph = std::make_shared<themis::GraphIndexManager>(*db);
    themis::PropertyGraphManager propertyGraph(*db);
    const auto addNode = [&](const char* id, const char* document) {
        const auto node = themis::BaseEntity::fromJson(id, document);
        return propertyGraph.addNode(node, graphId);
    };
    ASSERT_TRUE(addNode(
        "root", R"({"id":"root","location":{"type":"Point","coordinates":[10,50]}})").ok);
    ASSERT_TRUE(addNode(
        "pump", R"({"id":"pump","location":{"type":"Point","coordinates":[10.001,50]}})").ok);
    ASSERT_TRUE(addNode(
        "remote", R"({"id":"remote","location":{"type":"Point","coordinates":[12,50]}})").ok);

    const auto addEdge = [&](const char* id, const char* from, const char* to,
                             const char* type, const char* scope) {
        themis::BaseEntity edge(id);
        edge.setField("id", id);
        edge.setField("_from", from);
        edge.setField("_to", to);
        edge.setField("_type", type);
        return propertyGraph.addEdge(edge, scope);
    };
    ASSERT_TRUE(addEdge("root-pump", "root", "pump", edgeType, graphId).ok);
    ASSERT_TRUE(addEdge("pump-remote", "pump", "remote", edgeType, graphId).ok);
    ASSERT_TRUE(addEdge("foreign", "root", "remote", edgeType, "other-graph").ok);

    auto store = std::make_shared<themis::TSStore>(db->getRawDB());
    const auto addPoint = [&](const char* entity, int64_t timestamp, double value) {
        themis::TSStore::DataPoint point{};
        point.metric = metric;
        point.entity = entity;
        point.timestamp_ms = timestamp;
        point.value = value;
        return store->putDataPoint(point);
    };
    ASSERT_TRUE(addPoint("root", 1000, 10.0));
    ASSERT_TRUE(addPoint("root", 2000, 15.0));
    ASSERT_TRUE(addPoint("pump", 1000, 20.0));
    ASSERT_TRUE(addPoint("pump", 2000, 30.0));
    ASSERT_TRUE(addPoint("remote", 2000, 50.0));

    ToolRegistry tools;
    themis::llm::registerAssetImpactAnalysisTool(
        tools, db, graph, store, graphId, edgeType, metric);
    ModeSpec mode;
    themis::llm::json args = {
        {"start_asset_id", "root"}, {"max_depth", 2},
        {"baseline_start_ms", 1000}, {"current_start_ms", 2000},
        {"duration_ms", 1000}
    };
    EXPECT_TRUE(tools.invokeTool("analyze_asset_impact", args, mode).contains("error"));

    mode.tools_allowed = {"analyze_asset_impact"};
    auto result = tools.invokeTool("analyze_asset_impact", args, mode);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    ASSERT_EQ(result["assets"].size(), 3u);
    EXPECT_EQ(result["edges_examined"], 4u);
    const auto pump = std::find_if(
        result["assets"].begin(), result["assets"].end(),
        [](const auto& asset) { return asset["asset_id"] == "pump"; });
    ASSERT_NE(pump, result["assets"].end());
    EXPECT_EQ((*pump)["depth"], 1u);
    EXPECT_EQ((*pump)["baseline_mean"], 20.0);
    EXPECT_EQ((*pump)["current_mean"], 30.0);
    EXPECT_EQ((*pump)["delta"], 10.0);
    const auto remote = std::find_if(
        result["assets"].begin(), result["assets"].end(),
        [](const auto& asset) { return asset["asset_id"] == "remote"; });
    ASSERT_NE(remote, result["assets"].end());
    EXPECT_EQ((*remote)["baseline_count"], 0u);
    EXPECT_TRUE((*remote)["baseline_mean"].is_null());
    EXPECT_TRUE((*remote)["delta"].is_null());

    ToolRegistry delegatedTools;
    themis::llm::registerDelegatedAssetImpactAnalysisTool(
        delegatedTools, db, graph, store, graphId, edgeType, metric);
    const SkillPermissionSet delegatedPermissions{
        {"tool.invoke", "analyze_asset_impact"},
        {"graph.read", graphId},
        {"timeseries.read", metric}
    };
    const auto expiresAt = SkillDelegationContext::Clock::now() +
                           std::chrono::minutes(5);
    auto delegatedContext = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", delegatedPermissions, expiresAt,
        SkillBudgetLimits{1, 100, 1'000'000},
        [](std::string_view, std::string_view, const SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(delegatedContext);
    const auto delegatedResult =
        delegatedTools.invokeTool("analyze_asset_impact", args, mode,
                                  *delegatedContext);
    ASSERT_FALSE(delegatedResult.contains("error")) << delegatedResult.dump();
    const auto remaining = delegatedContext->remainingBudget();
    EXPECT_LT(remaining.max_candidates, 100u);
    EXPECT_LT(remaining.max_content_bytes, 1'000'000u);

    auto missingGraphGrant = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"tool.invoke", "analyze_asset_impact"},
                           {"timeseries.read", metric}},
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{1, 100, 1'000'000},
        [](std::string_view, std::string_view, const SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(missingGraphGrant);
    const auto denied =
        delegatedTools.invokeTool("analyze_asset_impact", args, mode,
                                  *missingGraphGrant);
    EXPECT_TRUE(denied.contains("error"));
    EXPECT_EQ(missingGraphGrant->remainingBudget().max_candidates, 100u);

    auto candidateLimited = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", delegatedPermissions,
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{1, 1, 1'000'000},
        [](std::string_view, std::string_view, const SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(candidateLimited);
    const auto candidateLimitedResult =
        delegatedTools.invokeTool("analyze_asset_impact", args, mode,
                                  *candidateLimited);
    EXPECT_TRUE(candidateLimitedResult.contains("error"));
    EXPECT_EQ(candidateLimited->remainingBudget().max_candidates, 0u);

    auto byteLimited = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", delegatedPermissions,
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{1, 100, 1},
        [](std::string_view, std::string_view, const SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(byteLimited);
    const auto byteLimitedResult =
        delegatedTools.invokeTool("analyze_asset_impact", args, mode,
                                  *byteLimited);
    EXPECT_TRUE(byteLimitedResult.contains("error"));
    EXPECT_EQ(byteLimited->remainingBudget().max_content_bytes, 1u);

    args["geo"] = {{"lon", 10}, {"lat", 50}, {"radius_m", 1000}};
    result = tools.invokeTool("analyze_asset_impact", args, mode);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    ASSERT_EQ(result["assets"].size(), 2u);
    EXPECT_EQ(result["missing_location"], 0u);

    ASSERT_TRUE(propertyGraph.addNodeLabel("pump", "critical", graphId).ok);
    result = tools.invokeTool("analyze_asset_impact", args, mode);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    EXPECT_EQ(result["assets"].size(), 2u);

    ASSERT_TRUE(addNode("root", R"({"id":"root"})").ok);
    result = tools.invokeTool("analyze_asset_impact", args, mode);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    EXPECT_EQ(result["assets"].size(), 1u);
    EXPECT_EQ(result["missing_location"], 1u);
    ASSERT_TRUE(addNode(
        "root", R"({"id":"root","location":{"type":"Point","coordinates":[10,50]}})").ok);
    ASSERT_TRUE(addNode(
        "remote", R"({"id":"remote","location":{"type":"Point","coordinates":[10,95]}})").ok);
    EXPECT_TRUE(tools.invokeTool("analyze_asset_impact", args, mode).contains("error"));
    ASSERT_TRUE(addNode(
        "remote", R"({"id":"remote","location":{"type":"Point","coordinates":[12,50]}})").ok);

    args["max_depth"] = 4;
    EXPECT_TRUE(tools.invokeTool("analyze_asset_impact", args, mode).contains("error"));

    themis::TSStore::QueryOptions strictOptions;
    strictOptions.metric = metric;
    strictOptions.entity = "root";
    strictOptions.from_timestamp_ms = 1500;
    strictOptions.to_timestamp_ms = 1500;
    strictOptions.limit = 4;
    const std::string corruptKey = "ts:temperature:root:00000000000000001500";
    ASSERT_TRUE(db->put(corruptKey, std::vector<uint8_t>{'{' }));
    const auto compatibleQuery = store->query(strictOptions);
    ASSERT_TRUE(compatibleQuery);
    EXPECT_TRUE(compatibleQuery->empty());
    const auto strictQuery = store->queryStrict(strictOptions);
    EXPECT_FALSE(strictQuery);

    strictOptions.entity = "pump";
    strictOptions.from_timestamp_ms = 1000;
    strictOptions.to_timestamp_ms = 1999;
    const std::string corruptChunkKey =
        "tsc:temperature:pump:00000000000000001000:00000000000000001999";
    ASSERT_TRUE(db->put(corruptChunkKey, std::vector<uint8_t>{'{' }));
    const auto compatibleChunkQuery = store->query(strictOptions);
    ASSERT_TRUE(compatibleChunkQuery);
    EXPECT_EQ(compatibleChunkQuery->size(), 1u);
    const auto strictChunkQuery = store->queryStrict(strictOptions);
    EXPECT_FALSE(strictChunkQuery);

    strictOptions.entity = "remote";
    const auto corruptPayload = themis::llm::json{
        {"compression", "gorilla"},
        {"data", std::vector<uint8_t>{0x47, 0x4f, 0xff}}
    }.dump();
    const std::string corruptPayloadKey =
        "tsc:temperature:remote:00000000000000001000:00000000000000001999";
    ASSERT_TRUE(db->put(
        corruptPayloadKey,
        std::vector<uint8_t>(corruptPayload.begin(), corruptPayload.end())));
    const auto compatiblePayloadQuery = store->query(strictOptions);
    ASSERT_TRUE(compatiblePayloadQuery);
    EXPECT_TRUE(compatiblePayloadQuery->empty());
    const auto strictPayloadQuery = store->queryStrict(strictOptions);
    EXPECT_FALSE(strictPayloadQuery);

    strictOptions.entity = "empty";
    const auto emptyPayload = themis::llm::json{
        {"compression", "gorilla"},
        {"data", std::vector<uint8_t>{}}
    }.dump();
    const std::string emptyPayloadKey =
        "tsc:temperature:empty:00000000000000001000:00000000000000001999";
    ASSERT_TRUE(db->put(
        emptyPayloadKey,
        std::vector<uint8_t>(emptyPayload.begin(), emptyPayload.end())));
    const auto compatibleEmptyQuery = store->query(strictOptions);
    ASSERT_TRUE(compatibleEmptyQuery);
    EXPECT_TRUE(compatibleEmptyQuery->empty());
    const auto strictEmptyQuery = store->queryStrict(strictOptions);
    EXPECT_FALSE(strictEmptyQuery);

    args["max_depth"] = 2;
    EXPECT_TRUE(tools.invokeTool("analyze_asset_impact", args, mode).contains("error"));
}

TEST(SkillRegistryTest, StrictTimeSeriesQueryMetersCompressedChunkAndDecodedPoints) {
    TemporaryDirectory temporary;
    themis::RocksDBWrapper::Config config;
    config.db_path = (temporary.path() / "data").string();
    config.enable_blobdb = false;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    themis::TSStore store(db->getRawDB());

    std::vector<themis::TSStore::DataPoint> points;
    for (int i = 0; i < 3; ++i) {
        themis::TSStore::DataPoint point{};
        point.metric = "reading";
        point.entity = "sensor";
        point.timestamp_ms = 1000 + i;
        point.value = static_cast<double>(i);
        points.push_back(std::move(point));
    }
    ASSERT_TRUE(store.putDataPoints(points));

    themis::TSStore::QueryOptions options;
    options.metric = "reading";
    options.entity = "sensor";
    options.from_timestamp_ms = 1000;
    options.to_timestamp_ms = 1002;
    options.limit = 10;
    std::size_t candidates = 0;
    std::size_t contentBytes = 0;
    options.work_meter = [&candidates, &contentBytes](
                             std::size_t newCandidates,
                             std::size_t newContentBytes) {
        candidates += newCandidates;
        contentBytes += newContentBytes;
        return true;
    };

    const auto result = store.queryStrict(options);
    ASSERT_TRUE(result);
    ASSERT_EQ(result->size(), 3u);
    EXPECT_EQ(candidates, 4u);
    EXPECT_GT(contentBytes, 0u);

    options.work_meter = [](std::size_t newCandidates, std::size_t) {
        return newCandidates == 0;
    };
    const auto rejected = store.queryStrict(options);
    EXPECT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code(),
              themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);

    options.work_meter = [](std::size_t, std::size_t) -> bool {
        throw std::runtime_error("meter failure");
    };
    const auto exceptionRejected = store.queryStrict(options);
    EXPECT_FALSE(exceptionRejected);
    EXPECT_EQ(exceptionRejected.error().code(),
              themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
}
#endif

TEST(SkillRegistryTest, OptionalToolsRemainGatedByTheActiveMode) {
    TemporaryDirectory temporary;
    const auto package =
        writeSkill(temporary.path() / "skills", "howto", "Do the task.\n");
    writeFile(package / "references" / "guide.md", "Read the guide.\n");
    auto registry = std::make_shared<SkillRegistry>(
        optionsFor(temporary.path() / "skills"));
    ASSERT_TRUE(registry->refresh());

    ToolRegistry tools;
    registerSkillTools(tools, registry);

    ModeSpec mode;
    mode.id = "agent";
    auto result = tools.invokeTool("list_skills", json::object(), mode);
    EXPECT_TRUE(result.contains("error"));
    result = tools.invokeTool(
        "read_skill_resource",
        {{"name", "howto"}, {"path", "references/guide.md"}}, mode);
    EXPECT_TRUE(result.contains("error"));

    mode.tools_allowed = {"list_skills"};
    result = tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(result.contains("skills"));
    ASSERT_EQ(result["skills"].size(), 1u);
    EXPECT_EQ(result["skills"][0]["name"], "howto");

    result = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
    EXPECT_TRUE(result.contains("error"));
    result = tools.invokeTool(
        "read_skill_resource",
        {{"name", "howto"}, {"path", "references/guide.md"}}, mode);
    EXPECT_TRUE(result.contains("error"));

    mode.tools_allowed.push_back("load_skill");
    result = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
    ASSERT_TRUE(result.contains("instructions"));
    EXPECT_EQ(result["instructions"], "Do the task.\n");

    mode.tools_allowed.push_back("read_skill_resource");
    mode.tools_denied = {"read_skill_resource"};
    result = tools.invokeTool(
        "read_skill_resource",
        {{"name", "howto"}, {"path", "references/guide.md"}}, mode);
    EXPECT_TRUE(result.contains("error"));

    mode.tools_denied.clear();
    result = tools.invokeTool(
        "read_skill_resource",
        {{"name", "howto"}, {"path", "references/guide.md"}}, mode);
    ASSERT_TRUE(result.contains("content"));
    EXPECT_EQ(result["content"], "Read the guide.\n");
}

TEST(SkillRegistryTest, RestrictedModeEnforcesOriginalPolicyDuringDispatch) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "howto");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    ToolRegistry tools;
    registerSkillTools(tools, registry);
    bool effect_called = false;
    tools.registerTool(
        {"effect_tool", "", {}, 5000},
        [&effect_called](const json&, const ModeSpec&) {
            effect_called = true;
            return json{{"ok", true}};
        });

    themis::llm::ModePack pack;
    ModeSpec mode;
    mode.id = "agent";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"*"};
    mode.tools_denied = {"load_skill"};
    pack.modes = {mode};
    auto restricted = themis::llm::restrictToSkillMode(pack);
    ASSERT_TRUE(restricted);
    const auto& safe_mode = restricted->modes.front();

    EXPECT_TRUE(tools.invokeTool("list_skills", json::object(), safe_mode)
                    .contains("skills"));
    EXPECT_TRUE(tools.invokeTool("load_skill", {{"name", "howto"}}, safe_mode)
                    .contains("error"));
    EXPECT_TRUE(tools.invokeTool("effect_tool", json::object(), safe_mode)
                    .contains("error"));
    EXPECT_FALSE(effect_called);

    pack.modes.front().tools_allowed = {"effect_tool"};
    pack.modes.front().tools_denied.clear();
    restricted = themis::llm::restrictToSkillMode(pack);
    ASSERT_TRUE(restricted);
    EXPECT_TRUE(tools.invokeTool("list_skills", json::object(),
                                 restricted->modes.front()).contains("error"));
    EXPECT_TRUE(tools.invokeTool("effect_tool", json::object(),
                                 restricted->modes.front()).contains("error"));
    EXPECT_FALSE(effect_called);
}

TEST(SkillRegistryTest, SelectedToolsRequireLiveScopedDelegationAndPinnedBytes) {
    TemporaryDirectory temporary;
    const auto package = writeSkill(temporary.path(), "howto", "Selected guide.\n");
    writeFile(package / "references" / "guide.md", "Pinned resource.\n");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    const auto descriptors = registry->list();
    ASSERT_TRUE(descriptors);
    ASSERT_EQ(descriptors->size(), 1u);
    const auto resource = registry->readResourceWithRevision("howto", "references/guide.md");
    ASSERT_TRUE(resource);

    themis::llm::SkillSelectionIssuer issuer(registry);
    themis::llm::SkillSelectionRequest request;
    request.package_root = package;
    request.name = "howto";
    request.manifest_revision_sha256 = descriptors->front().revision_sha256;
    request.authenticated_principal = "principal-1";
    request.tenant = "tenant-1";
    request.resolved_mode = "agent";
    request.policy_decision = themis::llm::SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();
    const auto manifest_selection = issuer.issue(request);
    ASSERT_TRUE(manifest_selection);
    request.resource_path = "references/guide.md";
    request.resource_revision_sha256 = resource->resource_sha256;
    const auto resource_selection = issuer.issue(request);
    ASSERT_TRUE(resource_selection);

    bool policy_allows = true;
    bool tool_allowed = true;
    const SkillDelegationContext::PermissionAuthorizer current_policy =
        [&policy_allows, &tool_allowed](std::string_view principal,
                                        std::string_view tenant,
                                        const SkillPermission& permission) {
            return policy_allows && principal == "principal-1" && tenant == "tenant-1" &&
                   (permission.action != "tool.invoke" || tool_allowed);
        };
    ToolRegistry tools;
    themis::llm::registerSelectedSkillTool(tools, issuer, *manifest_selection, current_policy);
    themis::llm::registerSelectedSkillTool(tools, issuer, *resource_selection, current_policy);
    ModeSpec mode;
    mode.id = "agent";
    mode.tools_allowed = {"load_skill", "read_skill_resource"};
    const auto expiry = SkillDelegationContext::Clock::now() + std::chrono::minutes(5);
    const SkillPermissionSet grants{
        {"tool.invoke", "load_skill"}, {"tool.invoke", "read_skill_resource"},
        {"skill.read", "howto"}, {"skill.resource.read", "howto/references/guide.md"}};
    auto context = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", grants, expiry,
        SkillBudgetLimits{20, 20, 32768}, allowTestPermissions());
    ASSERT_TRUE(context);
    EXPECT_TRUE(tools.invokeTool("load_skill", json::object(), mode).contains("error"));
    EXPECT_TRUE(tools.invokeTool("load_skill", {{"name", "other"}}, mode, *context)
                    .contains("error"));
    auto result = tools.invokeTool("load_skill", json::object(), mode, *context);
    ASSERT_TRUE(result.contains("instructions"));
    EXPECT_EQ(result["instructions"], "Selected guide.\n");
    result = tools.invokeTool("read_skill_resource", json::object(), mode, *context);
    ASSERT_TRUE(result.contains("content"));
    EXPECT_EQ(result["content"], "Pinned resource.\n");
    tool_allowed = false;
    EXPECT_TRUE(tools.invokeTool("load_skill", json::object(), mode, *context)
                    .contains("error"));
    tool_allowed = true;

    ToolRegistry revoked_after_read;
    int resource_checks = 0;
    themis::llm::registerSelectedSkillTool(
        revoked_after_read, issuer, *resource_selection,
        [&resource_checks](std::string_view, std::string_view,
                           const SkillPermission& permission) {
            return permission.action != "skill.resource.read" ||
                   ++resource_checks < 3;
        });
    const auto revoked = revoked_after_read.invokeTool(
        "read_skill_resource", json::object(), mode, *context);
    EXPECT_TRUE(revoked.contains("error"));
    EXPECT_FALSE(revoked.contains("content"));

    const auto short_expiry = SkillDelegationContext::Clock::now() +
                              std::chrono::seconds(2);
    auto expiring_context = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", grants, short_expiry,
        SkillBudgetLimits{2, 2, 32768}, allowTestPermissions());
    ASSERT_TRUE(expiring_context);
    ToolRegistry expiring_tools;
    int invocation_checks = 0;
    themis::llm::registerSelectedSkillTool(
        expiring_tools, issuer, *resource_selection,
        [&invocation_checks, short_expiry](
            std::string_view, std::string_view, const SkillPermission& permission) {
            if (permission.action == "tool.invoke" && ++invocation_checks == 3) {
                std::this_thread::sleep_until(short_expiry + std::chrono::milliseconds(10));
            }
            return true;
        });
    const auto expired = expiring_tools.invokeTool(
        "read_skill_resource", json::object(), mode, *expiring_context);
    EXPECT_EQ(invocation_checks, 3);
    EXPECT_TRUE(expired.contains("error"));
    EXPECT_FALSE(expired.contains("content"));

    auto other_tenant = SkillDelegationContext::createRoot(
        "principal-1", "tenant-2", grants, expiry, SkillBudgetLimits{2, 2, 32768},
        [](std::string_view, std::string_view, const SkillPermission&) { return true; });
    ASSERT_TRUE(other_tenant);
    EXPECT_TRUE(tools.invokeTool("load_skill", json::object(), mode, *other_tenant)
                    .contains("error"));
    auto missing_resource_grant = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"tool.invoke", "read_skill_resource"}, {"skill.read", "howto"}},
        expiry, SkillBudgetLimits{2, 2, 32768}, allowTestPermissions());
    ASSERT_TRUE(missing_resource_grant);
    EXPECT_TRUE(tools.invokeTool("read_skill_resource", json::object(), mode,
                                 *missing_resource_grant).contains("error"));
    auto no_bytes = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1", grants, expiry,
        SkillBudgetLimits{2, 2, 0}, allowTestPermissions());
    ASSERT_TRUE(no_bytes);
    EXPECT_TRUE(tools.invokeTool("load_skill", json::object(), mode, *no_bytes)
                    .contains("error"));
    policy_allows = false;
    EXPECT_TRUE(tools.invokeTool("load_skill", json::object(), mode, *context)
                    .contains("error"));
    policy_allows = true;
    writeFile(package / "references" / "guide.md", "Changed resource.\n");
    EXPECT_TRUE(tools.invokeTool("read_skill_resource", json::object(), mode, *context)
                    .contains("error"));
}

TEST(SkillRegistryTest, SelectedExecutionAttenuatesModeAndIsOneShot) {
    TemporaryDirectory temporary;
    const auto package = writeSkill(temporary.path(), "howto", "Selected guide.\n");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    const auto descriptors = registry->list();
    ASSERT_TRUE(descriptors);
    ASSERT_EQ(descriptors->size(), 1u);
    themis::llm::SkillSelectionIssuer issuer(registry);
    themis::llm::SkillSelectionRequest request;
    request.package_root = package;
    request.name = "howto";
    request.manifest_revision_sha256 = descriptors->front().revision_sha256;
    request.authenticated_principal = "principal-1";
    request.tenant = "tenant-1";
    request.resolved_mode = "agent";
    request.policy_decision = themis::llm::SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();
    const auto selection = issuer.issue(request);
    ASSERT_TRUE(selection);
    auto delegation = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"tool.invoke", "load_skill"}, {"skill.read", "howto"}},
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{10, 10, 32768}, allowTestPermissions());
    ASSERT_TRUE(delegation);
    auto context = std::make_shared<SkillDelegationContext>(*delegation);
    themis::llm::ModePack pack;
    ModeSpec mode;
    mode.id = "agent";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"*"};
    mode.budgets.max_tokens = 2048;
    pack.modes = {mode};
    auto plugin = std::make_shared<RecordingSkillPlugin>();
    auto runtime = themis::llm::test::makeRuntimePlugin(plugin);
    EXPECT_FALSE(themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "wrong-runtime-slot"));
    auto execution = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(execution);
    auto result = (*execution)->run("Do the task", "request-1");
    ASSERT_TRUE(result.success) << result.error;
    ASSERT_TRUE(plugin->last_request);
    EXPECT_EQ(plugin->last_request->tenant_id, "tenant-1");
    EXPECT_EQ(plugin->last_request->max_tokens, 512);
    EXPECT_NE(plugin->last_request->prompt.find("Selected guide."), std::string::npos);
    EXPECT_NE(plugin->last_request->prompt.find("Do the task"), std::string::npos);
    EXPECT_FALSE((*execution)->run("again").success);

    plugin->next_text = R"({"name":"effect_tool","arguments":{}})";
    auto untrusted_execution = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(untrusted_execution);
    const auto rejected_tool = (*untrusted_execution)->run("Do the task");
    EXPECT_FALSE(rejected_tool.success);
    EXPECT_FALSE(rejected_tool.error.empty());
    EXPECT_EQ(rejected_tool.error.find("effect_tool"), std::string::npos);
    EXPECT_TRUE(rejected_tool.text.empty());
    EXPECT_TRUE(rejected_tool.raw_response.is_null());
    EXPECT_FALSE(rejected_tool.metadata.extra.contains("agentic_tool_name"));

    plugin->next_text = R"({"name":"load_skill","arguments":"invalid"})";
    auto invalid_execution = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(invalid_execution);
    const auto invalid_tool = (*invalid_execution)->run("Do the task");
    EXPECT_FALSE(invalid_tool.success);
    EXPECT_FALSE(invalid_tool.error.empty());
    EXPECT_TRUE(invalid_tool.text.empty());
    EXPECT_TRUE(invalid_tool.raw_response.is_null());

    plugin->next_success = false;
    plugin->next_text = R"({"name":"load_skill","arguments":{}})";
    auto failed_inference = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(failed_inference);
    const auto failed_result = (*failed_inference)->run("Do the task");
    EXPECT_FALSE(failed_result.success);
    EXPECT_TRUE(failed_result.text.empty());
    EXPECT_TRUE(failed_result.metadata.tool_calls_made.empty());
    EXPECT_EQ(failed_result.metadata.extra["agentic_tool_dispatch"],
              "skipped_upstream_failure");

    auto bounded_delegation = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{{"tool.invoke", "load_skill"}, {"skill.read", "howto"}},
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{2, 2, 1024}, allowTestPermissions());
    ASSERT_TRUE(bounded_delegation);
    plugin->failure_message = std::string(4096, 'x');
    auto bounded_failure = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection,
        std::make_shared<SkillDelegationContext>(*bounded_delegation),
        allowTestPermissions(), runtime, "test-runtime-slot");
    ASSERT_TRUE(bounded_failure);
    const auto bounded_result = (*bounded_failure)->run("Do the task");
    EXPECT_FALSE(bounded_result.success);
    EXPECT_EQ(bounded_result.error, "selected skill response budget exhausted");
    EXPECT_TRUE(bounded_result.text.empty());
    plugin->next_success = true;

    bool tool_allowed = true;
    const SkillDelegationContext::PermissionAuthorizer changing_policy =
        [&tool_allowed](std::string_view principal, std::string_view tenant,
                        const SkillPermission& permission) {
            return principal == "principal-1" && tenant == "tenant-1" &&
                   (permission.action != "tool.invoke" || tool_allowed);
        };
    plugin->next_text = "answer";
    plugin->on_generate = [&tool_allowed] { tool_allowed = false; };
    auto revoked_execution = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context,         changing_policy, runtime, "test-runtime-slot");
    ASSERT_TRUE(revoked_execution);
    const auto revoked = (*revoked_execution)->run("Do the task");
    EXPECT_FALSE(revoked.success);
    EXPECT_TRUE(revoked.text.empty());
    plugin->on_generate = {};
    auto short_pack = pack;
    short_pack.modes.front().budgets.timeout_ms = 500;
    int invocation_checks = 0;
    const auto slow_policy = [&invocation_checks](
        std::string_view, std::string_view, const SkillPermission& permission) {
        if (permission.action == "tool.invoke" && ++invocation_checks == 4) {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
        }
        return true;
    };
    plugin->last_request.reset();
    auto slow_execution = themis::llm::SelectedSkillExecution::create(
        short_pack, issuer, *selection, context, slow_policy,
        runtime, "test-runtime-slot");
    ASSERT_TRUE(slow_execution);
    const auto timed_out = (*slow_execution)->run("Do the task");
    ASSERT_TRUE(plugin->last_request);
    EXPECT_EQ(invocation_checks, 4);
    EXPECT_FALSE(timed_out.success);
    EXPECT_TRUE(timed_out.text.empty());
    auto data_pack = pack;
    data_pack.modes.front().tools_allowed =
        {"load_skill", "read_tenant_entity"};
    auto data_delegation = SkillDelegationContext::createRoot(
        "principal-1", "tenant-1",
        SkillPermissionSet{
            {"tool.invoke", "load_skill"},
            {"skill.read", "howto"},
            {"tool.invoke", "read_tenant_entity"}},
        SkillDelegationContext::Clock::now() + std::chrono::minutes(5),
        SkillBudgetLimits{10, 10, 32768}, allowTestPermissions());
    ASSERT_TRUE(data_delegation);
    plugin->reported_tokens = 0;
    plugin->next_text =
        R"({"name":"read_tenant_entity","arguments":{"collection":"reports","primary_key":"one"}})";
    const std::array<std::string_view, 1> data_tools{"read_tenant_entity"};
    auto data_execution = themis::llm::SelectedSkillExecution::create(
        data_pack, issuer, *selection,
        std::make_shared<SkillDelegationContext>(*data_delegation),
        allowTestPermissions(), runtime, "test-runtime-slot",
        data_tools, registerTestEntityTool);
    ASSERT_TRUE(data_execution);
    const auto data_result = (*data_execution)->run("Read one entity");
    ASSERT_TRUE(data_result.success) << data_result.error;
    EXPECT_TRUE(data_result.metadata.tool_calls_made == std::vector<std::string>{
                    "read_tenant_entity"});
    plugin->reported_tokens = 513;
    auto excessive_output = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(excessive_output);
    const auto excessive = (*excessive_output)->run("Do the task");
    EXPECT_FALSE(excessive.success);
    EXPECT_TRUE(excessive.text.empty());
    plugin->reported_tokens = 0;
    plugin->last_request.reset();
    auto stale_execution = themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot");
    ASSERT_TRUE(stale_execution);
    writeFile(package / "SKILL.md",
              "---\nname: howto\ndescription: Guide for howto.\n---\nChanged.\n");
    EXPECT_FALSE((*stale_execution)->run("Do the task").success);
    EXPECT_FALSE(plugin->last_request);

    pack.modes.front().tools_denied = {"load_skill"};
    EXPECT_FALSE(themis::llm::SelectedSkillExecution::create(
        pack, issuer, *selection, context, allowTestPermissions(),
        runtime, "test-runtime-slot"));
}

TEST(SkillRegistryTest, AdapterPropagatesRegistryErrors) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "howto");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ToolRegistry tools;
    registerSkillTools(tools, registry);
    ModeSpec mode;
    mode.tools_allowed = {"list_skills", "load_skill", "read_skill_resource"};

    auto result = tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(result.contains("error_code"));
    EXPECT_EQ(result["error_code"],
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED));
    EXPECT_FALSE(result.contains("skills"));

    ASSERT_TRUE(registry->refresh());
    result = tools.invokeTool("load_skill", {{"name", "missing"}}, mode);
    ASSERT_TRUE(result.contains("error_code"));
    EXPECT_EQ(result["error_code"],
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_NOT_FOUND));
    EXPECT_FALSE(result.contains("instructions"));

    result = tools.invokeTool(
        "read_skill_resource", {{"name", "howto"}, {"path", "../outside"}}, mode);
    ASSERT_TRUE(result.contains("error_code"));
    EXPECT_EQ(result["error_code"],
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE));
    EXPECT_FALSE(result.contains("content"));
}

TEST(SkillRegistryTest, AdapterRejectsStaleManifestUntilRefresh) {
    TemporaryDirectory temporary;
    const auto package = writeSkill(temporary.path(), "howto", "Original.\n");
    writeFile(package / "guide.md", "First resource.\n");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    ToolRegistry tools;
    registerSkillTools(tools, registry);
    ModeSpec mode;
    mode.tools_allowed = {"list_skills", "load_skill", "read_skill_resource"};

    const auto initial_list =
        tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(initial_list.contains("skills"));
    ASSERT_EQ(initial_list["skills"].size(), 1u);
    ASSERT_TRUE(initial_list["skills"][0].contains("revision_sha256"));
    const auto initial_digest = initial_list["skills"][0]["revision_sha256"];
    const auto original = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
    ASSERT_TRUE(original.contains("revision_sha256"));
    EXPECT_EQ(original["revision_sha256"], initial_digest);
    const auto first_resource = tools.invokeTool(
        "read_skill_resource", {{"name", "howto"}, {"path", "guide.md"}}, mode);
    ASSERT_TRUE(first_resource.contains("resource_sha256"));
    EXPECT_EQ(first_resource["manifest_sha256"], initial_digest);

    writeSkill(temporary.path(), "howto", "Changed.\n");
    const auto stale_load = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
    ASSERT_TRUE(stale_load.contains("error_code"));
    EXPECT_EQ(stale_load["error_code"],
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_INVALID_METADATA));
    EXPECT_FALSE(stale_load.contains("instructions"));
    EXPECT_FALSE(stale_load.contains("revision_sha256"));
    const auto stale_resource = tools.invokeTool(
        "read_skill_resource", {{"name", "howto"}, {"path", "guide.md"}}, mode);
    ASSERT_TRUE(stale_resource.contains("error_code"));
    EXPECT_EQ(stale_resource["error_code"],
              static_cast<int>(ErrorCode::ERR_LLM_SKILL_INVALID_METADATA));
    EXPECT_FALSE(stale_resource.contains("content"));
    EXPECT_FALSE(stale_resource.contains("manifest_sha256"));
    EXPECT_FALSE(stale_resource.contains("resource_sha256"));
    const auto stale_list =
        tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(stale_list.contains("skills"));
    ASSERT_EQ(stale_list["skills"].size(), 1u);
    EXPECT_EQ(stale_list["skills"][0]["revision_sha256"], initial_digest);

    ASSERT_TRUE(registry->refresh());
    const auto refreshed_list =
        tools.invokeTool("list_skills", json::object(), mode);
    ASSERT_TRUE(refreshed_list.contains("skills"));
    ASSERT_EQ(refreshed_list["skills"].size(), 1u);
    const auto refreshed_digest = refreshed_list["skills"][0]["revision_sha256"];
    EXPECT_NE(refreshed_digest, initial_digest);
    const auto refreshed = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
    ASSERT_TRUE(refreshed.contains("instructions"));
    EXPECT_EQ(refreshed["instructions"], "Changed.\n");
    EXPECT_EQ(refreshed["revision_sha256"], refreshed_digest);
    writeFile(package / "guide.md", "Second resource.\n");
    const auto changed_resource = tools.invokeTool(
        "read_skill_resource", {{"name", "howto"}, {"path", "guide.md"}}, mode);
    ASSERT_TRUE(changed_resource.contains("resource_sha256"));
    EXPECT_EQ(changed_resource["content"], "Second resource.\n");
    EXPECT_EQ(changed_resource["manifest_sha256"], refreshed_digest);
    EXPECT_NE(changed_resource["resource_sha256"], first_resource["resource_sha256"]);
}

TEST(SkillRegistryTest, AdapterRejectsMissingOrNonStringInputs) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "howto");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    ToolRegistry tools;
    registerSkillTools(tools, registry);
    ModeSpec mode;
    mode.tools_allowed = {"list_skills", "load_skill", "read_skill_resource"};

    const std::vector<themis::llm::json> invalid_list{
        nullptr, {{"unexpected", true}}};
    for (const auto& args : invalid_list) {
        const auto result = tools.invokeTool("list_skills", args, mode);
        ASSERT_TRUE(result.contains("error_code"));
        EXPECT_EQ(result["error_code"],
                  static_cast<int>(ErrorCode::ERR_TOOL_INVALID_INPUT));
        EXPECT_FALSE(result.contains("skills"));
    }

    const std::vector<themis::llm::json> invalid_load{
        nullptr, themis::llm::json::object(), {{"name", 42}},
        {{"name", "howto"}, {"unexpected", true}}};
    for (const auto& args : invalid_load) {
        const auto result = tools.invokeTool("load_skill", args, mode);
        ASSERT_TRUE(result.contains("error_code"));
        EXPECT_EQ(result["error_code"], static_cast<int>(ErrorCode::ERR_TOOL_INVALID_INPUT));
        EXPECT_FALSE(result.contains("instructions"));
        EXPECT_FALSE(result.contains("revision_sha256"));
    }

    const std::vector<themis::llm::json> invalid_resource{
        nullptr, themis::llm::json::object(), {{"name", "howto"}},
        {{"path", "guide.md"}}, {{"name", 42}, {"path", "guide.md"}},
        {{"name", "howto"}, {"path", false}},
        {{"name", "howto"}, {"path", "guide.md"}, {"unexpected", true}}};
    for (const auto& args : invalid_resource) {
        const auto result = tools.invokeTool("read_skill_resource", args, mode);
        ASSERT_TRUE(result.contains("error_code"));
        EXPECT_EQ(result["error_code"], static_cast<int>(ErrorCode::ERR_TOOL_INVALID_INPUT));
        EXPECT_FALSE(result.contains("content"));
        EXPECT_FALSE(result.contains("manifest_sha256"));
        EXPECT_FALSE(result.contains("resource_sha256"));
    }
}

TEST(SkillRegistryTest, AdapterRetainsRegistryAndLoadingDoesNotInvokeOtherTools) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path(), "howto", "Invoke effect_tool.\n");
    auto registry = std::make_shared<SkillRegistry>(optionsFor(temporary.path()));
    ASSERT_TRUE(registry->refresh());
    std::weak_ptr<SkillRegistry> weak_registry = registry;
    int calls = 0;
    {
        ToolRegistry tools;
        themis::llm::ToolSpec effect;
        effect.name = "effect_tool";
        tools.registerTool(effect, [&calls](const themis::llm::json&,
                                           const ModeSpec&) {
            ++calls;
            return themis::llm::json{{"ok", true}};
        });
        registerSkillTools(tools, registry);
        registry.reset();
        ASSERT_FALSE(weak_registry.expired());

        ModeSpec mode;
        mode.tools_allowed = {"load_skill", "effect_tool"};
        const auto loaded = tools.invokeTool("load_skill", {{"name", "howto"}}, mode);
        ASSERT_TRUE(loaded.contains("instructions"));
        EXPECT_EQ(loaded["instructions"], "Invoke effect_tool.\n");
        EXPECT_EQ(calls, 0);
        const auto invoked = tools.invokeTool("effect_tool", {}, mode);
        EXPECT_EQ(invoked["ok"], true);
        EXPECT_EQ(calls, 1);
    }
    EXPECT_TRUE(weak_registry.expired());
}

TEST(SkillRegistryTest, NullRegistryDoesNotRegisterTools) {
    ToolRegistry tools;
    EXPECT_THROW(registerSkillTools(tools, nullptr), std::invalid_argument);
    EXPECT_TRUE(tools.listTools().empty());
}

TEST(SkillRegistryTest, ToolNameConflictDoesNotRegisterPartialSkillTools) {
    ToolRegistry tools;
    themis::llm::ToolSpec conflicting;
    conflicting.name = "load_skill";
    tools.registerTool(conflicting, [](const themis::llm::json&,
                                       const ModeSpec&) {
        return themis::llm::json::object();
    });

    auto registry = std::make_shared<SkillRegistry>(SkillRegistryOptions{});
    EXPECT_THROW(registerSkillTools(tools, std::move(registry)),
                 std::invalid_argument);

    const auto names = tools.listTools();
    ASSERT_EQ(names.size(), 1u);
    EXPECT_EQ(names.front(), "load_skill");
}

} // namespace
