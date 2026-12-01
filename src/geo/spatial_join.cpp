/**
 * @file spatial_join.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "geo/spatial_join.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

#include "geo/geo_math.h"
#include "geo/geo_rtree.h"
#include "utils/logger.h"

namespace themis {
namespace geo {

/**
 * @brief --------------------------------------------------------------------------- Centroid extraction for distance computation ---------------------------------------------------------------------------
 * @param[in] geom Input parameter.
 * @return Return value.
 * @details Calls: isPoint(), empty(), computeCentroid().
 */

static Coordinate geometryCentroid(const GeometryInfo &geom) {
    if (geom.isPoint() && !geom.coords.empty()) {
        return geom.coords[0];
    }
    return geom.computeCentroid();
}

// ---------------------------------------------------------------------------
// spatialJoin implementation
// ---------------------------------------------------------------------------

std::vector<SpatialJoinPair> spatialJoin(const std::vector<std::pair<std::string, GeometryInfo>> &outer,
                                         const std::vector<std::pair<std::string, GeometryInfo>> &inner,
                                         double threshold_m, const SpatialJoinConfig &config) {
    if (threshold_m <= 0.0) {
        THEMIS_WARN("spatialJoin: threshold_m ({}) must be positive; returning empty result", threshold_m);
        return {};
    }

    std::vector<SpatialJoinPair> results = {};

    // Overflow-safe heuristic: cap outer.size() before multiplying to prevent
    // wrap-around on very large inputs.
    results.reserve(std::min(outer.size(), config.max_pairs / 8 + 1) * 8);

    if (outer.empty() || inner.empty()) {
        return results;
    }

    // Build R-tree index on the inner collection for sub-linear candidate lookup.
    GeoRTree index;
    if (const auto status = index.bulkLoad(inner); status != GeoErrorCode::OK) {
        throw std::invalid_argument("spatialJoin: invalid inner geometry input");
    }

    // Pre-compute centroids for all inner geometries keyed by position, because
    // the R-tree returns keys (strings) and we need O(1) centroid lookup.
    // Build a map key -> (idx in inner) for centroid retrieval.
    // Since inner keys may not be unique, we store the first occurrence.
    //
    // Lookup-only index: used exclusively via find() for O(1) key→index resolution.
    // Iteration order is never observed — unordered_map is safe here (false positive suppression).
    std::unordered_map<std::string, std::size_t> inner_key_idx = {};

    inner_key_idx.reserve(inner.size());
    for (std::size_t i = 0; i < inner.size(); ++i) {
        inner_key_idx.emplace(inner[i].first, i);
    }

    bool limit_reached = false;

    for (const auto &[key_a, geom_a] : outer) {
        if (limit_reached) {
            break;
        }

        const Coordinate centroid_a = geometryCentroid(geom_a);

        // Expand the geometry's MBR by threshold_m to get the candidate search box.
        const MBR search_box = geom_a.computeMBR().expand(threshold_m);

        // Query R-tree for all inner geometries whose MBR intersects the search box.
        const auto candidate_result = index.intersects(search_box);
        if (candidate_result.status != GeoErrorCode::OK) {
            throw std::runtime_error("spatialJoin: bounded candidate query failed");
        }
        const auto& candidates = candidate_result.keys;

        for (const auto &key_b : candidates) {
            auto it = inner_key_idx.find(key_b);
            if (it == inner_key_idx.end()) {
                continue;
            }

            const Coordinate centroid_b = geometryCentroid(inner[it->second].second);

            const double dist = haversineDistanceM(centroid_a.x, centroid_a.y, centroid_b.x, centroid_b.y);
            if (dist <= threshold_m) {
                results.push_back({key_a, key_b, dist});

                if (results.size() >= config.max_pairs) {
                    THEMIS_WARN("spatialJoin: max_pairs limit ({}) reached; "
                                "result set may be incomplete",
                                config.max_pairs);
                    limit_reached = true;
                    break;
                }
            }
        }
    }

    // Sort by (key_a, key_b) to guarantee deterministic output ordering
    // regardless of unordered_map hash iteration order.
    std::sort(results.begin(), results.end(),
              [](const SpatialJoinPair &lhs, const SpatialJoinPair &rhs) {
                  if (lhs.key_a != rhs.key_a) {
                      return lhs.key_a < rhs.key_a;
                  }
                  return lhs.key_b < rhs.key_b;
              });

    return results;
}

// ---------------------------------------------------------------------------
// SpatialJoinIterator – lazy, one-pair-at-a-time implementation
// ---------------------------------------------------------------------------

struct SpatialJoinIterator::Impl {
    // References into the caller-owned outer collection.
    const std::vector<std::pair<std::string, GeometryInfo>> *outer_ptr;
    double threshold_m;
    SpatialJoinConfig config;

    // R-tree index built once over the inner collection.
    GeoRTree index;
    // key -> inner-vector index (first occurrence wins for duplicate keys).
    std::unordered_map<std::string, std::size_t> inner_key_idx;
    // Owning copy of the inner geometries (needed for centroid lookup).
    const std::vector<std::pair<std::string, GeometryInfo>> *inner_ptr;

    // Iterator state --------------------------------------------------------
    std::size_t outer_idx = 0;           // current position in outer
    std::size_t cand_idx  = 0;           // current position in current candidate list
    std::vector<std::string> candidates; // R-tree results for current outer element
    std::size_t pairs_yielded = 0;
    bool exhausted            = false;

    // Last yielded pair (valid when not exhausted and advance() returned true).
    SpatialJoinPair current_pair{};

