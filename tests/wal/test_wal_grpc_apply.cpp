/*
 * ThemisDB | File: test_wal_grpc_apply.cpp | Version: 0.0.47
 * Maturity: 🟢 PRODUCTION-READY | Score: 95/100
 * Gap Summary: total=4; TODO=1, Stub=2, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

#include <gtest/gtest.h>
#include <grpcpp/grpcpp.h>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>

#include "server/wal_grpc_service.h"
#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "utils/zstd_codec.h"

#if __has_include("shard_rpc.grpc.pb.h")
#include "shard_rpc.grpc.pb.h"
#include "shard_rpc.pb.h"
#endif

using themis::sharding::WALEntry;
using themis::sharding::WALEntryType;
using themis::sharding::WALApplier;
using themis::sharding::WALApplierConfig;
using themis::sharding::LSN;

namespace {

struct EnvGuard {
    std::string name;
    std::string previous;
    bool had_previous{false};

    EnvGuard(std::string var_name, std::string value) : name(std::move(var_name)) {
        const char* existing = std::getenv(name.c_str());
        had_previous = (existing != nullptr);
        if (had_previous) {
            previous = existing;
        }
#ifdef _WIN32
        _putenv_s(name.c_str(), value.c_str());
#else
        ::setenv(name.c_str(), value.c_str(), 1);
#endif
    }

    ~EnvGuard() {
#ifdef _WIN32
        if (had_previous) {
            _putenv_s(name.c_str(), previous.c_str());
        } else {
            _putenv_s(name.c_str(), "");
        }
#else
        if (had_previous) {
            ::setenv(name.c_str(), previous.c_str(), 1);
        } else {
            ::unsetenv(name.c_str());
        }
#endif
    }
};

struct EnvUnsetGuard {
    std::string name;
    std::string previous;
    bool had_previous{false};

    explicit EnvUnsetGuard(std::string var_name) : name(std::move(var_name)) {
        const char* existing = std::getenv(name.c_str());
        had_previous = (existing != nullptr);
        if (had_previous) {
            previous = existing;
        }
#ifdef _WIN32
        _putenv_s(name.c_str(), "");
#else
        ::unsetenv(name.c_str());
#endif
    }

    ~EnvUnsetGuard() {
#ifdef _WIN32
        if (had_previous) {
            _putenv_s(name.c_str(), previous.c_str());
        } else {
            _putenv_s(name.c_str(), "");
        }
#else
        if (had_previous) {
            ::setenv(name.c_str(), previous.c_str(), 1);
        } else {
            ::unsetenv(name.c_str());
        }
#endif
    }
};

class WalGrpcApplyTest : public ::testing::Test {
protected:
    void SetUp() override {
#if __has_include("shard_rpc.grpc.pb.h")
        wal_applier_ = std::make_shared<WALApplier>(WALApplierConfig{.replica_id = "test"});
        wal_applier_->setSourceAwareApplyHandler(
            [this](const WALEntry& e,
                   std::string_view source_id,
                   uint64_t) {
            if (source_id.empty()) {
                return false;
            }
            std::lock_guard<std::mutex> lock(mu_);
            applied_.insert(e.lsn.toString());
            return true;
            });

        service_ = std::make_unique<themis::server::WalGrpcService>(wal_applier_, "replica-grpc");
        auto* svc = service_->service();
        ASSERT_NE(svc, nullptr) << "gRPC stubs not generated; build with THEMIS_ENABLE_GRPC and protoc";

        grpc::ServerBuilder builder;
        std::string addr = "127.0.0.1:0";
        int selected_port = 0;
        builder.AddListeningPort(addr, grpc::InsecureServerCredentials(), &selected_port);
        builder.RegisterService(static_cast<grpc::Service*>(svc));
        builder.SetMaxReceiveMessageSize(100 * 1024 * 1024);
        builder.SetMaxSendMessageSize(100 * 1024 * 1024);
        server_ = builder.BuildAndStart();
        ASSERT_TRUE(server_) << "failed to start in-process gRPC server";

        std::string real_addr = "127.0.0.1:" + std::to_string(selected_port);
        channel_ = grpc::CreateChannel(real_addr, grpc::InsecureChannelCredentials());
        stub_ = themis::sharding::proto::ShardService::NewStub(channel_);
#else
        GTEST_SKIP() << "Shard gRPC stubs not available";
#endif
    }

    void TearDown() override {
#if __has_include("shard_rpc.grpc.pb.h")
        if (server_) server_->Shutdown();
        stub_.reset();
        channel_.reset();
        service_.reset();
        wal_applier_.reset();
#endif
    }

#if __has_include("shard_rpc.grpc.pb.h")
    std::unique_ptr<themis::sharding::proto::ShardService::Stub> stub_;
    std::shared_ptr<grpc::Channel> channel_;
    std::unique_ptr<grpc::Server> server_;
    std::unique_ptr<themis::server::WalGrpcService> service_;
    std::shared_ptr<WALApplier> wal_applier_;
    std::mutex mu_;
    std::set<std::string> applied_;
#endif
};

TEST_F(WalGrpcApplyTest, ApplyBatchRawSuccess) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
    req.set_source_epoch(1);
    auto* e1 = req.add_entries();
    e1->set_lsn("1/1");
    e1->set_type(themis::sharding::proto::WalEntryType::WAL_INSERT);
    e1->set_timestamp(123);
    e1->set_transaction_id("txn1");
    e1->set_data_json(
        "{\"representation\":\"raw-kv-v1\","
        "\"key\":\"k1\",\"value\":{\"v\":1}}");

    auto* e2 = req.add_entries();
    e2->set_lsn("1/2");
    e2->set_type(themis::sharding::proto::WalEntryType::WAL_DELETE);
    e2->set_timestamp(124);
    e2->set_transaction_id("txn2");
    e2->set_data_json(
        "{\"representation\":\"raw-kv-v1\",\"key\":\"k2\"}");

    themis::sharding::proto::ApplyWalBatchResponse resp;
    grpc::ClientContext ctx;
    auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(resp.success());
    EXPECT_EQ(resp.entries_applied(), 2u);
    EXPECT_EQ(resp.last_applied_lsn(), "1/2");

    EXPECT_EQ(applied_.count("1/1"), 1u);
    EXPECT_EQ(applied_.count("1/2"), 1u);
#endif
}

TEST_F(WalGrpcApplyTest, ApplyGraphV1Success) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
    req.set_source_epoch(1);
    auto* entry = req.add_entries();
    entry->set_lsn("1/1");
    entry->set_type(
        themis::sharding::proto::WalEntryType::WAL_INSERT);
    entry->set_transaction_id("graph-grpc");
    entry->set_data_json(
        "{\"representation\":\"graph-v1\","
        "\"graph_id\":\"default\","
        "\"object_type\":\"edge\","
        "\"object_id\":\"grpc-edge\","
        "\"entity\":{\"id\":\"grpc-edge\","
        "\"_from\":\"a\",\"_to\":\"b\"}}");

    themis::sharding::proto::ApplyWalBatchResponse response;
    grpc::ClientContext context;
    const auto status =
        stub_->ApplyWalBatch(&context, req, &response);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(response.success());
    EXPECT_EQ(applied_.count("1/1"), 1u);
#endif
}

TEST_F(WalGrpcApplyTest, RejectsMismatchedReplicaIdentity) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("wrong-replica");
    req.set_source_epoch(1);
    auto* entry = req.add_entries();
    entry->set_lsn("1/1");
    entry->set_type(themis::sharding::proto::WalEntryType::WAL_INSERT);
    entry->set_data_json(
        "{\"representation\":\"raw-kv-v1\","
        "\"key\":\"identity\",\"value\":\"blocked\"}");
    grpc::ClientContext context;
    themis::sharding::proto::ApplyWalBatchResponse response;
    const auto status = stub_->ApplyWalBatch(&context, req, &response);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_TRUE(applied_.empty());
#else
    GTEST_SKIP() << "Shard gRPC stubs not available";
#endif
}

TEST_F(WalGrpcApplyTest, ProtectedApplyRequiresAuthorizationMetadata) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::server::WalGrpcService protected_service(
        wal_applier_, "replica-protected", "Bearer wal-test-token");
    grpc::ServerBuilder builder;
    int selected_port = 0;
    builder.AddListeningPort(
        "127.0.0.1:0",
        grpc::InsecureServerCredentials(),
        &selected_port);
    builder.RegisterService(
        static_cast<grpc::Service*>(protected_service.service()));
    auto protected_server = builder.BuildAndStart();
    ASSERT_TRUE(protected_server);
    auto protected_channel = grpc::CreateChannel(
        "127.0.0.1:" + std::to_string(selected_port),
        grpc::InsecureChannelCredentials());
    auto protected_stub =
        themis::sharding::proto::ShardService::NewStub(
            protected_channel);

    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-protected");
    req.set_source_epoch(1);
    auto* entry = req.add_entries();
    entry->set_lsn("1/1");
    entry->set_type(themis::sharding::proto::WalEntryType::WAL_INSERT);
    entry->set_data_json(
        "{\"representation\":\"raw-kv-v1\","
        "\"key\":\"authorized\",\"value\":\"ok\"}");

    themis::sharding::proto::ApplyWalBatchResponse response;
    grpc::ClientContext unauthenticated;
    EXPECT_EQ(
        protected_stub
            ->ApplyWalBatch(&unauthenticated, req, &response)
            .error_code(),
        grpc::StatusCode::UNAUTHENTICATED);

    grpc::ClientContext authorized;
    authorized.AddMetadata(
        "authorization", "Bearer wal-test-token");
    response.Clear();
    EXPECT_TRUE(protected_stub
        ->ApplyWalBatch(&authorized, req, &response)
        .ok());
    protected_server->Shutdown();
#else
    GTEST_SKIP() << "Shard gRPC stubs not available";
#endif
}

TEST_F(WalGrpcApplyTest, ApplyBatchCompressedSuccess) {
#if __has_include("shard_rpc.grpc.pb.h")
    nlohmann::json arr = nlohmann::json::array({
        {
            {"lsn", "1/1"},
            {"type", static_cast<int>(WALEntryType::INSERT)},
            {"timestamp", 200},
            {"transaction_id", "txn3"},
            {"data", nlohmann::json{
                {"representation", "raw-kv-v1"},
                {"key", "k3"},
                {"value", {"v", 3}}}}
        }
    });
    auto payload = arr.dump();
    auto compressed = themis::utils::zstd_compress(payload);
    if (compressed.empty()) {
        GTEST_SKIP() << "zstd compress failed (zstd likely unavailable)";
    }

    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
    req.set_source_epoch(1);
    req.set_entries_compressed(compressed.data(), compressed.size());

    themis::sharding::proto::ApplyWalBatchResponse resp;
    grpc::ClientContext ctx;
    auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(resp.success());
    EXPECT_EQ(resp.entries_applied(), 1u);
    EXPECT_EQ(resp.last_applied_lsn(), "1/1");
    EXPECT_EQ(applied_.count("1/1"), 1u);
#endif
}

TEST_F(WalGrpcApplyTest, RejectsMissingPayload) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
    req.set_source_epoch(1);
    themis::sharding::proto::ApplyWalBatchResponse resp;
    grpc::ClientContext ctx;
    auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
#endif
}

TEST_F(WalGrpcApplyTest, ReplicateDataIsExplicitlyUnavailable) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ReplicateRequest req;
    req.set_shard_id("test-shard");
    auto* entity = req.add_entities();
    entity->set_collection("users");
    entity->set_uuid("alice");
    entity->set_data(R"({"name":"Alice"})");

    themis::sharding::proto::ReplicateResponse resp;
    grpc::ClientContext ctx;
    const auto status = stub_->ReplicateData(&ctx, req, &resp);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_FALSE(resp.success());
    EXPECT_TRUE(applied_.empty());
#endif
}

TEST_F(WalGrpcApplyTest, RejectsMissingPrimaryId) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest req;
    req.set_replica_id("replica-grpc");
    auto* entry = req.add_entries();
    entry->set_lsn("1/1");
    entry->set_type(themis::sharding::proto::WalEntryType::WAL_INSERT);
    entry->set_data_json(
        R"({"representation":"raw-kv-v1","key":"missing-source","value":1})");

    themis::sharding::proto::ApplyWalBatchResponse resp;
    grpc::ClientContext ctx;
    const auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
    EXPECT_TRUE(applied_.empty());
    EXPECT_TRUE(wal_applier_->getSourceId().empty());
#endif
}

TEST_F(WalGrpcApplyTest, RejectsMissingMalformedAndNoncanonicalLsn) {
#if __has_include("shard_rpc.grpc.pb.h")
    for (const std::string lsn : {
             "",
             "0/0",
             "1/0",
             "not-an-lsn",
             "01/1",
             "1/01",
             "+1/1",
             "18446744073709551615/1"}) {
        themis::sharding::proto::ApplyWalBatchRequest req;
        req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
        req.set_source_epoch(1);
        auto* entry = req.add_entries();
        entry->set_lsn(lsn);
        entry->set_type(
            themis::sharding::proto::WalEntryType::WAL_INSERT);
        entry->set_data_json(
            R"({"representation":"raw-kv-v1","key":"bad-lsn","value":1})");

        themis::sharding::proto::ApplyWalBatchResponse resp;
        grpc::ClientContext ctx;
        const auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT)
            << lsn;
    }

    EXPECT_TRUE(applied_.empty());
    EXPECT_EQ(wal_applier_->getCurrentLSN(), LSN(0, 0));
    EXPECT_TRUE(wal_applier_->getSourceId().empty());
#endif
}

TEST_F(WalGrpcApplyTest, RejectsUnknownAndUnsupportedTypes) {
#if __has_include("shard_rpc.grpc.pb.h")
    for (const auto type : {
             themis::sharding::proto::WalEntryType::WAL_UNKNOWN,
             themis::sharding::proto::WalEntryType::WAL_BEGIN_TX,
             themis::sharding::proto::WalEntryType::WAL_COMMIT_INTENT,
             static_cast<themis::sharding::proto::WalEntryType>(10)}) {
        themis::sharding::proto::ApplyWalBatchRequest req;
        req.set_primary_id("primary-grpc");
    req.set_replica_id("replica-grpc");
        req.set_source_epoch(1);
        auto* entry = req.add_entries();
        entry->set_lsn("1/1");
        entry->set_type(type);
        entry->set_data_json(
            R"({"representation":"raw-kv-v1","key":"bad-type","value":1})");

        themis::sharding::proto::ApplyWalBatchResponse resp;
        grpc::ClientContext ctx;
        const auto status = stub_->ApplyWalBatch(&ctx, req, &resp);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INVALID_ARGUMENT)
            << static_cast<int>(type);
    }

    EXPECT_TRUE(applied_.empty());
    EXPECT_EQ(wal_applier_->getCurrentLSN(), LSN(0, 0));
#endif
}

TEST_F(
    WalGrpcApplyTest,
    RejectsUnsupportedRepresentationInRawAndCompressedEntries) {
#if __has_include("shard_rpc.grpc.pb.h")
    themis::sharding::proto::ApplyWalBatchRequest raw;
    raw.set_primary_id("primary-grpc");
    raw.set_replica_id("replica-grpc");
    raw.set_source_epoch(1);
    auto* raw_entry = raw.add_entries();
    raw_entry->set_lsn("1/1");
    raw_entry->set_type(
        themis::sharding::proto::WalEntryType::WAL_INSERT);
    raw_entry->set_data_json(
        R"({"representation":"graph-v1","key":"node","value":1})");

    themis::sharding::proto::ApplyWalBatchResponse raw_resp;
    grpc::ClientContext raw_ctx;
    EXPECT_EQ(
        stub_->ApplyWalBatch(&raw_ctx, raw, &raw_resp).error_code(),
        grpc::StatusCode::INVALID_ARGUMENT);

    const nlohmann::json compressed_entries = nlohmann::json::array({{
        {"lsn", "1/1"},
        {"type", 1},
        {"data", {
            {"key", "unrepresented"},
            {"value", 1},
        }},
    }});
    const auto compressed =
        themis::utils::zstd_compress(compressed_entries.dump());
    ASSERT_FALSE(compressed.empty());
    themis::sharding::proto::ApplyWalBatchRequest compressed_request;
    compressed_request.set_primary_id("primary-grpc");
    compressed_request.set_replica_id("replica-grpc");
    compressed_request.set_source_epoch(1);
    compressed_request.set_entries_compressed(
        compressed.data(), compressed.size());

    themis::sharding::proto::ApplyWalBatchResponse compressed_resp;
    grpc::ClientContext compressed_ctx;
    EXPECT_EQ(
        stub_->ApplyWalBatch(
            &compressed_ctx,
            compressed_request,
            &compressed_resp).error_code(),
        grpc::StatusCode::INVALID_ARGUMENT);
    EXPECT_TRUE(applied_.empty());
#endif
}

#if !__has_include("shard_rpc.grpc.pb.h")
TEST(WalGrpcServiceStubGuardTest, StubRefusesProductionModeByDefault) {
    EnvGuard production("THEMIS_PRODUCTION_MODE", "1");
    EnvUnsetGuard allow_stub("THEMIS_ALLOW_WAL_GRPC_STUB");

    EXPECT_THROW(
        (void)std::make_unique<themis::server::WalGrpcService>(nullptr),
        std::runtime_error
    );
}

TEST(WalGrpcServiceStubGuardTest, StubCanBeExplicitlyAllowed) {
    EnvGuard production("THEMIS_PRODUCTION_MODE", "1");
    EnvGuard allow_stub("THEMIS_ALLOW_WAL_GRPC_STUB", "1");

    auto service = std::make_unique<themis::server::WalGrpcService>(nullptr);
    ASSERT_NE(service, nullptr);
    EXPECT_EQ(service->service(), nullptr);
}
#endif

} // namespace
