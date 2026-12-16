#include <gtest/gtest.h>

#include "api/themisdb_grpc_service.h"
#include "api/themisdb_grpc_service_factory.h"
#include "server/scoped_vector_reader_resolver.h"
#include "themis/base/interfaces/index_interface.h"
#include "themis/base/interfaces/query_interface.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "index/detail/vector_ownership_schema.h"
#include "query/aql_runner.h"
#include "query/query_engine.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"

#include <grpcpp/grpcpp.h>
#include "themisdb.grpc.pb.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

class CooperativeVectorIndex final : public themis::IVectorIndex {
public:
    [[nodiscard]] bool insert(std::string_view, const std::vector<float>&) override {
        return true;
    }

    [[nodiscard]] bool remove(std::string_view) override { return true; }

    [[nodiscard]] std::vector<themis::VectorSearchResult> search(
        const std::vector<float>&,
        uint32_t,
        const themis::IExpressionEvaluator*) const override {
        return {themis::VectorSearchResult("result", 0.25f)};
    }

    [[nodiscard]] themis::VectorSearchOutcome search(
        const std::vector<float>&,
        uint32_t,
        const themis::IExpressionEvaluator* evaluator,
        const themis::query::RequestContext& request) const override {
        ++cooperative_search_calls;
        evaluator_received.store(evaluator != nullptr, std::memory_order_release);
        entered.store(true, std::memory_order_release);
        while (!request.shouldStop()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        return {{}, request.stopReason()};
    }

    [[nodiscard]] std::vector<themis::VectorSearchResult> rangeSearch(
        const std::vector<float>&,
        float,
        const themis::IExpressionEvaluator*) const override {
        return {};
    }

    [[nodiscard]] std::string getName() const override { return "cooperative"; }
    [[nodiscard]] uint32_t getDimension() const override { return 1; }
    [[nodiscard]] std::string getStatistics() const override { return "{}"; }

    mutable std::atomic<unsigned int> cooperative_search_calls{0};
    mutable std::atomic<bool> evaluator_received{false};
    mutable std::atomic<bool> entered{false};
};

class StaticVectorIndex final : public themis::IVectorIndex {
public:
    explicit StaticVectorIndex(
        std::vector<themis::VectorSearchResult> results =
            {themis::VectorSearchResult("result", 0.25f)},
        uint32_t dimension = 1)
        : results_(std::move(results)), dimension_(dimension) {}

    [[nodiscard]] bool insert(std::string_view, const std::vector<float>&) override {
        return true;
    }

    [[nodiscard]] bool remove(std::string_view) override { return true; }

    [[nodiscard]] std::vector<themis::VectorSearchResult> search(
        const std::vector<float>&,
        uint32_t k,
        const themis::IExpressionEvaluator* evaluator) const override {
        ++search_calls;
        last_k = k;
        evaluator_received.store(evaluator != nullptr, std::memory_order_release);
        if (evaluator) {
            evaluator_supported.store(
                evaluator->get_expression_type() == "themis_json_context_v1",
                std::memory_order_release);
        }
        return results_;
    }

    [[nodiscard]] std::vector<themis::VectorSearchResult> rangeSearch(
        const std::vector<float>&,
        float,
        const themis::IExpressionEvaluator*) const override {
        return {};
    }

    [[nodiscard]] std::string getName() const override { return "static"; }
    [[nodiscard]] uint32_t getDimension() const override { return dimension_; }
    [[nodiscard]] std::string getStatistics() const override { return "{}"; }

    mutable std::atomic<unsigned int> search_calls{0};
    mutable std::atomic<uint32_t> last_k{0};
    mutable std::atomic<bool> evaluator_received{false};
    mutable std::atomic<bool> evaluator_supported{false};

private:
    std::vector<themis::VectorSearchResult> results_;
    uint32_t dimension_;
};

class FailingVectorIndex final : public themis::IVectorIndex {
public:
    [[nodiscard]] bool insert(std::string_view,
                              const std::vector<float>&) override { return true; }
    [[nodiscard]] bool remove(std::string_view) override { return true; }
    [[nodiscard]] std::vector<themis::VectorSearchResult> search(
        const std::vector<float>&, uint32_t,
        const themis::IExpressionEvaluator*) const override { return {}; }
    [[nodiscard]] themis::VectorSearchOutcome search(
        const std::vector<float>&, uint32_t,
        const themis::IExpressionEvaluator*,
        const themis::query::RequestContext&) const override {
        return {{}, themis::query::StopReason::None,
                std::string("scoped provider failed")};
    }
    [[nodiscard]] std::vector<themis::VectorSearchResult> rangeSearch(
        const std::vector<float>&, float,
        const themis::IExpressionEvaluator*) const override { return {}; }
    [[nodiscard]] std::string getName() const override { return "failing"; }
    [[nodiscard]] uint32_t getDimension() const override { return 1; }
    [[nodiscard]] std::string getStatistics() const override { return "{}"; }
};

class ExactVectorReaderResolver final
    : public themis::server::ScopedVectorReaderResolver {
public:
    using Binding = std::pair<std::string, std::shared_ptr<themis::IVectorIndex>>;

    explicit ExactVectorReaderResolver(
        std::vector<Binding> bindings = {})
        : bindings_(std::move(bindings)) {}

    [[nodiscard]] std::shared_ptr<themis::IVectorIndex> resolve(
        std::string_view tenant_id,
        std::string_view collection) const override {
        ++resolve_calls;
        last_tenant = std::string(tenant_id);
        last_collection = std::string(collection);
        for (const auto& [configured_collection, provider] : bindings_) {
            if (tenant_id == "tenant-test" &&
                collection == configured_collection) {
                return provider;
            }
        }
        return {};
    }

    mutable std::atomic<unsigned int> resolve_calls{0};
    mutable std::string last_tenant;
    mutable std::string last_collection;

private:
    std::vector<Binding> bindings_;
};

std::shared_ptr<ExactVectorReaderResolver> readerResolverFor(
    std::shared_ptr<themis::IVectorIndex> index) {
    if (!index) {
        return {};
    }
    return std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", std::move(index)}});
}

/// Query engine used to exercise the AQL stages of FullTextSearch/HybridSearch.
/// cooperative=true overrides the context-aware execute() and polls the request;
/// cooperative=false only implements the legacy overload (checkpoint-only default).
class StubQueryEngine final : public themis::IQueryEngine {
public:
    explicit StubQueryEngine(
        bool cooperative,
        std::string output = R"([{"_key":"doc1"}])")
        : cooperative_(cooperative), output_(std::move(output)) {}

    using themis::IQueryEngine::execute;

    [[nodiscard]] themis::Result<std::string> execute(
        const std::string& query) override {
        ++legacy_calls;
        last_query = query;
        return output_;
    }

    [[nodiscard]] themis::Result<std::string> execute(
        const std::string& query,
        const std::string& bind_vars_json,
        const themis::query::RequestContext& request,
        themis::query::StopReason& stop_reason) override {
        ++execute_calls;
        if (!cooperative_) {
            return themis::IQueryEngine::execute(query, bind_vars_json, request, stop_reason);
        }
        ++cooperative_calls;
        entered.store(true, std::memory_order_release);
        while (!request.shouldStop()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        stop_reason = request.stopReason();
        return themis::Err<std::string>(
            themis::errors::ErrorCode::ERR_QUERY_CANCELLED, "stopped in flight");
    }

    [[nodiscard]] themis::Result<void> validate(const std::string&) const override {
        return {};
    }
    [[nodiscard]] themis::Result<std::unique_ptr<themis::IExpressionEvaluator>>
    createExpressionEvaluator() const override {
        return themis::Err<std::unique_ptr<themis::IExpressionEvaluator>>(
            themis::errors::ErrorCode::ERR_UNKNOWN, "unused");
    }
    [[nodiscard]] themis::Result<std::string> explainQuery(const std::string&) const override {
        return std::string("{}");
    }

    std::atomic<unsigned int> legacy_calls{0};
    std::atomic<unsigned int> cooperative_calls{0};
    std::atomic<unsigned int> execute_calls{0};
    std::atomic<bool> entered{false};
    std::string last_query;

private:
    bool cooperative_;
    std::string output_;
};

class FailingQueryEngine final : public themis::IQueryEngine {
public:
    [[nodiscard]] themis::Result<std::string> execute(
        const std::string&) override {
        return themis::Err<std::string>(
            themis::errors::ErrorCode::ERR_QUERY_INVALID, "aql failed");
    }
    [[nodiscard]] themis::Result<void> validate(
        const std::string&) const override { return {}; }
    [[nodiscard]] themis::Result<std::unique_ptr<themis::IExpressionEvaluator>>
    createExpressionEvaluator() const override {
        return themis::Err<std::unique_ptr<themis::IExpressionEvaluator>>(
            themis::errors::ErrorCode::ERR_UNKNOWN, "unused");
    }
    [[nodiscard]] themis::Result<std::string> explainQuery(
        const std::string&) const override { return std::string("{}"); }
};

/// Engine whose legacy execute() blocks until released, to show that the default
/// checkpoint-only overload cannot interrupt a running call but discards the result.
class BlockingLegacyEngine final : public themis::IQueryEngine {
public:
    [[nodiscard]] themis::Result<std::string> execute(const std::string&) override {
        entered.store(true, std::memory_order_release);
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        return std::string("[{\"_key\":\"late\"}]");
    }
    [[nodiscard]] themis::Result<void> validate(const std::string&) const override {
        return {};
    }
    [[nodiscard]] themis::Result<std::unique_ptr<themis::IExpressionEvaluator>>
    createExpressionEvaluator() const override {
        return themis::Err<std::unique_ptr<themis::IExpressionEvaluator>>(
            themis::errors::ErrorCode::ERR_UNKNOWN, "unused");
    }
    [[nodiscard]] themis::Result<std::string> explainQuery(const std::string&) const override {
        return std::string("{}");
    }
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
};

void setValidVector(themis::api::Vector* vector) {
    vector->add_values(0.0f);
}

void setEqualityFilter(
    themis::api::FilteredVectorSearchRequest& request,
    std::string field = "category",
    std::string value = R"("allowed")") {
    auto* filter = request.add_filters();
    filter->set_field(std::move(field));
    filter->set_operator_("eq");
    filter->set_value(std::move(value));
}

std::shared_ptr<themis::AuthMiddleware> configuredSearchAuth() {
    auto auth = std::make_shared<themis::AuthMiddleware>();
    auth->addToken({"test-reader", "reader", "tenant-test", {"data:read"}});
    auth->addToken({"test-writer", "writer", "tenant-test", {"data:write"}});
    return auth;
}

themis::PolicyEngine::Policy exactReadGrant(
    std::string principal, std::string collection, bool allow = true) {
    themis::PolicyEngine::Policy policy;
    policy.id = principal + "-" + collection;
    policy.subjects.insert(std::move(principal));
    policy.actions.insert("read");
    const auto resource = themis::PolicyEngine::canonicalTenantCollectionResource(
        "tenant-test", collection);
    if (resource) policy.resources.push_back(*resource);
    policy.effect_allow = allow;
    return policy;
}

std::unique_ptr<themis::PolicyEngine> configuredSearchPolicy() {
    auto policies = std::make_unique<themis::PolicyEngine>();
    policies->setPolicies({exactReadGrant("reader", "docs")});
    return policies;
}

void setReaderCredential(grpc::ClientContext& context) {
    context.AddMetadata("authorization", "Bearer test-reader");
}

class RunningSearchServer {
public:
    struct ScopedResolverTag {};

