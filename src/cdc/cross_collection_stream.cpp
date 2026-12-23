/**
 * @file cross_collection_stream.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/cross_collection_stream.h"
#include "cdc/cdc_error.h"
#include "utils/logger.h"

#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>

namespace themis {
namespace cdc {

// ============================================================
// AggregatedEvent
// ============================================================

nlohmann::json AggregatedEvent::toJson() const {
    nlohmann::json j = event.toJson();
    j["collection"] = collection;
    return j;
}

// ============================================================
// Collection registry
// ============================================================

/**
 * @brief Add Collection.
 * @param[in] name Input parameter.
 * @param[in,out] feed Input/output parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), lock(), THEMIS_DEBUG().
 */
void CrossCollectionStream::addCollection(const std::string& name,
                                          Changefeed* feed) {
    if (name.empty()) {
        throw std::invalid_argument(
            "CrossCollectionStream::addCollection: name must not be empty");
    }
    if (!feed) {
        throw std::invalid_argument(
            "CrossCollectionStream::addCollection: feed must not be null");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    feeds_[name] = feed;
    THEMIS_DEBUG("CrossCollectionStream: registered collection '{}'", name);
}

/**
 * @brief Remove Collection.
 * @param[in] name Input parameter.
 * @details Calls: lock(), erase().
 */
void CrossCollectionStream::removeCollection(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    feeds_.erase(name);
}

bool CrossCollectionStream::hasCollection(const std::string& name) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return feeds_.count(name) > 0;
}

size_t CrossCollectionStream::collectionCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return feeds_.size();
}

std::vector<std::string> CrossCollectionStream::listCollections() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> names = {};

    names.reserve(feeds_.size());
    for (const auto& kv : feeds_) {
        names.push_back(kv.first);
    }
    return names;
}

// ============================================================
// Aggregated query helpers
// ============================================================

namespace {

/**
 * @brief Comparator: sort by (timestamp_ms ASC, collection ASC, sequence ASC).
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return True when the operation succeeds.
 * @details This gives a deterministic global ordering even when clocks are coarse. Implements aggregatedEventLess without additional internal calls.
 */
bool aggregatedEventLess(const AggregatedEvent& a, const AggregatedEvent& b) {
    if (a.event.timestamp_ms != b.event.timestamp_ms) {
        return a.event.timestamp_ms < b.event.timestamp_ms;
    }
    if (a.collection != b.collection) {
        return a.collection < b.collection;
    }
    return a.event.sequence < b.event.sequence;
}

void addFailure(
    std::map<std::string, std::string>& failures,
    const std::string& collection,
    const std::string& message) {
    failures[collection] = message;
}

std::vector<CollectionFailure> sortedFailures(
    const std::map<std::string, std::string>& failures) {
    std::vector<CollectionFailure> result;
    result.reserve(failures.size());
    for (const auto& [collection, message] : failures) {
        result.push_back({collection, message});
    }
    return result;
}

AggregationCompletion completionFor(
    const std::map<std::string, std::string>& failures,
    size_t successful_collections) {
    if (failures.empty()) {
        return AggregationCompletion::COMPLETE;
    }
    return successful_collections == 0
        ? AggregationCompletion::FAILED
        : AggregationCompletion::PARTIAL;
}

} // anonymous namespace

// ============================================================
// listEvents
// ============================================================

