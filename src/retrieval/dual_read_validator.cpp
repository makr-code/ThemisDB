/**
 * @file dual_read_validator.cpp
 * @brief Bounded, fail-closed dual-read quality validation.
 */

#include "retrieval/dual_read_validator.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace themis::retrieval {
namespace {

void ValidateMetricInputs(const RetrievalMetrics& metrics) {
  const auto valid = [](double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
  };
  if (!valid(metrics.recall_at_10) || !valid(metrics.ndcg_at_10) ||
      !valid(metrics.mrr_at_10)) {
    throw std::invalid_argument("Retrieval metrics must be finite and within [0, 1]");
  }
}

bool ValidateResults(const std::vector<RetrievalResult>& results, size_t top_k,
                     std::string& diagnostic) {
  if (results.size() > top_k) {
    diagnostic = "query adapter returned more results than top_k";
    return false;
  }

  std::unordered_set<std::string> ids;
  for (size_t index = 0; index < results.size(); ++index) {
    const auto& result = results[index];
    if (result.document_id.empty()) {
      diagnostic = "query adapter returned an empty document id";
      return false;
    }
    if (!ids.insert(result.document_id).second) {
      diagnostic = "query adapter returned a duplicate document id";
      return false;
    }
    if (!std::isfinite(result.relevance_score) || result.relevance_score < 0.0 ||
        result.relevance_score > 1.0) {
      diagnostic = "query adapter returned a non-finite or out-of-range score";
      return false;
    }
    if (result.rank != static_cast<int>(index + 1)) {
      diagnostic = "query adapter result ranks must match vector position";
      return false;
    }
  }
  return true;
}

std::vector<std::string> DistinctJudgments(
    const std::vector<std::string>& judgments, bool& valid) {
  std::vector<std::string> distinct;
  std::unordered_set<std::string> ids;
  distinct.reserve(judgments.size());
  for (const auto& id : judgments) {
    if (id.empty()) {
      valid = false;
      continue;
    }
    if (ids.insert(id).second) {
      distinct.push_back(id);
    }
  }
  return distinct;
}

}  // namespace

bool RetrievalMetrics::HasRegression(const RetrievalMetrics& other,
                                     double tolerance_pp) const {
  ValidateMetricInputs(*this);
  ValidateMetricInputs(other);
  if (!std::isfinite(tolerance_pp) || tolerance_pp < 0.0) {
    throw std::invalid_argument("Regression tolerance must be finite and non-negative");
  }

  const double tolerance = tolerance_pp / 100.0;
  constexpr double kComparisonEpsilon = 1e-12;
  return other.recall_at_10 - recall_at_10 > tolerance + kComparisonEpsilon ||
         other.ndcg_at_10 - ndcg_at_10 > tolerance + kComparisonEpsilon ||
         other.mrr_at_10 - mrr_at_10 > tolerance + kComparisonEpsilon;
}

std::vector<double> RetrievalMetrics::ComputeDeltas(
    const RetrievalMetrics& other) const {
  ValidateMetricInputs(*this);
  ValidateMetricInputs(other);
  return {other.recall_at_10 - recall_at_10,
          other.ndcg_at_10 - ndcg_at_10,
          other.mrr_at_10 - mrr_at_10};
}

DualReadValidator::DualReadValidator(const std::string& current_index_path,
                                     const std::string& previous_index_path,
                                     QueryExecutor query_executor)
    : current_index_path_(current_index_path),
      previous_index_path_(previous_index_path) {
  if (query_executor) {
    query_executor_ =
        [query_executor = std::move(query_executor)](
            const std::string& index, const std::string& query, size_t top_k,
            const themis::query::RequestContext&) {
          return query_executor(index, query, top_k);
        };
  }
}

DualReadValidator::~DualReadValidator() = default;

void DualReadValidator::SetContextQueryExecutor(
    ContextQueryExecutor query_executor) {
  query_executor_ = std::move(query_executor);
}

void DualReadValidator::SetExpectedIndexIdentities(IndexIdentity current,
                                                   IndexIdentity previous) {
  expected_current_identity_ = std::move(current);
  expected_previous_identity_ = std::move(previous);
}

double DualReadValidator::ComputeRecallAtK(
    const std::vector<RetrievalResult>& results,
    const std::vector<std::string>& ground_truth, size_t k) {
  if (ground_truth.empty()) {
    return 0.0;
  }

  const std::unordered_set<std::string> relevant(ground_truth.begin(),
                                                  ground_truth.end());
  size_t found = 0;
  for (size_t index = 0; index < std::min(k, results.size()); ++index) {
    if (relevant.contains(results[index].document_id)) {
      ++found;
    }
  }
  return static_cast<double>(found) /
         static_cast<double>(relevant.size());
}