    explicit RunningSearchServer(std::shared_ptr<themis::IVectorIndex> index,
                                 std::shared_ptr<themis::IQueryEngine> engine = nullptr,
                                 std::shared_ptr<themis::RocksDBWrapper> db = nullptr,
                                 std::shared_ptr<themis::AuthMiddleware> auth =
                                     configuredSearchAuth(),
                                 bool policy_enabled = true,
                                 std::string tenant = "tenant-test")
        : RunningSearchServer(readerResolverFor(std::move(index)),
                              ScopedResolverTag{},
                              std::move(engine), std::move(db),
                              std::move(auth), policy_enabled,
                              std::move(tenant)) {}

    explicit RunningSearchServer(
        std::shared_ptr<themis::server::ScopedVectorReaderResolver> resolver,
        ScopedResolverTag,
        std::shared_ptr<themis::IQueryEngine> engine,
        std::shared_ptr<themis::RocksDBWrapper> db,
        std::shared_ptr<themis::AuthMiddleware> auth =
            configuredSearchAuth(),
        bool policy_enabled = true,
        std::string tenant = "tenant-test")
        : owner_(std::move(db), nullptr, std::move(engine), std::move(resolver),
                 std::move(auth), policy_enabled ? policies_.get() : nullptr,
                 std::move(tenant)) {
        grpc::ServerBuilder builder;
        builder.AddListeningPort("127.0.0.1:0",
                                 grpc::InsecureServerCredentials(),
                                 &port_);
        builder.RegisterService(
            static_cast<themis::api::ThemisDBService::Service*>(owner_.service()));
        server_ = builder.BuildAndStart();
        if (server_ && port_ > 0) {
            channel_ = grpc::CreateChannel(
                "127.0.0.1:" + std::to_string(port_),
                grpc::InsecureChannelCredentials());
            stub_ = themis::api::ThemisDBService::NewStub(channel_);
        }
    }

    [[nodiscard]] bool ready() const noexcept {
        return server_ && stub_;
    }

    [[nodiscard]] themis::api::ThemisDBService::Stub& stub() const {
        return *stub_;
    }

    void setPolicies(std::vector<themis::PolicyEngine::Policy> policies) {
        policies_->setPolicies(std::move(policies));
    }

private:
    std::unique_ptr<themis::PolicyEngine> policies_{configuredSearchPolicy()};
    themis::api::ThemisDBGrpcService owner_;
    int port_{0};
    std::unique_ptr<grpc::Server> server_;
    std::shared_ptr<grpc::Channel> channel_;
    std::unique_ptr<themis::api::ThemisDBService::Stub> stub_;
};

std::filesystem::path makeSearchStoragePath() {
    return std::filesystem::temp_directory_path() /
        ("themis_grpc_search_resolution_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
}

std::shared_ptr<themis::RocksDBWrapper> openSearchStorage(
    const std::filesystem::path& path) {
    themis::RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.enable_statistics = false;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    if (!db->open()) {
        return nullptr;
    }
    return db;
}

template <typename Request, typename Response, typename Rpc>
void expectCooperativeCancellationInFlight(
    const std::shared_ptr<CooperativeVectorIndex>& index,
    Request request,
    Response response,
    Rpc rpc) {
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = rpc(server.stub(), context, request, response);
    });