AggregatedEventsResult CrossCollectionStream::listEvents(
    const StreamOptions& options) const {

    // Take a snapshot of the feed map under the lock so we don't hold it
    // while querying individual changefeeds (which have their own locks).
    std::unordered_map<std::string, Changefeed*> feeds_snapshot;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        feeds_snapshot = feeds_;
    }

    const size_t effective_limit = options.limit;
    const size_t per_collection_limit =
        effective_limit == std::numeric_limits<size_t>::max()
            ? effective_limit
            : effective_limit + 1;

    AggregatedEventsResult result;
    std::map<std::string, std::string> failures;
    size_t successful_collections = 0;

    if (!options.collections.empty()) {
        for (const auto& collection : options.collections) {
            if (feeds_snapshot.find(collection) == feeds_snapshot.end()) {
                addFailure(failures, collection, "collection is not registered");
            }
        }
    }
    for (const auto& [collection, cursor] : options.from_sequence) {
        (void)cursor;
        if (feeds_snapshot.find(collection) == feeds_snapshot.end()) {
            addFailure(failures, collection, "cursor collection is not registered");
        }
    }

    for (const auto& [name, feed] : feeds_snapshot) {
        // Apply collection filter when specified
        if (!options.collections.empty() &&
            options.collections.count(name) == 0) {
            continue;
        }

        // Determine the resume cursor for this collection
        uint64_t from_seq = 0;
        auto cursor_it = options.from_sequence.find(name);
        if (cursor_it != options.from_sequence.end()) {
            from_seq = cursor_it->second;
        }

        // Request one lookahead event per collection so `has_more` can be
        // exact without exceeding the merged result bound.
        Changefeed::ListOptions lo;
        lo.from_sequence = from_seq;
        lo.limit         = per_collection_limit;
        if (options.key_prefix.has_value()) {
            lo.key_prefix = options.key_prefix;
        }
        lo.event_types = options.event_types;

        try {
            auto events = feed->listEvents(lo);
            for (auto& ev : events) {
                result.events.push_back({name, std::move(ev)});
            }
            ++successful_collections;
        } catch (const std::exception& ex) {
            THEMIS_WARN("CrossCollectionStream::listEvents: error fetching "
                        "events from collection '{}': {}", name, ex.what());
            addFailure(failures, name, ex.what());
        }
    }

    // Sort the merged event list
    std::sort(result.events.begin(), result.events.end(), aggregatedEventLess);

    // The per-collection lookahead allows an exact has_more decision. The
    // externally visible merged result never exceeds the requested limit.
    if (result.events.size() > effective_limit) {
        result.has_more = true;
        result.events.resize(effective_limit);
    }

    result.failed_collections = sortedFailures(failures);
    result.completion = completionFor(failures, successful_collections);
    return result;
}

// ============================================================
// listEventsFor
// ============================================================

AggregatedEventsResult CrossCollectionStream::listEventsFor(
    const std::set<std::string>& collection_names,
    size_t limit) const {
    StreamOptions opts;
    opts.collections = collection_names;
    opts.limit       = limit;
    return listEvents(opts);
}

// ============================================================
// getHighWatermark
// ============================================================

AggregatedWatermarkResult CrossCollectionStream::getHighWatermark(
    const std::set<std::string>& collection_names) const {

    std::unordered_map<std::string, Changefeed*> feeds_snapshot;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        feeds_snapshot = feeds_;
    }

    AggregatedWatermarkResult result;
    std::map<std::string, std::string> failures;
    size_t successful_collections = 0;
    uint64_t watermark = 0;
    if (!collection_names.empty()) {
        for (const auto& collection : collection_names) {
            if (feeds_snapshot.find(collection) == feeds_snapshot.end()) {
                addFailure(failures, collection, "collection is not registered");
            }
        }
    }

    for (const auto& [name, feed] : feeds_snapshot) {
        if (!collection_names.empty() && collection_names.count(name) == 0) {
            continue;
        }
        try {
            uint64_t seq = feed->getLatestSequence();
            if (seq > watermark) {
                watermark = seq;
            }
            ++successful_collections;
        } catch (const std::exception& ex) {
            THEMIS_WARN("CrossCollectionStream::getHighWatermark: error "
                        "querying collection '{}': {}", name, ex.what());
            addFailure(failures, name, ex.what());
        }
    }

    result.failed_collections = sortedFailures(failures);
    result.completion = completionFor(failures, successful_collections);
    if (result.isComplete()) {
        result.watermark = watermark;
    }
    return result;
}

} // namespace cdc
} // namespace themis
