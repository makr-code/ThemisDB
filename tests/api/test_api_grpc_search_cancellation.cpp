#include <gtest/gtest.h>

#include "api/themisdb_grpc_service.h"
#include "api/themisdb_grpc_service_factory.h"
#include "themis/base/interfaces/index_interface.h"
#include "themis/base/interfaces/query_interface.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "index/vector_index_adapter.h"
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
        const themis::IExpressionEvaluator*,
        const themis::query::RequestContext& request) const override {
        ++cooperative_search_calls;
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
    mutable std::atomic<bool> entered{false};
};

class StaticVectorIndex final : public themis::IVectorIndex {
public:
    [[nodiscard]] bool insert(std::string_view, const std::vector<float>&) override {
        return true;
    }

    [[nodiscard]] bool remove(std::string_view) override { return true; }

    [[nodiscard]] std::vector<themis::VectorSearchResult> search(
        const std::vector<float>&,
        uint32_t,
        const themis::IExpressionEvaluator*) const override {
        ++search_calls;
        return {themis::VectorSearchResult("result", 0.25f)};
    }

    [[nodiscard]] themis::VectorSearchOutcome search(
        const std::vector<float>& query,
        uint32_t k,
        const themis::IExpressionEvaluator* evaluator,
        const themis::query::RequestContext&) const override {
        ++request_search_calls;
        if (fail_request_search) {
            return {{}, themis::query::StopReason::None, false,
                    "injected provider failure"};
        }
        return {search(query, k, evaluator), themis::query::StopReason::None};
    }

    [[nodiscard]] std::vector<themis::VectorSearchResult> rangeSearch(
        const std::vector<float>&,
        float,
        const themis::IExpressionEvaluator*) const override {
        return {};
    }

    [[nodiscard]] std::string getName() const override { return "static"; }
    [[nodiscard]] uint32_t getDimension() const override { return 1; }
    [[nodiscard]] std::string getStatistics() const override { return "{}"; }

    mutable std::atomic<unsigned int> search_calls{0};
    mutable std::atomic<unsigned int> request_search_calls{0};
    bool fail_request_search{false};
};

/// Query engine used to exercise the AQL stages of FullTextSearch/HybridSearch.
/// cooperative=true overrides the context-aware execute() and polls the request;
/// cooperative=false only implements the legacy overload (checkpoint-only default).
class StubQueryEngine final : public themis::IQueryEngine {
public:
    explicit StubQueryEngine(bool cooperative) : cooperative_(cooperative) {}

    using themis::IQueryEngine::execute;

