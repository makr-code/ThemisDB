/**
 * @file test_dual_read_validator.cpp
 * @brief Focused contracts for fail-closed dual-read validation.
 */

#include <gtest/gtest.h>

#include <chrono>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "retrieval/dual_read_validator.h"

using namespace themis::retrieval;

namespace {

QueryOutcome Complete(std::vector<RetrievalResult> results) {
  return {QueryState::kComplete, std::move(results), ""};
}

RetrievalResult Result(std::string id, int rank, double score = 0.5) {
  return {std::move(id), score, rank};
}

}  // namespace

TEST(DualReadValidatorTest, DetectsRegressionAndAcceptsSmallVariance) {
  RetrievalMetrics current{0.80, 0.75, 0.90, 0, 0};
  RetrievalMetrics previous{0.85, 0.78, 0.92, 0, 0};
  EXPECT_TRUE(current.HasRegression(previous, 2.0));

  current.recall_at_10 = 0.84;
  current.ndcg_at_10 = 0.77;
  current.mrr_at_10 = 0.91;
  EXPECT_FALSE(current.HasRegression(previous, 2.0));

  RetrievalMetrics exact_boundary{0.83, 0.76, 0.90, 0, 0};
  RetrievalMetrics exact_baseline{0.85, 0.78, 0.92, 0, 0};
  EXPECT_FALSE(exact_boundary.HasRegression(exact_baseline, 2.0));
}

TEST(DualReadValidatorTest, ComputesBothSidesAndSignedDeltas) {
  DualReadValidator validator(
      "current-v2", "previous-v1",
      [](const std::string& path, const std::string&, size_t) {
        if (path == "current-v2") {
          return Complete({Result("doc1", 1), Result("doc3", 2)});
        }
        return Complete({Result("doc3", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1", "doc3"}}});

  const auto validation = validator.ValidateQuery("query1");
  ASSERT_EQ(validation.state, ValidationState::kComplete);
  EXPECT_DOUBLE_EQ(validation.metrics.recall_at_10, 1.0);
  EXPECT_DOUBLE_EQ(validation.metrics.ndcg_at_10, 1.0);
  EXPECT_DOUBLE_EQ(validation.previous_metrics.recall_at_10, 0.5);
  EXPECT_NEAR(validation.previous_metrics.ndcg_at_10, 0.613147, 1e-5);
  ASSERT_EQ(validation.metric_deltas.size(), 3u);
  EXPECT_NEAR(validation.metric_deltas[0], -0.5, 1e-12);
  EXPECT_TRUE(validation.metric_deltas[1] < 0.0);
}

TEST(DualReadValidatorTest, CanonicalizesDuplicateJudgments) {
  DualReadValidator validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1", "doc1"}}});

  const auto validation = validator.ValidateQuery("query1");
  ASSERT_EQ(validation.state, ValidationState::kComplete);
  EXPECT_EQ(validation.metrics.total_relevant, 1u);
  EXPECT_DOUBLE_EQ(validation.metrics.recall_at_10, 1.0);
}

TEST(DualReadValidatorTest, RejectsMalformedDuplicateResults) {
  DualReadValidator validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return Complete({Result("doc1", 1), Result("doc1", 2)});
      });
  validator.SetGroundTruth({{"query1", {"doc1"}}});

  const auto validation = validator.ValidateQuery("query1");
  EXPECT_EQ(validation.state, ValidationState::kInvalid);
  EXPECT_EQ(validation.current.state, QueryState::kMalformed);
  EXPECT_NE(validation.diagnostic.find("duplicate"), std::string::npos);
}

TEST(DualReadValidatorTest, RejectsInvalidScoresRanksAndTopK) {
  DualReadValidator score_validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return Complete(
            {Result("doc1", 1, std::numeric_limits<double>::quiet_NaN())});
      });
  score_validator.SetGroundTruth({{"query1", {"doc1"}}});
  EXPECT_EQ(score_validator.ValidateQuery("query1").state,
            ValidationState::kInvalid);

  DualReadValidator rank_validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return Complete({Result("doc1", 2)});
      });
  rank_validator.SetGroundTruth({{"query1", {"doc1"}}});
  EXPECT_EQ(rank_validator.ValidateQuery("query1").state,
            ValidationState::kInvalid);

  EXPECT_EQ(rank_validator.ValidateQuery("", 10).state, ValidationState::kInvalid);
  EXPECT_EQ(rank_validator.ValidateQuery("query1", 0).state,
            ValidationState::kInvalid);
  EXPECT_EQ(rank_validator.ValidateQuery(
                "query1", DualReadValidator::kMaxTopK + 1).state,
            ValidationState::kInvalid);

  DualReadValidator invalid_paths(
      "", "previous",
      [](const std::string&, const std::string&, size_t) {
        return Complete({});
      });
  invalid_paths.SetGroundTruth({{"query1", {"doc1"}}});
  EXPECT_EQ(invalid_paths.ValidateQuery("query1").state,
            ValidationState::kInvalid);
}

