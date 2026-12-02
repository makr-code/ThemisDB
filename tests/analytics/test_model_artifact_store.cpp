#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "analytics/automl.h"
#include "analytics/model_artifact_store.h"
#include "analytics/model_serving.h"
#include "storage/base_entity.h"

using themis::RocksDBWrapper;
using themisdb::analytics::ModelArtifactIdentity;
using themisdb::analytics::ModelArtifactStore;

namespace {

std::string encodeKeyComponent(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(hex[byte >> 4]);
        encoded.push_back(hex[byte & 0x0f]);
    }
    return encoded;
}

std::vector<uint8_t> toBytes(std::string_view value) {
    return {value.begin(), value.end()};
}

class ModelArtifactStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> next_id{0};
        const auto id = next_id.fetch_add(1, std::memory_order_relaxed);
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("themis_model_artifacts_" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch().count()) +
                     "_" + std::to_string(id))).string();
        ASSERT_TRUE(openDatabase());
        store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);
    }

    void TearDown() override {
        store_.reset();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    bool openDatabase() {
        RocksDBWrapper::Config config;
        config.db_path = db_path_;
        config.enable_wal = true;
        db_ = std::make_shared<RocksDBWrapper>(config);
        return db_->open();
    }

    std::string artifactKey(const ModelArtifactIdentity& identity) const {
        return "_ml_model_artifacts:" +
               encodeKeyComponent(identity.tenant_id) + "/" +
               encodeKeyComponent(identity.artifact_kind) + "/" +
               encodeKeyComponent(identity.model_id) + "/" +
               encodeKeyComponent(identity.version);
    }

    std::string db_path_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<ModelArtifactStore> store_;
};

TEST_F(ModelArtifactStoreTest, PersistsAndVerifiesImmutablePayloadAcrossRestart) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "classifier", "v1"};
    const std::string payload("model\0bytes", 11);

    EXPECT_EQ(store_->put(identity, payload), ModelArtifactStore::PutStatus::Stored);
    EXPECT_EQ(store_->put(identity, payload), ModelArtifactStore::PutStatus::Unchanged);
    EXPECT_EQ(store_->put(identity, "different"),
              ModelArtifactStore::PutStatus::Conflict);

    auto read = store_->get(identity, 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    EXPECT_EQ(read.artifact->payload, toBytes(payload));
    ASSERT_EQ(read.artifact->sha256.size(), 64U);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);

    read = store_->get(identity, 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    EXPECT_EQ(read.artifact->payload, toBytes(payload));
}

TEST_F(ModelArtifactStoreTest, RestoresLinearRegressionServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 16; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 8.0;
        themisdb::analytics::DataPoint point;
        point.id = "point-" + std::to_string(i);
        point.set("x", x);
        point.set("x^2", x * x);
        point.set("y", 2.0 * x + 0.5 * x * x);
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "y";
    config.task = themisdb::analytics::AutoMLTask::REGRESSION;
    config.metric = themisdb::analytics::AutoMLMetric::R2;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::LINEAR_REGRESSION};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainRegressor(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "quadratic-regression", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
}

