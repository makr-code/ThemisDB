#include <gtest/gtest.h>

#include "api/themisdb_grpc_service.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <grpcpp/grpcpp.h>
#include "themisdb.grpc.pb.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

class RunningBatchWriteServer {
public:
    RunningBatchWriteServer(
        std::shared_ptr<themis::RocksDBWrapper> db,
        std::shared_ptr<themis::TransactionManager> transactions)
        : owner_(std::move(db), std::move(transactions)) {
        auto* service = static_cast<themis::api::ThemisDBService::Service*>(
            owner_.service());
        if (!service) {
            return;
        }

        grpc::ServerBuilder builder;
        builder.AddListeningPort("127.0.0.1:0",
                                 grpc::InsecureServerCredentials(),
                                 &port_);
        builder.RegisterService(service);
        server_ = builder.BuildAndStart();
        if (server_ && port_ > 0) {
            channel_ = grpc::CreateChannel(
                "127.0.0.1:" + std::to_string(port_),
                grpc::InsecureChannelCredentials());
            stub_ = themis::api::ThemisDBService::NewStub(channel_);
        }
    }

    ~RunningBatchWriteServer() {
        if (server_) {
            server_->Shutdown();
        }
    }

    [[nodiscard]] bool ready() const noexcept {
        return server_ && stub_;
    }

    [[nodiscard]] themis::api::ThemisDBService::Stub& stub() const {
        return *stub_;
    }

private:
    themis::api::ThemisDBGrpcService owner_;
    int port_{0};
    std::unique_ptr<grpc::Server> server_;
    std::shared_ptr<grpc::Channel> channel_;
    std::unique_ptr<themis::api::ThemisDBService::Stub> stub_;
};

class GrpcBatchTransactionTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = std::filesystem::temp_directory_path() /
            ("themis_grpc_batch_txn_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        ASSERT_TRUE(openStorage(true));
    }

    void TearDown() override {
        closeStorage();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    bool openStorage(bool create_unique_index) {
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_statistics = false;
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        if (!db_->open()) {
            ADD_FAILURE() << "Failed to open test RocksDB at " << db_path_;
            return false;
        }
        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*db_);
        transactions_ = std::make_shared<themis::TransactionManager>(
            *db_, *secondary_index_, *graph_index_, *vector_index_);
        if (create_unique_index) {
            const auto status =
                secondary_index_->createIndex("items", "email", true);
            if (!status.ok) {
                ADD_FAILURE() << status.message;
                return false;
            }
        }
        return true;
    }

    void closeStorage() {
        transactions_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
    }

    bool reopenStorage() {
        closeStorage();
        return openStorage(false);
    }

    static void addUpsert(themis::api::BatchWriteRequest& request,
                          const std::string& key,
                          const std::string& body) {
        auto* document = request.add_upserts();
        document->set_collection("items");
        document->set_key(key);
        document->set_body(body);
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> transactions_;
};

TEST_F(GrpcBatchTransactionTest,
       SuccessfulBatchCountsStagedItemsAndCommitPersistsEntityAndIndex) {
    const auto transaction_id = transactions_->beginTransaction("");
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "committed", R"({"email":"committed@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        EXPECT_EQ(response.upserted_count(), 1);
        EXPECT_EQ(response.deleted_count(), 0);
        EXPECT_FALSE(db_->get("entity:items:committed").has_value());
        EXPECT_FALSE(db_->get(
            themis::KeySchema::makeRelationalKey("items", "committed")).has_value());
    }

    const auto commit = transactions_->commitTransaction(transaction_id);
    ASSERT_TRUE(commit.ok) << commit.message;
    ASSERT_TRUE(reopenStorage());

    EXPECT_TRUE(db_->get("entity:items:committed").has_value());
    EXPECT_TRUE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "committed")).has_value());
    const auto [index_status, keys] = secondary_index_->scanKeysEqual(
        "items", "email", "committed@example.test");
    ASSERT_TRUE(index_status.ok) << index_status.message;
    EXPECT_EQ(keys, (std::vector<std::string>{"committed"}));
}

