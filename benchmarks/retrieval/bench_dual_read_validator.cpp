/**
 * @file bench_dual_read_validator.cpp
 * @brief Reproducible dual-read validator overhead evidence on a fixed fixture.
 *
 * This benchmark measures validator/adapter-composition overhead and quality
 * arithmetic. It is not a production index, ANN, GPU, or service SLO benchmark.
 */

#include <benchmark/benchmark.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "retrieval/dual_read_validator.h"

namespace {

using themis::retrieval::DualReadValidator;
using themis::retrieval::IndexIdentity;
using themis::retrieval::QueryOutcome;
using themis::retrieval::QueryState;
using themis::retrieval::RetrievalEvidenceIdentity;
using themis::retrieval::RetrievalResult;
using themis::retrieval::ValidationState;

struct QueryFixture {
  std::string text;
  std::vector<std::string> relevant;
  std::vector<std::string> current;
  std::vector<std::string> previous;
};

struct Fixture {
  std::string fixture_version;
  std::string judgment_version;
  std::vector<QueryFixture> queries;
};

Fixture LoadFixture() {
  const auto* override_path =
      std::getenv("THEMIS_RETRIEVAL_BENCH_FIXTURE");
  std::ifstream input(override_path != nullptr && override_path[0] != '\0'
                          ? override_path
                          : THEMIS_RETRIEVAL_BENCH_FIXTURE);
  if (!input) {
    throw std::runtime_error("retrieval benchmark fixture is unavailable");
  }
  nlohmann::json json;
  input >> json;
  Fixture fixture;
  fixture.fixture_version = json.at("fixture_version").get<std::string>();
  fixture.judgment_version = json.at("judgment_version").get<std::string>();
  for (const auto& query : json.at("queries")) {
    fixture.queries.push_back(
        {query.at("text").get<std::string>(),
         query.at("relevant").get<std::vector<std::string>>(),
         query.at("current").get<std::vector<std::string>>(),
         query.at("previous").get<std::vector<std::string>>()});
  }
  if (fixture.queries.empty()) {
    throw std::runtime_error("retrieval benchmark fixture has no queries");
  }
  return fixture;
}

std::vector<RetrievalResult> Results(const std::vector<std::string>& ids) {
  std::vector<RetrievalResult> results;
  results.reserve(ids.size());
  for (size_t index = 0; index < ids.size(); ++index) {
    results.push_back(
        {ids[index], 1.0 - static_cast<double>(index) * 0.01,
         static_cast<int>(index + 1)});
  }
  return results;
}

double Percentile(std::vector<double>& samples, double percentile) {
  if (samples.empty()) {
    return 0.0;
  }
  std::sort(samples.begin(), samples.end());
  const auto index =
      std::min(samples.size() - 1,
               static_cast<size_t>(samples.size() * percentile / 100.0));
  return samples[index];
}

void BM_Retrieval_DualReadValidator_Evidence(benchmark::State& state) {
  const auto fixture = LoadFixture();
  DualReadValidator validator("current-fixture", "previous-fixture");
  validator.SetContextQueryExecutor(
      [&fixture](const std::string& index, const std::string& query,
                 size_t top_k,
                 const themis::query::RequestContext&) {
        const auto found =
            std::find_if(fixture.queries.begin(), fixture.queries.end(),
                         [&query](const QueryFixture& item) {
                           return item.text == query;
                         });
        if (found == fixture.queries.end()) {
          return QueryOutcome{QueryState::kUnavailable, {},
                              "fixture query not found"};
        }
        const auto ids =
            index == "current-fixture" ? found->current : found->previous;
        auto limited = ids;
        if (limited.size() > top_k) {
          limited.resize(top_k);
        }
        QueryOutcome outcome{QueryState::kComplete, Results(limited), ""};
        outcome.identity = {
            index,
            index == "current-fixture" ? "fixture-current-v1"
                                       : "fixture-previous-v1",
            fixture.fixture_version,
            "deterministic-adapter-v1"};
        return outcome;
      });
  validator.SetExpectedIndexIdentities(
      {"current-fixture", "fixture-current-v1", fixture.fixture_version,
       "deterministic-adapter-v1"},
      {"previous-fixture", "fixture-previous-v1", fixture.fixture_version,
       "deterministic-adapter-v1"});

  std::map<std::string, std::vector<std::string>> judgments;
  for (const auto& query : fixture.queries) {
    judgments[query.text] = query.relevant;
  }
  validator.SetGroundTruth(
      judgments, RetrievalEvidenceIdentity{fixture.judgment_version,
                                            [] {
                                              const auto* digest = std::getenv(
                                                  "THEMIS_RETRIEVAL_JUDGMENT_DIGEST");
                                              if (digest != nullptr &&
                                                  digest[0] != '\0') {
                                                return std::string(digest);
                                              }
                                              return std::string(
                                                  THEMIS_RETRIEVAL_JUDGMENT_DIGEST);
                                            }()});

  double recall_at_10 = 0.0;
  double ndcg_at_10 = 0.0;
  double mrr_at_10 = 0.0;
  for (const auto& query : fixture.queries) {
    const auto validation = validator.ValidateQuery(query.text, 10);
    if (validation.state != ValidationState::kComplete) {
      state.SkipWithError(validation.diagnostic.c_str());
      return;
    }
    recall_at_10 += validation.metrics.recall_at_10;
    ndcg_at_10 += validation.metrics.ndcg_at_10;
    mrr_at_10 += validation.metrics.mrr_at_10;
  }
  const auto query_count = static_cast<double>(fixture.queries.size());
  recall_at_10 /= query_count;
  ndcg_at_10 /= query_count;
  mrr_at_10 /= query_count;

  std::vector<double> latencies_us;
  latencies_us.reserve(static_cast<size_t>(state.max_iterations));
  DualReadValidator::ValidationResult last;
  size_t query_index = 0;
  for (auto _ : state) {
    const auto start = std::chrono::steady_clock::now();
    last = validator.ValidateQuery(fixture.queries[query_index].text, 10);
    if (last.state != ValidationState::kComplete) {
      state.SkipWithError(last.diagnostic.c_str());
      break;
    }
    const auto end = std::chrono::steady_clock::now();
    latencies_us.push_back(
        std::chrono::duration<double, std::micro>(end - start).count());
    query_index = (query_index + 1) % fixture.queries.size();
  }

  state.counters["recall_at_10"] = recall_at_10;
  state.counters["ndcg_at_10"] = ndcg_at_10;
  state.counters["mrr_at_10"] = mrr_at_10;
  state.counters["p50_us"] = Percentile(latencies_us, 50.0);
  state.counters["p95_us"] = Percentile(latencies_us, 95.0);
  state.counters["p99_us"] = Percentile(latencies_us, 99.0);
  state.counters["peak_retained_results"] = 20;
  state.counters["fixture_queries"] =
      static_cast<double>(fixture.queries.size());
  state.SetItemsProcessed(state.iterations());
  state.SetLabel("validator-overhead; synthetic deterministic adapter; not SLO");
}

}  // namespace

BENCHMARK(BM_Retrieval_DualReadValidator_Evidence)
    ->MinTime(0.1)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(false);

BENCHMARK_MAIN();