TEST_F(ModelArtifactStoreTest, RestoresLogisticRegressionServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 40; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 20.0;
        themisdb::analytics::DataPoint point;
        point.id = "logistic-point-" + std::to_string(i);
        point.set("x", x);
        point.set("x2", x * x);
        point.fields["label"] = std::string(x > 0.0 ? "positive" : "negative");
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "label";
    config.task = themisdb::analytics::AutoMLTask::CLASSIFICATION;
    config.metric = themisdb::analytics::AutoMLMetric::ACCURACY;
    config.algorithms = {
        themisdb::analytics::ModelAlgorithm::LOGISTIC_REGRESSION};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;
    config.random_seed = 42;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainClassifier(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto expected_probabilities = trained_model.predictProba(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "logistic-regression", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
    EXPECT_EQ(serving.predictProba(
                  identity.model_id, identity.version, training_data),
              expected_probabilities);
}

TEST_F(ModelArtifactStoreTest, RestoresDecisionTreeServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 40; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 20.0;
        themisdb::analytics::DataPoint point;
        point.id = "tree-point-" + std::to_string(i);
        point.set("x", x);
        point.set("x2", x * x);
        point.fields["label"] = std::string(x > 0.0 ? "positive" : "negative");
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "label";
    config.task = themisdb::analytics::AutoMLTask::CLASSIFICATION;
    config.metric = themisdb::analytics::AutoMLMetric::ACCURACY;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::DECISION_TREE};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;
    config.random_seed = 42;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainClassifier(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto expected_probabilities = trained_model.predictProba(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "decision-tree", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
    EXPECT_EQ(serving.predictProba(
                  identity.model_id, identity.version, training_data),
              expected_probabilities);
}

TEST_F(ModelArtifactStoreTest, RestoresRandomForestServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 40; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 20.0;
        themisdb::analytics::DataPoint point;
        point.id = "forest-point-" + std::to_string(i);
        point.set("x", x);
        point.set("x2", x * x);
        point.fields["label"] = std::string(x > 0.0 ? "positive" : "negative");
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "label";
    config.task = themisdb::analytics::AutoMLTask::CLASSIFICATION;
    config.metric = themisdb::analytics::AutoMLMetric::ACCURACY;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::RANDOM_FOREST};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;
    config.random_seed = 42;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainClassifier(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto expected_probabilities = trained_model.predictProba(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "random-forest", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
    EXPECT_EQ(serving.predictProba(
                  identity.model_id, identity.version, training_data),
              expected_probabilities);
}

TEST_F(ModelArtifactStoreTest,
       RestoresGradientBoostingServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 40; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 20.0;
        themisdb::analytics::DataPoint point;
        point.id = "gradient-boosting-point-" + std::to_string(i);
        point.set("x", x);
        point.set("x2", x * x);
        point.fields["label"] = std::string(x > 0.0 ? "positive" : "negative");
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "label";
    config.task = themisdb::analytics::AutoMLTask::CLASSIFICATION;
    config.metric = themisdb::analytics::AutoMLMetric::ACCURACY;
    config.algorithms = {
        themisdb::analytics::ModelAlgorithm::GRADIENT_BOOSTING};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;
    config.random_seed = 42;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainClassifier(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto expected_probabilities = trained_model.predictProba(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "gradient-boosting", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
    EXPECT_EQ(serving.predictProba(
                  identity.model_id, identity.version, training_data),
              expected_probabilities);
}

TEST_F(ModelArtifactStoreTest, RestoresKNNServingAfterEntityRestart) {
    std::vector<themisdb::analytics::DataPoint> training_data;
    for (int i = 0; i < 40; ++i) {
        const double x = -1.0 + static_cast<double>(i) / 20.0;
        themisdb::analytics::DataPoint point;
        point.id = "knn-point-" + std::to_string(i);
        point.set("x", x);
        point.set("x2", x * x);
        point.fields["label"] = std::string(x > 0.0 ? "positive" : "negative");
        training_data.push_back(std::move(point));
    }

    themisdb::analytics::AutoMLConfig config;
    config.target = "label";
    config.task = themisdb::analytics::AutoMLTask::CLASSIFICATION;
    config.metric = themisdb::analytics::AutoMLMetric::ACCURACY;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::KNN};
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = true;
    config.ensemble = false;
    config.random_seed = 42;

    themisdb::analytics::AutoML automl;
    const auto trained_model = automl.trainClassifier(training_data, config);
    const auto expected_predictions = trained_model.predict(training_data);
    const auto expected_probabilities = trained_model.predictProba(training_data);
    const auto serialized_model = trained_model.serialize();

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "automl", "knn", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());

    themisdb::analytics::ModelServingEngine serving;
    ASSERT_NO_THROW(serving.loadModel(
        identity.model_id, identity.version, recovered_snapshot,
        read.artifact->sha256));
    EXPECT_EQ(serving.predictBatch(
                  identity.model_id, identity.version, training_data),
              expected_predictions);
    EXPECT_EQ(serving.predictProba(
                  identity.model_id, identity.version, training_data),
              expected_probabilities);
}

TEST_F(ModelArtifactStoreTest, TenantIdentitySeparatesOtherwiseIdenticalArtifactKeys) {
    const ModelArtifactIdentity tenant_a{"tenant-a", "automl", "model", "v1"};
    const ModelArtifactIdentity tenant_b{"tenant-b", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(tenant_a, "first"),
              ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->put(tenant_b, "second"),
              ModelArtifactStore::PutStatus::Stored);

    auto read_a = store_->get(tenant_a, 1024);
    auto read_b = store_->get(tenant_b, 1024);
    ASSERT_EQ(read_a.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_EQ(read_b.status, ModelArtifactStore::ReadStatus::Found);
    EXPECT_EQ(read_a.artifact->payload, toBytes("first"));
    EXPECT_EQ(read_b.artifact->payload, toBytes("second"));

    const auto page = store_->listPage("tenant-a", 2);
    ASSERT_EQ(page.status, ModelArtifactStore::ListStatus::Ok);
    ASSERT_EQ(page.artifacts.size(), 1U);
    EXPECT_EQ(page.artifacts.front().identity.tenant_id, "tenant-a");
}

TEST_F(ModelArtifactStoreTest, ArtifactKindIsPartOfImmutableIdentity) {
    const ModelArtifactIdentity automl{"tenant-a", "automl", "model", "v1"};
    const ModelArtifactIdentity forecast{"tenant-a", "forecast", "model", "v1"};
    ASSERT_EQ(store_->put(automl, "automl bytes"),
              ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->put(forecast, "forecast bytes"),
              ModelArtifactStore::PutStatus::Stored);

    const auto automl_read = store_->get(automl, 1024);
    const auto forecast_read = store_->get(forecast, 1024);
    ASSERT_EQ(automl_read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_EQ(forecast_read.status, ModelArtifactStore::ReadStatus::Found);
    EXPECT_EQ(automl_read.artifact->payload, toBytes("automl bytes"));
    EXPECT_EQ(forecast_read.artifact->payload, toBytes("forecast bytes"));
}

TEST_F(ModelArtifactStoreTest, ListsBoundedPagesInStableKeyOrder) {
    ASSERT_EQ(store_->put({"tenant-a", "automl", "model", "v1"}, "one"),
              ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->put({"tenant-a", "automl", "model", "v2"}, "two"),
              ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->put({"tenant-a", "automl", "model", "v3"}, "three"),
              ModelArtifactStore::PutStatus::Stored);

    const auto first_page = store_->listPage("tenant-a", 2);
    ASSERT_EQ(first_page.status, ModelArtifactStore::ListStatus::Ok);
    ASSERT_EQ(first_page.artifacts.size(), 2U);
    ASSERT_FALSE(first_page.next_cursor.empty());
    EXPECT_EQ(first_page.artifacts[0].identity.version, "v1");
    EXPECT_EQ(first_page.artifacts[1].identity.version, "v2");

    const auto second_page =
        store_->listPage("tenant-a", 2, first_page.next_cursor);
    ASSERT_EQ(second_page.status, ModelArtifactStore::ListStatus::Ok);
    ASSERT_EQ(second_page.artifacts.size(), 1U);
    EXPECT_TRUE(second_page.next_cursor.empty());
    EXPECT_EQ(second_page.artifacts.front().identity.version, "v3");

    EXPECT_EQ(store_->listPage("tenant-a", 3).status,
              ModelArtifactStore::ListStatus::InvalidInput);
    EXPECT_EQ(store_->listPage("tenant-b", 2, first_page.next_cursor).status,
              ModelArtifactStore::ListStatus::InvalidInput);
}

TEST_F(ModelArtifactStoreTest, TombstoneHidesArtifactAndPreventsRecreation) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(identity, "payload"), ModelArtifactStore::PutStatus::Stored);

    EXPECT_EQ(store_->tombstone(identity),
              ModelArtifactStore::TombstoneStatus::Tombstoned);
    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);

    EXPECT_EQ(store_->tombstone(identity),
              ModelArtifactStore::TombstoneStatus::AlreadyTombstoned);
    EXPECT_EQ(store_->get(identity, 1024).status,
              ModelArtifactStore::ReadStatus::Tombstoned);
    EXPECT_EQ(store_->put(identity, "payload"),
              ModelArtifactStore::PutStatus::Conflict);

    const auto page = store_->listPage("tenant-a", 2);
    ASSERT_EQ(page.status, ModelArtifactStore::ListStatus::Ok);
    ASSERT_EQ(page.artifacts.size(), 1U);
    EXPECT_TRUE(page.artifacts.front().tombstoned);
}

TEST_F(ModelArtifactStoreTest, EnforcesPayloadAndReadLimitsAndDetectsCorruption) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "model", "v1"};
    EXPECT_EQ(store_->put(identity, std::string(1025, 'x')),
              ModelArtifactStore::PutStatus::InvalidInput);
    ASSERT_EQ(store_->put(identity, "payload"),
              ModelArtifactStore::PutStatus::Stored);
    EXPECT_EQ(store_->get(identity, 3).status,
              ModelArtifactStore::ReadStatus::TooLarge);

    ASSERT_TRUE(db_->put(artifactKey(identity), toBytes("modified")));
    EXPECT_EQ(store_->get(identity, 1024).status,
              ModelArtifactStore::ReadStatus::Corrupt);
}

TEST_F(ModelArtifactStoreTest, AppliesCurrentPayloadBoundBeforeReturningStoredBytes) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(identity, "payload"),
              ModelArtifactStore::PutStatus::Stored);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 3, 2);

    EXPECT_EQ(store_->get(identity, 1024).status,
              ModelArtifactStore::ReadStatus::TooLarge);
    EXPECT_EQ(store_->put(identity, "new"),
              ModelArtifactStore::PutStatus::TooLarge);
    EXPECT_EQ(store_->tombstone(identity),
              ModelArtifactStore::TombstoneStatus::TooLarge);

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);
    EXPECT_EQ(store_->put(identity, "payload"),
              ModelArtifactStore::PutStatus::Unchanged);
}

