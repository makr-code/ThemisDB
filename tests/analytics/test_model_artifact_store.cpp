#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "analytics/automl.h"
#include "analytics/forecasting.h"
#include "analytics/model_artifact_store.h"
#include "analytics/model_serving.h"
#include "storage/base_entity.h"
#include "training/training_interfaces.h"

using themis::RocksDBWrapper;
using themisdb::analytics::ModelArtifactIdentity;
using themisdb::analytics::ModelArtifactAliasIdentity;
using themisdb::analytics::ModelArtifactStore;
using themisdb::analytics::TrainingRunIdentity;
using themisdb::analytics::InternalDatasetRevisionRef;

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

    std::string aliasKey(const ModelArtifactAliasIdentity& identity) const {
        return "_ml_model_artifact_aliases:" +
               encodeKeyComponent(identity.tenant_id) + "/" +
               encodeKeyComponent(identity.artifact_kind) + "/" +
               encodeKeyComponent(identity.model_id) + "/" +
               encodeKeyComponent(identity.alias);
    }

    std::string trainingRunKey(const TrainingRunIdentity& identity) const {
        return "_ml_training_runs:" +
               encodeKeyComponent(identity.tenant_id) + "/" +
               encodeKeyComponent(identity.run_id);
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

TEST_F(ModelArtifactStoreTest, RestoresForecastPredictionsAfterEntityRestart) {
    themisdb::analytics::TimeSeries training_series;
    for (int i = 0; i < 24; ++i) {
        training_series.push(
            1'700'000'000'000LL + static_cast<int64_t>(i) * 60'000,
            12.5 + 2.25 * static_cast<double>(i));
    }

    themisdb::analytics::ForecastModel model(
        themisdb::analytics::ForecastMethod::LINEAR_REGRESSION);
    model.fit(training_series);
    const auto expected_predictions = model.predict(5);
    const auto serialized_model = model.serialize();
    ASSERT_FALSE(serialized_model.empty());

    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);
    const ModelArtifactIdentity identity{
        "tenant-a", "forecast", "sales-trend", "v1"};
    ASSERT_EQ(store_->put(identity, serialized_model),
              ModelArtifactStore::PutStatus::Stored);

    // The artifact's metadata and model bytes share one canonical BaseEntity.
    const auto entity_bytes = db_->get(artifactKey(identity));
    ASSERT_TRUE(entity_bytes);
    const auto entity =
        themis::BaseEntity::deserialize(artifactKey(identity), *entity_bytes);
    EXPECT_EQ(entity.getFieldAsString("tenant_id"),
              std::optional<std::string>("tenant-a"));
    EXPECT_EQ(entity.getFieldAsString("artifact_kind"),
              std::optional<std::string>("forecast"));
    EXPECT_EQ(entity.getFieldAsString("model_id"),
              std::optional<std::string>("sales-trend"));
    EXPECT_EQ(entity.getFieldAsString("version"),
              std::optional<std::string>("v1"));
    EXPECT_EQ(entity.getFieldAsInt("schema_version"),
              std::optional<int64_t>(1));
    EXPECT_EQ(entity.getFieldAsInt("payload_size"),
              std::optional<int64_t>(
                  static_cast<int64_t>(serialized_model.size())));
    const auto digest = entity.getFieldAsString("sha256");
    ASSERT_TRUE(digest);
    EXPECT_EQ(digest->size(), 64U);
    const auto payload_field = entity.getField("payload");
    ASSERT_TRUE(payload_field);
    const auto* payload = std::get_if<std::vector<uint8_t>>(&*payload_field);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(*payload, toBytes(serialized_model));

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024 * 1024, 2);

    const auto read = store_->get(identity, 1024 * 1024);
    ASSERT_EQ(read.status, ModelArtifactStore::ReadStatus::Found);
    ASSERT_TRUE(read.artifact);
    const std::string recovered_snapshot(
        read.artifact->payload.begin(), read.artifact->payload.end());
    const auto restored =
        themisdb::analytics::ForecastModel::deserialize(recovered_snapshot);
    ASSERT_TRUE(restored.isFitted());
    EXPECT_EQ(restored.method(),
              themisdb::analytics::ForecastMethod::LINEAR_REGRESSION);

    const auto actual_predictions = restored.predict(5);
    ASSERT_EQ(actual_predictions.size(), expected_predictions.size());
    for (std::size_t i = 0; i < expected_predictions.size(); ++i) {
        EXPECT_EQ(actual_predictions[i].timestamp_ms,
                  expected_predictions[i].timestamp_ms);
        EXPECT_DOUBLE_EQ(actual_predictions[i].value,
                         expected_predictions[i].value);
        EXPECT_DOUBLE_EQ(actual_predictions[i].lower,
                         expected_predictions[i].lower);
        EXPECT_DOUBLE_EQ(actual_predictions[i].upper,
                         expected_predictions[i].upper);
    }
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

