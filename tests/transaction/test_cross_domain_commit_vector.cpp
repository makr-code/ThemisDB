#include <gtest/gtest.h>

#include "index/detail/vector_ownership_schema.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace themis;

VectorGenerationContract generationContract() {
    VectorGenerationContract contract;
    contract.embedding_model_id = "cross-domain-model";
    contract.embedding_model_hash = "sha256-cross-domain-model";
    contract.embedding_dim = 3;
    contract.chunking_profile_id = "cross-domain-profile";
    contract.chunking_profile_hash = "sha256-cross-domain-profile";
    contract.index_schema_version = "2.0";
#ifdef THEMIS_HNSW_ENABLED
    contract.ann_backend = "hnsw";
#else
    contract.ann_backend = "brute-force";
#endif
    return contract;
}

BaseEntity ownedVector(
    std::string pk, const std::vector<float>& vector,
    std::string tenant = "tenant-a",
    std::string collection = "documents") {
    BaseEntity entity(std::move(pk));
    entity.setField("embedding", vector);
    index::detail::VectorOwnership ownership;
    ownership.tenant_id = std::move(tenant);
    ownership.collection = std::move(collection);
    ownership.logical_pk = entity.getPrimaryKey();
    const auto encoded = index::detail::encodeVectorOwnership(ownership);
    EXPECT_TRUE(encoded.has_value());
    if (encoded) entity.setField("vector_ownership", *encoded);
    return entity;
}

class CrossDomainCommitVectorTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-cross-domain-vector-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
        reopen();
    }

    void TearDown() override {
        close();
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    void close() {
        manager_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            (void)db_->close();
            db_.reset();
        }
    }

    void reopen() {
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_ = std::make_unique<GraphIndexManager>(*db_);
        vector_ = std::make_unique<VectorIndexManager>(*db_);
        const VectorNamespaceIdentity scope{"tenant-a", "documents"};
        ASSERT_TRUE(vector_->initScoped(
            scope, "documents", 3, VectorIndexManager::Metric::L2,
            16, 100, 64, "", generationContract()).ok);
        manager_ = std::make_shared<TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
    }

    std::pair<VectorIndexManager::Status,
              std::vector<VectorIndexManager::Result>>
    search() {
        return vector_->searchKnn({1.0F, 0.0F, 0.0F}, 4);
    }

    std::filesystem::path path_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_;
    std::unique_ptr<GraphIndexManager> graph_;
    std::unique_ptr<VectorIndexManager> vector_;
    std::shared_ptr<TransactionManager> manager_;
};

TEST_F(CrossDomainCommitVectorTest, CommitPublishesOneAtomicCrossDomainSlice) {
    ASSERT_TRUE(secondary_->createIndex("users", "email").ok);
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);

    BaseEntity entity("user-1");
    entity.setField("email", std::string("user@example.test"));
    ASSERT_TRUE(transaction->putEntity("users", entity).ok);

    BaseEntity nodeA("node-a");
    BaseEntity nodeB("node-b");
    ASSERT_TRUE(transaction->putNode(nodeA).ok);
    ASSERT_TRUE(transaction->putNode(nodeB).ok);
    BaseEntity edge("edge-1");
    edge.setField("id", std::string("edge-1"));
    edge.setField("_from", std::string("node-a"));
    edge.setField("_to", std::string("node-b"));
    ASSERT_TRUE(transaction->addEdge(edge).ok);

    ASSERT_TRUE(transaction->addVector(
        ownedVector("vector-1", {1.0F, 0.0F, 0.0F})).ok);
    EXPECT_TRUE(search().second.empty());

    ASSERT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_EQ(search().second.size(), 1U);
    std::vector<std::string> indexed;
    const auto indexScan = db_->scanPrefix(
        "idx:tenant:tenant-a:users:email:",
        [&indexed](std::string_view, std::string_view value) {
            indexed.emplace_back(value);
            return true;
        });
    ASSERT_TRUE(indexScan);
    EXPECT_EQ(indexed, (std::vector<std::string>{"user-1"}));
    EXPECT_TRUE(graph_->readNodeDocument("node-a").has_value());
    EXPECT_TRUE(graph_->readEdgeDocument("edge-1").has_value());

    close();
    reopen();
    const auto restored = search();
    ASSERT_TRUE(restored.first.ok);
    ASSERT_EQ(restored.second.size(), 1U);
    EXPECT_EQ(restored.second.front().pk, "vector-1");
}

