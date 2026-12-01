// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "storage/compaction_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "timeseries/retention.h"
#include "timeseries/timeseries.h"
#include "timeseries/tsstore.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace themis {
namespace {

class Sto08TemporalCorrectness : public ::testing::Test {
protected:
  void SetUp() override {
    auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
    db_path_ = std::filesystem::temp_directory_path() /
               ("themis_sto08_" + std::to_string(suffix));
    ASSERT_TRUE(openStore());
  }

  void TearDown() override {
    store_.reset();
    db_.reset();
    std::filesystem::remove_all(db_path_);
  }

  bool openStore(bool gorilla = true) {
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.enable_blobdb = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    if (!db_->open()) {
      return false;
    }
    TSStore::Config ts_config;
    ts_config.compression = gorilla ? TSStore::CompressionType::Gorilla
                                    : TSStore::CompressionType::None;
    ts_config.late_arrival_window_ms = 1000;
    store_ = std::make_unique<TSStore>(db_->getRawDB(), nullptr, ts_config);
    return true;
  }

  void restartStore(bool gorilla = true) {
    store_.reset();
    db_.reset();
    ASSERT_TRUE(openStore(gorilla));
  }

  static TSStore::DataPoint point(int64_t timestamp, double value = 1.0) {
    return TSStore::DataPoint{"temperature",
                              "sensor-1",
                              timestamp,
                              value,
                              nlohmann::json::object(),
                              nlohmann::json::object()};
  }

  std::filesystem::path db_path_;
  std::unique_ptr<RocksDBWrapper> db_;
  std::unique_ptr<TSStore> store_;
};

TEST_F(Sto08TemporalCorrectness,
       SignedTimestampsSortNumericallyAndHonorBounds) {
  std::vector<TSStore::DataPoint> points{point(-10, -10.0), point(-1, -1.0),
                                         point(0, 0.0), point(2, 2.0)};
  ASSERT_TRUE(store_->putDataPoints(points).has_value());

  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.from_timestamp_ms = std::numeric_limits<int64_t>::min();
  options.to_timestamp_ms = std::numeric_limits<int64_t>::max();
  options.limit = 100;
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), points.size());
  EXPECT_EQ(result->at(0).timestamp_ms, -10);
  EXPECT_EQ(result->at(1).timestamp_ms, -1);
  EXPECT_EQ(result->at(2).timestamp_ms, 0);
  EXPECT_EQ(result->at(3).timestamp_ms, 2);
}

TEST_F(Sto08TemporalCorrectness, SeriesComponentsCannotAliasByDelimiter) {
  auto invalid_metric = point(10);
  invalid_metric.metric = "temperature:room";
  EXPECT_FALSE(store_->putDataPoint(invalid_metric).has_value());

  auto invalid_entity = point(10);
  invalid_entity.entity = "sensor:west";
  EXPECT_FALSE(store_->putDataPoint(invalid_entity).has_value());
}

TEST_F(Sto08TemporalCorrectness,
       LargeAggregationWindowIsNotTruncatedByQueryDefault) {
  restartStore(false);
  constexpr size_t point_count = 1500;
  std::vector<TSStore::DataPoint> points;
  points.reserve(point_count);
  for (size_t i = 0; i < point_count; ++i) {
    points.push_back(point(static_cast<int64_t>(i), static_cast<double>(i)));
  }
  ASSERT_TRUE(store_->putDataPoints(points).has_value());

  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.from_timestamp_ms = 0;
  options.to_timestamp_ms = static_cast<int64_t>(point_count);
  options.limit = std::numeric_limits<size_t>::max();
  auto aggregate = store_->aggregateOptimized(options, false);
  ASSERT_TRUE(aggregate.has_value()) << aggregate.error().message();
  EXPECT_EQ(aggregate->count, point_count);
  EXPECT_DOUBLE_EQ(aggregate->min, 0.0);
  EXPECT_DOUBLE_EQ(aggregate->max, static_cast<double>(point_count - 1));
}

