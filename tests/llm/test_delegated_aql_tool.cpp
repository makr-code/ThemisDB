#include "llm/delegated_aql_tool.h"
#include "llm/skill_delegation_context.h"
#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

using namespace themis;
using namespace themis::llm;

class DelegatedAqlToolTest : public ::testing::Test {
protected:
    void SetUp() override {
        RocksDBWrapper::Config config;
        config.db_path =
            (std::filesystem::temp_directory_path() /
             ("themis_delegated_aql_" +
              std::to_string(std::chrono::steady_clock::now()
                                 .time_since_epoch().count())))
                .string();
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
        engine_ = std::make_shared<query::QueryEngine>(*db_, *index_);
    }

    void TearDown() override {
        engine_.reset();
        index_.reset();
        if (db_) {
            db_->close();
        }
    }

    std::shared_ptr<const SkillDelegationContext> context(
        SkillPermissionSet permissions =
            {{"tool.invoke", "aql_read"}, {"aql.read", "reports"}},
        SkillBudgetLimits limits = {4, 4, 65536}) const {
        auto result = SkillDelegationContext::createRoot(
            "principal", "tenant", std::move(permissions),
            SkillDelegationContext::Clock::now() + std::chrono::seconds(5),
            limits,
            [](std::string_view, std::string_view, const SkillPermission&) {
                return true;
            });
        if (!result) {
            return nullptr;
        }
        return std::make_shared<SkillDelegationContext>(*result);
    }

    DelegatedAqlToolBinding binding() const {
        DelegatedAqlToolBinding result;
        result.query_engine = engine_;
        result.principal_id = "principal";
        result.tenant_id = "tenant";
        result.credential_id = "credential";
        result.collection = "reports";
        result.authorize =
            [](std::string_view principal, std::string_view tenant,
               const SkillPermission& permission) {
                return principal == "principal" && tenant == "tenant" &&
                       ((permission.action == "tool.invoke" &&
                         permission.resource == "aql_read") ||
                        (permission.action == "aql.read" &&
                         permission.resource == "reports"));
            };
        result.validate_credential =
            [](std::string_view principal, std::string_view tenant,
               std::string_view credential) {
                return principal == "principal" && tenant == "tenant" &&
                       credential == "credential";
            };
        return result;
    }

    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::shared_ptr<query::QueryEngine> engine_;
};

TEST_F(DelegatedAqlToolTest, DeniesForeignCollectionAndMutation) {
    ToolRegistry tools;
    registerDelegatedAqlTool(tools, binding());
    ModeSpec mode;
    mode.tools_allowed = {"aql_read"};

    const auto denied_collection = tools.invokeTool(
        "aql_read",
        {{"collection", "secrets"},
         {"query", "FOR row IN secrets RETURN row"}},
        mode, *context());
    EXPECT_EQ(denied_collection["outcome"], "denied");
    EXPECT_EQ(denied_collection["error_code"],
              static_cast<int>(errors::ErrorCode::ERR_QUERY_ACCESS_DENIED));
    ModeSpec denied_mode;
    const auto denied_tool = tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "FOR row IN reports RETURN row"}},
        denied_mode, *context());
    EXPECT_TRUE(denied_tool.contains("error"));

    const auto denied_mutation = tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "REMOVE { _key: 'one' } IN reports"}},
        mode, *context());
    EXPECT_EQ(denied_mutation["outcome"], "denied");

    const auto denied_document = tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "// FOR row IN reports\nRETURN DOCUMENT('secrets', 'one')"}},
        mode, *context());
    EXPECT_EQ(denied_document["outcome"], "denied");
    EXPECT_EQ(denied_document["error_code"],
              static_cast<int>(errors::ErrorCode::ERR_QUERY_ACCESS_DENIED));

    const auto denied_graph = tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "FOR v IN 1..1 OUTBOUND 'reports/start' GRAPH 'secret_graph' RETURN v"}},
        mode, *context());
    EXPECT_EQ(denied_graph["outcome"], "denied");
}

TEST_F(DelegatedAqlToolTest, DistinguishesUnavailablePolicyAndTimeout) {
    ModeSpec mode;
    mode.tools_allowed = {"aql_read"};

    auto unavailable_binding = binding();
    std::atomic<int> checks{0};
    unavailable_binding.authorize =
        [&checks](std::string_view, std::string_view, const SkillPermission&) {
            if (checks.fetch_add(1) >= 2) {
                throw std::runtime_error("policy service unavailable");
            }
            return true;
        };
    ToolRegistry unavailable_tools;
    registerDelegatedAqlTool(unavailable_tools, unavailable_binding);
    const auto unavailable = unavailable_tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "FOR row IN reports RETURN row"}},
        mode, *context());
    EXPECT_EQ(unavailable["outcome"], "unavailable");

    auto timeout_binding = binding();
    timeout_binding.timeout_ms = 1;
    int policy_invocations = 0;
    timeout_binding.authorize =
        [&policy_invocations](std::string_view, std::string_view,
                              const SkillPermission&) {
            ++policy_invocations;
            if (policy_invocations == 4) {
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            return true;
        };
    ToolRegistry timeout_tools;
    registerDelegatedAqlTool(timeout_tools, timeout_binding);
    const auto timed_out = timeout_tools.invokeTool(
        "aql_read",
        {{"collection", "reports"},
         {"query", "FOR row IN reports RETURN row"}},
        mode, *context());
    EXPECT_EQ(timed_out["outcome"], "timeout");
    EXPECT_EQ(timed_out["error_code"],
              static_cast<int>(errors::ErrorCode::ERR_QUERY_TIMEOUT));
}

} // namespace