double DualReadValidator::ComputeNdcgAtK(
    const std::vector<RetrievalResult>& results,
    const std::vector<std::string>& ground_truth, size_t k) {
  if (ground_truth.empty()) {
    return 0.0;
  }

  const std::unordered_set<std::string> relevant(ground_truth.begin(),
                                                  ground_truth.end());
  double dcg = 0.0;
  for (size_t index = 0; index < std::min(k, results.size()); ++index) {
    if (relevant.contains(results[index].document_id)) {
      dcg += 1.0 / std::log2(static_cast<double>(index + 2));
    }
  }

  double idcg = 0.0;
  const auto ideal_count = std::min(k, relevant.size());
  for (size_t index = 0; index < ideal_count; ++index) {
    idcg += 1.0 / std::log2(static_cast<double>(index + 2));
  }
  return idcg == 0.0 ? 0.0 : dcg / idcg;
}

double DualReadValidator::ComputeMrrAtK(
    const std::vector<RetrievalResult>& results,
    const std::vector<std::string>& ground_truth, size_t k) {
  const std::unordered_set<std::string> relevant(ground_truth.begin(),
                                                  ground_truth.end());
  for (size_t index = 0; index < std::min(k, results.size()); ++index) {
    if (relevant.contains(results[index].document_id)) {
      return 1.0 / static_cast<double>(index + 1);
    }
  }
  return 0.0;
}

QueryOutcome DualReadValidator::ExecuteQuery(const std::string& index_path,
                                             const std::string& query,
                                             size_t top_k,
                                             const themis::query::RequestContext&
                                                 request) {
  const auto stopped = request.stopReason();
  if (stopped == themis::query::StopReason::Cancelled) {
    return {QueryState::kCancelled, {}, "request cancelled before query"};
  }
  if (stopped == themis::query::StopReason::DeadlineExceeded) {
    return {QueryState::kTimeout, {}, "request deadline exceeded before query"};
  }
  if (!query_executor_) {
    return {QueryState::kNotConfigured, {},
            "dual-read query adapter is not configured"};
  }

  try {
    auto outcome = query_executor_(index_path, query, top_k, request);
    const auto late_stop = request.stopReason();
    if (late_stop == themis::query::StopReason::Cancelled) {
      return {QueryState::kCancelled, {},
              "request cancelled while adapter was executing"};
    }
    if (late_stop == themis::query::StopReason::DeadlineExceeded) {
      return {QueryState::kTimeout, {},
              "request deadline exceeded while adapter was executing"};
    }
    if (outcome.results.size() > top_k) {
      return {QueryState::kMalformed, {},
              "query adapter returned more results than top_k"};
    }
    return outcome;
  } catch (const std::exception& error) {
    return {QueryState::kUnavailable, {},
            std::string("query adapter threw: ") + error.what()};
  } catch (...) {
    return {QueryState::kUnavailable, {},
            "query adapter threw an unknown exception"};
  }
}

RetrievalMetrics DualReadValidator::ComputeMetrics(
    const std::vector<RetrievalResult>& results,
    const std::vector<std::string>& ground_truth) const {
  RetrievalMetrics metrics;
  metrics.total_relevant = ground_truth.size();

  const std::unordered_set<std::string> relevant(ground_truth.begin(),
                                                  ground_truth.end());
  const auto cutoff = std::min(static_cast<size_t>(10), results.size());
  for (size_t index = 0; index < cutoff; ++index) {
    const auto& result = results[index];
    if (relevant.contains(result.document_id)) {
      ++metrics.relevant_count;
    }
  }
  metrics.recall_at_10 = ComputeRecallAtK(results, ground_truth, 10);
  metrics.ndcg_at_10 = ComputeNdcgAtK(results, ground_truth, 10);
  metrics.mrr_at_10 = ComputeMrrAtK(results, ground_truth, 10);
  return metrics;
}

