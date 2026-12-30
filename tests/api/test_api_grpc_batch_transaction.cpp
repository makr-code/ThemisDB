#include <gtest/gtest.h>

#include "api/themisdb_grpc_service.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "server/auth_middleware.h"
#include "cdc/changefeed.h"
#include "cdc/outbox.h"

#include <grpcpp/grpcpp.h>
#include <rocksdb/env.h>
#include "themisdb.grpc.pb.h"

#include <atomic>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kEntityTenant = "tenant-a";

std::string canonicalEntityKey(std::string_view key) {
    return themis::KeySchema::makeRelationalKey(
        std::string("tenant:") + std::string(kEntityTenant) + ":items", key);
}

class GrpcTransactionReadFailureFile final
    : public rocksdb::RandomAccessFile {
public:
    GrpcTransactionReadFailureFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        const std::atomic<bool>& enabled)
        : delegate_(std::move(delegate)), enabled_(enabled) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        if (enabled_.load(std::memory_order_acquire)) {
            return rocksdb::Status::IOError(
                "injected grpc transaction read failure");
        }
        return delegate_->Read(offset, bytes, result, scratch);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    const std::atomic<bool>& enabled_;
};

class GrpcTransactionReadFailureEnv final : public rocksdb::EnvWrapper {
public:
    GrpcTransactionReadFailureEnv()
        : rocksdb::EnvWrapper(rocksdb::Env::Default()) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (status.ok() &&
            std::filesystem::path(file_name).extension() == ".sst") {
            *result = std::make_unique<GrpcTransactionReadFailureFile>(
                std::move(*result), enabled_);
        }
        return status;
    }

    void enable() noexcept {
        enabled_.store(true, std::memory_order_release);
    }

private:
    std::atomic<bool> enabled_{false};
};