TEST_F(ModelArtifactStoreTest, DetectsCorruptionBeforeDifferentLengthConflict) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(identity, "payload"), ModelArtifactStore::PutStatus::Stored);
    const auto key = artifactKey(identity);
    const auto bytes = db_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    entity.setField("payload", toBytes("damaged"));
    ASSERT_TRUE(db_->put(key, entity.serialize()));

    EXPECT_EQ(store_->put(identity, "new"), ModelArtifactStore::PutStatus::Corrupt);
    EXPECT_EQ(store_->get(identity, 1024).status, ModelArtifactStore::ReadStatus::Corrupt);
    const auto after = db_->get(key);
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, entity.serialize());
}

TEST_F(ModelArtifactStoreTest, DistinguishesMissingAndUnavailableStorage) {
    EXPECT_EQ(store_->get({"tenant-a", "automl", "model", "missing"}, 1024).status,
              ModelArtifactStore::ReadStatus::NotFound);
    EXPECT_EQ(store_->tombstone({"tenant-a", "automl", "model", "missing"}),
              ModelArtifactStore::TombstoneStatus::NotFound);

    db_->close();
    EXPECT_EQ(store_->get({"tenant-a", "automl", "model", "v1"}, 1024).status,
              ModelArtifactStore::ReadStatus::StorageError);
    EXPECT_EQ(store_->listPage("tenant-a", 1).status,
              ModelArtifactStore::ListStatus::StorageError);
    EXPECT_EQ(store_->put({"tenant-a", "automl", "model", "v1"}, "payload"),
              ModelArtifactStore::PutStatus::StorageError);
}