    const auto wait_deadline = std::chrono::steady_clock::now() +
                               std::chrono::seconds{2};
    while (!index->entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < wait_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const bool search_entered = index->entered.load(std::memory_order_acquire);
    context.TryCancel();
    rpc_thread.join();

    EXPECT_TRUE(search_entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

} // namespace

TEST(GrpcScopedHybridSearch, ExactProviderAndAqlFuseDeterministicallyByKey) {
    auto index = std::make_shared<StaticVectorIndex>(
        std::vector<themis::VectorSearchResult>{
            {"b", 0.0f}, {"shared", 0.1f}, {"dense", 0.2f}});
    auto other = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", index}, {"private_docs", other}});
    auto engine = std::make_shared<StubQueryEngine>(
        false,
        R"([{"_key":"a"},{"_key":"shared"},{"_key":"sparse"}])");
    RunningSearchServer server(
        resolver, RunningSearchServer::ScopedResolverTag{}, engine, nullptr);
    server.setPolicies({exactReadGrant("reader", "docs")});
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");
    request.set_alpha(0.5f);
    request.set_k(10);
    setValidVector(request.mutable_dense_vector());
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_TRUE(response.success());
    ASSERT_EQ(response.hits_size(), 5);
    EXPECT_EQ(response.hits(0).key(), "a");
    EXPECT_EQ(response.hits(1).key(), "b");
    EXPECT_EQ(response.hits(2).key(), "shared");
    EXPECT_EQ(response.hits(3).key(), "dense");
    EXPECT_EQ(response.hits(4).key(), "sparse");
    EXPECT_FLOAT_EQ(response.hits(2).score(), 0.5f);
    for (const auto& hit : response.hits()) {
        EXPECT_EQ(hit.collection(), "docs");
    }
    EXPECT_EQ(std::count_if(response.hits().begin(), response.hits().end(),
                            [](const auto& hit) {
                                return hit.key() == "shared";
                            }),
              1);
    EXPECT_EQ(resolver->resolve_calls.load(), 1u);
    EXPECT_EQ(resolver->last_tenant, "tenant-test");
    EXPECT_EQ(resolver->last_collection, "docs");
    EXPECT_EQ(index->search_calls.load(), 1u);
    EXPECT_EQ(other->search_calls.load(), 0u);
    EXPECT_EQ(engine->legacy_calls.load(), 1u);
    EXPECT_NE(engine->last_query.find("FOR doc IN docs "), std::string::npos);
}

TEST(GrpcScopedHybridSearch, DenseOnlyDoesNotRequireAql) {
    auto index = std::make_shared<StaticVectorIndex>(
        std::vector<themis::VectorSearchResult>{{"dense", 0.0f}});
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_dense_vector());
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_EQ(response.hits_size(), 1);
    EXPECT_EQ(response.hits(0).key(), "dense");
    EXPECT_FLOAT_EQ(response.hits(0).score(), 0.5f);
    EXPECT_EQ(index->last_k.load(), 10u);
}

TEST(GrpcScopedHybridSearch, SparseOnlyRetainsExactCollectionBehavior) {
    auto engine = std::make_shared<StubQueryEngine>(
        false, R"([{"_key":"sparse"}])");
    RunningSearchServer server(
        std::shared_ptr<themis::IVectorIndex>{}, engine, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_EQ(response.hits_size(), 1);
    EXPECT_EQ(response.hits(0).key(), "sparse");
    EXPECT_FLOAT_EQ(response.hits(0).score(), 0.5f);
    EXPECT_NE(engine->last_query.find("FOR doc IN docs "), std::string::npos);
}

TEST(GrpcTenantDocumentFetch, FullTextRequiresExactStorageAndResultTenant) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    ASSERT_TRUE(db->put(
        "docs/raw-valid",
        R"({"_key":"raw-valid","tenant_id":"tenant-test","text":"term"})"));
    themis::BaseEntity valid_entity("entity-valid");
    valid_entity.setField("tenant_id", "tenant-test");
    valid_entity.setField("text", "term");
    ASSERT_TRUE(db->put(
        "entity:docs:entity-valid", valid_entity.serialize()));

    for (const std::string key : {"raw-valid", "entity-valid"}) {
        auto engine = std::make_shared<StubQueryEngine>(
            false, "[{\"_key\":\"" + key +
                       "\",\"tenant_id\":\"tenant-test\",\"text\":\"term\"}]");
        RunningSearchServer server(
            std::shared_ptr<themis::IVectorIndex>{}, engine, db);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        request.set_fetch_docs(true);
        themis::api::FullTextSearchResponse response;
        const auto status =
            server.stub().FullTextSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_EQ(response.hits_size(), 1);
        EXPECT_EQ(response.hits(0).key(), key);
        EXPECT_NE(response.hits(0).document().find("\"tenant_id\":\"tenant-test\""),
                  std::string::npos);
    }

    for (const std::string bad_result :
         {"[{\"_key\":\"raw-valid\",\"text\":\"term\"}]",
          "[{\"_key\":\"raw-valid\",\"tenant_id\":\"other\",\"text\":\"term\"}]"}) {
        auto engine =
            std::make_shared<StubQueryEngine>(false, bad_result);
        RunningSearchServer server(
            std::shared_ptr<themis::IVectorIndex>{}, engine, db);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        request.set_fetch_docs(true);
        themis::api::FullTextSearchResponse response;
        const auto status =
            server.stub().FullTextSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(),
                  grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcTenantDocumentFetch, FullTextRejectsMissingOrWrongStoredTenant) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    ASSERT_TRUE(db->put(
        "docs/valid",
        R"({"_key":"valid","tenant_id":"tenant-test","text":"term"})"));
    ASSERT_TRUE(db->put(
        "docs/direct-missing",
        R"({"_key":"direct-missing","text":"term"})"));
    themis::BaseEntity wrong_entity("entity-wrong");
    wrong_entity.setField("tenant_id", "other");
    wrong_entity.setField("text", "term");
    ASSERT_TRUE(db->put(
        "entity:docs:entity-wrong", wrong_entity.serialize()));

    for (const std::string key : {"direct-missing", "entity-wrong"}) {
        auto engine = std::make_shared<StubQueryEngine>(
            false, "[{\"_key\":\"" + key +
                       "\",\"tenant_id\":\"tenant-test\",\"text\":\"term\"}]");
        RunningSearchServer server(
            std::shared_ptr<themis::IVectorIndex>{}, engine, db);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        request.set_fetch_docs(true);
        themis::api::FullTextSearchResponse response;
        const auto status =
            server.stub().FullTextSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(),
                  grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    for (const std::string bad_key : {"direct-missing", "entity-wrong"}) {
        auto engine = std::make_shared<StubQueryEngine>(
            false, "[{\"_key\":\"valid\",\"tenant_id\":\"tenant-test\"},"
                       "{\"_key\":\"" + bad_key +
                       "\",\"tenant_id\":\"tenant-test\"}]");
        RunningSearchServer server(
            std::shared_ptr<themis::IVectorIndex>{}, engine, db);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        request.set_fetch_docs(true);
        themis::api::FullTextSearchResponse response;
        const auto status =
            server.stub().FullTextSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(),
                  grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcTenantDocumentFetch, SparseHybridHydratesExactTenantAndAqlFallback) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    ASSERT_TRUE(db->put(
        "docs/valid",
        R"({"_key":"valid","tenant_id":"tenant-test","text":"term"})"));
    themis::BaseEntity valid_entity("entity-valid");
    valid_entity.setField("tenant_id", "tenant-test");
    valid_entity.setField("text", "term");
    ASSERT_TRUE(db->put(
        "entity:docs:entity-valid", valid_entity.serialize()));
    auto engine = std::make_shared<StubQueryEngine>(
        false,
        R"([{"_key":"missing","tenant_id":"tenant-test","text":"term"},)"
        R"({"_key":"valid","tenant_id":"tenant-test","text":"term"},)"
        R"({"_key":"entity-valid","tenant_id":"tenant-test","text":"term"}])");
    RunningSearchServer server(
        std::shared_ptr<themis::IVectorIndex>{}, engine, db);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");
    request.set_fetch_docs(true);
    themis::api::HybridSearchResponse response;
    const auto status =
        server.stub().HybridSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_EQ(response.hits_size(), 3);
    EXPECT_EQ(response.hits(0).key(), "missing");
    EXPECT_EQ(response.hits(1).key(), "valid");
    EXPECT_EQ(response.hits(2).key(), "entity-valid");
    for (const auto& hit : response.hits()) {
        EXPECT_NE(hit.document().find("\"tenant_id\":\"tenant-test\""),
                  std::string::npos);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcTenantDocumentFetch, SparseHybridTenantFailureClearsPartialHits) {
    for (const bool missing_tenant : {true, false}) {
        const auto path = makeSearchStoragePath();
        auto db = openSearchStorage(path);
        ASSERT_NE(db, nullptr);
        ASSERT_TRUE(db->put(
            "docs/valid",
            R"({"_key":"valid","tenant_id":"tenant-test","text":"term"})"));
        themis::BaseEntity bad_entity("bad");
        bad_entity.setField("text", "term");
        if (!missing_tenant) {
            bad_entity.setField("tenant_id", "other");
        }
        ASSERT_TRUE(db->put(
            "entity:docs:bad", bad_entity.serialize()));
        auto engine = std::make_shared<StubQueryEngine>(
            false, R"([{"_key":"valid"},{"_key":"bad"}])");
        RunningSearchServer server(
            std::shared_ptr<themis::IVectorIndex>{}, engine, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        request.set_sparse_query("term");
        request.set_fetch_docs(true);
        themis::api::HybridSearchResponse response;
        const auto status =
            server.stub().HybridSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(),
                  grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);

        db->close();
        std::error_code cleanup_error;
        std::filesystem::remove_all(path, cleanup_error);
    }
}

TEST(GrpcScopedHybridSearch, DenialPrecedesResolverAndAql) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(
        resolver, RunningSearchServer::ScopedResolverTag{}, engine, nullptr);
    server.setPolicies({exactReadGrant("reader", "private_docs")});
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");
    setValidVector(request.mutable_dense_vector());
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(resolver->resolve_calls.load(), 0u);
    EXPECT_EQ(index->search_calls.load(), 0u);
    EXPECT_EQ(engine->execute_calls.load(), 0u);
    EXPECT_EQ(engine->legacy_calls.load(), 0u);
}

TEST(GrpcScopedHybridSearch, ProviderAndAqlFailuresDoNotReturnPartialHits) {
    {
        auto resolver = std::make_shared<ExactVectorReaderResolver>(
            std::vector<ExactVectorReaderResolver::Binding>{
                {"docs", std::make_shared<FailingVectorIndex>()}});
        auto engine = std::make_shared<StubQueryEngine>(false);
        RunningSearchServer server(
            resolver, RunningSearchServer::ScopedResolverTag{}, engine, nullptr);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        request.set_sparse_query("term");
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        EXPECT_EQ(server.stub().HybridSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::UNAVAILABLE);
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(engine->legacy_calls.load(), 0u);
    }
    {
        auto index = std::make_shared<StaticVectorIndex>();
        auto engine = std::make_shared<FailingQueryEngine>();
        RunningSearchServer server(index, engine);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        request.set_sparse_query("term");
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        EXPECT_EQ(server.stub().HybridSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_EQ(response.hits_size(), 0);
    }
}

TEST(GrpcScopedHybridSearch, MalformedAqlResultFailsClosed) {
    for (const std::string output :
         {std::string("not-json"),
          std::string(R"({"results":{}})"),
          std::string(R"([{"text":"missing key"}])"),
          std::string(R"([7])")}) {
        auto index = std::make_shared<StaticVectorIndex>();
        auto engine = std::make_shared<StubQueryEngine>(false, output);
        RunningSearchServer server(index, engine);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        request.set_sparse_query("term");
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        EXPECT_EQ(server.stub().HybridSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::INTERNAL);
        EXPECT_EQ(response.hits_size(), 0);
    }
}

TEST(GrpcScopedHybridSearch, ValidationPrecedesProviderResolution) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    RunningSearchServer server(
        resolver, RunningSearchServer::ScopedResolverTag{},
        nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    const auto invoke = [&](auto configure) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_dense_vector());
        configure(request);
        themis::api::HybridSearchResponse response;
        EXPECT_EQ(server.stub().HybridSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    };
    invoke([](auto& request) { request.set_k(-1); });
    invoke([](auto& request) { request.set_k(1001); });
    invoke([](auto& request) { request.set_alpha(-0.1f); });
    invoke([](auto& request) { request.set_alpha(1.1f); });
    invoke([](auto& request) {
        request.set_alpha(std::numeric_limits<float>::quiet_NaN());
    });
    invoke([](auto& request) {
        request.mutable_dense_vector()->clear_values();
    });
    invoke([](auto& request) {
        request.mutable_dense_vector()->clear_values();
        request.mutable_dense_vector()->add_values(
            std::numeric_limits<float>::infinity());
    });
    invoke([](auto& request) {
        request.mutable_dense_vector()->clear_values();
        request.mutable_dense_vector()->add_values(1.0f);
        request.mutable_dense_vector()->add_values(2.0f);
    });
    invoke([](auto& request) { request.set_fetch_docs(true); });
    EXPECT_EQ(resolver->resolve_calls.load(), 1u);
    EXPECT_EQ(index->search_calls.load(), 0u);
}

TEST(GrpcScopedHybridSearch, CooperativeCancellationClearsHits) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    expectCooperativeCancellationInFlight(
        index,
        [&]() {
            themis::api::HybridSearchRequest request;
            request.set_collection("docs");
            setValidVector(request.mutable_dense_vector());
            return request;
        }(),
        themis::api::HybridSearchResponse{},
        [](auto& stub, auto& context, const auto& request, auto& response) {
            return stub.HybridSearch(&context, request, &response);
        });
    EXPECT_EQ(index->cooperative_search_calls.load(), 1u);
}

TEST(GrpcScopedVectorSearch, ResolvesOnlyExactAuthorizedCollectionProvider) {
    auto docs = std::make_shared<StaticVectorIndex>();
    auto private_docs = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", docs}, {"private_docs", private_docs}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    server.setPolicies({
        exactReadGrant("reader", "docs"),
        exactReadGrant("reader", "private_docs"),
    });
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = server.stub().VectorSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_TRUE(response.success());
    ASSERT_EQ(response.hits_size(), 1);
    EXPECT_EQ(response.hits(0).collection(), "docs");
    EXPECT_EQ(response.hits(0).key(), "result");
    EXPECT_EQ(docs->search_calls.load(), 1u);
    EXPECT_EQ(private_docs->search_calls.load(), 0u);
    EXPECT_EQ(resolver->resolve_calls.load(), 1u);
    EXPECT_EQ(resolver->last_tenant, "tenant-test");
    EXPECT_EQ(resolver->last_collection, "docs");
}

TEST(GrpcScopedVectorSearch, DenialPrecedesResolver) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    {
        grpc::ClientContext context;
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        EXPECT_EQ(server.stub().VectorSearch(&context, request, &response)
                      .error_code(),
                  grpc::StatusCode::UNAUTHENTICATED);
    }
    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("private_docs");
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        EXPECT_EQ(server.stub().VectorSearch(&context, request, &response)
                      .error_code(),
                  grpc::StatusCode::PERMISSION_DENIED);
    }

    EXPECT_EQ(resolver->resolve_calls.load(), 0u);
    EXPECT_EQ(index->search_calls.load(), 0u);
}

TEST(GrpcScopedVectorSearch, UnknownExactScopeFailsWithoutGlobalFallback) {
    auto global = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", global}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    server.setPolicies({exactReadGrant("reader", "missing")});
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("missing");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = server.stub().VectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(global->search_calls.load(), 0u);
}