TEST_F(Sto08TemporalCorrectness,
       RejectedBatchDoesNotAdvanceWatermarkOrPartialCommit) {
  restartStore(false);
  ASSERT_TRUE(store_->putDataPoint(point(10'000)).has_value());
  std::vector<TSStore::DataPoint> batch{point(12'000, 2.0), point(8'999, 3.0)};

  EXPECT_FALSE(store_->putDataPoints(batch).has_value());
  ASSERT_TRUE(store_->putDataPoint(point(10'001, 4.0)).has_value());

  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.limit = 10;
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), 2u);
  EXPECT_EQ(result->at(0).timestamp_ms, 10'000);
  EXPECT_EQ(result->at(1).timestamp_ms, 10'001);
}

TEST_F(Sto08TemporalCorrectness,
       ConcurrentAcknowledgedIngestHasNoLossOrOrdering) {
  restartStore(false);
  auto config = store_->getConfig();
  config.late_arrival_window_ms = 0;
  store_->setConfig(config);
  constexpr int producer_count = 8;
  constexpr int points_per_producer = 100;
  std::atomic<size_t> acknowledged{0};

  std::vector<std::thread> producers;
  for (int producer = 0; producer < producer_count; ++producer) {
    producers.emplace_back([&, producer] {
      for (int i = 0; i < points_per_producer; ++i) {
        const int64_t timestamp =
            static_cast<int64_t>(i * producer_count + producer);
        if (store_
                ->putDataPoint(point(timestamp, static_cast<double>(timestamp)))
                .has_value()) {
          acknowledged.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  for (auto &producer : producers) {
    producer.join();
  }
  ASSERT_EQ(acknowledged.load(), producer_count * points_per_producer);

  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.from_timestamp_ms = 0;
  options.to_timestamp_ms = std::numeric_limits<int64_t>::max();
  options.limit = std::numeric_limits<size_t>::max();
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), acknowledged.load());
  for (size_t i = 0; i < result->size(); ++i) {
    EXPECT_EQ(result->at(i).timestamp_ms, static_cast<int64_t>(i));
  }
}

TEST_F(Sto08TemporalCorrectness,
       RestartAndCompactionPreserveAcknowledgedPoints) {
  restartStore(false);
  for (int64_t i = 0; i < 32; ++i) {
    ASSERT_TRUE(
        store_->putDataPoint(point(i, static_cast<double>(i))).has_value());
  }
  auto compaction = db_->compactRange("", "");
  ASSERT_TRUE(compaction.has_value()) << compaction.error().message();

  restartStore(false);
  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.from_timestamp_ms = 0;
  options.to_timestamp_ms = 31;
  options.limit = 100;
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), 32u);
  EXPECT_EQ(result->front().timestamp_ms, 0);
  EXPECT_EQ(result->back().timestamp_ms, 31);
}

TEST_F(Sto08TemporalCorrectness,
       CompactionFailureIsExplicitAndDoesNotClaimSuccess) {
  auto shared_db = std::shared_ptr<RocksDBWrapper>(
      db_.release(), [](RocksDBWrapper *wrapper) { delete wrapper; });
  CompactionManager manager(shared_db);
  ASSERT_TRUE(store_->putDataPoint(point(5)).has_value());
  shared_db->close();

  auto result = manager.compactAll();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(manager.stats().manual_compactions, 0u);

  store_.reset();
  shared_db.reset();
  ASSERT_TRUE(openStore(false));
  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.limit = 10;
  auto recovered = store_->queryStrict(options);
  ASSERT_TRUE(recovered.has_value()) << recovered.error().message();
  ASSERT_EQ(recovered->size(), 1u);
  EXPECT_EQ(recovered->front().timestamp_ms, 5);
}

TEST_F(Sto08TemporalCorrectness,
       CompressedRetentionSplitsAtExactBoundaryAndSurvivesRestart) {
  std::vector<TSStore::DataPoint> points{point(1000, 1.0), point(1100, 2.0),
                                         point(1200, 3.0)};
  ASSERT_TRUE(store_->putDataPoints(points).has_value());
  EXPECT_EQ(store_->deleteOldDataForMetric("temperature", 1100), 1u);

  restartStore(true);
  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.from_timestamp_ms = 0;
  options.to_timestamp_ms = 2000;
  options.limit = 100;
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), 2u);
  EXPECT_EQ(result->at(0).timestamp_ms, 1100);
  EXPECT_EQ(result->at(1).timestamp_ms, 1200);
}

TEST_F(Sto08TemporalCorrectness,
       CompressedRetentionMergesDestinationChunkWithoutLoss) {
  ASSERT_TRUE(store_
                  ->putDataPoints(
                      {point(1000, 1.0), point(1100, 2.0), point(1200, 3.0)})
                  .has_value());
  ASSERT_TRUE(store_
                  ->putDataPoints(
                      {point(1100, 5.0), point(1150, 6.0), point(1200, 7.0)})
                  .has_value());

  EXPECT_EQ(store_->deleteOldDataForMetric("temperature", 1100), 1u);
  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.limit = 100;
  const auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  ASSERT_EQ(result->size(), 3u);
  EXPECT_EQ(result->at(0).timestamp_ms, 1100);
  EXPECT_EQ(result->at(1).timestamp_ms, 1150);
  EXPECT_EQ(result->at(2).timestamp_ms, 1200);
}

TEST_F(Sto08TemporalCorrectness, DisabledRetentionPolicyLeavesAllPoints) {
  restartStore(false);
  ASSERT_TRUE(store_->putDataPoint(point(1)).has_value());
  RetentionPolicy policy;
  policy.per_metric["temperature"] = std::chrono::seconds::zero();
  RetentionManager retention(store_.get(), std::move(policy));

  EXPECT_EQ(retention.apply(), 0u);
  TSStore::QueryOptions options;
  options.metric = "temperature";
  options.entity = "sensor-1";
  options.limit = 10;
  auto result = store_->queryStrict(options);
  ASSERT_TRUE(result.has_value()) << result.error().message();
  EXPECT_EQ(result->size(), 1u);
}

TEST_F(Sto08TemporalCorrectness,
       LegacyDescendingQueryNeverReturnsAboveUpperBound) {
  TimeSeriesStore legacy(db_->getRawDB());
  TimeSeriesStore::DataPoint p;
  for (int64_t timestamp : {100LL, 200LL, 300LL}) {
    p.timestamp_ms = timestamp;
    p.value = static_cast<double>(timestamp);
    ASSERT_TRUE(legacy.put("legacy", "sensor", p));
  }

  TimeSeriesStore::RangeQuery range;
  range.from_ms = 100;
  range.to_ms = 200;
  range.descending = true;
  range.limit = 10;
  const auto result = legacy.query("legacy", "sensor", range);
  ASSERT_EQ(result.size(), 2u);
  EXPECT_EQ(result[0].timestamp_ms, 200);
  EXPECT_EQ(result[1].timestamp_ms, 100);
}

} // namespace
} // namespace themis