TEST(DualReadValidatorTest, DistinguishesMissingJudgedEmptyAndUnavailable) {
  DualReadValidator validator("current", "previous");
  EXPECT_EQ(validator.ValidateQuery("missing").state,
            ValidationState::kDegraded);
  EXPECT_FALSE(validator.ValidateQuery("missing").ground_truth_found);

  validator.SetGroundTruth({{"judged-empty", {}}});
  const auto empty = validator.ValidateQuery("judged-empty");
  EXPECT_EQ(empty.state, ValidationState::kDegraded);
  EXPECT_TRUE(empty.ground_truth_found);

  DualReadValidator unavailable(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return QueryOutcome{QueryState::kTimeout, {}, "deadline"};
      });
  unavailable.SetGroundTruth({{"query1", {"doc1"}}});
  const auto timed_out = unavailable.ValidateQuery("query1");
  EXPECT_EQ(timed_out.state, ValidationState::kDegraded);
  EXPECT_TRUE(timed_out.metric_deltas.empty());

  DualReadValidator malformed(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        return QueryOutcome{QueryState::kMalformed, {}, "bad provider output"};
      });
  malformed.SetGroundTruth({{"query1", {"doc1"}}});
  EXPECT_EQ(malformed.ValidateQuery("query1").state, ValidationState::kInvalid);
}

TEST(DualReadValidatorTest, HonorsTopKAndNeverRetries) {
  int calls = 0;
  DualReadValidator validator(
      "current", "previous",
      [&calls](const std::string&, const std::string&, size_t top_k) {
        ++calls;
        EXPECT_EQ(top_k, 1u);
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1", "doc2"}}});

  const auto validation = validator.ValidateQuery("query1", 1);
  EXPECT_EQ(validation.state, ValidationState::kComplete);
  EXPECT_EQ(calls, 2);
  EXPECT_DOUBLE_EQ(validation.metrics.recall_at_10, 0.5);
}

TEST(DualReadValidatorTest, CountsRelevantResultsWithinMetricCutoff) {
  DualReadValidator validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t) {
        std::vector<RetrievalResult> results;
        for (int rank = 1; rank <= 11; ++rank) {
          results.push_back(Result("doc" + std::to_string(rank), rank));
        }
        return Complete(std::move(results));
      });
  validator.SetGroundTruth({{"query1", {"doc11"}}});

  const auto validation = validator.ValidateQuery("query1", 11);
  ASSERT_EQ(validation.state, ValidationState::kComplete);
  EXPECT_EQ(validation.metrics.relevant_count, 0u);
  EXPECT_DOUBLE_EQ(validation.metrics.recall_at_10, 0.0);
}

TEST(DualReadValidatorTest, BatchStopsOnFailureWithoutPartialAggregate) {
  int calls = 0;
  DualReadValidator validator(
      "current", "previous",
      [&calls](const std::string&, const std::string&, size_t) {
        ++calls;
        return calls <= 2
                   ? Complete({Result("doc1", 1)})
                   : QueryOutcome{QueryState::kUnavailable, {}, "offline"};
      });
  validator.SetGroundTruth({{"query1", {"doc1"}},
                            {"query2", {"doc1"}},
                            {"query3", {"doc1"}}});

  const auto batch =
      validator.ValidateQueryBatch({"query1", "query2", "query3"});
  EXPECT_EQ(batch.state, ValidationState::kDegraded);
  EXPECT_EQ(batch.failed_query_index, 1u);
  EXPECT_EQ(batch.completed_query_count, 1u);
  EXPECT_EQ(calls, 3);
  EXPECT_DOUBLE_EQ(batch.aggregate_metrics.recall_at_10, 0.0);
  EXPECT_DOUBLE_EQ(batch.aggregate_metrics.ndcg_at_10, 0.0);
  EXPECT_DOUBLE_EQ(batch.aggregate_metrics.mrr_at_10, 0.0);
  EXPECT_EQ(batch.aggregate_metrics.relevant_count, 0u);
  EXPECT_EQ(batch.aggregate_metrics.total_relevant, 0u);
}