TEST(GrpcScopedVectorSearch, ProviderFailureIsUnavailableAndHasNoHits) {
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", std::make_shared<FailingVectorIndex>()}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = server.stub().VectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAVAILABLE);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcScopedFilteredVectorSearch, ExactProviderReceivesEvaluatorAndNoOtherScope) {
    auto docs = std::make_shared<StaticVectorIndex>();
    auto private_docs = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", docs}, {"private_docs", private_docs}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    server.setPolicies({exactReadGrant("reader", "docs")});
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    setEqualityFilter(request);
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().FilteredVectorSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_TRUE(response.success());
    ASSERT_EQ(response.hits_size(), 1);
    EXPECT_EQ(response.hits(0).collection(), "docs");
    EXPECT_TRUE(docs->evaluator_received.load());
    EXPECT_TRUE(docs->evaluator_supported.load());
    EXPECT_EQ(docs->search_calls.load(), 1u);
    EXPECT_EQ(private_docs->search_calls.load(), 0u);
    EXPECT_EQ(resolver->resolve_calls.load(), 1u);
    EXPECT_EQ(resolver->last_collection, "docs");
}

TEST(GrpcScopedFilteredVectorSearch, DenialPrecedesResolver) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("private_docs");
    setValidVector(request.mutable_query_vector());
    setEqualityFilter(request);
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().FilteredVectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(resolver->resolve_calls.load(), 0u);
    EXPECT_EQ(index->search_calls.load(), 0u);
}

TEST(GrpcScopedFilteredVectorSearch, MalformedOrUnsupportedFilterPrecedesProvider) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    const auto invoke_invalid = [&](const auto& configure) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_query_vector());
        configure(request);
        themis::api::VectorSearchResponse response;
        EXPECT_EQ(server.stub().FilteredVectorSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
    };
    invoke_invalid([](auto&) {});
    invoke_invalid([](auto& request) {
        auto* filter = request.add_filters();
        filter->set_field("nested.field");
        filter->set_operator_("eq");
        filter->set_value(R"("value")");
    });
    invoke_invalid([](auto& request) {
        auto* filter = request.add_filters();
        filter->set_field("category");
        filter->set_operator_("contains");
        filter->set_value(R"("value")");
    });
    invoke_invalid([](auto& request) {
        auto* filter = request.add_filters();
        filter->set_field("category");
        filter->set_operator_("eq");
        filter->set_value("{");
    });
    invoke_invalid([](auto& request) {
        auto* filter = request.add_filters();
        filter->set_field("category");
        filter->set_operator_("in");
        filter->set_value(R"("not-an-array")");
    });

    EXPECT_EQ(resolver->resolve_calls.load(), 0u);
    EXPECT_EQ(index->search_calls.load(), 0u);
}

TEST(GrpcScopedFilteredVectorSearch, EnforcesOptionsAndKLimits) {
    auto index = std::make_shared<StaticVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    const auto invoke_invalid = [&](const auto& configure) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_query_vector());
        setEqualityFilter(request);
        configure(request);
        themis::api::VectorSearchResponse response;
        EXPECT_EQ(server.stub().FilteredVectorSearch(
                      &context, request, &response).error_code(),
                  grpc::StatusCode::INVALID_ARGUMENT);
    };
    invoke_invalid([](auto& request) { request.set_k(-1); });
    invoke_invalid([](auto& request) { request.set_k(1001); });
    invoke_invalid([](auto& request) { request.set_ef_search(1); });
    invoke_invalid([](auto& request) { request.set_fetch_docs(true); });
    EXPECT_EQ(index->search_calls.load(), 0u);

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    setEqualityFilter(request);
    themis::api::VectorSearchResponse response;
    ASSERT_TRUE(server.stub().FilteredVectorSearch(
        &context, request, &response).ok());
    EXPECT_EQ(index->last_k.load(), 10u);
}

TEST(GrpcScopedFilteredVectorSearch, ProviderFailureIsUnavailableAndHasNoHits) {
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{
            {"docs", std::make_shared<FailingVectorIndex>()}});
    RunningSearchServer server(resolver, RunningSearchServer::ScopedResolverTag{},
                               nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    setEqualityFilter(request);
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().FilteredVectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAVAILABLE);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcScopedFilteredVectorSearch, CooperativeCancellationPropagates) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    expectCooperativeCancellationInFlight(
        index,
        [&]() {
            themis::api::FilteredVectorSearchRequest request;
            request.set_collection("docs");
            setValidVector(request.mutable_query_vector());
            setEqualityFilter(request);
            return request;
        }(),
        themis::api::VectorSearchResponse{},
        [](auto& stub, auto& context, const auto& request, auto& response) {
            return stub.FilteredVectorSearch(&context, request, &response);
        });
    EXPECT_EQ(index->cooperative_search_calls.load(), 1u);
    EXPECT_TRUE(index->evaluator_received.load());
}

TEST(GrpcScopedVectorSearch, EnforcesOptionsAndKLimits) {
    auto index = std::make_shared<StaticVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    const auto invoke_invalid = [&](auto configure) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_query_vector());
        configure(request);
        themis::api::VectorSearchResponse response;
        EXPECT_EQ(server.stub().VectorSearch(&context, request, &response)
                      .error_code(),
                  grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    };

    invoke_invalid([](auto& request) { request.set_k(-1); });
    invoke_invalid([](auto& request) { request.set_k(1001); });
    invoke_invalid([](auto& request) { request.set_ef_search(10); });
    invoke_invalid([](auto& request) { request.set_fetch_docs(true); });
    EXPECT_EQ(index->search_calls.load(), 0u);

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        request.set_k(0);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        ASSERT_TRUE(server.stub().VectorSearch(&context, request, &response).ok());
        EXPECT_EQ(index->last_k.load(), 10u);
    }
    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        request.set_k(1000);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        ASSERT_TRUE(server.stub().VectorSearch(&context, request, &response).ok());
        EXPECT_EQ(index->last_k.load(), 1000u);
    }
}

TEST(GrpcScopedVectorSearch, CooperativeCancellationPropagates) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    expectCooperativeCancellationInFlight(
        index,
        [&]() {
            themis::api::VectorSearchRequest request;
            request.set_collection("docs");
            setValidVector(request.mutable_query_vector());
            return request;
        }(),
        themis::api::VectorSearchResponse{},
        [](auto& stub, auto& context, const auto& request, auto& response) {
            return stub.VectorSearch(&context, request, &response);
        });
    EXPECT_EQ(index->cooperative_search_calls.load(), 1u);
}

TEST(GrpcScopedVectorSearch, FactoryInjectsScopedResolver) {
    auto index = std::make_shared<StaticVectorIndex>();
    auto resolver = std::make_shared<ExactVectorReaderResolver>(
        std::vector<ExactVectorReaderResolver::Binding>{{"docs", index}});
    auto auth = configuredSearchAuth();
    auto policies = configuredSearchPolicy();
    auto service = themis::api::ThemisDBGrpcServiceFactory{}
        .withScopedVectorReaderResolver(resolver)
        .withAuth(auth)
        .withPolicyEngine(policies.get())
        .withEntityTenantId("tenant-test")
        .build();

    int port = 0;
    grpc::ServerBuilder builder;
    builder.AddListeningPort("127.0.0.1:0",
                             grpc::InsecureServerCredentials(), &port);
    builder.RegisterService(
        static_cast<themis::api::ThemisDBService::Service*>(service->service()));
    auto server = builder.BuildAndStart();
    ASSERT_TRUE(server);
    auto channel = grpc::CreateChannel(
        "127.0.0.1:" + std::to_string(port),
        grpc::InsecureChannelCredentials());
    auto stub = themis::api::ThemisDBService::NewStub(channel);

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = stub->VectorSearch(&context, request, &response);

    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(response.success());
    EXPECT_EQ(index->search_calls.load(), 1u);
    server->Shutdown();
}

