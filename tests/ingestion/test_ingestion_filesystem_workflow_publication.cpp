#include "ingestion/builtin_step_factories.h"
#include "ingestion/filesystem_ingester.h"
#include "ingestion/ingestion_manager.h"
#include "core/concerns/adapter_signing.h"
#include "index/detail/vector_ownership_schema.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace themis::ingestion;

std::string uniquePath(const std::string& prefix) {
    static std::atomic<std::uint64_t> next_id{0};
    return (fs::temp_directory_path() /
            (prefix + "-" + std::to_string(next_id.fetch_add(1)))).string();
}

void appendLengthPrefixed(std::string& key, const std::string& component) {
    const auto length = static_cast<std::uint32_t>(component.size());
    key.push_back(static_cast<char>((length >> 24) & 0xff));
    key.push_back(static_cast<char>((length >> 16) & 0xff));
    key.push_back(static_cast<char>((length >> 8) & 0xff));
    key.push_back(static_cast<char>(length & 0xff));
    key.append(component);
}

std::string scopedVectorKey(const VectorWriteContext& context,
                            const std::string& object_name,
                            const std::string& pk) {
    std::string key("v2:vec:", 7);
    appendLengthPrefixed(key, context.tenant_id);
    appendLengthPrefixed(key, context.collection);
    appendLengthPrefixed(key, object_name);
    appendLengthPrefixed(key, pk);
    return key;
}

class DeterministicEmbeddingBackend final : public IEmbeddingBackend {
public:
    explicit DeterministicEmbeddingBackend(int dimensions)
        : dimensions_(dimensions) {}

    std::vector<float> embed(const std::string& text) override {
        std::vector<float> result(static_cast<std::size_t>(dimensions_), 0.25f);
        if (!result.empty() && !text.empty()) {
            result.front() = static_cast<float>(text.size());
        }
        return result;
    }

    int dimensions() const override { return dimensions_; }
    bool isAvailable() const override { return true; }
    std::string description() const override {
        return "deterministic filesystem integration-test backend";
    }

private:
    int dimensions_;
};

class MakeTextChunkStep final : public IIngestionStep {
public:
    const char* getName() const override { return "test.make_text_chunk"; }
    const char* getVersion() const override { return "1.0.0"; }
    themis::plugins::PluginCapabilities getCapabilities() const override {
        return {};
    }
    bool initialize(const char*) override { return true; }
    void shutdown() override {}
    void* getInstance() override { return this; }
    std::vector<std::string> supportedMimeTypes() const override { return {}; }

    themis::Result<void> execute(ExtractionContext& context,
                                 const StepConfig&) override {
        if (!context.raw_text.empty()) {
            TextChunk chunk;
            chunk.seq = 0;
            chunk.text = context.raw_text;
            chunk.char_end = context.raw_text.size();
            context.chunks.push_back(std::move(chunk));
        }
        return {};
    }
};

class FilesystemWorkflowPublicationTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = uniquePath("themis-fs-workflow-publication");
        fs::create_directories(root_);
        db_path_ = uniquePath("themis-fs-workflow-rocks");

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_;
        config.enable_blobdb = false;
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        vector_index_ =
            std::make_shared<themis::VectorIndexManager>(*db_);
        source_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*db_);
    }

    void TearDown() override {
        if (db_) {
            db_->close();
        }
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::remove_all(db_path_, ec);
    }

    std::shared_ptr<WorkflowEngine> makeWorkflow(int backend_dimensions) {
        auto engine = std::make_shared<WorkflowEngine>();
        EXPECT_TRUE(engine->stepRegistry()
                        .registerStep("test.make_text_chunk",
                                      std::make_shared<MakeTextChunkStep>()));
        EXPECT_TRUE(engine->stepRegistry().registerStep(
            "builtin.chunk_embed",
            builtin::createChunkEmbedStep(
                std::make_shared<DeterministicEmbeddingBackend>(
                    backend_dimensions))));

        profile_path_ = (fs::path(root_) / "workflow.json").string();
        std::ofstream profile(profile_path_, std::ios::binary);
        profile << R"({
          "name": "default",
          "steps": [
            {"name": "chunk", "plugin": "test.make_text_chunk"},
            {"name": "embed", "plugin": "builtin.chunk_embed",
             "config": {"skip_when_unavailable": false}}
          ]
        })";
        profile.close();
        EXPECT_TRUE(engine->loadProfile(profile_path_));
        return engine;
    }

    std::shared_ptr<VectorIndexSinkAdapter> makeVectorSink(
        std::size_t dimensions) {
        return std::make_shared<VectorIndexSinkAdapter>(
            vector_index_, source_index_, "filesystem_vectors", dimensions);
    }

    void writeSource(const std::string& name, const std::string& text) {
        std::ofstream file(fs::path(root_) / name, std::ios::binary);
        file << text;
    }

    std::string fileIdFor(const std::string& contents) const {
        return "sha256:" +
               themis::core::concerns::SignedAdapterValidator::sha256Hex(
                   contents);
    }

    std::string chunkIdFor(const std::string& contents) const {
        return fileIdFor(contents) + ":0";
    }

    SourceConfig sourceConfig(const std::string& name) const {
        SourceConfig config;
        config.source_id = "filesystem-source";
        config.type = SourceType::FILESYSTEM;
        config.location = (fs::path(root_) / name).string();
        config.options["workflow_profile"] = "default";
        return config;
    }

    IngestionSinkBundle bundleWith(
        const std::shared_ptr<VectorIndexSinkAdapter>& vector_sink) const {
        IngestionSinkBundle bundle;
        bundle.vector = vector_sink;
        return bundle;
    }

    const VectorWriteContext owner_context_{"tenant-host", "filesystem-docs"};
    std::string root_;
    std::string db_path_;
    std::string profile_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::SecondaryIndexManager> source_index_;
};