DualReadValidator::ValidationResult
DualReadValidator::ValidateQueryWithGroundTruth(
    const std::map<std::string, std::vector<std::string>>& ground_truth,
    const RetrievalEvidenceIdentity& judgment_identity,
    const std::string& query, size_t top_k,
    const themis::query::RequestContext& request) {
  ValidationResult result;
  result.expected_current_identity = expected_current_identity_;
  result.expected_previous_identity = expected_previous_identity_;
  result.judgment_identity = judgment_identity;
  if (current_index_path_.empty() || previous_index_path_.empty()) {
    result.diagnostic = "current and previous index identities must be non-empty";
    return result;
  }
  if (query.empty()) {
    result.diagnostic = "query must not be empty";
    return result;
  }
  if (top_k == 0 || top_k > kMaxTopK) {
    result.diagnostic = "top_k is outside the supported range";
    return result;
  }

  const auto judgment = ground_truth.find(query);
  if (judgment == ground_truth.end()) {
    result.state = ValidationState::kDegraded;
    result.diagnostic = "no ground-truth judgment exists for query";
    spdlog::warn("[DualReadValidator] No ground truth cached for query '{}'", query);
    return result;
  }
  result.ground_truth_found = true;

  bool judgment_valid = true;
  const auto distinct_judgments = DistinctJudgments(judgment->second, judgment_valid);
  if (!judgment_valid) {
    result.diagnostic = "ground-truth judgments contain an empty document id";
    return result;
  }
  if (distinct_judgments.empty()) {
    result.state = ValidationState::kDegraded;
    result.diagnostic = "judged-empty ground truth is insufficient for comparison";
    return result;
  }

  result.current = ExecuteQuery(current_index_path_, query, top_k, request);
  if (result.current.state == QueryState::kComplete) {
    result.previous = ExecuteQuery(previous_index_path_, query, top_k, request);
  } else {
    result.previous =
        {QueryState::kNotConfigured, {},
         "baseline query not started after current-side failure"};
  }
  if (result.current.state == QueryState::kMalformed ||
      result.previous.state == QueryState::kMalformed) {
    result.state = ValidationState::kInvalid;
    result.diagnostic =
        result.current.state == QueryState::kMalformed
            ? "current query returned malformed state: " +
                  result.current.diagnostic
            : "previous query returned malformed state: " +
                  result.previous.diagnostic;
    return result;
  }
  if (result.current.state != QueryState::kComplete ||
      result.previous.state != QueryState::kComplete) {
    result.state = ValidationState::kDegraded;
    result.diagnostic =
        result.current.state != QueryState::kComplete
            ? "current query did not complete: " + result.current.diagnostic
            : "previous query did not complete: " + result.previous.diagnostic;
    return result;
  }

  const auto identity_matches = [](const IndexIdentity& expected,
                                   const IndexIdentity& observed) {
    const auto field_matches = [](const std::string& wanted,
                                  const std::string& actual) {
      return wanted.empty() || wanted == actual;
    };
    return field_matches(expected.index_id, observed.index_id) &&
           field_matches(expected.generation, observed.generation) &&
           field_matches(expected.corpus_digest, observed.corpus_digest) &&
           field_matches(expected.model_id, observed.model_id);
  };
  if (!identity_matches(expected_current_identity_, result.current.identity) ||
      !identity_matches(expected_previous_identity_, result.previous.identity)) {
    result.state = ValidationState::kDegraded;
    result.diagnostic = "query adapter identity does not match expected evidence";
    return result;
  }

  std::string current_diagnostic;
  std::string previous_diagnostic;
  if (!ValidateResults(result.current.results, top_k, current_diagnostic) ||
      !ValidateResults(result.previous.results, top_k, previous_diagnostic)) {
    result.state = ValidationState::kInvalid;
    result.diagnostic =
        !current_diagnostic.empty() ? current_diagnostic : previous_diagnostic;
    result.current.state = !current_diagnostic.empty()
                               ? QueryState::kMalformed
                               : result.current.state;
    result.previous.state = !previous_diagnostic.empty()
                                ? QueryState::kMalformed
                                : result.previous.state;
    return result;
  }

  result.metrics =
      ComputeMetrics(result.current.results, distinct_judgments);
  result.previous_metrics =
      ComputeMetrics(result.previous.results, distinct_judgments);
  const auto cutoff = std::min(top_k, static_cast<size_t>(10));
  result.metrics.recall_at_10 =
      ComputeRecallAtK(result.current.results, distinct_judgments, cutoff);
  result.metrics.ndcg_at_10 =
      ComputeNdcgAtK(result.current.results, distinct_judgments, cutoff);
  result.metrics.mrr_at_10 =
      ComputeMrrAtK(result.current.results, distinct_judgments, cutoff);
  result.previous_metrics.recall_at_10 =
      ComputeRecallAtK(result.previous.results, distinct_judgments, cutoff);
  result.previous_metrics.ndcg_at_10 =
      ComputeNdcgAtK(result.previous.results, distinct_judgments, cutoff);
  result.previous_metrics.mrr_at_10 =
      ComputeMrrAtK(result.previous.results, distinct_judgments, cutoff);
  result.metric_deltas = result.metrics.ComputeDeltas(result.previous_metrics);
  result.state = ValidationState::kComplete;
  return result;
}

DualReadValidator::ValidationResult DualReadValidator::ValidateQuery(
    const std::string& query, size_t top_k) {
  return ValidateQuery(query, top_k, themis::query::RequestContext{});
}