TEST(GrpcSearchAuthorization, VectorFetchFailsClosedBeforeIndexOrStorage) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    db->close();

    {
        auto index = std::make_shared<StaticVectorIndex>();
        RunningSearchServer server(index, nullptr, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        request.set_fetch_docs(true);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().VectorSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
    }

    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, VectorFetchDoesNotReadCorruptEntityBeforeScopedIndexExists) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    ASSERT_TRUE(db->put("entity:docs:result", "{"));

    {
        auto index = std::make_shared<StaticVectorIndex>();
        RunningSearchServer server(index, nullptr, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        request.set_fetch_docs(true);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().VectorSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, DenseHybridFailsClosedBeforeIndexOrStorage) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    db->close();

    {
        auto index = std::make_shared<StaticVectorIndex>();
        RunningSearchServer server(index, nullptr, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("docs");
        request.set_fetch_docs(true);
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        const auto status = server.stub().HybridSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
    }

    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, SparseHybridRequiresAqlEvenWhenVectorIndexIsWired) {
    auto index = std::make_shared<StaticVectorIndex>();
    RunningSearchServer server(index, nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(index->search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorCannotExposeGlobalIndexCandidateWithoutCollectionScope) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);

    {
        auto index = std::make_shared<StaticVectorIndex>();
        RunningSearchServer server(index, nullptr, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        request.set_fetch_docs(true);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().VectorSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, FilteredVectorUsesScopedEvaluatorWithoutStorageFallback) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_NE(db, nullptr);
    db->close();

    {
        auto index = std::make_shared<StaticVectorIndex>();
        RunningSearchServer server(index, nullptr, db);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection("docs");
        setValidVector(request.mutable_query_vector());
        auto* filter = request.add_filters();
        filter->set_field("title");
        filter->set_operator_("eq");
        filter->set_value("\"example\"");
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().FilteredVectorSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::OK);
        EXPECT_TRUE(response.success());
        EXPECT_EQ(response.hits_size(), 1);
        EXPECT_EQ(index->search_calls.load(), 1u);
        EXPECT_TRUE(index->evaluator_received.load());
        EXPECT_TRUE(index->evaluator_supported.load());
    }

    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, DenialsPrecedeEveryQueryAndVectorProvider) {
    const auto verify_denied_calls = [](
        std::shared_ptr<themis::AuthMiddleware> auth,
        const auto& add_metadata,
        grpc::StatusCode expected) {
        auto index = std::make_shared<StaticVectorIndex>();
        auto engine = std::make_shared<StubQueryEngine>(false);
        RunningSearchServer server(index, engine, nullptr, std::move(auth));
        ASSERT_TRUE(server.ready());

        const auto expect_denied = [&](auto invoke) {
            grpc::ClientContext context;
            add_metadata(context);
            const auto status = invoke(context);
            EXPECT_EQ(status.error_code(), expected);
        };

        expect_denied([&](auto& context) {
            themis::api::FullTextSearchRequest request;
            request.set_query("term");
            request.set_collection("docs");
            themis::api::FullTextSearchResponse response;
            return server.stub().FullTextSearch(&context, request, &response);
        });
        expect_denied([&](auto& context) {
            themis::api::VectorSearchRequest request;
            setValidVector(request.mutable_query_vector());
            themis::api::VectorSearchResponse response;
            return server.stub().VectorSearch(&context, request, &response);
        });
        expect_denied([&](auto& context) {
            themis::api::FilteredVectorSearchRequest request;
            setValidVector(request.mutable_query_vector());
            themis::api::VectorSearchResponse response;
            return server.stub().FilteredVectorSearch(&context, request, &response);
        });
        expect_denied([&](auto& context) {
            themis::api::HybridSearchRequest request;
            request.set_collection("docs");
            request.set_sparse_query("term");
            setValidVector(request.mutable_dense_vector());
            themis::api::HybridSearchResponse response;
            return server.stub().HybridSearch(&context, request, &response);
        });
        expect_denied([&](auto& context) {
            themis::api::AQLQueryRequest request;
            request.set_query("FOR d IN docs RETURN d");
            themis::api::AQLQueryResponse response;
            return server.stub().ExecuteAQL(&context, request, &response);
        });
        expect_denied([&](auto& context) {
            themis::api::AQLQueryRequest request;
            request.set_query("FOR d IN docs RETURN d");
            auto reader = server.stub().StreamAQL(&context, request);
            themis::api::AQLRow row;
            while (reader->Read(&row)) {}
            return reader->Finish();
        });

        EXPECT_EQ(index->search_calls.load(), 0u);
        EXPECT_EQ(engine->execute_calls.load(), 0u);
        EXPECT_EQ(engine->legacy_calls.load(), 0u);
    };

    const auto valid_bearer = [](grpc::ClientContext& context) {
        context.AddMetadata("authorization", "Bearer test-reader");
    };
    const auto no_metadata = [](grpc::ClientContext&) {};
    const auto invalid_bearer = [](grpc::ClientContext& context) {
        context.AddMetadata("authorization", "Bearer unknown");
    };
    const auto duplicate_bearer = [](grpc::ClientContext& context) {
        context.AddMetadata("authorization", "Bearer test-reader");
        context.AddMetadata("authorization", "Bearer test-reader");
    };
    const auto insufficient_scope = [](grpc::ClientContext& context) {
        context.AddMetadata("authorization", "Bearer test-writer");
    };

    verify_denied_calls(nullptr, valid_bearer, grpc::StatusCode::UNAUTHENTICATED);
    verify_denied_calls(configuredSearchAuth(), no_metadata,
                        grpc::StatusCode::UNAUTHENTICATED);
    verify_denied_calls(configuredSearchAuth(), invalid_bearer,
                        grpc::StatusCode::UNAUTHENTICATED);
    verify_denied_calls(configuredSearchAuth(), duplicate_bearer,
                        grpc::StatusCode::UNAUTHENTICATED);
    verify_denied_calls(configuredSearchAuth(), insufficient_scope,
                        grpc::StatusCode::PERMISSION_DENIED);
}

TEST(GrpcSearchAuthorization, ExactGrantAllowsFullTextAndDenialPrecedesEngine) {
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(std::shared_ptr<themis::IVectorIndex>{},
                               engine, nullptr);
    server.setPolicies({
        exactReadGrant("reader", "docs"),
        exactReadGrant("reader", "private_docs", false),
    });
    ASSERT_TRUE(server.ready());

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        themis::api::FullTextSearchResponse response;
        const auto status = server.stub().FullTextSearch(&context, request, &response);
        EXPECT_TRUE(status.ok()) << status.error_message();
        EXPECT_EQ(engine->execute_calls.load(), 1u);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("private_docs");
        request.set_query("term");
        themis::api::FullTextSearchResponse response;
        const auto status = server.stub().FullTextSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_EQ(engine->execute_calls.load(), 1u);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("private_docs");
        request.set_sparse_query("term");
        themis::api::HybridSearchResponse response;
        const auto status = server.stub().HybridSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_EQ(engine->execute_calls.load(), 1u);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::AQLQueryRequest request;
        request.set_query("FOR d IN private_docs RETURN d");
        auto reader = server.stub().StreamAQL(&context, request);
        themis::api::AQLRow row;
        EXPECT_FALSE(reader->Read(&row));
        EXPECT_EQ(reader->Finish().error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_EQ(engine->execute_calls.load(), 1u);
    }
}

TEST(GrpcSearchAuthorization, AqlRejectsUnenumerableAndUnauthorizedReadsBeforeEngine) {
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(std::shared_ptr<themis::IVectorIndex>{},
                               engine, nullptr);
    ASSERT_TRUE(server.ready());

    const auto execute = [&](const std::string& query) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::AQLQueryRequest request;
        request.set_query(query);
        themis::api::AQLQueryResponse response;
        const auto status = server.stub().ExecuteAQL(&context, request, &response);
        return status.error_code();
    };

    EXPECT_EQ(execute("FOR d IN docs RETURN d"), grpc::StatusCode::OK);
    EXPECT_EQ(engine->execute_calls.load(), 1u);
    EXPECT_EQ(execute("FOR d IN private_docs RETURN d"),
              grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(execute("FOR d IN docs RETURN (FOR x IN private_docs RETURN x)"),
              grpc::StatusCode::INVALID_ARGUMENT);
    EXPECT_EQ(execute("FOR d IN docs INSERT d INTO private_docs"),
              grpc::StatusCode::INVALID_ARGUMENT);
    EXPECT_EQ(engine->execute_calls.load(), 1u);

    grpc::ClientContext stream_context;
    setReaderCredential(stream_context);
    themis::api::AQLQueryRequest stream_request;
    stream_request.set_query("FOR d IN docs RETURN (FOR x IN private_docs RETURN x)");
    auto reader = server.stub().StreamAQL(&stream_context, stream_request);
    themis::api::AQLRow row;
    while (reader->Read(&row)) {}
    EXPECT_EQ(reader->Finish().error_code(), grpc::StatusCode::INVALID_ARGUMENT);
    EXPECT_EQ(engine->execute_calls.load(), 1u);
}

TEST(GrpcSearchAuthorization, MissingPolicyAndTenantMismatchFailClosed) {
    auto engine = std::make_shared<StubQueryEngine>(false);
    {
        RunningSearchServer server(nullptr, engine, nullptr,
                                   configuredSearchAuth(), false);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FullTextSearchRequest request;
        request.set_collection("docs");
        request.set_query("term");
        themis::api::FullTextSearchResponse response;
        const auto status = server.stub().FullTextSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_EQ(engine->execute_calls.load(), 0u);
    }

    auto mismatched_auth = configuredSearchAuth();
    mismatched_auth->addToken(
        {"wrong-tenant", "reader", "tenant-other", {"data:read"}});
    {
        RunningSearchServer server(nullptr, engine, nullptr, mismatched_auth);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer wrong-tenant");
        themis::api::AQLQueryRequest request;
        request.set_query("FOR d IN docs RETURN d");
        themis::api::AQLQueryResponse response;
        const auto status = server.stub().ExecuteAQL(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_EQ(engine->execute_calls.load(), 0u);
    }

    {
        RunningSearchServer server(nullptr, engine, nullptr,
                                   configuredSearchAuth(), true, "");
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::AQLQueryRequest request;
        request.set_query("FOR d IN docs RETURN d");
        themis::api::AQLQueryResponse response;
        const auto status = server.stub().ExecuteAQL(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_EQ(engine->execute_calls.load(), 0u);
    }
}

TEST(GrpcSearchAuthorization, ConcurrentAqlRequestsUseTheirOwnExactGrants) {
    auto auth = configuredSearchAuth();
    auth->addToken({"test-analyst", "analyst", "tenant-test", {"data:read"}});
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(nullptr, engine, nullptr, auth);
    server.setPolicies({
        exactReadGrant("reader", "docs"),
        exactReadGrant("analyst", "private_docs"),
    });
    ASSERT_TRUE(server.ready());

    grpc::Status reader_status;
    grpc::Status analyst_status;
    std::thread reader_thread([&] {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::AQLQueryRequest request;
        request.set_query("FOR d IN docs RETURN d");
        themis::api::AQLQueryResponse response;
        reader_status = server.stub().ExecuteAQL(&context, request, &response);
    });
    std::thread analyst_thread([&] {
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-analyst");
        themis::api::AQLQueryRequest request;
        request.set_query("FOR d IN private_docs RETURN d");
        themis::api::AQLQueryResponse response;
        analyst_status = server.stub().ExecuteAQL(&context, request, &response);
    });
    reader_thread.join();
    analyst_thread.join();
    EXPECT_TRUE(reader_status.ok()) << reader_status.error_message();
    EXPECT_TRUE(analyst_status.ok()) << analyst_status.error_message();
    EXPECT_EQ(engine->execute_calls.load(), 2u);

    grpc::ClientContext denied_context;
    setReaderCredential(denied_context);
    themis::api::AQLQueryRequest denied_request;
    denied_request.set_query("FOR d IN private_docs RETURN d");
    themis::api::AQLQueryResponse denied_response;
    EXPECT_EQ(server.stub().ExecuteAQL(
                  &denied_context, denied_request, &denied_response).error_code(),
              grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(engine->execute_calls.load(), 2u);
}

TEST(GrpcSearchCancellation, AlreadyCancelledCallsReturnCancelledForAllVectorRoutes) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext vector_context;
    setReaderCredential(vector_context);
    vector_context.TryCancel();
    themis::api::VectorSearchRequest vector_request;
    vector_request.set_collection("docs");
    setValidVector(vector_request.mutable_query_vector());
    themis::api::VectorSearchResponse vector_response;
    const auto vector_status = server.stub().VectorSearch(
        &vector_context, vector_request, &vector_response);
    EXPECT_EQ(vector_status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(vector_response.success());
    EXPECT_EQ(vector_response.hits_size(), 0);

    grpc::ClientContext filtered_context;
    setReaderCredential(filtered_context);
    filtered_context.TryCancel();
    themis::api::FilteredVectorSearchRequest filtered_request;
    setValidVector(filtered_request.mutable_query_vector());
    themis::api::VectorSearchResponse filtered_response;
    const auto filtered_status = server.stub().FilteredVectorSearch(
        &filtered_context, filtered_request, &filtered_response);
    EXPECT_EQ(filtered_status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(filtered_response.success());
    EXPECT_EQ(filtered_response.hits_size(), 0);

    grpc::ClientContext hybrid_context;
    setReaderCredential(hybrid_context);
    hybrid_context.TryCancel();
    themis::api::HybridSearchRequest hybrid_request;
    setValidVector(hybrid_request.mutable_dense_vector());
    themis::api::HybridSearchResponse hybrid_response;
    const auto hybrid_status = server.stub().HybridSearch(
        &hybrid_context, hybrid_request, &hybrid_response);
    EXPECT_EQ(hybrid_status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(hybrid_response.success());
    EXPECT_EQ(hybrid_response.hits_size(), 0);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchCancellation, ExpiredDeadlineReturnsDeadlineExceededForAllVectorRoutes) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext vector_context;
    setReaderCredential(vector_context);
    vector_context.set_deadline(std::chrono::system_clock::now() -
                                std::chrono::seconds{1});
    themis::api::VectorSearchRequest vector_request;
    vector_request.set_collection("docs");
    setValidVector(vector_request.mutable_query_vector());
    themis::api::VectorSearchResponse vector_response;
    const auto vector_status = server.stub().VectorSearch(
        &vector_context, vector_request, &vector_response);
    EXPECT_EQ(vector_status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_FALSE(vector_response.success());

    grpc::ClientContext filtered_context;
    setReaderCredential(filtered_context);
    filtered_context.set_deadline(std::chrono::system_clock::now() -
                                  std::chrono::seconds{1});
    themis::api::FilteredVectorSearchRequest filtered_request;
    setValidVector(filtered_request.mutable_query_vector());
    themis::api::VectorSearchResponse filtered_response;
    const auto filtered_status = server.stub().FilteredVectorSearch(
        &filtered_context, filtered_request, &filtered_response);
    EXPECT_EQ(filtered_status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_FALSE(filtered_response.success());

    grpc::ClientContext hybrid_context;
    setReaderCredential(hybrid_context);
    hybrid_context.set_deadline(std::chrono::system_clock::now() -
                                std::chrono::seconds{1});
    themis::api::HybridSearchRequest hybrid_request;
    setValidVector(hybrid_request.mutable_dense_vector());
    themis::api::HybridSearchResponse hybrid_response;
    const auto hybrid_status = server.stub().HybridSearch(
        &hybrid_context, hybrid_request, &hybrid_response);
    EXPECT_EQ(hybrid_status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_FALSE(hybrid_response.success());
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorSearchNeverEntersGlobalIndex) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(
        std::shared_ptr<themis::IVectorIndex>{}, nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = server.stub().VectorSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, FilteredVectorSearchNeverEntersGlobalIndex) {
    auto global = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(
        std::shared_ptr<themis::server::ScopedVectorReaderResolver>{},
        RunningSearchServer::ScopedResolverTag{},
        nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    setEqualityFilter(request);
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().FilteredVectorSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    EXPECT_EQ(global->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, EmptyVectorRequestsAreRejectedBeforeGlobalIndex) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("docs");
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().VectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection("docs");
        themis::api::VectorSearchResponse response;
        const auto status =
            server.stub().FilteredVectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, UngrantedVectorCollectionNeverEntersGlobalIndex) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(index, engine);
    ASSERT_TRUE(server.ready());

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchRequest request;
        request.set_collection("private_docs");
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = server.stub().VectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection("private_docs");
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status =
            server.stub().FilteredVectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::HybridSearchRequest request;
        request.set_collection("private_docs");
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        const auto status = server.stub().HybridSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
    EXPECT_EQ(engine->execute_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, DenseHybridSearchNeverEntersGlobalIndex) {
    auto global = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(
        std::shared_ptr<themis::server::ScopedVectorReaderResolver>{},
        RunningSearchServer::ScopedResolverTag{},
        nullptr, nullptr);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_dense_vector());
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
    EXPECT_EQ(global->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorSearchDoesNotEnterIndexBeforeDeadline) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::seconds{1});
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;

    const auto status = server.stub().VectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_EQ(index->cooperative_search_calls.load(), 1u);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcSearchCancellation, FullTextAlreadyCancelledDoesNotInvokeEngine) {
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.TryCancel();
    themis::api::FullTextSearchRequest request;
    request.set_query("term");
    request.set_collection("docs");
    themis::api::FullTextSearchResponse response;
    const auto status = server.stub().FullTextSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(engine->legacy_calls.load(), 0u);
}

TEST(GrpcSearchCancellation, FullTextExpiredDeadlineDoesNotInvokeEngine) {
    auto engine = std::make_shared<StubQueryEngine>(false);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.set_deadline(std::chrono::system_clock::now() -
                         std::chrono::seconds{1});
    themis::api::FullTextSearchRequest request;
    request.set_query("term");
    request.set_collection("docs");
    themis::api::FullTextSearchResponse response;
    const auto status = server.stub().FullTextSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(engine->legacy_calls.load(), 0u);
}

TEST(GrpcSearchCancellation, FullTextCooperativeEngineObservesCancellationInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FullTextSearchRequest request;
    request.set_query("term");
    request.set_collection("docs");
    themis::api::FullTextSearchResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().FullTextSearch(&context, request, &response);
    });
    const auto wait_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!engine->entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < wait_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const bool entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    rpc_thread.join();

    EXPECT_TRUE(entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcSearchCancellation, FullTextCooperativeEngineObservesDeadlineInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{1});
    themis::api::FullTextSearchRequest request;
    request.set_query("term");
    request.set_collection("docs");
    themis::api::FullTextSearchResponse response;
    const auto status = server.stub().FullTextSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_EQ(engine->cooperative_calls.load(), 1u);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcSearchCancellation, FullTextNonOverridingEngineDiscardsResultAfterStop) {
    // Default overload is checkpoint-only: the blocking call is not interrupted,
    // but its successful result is discarded once the stop is observed.
    auto engine = std::make_shared<BlockingLegacyEngine>();
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FullTextSearchRequest request;
    request.set_query("term");
    request.set_collection("docs");
    themis::api::FullTextSearchResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().FullTextSearch(&context, request, &response);
    });
    const auto wait_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!engine->entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < wait_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const bool engine_entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    // Allow the server to observe the cancellation before the engine returns.
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    engine->release.store(true, std::memory_order_release);
    rpc_thread.join();

    EXPECT_TRUE(engine_entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

TEST(GrpcSearchCancellation, HybridSparseStageCooperativeCancellationClearsPartialHits) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(index, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    request.set_sparse_query("term");  // no dense vector: only sparse AQL stage runs
    themis::api::HybridSearchResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().HybridSearch(&context, request, &response);
    });
    const auto wait_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!engine->entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < wait_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const bool entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    rpc_thread.join();

    EXPECT_TRUE(entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
}

namespace {

/// Legacy-only engine returning a large JSON array, for StreamAQL row emission.
class ManyRowsEngine final : public themis::IQueryEngine {
public:
    explicit ManyRowsEngine(std::size_t rows) {
        payload_ = "[";
        for (std::size_t i = 0; i < rows; ++i) {
            if (i) payload_ += ",";
            payload_ += "{\"_key\":\"" + std::to_string(i) + "\",\"pad\":\"" +
                        std::string(1024, 'x') + "\"}";
        }
        payload_ += "]";
    }
    [[nodiscard]] themis::Result<std::string> execute(const std::string&) override {
        ++calls;
        return payload_;
    }
    [[nodiscard]] themis::Result<void> validate(const std::string&) const override {
        return {};
    }
    [[nodiscard]] themis::Result<std::unique_ptr<themis::IExpressionEvaluator>>
    createExpressionEvaluator() const override {
        return themis::Err<std::unique_ptr<themis::IExpressionEvaluator>>(
            themis::errors::ErrorCode::ERR_UNKNOWN, "unused");
    }
    [[nodiscard]] themis::Result<std::string> explainQuery(const std::string&) const override {
        return std::string("{}");
    }
    std::atomic<unsigned int> calls{0};

private:
    std::string payload_;
};

void waitForEngine(const std::atomic<bool>& entered) {
    const auto wait_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < wait_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
}

} // namespace

TEST(GrpcAqlCancellation, ExecuteAqlAlreadyCancelledDoesNotInvokeEngine) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.TryCancel();
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    themis::api::AQLQueryResponse response;
    const auto status = server.stub().ExecuteAQL(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.rows_size(), 0);
    EXPECT_EQ(engine->cooperative_calls.load(), 0u);
    EXPECT_EQ(engine->legacy_calls.load(), 0u);
}

TEST(GrpcAqlCancellation, ExecuteAqlCooperativeEngineObservesCancellationInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    themis::api::AQLQueryResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().ExecuteAQL(&context, request, &response);
    });
    waitForEngine(engine->entered);
    const bool entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    rpc_thread.join();

    EXPECT_TRUE(entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.rows_size(), 0);
}

TEST(GrpcAqlCancellation, ExecuteAqlCooperativeEngineObservesDeadlineInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{1});
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    themis::api::AQLQueryResponse response;
    const auto status = server.stub().ExecuteAQL(&context, request, &response);

    // Client-side deadline and server-side stop both map to DEADLINE_EXCEEDED.
    EXPECT_EQ(status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_EQ(engine->cooperative_calls.load(), 1u);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.rows_size(), 0);
}