TEST_F(FilesystemWorkflowPublicationTest,
       ConnectorWorkflowPublishesOwnedVectorToRocksDB) {
    const std::string contents = "one real filesystem item for vector publication";
    writeSource("document.txt", contents);

    auto vector_sink = makeVectorSink(2);
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    ASSERT_TRUE(manager.configureFilesystemWorkflowPublication(
        engine, sinks, owner_context_));
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    ASSERT_EQ(stats.documents_processed, 1u) << stats.error_message;
    EXPECT_EQ(stats.documents_failed, 0u);
    EXPECT_TRUE(stats.errors.empty());
    ASSERT_EQ(vector_sink->vectorCount(), 1u);

    const std::string chunk_id = chunkIdFor(contents);
    const auto stored = db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunk_id));
    ASSERT_TRUE(stored);
    const auto entity = themis::BaseEntity::deserialize(chunk_id, *stored);
    const auto encoded_owner = entity.getFieldAsString("vector_ownership");
    ASSERT_TRUE(encoded_owner);
    const auto decoded =
        themis::index::detail::decodeVectorOwnership(*encoded_owner);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value->tenant_id, owner_context_.tenant_id);
    EXPECT_EQ(decoded.value->collection, owner_context_.collection);
    EXPECT_EQ(decoded.value->logical_pk, chunk_id);
}

TEST_F(FilesystemWorkflowPublicationTest,
       ExplicitFilesystemWorkflowSurvivesScopedManagerReopenAndRebuild) {
    const std::string object_name = "filesystem_vectors";
    const std::string contents =
        "one scoped filesystem item for recovery and search";
    const auto chunk_id = chunkIdFor(contents);
    const themis::VectorNamespaceIdentity identity{
        owner_context_.tenant_id, owner_context_.collection};
    themis::VectorGenerationContract contract;
    contract.embedding_model_id = "filesystem-deterministic";
    contract.embedding_model_hash = "sha256:filesystem-deterministic-v1";
    contract.embedding_dim = 2;
    contract.chunking_profile_id = "filesystem-single-chunk";
    contract.chunking_profile_hash =
        "sha256:filesystem-single-chunk-v1";
    contract.index_schema_version = "2.0";
    contract.ann_backend = "brute-force";
    ASSERT_TRUE(contract.isBound());
    ASSERT_TRUE(vector_index_->initScoped(
                    identity, object_name, 2,
                    themis::VectorIndexManager::Metric::COSINE,
                    16, 200, 64, "", contract).ok);

    writeSource("document.txt", contents);
    {
        auto vector_sink = makeVectorSink(2);
        IngestionManager manager("unused-by-injected-sinks");
        manager.setTargetCollection(owner_context_.collection);
        ASSERT_TRUE(manager.configureFilesystemWorkflowPublication(
            makeWorkflow(2), bundleWith(vector_sink), owner_context_));
        ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

        const auto stats = manager.ingestSource("filesystem-source");
        ASSERT_EQ(stats.documents_processed, 1u) << stats.error_message;
        EXPECT_EQ(stats.documents_failed, 0u);
        EXPECT_TRUE(stats.errors.empty());
        ASSERT_EQ(vector_sink->vectorCount(), 1u);
    }

    const auto expected_v2_key =
        scopedVectorKey(owner_context_, object_name, chunk_id);
    const auto stored = db_->get(expected_v2_key);
    ASSERT_TRUE(stored);
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeVectorKey(object_name, chunk_id)));
    const auto entity = themis::BaseEntity::deserialize(chunk_id, *stored);
    const auto encoded_owner = entity.getFieldAsString("vector_ownership");
    ASSERT_TRUE(encoded_owner);
    const auto decoded =
        themis::index::detail::decodeVectorOwnership(*encoded_owner);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value->tenant_id, owner_context_.tenant_id);
    EXPECT_EQ(decoded.value->collection, owner_context_.collection);
    EXPECT_EQ(decoded.value->logical_pk, chunk_id);

    vector_index_.reset();
    source_index_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());

    auto reopened = std::make_shared<themis::VectorIndexManager>(*db_);
    ASSERT_TRUE(reopened->initScoped(
                    identity, object_name, 2,
                    themis::VectorIndexManager::Metric::COSINE,
                    16, 200, 64, "", contract).ok);
    ASSERT_TRUE(reopened->rebuildFromStorage().ok);
    auto [status, results] = reopened->searchKnn(
        {static_cast<float>(contents.size()), 0.25f}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().pk, chunk_id);
}