TEST_F(ModelArtifactStoreTest, PersistsArtifactAsOneBaseEntityWithBinaryPayload) {
    const ModelArtifactIdentity identity{"tenant-a", "forecast", "sales", "v7"};
    const std::string payload("serialized\0model", 16);
    ASSERT_EQ(store_->put(identity, payload), ModelArtifactStore::PutStatus::Stored);

    const auto entity_bytes = db_->get(artifactKey(identity));
    ASSERT_TRUE(entity_bytes);
    const auto artifact =
        themis::BaseEntity::deserialize(artifactKey(identity), *entity_bytes);
    const auto entity_type = artifact.getField("_type");
    ASSERT_TRUE(entity_type);
    const auto* entity_type_name = std::get_if<std::string>(&*entity_type);
    ASSERT_NE(entity_type_name, nullptr);
    EXPECT_EQ(*entity_type_name, "ML_MODEL_ARTIFACT");
    EXPECT_EQ(artifact.getFieldAsString("tenant_id"),
              std::optional<std::string>("tenant-a"));
    EXPECT_EQ(artifact.getFieldAsString("artifact_kind"),
              std::optional<std::string>("forecast"));
    EXPECT_EQ(artifact.getFieldAsString("model_id"),
              std::optional<std::string>("sales"));
    EXPECT_EQ(artifact.getFieldAsString("version"),
              std::optional<std::string>("v7"));
    EXPECT_EQ(artifact.getFieldAsInt("schema_version"),
              std::optional<int64_t>(1));
    EXPECT_EQ(artifact.getFieldAsInt("payload_size"),
              std::optional<int64_t>(static_cast<int64_t>(payload.size())));
    EXPECT_EQ(artifact.getFieldAsString("state"),
              std::optional<std::string>("ACTIVE"));
    const auto digest = artifact.getFieldAsString("sha256");
    ASSERT_TRUE(digest);
    EXPECT_EQ(digest->size(), 64U);
    const auto stored_payload = artifact.getField("payload");
    ASSERT_TRUE(stored_payload);
    const auto* binary_payload =
        std::get_if<std::vector<uint8_t>>(&*stored_payload);
    ASSERT_NE(binary_payload, nullptr);
    EXPECT_EQ(*binary_payload, toBytes(payload));
}

} // namespace