TEST(GrpcAqlCancellation, ExecuteAqlLegacyEngineDiscardsResultAfterStop) {
    // Checkpoint-only default: the blocking call is not interrupted, its result is dropped.
    auto engine = std::make_shared<BlockingLegacyEngine>();
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    themis::api::AQLQueryResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().ExecuteAQL(&context, request, &response);
    });
    waitForEngine(engine->entered);
    const bool entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    engine->release.store(true, std::memory_order_release);
    rpc_thread.join();

    EXPECT_TRUE(entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.rows_size(), 0);
}

TEST(GrpcAqlCancellation, StreamAqlAlreadyCancelledDoesNotInvokeEngine) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.TryCancel();
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    auto reader = server.stub().StreamAQL(&context, request);
    themis::api::AQLRow row;
    std::size_t rows = 0;
    while (reader->Read(&row)) ++rows;
    const auto status = reader->Finish();

    EXPECT_EQ(rows, 0u);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_EQ(engine->cooperative_calls.load(), 0u);
}

TEST(GrpcAqlCancellation, StreamAqlCooperativeEngineObservesCancellationInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    auto reader = server.stub().StreamAQL(&context, request);
    waitForEngine(engine->entered);
    const bool entered = engine->entered.load(std::memory_order_acquire);
    context.TryCancel();
    themis::api::AQLRow row;
    std::size_t rows = 0;
    while (reader->Read(&row)) ++rows;
    const auto status = reader->Finish();

    EXPECT_TRUE(entered);
    EXPECT_EQ(rows, 0u);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
}

