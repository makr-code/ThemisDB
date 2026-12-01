/**
 * @file temporal_index.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB Temporal Index
 *
 * An in-memory interval-tree index for fast temporal range look-ups.
 * Supports both point-in-time (AS OF) and range queries.
 *
 * Copyright (c) 2025 VCC-URN Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "temporal/temporal_types.h"
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace themisdb {
namespace temporal {

/**
 * A single entry stored inside the temporal index.
 */
struct TemporalIndexEntry {
    std::string key;
    TimeRange range;
    nlohmann::json payload; ///< Optional denormalized columns for covering index
};

/**
 * Statistics for a TemporalIndex instance.
 */
struct TemporalIndexStats {
    size_t total_entries{0};
    Timestamp min_timestamp{kMaxTimestamp};
    Timestamp max_timestamp{kMinTimestamp};
    double avg_duration_ms{0.0};
    size_t point_queries{0};
    size_t range_queries{0};

    nlohmann::json toJson() const {
        return {{"total_entries", total_entries},
                {"min_timestamp", min_timestamp},
                {"max_timestamp", max_timestamp},
                {"avg_duration_ms", avg_duration_ms},
                {"point_queries", point_queries},
                {"range_queries", range_queries}};
    }
};

/**
 * TemporalIndex
 *
 * A sorted, interval-based secondary index that allows efficient answering of:
 *
 *   • Point query: "which entries are valid at timestamp T?"
 *   • Range query: "which entries overlap [from, to)?"
 *
 * Implementation uses a std::map keyed by range.start for fast lower-bound
 * queries, and linear filtering within candidate sets.  For production use
 * an augmented interval tree (max-end tracking) is recommended; this
 * implementation provides the correct API and semantics.
 *
 * Thread-safety: all public methods are thread-safe.
 */
class TemporalIndex {
public:
    explicit TemporalIndex(std::string name);

    // ── Mutation ─────────────────────────────────────────────────────────────

    /**
     * @brief Insert a new entry.
     * @param entry Entry whose key and half-open range must be valid.
     * @throws std::invalid_argument when the key or range is invalid.
     */
    void insert(const TemporalIndexEntry& entry);

    /**
     * Remove entries matching the given key and range.
     * Returns the number of entries removed.
     */
    size_t remove(const std::string& key, const TimeRange& range);

    /** Remove all entries for the given key. */
    size_t removeKey(const std::string& key);

    // ── Queries ───────────────────────────────────────────────────────────────

    /**
     * @brief Return entries valid at timestamp t.
     * @param t Timestamp tested against each entry's half-open range.
     * @return Matching entries, or an empty vector when none match.
     */
    std::vector<TemporalIndexEntry> queryPoint(Timestamp t) const;

    /**
     * @brief Return entries whose range overlaps [from, to).
     * @param from Inclusive start of the query interval.
     * @param to Exclusive end of the query interval.
     * @return Matching entries, or an empty vector when none match.
     * @throws std::invalid_argument when `from >= to`.
     */
    std::vector<TemporalIndexEntry> queryRange(Timestamp from, Timestamp to) const;

    /**
     * @brief Return entries for a key, optionally filtered by range.
     * @param key Logical key to query.
     * @param range Optional half-open interval; when supplied only overlapping
     *        entries are returned.
     * @return Matching entries, or an empty vector when none match.
     * @throws std::invalid_argument when a supplied range is empty or reversed.
     */
    std::vector<TemporalIndexEntry> queryKey(
        const std::string& key,
        std::optional<TimeRange> range = std::nullopt) const;

    // ── Metadata ─────────────────────────────────────────────────────────────

    const std::string& name() const noexcept { return name_; }
    size_t size() const;
    TemporalIndexStats stats() const;

private:
    std::string name_;

    // Primary store: (range.start → list of entries with that start time)
    // A multimap allows multiple entries at the same start timestamp.
    std::multimap<Timestamp, TemporalIndexEntry> entries_by_start_;

    mutable std::mutex mutex_;
    mutable TemporalIndexStats stats_;
};

} // namespace temporal
} // namespace themisdb