    Impl(const std::vector<std::pair<std::string, GeometryInfo>> &outer,
         const std::vector<std::pair<std::string, GeometryInfo>> &inner, double thr, const SpatialJoinConfig &cfg)
        : outer_ptr(&outer), threshold_m(thr), config(cfg), inner_ptr(&inner) {
        if (thr <= 0.0 || outer.empty() || inner.empty()) {
            exhausted = true;
            return;
        }
        if (const auto status = index.bulkLoad(inner);
            status != GeoErrorCode::OK) {
            throw std::invalid_argument(
                "SpatialJoinIterator: invalid inner geometry input");
        }
        inner_key_idx.reserve(inner.size());
        for (std::size_t i = 0; i < inner.size(); ++i) {
            inner_key_idx.emplace(inner[i].first, i);
        }
        // Pre-load candidates for the first outer element.
        loadCandidates();
    }

    /**
     * @brief Load Candidates.
     * @throws std::invalid_argument if an error occurs.
     * @details Calls: clear(), size(), computeMBR(), expand(), intersects().
     */
    void loadCandidates() {
        candidates.clear();
        cand_idx = 0;
        if (!outer_ptr) {
            throw std::invalid_argument("SpatialJoinIterator: outer collection must not be null");
        }
        if (outer_idx >= outer_ptr->size()) {
            exhausted = true;
            return;
        }
        const GeometryInfo &geom_a = (*outer_ptr)[outer_idx].second;
        const MBR search_box       = geom_a.computeMBR().expand(threshold_m);
        const auto candidate_result = index.intersects(search_box);
        if (candidate_result.status != GeoErrorCode::OK) {
            throw std::runtime_error(
                "SpatialJoinIterator: bounded candidate query failed");
        }
        candidates                 = candidate_result.keys;
    }

    /**
     * @brief Advance an iterator within the validated range.
     * @return None.
     * @throws std::invalid_argument if an error occurs.
     * @details Calls: size(), geometryCentroid(), find(), end(), haversineDistanceM(), THEMIS_WARN(), loadCandidates().
     */
    bool advance(const query::RequestContext* request,
                 query::StopReason* stop_reason) {
        if (stop_reason) {
            *stop_reason = query::StopReason::None;
        }
        const auto shouldStop = [&]() {
            if (!request) {
                return false;
            }
            const auto reason = request->stopReason();
            if (reason == query::StopReason::None) {
                return false;
            }
            if (stop_reason) {
                *stop_reason = reason;
            }
            exhausted = true;
            return true;
        };
        if (shouldStop()) {
            return false;
        }
        if (exhausted) {
            return false;
        }
        if (!outer_ptr) {
            throw std::invalid_argument("SpatialJoinIterator: outer collection must not be null");
        }
        if (!inner_ptr) {
            throw std::invalid_argument("SpatialJoinIterator: inner collection must not be null");
        }

        while (outer_idx < outer_ptr->size()) {
            // Scan remaining candidates for the current outer element.
            const auto &[key_a, geom_a] = (*outer_ptr)[outer_idx];
            const Coordinate centroid_a = geometryCentroid(geom_a);

            while (cand_idx < candidates.size()) {
                if ((cand_idx & 63U) == 0U && shouldStop()) {
                    return false;
                }
                const std::string &key_b = candidates[cand_idx++];
                auto it                  = inner_key_idx.find(key_b);
                if (it == inner_key_idx.end()) {
                    continue;
                }

                const Coordinate centroid_b = geometryCentroid((*inner_ptr)[it->second].second);
                const double dist = haversineDistanceM(centroid_a.x, centroid_a.y, centroid_b.x, centroid_b.y);
                if (shouldStop()) {
                    return false;
                }
                if (dist <= threshold_m) {
                    current_pair = {key_a, key_b, dist};
                    ++pairs_yielded;
                    if (pairs_yielded >= config.max_pairs) {
                        THEMIS_WARN("spatialJoin (iterator): max_pairs limit ({}) reached; "
                                    "result set may be incomplete",
                                    config.max_pairs);
                        exhausted = true;
                    }
                    return true;
                }
            }

            if (shouldStop()) {
                return false;
            }

            // Move to next outer element.
            ++outer_idx;
            if (outer_idx < outer_ptr->size()) {
                if (shouldStop()) {
                    return false;
                }
                loadCandidates();
                if (shouldStop()) {
                    return false;
                }
            } else {
                exhausted = true;
            }
        }

        exhausted = true;
        return false;
    }
};

SpatialJoinIterator::SpatialJoinIterator(const std::vector<std::pair<std::string, GeometryInfo>> &outer,
                                         const std::vector<std::pair<std::string, GeometryInfo>> &inner,
                                         double threshold_m, const SpatialJoinConfig &config)
    : impl_(std::make_unique<Impl>(outer, inner, threshold_m, config)) {
    if (threshold_m <= 0.0) {
        THEMIS_WARN("SpatialJoinIterator: threshold_m ({}) must be positive; "
                    "iterator will yield no results",
                    threshold_m);
    }
}

SpatialJoinIterator::~SpatialJoinIterator()                                          = default;
SpatialJoinIterator::SpatialJoinIterator(SpatialJoinIterator &&) noexcept            = default;
SpatialJoinIterator &SpatialJoinIterator::operator=(SpatialJoinIterator &&) noexcept = default;

/**
 * @brief Advance an iterator within the validated range.
 * @return None.
 * @details Implements advance without additional internal calls.
 */
bool SpatialJoinIterator::advance() {
    return impl_->advance(nullptr, nullptr);
}

bool SpatialJoinIterator::advance(
    const query::RequestContext& request,
    query::StopReason& stop_reason) {
    return impl_->advance(&request, &stop_reason);
}

const SpatialJoinPair &SpatialJoinIterator::current() const {
    return impl_->current_pair;
}

bool SpatialJoinIterator::done() const {
    return impl_->exhausted;
}

} // namespace geo
} // namespace themis