TEST(GrpcAqlCancellation, StreamAqlCooperativeEngineObservesDeadlineInFlight) {
    auto engine = std::make_shared<StubQueryEngine>(true);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{1});
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    auto reader = server.stub().StreamAQL(&context, request);
    themis::api::AQLRow row;
    std::size_t rows = 0;
    while (reader->Read(&row)) ++rows;
    const auto status = reader->Finish();

    EXPECT_EQ(rows, 0u);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::DEADLINE_EXCEEDED);
    EXPECT_EQ(engine->cooperative_calls.load(), 1u);
}

TEST(GrpcAqlCancellation, StreamAqlStopsEmittingRowsAfterClientCancel) {
    // ~8 MiB of rows exceeds transport flow-control windows, so the server is still
    // emitting when the client cancels after the first row.
    constexpr std::size_t kRows = 8000;
    auto engine = std::make_shared<ManyRowsEngine>(kRows);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    auto reader = server.stub().StreamAQL(&context, request);
    themis::api::AQLRow row;
    std::size_t rows = 0;
    if (reader->Read(&row)) {
        ++rows;
        context.TryCancel();
    }
    while (reader->Read(&row)) ++rows;
    const auto status = reader->Finish();

    EXPECT_GE(rows, 1u);
    EXPECT_LT(rows, kRows);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_EQ(engine->calls.load(), 1u);
}

TEST(GrpcAqlCancellation, StreamAqlUncancelledStreamsAllRows) {
    auto engine = std::make_shared<ManyRowsEngine>(5);
    RunningSearchServer server(nullptr, engine);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::AQLQueryRequest request;
    request.set_query("FOR d IN docs RETURN d");
    auto reader = server.stub().StreamAQL(&context, request);
    themis::api::AQLRow row;
    std::size_t rows = 0;
    while (reader->Read(&row)) ++rows;
    const auto status = reader->Finish();

    EXPECT_TRUE(status.ok());
    EXPECT_EQ(rows, 5u);
}

TEST(GrpcHostWiring, MainServerWiresQueryAndScopedVectorResolver) {
    const auto main_server =
        std::filesystem::path(__FILE__).parent_path()
            .parent_path().parent_path() / "src/main_server.cpp";
    std::ifstream source(main_server);
    ASSERT_TRUE(source.is_open()) << main_server.string();
    const std::string text{
        std::istreambuf_iterator<char>(source),
        std::istreambuf_iterator<char>()};

    EXPECT_NE(
        text.find("std::make_shared<themis::query::QueryEngine>("),
        std::string::npos);
    EXPECT_NE(
        text.find("g_themisdb_grpc_service ="),
        std::string::npos);
    EXPECT_NE(
        text.find("scoped_vector_writer_registry->registerWriter("),
        std::string::npos);
    EXPECT_NE(
        text.find("aql_engine,\n                scoped_vector_writer_registry"),
        std::string::npos);
    EXPECT_EQ(text.find("grpc_vector_index"), std::string::npos);
}

TEST(GrpcMainServerProcessE2E, AuthenticatedAqlReadAndScopedVectorHit) {
    const char* endpoint = std::getenv("THEMIS_GRPC_PROCESS_ENDPOINT");
    if (endpoint == nullptr || *endpoint == '\0') {
        GTEST_SKIP() << "run through grpc_main_server_query_process_e2e";
    }

    const char* admin_token = std::getenv("THEMIS_GRPC_PROCESS_ADMIN_TOKEN");
    const char* read_token = std::getenv("THEMIS_GRPC_PROCESS_READ_TOKEN");
    ASSERT_NE(admin_token, nullptr);
    ASSERT_NE(read_token, nullptr);
    ASSERT_STRNE(admin_token, "");
    ASSERT_STRNE(read_token, "");

    const char* db_path = std::getenv("THEMIS_GRPC_PROCESS_DB_PATH");
    ASSERT_NE(db_path, nullptr);
    ASSERT_STRNE(db_path, "");

    const char* ca_path = std::getenv("THEMIS_GRPC_PROCESS_TLS_CA");
    const char* client_cert_path =
        std::getenv("THEMIS_GRPC_PROCESS_TLS_CLIENT_CERT");
    const char* client_key_path =
        std::getenv("THEMIS_GRPC_PROCESS_TLS_CLIENT_KEY");
    ASSERT_NE(ca_path, nullptr)
        << "process E2E endpoint requires THEMIS_GRPC_PROCESS_TLS_CA";
    ASSERT_NE(client_cert_path, nullptr)
        << "process E2E endpoint requires THEMIS_GRPC_PROCESS_TLS_CLIENT_CERT";
    ASSERT_NE(client_key_path, nullptr)
        << "process E2E endpoint requires THEMIS_GRPC_PROCESS_TLS_CLIENT_KEY";
    ASSERT_STRNE(ca_path, "");
    ASSERT_STRNE(client_cert_path, "");
    ASSERT_STRNE(client_key_path, "");

    const auto read_tls_file = [](const char* path) {
        std::ifstream file(path, std::ios::binary);
        EXPECT_TRUE(file.is_open()) << "could not open TLS credential " << path;
        return std::string{
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
    };
    const std::string ca = read_tls_file(ca_path);
    const std::string client_cert = read_tls_file(client_cert_path);
    const std::string client_key = read_tls_file(client_key_path);
    ASSERT_FALSE(ca.empty());
    ASSERT_FALSE(client_cert.empty());
    ASSERT_FALSE(client_key.empty());

    grpc::SslCredentialsOptions server_only_options;
    server_only_options.pem_root_certs = ca;
    auto rejected_channel = grpc::CreateChannel(
        endpoint, grpc::SslCredentials(server_only_options));
    EXPECT_FALSE(rejected_channel->WaitForConnected(
        std::chrono::system_clock::now() + std::chrono::seconds{3}))
        << "mTLS listener accepted a TLS client without a client certificate";
    auto rejected_stub =
        themis::api::ThemisDBService::NewStub(rejected_channel);
    {
        grpc::ClientContext context;
        context.set_deadline(
            std::chrono::system_clock::now() + std::chrono::seconds{5});
        themis::api::FullTextSearchRequest request;
        request.set_collection("transport_probe");
        request.set_query("must-not-reach-service");
        themis::api::FullTextSearchResponse response;
        const auto status =
            rejected_stub->FullTextSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAVAILABLE)
            << "transport failure must occur before bearer authentication";
        EXPECT_FALSE(response.success());
    }

    grpc::SslCredentialsOptions mtls_options;
    mtls_options.pem_root_certs = ca;
    mtls_options.pem_cert_chain = client_cert;
    mtls_options.pem_private_key = client_key;
    auto channel = grpc::CreateChannel(
        endpoint, grpc::SslCredentials(mtls_options));
    ASSERT_TRUE(channel->WaitForConnected(
        std::chrono::system_clock::now() + std::chrono::seconds{10}));
    auto stub = themis::api::ThemisDBService::NewStub(channel);

    constexpr char collection[] = "grpc_process_e2e";
    constexpr char key[] = "auth_read_roundtrip";
    constexpr char search_key[] = "fulltext_index_fixture";
    constexpr char search_term[] = "grpcscopedsearchterm";
    const char* entity_tenant =
        std::getenv("THEMIS_ENTITY_TENANT_ID");
    ASSERT_NE(entity_tenant, nullptr);
    ASSERT_STRNE(entity_tenant, "");
    const auto expect_unauthenticated = [&](auto invoke) {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        EXPECT_EQ(invoke(context), grpc::StatusCode::UNAUTHENTICATED);
    };
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::FullTextSearchRequest request;
        request.set_collection(collection);
        request.set_query(search_term);
        themis::api::FullTextSearchResponse response;
        return stub->FullTextSearch(&context, request, &response).error_code();
    });
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::VectorSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        return stub->VectorSearch(&context, request, &response).error_code();
    });
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        return stub->FilteredVectorSearch(&context, request, &response).error_code();
    });
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::HybridSearchRequest request;
        request.set_collection(collection);
        request.set_sparse_query(search_term);
        setValidVector(request.mutable_dense_vector());
        themis::api::HybridSearchResponse response;
        return stub->HybridSearch(&context, request, &response).error_code();
    });
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN grpc_process_e2e RETURN doc");
        themis::api::AQLQueryResponse response;
        return stub->ExecuteAQL(&context, request, &response).error_code();
    });
    expect_unauthenticated([&](grpc::ClientContext& context) {
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN grpc_process_e2e RETURN doc");
        auto reader = stub->StreamAQL(&context, request);
        themis::api::AQLRow row;
        while (reader->Read(&row)) {}
        return reader->Finish().error_code();
    });

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + admin_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::CreateDocumentRequest request;
        auto* document = request.mutable_document();
        document->set_collection(collection);
        document->set_key(key);
        document->set_body(
            std::string(
                R"({"source":"grpc-process-e2e","text":"grpcscopedsearchterm authorized listener search","tenant_id":")") +
            entity_tenant + R"("})");
        themis::api::CreateDocumentResponse response;
        const auto status = stub->CreateDocument(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
    }

    {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN grpc_process_e2e RETURN doc");
        themis::api::AQLQueryResponse response;
        const auto status = stub->ExecuteAQL(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAUTHENTICATED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.rows_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN grpc_process_e2e RETURN doc");
        themis::api::AQLQueryResponse response;
        const auto status = stub->ExecuteAQL(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_GT(response.rows_size(), 0);
        bool found_written_document = false;
        for (const auto& result_row : response.rows()) {
            const std::string row{
                result_row.data().begin(), result_row.data().end()};
            found_written_document =
                found_written_document ||
                (row.find(key) != std::string::npos &&
                 row.find("grpc-process-e2e") != std::string::npos);
        }
        EXPECT_TRUE(found_written_document);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN grpc_process_e2e RETURN doc");
        auto reader = stub->StreamAQL(&context, request);
        themis::api::AQLRow row;
        std::size_t rows = 0;
        bool found_written_document = false;
        while (reader->Read(&row)) {
            ++rows;
            const std::string streamed_row{row.data().begin(), row.data().end()};
            found_written_document =
                found_written_document ||
                (streamed_row.find(key) != std::string::npos &&
                 streamed_row.find(search_term) != std::string::npos);
        }
        const auto status = reader->Finish();

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_GT(rows, 0u);
        EXPECT_TRUE(found_written_document);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::FullTextSearchRequest request;
        request.set_collection(collection);
        request.set_query(search_term);
        request.set_max_results(10);
        request.set_fetch_docs(true);
        themis::api::FullTextSearchResponse response;
        const auto status = stub->FullTextSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 2);
        bool found_fixture = false;
        bool found_written_document = false;
        for (const auto& hit : response.hits()) {
            EXPECT_EQ(hit.collection(), collection);
            EXPECT_NE(
                hit.document().find(
                    std::string("\"tenant_id\":\"") + entity_tenant + "\""),
                std::string::npos);
            found_fixture = found_fixture || hit.key() == search_key;
            found_written_document = found_written_document || hit.key() == key;
        }
        EXPECT_TRUE(found_fixture);
        EXPECT_TRUE(found_written_document);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::HybridSearchRequest request;
        request.set_collection(collection);
        request.set_sparse_query(search_term);
        request.set_k(10);
        request.set_fetch_docs(true);
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 2);
        bool found_fixture = false;
        bool found_written_document = false;
        for (const auto& hit : response.hits()) {
            EXPECT_EQ(hit.collection(), collection);
            EXPECT_NE(
                hit.document().find(
                    std::string("\"tenant_id\":\"") + entity_tenant + "\""),
                std::string::npos);
            found_fixture = found_fixture || hit.key() == search_key;
            found_written_document = found_written_document || hit.key() == key;
        }
        EXPECT_TRUE(found_fixture);
        EXPECT_TRUE(found_written_document);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::AQLQueryRequest request;
        request.set_query("FOR doc IN private_docs RETURN doc");
        themis::api::AQLQueryResponse response;
        const auto status = stub->ExecuteAQL(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.rows_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::FullTextSearchRequest request;
        request.set_collection("private_docs");
        request.set_query(search_term);
        themis::api::FullTextSearchResponse response;
        const auto status = stub->FullTextSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::HybridSearchRequest request;
        request.set_collection("private_docs");
        request.set_sparse_query(search_term);
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::VectorSearchRequest request;
        request.set_collection("private_docs");
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = stub->VectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_query_vector());
        setEqualityFilter(request, "scope", R"("authorized")");
        themis::api::VectorSearchResponse response;
        const auto status = stub->FilteredVectorSearch(&context, request, &response);
        ASSERT_TRUE(status.ok()) << status.error_message();
        EXPECT_TRUE(response.success());
        ASSERT_EQ(response.hits_size(), 1);
        EXPECT_EQ(response.hits(0).collection(), collection);
        EXPECT_EQ(response.hits(0).key(), "scoped_vector_fixture");
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        themis::api::FilteredVectorSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_query_vector());
        setEqualityFilter(request, "scope", R"("other")");
        themis::api::VectorSearchResponse response;
        const auto status = stub->FilteredVectorSearch(&context, request, &response);
        ASSERT_TRUE(status.ok()) << status.error_message();
        EXPECT_TRUE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::HybridSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_dense_vector());
        request.set_k(10);
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 1);
        EXPECT_EQ(response.hits(0).collection(), collection);
        EXPECT_EQ(response.hits(0).key(), "scoped_vector_fixture");
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::HybridSearchRequest request;
        request.set_collection(collection);
        request.set_sparse_query(search_term);
        setValidVector(request.mutable_dense_vector());
        request.set_alpha(0.5f);
        request.set_k(10);
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 3);
        bool found_vector = false;
        bool found_fixture = false;
        bool found_written_document = false;
        for (const auto& hit : response.hits()) {
            EXPECT_EQ(hit.collection(), collection);
            found_vector =
                found_vector || hit.key() == "scoped_vector_fixture";
            found_fixture = found_fixture || hit.key() == search_key;
            found_written_document = found_written_document || hit.key() == key;
        }
        EXPECT_TRUE(found_vector);
        EXPECT_TRUE(found_fixture);
        EXPECT_TRUE(found_written_document);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::VectorSearchRequest request;
        request.set_collection(collection);
        setValidVector(request.mutable_query_vector());
        themis::api::VectorSearchResponse response;
        const auto status = stub->VectorSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 1);
        EXPECT_EQ(response.hits(0).collection(), collection);
        EXPECT_EQ(response.hits(0).key(), "scoped_vector_fixture");
    }
}