TEST(DualReadValidatorTest, EmptyAndOversizedBatchesFailClosed) {
  DualReadValidator validator("current", "previous");
  EXPECT_EQ(validator.ValidateQueryBatch({}).state, ValidationState::kInvalid);

  std::vector<std::string> queries(DualReadValidator::kMaxBatchQueries + 1,
                                   "query");
  EXPECT_EQ(validator.ValidateQueryBatch(queries).state,
            ValidationState::kInvalid);
}

TEST(DualReadValidatorTest, StopsWhenRetainedResultsReachSafetyBound) {
  DualReadValidator validator(
      "current", "previous",
      [](const std::string&, const std::string&, size_t top_k) {
        std::vector<RetrievalResult> results;
        results.reserve(top_k);
        for (size_t index = 0; index < top_k; ++index) {
          results.push_back(
              Result("doc" + std::to_string(index), static_cast<int>(index + 1)));
        }
        return Complete(std::move(results));
      });

  std::map<std::string, std::vector<std::string>> judgments;
  std::vector<std::string> queries;
  for (size_t index = 0; index < 101; ++index) {
    const auto query = "query" + std::to_string(index);
    queries.push_back(query);
    judgments[query] = {"doc0"};
  }
  validator.SetGroundTruth(judgments);

  const auto batch = validator.ValidateQueryBatch(queries, 1000);
  EXPECT_EQ(batch.state, ValidationState::kDegraded);
  EXPECT_EQ(batch.failed_query_index, 100u);
  EXPECT_EQ(batch.completed_query_count, 100u);
  EXPECT_EQ(batch.query_results.size(), 100u);
  EXPECT_NE(batch.diagnostic.find("retained result limit"), std::string::npos);
  EXPECT_DOUBLE_EQ(batch.aggregate_metrics.recall_at_10, 0.0);
}

TEST(DualReadValidatorTest, InvalidMetricInputsAreRejected) {
  RetrievalMetrics invalid{std::numeric_limits<double>::quiet_NaN(),
                           0.5, 0.5, 0, 0};
  RetrievalMetrics valid{0.5, 0.5, 0.5, 0, 0};
  EXPECT_THROW((void)invalid.HasRegression(valid), std::invalid_argument);
  EXPECT_THROW((void)valid.HasRegression(valid, -1.0), std::invalid_argument);
  EXPECT_THROW((void)invalid.ComputeDeltas(valid), std::invalid_argument);
  EXPECT_THROW((void)valid.ComputeDeltas(RetrievalMetrics{
                   1.1, 0.5, 0.5, 0, 0}),
               std::invalid_argument);
}

TEST(DualReadValidatorTest, GroundTruthCanBeReplaced) {
  DualReadValidator validator("current", "previous");
  validator.SetGroundTruth({{"query1", {"doc1"}}});
  validator.SetGroundTruth({{"query2", {"doc2"}}});

  EXPECT_TRUE(validator.GetGroundTruth("query1").empty());
  EXPECT_EQ(validator.GetGroundTruth("query2"),
            (std::vector<std::string>{"doc2"}));
}