TEST_F(ModelArtifactStoreTest, RetentionGateIsFailClosedAndSurvivesRestart) {
    using Status = ModelArtifactStore::RetentionStatus;
    using Policy = themisdb::analytics::ModelArtifactRetentionPolicy;
    const ModelArtifactIdentity id{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(id, "payload"), ModelArtifactStore::PutStatus::Stored);
    EXPECT_EQ(store_->assessRetention(id), Status::NotTombstoned);
    EXPECT_EQ(store_->assessRetention(id, Policy{0}), Status::InvalidInput);
    ASSERT_EQ(store_->tombstone(id), ModelArtifactStore::TombstoneStatus::Tombstoned);

    const auto key = artifactKey(id);
    const auto bytes = db_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    const auto timestamp = entity.getFieldAsInt("tombstoned_at_unix_ms");
    ASSERT_TRUE(timestamp);
    EXPECT_GT(*timestamp, 0);
    EXPECT_EQ(store_->tombstone(id), ModelArtifactStore::TombstoneStatus::AlreadyTombstoned);
    const auto retry_bytes = db_->get(key);
    ASSERT_TRUE(retry_bytes);
    EXPECT_EQ(*retry_bytes, *bytes);
    EXPECT_EQ(store_->assessRetention(id), Status::Retained);
    EXPECT_EQ(store_->assessRetention(id, Policy{std::numeric_limits<int64_t>::max()}),
              Status::Retained);

    entity.setField("tombstoned_at_unix_ms", int64_t{1});
    ASSERT_TRUE(db_->put(key, entity.serialize()));
    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);
    EXPECT_EQ(store_->assessRetention(id, Policy{1}), Status::Elapsed);
    EXPECT_EQ(store_->assessRetention(id), Status::Retained);
    EXPECT_EQ(store_->get(id, 1024).status, ModelArtifactStore::ReadStatus::Tombstoned);

    entity.setField("tombstoned_at_unix_ms", std::numeric_limits<int64_t>::max());
    ASSERT_TRUE(db_->put(key, entity.serialize()));
    EXPECT_EQ(store_->assessRetention(id, Policy{1}), Status::UnknownTombstoneTime);
    entity.setField("tombstoned_at_unix_ms", std::string("invalid"));
    ASSERT_TRUE(db_->put(key, entity.serialize()));
    EXPECT_EQ(store_->assessRetention(id, Policy{1}), Status::Corrupt);
}

TEST_F(ModelArtifactStoreTest, UndatedTombstonesDoNotPassFiniteRetention) {
    using Status = ModelArtifactStore::RetentionStatus;
    const ModelArtifactIdentity id{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(id, "payload"), ModelArtifactStore::PutStatus::Stored);
    const auto key = artifactKey(id);
    const auto bytes = db_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    entity.setField("state", std::string("TOMBSTONED"));
    ASSERT_TRUE(db_->put(key, entity.serialize()));
    EXPECT_EQ(store_->assessRetention(id, {1}), Status::UnknownTombstoneTime);
    EXPECT_EQ(store_->assessRetention(id), Status::Retained);
    EXPECT_EQ(store_->assessRetention({"other", "automl", "model", "v1"}, {1}),
              Status::NotFound);
}