class RunningBatchWriteServer {
public:
    RunningBatchWriteServer(
        std::shared_ptr<themis::RocksDBWrapper> db,
        std::shared_ptr<themis::TransactionManager> transactions,
        std::shared_ptr<themis::AuthMiddleware> auth = configuredAuth())
        : owner_(std::move(db), std::move(transactions), nullptr, nullptr,
                 std::move(auth), nullptr, std::string(kEntityTenant)) {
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

    static std::shared_ptr<themis::AuthMiddleware> configuredAuth() {
        auto auth = std::make_shared<themis::AuthMiddleware>();
        auth->addToken({"test-writer", "writer", std::string(kEntityTenant),
                        {"data:read", "data:write"}});
        auth->addToken({"test-reader", "reader", std::string(kEntityTenant),
                        {"data:read"}});
        auth->addToken({"test-tenant-writer", "writer", "other", {"data:read", "data:write"}});
        return auth;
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
        db_path_ = std::filesystem::current_path() /
            ("themis_grpc_batch_txn_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        ASSERT_TRUE(openStorage(true));
    }

    void TearDown() override {
        closeStorage();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    bool openStorage(bool create_unique_index, rocksdb::Env* environment = nullptr) {
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_statistics = false;
        config.env = environment;
        config.block_cache_size_mb = 1;
        config.memtable_size_mb = 8;
        config.enable_blobdb = false;
        config.enable_blob_streaming = false;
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
            EXPECT_TRUE(db_->close());
            db_.reset();
        }
    }

    bool reopenStorage() {
        closeStorage();
        return openStorage(false);
    }

    [[nodiscard]] std::optional<std::vector<uint8_t>> read(std::string_view key) {
        auto result = db_->get(key);
        EXPECT_TRUE(result) << (result ? "" : result.error().message());
        return result ? std::move(result.value()) : std::nullopt;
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
    std::unique_ptr<GrpcTransactionReadFailureEnv> read_failure_environment_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> transactions_;
};

TEST_F(GrpcBatchTransactionTest, DocumentCallsDenyAnonymousSpoofedAndReadOnlyWrites) {
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    const auto id = transactions_->beginTransaction(kEntityTenant);
    for (const auto& credential : {"", "Bearer unknown", "Bearer test-reader",
                                  "Bearer test-tenant-writer"}) {
        const auto expected = std::string(credential).empty() ||
                              std::string(credential) == "Bearer unknown"
            ? grpc::StatusCode::UNAUTHENTICATED : grpc::StatusCode::PERMISSION_DENIED;
        auto metadata = [&](grpc::ClientContext& context) {
            context.AddMetadata("x-user-id", "writer");
            context.AddMetadata("x-tenant-id", "");
            context.AddMetadata("x-scopes", "data:write");
            if (*credential) context.AddMetadata("authorization", credential);
        };
        themis::api::CreateDocumentRequest create;
        create.set_transaction_id(std::to_string(id));
        create.mutable_document()->set_collection("items");
        create.mutable_document()->set_key("denied");
        create.mutable_document()->set_body(R"({"email":"denied@example.test"})");
        grpc::ClientContext create_context;
        metadata(create_context);
        themis::api::CreateDocumentResponse create_response;
        EXPECT_EQ(server.stub().CreateDocument(&create_context, create, &create_response).error_code(), expected);

        themis::api::UpdateDocumentRequest update;
        update.set_transaction_id(std::to_string(id));
        *update.mutable_document() = create.document();
        update.set_create_if_missing(true);
        grpc::ClientContext update_context;
        metadata(update_context);
        themis::api::UpdateDocumentResponse update_response;
        EXPECT_EQ(server.stub().UpdateDocument(&update_context, update, &update_response).error_code(), expected);

        themis::api::DeleteDocumentRequest erase;
        erase.set_transaction_id(std::to_string(id));
        erase.set_collection("items");
        erase.set_key("denied");
        grpc::ClientContext erase_context;
        metadata(erase_context);
        themis::api::DeleteDocumentResponse erase_response;
        EXPECT_EQ(server.stub().DeleteDocument(&erase_context, erase, &erase_response).error_code(), expected);

        themis::api::BatchWriteRequest batch;
        batch.set_transaction_id(std::to_string(id));
        addUpsert(batch, "denied", R"({"email":"denied@example.test"})");
        grpc::ClientContext batch_context;
        metadata(batch_context);
        themis::api::BatchWriteResponse batch_response;
        EXPECT_EQ(server.stub().BatchWrite(&batch_context, batch, &batch_response).error_code(), expected);
    }
    ASSERT_TRUE(transactions_->commitTransaction(id).ok);
    EXPECT_FALSE(read(canonicalEntityKey("denied")));
    const auto [status, keys] = secondary_index_->scanKeysEqual("items", "email", "denied@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_TRUE(keys.empty());
}

TEST_F(GrpcBatchTransactionTest, MissingValidatorAndDuplicateCredentialsFailClosed) {
    {
        RunningBatchWriteServer server(db_, transactions_, nullptr);
        ASSERT_TRUE(server.ready());
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::BatchWriteRequest request;
        addUpsert(request, "denied", "{}");
        themis::api::BatchWriteResponse response;
        EXPECT_EQ(server.stub().BatchWrite(&context, request, &response).error_code(),
                  grpc::StatusCode::UNAUTHENTICATED);
    }
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    grpc::ClientContext context;
    context.AddMetadata("authorization", "Bearer test-reader");
    context.AddMetadata("authorization", "Bearer test-writer");
    themis::api::BatchWriteRequest request;
    addUpsert(request, "denied", "{}");
    themis::api::BatchWriteResponse response;
    EXPECT_EQ(server.stub().BatchWrite(&context, request, &response).error_code(),
              grpc::StatusCode::UNAUTHENTICATED);
    EXPECT_FALSE(read(canonicalEntityKey("denied")));
}

TEST_F(GrpcBatchTransactionTest, AnonymousDocumentReadsCannotUseSpoofedIdentity) {
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    themis::api::GetDocumentRequest request;
    request.set_collection("items");
    request.set_key("missing");
    grpc::ClientContext context;
    context.AddMetadata("x-user-id", "writer");
    context.AddMetadata("x-scopes", "data:read");
    themis::api::GetDocumentResponse response;
    EXPECT_EQ(server.stub().GetDocument(&context, request, &response).error_code(),
              grpc::StatusCode::UNAUTHENTICATED);
    themis::api::BatchReadRequest batch;
    batch.set_collection("items");
    batch.add_keys("missing");
    grpc::ClientContext batch_context;
    batch_context.AddMetadata("x-user-id", "writer");
    themis::api::BatchReadResponse batch_response;
    EXPECT_EQ(server.stub().BatchRead(&batch_context, batch, &batch_response).error_code(),
              grpc::StatusCode::UNAUTHENTICATED);
}

TEST_F(GrpcBatchTransactionTest,
       TransactionalReadsDistinguishAbsenceAndPreserveTypedErrors) {
    ASSERT_TRUE(db_->put(
        canonicalEntityKey("corrupt"), "not-a-serialized-entity"));
    const auto id = transactions_->beginTransaction(kEntityTenant);
    const auto get_transaction = transactions_->getTransaction(id);
    ASSERT_NE(get_transaction, nullptr);
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());

    themis::api::GetDocumentRequest missing;
    missing.set_transaction_id(std::to_string(id));
    missing.set_collection("items");
    missing.set_key("missing");
    grpc::ClientContext missing_context;
    missing_context.AddMetadata("authorization", "Bearer test-reader");
    themis::api::GetDocumentResponse missing_response;
    std::cerr << "grpc-debug: before missing GetDocument\n";
    const auto missing_status =
        server.stub().GetDocument(
            &missing_context, missing, &missing_response);
    std::cerr << "grpc-debug: after missing GetDocument status="
              << missing_status.error_code() << "\n";
    ASSERT_TRUE(missing_status.ok()) << missing_status.error_message();
    EXPECT_FALSE(missing_response.success());
    EXPECT_EQ(missing_response.error().code(), 404);

    themis::api::GetDocumentRequest corrupt = missing;
    corrupt.set_key("corrupt");
    grpc::ClientContext corrupt_context;
    corrupt_context.AddMetadata("authorization", "Bearer test-reader");
    themis::api::GetDocumentResponse corrupt_response;
    std::cerr << "grpc-debug: before corrupt GetDocument\n";
    const auto corrupt_status =
        server.stub().GetDocument(
            &corrupt_context, corrupt, &corrupt_response);
    std::cerr << "grpc-debug: after corrupt GetDocument status="
              << corrupt_status.error_code() << "\n";
    EXPECT_EQ(corrupt_status.error_code(), grpc::StatusCode::INTERNAL);
    EXPECT_NE(corrupt_status.error_message().find("corrupt"),
              std::string::npos);
    EXPECT_TRUE(get_transaction->isFinished());

    const auto batch_id = transactions_->beginTransaction(kEntityTenant);
    const auto batch_transaction =
        transactions_->getTransaction(batch_id);
    ASSERT_NE(batch_transaction, nullptr);
    themis::api::BatchReadRequest batch;
    batch.set_transaction_id(std::to_string(batch_id));
    batch.set_collection("items");
    batch.add_keys("missing");
    batch.add_keys("corrupt");
    grpc::ClientContext batch_context;
    batch_context.AddMetadata("authorization", "Bearer test-reader");
    themis::api::BatchReadResponse batch_response;
    const auto batch_status =
        server.stub().BatchRead(&batch_context, batch, &batch_response);
    EXPECT_EQ(batch_status.error_code(), grpc::StatusCode::INTERNAL);
    EXPECT_TRUE(batch_response.documents().empty());
    EXPECT_TRUE(batch_response.missing_keys().empty());
    EXPECT_TRUE(batch_transaction->isFinished());

    const auto invalid_id = transactions_->beginTransaction(kEntityTenant);
    const auto invalid_transaction =
        transactions_->getTransaction(invalid_id);
    ASSERT_NE(invalid_transaction, nullptr);
    themis::api::GetDocumentRequest invalid = missing;
    invalid.set_transaction_id(std::to_string(invalid_id));
    invalid.set_collection("items:invalid");
    grpc::ClientContext invalid_context;
    invalid_context.AddMetadata("authorization", "Bearer test-reader");
    themis::api::GetDocumentResponse invalid_response;
    EXPECT_EQ(
        server.stub().GetDocument(
            &invalid_context, invalid, &invalid_response).error_code(),
        grpc::StatusCode::INVALID_ARGUMENT);

    EXPECT_TRUE(invalid_transaction->isFinished());
}

TEST_F(GrpcBatchTransactionTest,
       VersionReadFailuresPreserveGrpcStatusAndRollbackExternalTransactions) {
    closeStorage();

    read_failure_environment_ =
        std::make_unique<GrpcTransactionReadFailureEnv>();
    ASSERT_TRUE(openStorage(false, read_failure_environment_.get()));
    const auto ids = std::array{
        transactions_->beginTransaction(kEntityTenant),
        transactions_->beginTransaction(kEntityTenant),
        transactions_->beginTransaction(kEntityTenant),
        transactions_->beginTransaction(kEntityTenant),
        transactions_->beginTransaction(kEntityTenant)};
    std::array<std::shared_ptr<themis::TransactionManager::Transaction>, 5>
        external_transactions;
    for (std::size_t index = 0; index < ids.size(); ++index) {
        external_transactions[index] = transactions_->getTransaction(ids[index]);
        ASSERT_NE(external_transactions[index], nullptr);
    }

    const auto writer_id = transactions_->beginTransaction(kEntityTenant);
    auto writer = transactions_->getTransaction(writer_id);
    ASSERT_NE(writer, nullptr);
    themis::BaseEntity entity("fault-existing");
    entity.setField("payload", std::string(2 * 1024 * 1024, 'x'));
    ASSERT_TRUE(writer->putEntity("items", entity).ok);
    ASSERT_TRUE(transactions_->commitTransaction(writer_id).ok);
    db_->flush();

    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    read_failure_environment_->enable();

    auto expect_unavailable_and_rolled_back =
        [&](std::size_t index, grpc::Status status) {
            EXPECT_EQ(status.error_code(), grpc::StatusCode::UNAVAILABLE)
                << status.error_message();
            EXPECT_NE(status.error_message().find(
                          "injected grpc transaction read failure"),
                      std::string::npos);
            EXPECT_TRUE(external_transactions[index]->isFinished());
        };

    grpc::ClientContext create_context;
    create_context.AddMetadata("authorization", "Bearer test-writer");
    themis::api::CreateDocumentRequest create;
    create.set_transaction_id(std::to_string(ids[0]));
    create.mutable_document()->set_collection("items");
    create.mutable_document()->set_key("fault-existing");
    create.mutable_document()->set_body("{}");
    themis::api::CreateDocumentResponse create_response;
    expect_unavailable_and_rolled_back(
        0, server.stub().CreateDocument(
               &create_context, create, &create_response));

    grpc::ClientContext update_context;
    update_context.AddMetadata("authorization", "Bearer test-writer");
    themis::api::UpdateDocumentRequest update;
    update.set_transaction_id(std::to_string(ids[1]));
    update.mutable_document()->set_collection("items");
    update.mutable_document()->set_key("fault-existing");
    update.mutable_document()->set_body("{}");
    themis::api::UpdateDocumentResponse update_response;
    expect_unavailable_and_rolled_back(
        1, server.stub().UpdateDocument(
               &update_context, update, &update_response));

    grpc::ClientContext delete_context;
    delete_context.AddMetadata("authorization", "Bearer test-writer");
    themis::api::DeleteDocumentRequest erase;
    erase.set_transaction_id(std::to_string(ids[2]));
    erase.set_collection("items");
    erase.set_key("fault-existing");
    themis::api::DeleteDocumentResponse erase_response;
    expect_unavailable_and_rolled_back(
        2, server.stub().DeleteDocument(
               &delete_context, erase, &erase_response));

    grpc::ClientContext batch_write_context;
    batch_write_context.AddMetadata("authorization", "Bearer test-writer");
    themis::api::BatchWriteRequest batch_write;
    batch_write.set_transaction_id(std::to_string(ids[3]));
    addUpsert(batch_write, "fault-existing", "{}");
    themis::api::BatchWriteResponse batch_write_response;
    expect_unavailable_and_rolled_back(
        3, server.stub().BatchWrite(
               &batch_write_context, batch_write, &batch_write_response));

    grpc::ClientContext batch_read_context;
    batch_read_context.AddMetadata("authorization", "Bearer test-reader");
    themis::api::BatchReadRequest batch_read;
    batch_read.set_transaction_id(std::to_string(ids[4]));
    batch_read.set_collection("items");
    batch_read.add_keys("fault-existing");
    themis::api::BatchReadResponse batch_read_response;
    expect_unavailable_and_rolled_back(
        4, server.stub().BatchRead(
               &batch_read_context, batch_read, &batch_read_response));
}

TEST_F(GrpcBatchTransactionTest, VerifiedTenantAutocommitCannotWriteGlobalNamespace) {
    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());
        themis::api::CreateDocumentRequest request;
        request.mutable_document()->set_collection("items");
        request.mutable_document()->set_key("tenant-owned");
        request.mutable_document()->set_body("{}");
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-tenant-writer");
        context.AddMetadata("x-tenant-id", "forged");
        themis::api::CreateDocumentResponse response;
        ASSERT_TRUE(server.stub().CreateDocument(&context, request, &response).ok());
        ASSERT_TRUE(response.success());
    }
    ASSERT_TRUE(reopenStorage());
    EXPECT_FALSE(read(themis::KeySchema::makeRelationalKey(
        "tenant:other:items", "tenant-owned"))
                       .has_value());
    const auto id = transactions_->beginTransaction("other");
    const auto txn = transactions_->getTransaction(id);
    ASSERT_TRUE(txn);
    EXPECT_TRUE(txn->readEntityJson("items", "tenant-owned"));
    (void)transactions_->rollbackTransactionOutcome(id);
}

TEST_F(GrpcBatchTransactionTest, AuthorizedAutocommitUsesSharedOCCAndRejectsStaleDelete) {
    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());
        themis::api::CreateDocumentRequest create;
        create.mutable_document()->set_collection("items");
        create.mutable_document()->set_key("versioned");
        create.mutable_document()->set_body(R"({"email":"one@example.test"})");
        grpc::ClientContext create_context;
        create_context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::CreateDocumentResponse created;
        ASSERT_TRUE(server.stub().CreateDocument(&create_context, create, &created).ok());
        ASSERT_TRUE(created.success());
        ASSERT_GT(created.version(), 0);

