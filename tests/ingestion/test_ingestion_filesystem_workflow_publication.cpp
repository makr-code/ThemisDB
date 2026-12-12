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
       ConnectorWorkflowPublishesIntoConfiguredScopedNamespace) {
    const std::string contents =
        "filesystem ingestion writes to the configured scoped vector namespace";
    writeSource("document.txt", contents);
    const std::string chunk_id = chunkIdFor(contents);
    std::vector<float> indexed_vector;

    {
        auto scoped_index =
            std::make_shared<themis::VectorIndexManager>(*db_);
        const auto init = scoped_index->initScoped(
            {owner_context_.tenant_id, owner_context_.collection},
            "filesystem_vectors", 2, themis::VectorIndexManager::Metric::L2);
        ASSERT_TRUE(init.ok) << init.message;

        auto vector_sink = std::make_shared<VectorIndexSinkAdapter>(
            scoped_index, source_index_, "filesystem_vectors", 2);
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
        ASSERT_NE(vector_sink->findByChunkId(chunk_id), nullptr);
        indexed_vector = vector_sink->findByChunkId(chunk_id)->embedding;
        EXPECT_FALSE(db_->get(themis::KeySchema::makeVectorKey(
            "filesystem_vectors", chunk_id)));
    }

    auto recovered_index =
        std::make_shared<themis::VectorIndexManager>(*db_);
    const auto recovered = recovered_index->initScoped(
        {owner_context_.tenant_id, owner_context_.collection},
        "filesystem_vectors", 2, themis::VectorIndexManager::Metric::L2);
    ASSERT_TRUE(recovered.ok) << recovered.message;

    const auto search = recovered_index->searchKnn(indexed_vector, 1);
    ASSERT_TRUE(search.first.ok) << search.first.message;
    ASSERT_EQ(search.second.size(), 1u);
    EXPECT_EQ(search.second.front().pk, chunk_id);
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