TEST_F(CrossDomainCommitVectorTest, RollbackLeavesStorageAndCacheUnchanged) {
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->addVector(
        ownedVector("rolled-back", {1.0F, 0.0F, 0.0F})).ok);
    EXPECT_TRUE(search().second.empty());

    transaction->rollback();
    EXPECT_TRUE(search().second.empty());
    close();
    reopen();
    EXPECT_TRUE(search().second.empty());
}

TEST_F(CrossDomainCommitVectorTest, CommitFailureDoesNotPublishVector) {
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->addVector(
        ownedVector("commit-failed", {1.0F, 0.0F, 0.0F})).ok);
    transaction->failNextTestStorageOperation(
        TransactionManager::Transaction::TestStorageFault::Commit);

    const auto result = manager_->commitTransaction(id);
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(search().second.empty());
    close();
    reopen();
    EXPECT_TRUE(search().second.empty());
}

TEST_F(CrossDomainCommitVectorTest, SavepointRollbackDiscardsPublication) {
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    ASSERT_TRUE(transaction->createSavepoint("vector-savepoint").ok);
    ASSERT_TRUE(transaction->addVector(
        ownedVector("savepoint-vector", {1.0F, 0.0F, 0.0F})).ok);
    ASSERT_FALSE(search().first.ok);
    ASSERT_TRUE(transaction->rollbackToSavepoint("vector-savepoint").ok);
    EXPECT_TRUE(search().first.ok);
    ASSERT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_TRUE(search().second.empty());
    close();
    reopen();
    EXPECT_TRUE(search().second.empty());
}

TEST_F(CrossDomainCommitVectorTest, TenantScopeMismatchFailsBeforeStaging) {
    const auto globalId = manager_->beginTransaction();
    auto global = manager_->getTransaction(globalId);
    ASSERT_NE(global, nullptr);
    EXPECT_FALSE(global->addVector(
        ownedVector("global-vector", {1.0F, 0.0F, 0.0F})).ok);
    EXPECT_TRUE(manager_->commitTransaction(globalId).ok);

    const auto otherId = manager_->beginTransaction("tenant-b");
    auto other = manager_->getTransaction(otherId);
    ASSERT_NE(other, nullptr);
    EXPECT_FALSE(other->addVector(
        ownedVector("other-tenant-vector", {1.0F, 0.0F, 0.0F})).ok);
    EXPECT_TRUE(manager_->commitTransaction(otherId).ok);

    const auto wrongCollectionId = manager_->beginTransaction("tenant-a");
    auto wrongCollection =
        manager_->getTransaction(wrongCollectionId);
    ASSERT_NE(wrongCollection, nullptr);
    EXPECT_FALSE(wrongCollection->addVector(
        ownedVector("wrong-collection-vector", {1.0F, 0.0F, 0.0F},
                    "tenant-a", "other-documents")).ok);
    EXPECT_TRUE(manager_->commitTransaction(wrongCollectionId).ok);
    EXPECT_TRUE(search().second.empty());
}

TEST_F(CrossDomainCommitVectorTest, RecordStageFailureLeavesNoPartialVector) {
    vector_->failNextTestTransactionStage(
        VectorIndexManager::TestTransactionStage::Record);
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    const auto staged = transaction->addVector(
        ownedVector("record-failure", {1.0F, 0.0F, 0.0F}));
    EXPECT_FALSE(staged.ok);
    EXPECT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_TRUE(search().second.empty());
}