TEST_F(ModelArtifactStoreTest, RemovesOnlyExpectedAliasEvenWhenTargetIsTombstoned) {
    using Status = ModelArtifactStore::AliasRemoveStatus;
    const ModelArtifactIdentity id{"tenant-a", "automl", "model", "v1"};
    const ModelArtifactAliasIdentity alias{"tenant-a", "automl", "model", "prod"};
    const ModelArtifactAliasIdentity other{"tenant-b", "automl", "model", "prod"};
    ASSERT_EQ(store_->put(id, "payload"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->promoteAlias(alias, "v1", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::Promoted);
    ASSERT_EQ(store_->tombstone(id), ModelArtifactStore::TombstoneStatus::Tombstoned);
    EXPECT_EQ(store_->removeAlias(alias, "v2"), Status::Conflict);
    EXPECT_EQ(store_->removeAlias(other, "v1"), Status::NotFound);
    EXPECT_EQ(store_->removeAlias(alias, ""), Status::InvalidInput);
    EXPECT_EQ(store_->removeAlias(alias, "v1"), Status::Removed);
    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);
    EXPECT_EQ(store_->removeAlias(alias, "v1"), Status::NotFound);
    EXPECT_EQ(store_->get(id, 1024).status, ModelArtifactStore::ReadStatus::Tombstoned);
}

TEST_F(ModelArtifactStoreTest, ServingLeasesBlockPurgeAndExpireWithoutBlocking) {
    using Policy = themisdb::analytics::ModelArtifactRetentionPolicy;
    const ModelArtifactIdentity id{"tenant-a", "automl", "model", "v1"};
    ASSERT_EQ(store_->put(id, "payload"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->tombstone(id), ModelArtifactStore::TombstoneStatus::Tombstoned);

    const auto key = artifactKey(id);
    auto entity = themis::BaseEntity::deserialize(
        key, *db_->get(key));
    entity.setField("tombstoned_at_unix_ms", int64_t{1});
    ASSERT_TRUE(db_->put(key, entity.serialize()));

    EXPECT_EQ(store_->acquireServingLease(id, "lease-live", 60 * 1000),
              ModelArtifactStore::ServingLeaseStatus::Tombstoned);

    ASSERT_EQ(store_->put(
                  {"tenant-a", "automl", "model", "v2"}, "payload"),
              ModelArtifactStore::PutStatus::Stored);
    EXPECT_EQ(store_->acquireServingLease(
                  {"tenant-a", "automl", "model", "v2"}, "lease-live", 60 * 1000),
              ModelArtifactStore::ServingLeaseStatus::Acquired);
    ASSERT_EQ(store_->tombstone({"tenant-a", "automl", "model", "v2"}),
              ModelArtifactStore::TombstoneStatus::Tombstoned);

    auto v2_key = artifactKey({"tenant-a", "automl", "model", "v2"});
    auto v2_entity = themis::BaseEntity::deserialize(
        v2_key, *db_->get(v2_key));
    v2_entity.setField("tombstoned_at_unix_ms", int64_t{1});
    ASSERT_TRUE(db_->put(v2_key, v2_entity.serialize()));
    EXPECT_EQ(store_->purge(
                  {"tenant-a", "automl", "model", "v2"}, Policy{1}),
              ModelArtifactStore::PurgeStatus::ServingLeaseReferenced);
    EXPECT_EQ(store_->releaseServingLease(
                  {"tenant-a", "automl", "model", "v2"}, "lease-live"),
              ModelArtifactStore::ServingLeaseStatus::Released);
    EXPECT_EQ(store_->purge(
                  {"tenant-a", "automl", "model", "v2"}, Policy{1}),
              ModelArtifactStore::PurgeStatus::Purged);
    EXPECT_EQ(store_->get(
                  {"tenant-a", "automl", "model", "v2"}, 1024).status,
              ModelArtifactStore::ReadStatus::NotFound);
}

TEST_F(ModelArtifactStoreTest, PurgeRejectsAliasReferenceAndAllowsAliasFreeArtifact) {
    using Policy = themisdb::analytics::ModelArtifactRetentionPolicy;
    const ModelArtifactIdentity id{"tenant-a", "automl", "model", "v1"};
    const ModelArtifactAliasIdentity alias{
        "tenant-a", "automl", "model", "production"};
    ASSERT_EQ(store_->put(id, "payload"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->promoteAlias(alias, "v1", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::Promoted);
    ASSERT_EQ(store_->tombstone(id), ModelArtifactStore::TombstoneStatus::Tombstoned);

    const auto key = artifactKey(id);
    auto entity = themis::BaseEntity::deserialize(key, *db_->get(key));
    entity.setField("tombstoned_at_unix_ms", int64_t{1});
    ASSERT_TRUE(db_->put(key, entity.serialize()));

    EXPECT_EQ(store_->purge(id, Policy{1}),
              ModelArtifactStore::PurgeStatus::AliasReferenced);
    EXPECT_EQ(store_->removeAlias(alias, "v1"),
              ModelArtifactStore::AliasRemoveStatus::Removed);
    EXPECT_EQ(store_->purge(id, Policy{1}),
              ModelArtifactStore::PurgeStatus::Purged);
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

TEST_F(ModelArtifactStoreTest, CompareAndSwapsAliasAndResolvesExactVersionAcrossRestart) {
    const ModelArtifactIdentity v1{"tenant-a", "automl", "risk", "v1"};
    const ModelArtifactIdentity v2{"tenant-a", "automl", "risk", "v2"};
    const ModelArtifactAliasIdentity alias{"tenant-a", "automl", "risk", "production"};
    ASSERT_EQ(store_->put(v1, "old"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->put(v2, "new"), ModelArtifactStore::PutStatus::Stored);

    EXPECT_EQ(store_->promoteAlias(alias, "missing", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::TargetNotFound);
    EXPECT_EQ(store_->promoteAlias(alias, "v1", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::Promoted);
    EXPECT_EQ(store_->promoteAlias(alias, "v1", std::string("v1")),
              ModelArtifactStore::AliasPromoteStatus::Unchanged);
    EXPECT_EQ(store_->promoteAlias(alias, "v1", std::string("stale")),
              ModelArtifactStore::AliasPromoteStatus::Conflict);
    EXPECT_EQ(store_->promoteAlias(alias, "v2", std::string("stale")),
              ModelArtifactStore::AliasPromoteStatus::Conflict);
    EXPECT_EQ(store_->promoteAlias(alias, "v2", std::string("v1")),
              ModelArtifactStore::AliasPromoteStatus::Promoted);

    const auto alias_bytes = db_->get(aliasKey(alias));
    ASSERT_TRUE(alias_bytes);
    const auto alias_entity =
        themis::BaseEntity::deserialize(aliasKey(alias), *alias_bytes);
    EXPECT_EQ(alias_entity.getFieldAsString("_type"),
              std::optional<std::string>("ML_MODEL_ARTIFACT_ALIAS"));
    EXPECT_EQ(alias_entity.getFieldAsString("tenant_id"),
              std::optional<std::string>("tenant-a"));
    EXPECT_EQ(alias_entity.getFieldAsString("version"),
              std::optional<std::string>("v2"));
    EXPECT_FALSE(alias_entity.hasField("payload"));

    const auto resolved = store_->getAlias(alias, 1024);
    ASSERT_EQ(resolved.status, ModelArtifactStore::AliasReadStatus::Found);
    ASSERT_TRUE(resolved.artifact);
    EXPECT_EQ(resolved.artifact->identity.tenant_id, v2.tenant_id);
    EXPECT_EQ(resolved.artifact->identity.artifact_kind, v2.artifact_kind);
    EXPECT_EQ(resolved.artifact->identity.model_id, v2.model_id);
    EXPECT_EQ(resolved.artifact->identity.version, v2.version);
    EXPECT_EQ(resolved.artifact->payload, toBytes("new"));

    const ModelArtifactAliasIdentity other_tenant{
        "tenant-b", "automl", "risk", "production"};
    EXPECT_EQ(store_->getAlias(other_tenant, 1024).status,
              ModelArtifactStore::AliasReadStatus::NotFound);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);

    const auto restored = store_->getAlias(alias, 1024);
    ASSERT_EQ(restored.status, ModelArtifactStore::AliasReadStatus::Found);
    ASSERT_TRUE(restored.artifact);
    EXPECT_EQ(restored.artifact->identity.tenant_id, v2.tenant_id);
    EXPECT_EQ(restored.artifact->identity.artifact_kind, v2.artifact_kind);
    EXPECT_EQ(restored.artifact->identity.model_id, v2.model_id);
    EXPECT_EQ(restored.artifact->identity.version, v2.version);
    EXPECT_EQ(restored.artifact->payload, toBytes("new"));
}

TEST_F(ModelArtifactStoreTest, TombstonedTargetsCannotBePromotedOrResolved) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "risk", "v1"};
    const ModelArtifactAliasIdentity alias{"tenant-a", "automl", "risk", "production"};
    ASSERT_EQ(store_->put(identity, "data"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->tombstone(identity), ModelArtifactStore::TombstoneStatus::Tombstoned);
    EXPECT_EQ(store_->promoteAlias(alias, "v1", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::TargetTombstoned);

    const ModelArtifactIdentity active{"tenant-a", "automl", "risk", "v2"};
    ASSERT_EQ(store_->put(active, "next"), ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store_->promoteAlias(alias, "v2", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::Promoted);
    ASSERT_EQ(store_->tombstone(active), ModelArtifactStore::TombstoneStatus::Tombstoned);
    EXPECT_EQ(store_->getAlias(alias, 1024).status,
              ModelArtifactStore::AliasReadStatus::TargetTombstoned);
}

TEST_F(ModelArtifactStoreTest, PersistsTenantScopedTrainingRunAsBaseEntityAcrossRestart) {
    using themis::training::JobStatus;
    const TrainingRunIdentity identity{"tenant-a", "run-001"};
    const InternalDatasetRevisionRef dataset{"sales", "trusted-revision-17"};

    ASSERT_EQ(store_->createTrainingRun(identity, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Created);
    EXPECT_EQ(store_->createTrainingRun(identity, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Unchanged);

    const auto key = trainingRunKey(identity);
    const auto entity_bytes = db_->get(key);
    ASSERT_TRUE(entity_bytes);
    const auto entity = themis::BaseEntity::deserialize(key, *entity_bytes);
    EXPECT_EQ(entity.getFieldAsString("_type"),
              std::optional<std::string>("ML_TRAINING_RUN"));
    EXPECT_EQ(entity.getFieldAsInt("schema_version"),
              std::optional<int64_t>(1));
    EXPECT_EQ(entity.getFieldAsString("tenant_id"),
              std::optional<std::string>("tenant-a"));
    EXPECT_EQ(entity.getFieldAsString("run_id"),
              std::optional<std::string>("run-001"));
    EXPECT_EQ(entity.getFieldAsString("dataset_collection"),
              std::optional<std::string>("sales"));
    EXPECT_EQ(entity.getFieldAsString("dataset_revision_ref"),
              std::optional<std::string>("trusted-revision-17"));
    EXPECT_EQ(entity.getFieldAsString("status"),
              std::optional<std::string>("QUEUED"));
    EXPECT_FALSE(entity.hasField("payload"));

    const auto other_tenant = store_->getTrainingRun({"tenant-b", "run-001"});
    EXPECT_EQ(other_tenant.status, ModelArtifactStore::TrainingRunReadStatus::NotFound);
    EXPECT_FALSE(other_tenant.run);
    ASSERT_EQ(store_->createTrainingRun({"tenant-b", "run-001"}, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Created);
    const auto tenant_a_record = store_->getTrainingRun(identity);
    const auto tenant_b_record = store_->getTrainingRun({"tenant-b", "run-001"});
    ASSERT_EQ(tenant_a_record.status, ModelArtifactStore::TrainingRunReadStatus::Found);
    ASSERT_EQ(tenant_b_record.status, ModelArtifactStore::TrainingRunReadStatus::Found);
    ASSERT_TRUE(tenant_a_record.run);
    ASSERT_TRUE(tenant_b_record.run);
    EXPECT_EQ(tenant_a_record.run->identity.tenant_id, "tenant-a");
    EXPECT_EQ(tenant_b_record.run->identity.tenant_id, "tenant-b");

    EXPECT_EQ(store_->transitionTrainingRun(
                  identity, JobStatus::Queued, JobStatus::Running),
              ModelArtifactStore::TrainingRunTransitionStatus::Updated);
    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);

    const auto restored = store_->getTrainingRun(identity);
    ASSERT_EQ(restored.status, ModelArtifactStore::TrainingRunReadStatus::Found);
    ASSERT_TRUE(restored.run);
    EXPECT_EQ(restored.run->identity.tenant_id, identity.tenant_id);
    EXPECT_EQ(restored.run->dataset.collection, dataset.collection);
    EXPECT_EQ(restored.run->dataset.revision, dataset.revision);
    EXPECT_EQ(restored.run->status, JobStatus::Running);
    EXPECT_GE(restored.run->updated_at_unix_ms, restored.run->created_at_unix_ms);
}

TEST_F(ModelArtifactStoreTest, IdempotentTrainingRunCreationSurvivesTransitionAndRestart) {
    using Create = ModelArtifactStore::TrainingRunCreateStatus;
    using Transition = ModelArtifactStore::TrainingRunTransitionStatus;
    using themis::training::JobStatus;
    const TrainingRunIdentity identity{"tenant-a", "request-001"};
    const InternalDatasetRevisionRef dataset{"sales", "revision-1"};

    ASSERT_EQ(store_->createTrainingRun(identity, dataset), Create::Created);
    EXPECT_EQ(store_->createTrainingRun(identity, dataset), Create::Unchanged);
    EXPECT_EQ(store_->createTrainingRun(identity, {"sales", "revision-2"}),
              Create::Conflict);
    EXPECT_EQ(store_->createTrainingRun(identity, {"other", "revision-1"}),
              Create::Conflict);
    EXPECT_EQ(store_->createTrainingRun(identity, {"", "revision-1"}),
              Create::InvalidInput);
    EXPECT_EQ(store_->createTrainingRun({"tenant-b", "request-001"}, dataset),
              Create::Created);
    ASSERT_EQ(store_->transitionTrainingRun(identity, JobStatus::Queued, JobStatus::Running),
              Transition::Updated);

    store_.reset();
    db_.reset();
    ASSERT_TRUE(openDatabase());
    store_ = std::make_unique<ModelArtifactStore>(db_, 1024, 2);
    EXPECT_EQ(store_->createTrainingRun(identity, dataset), Create::Unchanged);
    const auto restored = store_->getTrainingRun(identity);
    ASSERT_TRUE(restored.run);
    EXPECT_EQ(restored.run->status, JobStatus::Running);
}

TEST_F(ModelArtifactStoreTest, ListsTrainingRunsInBoundedTenantScopedPages) {
    const InternalDatasetRevisionRef dataset{"events", "internal-revision-1"};
    for (const auto& run_id : {"run-001", "run-002", "run-003"}) {
        ASSERT_EQ(store_->createTrainingRun(
                      TrainingRunIdentity{"tenant-a", run_id}, dataset),
                  ModelArtifactStore::TrainingRunCreateStatus::Created);
    }
    ASSERT_EQ(store_->createTrainingRun(
                  TrainingRunIdentity{"tenant-b", "run-001"}, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Created);

    const auto first_page = store_->listTrainingRuns("tenant-a", 2);
    ASSERT_EQ(first_page.status, ModelArtifactStore::TrainingRunListStatus::Ok);
    ASSERT_EQ(first_page.runs.size(), 2U);
    ASSERT_FALSE(first_page.next_cursor.empty());
    EXPECT_EQ(first_page.runs[0].identity.run_id, "run-001");
    EXPECT_EQ(first_page.runs[1].identity.run_id, "run-002");

    const auto second_page =
        store_->listTrainingRuns("tenant-a", 2, first_page.next_cursor);
    ASSERT_EQ(second_page.status, ModelArtifactStore::TrainingRunListStatus::Ok);
    ASSERT_EQ(second_page.runs.size(), 1U);
    EXPECT_TRUE(second_page.next_cursor.empty());
    EXPECT_EQ(second_page.runs.front().identity.run_id, "run-003");
    EXPECT_EQ(second_page.runs.front().identity.tenant_id, "tenant-a");

    const auto other_tenant = store_->listTrainingRuns("tenant-b", 2);
    ASSERT_EQ(other_tenant.status, ModelArtifactStore::TrainingRunListStatus::Ok);
    ASSERT_EQ(other_tenant.runs.size(), 1U);
    EXPECT_EQ(other_tenant.runs.front().identity.run_id, "run-001");
    EXPECT_EQ(other_tenant.runs.front().identity.tenant_id, "tenant-b");

    EXPECT_EQ(store_->listTrainingRuns("tenant-a", 3).status,
              ModelArtifactStore::TrainingRunListStatus::InvalidInput);
    EXPECT_EQ(store_->listTrainingRuns("tenant-a", 2, "not-a-cursor").status,
              ModelArtifactStore::TrainingRunListStatus::InvalidInput);
    EXPECT_EQ(store_->listTrainingRuns(
                  "tenant-b", 2, first_page.next_cursor).status,
              ModelArtifactStore::TrainingRunListStatus::InvalidInput);
}

TEST_F(ModelArtifactStoreTest, CorruptTrainingRunListingReturnsNoPartialPage) {
    const InternalDatasetRevisionRef dataset{"events", "internal-revision-1"};
    ASSERT_EQ(store_->createTrainingRun(
                  TrainingRunIdentity{"tenant-a", "run-001"}, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Created);
    ASSERT_EQ(store_->createTrainingRun(
                  TrainingRunIdentity{"tenant-a", "run-002"}, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Created);
    ASSERT_TRUE(db_->put(
        trainingRunKey({"tenant-a", "run-002"}),
        std::vector<uint8_t>{0x01, 0x02}));
    EXPECT_EQ(store_->createTrainingRun({"tenant-a", "run-002"}, dataset),
              ModelArtifactStore::TrainingRunCreateStatus::Corrupt);

    const auto page = store_->listTrainingRuns("tenant-a", 2);
    EXPECT_EQ(page.status, ModelArtifactStore::TrainingRunListStatus::Corrupt);
    EXPECT_TRUE(page.runs.empty());
    EXPECT_TRUE(page.next_cursor.empty());
}

TEST_F(ModelArtifactStoreTest, TrainingRunTransitionsAreRestrictedAndCompareAndSwapped) {
    using themis::training::JobStatus;
    const InternalDatasetRevisionRef dataset{"events", "internal-snapshot-5"};
    const auto create = [&](std::string run_id) {
        return store_->createTrainingRun(
            TrainingRunIdentity{"tenant-a", std::move(run_id)}, dataset);
    };
    const auto transition = [&](std::string run_id,
                                JobStatus expected,
                                JobStatus desired) {
        return store_->transitionTrainingRun(
            TrainingRunIdentity{"tenant-a", std::move(run_id)}, expected, desired);
    };
    using Transition = ModelArtifactStore::TrainingRunTransitionStatus;

    ASSERT_EQ(create("queued-running"), ModelArtifactStore::TrainingRunCreateStatus::Created);
    EXPECT_EQ(transition("queued-running", JobStatus::Queued, JobStatus::Completed),
              Transition::InvalidTransition);
    EXPECT_EQ(transition("queued-running", JobStatus::Queued, JobStatus::Failed),
              Transition::InvalidTransition);
    EXPECT_EQ(transition("queued-running", JobStatus::Queued, JobStatus::Running),
              Transition::Updated);
    EXPECT_EQ(transition("queued-running", JobStatus::Queued, JobStatus::Failed),
              Transition::Conflict);
    EXPECT_EQ(transition("queued-running", JobStatus::Running, JobStatus::Queued),
              Transition::InvalidTransition);
    EXPECT_EQ(transition("queued-running", JobStatus::Running, JobStatus::Completed),
              Transition::Updated);
    EXPECT_EQ(transition("queued-running", JobStatus::Completed, JobStatus::Failed),
              Transition::InvalidTransition);

    ASSERT_EQ(create("queued-cancelled"), ModelArtifactStore::TrainingRunCreateStatus::Created);
    EXPECT_EQ(transition("queued-cancelled", JobStatus::Queued, JobStatus::Cancelled),
              Transition::Updated);
    EXPECT_EQ(transition("queued-cancelled", JobStatus::Cancelled, JobStatus::Running),
              Transition::InvalidTransition);

    ASSERT_EQ(create("running-failed"), ModelArtifactStore::TrainingRunCreateStatus::Created);
    ASSERT_EQ(transition("running-failed", JobStatus::Queued, JobStatus::Running),
              Transition::Updated);
    EXPECT_EQ(transition("running-failed", JobStatus::Running, JobStatus::Failed),
              Transition::Updated);

    ASSERT_EQ(create("running-cancelled"), ModelArtifactStore::TrainingRunCreateStatus::Created);
    ASSERT_EQ(transition("running-cancelled", JobStatus::Queued, JobStatus::Running),
              Transition::Updated);
    EXPECT_EQ(transition("running-cancelled", JobStatus::Running, JobStatus::Cancelled),
              Transition::Updated);
}

TEST_F(ModelArtifactStoreTest, CorruptTargetsCannotBePromoted) {
    const ModelArtifactIdentity identity{"tenant-a", "automl", "risk", "v1"};
    const ModelArtifactAliasIdentity alias{"tenant-a", "automl", "risk", "production"};
    ASSERT_EQ(store_->put(identity, "data"), ModelArtifactStore::PutStatus::Stored);
    const auto key = artifactKey(identity);
    const auto bytes = db_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    entity.setField("payload", toBytes("bad!"));
    ASSERT_TRUE(db_->put(key, entity.serialize()));

    EXPECT_EQ(store_->promoteAlias(alias, "v1", std::nullopt),
              ModelArtifactStore::AliasPromoteStatus::Corrupt);
    EXPECT_EQ(store_->getAlias(alias, 1024).status,
              ModelArtifactStore::AliasReadStatus::NotFound);
}

} // namespace