        themis::api::UpdateDocumentRequest update;
        *update.mutable_document() = create.document();
        update.mutable_document()->set_version(created.version());
        update.mutable_document()->set_body(R"({"email":"two@example.test"})");
        grpc::ClientContext update_context;
        update_context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::UpdateDocumentResponse updated;
        ASSERT_TRUE(server.stub().UpdateDocument(&update_context, update, &updated).ok());
        ASSERT_TRUE(updated.success());
        EXPECT_GT(updated.version(), created.version());

        grpc::ClientContext stale_context;
        stale_context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::UpdateDocumentResponse stale;
        EXPECT_EQ(server.stub().UpdateDocument(&stale_context, update, &stale).error_code(),
                  grpc::StatusCode::ABORTED);

        themis::api::DeleteDocumentRequest erase;
        erase.set_collection("items");
        erase.set_key("versioned");
        erase.set_expected_version(created.version());
        grpc::ClientContext stale_delete_context;
        stale_delete_context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::DeleteDocumentResponse stale_delete;
        EXPECT_EQ(server.stub().DeleteDocument(&stale_delete_context, erase, &stale_delete).error_code(),
                  grpc::StatusCode::ABORTED);
        EXPECT_FALSE(read(canonicalEntityKey("versioned")));
        ASSERT_TRUE(read(themis::KeySchema::makeRelationalKey(
            "items", "versioned")));