    [[nodiscard]] themis::Result<std::string> execute(const std::string&) override {
        ++legacy_calls;
        return std::string("[{\"_key\":\"doc1\"}]");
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

private:
    bool cooperative_;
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

themis::BaseEntity ownedVectorEntity(const std::string& pk,
                                     const std::vector<float>& vector,
                                     const std::string& tenant,
                                     const std::string& collection) {
    themis::BaseEntity entity(pk);
    entity.setField("embedding", vector);
    themis::index::detail::VectorOwnership ownership;
    ownership.tenant_id = tenant;
    ownership.collection = collection;
    ownership.logical_pk = pk;
    const auto encoded = themis::index::detail::encodeVectorOwnership(ownership);
    if (encoded) {
        entity.setField("vector_ownership", *encoded);
    }
    return entity;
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
    explicit RunningSearchServer(std::shared_ptr<CooperativeVectorIndex> index,
                                 std::shared_ptr<themis::IQueryEngine> engine = nullptr,
                                 std::shared_ptr<themis::AuthMiddleware> auth =
                                     configuredSearchAuth())
        : RunningSearchServer(std::move(index), std::move(engine), nullptr,
                              std::move(auth)) {}

    explicit RunningSearchServer(std::shared_ptr<themis::IVectorIndex> index,
                                 std::shared_ptr<themis::IQueryEngine> engine,
                                 std::shared_ptr<themis::RocksDBWrapper> db,
                                 std::shared_ptr<themis::AuthMiddleware> auth =
                                     configuredSearchAuth(),
                                 bool policy_enabled = true,
                                 std::string tenant = "tenant-test",
                                 themis::api::ScopedVectorIndexResolver scoped_resolver = {},
                                 bool use_factory = false)
        : owner_(nullptr) {
        auto* policy_engine = policy_enabled ? policies_.get() : nullptr;
        if (use_factory) {
            owner_ = themis::api::ThemisDBGrpcServiceFactory{}
                         .withDb(std::move(db))
                         .withTxnMgr(nullptr)
                         .withQueryEngine(std::move(engine))
                         .withVectorIndex(std::move(index))
                         .withAuthMiddleware(std::move(auth))
                         .withPolicyEngine(policy_engine)
                         .withEntityTenantId(std::move(tenant))
                         .withScopedVectorIndexResolver(
                             std::move(scoped_resolver))
                         .build();
        } else {
            owner_ = std::make_unique<themis::api::ThemisDBGrpcService>(
                std::move(db), nullptr, std::move(engine), std::move(index),
                std::move(auth), policy_engine, std::move(tenant),
                std::move(scoped_resolver));
        }
        grpc::ServerBuilder builder;
        builder.AddListeningPort("127.0.0.1:0",
                                 grpc::InsecureServerCredentials(),
                                 &port_);
        builder.RegisterService(
            static_cast<themis::api::ThemisDBService::Service*>(
                owner_->service()));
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
    std::unique_ptr<themis::api::ThemisDBGrpcService> owner_;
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

        EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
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

        EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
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

        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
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

        EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
    }

    db->close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(path, cleanup_error);
}

TEST(GrpcSearchAuthorization, FilteredVectorFailsClosedBeforeIndexOrStorage) {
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

        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
        EXPECT_EQ(index->search_calls.load(), 0u);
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
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status = server.stub().VectorSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorSearchUsesExactAuthorizedScopedProvider) {
    const auto path = makeSearchStoragePath();
    auto db = openSearchStorage(path);
    ASSERT_TRUE(db);

    const themis::VectorNamespaceIdentity docs_scope{"tenant-test", "docs"};
    const themis::VectorNamespaceIdentity private_scope{
        "tenant-test", "private_docs"};
    auto docs_manager = std::make_shared<themis::VectorIndexManager>(*db);
    auto private_manager = std::make_shared<themis::VectorIndexManager>(*db);
    ASSERT_TRUE(docs_manager->initScoped(
        docs_scope, "docs-vectors", 1,
        themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(private_manager->initScoped(
        private_scope, "private-vectors", 1,
        themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(docs_manager->addEntity(ownedVectorEntity(
        "docs-only", {1.0f}, docs_scope.tenant_id, docs_scope.collection)).ok);
    ASSERT_TRUE(private_manager->addEntity(ownedVectorEntity(
        "private-only", {0.0f}, private_scope.tenant_id,
        private_scope.collection)).ok);

    auto docs_provider = themis::detail::createVectorIndexAdapter(
        docs_manager, "docs-vectors");
    auto private_provider = themis::detail::createVectorIndexAdapter(
        private_manager, "private-vectors");
    ASSERT_TRUE(docs_provider);
    ASSERT_TRUE(private_provider);
    std::shared_ptr<themis::IVectorIndex> scoped_docs(std::move(docs_provider));
    std::shared_ptr<themis::IVectorIndex> scoped_private(
        std::move(private_provider));

    auto global_index = std::make_shared<StaticVectorIndex>();
    std::atomic<unsigned int> resolver_calls{0};
    themis::api::ScopedVectorIndexResolver resolver =
        [&resolver_calls, scoped_docs, scoped_private](
            std::string_view tenant, std::string_view collection)
            -> std::shared_ptr<themis::IVectorIndex> {
            ++resolver_calls;
            if (tenant != "tenant-test") {
                return nullptr;
            }
            if (collection == "docs") {
                return scoped_docs;
            }
            if (collection == "private_docs") {
                return scoped_private;
            }
            return nullptr;
        };

    {
        RunningSearchServer server(
            global_index, nullptr, db, configuredSearchAuth(), true,
            "tenant-test", std::move(resolver));
        ASSERT_TRUE(server.ready());
        server.setPolicies({
            exactReadGrant("reader", "docs"),
            exactReadGrant("reader", "private_docs")});

        const auto search_collection = [&](const std::string& collection,
                                           const std::string& expected_key) {
            grpc::ClientContext context;
            setReaderCredential(context);
            themis::api::VectorSearchRequest request;
            request.set_collection(collection);
            request.set_k(1);
            setValidVector(request.mutable_query_vector());
            themis::api::VectorSearchResponse response;
            const auto status =
                server.stub().VectorSearch(&context, request, &response);
            EXPECT_EQ(status.error_code(), grpc::StatusCode::OK)
                << status.error_message();
            ASSERT_TRUE(response.success());
            ASSERT_EQ(response.hits_size(), 1);
            EXPECT_EQ(response.hits(0).key(), expected_key);
            EXPECT_EQ(response.hits(0).collection(), collection);
        };

        search_collection("docs", "docs-only");
        search_collection("private_docs", "private-only");
        EXPECT_EQ(resolver_calls.load(), 2u);
        EXPECT_EQ(global_index->search_calls.load(), 0u);

        grpc::ClientContext denied_context;
        setReaderCredential(denied_context);
        themis::api::VectorSearchRequest denied_request;
        denied_request.set_collection("secret");
        denied_request.set_k(1);
        setValidVector(denied_request.mutable_query_vector());
        themis::api::VectorSearchResponse denied_response;
        const auto denied_status = server.stub().VectorSearch(
            &denied_context, denied_request, &denied_response);
        EXPECT_EQ(denied_status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
        EXPECT_EQ(resolver_calls.load(), 2u);
        EXPECT_EQ(global_index->search_calls.load(), 0u);
    }

    docs_manager.reset();
    private_manager.reset();
    scoped_docs.reset();
    scoped_private.reset();
    db->close();
    db.reset();
    std::filesystem::remove_all(path);
    std::filesystem::remove_all(path.string() + "-backup");
}

TEST(GrpcSearchAuthorization, FactoryInjectsScopedResolverAfterAuthorization) {
    auto global_index = std::make_shared<StaticVectorIndex>();
    auto scoped_index = std::make_shared<StaticVectorIndex>();
    std::atomic<unsigned int> resolver_calls{0};
    themis::api::ScopedVectorIndexResolver resolver =
        [&resolver_calls, scoped_index](
            std::string_view tenant, std::string_view collection)
            -> std::shared_ptr<themis::IVectorIndex> {
            ++resolver_calls;
            if (tenant == "tenant-test" && collection == "docs") {
                return scoped_index;
            }
            return nullptr;
        };
    RunningSearchServer server(
        global_index, nullptr, nullptr, configuredSearchAuth(), true,
        "tenant-test", std::move(resolver), true);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    request.set_k(1);
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().VectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::OK)
        << status.error_message();
    ASSERT_TRUE(response.success());
    ASSERT_EQ(response.hits_size(), 1);
    EXPECT_EQ(scoped_index->request_search_calls.load(), 1u);
    EXPECT_EQ(global_index->search_calls.load(), 0u);
    EXPECT_EQ(resolver_calls.load(), 1u);

    grpc::ClientContext denied_context;
    setReaderCredential(denied_context);
    themis::api::VectorSearchRequest denied_request;
    denied_request.set_collection("secret");
    setValidVector(denied_request.mutable_query_vector());
    themis::api::VectorSearchResponse denied_response;
    const auto denied_status = server.stub().VectorSearch(
        &denied_context, denied_request, &denied_response);
    EXPECT_EQ(denied_status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(resolver_calls.load(), 1u);
    EXPECT_EQ(global_index->search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorSearchRejectsUnsupportedOptionsBeforeProvider) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    const auto request_status = [&](const themis::api::VectorSearchRequest& request) {
        grpc::ClientContext context;
        setReaderCredential(context);
        themis::api::VectorSearchResponse response;
        return server.stub().VectorSearch(&context, request, &response);
    };

    themis::api::VectorSearchRequest oversized;
    oversized.set_collection("docs");
    oversized.set_k(1001);
    setValidVector(oversized.mutable_query_vector());
    EXPECT_EQ(request_status(oversized).error_code(),
              grpc::StatusCode::INVALID_ARGUMENT);

    themis::api::VectorSearchRequest ef_override;
    ef_override.set_collection("docs");
    ef_override.set_k(1);
    ef_override.set_ef_search(32);
    setValidVector(ef_override.mutable_query_vector());
    EXPECT_EQ(request_status(ef_override).error_code(),
              grpc::StatusCode::INVALID_ARGUMENT);

    themis::api::VectorSearchRequest fetch_docs;
    fetch_docs.set_collection("docs");
    fetch_docs.set_k(1);
    fetch_docs.set_fetch_docs(true);
    setValidVector(fetch_docs.mutable_query_vector());
    EXPECT_EQ(request_status(fetch_docs).error_code(),
              grpc::StatusCode::FAILED_PRECONDITION);

    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, VectorSearchPropagatesScopedProviderFailure) {
    auto global_index = std::make_shared<StaticVectorIndex>();
    auto scoped_index = std::make_shared<StaticVectorIndex>();
    scoped_index->fail_request_search = true;
    themis::api::ScopedVectorIndexResolver resolver =
        [scoped_index](std::string_view tenant, std::string_view collection)
            -> std::shared_ptr<themis::IVectorIndex> {
            if (tenant == "tenant-test" && collection == "docs") {
                return scoped_index;
            }
            return nullptr;
        };
    RunningSearchServer server(
        global_index, nullptr, nullptr, configuredSearchAuth(), true,
        "tenant-test", std::move(resolver));
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    request.set_k(1);
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().VectorSearch(&context, request, &response);

    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAVAILABLE);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(scoped_index->request_search_calls.load(), 1u);
    EXPECT_EQ(global_index->search_calls.load(), 0u);
}

TEST(GrpcSearchCancellation, ScopedVectorSearchForwardsInFlightCancellation) {
    auto global_index = std::make_shared<StaticVectorIndex>();
    auto scoped_index = std::make_shared<CooperativeVectorIndex>();
    themis::api::ScopedVectorIndexResolver resolver =
        [scoped_index](std::string_view tenant, std::string_view collection)
            -> std::shared_ptr<themis::IVectorIndex> {
            if (tenant == "tenant-test" && collection == "docs") {
                return scoped_index;
            }
            return nullptr;
        };
    RunningSearchServer server(
        global_index, nullptr, nullptr, configuredSearchAuth(), true,
        "tenant-test", std::move(resolver));
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::VectorSearchRequest request;
    request.set_collection("docs");
    request.set_k(1);
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    grpc::Status status;
    std::thread rpc_thread([&] {
        status = server.stub().VectorSearch(&context, request, &response);
    });

    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds{2};
    while (!scoped_index->entered.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const bool search_entered =
        scoped_index->entered.load(std::memory_order_acquire);
    context.TryCancel();
    rpc_thread.join();

    EXPECT_TRUE(search_entered);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::CANCELLED);
    EXPECT_FALSE(response.success());
    EXPECT_EQ(response.hits_size(), 0);
    EXPECT_EQ(scoped_index->cooperative_search_calls.load(), 1u);
    EXPECT_EQ(global_index->search_calls.load(), 0u);
}

TEST(GrpcSearchAuthorization, FilteredVectorSearchNeverEntersGlobalIndex) {
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::FilteredVectorSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_query_vector());
    themis::api::VectorSearchResponse response;
    const auto status =
        server.stub().FilteredVectorSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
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
    auto index = std::make_shared<CooperativeVectorIndex>();
    RunningSearchServer server(index);
    ASSERT_TRUE(server.ready());

    grpc::ClientContext context;
    setReaderCredential(context);
    themis::api::HybridSearchRequest request;
    request.set_collection("docs");
    setValidVector(request.mutable_dense_vector());
    themis::api::HybridSearchResponse response;
    const auto status = server.stub().HybridSearch(&context, request, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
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

    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_EQ(index->cooperative_search_calls.load(), 0u);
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

TEST(GrpcHostWiring, MainServerWiresQueryAndVectorProviders) {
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
        text.find("createVectorIndexAdapter(vector_index, object_name)"),
        std::string::npos);
    EXPECT_NE(
        text.find("aql_engine,\n                grpc_vector_index"),
        std::string::npos);
}

TEST(GrpcMainServerProcessE2E, AuthenticatedAqlReadAndScopedVectorSearch) {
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

    auto channel = grpc::CreateChannel(endpoint, grpc::InsecureChannelCredentials());
    ASSERT_TRUE(channel->WaitForConnected(
        std::chrono::system_clock::now() + std::chrono::seconds{10}));
    auto stub = themis::api::ThemisDBService::NewStub(channel);

    constexpr char collection[] = "grpc_process_e2e";
    constexpr char key[] = "auth_read_roundtrip";
    constexpr char search_key[] = "fulltext_index_fixture";
    constexpr char search_term[] = "grpcscopedsearchterm";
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
            R"({"source":"grpc-process-e2e","text":"grpcscopedsearchterm authorized listener search"})");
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
        themis::api::FullTextSearchResponse response;
        const auto status = stub->FullTextSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 2);
        bool found_fixture = false;
        bool found_written_document = false;
        for (const auto& hit : response.hits()) {
            EXPECT_EQ(hit.collection(), collection);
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
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        ASSERT_EQ(response.hits_size(), 2);
        bool found_fixture = false;
        bool found_written_document = false;
        for (const auto& hit : response.hits()) {
            EXPECT_EQ(hit.collection(), collection);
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
        themis::api::VectorSearchResponse response;
        const auto status = stub->FilteredVectorSearch(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::HybridSearchRequest request;
        request.set_collection(collection);
        request.set_sparse_query(search_term);
        setValidVector(request.mutable_dense_vector());
        request.set_k(10);
        themis::api::HybridSearchResponse response;
        const auto status = stub->HybridSearch(&context, request, &response);

        EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.hits_size(), 0);
    }

    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", std::string("Bearer ") + read_token);
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds{10});
        themis::api::VectorSearchRequest request;
        request.set_collection(collection);
        request.set_k(1);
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

    constexpr char tenant[] = "grpc-process-e2e-tenant";
    constexpr char collection[] = "grpc_process_e2e";
    const themis::VectorNamespaceIdentity vector_scope{tenant, collection};
    themis::VectorIndexManager scoped_vectors(*db);
    const auto vector_init = scoped_vectors.initScoped(
        vector_scope, "grpc-process-vectors", 1,
        themis::VectorIndexManager::Metric::L2);
    ASSERT_TRUE(vector_init.ok) << vector_init.message;
    const auto vector_write = scoped_vectors.addEntity(ownedVectorEntity(
        "scoped_vector_fixture", {0.0f}, tenant, collection));
    ASSERT_TRUE(vector_write.ok) << vector_write.message;

    themis::SecondaryIndexManager secondary_index(*db);
    const auto status =
        secondary_index.createFulltextIndex("grpc_process_e2e", "text");
    ASSERT_TRUE(status.ok) << status.message;

    themis::BaseEntity indexed_document("fulltext_index_fixture");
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
}
