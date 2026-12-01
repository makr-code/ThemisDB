/**
 * @file dual_read_validator.h
 * @brief Bounded query-time validation contract for retrieval index canaries.
 *
 * The validator evaluates results supplied by an owning query adapter. It does
 * not implement an index or silently promote a baseline: an absent adapter or
 * failed side is reported as degraded and never as measured zero quality.
 */

#pragma once

#include "query/request_context.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

namespace themis::retrieval {

/**
 * @brief A single result in ranked retrieval output.
 *
 * `rank` is one-based and must equal the result's vector position plus one.
 * `relevance_score` must be finite and in [0, 1].
 */
struct RetrievalResult {
  std::string document_id;
  double relevance_score{0.0};
  int rank{0};

  bool operator==(const RetrievalResult& other) const {
    return document_id == other.document_id;
  }
};

enum class QueryState {
  kComplete,
  kUnavailable,
  kTimeout,
  kCancelled,
  kDenied,
  kMalformed,
  kNotConfigured
};

/// @brief Per-side query output. Failed reads contain diagnostics, not metrics.
struct QueryOutcome {
  struct Identity {
    std::string index_id;
    std::string generation;
    std::string corpus_digest;
    std::string model_id;
  } identity;

  QueryOutcome() = default;
  QueryOutcome(QueryState state_value,
               std::vector<RetrievalResult> result_values,
               std::string diagnostic_value, Identity identity_value = {})
      : identity(std::move(identity_value)),
        state(state_value),
        results(std::move(result_values)),
        diagnostic(std::move(diagnostic_value)) {}

  QueryState state{QueryState::kNotConfigured};
  std::vector<RetrievalResult> results;
  std::string diagnostic;
};

struct RetrievalEvidenceIdentity {
  std::string judgment_version;
  std::string judgment_digest;
};

using IndexIdentity = QueryOutcome::Identity;

/**
 * @brief Quality metrics for one result set.
 *
 * All metric values must be finite and normalized to [0, 1].
 */
struct RetrievalMetrics {
  double recall_at_10{0.0};
  double ndcg_at_10{0.0};
  double mrr_at_10{0.0};
  size_t relevant_count{0};
  size_t total_relevant{0};

  /**
   * @brief Check whether a baseline exceeds this result beyond tolerance.
   * @param other Valid baseline metrics.
   * @param tolerance_pp Non-negative, finite tolerance in percentage points.
   * @return True when any normalized metric regresses by more than tolerance.
   * @throws std::invalid_argument for non-finite/out-of-range values or a
   *         negative/non-finite tolerance.
   */
  [[nodiscard]] bool HasRegression(const RetrievalMetrics& other,
                                   double tolerance_pp = 2.0) const;

  /**
   * @brief Compute signed baseline-minus-current deltas.
   * @param other Valid baseline metrics.
   * @return `[recall, nDCG, MRR]` in baseline-minus-current order; positive
   *         values represent regression, negative values improvement.
   * @throws std::invalid_argument for non-finite or out-of-range metrics.
   */
  [[nodiscard]] std::vector<double> ComputeDeltas(
      const RetrievalMetrics& other) const;
};

enum class ValidationState {
  kComplete,
  kDegraded,
  kInvalid
};

/**
 * @class DualReadValidator
 * @brief Compares current and baseline results through one owned query adapter.
 *
 * The adapter receives the configured index path, query, and bounded `top_k`.
 * It is called once per side and validation performs no retry or automatic
 * fallback. A failed or unconfigured side is explicitly degraded. The baseline
 * is evidence only; this class never routes production traffic to it.
 *
 * @note Ground-truth replacement is synchronized. Batch validation pins one
 *       judgment snapshot for the full call. Retained result counts are bounded.
 */
class DualReadValidator {
 public:
  using QueryExecutor =
      std::function<QueryOutcome(const std::string&, const std::string&, size_t)>;
  using ContextQueryExecutor =
      std::function<QueryOutcome(const std::string&, const std::string&, size_t,
                                 const themis::query::RequestContext&)>;

  static constexpr size_t kMaxTopK = 1000;
  static constexpr size_t kMaxBatchQueries = 10000;
  static constexpr size_t kMaxRetainedResults = 200000;

  struct ValidationResult {
    ValidationState state{ValidationState::kInvalid};
    QueryOutcome current;
    QueryOutcome previous;
    RetrievalMetrics metrics;
    RetrievalMetrics previous_metrics;
    std::vector<double> metric_deltas;
    bool ground_truth_found{false};
    IndexIdentity expected_current_identity;
    IndexIdentity expected_previous_identity;
    RetrievalEvidenceIdentity judgment_identity;
    std::string diagnostic;
  };

  struct BatchValidationResult {
    ValidationState state{ValidationState::kInvalid};
    std::vector<ValidationResult> query_results;
    RetrievalMetrics aggregate_metrics;
    std::chrono::milliseconds total_time{0};
    size_t completed_query_count{0};
    size_t failed_query_index{kMaxBatchQueries};
    std::string diagnostic;
  };