        erase.set_expected_version(updated.version());
        grpc::ClientContext delete_context;
        delete_context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::DeleteDocumentResponse deleted;
        const auto delete_status =
            server.stub().DeleteDocument(&delete_context, erase, &deleted);
        ASSERT_TRUE(delete_status.ok()) << delete_status.error_message();
        ASSERT_TRUE(deleted.success());
    }
    ASSERT_TRUE(reopenStorage());
    EXPECT_FALSE(read(canonicalEntityKey("versioned")));
    EXPECT_FALSE(read(themis::KeySchema::makeRelationalKey("items", "versioned")));
    const auto [status, keys] = secondary_index_->scanKeysEqual("items", "email", "two@example.test");
    ASSERT_TRUE(status.ok);
    EXPECT_TRUE(keys.empty());
}

TEST_F(GrpcBatchTransactionTest,
       SuccessfulBatchCountsStagedItemsAndCommitPersistsEntityAndIndex) {
    const auto transaction_id =
        transactions_->beginTransaction(kEntityTenant);
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "committed", R"({"email":"committed@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        EXPECT_EQ(response.upserted_count(), 1);
        EXPECT_EQ(response.deleted_count(), 0);
        EXPECT_FALSE(read(canonicalEntityKey("committed")).has_value());
        EXPECT_FALSE(read(
            themis::KeySchema::makeRelationalKey("items", "committed")).has_value());
    }

    const auto commit = transactions_->commitTransaction(transaction_id);
    ASSERT_TRUE(commit.ok) << commit.message;
    ASSERT_TRUE(reopenStorage());

    EXPECT_FALSE(read(canonicalEntityKey("committed")).has_value());
    EXPECT_TRUE(read(
        themis::KeySchema::makeRelationalKey("items", "committed")).has_value());
    const auto [index_status, keys] = secondary_index_->scanKeysEqual(
        "items", "email", "committed@example.test");
    ASSERT_TRUE(index_status.ok) << index_status.message;
    EXPECT_EQ(keys, (std::vector<std::string>{"committed"}));

    themis::Changefeed changefeed(db_->getDB(), nullptr);
    themis::cdc::OutboxRelay relay(
        db_->getDB(), nullptr, changefeed);
    EXPECT_EQ(relay.relayOnce(), 1u);
    EXPECT_EQ(relay.totalRelayed(), 1u);

    themis::Changefeed::ListOptions event_options;
    event_options.key_prefix = "committed";
    const auto events = changefeed.listEvents(event_options);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().key, "committed");
    EXPECT_EQ(events.front().type, themis::Changefeed::ChangeEventType::EVENT_PUT);
    EXPECT_EQ(events.front().metadata.value("collection", std::string{}),
              "items");

    const auto pending = relay.listRecords(themis::cdc::OutboxState::PENDING);
    EXPECT_TRUE(pending.empty());
    const auto published =
        relay.listRecords(themis::cdc::OutboxState::PUBLISHED);
    ASSERT_EQ(published.size(), 1u);
    EXPECT_EQ(published.front().key, "committed");
}