DualReadValidator::ValidationResult DualReadValidator::ValidateQuery(
    const std::string& query, size_t top_k,
    const themis::query::RequestContext& request) {
  std::map<std::string, std::vector<std::string>> snapshot;
  RetrievalEvidenceIdentity judgment_identity;
  {
    std::shared_lock lock(ground_truth_mutex_);
    snapshot = ground_truth_cache_;
    judgment_identity = judgment_identity_;
  }
  return ValidateQueryWithGroundTruth(snapshot, judgment_identity, query, top_k,
                                      request);
}

DualReadValidator::BatchValidationResult DualReadValidator::ValidateQueryBatch(
    const std::vector<std::string>& queries, size_t top_k) {
  return ValidateQueryBatch(queries, top_k, themis::query::RequestContext{});
}

DualReadValidator::BatchValidationResult DualReadValidator::ValidateQueryBatch(
    const std::vector<std::string>& queries, size_t top_k,
    const themis::query::RequestContext& request) {
  const auto start = std::chrono::steady_clock::now();
  BatchValidationResult result;
  if (queries.size() > kMaxBatchQueries) {
    result.diagnostic = "query batch exceeds the supported limit";
    return result;
  }

  std::map<std::string, std::vector<std::string>> snapshot;
  RetrievalEvidenceIdentity judgment_identity;
  {
    std::shared_lock lock(ground_truth_mutex_);
    snapshot = ground_truth_cache_;
    judgment_identity = judgment_identity_;
  }

  double recall = 0.0;
  double ndcg = 0.0;
  double mrr = 0.0;
  size_t retained_results = 0;
  for (size_t index = 0; index < queries.size(); ++index) {
    if (request.shouldStop()) {
      result.state = ValidationState::kDegraded;
      result.failed_query_index = index;
      result.diagnostic =
          request.isCancelled() ? "batch cancelled" : "batch deadline exceeded";
      break;
    }
    auto validation = ValidateQueryWithGroundTruth(
        snapshot, judgment_identity, queries[index], top_k, request);
    const auto additional_results =
        validation.current.results.size() + validation.previous.results.size();
    if (additional_results > kMaxRetainedResults - retained_results) {
      result.state = ValidationState::kDegraded;
      result.failed_query_index = index;
      result.diagnostic = "retained result limit exceeded";
      break;
    }
    retained_results += additional_results;
    result.query_results.push_back(validation);

    if (validation.state != ValidationState::kComplete) {
      result.state = validation.state;
      result.failed_query_index = index;
      result.diagnostic = validation.diagnostic;
      break;
    }
    recall += validation.metrics.recall_at_10;
    ndcg += validation.metrics.ndcg_at_10;
    mrr += validation.metrics.mrr_at_10;
    result.aggregate_metrics.relevant_count +=
        validation.metrics.relevant_count;
    result.aggregate_metrics.total_relevant +=
        validation.metrics.total_relevant;
    ++result.completed_query_count;
  }

  if (result.completed_query_count == queries.size() && !queries.empty()) {
    const auto count = static_cast<double>(result.completed_query_count);
    result.aggregate_metrics.recall_at_10 = recall / count;
    result.aggregate_metrics.ndcg_at_10 = ndcg / count;
    result.aggregate_metrics.mrr_at_10 = mrr / count;
    result.state = ValidationState::kComplete;
  } else if (queries.empty()) {
    result.state = ValidationState::kInvalid;
    result.diagnostic = "query batch must not be empty";
  } else if (result.failed_query_index == kMaxBatchQueries) {
    result.state = ValidationState::kDegraded;
    result.diagnostic = "query batch did not complete";
  } else {
    result.aggregate_metrics = {};
  }

  result.total_time = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - start);
  return result;
}

bool DualReadValidator::LookupGroundTruth(
    const std::string& query, std::vector<std::string>& judgments) const {
  std::shared_lock lock(ground_truth_mutex_);
  const auto found = ground_truth_cache_.find(query);
  if (found == ground_truth_cache_.end()) {
    return false;
  }
  judgments = found->second;
  return true;
}

std::vector<std::string> DualReadValidator::GetGroundTruth(
    const std::string& query) const {
  std::vector<std::string> judgments;
  if (!LookupGroundTruth(query, judgments)) {
    spdlog::warn("[DualReadValidator] No ground truth cached for query '{}'", query);
  }
  return judgments;
}

void DualReadValidator::SetGroundTruth(
    const std::map<std::string, std::vector<std::string>>& query_judgments) {
  SetGroundTruth(query_judgments, {});
}

void DualReadValidator::SetGroundTruth(
    const std::map<std::string, std::vector<std::string>>& query_judgments,
    RetrievalEvidenceIdentity identity) {
  std::unique_lock lock(ground_truth_mutex_);
  ground_truth_cache_ = query_judgments;
  judgment_identity_ = std::move(identity);
}

}  // namespace themis::retrieval