TEST_F(CrossDomainCommitVectorTest, GenerationStageFailureAutoRollsBack) {
    vector_->failNextTestTransactionStage(
        VectorIndexManager::TestTransactionStage::Generation);
    const auto id = manager_->beginTransaction("tenant-a");
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    BaseEntity entity("rollback-entity");
    entity.setField("value", std::string("must-roll-back"));
    ASSERT_TRUE(transaction->putEntity("users", entity).ok);
    const auto staged = transaction->addVector(
        ownedVector("generation-failure", {1.0F, 0.0F, 0.0F}));
    ASSERT_FALSE(staged.ok);
    EXPECT_EQ(staged.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(manager_->commitTransaction(id).ok);
    EXPECT_TRUE(search().second.empty());
    const auto read = db_->get(
        "rel:tenant:tenant-a:users:rollback-entity");
    ASSERT_TRUE(read);
    EXPECT_FALSE(read.value().has_value());
}

TEST_F(CrossDomainCommitVectorTest, ManifestStageFailureAutoRollsBackUpdate) {
    const auto seedId = manager_->beginTransaction("tenant-a");
    auto seed = manager_->getTransaction(seedId);
    ASSERT_NE(seed, nullptr);
    ASSERT_TRUE(seed->addVector(
        ownedVector("manifest-update", {1.0F, 0.0F, 0.0F})).ok);
    ASSERT_TRUE(manager_->commitTransaction(seedId).ok);

    vector_->failNextTestTransactionStage(
        VectorIndexManager::TestTransactionStage::Manifest);
    const auto updateId = manager_->beginTransaction("tenant-a");
    auto update = manager_->getTransaction(updateId);
    ASSERT_NE(update, nullptr);
    const auto staged = update->updateVector(
        ownedVector("manifest-update", {0.0F, 1.0F, 0.0F}));
    ASSERT_FALSE(staged.ok);
    EXPECT_EQ(staged.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(manager_->commitTransaction(updateId).ok);
    const auto persisted = search();
    ASSERT_TRUE(persisted.first.ok);
    ASSERT_EQ(persisted.second.size(), 1U);
    EXPECT_EQ(persisted.second.front().pk, "manifest-update");
}

TEST_F(CrossDomainCommitVectorTest, CallbackRegistrationFailureAutoRollsBackRemove) {
    const auto seedId = manager_->beginTransaction("tenant-a");
    auto seed = manager_->getTransaction(seedId);
    ASSERT_NE(seed, nullptr);
    ASSERT_TRUE(seed->addVector(
        ownedVector("callback-remove", {1.0F, 0.0F, 0.0F})).ok);
    ASSERT_TRUE(manager_->commitTransaction(seedId).ok);

    vector_->failNextTestTransactionStage(
        VectorIndexManager::TestTransactionStage::PublicationRegistration);
    const auto removeId = manager_->beginTransaction("tenant-a");
    auto remove = manager_->getTransaction(removeId);
    ASSERT_NE(remove, nullptr);
    const auto staged = remove->removeVector("callback-remove");
    ASSERT_FALSE(staged.ok);
    EXPECT_EQ(staged.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(manager_->commitTransaction(removeId).ok);
    const auto persisted = search();
    ASSERT_TRUE(persisted.first.ok);
    ASSERT_EQ(persisted.second.size(), 1U);
    EXPECT_EQ(persisted.second.front().pk, "callback-remove");
}

TEST_F(CrossDomainCommitVectorTest, ManagerDestructionInvalidatesPendingPublication) {
    manager_.reset();
    vector_.reset();
    auto local = std::make_unique<VectorIndexManager>(*db_);
    const VectorNamespaceIdentity scope{"tenant-a", "documents"};
    ASSERT_TRUE(local->initScoped(
        scope, "documents", 3, VectorIndexManager::Metric::L2,
        16, 100, 64, "", generationContract()).ok);
    auto rawTransaction = db_->beginTransaction();
    ASSERT_NE(rawTransaction, nullptr);
    ASSERT_TRUE(local->addEntity(
        ownedVector("lifetime-vector", {1.0F, 0.0F, 0.0F}),
        *rawTransaction, "embedding", "tenant-a").ok);
    local.reset();

    EXPECT_FALSE(rawTransaction->commit());
    EXPECT_TRUE(rawTransaction->rollbackWithStatus());
}

}  // namespace