TEST_F(GrpcBatchTransactionTest,
       ExplicitRollbackLeavesNoBatchEntityOrIndexAfterReopen) {
    const auto transaction_id = transactions_->beginTransaction("");
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "rolled-back", R"({"email":"rollback@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        EXPECT_EQ(response.upserted_count(), 1);
    }

    EXPECT_EQ(transactions_->rollbackTransactionOutcome(transaction_id),
              themis::TransactionManager::RollbackOutcome::RolledBack);
    ASSERT_TRUE(reopenStorage());

    EXPECT_FALSE(db_->get("entity:items:rolled-back").has_value());
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "rolled-back")).has_value());
    const auto [index_status, keys] = secondary_index_->scanKeysEqual(
        "items", "email", "rollback@example.test");
    ASSERT_TRUE(index_status.ok) << index_status.message;
    EXPECT_TRUE(keys.empty());
}

TEST_F(GrpcBatchTransactionTest,
       InvalidDeleteRollsBackEarlierStagedUpserts) {
    const auto transaction_id = transactions_->beginTransaction("");
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "first", R"({"email":"first@example.test"})");
    request.add_deletes("invalid-delete-key");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        EXPECT_FALSE(response.success());
        EXPECT_EQ(response.upserted_count(), 0);
        EXPECT_EQ(response.deleted_count(), 0);
        EXPECT_NE(response.error().message().find("transaction aborted"),
                  std::string::npos);
    }

    EXPECT_FALSE(transactions_->commitTransaction(transaction_id).ok);
    ASSERT_TRUE(reopenStorage());

    EXPECT_FALSE(db_->get("entity:items:first").has_value());
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "first")).has_value());
    const auto [index_status, keys] = secondary_index_->scanKeysEqual(
        "items", "email", "first@example.test");
    ASSERT_TRUE(index_status.ok) << index_status.message;
    EXPECT_TRUE(keys.empty());
}

TEST_F(GrpcBatchTransactionTest,
       UniqueIndexConflictRollsBackWholeBatchAndBlocksLaterCommit) {
    themis::BaseEntity existing("reserved");
    existing.setField("email", "reserved@example.test");
    ASSERT_TRUE(db_->put("entity:items:reserved", existing.serialize()));
    ASSERT_TRUE(secondary_index_->put("items", existing).ok);

    const auto transaction_id = transactions_->beginTransaction("");
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "first", R"({"email":"first@example.test"})");
    addUpsert(request, "conflict", R"({"email":"reserved@example.test"})");
    addUpsert(request, "must-not-run", R"({"email":"later@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_FALSE(response.success());
        EXPECT_EQ(response.upserted_count(), 0);
        EXPECT_EQ(response.deleted_count(), 0);
        EXPECT_NE(response.error().message().find("rolled back"),
                  std::string::npos);
    }

    const auto commit = transactions_->commitTransaction(transaction_id);
    EXPECT_FALSE(commit.ok);
    ASSERT_TRUE(reopenStorage());

    EXPECT_FALSE(db_->get("entity:items:first").has_value());
    EXPECT_FALSE(db_->get("entity:items:conflict").has_value());
    EXPECT_FALSE(db_->get("entity:items:must-not-run").has_value());
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "first")).has_value());
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "conflict")).has_value());
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeRelationalKey("items", "must-not-run")).has_value());
    EXPECT_TRUE(db_->get("entity:items:reserved").has_value());

    const auto [first_status, first_keys] = secondary_index_->scanKeysEqual(
        "items", "email", "first@example.test");
    ASSERT_TRUE(first_status.ok) << first_status.message;
    EXPECT_TRUE(first_keys.empty());

    const auto [conflict_status, conflict_keys] = secondary_index_->scanKeysEqual(
        "items", "email", "reserved@example.test");
    ASSERT_TRUE(conflict_status.ok) << conflict_status.message;
    EXPECT_EQ(conflict_keys, (std::vector<std::string>{"reserved"}));
}

} // namespace