TEST(GrpcMainServerProcessE2E, PrepareCollectionFullTextIndex) {
    const char* db_path = std::getenv("THEMIS_GRPC_PROCESS_DB_PATH");
    if (db_path == nullptr || *db_path == '\0') {
        GTEST_SKIP() << "run through grpc_main_server_query_process_e2e";
    }

    themis::RocksDBWrapper::Config config;
    config.db_path = db_path;
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open()) << "could not open process E2E RocksDB";

    themis::SecondaryIndexManager secondary_index(*db);
    const auto status =
        secondary_index.createFulltextIndex("grpc_process_e2e", "text");
    ASSERT_TRUE(status.ok) << status.message;

    themis::BaseEntity indexed_document("fulltext_index_fixture");
    const char* tenant = std::getenv("THEMIS_ENTITY_TENANT_ID");
    ASSERT_NE(tenant, nullptr);
    ASSERT_STRNE(tenant, "");
    indexed_document.setField("tenant_id", tenant);
    indexed_document.setField("text", "grpcscopedsearchterm authorized listener search");
    const auto put_status =
        secondary_index.put("grpc_process_e2e", indexed_document);
    ASSERT_TRUE(put_status.ok) << put_status.message;
    const auto [search_status, indexed_results] =
        secondary_index.scanFulltextWithScores(
            "grpc_process_e2e", "text", "grpcscopedsearchterm", 10);
    ASSERT_TRUE(search_status.ok) << search_status.message;
    ASSERT_EQ(indexed_results.size(), 1u);
    EXPECT_EQ(indexed_results.front().pk, "fulltext_index_fixture");

    themis::GraphIndexManager graph_index(*db);
    themis::query::QueryEngine query_engine(*db, secondary_index, graph_index);
    const auto aql_result = themis::executeAql(
        "FOR doc IN grpc_process_e2e FILTER FULLTEXT(doc.text, "
        "\"grpcscopedsearchterm\") LIMIT 10 RETURN doc",
        query_engine);
    ASSERT_TRUE(aql_result.has_value()) << aql_result.error().message();
    ASSERT_TRUE(aql_result.value().is_object()) << aql_result.value().dump();
    ASSERT_TRUE(aql_result.value().contains("results")) << aql_result.value().dump();
    ASSERT_TRUE(aql_result.value()["results"].is_array());
    ASSERT_EQ(aql_result.value()["results"].size(), 1u);

    const char* ann_backend = std::getenv("THEMIS_GRPC_PROCESS_ANN_BACKEND");
    ASSERT_NE(ann_backend, nullptr);
    ASSERT_STRNE(ann_backend, "");

    themis::VectorGenerationContract generation_contract;
    generation_contract.embedding_model_id = "process-e2e-embedding";
    generation_contract.embedding_model_hash = "process-e2e-embedding-hash";
    generation_contract.embedding_dim = 1;
    generation_contract.chunking_profile_id = "process-e2e-chunking";
    generation_contract.chunking_profile_hash = "process-e2e-chunking-hash";
    generation_contract.index_schema_version = "2.0";
    generation_contract.ann_backend = ann_backend;

    {
        themis::VectorIndexManager vector_index(*db);
        const auto init_status = vector_index.initScoped(
            themis::VectorNamespaceIdentity{
                tenant, "grpc_process_e2e"},
            "grpc_process_e2e_vectors", 1,
            themis::VectorIndexManager::Metric::COSINE,
            16, 200, 64, "", generation_contract);
        ASSERT_TRUE(init_status.ok) << init_status.message;

        themis::BaseEntity vector_entity("scoped_vector_fixture");
        vector_entity.setField("embedding", std::vector<float>{1.0f});
        vector_entity.setField("scope", "authorized");
        themis::index::detail::VectorOwnership ownership;
        ownership.tenant_id = tenant;
        ownership.collection = "grpc_process_e2e";
        ownership.logical_pk = "scoped_vector_fixture";
        const auto encoded_ownership =
            themis::index::detail::encodeVectorOwnership(ownership);
        ASSERT_TRUE(encoded_ownership.has_value());
        vector_entity.setField("vector_ownership", *encoded_ownership);
        const auto add_status = vector_index.addEntity(vector_entity);
        ASSERT_TRUE(add_status.ok) << add_status.message;
        const auto [read_status, hits] =
            vector_index.searchKnn({1.0f}, 10);
        ASSERT_TRUE(read_status.ok) << read_status.message;
        ASSERT_EQ(hits.size(), 1u);
        EXPECT_EQ(hits.front().pk, "scoped_vector_fixture");
    }
}