TEST_F(FilesystemWorkflowPublicationTest,
       InvalidOrMissingOwnershipFailsClosedBeforePublication) {
    writeSource("document.txt", "valid extracted text");
    auto vector_sink = makeVectorSink(2);
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    const auto configured = manager.configureFilesystemWorkflowPublication(
        engine, sinks, VectorWriteContext{});
    EXPECT_FALSE(configured);
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 0u);
    EXPECT_EQ(stats.documents_failed, 1u);
    EXPECT_FALSE(stats.errors.empty());
    EXPECT_EQ(vector_sink->vectorCount(), 0u);
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor("valid extracted text"))));
}

TEST_F(FilesystemWorkflowPublicationTest,
       MissingVectorSinkConfigurationFailsInsteadOfCountingExtraction) {
    writeSource("document.txt", "valid extracted text");
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    const auto configured = manager.configureFilesystemWorkflowPublication(
        engine, IngestionSinkBundle{}, owner_context_);
    EXPECT_FALSE(configured);
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 0u);
    EXPECT_EQ(stats.documents_failed, 1u);
    EXPECT_FALSE(stats.errors.empty());
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor("valid extracted text"))));
}

TEST_F(FilesystemWorkflowPublicationTest,
       NonPersistentVectorSinkConfigurationFailsClosed) {
    auto engine = makeWorkflow(2);
    IngestionSinkBundle sinks;
    auto memory_sink = std::make_shared<InMemoryVectorWriter>();
    sinks.vector = memory_sink;

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    const auto configured = manager.configureFilesystemWorkflowPublication(
        engine, sinks, owner_context_);

    EXPECT_FALSE(configured);
    EXPECT_EQ(memory_sink->vectorCount(), 0u);
}

TEST_F(FilesystemWorkflowPublicationTest,
       OwnerCollectionMustMatchExplicitManagerTarget) {
    writeSource("document.txt", "valid extracted text");
    auto vector_sink = makeVectorSink(2);
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    const VectorWriteContext mismatched_context{
        owner_context_.tenant_id, "different-explicit-target"};
    EXPECT_FALSE(manager.configureFilesystemWorkflowPublication(
        engine, sinks, mismatched_context));
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 0u);
    EXPECT_EQ(stats.documents_failed, 1u);
    EXPECT_FALSE(stats.errors.empty());
    EXPECT_EQ(vector_sink->vectorCount(), 0u);
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor("valid extracted text"))));
}

TEST_F(FilesystemWorkflowPublicationTest,
       DryRunDoesNotInvokeConfiguredPublicationSink) {
    const std::string contents = "dry-run must not persist this file";
    writeSource("document.txt", contents);
    auto vector_sink = makeVectorSink(2);
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    ASSERT_TRUE(manager.configureFilesystemWorkflowPublication(
        engine, sinks, owner_context_));
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));
    manager.setDryRun(true);

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 1u);
    EXPECT_EQ(stats.documents_failed, 0u);
    EXPECT_EQ(vector_sink->vectorCount(), 0u);
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor(contents))));
}

TEST_F(FilesystemWorkflowPublicationTest,
       EmptyExtractionIsAFileFailureAndDoesNotPublish) {
    writeSource("empty.txt", "");
    auto vector_sink = makeVectorSink(2);
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    ASSERT_TRUE(manager.configureFilesystemWorkflowPublication(
        engine, sinks, owner_context_));
    ASSERT_TRUE(manager.registerSource(sourceConfig("empty.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 0u);
    EXPECT_EQ(stats.documents_failed, 1u);
    ASSERT_FALSE(stats.errors.empty());
    EXPECT_EQ(vector_sink->vectorCount(), 0u);
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor(""))));
}

TEST_F(FilesystemWorkflowPublicationTest,
       PersistentSinkFailureIsNotReportedAsProcessed) {
    writeSource("document.txt", "valid extracted text");
    auto vector_sink = makeVectorSink(3);  // deterministic backend emits 2D
    IngestionSinkBundle sinks = bundleWith(vector_sink);
    auto engine = makeWorkflow(2);

    IngestionManager manager("unused-by-injected-sinks");
    manager.setTargetCollection(owner_context_.collection);
    ASSERT_TRUE(manager.configureFilesystemWorkflowPublication(
        engine, sinks, owner_context_));
    ASSERT_TRUE(manager.registerSource(sourceConfig("document.txt")));

    const auto stats = manager.ingestSource("filesystem-source");
    EXPECT_EQ(stats.documents_processed, 0u);
    EXPECT_EQ(stats.documents_failed, 1u);
    ASSERT_FALSE(stats.errors.empty());
    EXPECT_EQ(vector_sink->vectorCount(), 0u);
    EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
        "filesystem_vectors", chunkIdFor("valid extracted text"))));
}

} // namespace