TEST_F(GrpcBatchTransactionTest,
       ExplicitRollbackLeavesNoBatchEntityOrIndexAfterReopen) {
    const auto transaction_id =
        transactions_->beginTransaction(kEntityTenant);
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "rolled-back", R"({"email":"rollback@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-writer");
        themis::api::BatchWriteResponse response;
        const auto status = server.stub().BatchWrite(&context, request, &response);

        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success()) << response.error().message();
        EXPECT_EQ(response.upserted_count(), 1);
    }

    EXPECT_EQ(transactions_->rollbackTransactionOutcome(transaction_id),
              themis::TransactionManager::RollbackOutcome::RolledBack);
    ASSERT_TRUE(reopenStorage());

    EXPECT_FALSE(read(canonicalEntityKey("rolled-back")).has_value());
    EXPECT_FALSE(read(
        themis::KeySchema::makeRelationalKey("items", "rolled-back")).has_value());
    const auto [index_status, keys] = secondary_index_->scanKeysEqual(
        "items", "email", "rollback@example.test");
    ASSERT_TRUE(index_status.ok) << index_status.message;
    EXPECT_TRUE(keys.empty());

    themis::Changefeed changefeed(db_->getDB(), nullptr);
    themis::cdc::OutboxRelay relay(db_->getDB(), nullptr, changefeed);
    EXPECT_EQ(relay.relayOnce(), 0u);
    EXPECT_TRUE(relay.listAllRecords().empty());
}

