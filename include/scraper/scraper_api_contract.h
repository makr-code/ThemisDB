/**
 * @file scraper_api_contract.h
 * @brief Scraper pipeline and metadata writer behavior contract for the
 *        evidence-first v2.5 hardening line.
 * @version 1.0.0
 *
 * ## §Purpose
 *
 * Defines the normative contract for the scraper module covering source seeding,
 * fetch/render operations, content extraction, quality evaluation, and
 * provenance-aware metadata write behaviour.
 *
 * ## §API Contracts
 *
 * Key behavioural invariants:
 *   1. Fetch/render failures are counted and available as kFetchFailed/
 *      kRenderTimeout diagnostics. An affected page contributes no content.
 *   2. POSIX JS render operations are bounded by their request timeout; expiry
 *      terminates the child and discards captured partial content.
 *   3. Extraction failures do not abort other seeds; the affected page is
 *      rejected and an observable kParseError is emitted.
 *   4. Missing/malformed/out-of-range evaluator output is fail-closed. LLM
 *      unavailability may use a heuristic only as an explicitly degraded path.
 *   5. Writer partial/flush failures are reported as kMetadataWriteFailed.
 *      Cross-layer atomic rollback is writer-defined and is not guaranteed by
 *      the default in-memory implementation.
 *
 * ## §Error Taxonomy
 *
 * | Code  | Constant              | Meaning                                           |
 * |-------|-----------------------|---------------------------------------------------|
 * | 0     | kSuccess              | Operation completed without error                 |
 * | 8500  | kFetchFailed          | HTTP/network fetch operation failed               |
 * | 8501  | kRenderTimeout        | JS render exceeded allowed time budget            |
 * | 8502  | kParseError           | Content parse returned structural error           |
 * | 8503  | kEvaluationFailed     | LLM quality evaluator returned failure            |
 * | 8504  | kMetadataWriteFailed  | Provenance/metadata write operation failed        |
 * | 8505  | kSourceNotFound       | Referenced source URL not in catalog              |
 * | 8506  | kPaginationLimit      | Crawl hit configured pagination depth limit       |
 * | 8507  | kInternalError        | Unclassified internal error; always deny          |
 *
 * ## §Threading Guarantees
 *
 * - Scraper pipeline stages are executed on a bounded thread pool; callers
 *   receive results via futures or callbacks.
 * - The metadata writer is thread-safe; concurrent writes from multiple
 *   pipeline workers are serialized internally.
 * - The LLM evaluator is stateless per call; concurrent invocations are safe.
 *
 * ## §Contract Freeze
 *
 * Existing C++ signatures remain source-compatible in the v2.x line. Breaking
 * result or lifecycle changes require a v3.0 migration note and CHANGELOG
 * entry.
 *
 * @see src/scraper/ROADMAP.md — Phase 1 item
 */

#pragma once

#include <cstdint>
#include <string>
#include <chrono>

namespace themis {
namespace scraper {

// ============================================================================
// § 1  Error taxonomy
// ============================================================================

/**
 * @brief Canonical error codes for the scraper module.
 *
 * All scraper pipeline operations return or throw with one of these codes.
 * Values are in the reserved range [8500, 8599].
 */
enum class ScraperError : int32_t {
    kSuccess             = 0,
    kFetchFailed         = 8500, ///< HTTP/network fetch operation failed.
    kRenderTimeout       = 8501, ///< JS render exceeded time budget.
    kParseError          = 8502, ///< Content parse returned structural error.
    kEvaluationFailed    = 8503, ///< LLM quality evaluator returned failure.
    kMetadataWriteFailed = 8504, ///< Provenance/metadata write failed.
    kSourceNotFound      = 8505, ///< Source URL not in catalog.
    kPaginationLimit     = 8506, ///< Crawl hit pagination depth limit.
    kInternalError       = 8507, ///< Unclassified internal error.
};

// ============================================================================
// § 2  Pipeline constraints
// ============================================================================

/// Default JS render timeout in milliseconds.
inline constexpr std::chrono::milliseconds kDefaultRenderTimeout{30'000};

/// Maximum allowed JS render timeout (operator-configurable upper bound).
inline constexpr std::chrono::milliseconds kMaxRenderTimeout{120'000};

/// Default maximum pagination depth per crawl run.
inline constexpr uint32_t kDefaultMaxPaginationDepth = 50;

/// Maximum URL length in bytes.
inline constexpr std::size_t kMaxUrlBytes = 8192;

/// Maximum content size the scraper will process per page (10 MiB).
inline constexpr std::size_t kMaxPageContentBytes = 10u * 1024u * 1024u;

// ============================================================================
// § 3  Supporting structs
// ============================================================================

/**
 * @brief Descriptor for a single scrape request.
 */
struct ScrapeRequest {
    std::string  source_url;         ///< Target URL to scrape (max kMaxUrlBytes).
    bool         enable_js_render{false}; ///< Whether to use the JS renderer.
    uint32_t     max_pagination_depth{kDefaultMaxPaginationDepth};
    std::chrono::milliseconds render_timeout{kDefaultRenderTimeout};
};

/**
 * @brief Lightweight result descriptor for callers that aggregate scraper
 * operations.
 * @note The production plugin currently returns ScraperRunStats. This type is
 *       a value contract and is not emitted by ScraperPlugin::scrape().
 */
struct ScrapeResult {
    std::string  source_url;         ///< URL that was scraped.
    bool         success{false};     ///< Whether the overall scrape succeeded.
    ScraperError error{ScraperError::kSuccess}; ///< Error code on failure.
    uint32_t     pages_scraped{0};   ///< Number of pages successfully processed.
    std::string  metadata_record_id; ///< Persisted metadata record ID (if written).
};

// ============================================================================
// § 4  Fail-closed contract
// ============================================================================

/**
 * @brief Returns true when the given error mandates fail-closed denial of write.
 */
[[nodiscard]] inline constexpr bool isScraperFailClosed(ScraperError e) noexcept {
    return e == ScraperError::kEvaluationFailed
        || e == ScraperError::kInternalError
        || e == ScraperError::kMetadataWriteFailed;
}

} // namespace scraper
} // namespace themis