TEST(DualReadValidatorTest, PreCancelledContextSkipsAdapterAndFailsClosed) {
  int calls = 0;
  auto token = std::make_shared<themis::query::QueryCancellationToken>();
  token->cancel();
  DualReadValidator validator(
      "current", "previous",
      [&calls](const std::string&, const std::string&, size_t) {
        ++calls;
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1"}}});

  const auto validation = validator.ValidateQuery(
      "query1", 10, themis::query::RequestContext(token));
  EXPECT_EQ(validation.state, ValidationState::kDegraded);
  EXPECT_EQ(validation.current.state, QueryState::kCancelled);
  EXPECT_EQ(calls, 0);
  EXPECT_TRUE(validation.metric_deltas.empty());
}

TEST(DualReadValidatorTest, CancellationAfterCurrentSideSkipsBaseline) {
  int calls = 0;
  auto token = std::make_shared<themis::query::QueryCancellationToken>();
  DualReadValidator validator("current", "previous");
  validator.SetContextQueryExecutor(
      [&calls, token](const std::string&, const std::string&, size_t,
                      const themis::query::RequestContext& request) {
        ++calls;
        EXPECT_EQ(request.token(), token);
        token->cancel();
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1"}}});

  const auto validation = validator.ValidateQuery(
      "query1", 10, themis::query::RequestContext(token));
  EXPECT_EQ(validation.state, ValidationState::kDegraded);
  EXPECT_EQ(validation.current.state, QueryState::kCancelled);
  EXPECT_EQ(calls, 1);
}

TEST(DualReadValidatorTest, ExpiredDeadlineIsTimeout) {
  int calls = 0;
  DualReadValidator validator(
      "current", "previous",
      [&calls](const std::string&, const std::string&, size_t) {
        ++calls;
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth({{"query1", {"doc1"}}});
  themis::query::RequestContext expired(
      nullptr, themis::query::RequestContext::Clock::now() -
                   std::chrono::milliseconds(1));

  const auto validation = validator.ValidateQuery("query1", 10, expired);
  EXPECT_EQ(validation.state, ValidationState::kDegraded);
  EXPECT_EQ(validation.current.state, QueryState::kTimeout);
  EXPECT_EQ(calls, 0);
}

TEST(DualReadValidatorTest, BatchStopsAtCancellationWithoutPartialAggregate) {
  int calls = 0;
  auto token = std::make_shared<themis::query::QueryCancellationToken>();
  DualReadValidator validator("current", "previous");
  validator.SetContextQueryExecutor(
      [&calls, token](const std::string&, const std::string&, size_t,
                      const themis::query::RequestContext&) {
        ++calls;
        if (calls == 3) {
          token->cancel();
        }
        return Complete({Result("doc1", 1)});
      });
  validator.SetGroundTruth(
      {{"query1", {"doc1"}}, {"query2", {"doc1"}}, {"query3", {"doc1"}}});

  const auto batch = validator.ValidateQueryBatch(
      {"query1", "query2", "query3"}, 10,
      themis::query::RequestContext(token));
  EXPECT_EQ(batch.state, ValidationState::kDegraded);
  EXPECT_EQ(batch.failed_query_index, 1u);
  EXPECT_EQ(batch.completed_query_count, 1u);
  EXPECT_EQ(batch.query_results.size(), 2u);
  EXPECT_EQ(calls, 3);
  EXPECT_DOUBLE_EQ(batch.aggregate_metrics.recall_at_10, 0.0);
}

TEST(DualReadValidatorTest, IdentityMismatchIsDegradedAndNeverMeasured) {
  DualReadValidator validator("current-v1", "previous-v1");
  validator.SetContextQueryExecutor(
      [](const std::string& index, const std::string&, size_t,
         const themis::query::RequestContext&) {
        QueryOutcome outcome =
            Complete({Result("doc1", 1)});
        outcome.identity = {index, index == "current-v1" ? "gen-wrong" : "gen-0",
                            "corpus-1", "model-1"};
        return outcome;
      });
  validator.SetExpectedIndexIdentities(
      {"current-v1", "gen-1", "corpus-1", "model-1"},
      {"previous-v1", "gen-0", "corpus-1", "model-1"});
  validator.SetGroundTruth(
      {{"query1", {"doc1"}}}, {"judgments-v1", "sha256:judgment"});

  const auto validation = validator.ValidateQuery("query1");
  EXPECT_EQ(validation.state, ValidationState::kDegraded);
  EXPECT_NE(validation.diagnostic.find("identity"), std::string::npos);
  EXPECT_EQ(validation.expected_current_identity.generation, "gen-1");
  EXPECT_EQ(validation.judgment_identity.judgment_version, "judgments-v1");
  EXPECT_TRUE(validation.metric_deltas.empty());
}