TEST_F(GrpcBatchTransactionTest,
       InvalidDeleteRollsBackEarlierStagedUpserts) {
    const auto transaction_id =
        transactions_->beginTransaction(kEntityTenant);
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "first", R"({"email":"first@example.test"})");
    request.add_deletes("invalid-delete-key");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-writer");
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

    EXPECT_FALSE(read(canonicalEntityKey("first")).has_value());
    EXPECT_FALSE(read(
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
    existing.setField("tenant_id", std::string(kEntityTenant));
    ASSERT_TRUE(db_->put(canonicalEntityKey("reserved"), existing.serialize()));
    ASSERT_TRUE(secondary_index_->put("items", existing).ok);

    const auto transaction_id =
        transactions_->beginTransaction(kEntityTenant);
    themis::api::BatchWriteRequest request;
    request.set_transaction_id(std::to_string(transaction_id));
    addUpsert(request, "first", R"({"email":"first@example.test"})");
    addUpsert(request, "conflict", R"({"email":"reserved@example.test"})");
    addUpsert(request, "must-not-run", R"({"email":"later@example.test"})");

    {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());

        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-writer");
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

    EXPECT_FALSE(read(canonicalEntityKey("first")).has_value());
    EXPECT_FALSE(read(canonicalEntityKey("conflict")).has_value());
    EXPECT_FALSE(read(canonicalEntityKey("must-not-run")).has_value());
    EXPECT_FALSE(read(
        themis::KeySchema::makeRelationalKey("items", "first")).has_value());
    EXPECT_FALSE(read(
        themis::KeySchema::makeRelationalKey("items", "conflict")).has_value());
    EXPECT_FALSE(read(
        themis::KeySchema::makeRelationalKey("items", "must-not-run")).has_value());
    EXPECT_TRUE(read(canonicalEntityKey("reserved")).has_value());

    const auto [first_status, first_keys] = secondary_index_->scanKeysEqual(
        "items", "email", "first@example.test");
    ASSERT_TRUE(first_status.ok) << first_status.message;
    EXPECT_TRUE(first_keys.empty());

    const auto [conflict_status, conflict_keys] = secondary_index_->scanKeysEqual(
        "items", "email", "reserved@example.test");
    ASSERT_TRUE(conflict_status.ok) << conflict_status.message;
    EXPECT_EQ(conflict_keys, (std::vector<std::string>{"reserved"}));
}

TEST_F(GrpcBatchTransactionTest, CanonicalTenantReadsIgnoreLegacyKeysAfterReopen) {
    themis::BaseEntity canonical("canonical");
    canonical.setField("tenant_id", std::string(kEntityTenant));
    canonical.setField("source", "canonical");
    ASSERT_TRUE(db_->put(
        canonicalEntityKey("canonical"), canonical.serialize()));
    ASSERT_TRUE(db_->put(
        "items/canonical",
        R"({"tenant_id":"tenant-a","source":"legacy-direct"})"));
    ASSERT_TRUE(db_->put(
        "entity:items:canonical",
        std::string("{invalid legacy json")));

    const auto verify = [&]() {
        RunningBatchWriteServer server(db_, transactions_);
        ASSERT_TRUE(server.ready());
        const std::vector<std::pair<std::string, std::string>> expected{
            {"canonical", canonical.toJson()},
        };
        for (const auto& [key, body] : expected) {
            grpc::ClientContext context;
            context.AddMetadata("authorization", "Bearer test-reader");
            themis::api::GetDocumentRequest request;
            request.set_collection("items");
            request.set_key(key);
            themis::api::GetDocumentResponse response;
            const auto status = server.stub().GetDocument(&context, request, &response);
            ASSERT_TRUE(status.ok()) << status.error_message();
            ASSERT_TRUE(response.success()) << response.error().message();
            EXPECT_EQ(response.document().body(), body);
        }
        {
            grpc::ClientContext context;
            context.AddMetadata("authorization", "Bearer test-reader");
            themis::api::GetDocumentRequest request;
            request.set_collection("items");
            request.set_key("missing");
            themis::api::GetDocumentResponse response;
            const auto status = server.stub().GetDocument(&context, request, &response);
            ASSERT_TRUE(status.ok()) << status.error_message();
            EXPECT_FALSE(response.success());
            EXPECT_EQ(response.error().code(), 404);
        }
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-reader");
        themis::api::BatchReadRequest request;
        request.set_collection("items");
        for (const auto& [key, body] : expected) {
            request.add_keys(key);
        }
        request.add_keys("missing");
        themis::api::BatchReadResponse response;
        const auto status = server.stub().BatchRead(&context, request, &response);
        ASSERT_TRUE(status.ok()) << status.error_message();
        ASSERT_TRUE(response.success());
        ASSERT_EQ(response.documents_size(), expected.size());
        for (int i = 0; i < response.documents_size(); ++i) {
            EXPECT_EQ(response.documents(i).key(), expected[i].first);
            EXPECT_EQ(response.documents(i).body(), expected[i].second);
        }
        ASSERT_EQ(response.missing_keys_size(), 1);
        EXPECT_EQ(response.missing_keys(0), "missing");
    };

    verify();
    ASSERT_TRUE(reopenStorage());
    verify();
}

TEST_F(GrpcBatchTransactionTest, CorruptEntityFailsBothReadRpcs) {
    themis::BaseEntity good("good");
    good.setField("tenant_id", std::string(kEntityTenant));
    good.setField("ok", true);
    ASSERT_TRUE(db_->put(canonicalEntityKey("good"), good.serialize()));
    ASSERT_TRUE(db_->put(
        canonicalEntityKey("corrupt"), std::string("{invalid json")));
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-reader");
        themis::api::GetDocumentRequest request;
        request.set_collection("items");
        request.set_key("corrupt");
        themis::api::GetDocumentResponse response;
        const auto status = server.stub().GetDocument(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INTERNAL);
        EXPECT_NE(status.error_message().find("entity deserialization failed"), std::string::npos);
    }
    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-reader");
        themis::api::BatchReadRequest request;
        request.set_collection("items");
        request.add_keys("good");
        request.add_keys("missing");
        request.add_keys("corrupt");
        themis::api::BatchReadResponse response;
        const auto status = server.stub().BatchRead(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INTERNAL);
        EXPECT_NE(status.error_message().find("entity deserialization failed"), std::string::npos);
        EXPECT_EQ(response.documents_size(), 0);
        EXPECT_EQ(response.missing_keys_size(), 0);
    }
}

TEST_F(GrpcBatchTransactionTest, ClosedStorageFailsBothReadRpcs) {
    ASSERT_TRUE(db_->put(
        canonicalEntityKey("present"), std::string("{invalid json")));
    RunningBatchWriteServer server(db_, transactions_);
    ASSERT_TRUE(server.ready());
    db_->close();
    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-reader");
        themis::api::GetDocumentRequest request;
        request.set_collection("items");
        request.set_key("present");
        themis::api::GetDocumentResponse response;
        const auto status = server.stub().GetDocument(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INTERNAL);
        EXPECT_NE(status.error_message().find("storage read failed"), std::string::npos);
    }
    {
        grpc::ClientContext context;
        context.AddMetadata("authorization", "Bearer test-reader");
        themis::api::BatchReadRequest request;
        request.set_collection("items");
        request.add_keys("present");
        themis::api::BatchReadResponse response;
        const auto status = server.stub().BatchRead(&context, request, &response);
        EXPECT_EQ(status.error_code(), grpc::StatusCode::INTERNAL);
        EXPECT_NE(status.error_message().find("storage read failed"), std::string::npos);
    }
}

} // namespace