  /**
   * @brief Construct a validator.
   * @param current_index_path Identity/path supplied unchanged to the adapter.
   * @param previous_index_path Baseline identity/path; it is never a serving
   *        fallback.
   * @param query_executor Owning adapter. It must be safe for any concurrency
   *        used by the composing service. An empty function configures a
   *        degraded validator and is never treated as successful empty output.
   */
  explicit DualReadValidator(const std::string& current_index_path,
                             const std::string& previous_index_path,
                             QueryExecutor query_executor = {});

  /**
   * @brief Install an adapter that observes the canonical request context.
   * @param query_executor Context-aware adapter. Configure before validation.
   * @note A synchronous adapter must cooperatively poll the context; this class
   *       cannot interrupt a blocked callback, but discards late results.
   */
  void SetContextQueryExecutor(ContextQueryExecutor query_executor);

  /**
   * @brief Require exact observed identities when their fields are non-empty.
   * @param current Expected current generation/corpus/model identity.
   * @param previous Expected baseline generation/corpus/model identity.
   * @note Configure before validation. Identity mismatch is degraded and never
   *       publishes metrics.
   */
  void SetExpectedIndexIdentities(IndexIdentity current,
                                 IndexIdentity previous);

  ~DualReadValidator();

  DualReadValidator(const DualReadValidator&) = delete;
  DualReadValidator& operator=(const DualReadValidator&) = delete;

  /**
   * @brief Validate one query against both sides without retry or fallback.
   * @param query Non-empty query text.
   * @param top_k Requested result limit in [1, kMaxTopK].
   * @return Complete only when both reads complete, judgments exist, and every
   *         returned result is valid. Invalid input is `kInvalid`; missing
   *         execution/evidence is `kDegraded`.
   */
  [[nodiscard]] ValidationResult ValidateQuery(const std::string& query,
                                                size_t top_k = 10);
  [[nodiscard]] ValidationResult ValidateQuery(
      const std::string& query, size_t top_k,
      const themis::query::RequestContext& request);

  /**
   * @brief Validate a bounded batch under one judgment snapshot.
   * @param queries At most kMaxBatchQueries non-empty query texts.
   * @param top_k Per-query result limit in [1, kMaxTopK].
   * @return Complete only if every query is complete. Processing stops at the
   *         first degraded/invalid query or retained-result limit, with no
   *         partial aggregate published.
   */
  [[nodiscard]] BatchValidationResult ValidateQueryBatch(
      const std::vector<std::string>& queries, size_t top_k = 10);
  [[nodiscard]] BatchValidationResult ValidateQueryBatch(
      const std::vector<std::string>& queries, size_t top_k,
      const themis::query::RequestContext& request);

  /// @return Copied judgments, or an empty vector when no map entry exists.
  [[nodiscard]] std::vector<std::string> GetGroundTruth(
      const std::string& query) const;

  /**
   * @brief Atomically replace judgments for future validations.
   * @param query_judgments Query-to-distinct-relevant-document mapping. Empty
   *        entries are retained to distinguish judged-empty from missing.
   */
  void SetGroundTruth(
      const std::map<std::string, std::vector<std::string>>& query_judgments);
  void SetGroundTruth(
      const std::map<std::string, std::vector<std::string>>& query_judgments,
      RetrievalEvidenceIdentity identity);

 private:
  bool LookupGroundTruth(const std::string& query,
                         std::vector<std::string>& judgments) const;

  [[nodiscard]] ValidationResult ValidateQueryWithGroundTruth(
      const std::map<std::string, std::vector<std::string>>& ground_truth,
      const RetrievalEvidenceIdentity& judgment_identity,
      const std::string& query, size_t top_k,
      const themis::query::RequestContext& request);

  [[nodiscard]] QueryOutcome ExecuteQuery(const std::string& index_path,
                                          const std::string& query,
                                          size_t top_k,
                                          const themis::query::RequestContext&
                                              request);

  [[nodiscard]] RetrievalMetrics ComputeMetrics(
      const std::vector<RetrievalResult>& results,
      const std::vector<std::string>& ground_truth) const;

  [[nodiscard]] static double ComputeRecallAtK(
      const std::vector<RetrievalResult>& results,
      const std::vector<std::string>& ground_truth, size_t k);

  [[nodiscard]] static double ComputeNdcgAtK(
      const std::vector<RetrievalResult>& results,
      const std::vector<std::string>& ground_truth, size_t k);

  [[nodiscard]] static double ComputeMrrAtK(
      const std::vector<RetrievalResult>& results,
      const std::vector<std::string>& ground_truth, size_t k);

  std::string current_index_path_;
  std::string previous_index_path_;
  ContextQueryExecutor query_executor_;
  IndexIdentity expected_current_identity_;
  IndexIdentity expected_previous_identity_;
  mutable std::shared_mutex ground_truth_mutex_;
  std::map<std::string, std::vector<std::string>> ground_truth_cache_;
  RetrievalEvidenceIdentity judgment_identity_;
};

}  // namespace themis::retrieval
