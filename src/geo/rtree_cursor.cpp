/**
 * @file rtree_cursor.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.1
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
//

#include "geo/rtree_cursor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

#include "geo/geo_math.h"
#include "geo/geo_rtree.h"

namespace themis {
namespace geo {

// ---------------------------------------------------------------------------
// Internal: snapshot of indexed entries for cursor traversal
// ---------------------------------------------------------------------------
//
// Both cursor types work from a snapshot of all matching entries taken at
// open-time.  This avoids iterator invalidation while keeping the cursor API
// simple.  The snapshot cost is O(k) for k-NN and O(hits) for range queries.

namespace {

Coordinate mbrCentroid(const GeometryInfo &geom) noexcept {
    const auto mbr = geom.computeMBR();
    return Coordinate{(mbr.minx + mbr.maxx) * 0.5, (mbr.miny + mbr.maxy) * 0.5};
}

bool validMbr(const MBR& bbox) noexcept {
    return std::isfinite(bbox.minx) && std::isfinite(bbox.miny) &&
           std::isfinite(bbox.maxx) && std::isfinite(bbox.maxy) &&
           bbox.minx <= bbox.maxx && bbox.miny <= bbox.maxy;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// RTreeRangeCursor — range query cursor (MBR overlap)
// ---------------------------------------------------------------------------

class RTreeRangeCursor final : public IRTreeCursor {
  public:
    RTreeRangeCursor(std::vector<GeoIndexEntry> hits,
                     std::size_t index_version,
                     std::shared_ptr<std::atomic<std::size_t>> live_version,
                     bool invalid = false)
        : hits_(std::move(hits)), index_version_(index_version),
          live_version_(std::move(live_version)), pos_(0), invalid_(invalid) {}

    CursorStatus next(GeoIndexEntry &entry) override {
        if (invalid_) {
            return CursorStatus::INVALID;
        }
        if (live_version_ && live_version_->load() != index_version_) {
            return CursorStatus::STALE;
        }
        if (pos_ >= hits_.size()) {
            return CursorStatus::END;
        }
        entry = hits_[pos_++];
        return CursorStatus::OK;
    }

    std::size_t estimatedResultCount() const noexcept override {
        return hits_.size();
    }

  private:
    std::vector<GeoIndexEntry> hits_;
    std::size_t index_version_;
    std::shared_ptr<std::atomic<std::size_t>> live_version_;
    std::size_t pos_;
    bool invalid_;
};

// ---------------------------------------------------------------------------
// RTreeKNNCursor — k-nearest-neighbour cursor (sorted by distance)
// ---------------------------------------------------------------------------

class RTreeKNNCursor final : public IRTreeCursor {
  public:
    RTreeKNNCursor(std::vector<GeoIndexEntry> hits, std::size_t k,
                   std::size_t index_version,
                   std::shared_ptr<std::atomic<std::size_t>> live_version,
                   bool invalid = false)
        : hits_(std::move(hits)), k_(k), index_version_(index_version),
          live_version_(std::move(live_version)), pos_(0), invalid_(invalid) {}

    CursorStatus next(GeoIndexEntry &entry) override {
        if (invalid_) {
            return CursorStatus::INVALID;
        }
        if (live_version_ && live_version_->load() != index_version_) {
            return CursorStatus::STALE;
        }
        if (pos_ >= hits_.size()) {
            return CursorStatus::END;
        }
        entry = hits_[pos_++];
        return CursorStatus::OK;
    }

    std::size_t estimatedResultCount() const noexcept override {
        return std::min(k_, hits_.size());
    }

  private:
    std::vector<GeoIndexEntry> hits_;
    std::size_t k_;
    std::size_t index_version_;
    std::shared_ptr<std::atomic<std::size_t>> live_version_;
    std::size_t pos_;
    bool invalid_;
};

// ---------------------------------------------------------------------------
// GeoRTreeIndex::Impl
// ---------------------------------------------------------------------------

struct GeoRTreeIndex::Impl {
    GeoRTree rtree;
    std::shared_ptr<std::atomic<std::size_t>> version =
        std::make_shared<std::atomic<std::size_t>>(0);

    std::vector<std::pair<std::string, GeometryInfo>> entries;
    mutable std::shared_mutex mutex;

    /**
     * @brief Bump Version.
     * @details Implements bumpVersion without additional internal calls.
     */
    void bumpVersion() {
        version->fetch_add(1, std::memory_order_release);
    }
};

// ---------------------------------------------------------------------------
// GeoRTreeIndex — public API
// ---------------------------------------------------------------------------

GeoRTreeIndex::GeoRTreeIndex() : impl_(std::make_unique<Impl>()) {}
GeoRTreeIndex::~GeoRTreeIndex() = default;

GeoRTreeIndex::GeoRTreeIndex(GeoRTreeIndex &&) noexcept            = default;
GeoRTreeIndex &GeoRTreeIndex::operator=(GeoRTreeIndex &&) noexcept = default;

std::size_t GeoRTreeIndex::size() const noexcept {
    std::shared_lock lock(impl_->mutex);
    return impl_->rtree.size();
}

/**
 * @brief Insert.
 * @param[in] key Input parameter.
 * @param[in] geom Input parameter.
 * @details Calls: emplace_back(), bumpVersion().
 */
GeoErrorCode GeoRTreeIndex::insert(
    const std::string &key, const GeometryInfo &geom) {
    std::unique_lock lock(impl_->mutex);
    impl_->entries.emplace_back(key, geom);
    const auto status = impl_->rtree.insert(key, geom);
    if (status != GeoErrorCode::OK) {
        impl_->entries.pop_back();
        return status;
    }
    impl_->bumpVersion();
    return GeoErrorCode::OK;
}

GeoErrorCode GeoRTreeIndex::bulkLoad(
    const std::vector<std::pair<std::string, GeometryInfo>> &entries) {
    GeoRTree replacement;
    const auto status = replacement.bulkLoad(entries);
    if (status != GeoErrorCode::OK) {
        return status;
    }
    auto replacement_entries = entries;
    std::unique_lock lock(impl_->mutex);
    impl_->rtree = std::move(replacement);
    impl_->entries = std::move(replacement_entries);
    impl_->bumpVersion();
    return GeoErrorCode::OK;
}

/**
 * @brief Clear.
 * @details Calls: bumpVersion().
 */
void GeoRTreeIndex::clear() {
    std::unique_lock lock(impl_->mutex);
    impl_->rtree.clear();
    impl_->entries.clear();
    impl_->bumpVersion();
}

/**
 * @brief Open Range Cursor.
 * @param[in] bbox Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), computeMBR(), push_back(), std::move().
 */
std::unique_ptr<IRTreeCursor> GeoRTreeIndex::openRangeCursor(const MBR &bbox) {
    if (!validMbr(bbox)) {
        return std::make_unique<RTreeRangeCursor>(
            std::vector<GeoIndexEntry>{}, impl_->version->load(), impl_->version,
            true);
    }
    std::shared_lock lock(impl_->mutex);
    // Materialise matching entries
    const auto &all = impl_->entries;
    std::vector<GeoIndexEntry> hits = {};

    hits.reserve(all.size() / 4 + 1); // optimistic reserve

    for (const auto &[key, geom] : all) {
        const auto mbr = geom.computeMBR();
        if (mbr.minx <= bbox.maxx && mbr.maxx >= bbox.minx && mbr.miny <= bbox.maxy && mbr.maxy >= bbox.miny) {
            hits.push_back({key, geom, 0.0});
        }
    }

    return std::make_unique<RTreeRangeCursor>(
        std::move(hits), impl_->version->load(), impl_->version);
}

/**
 * @brief Open KNNCursor.
 * @param[in] query_point Input parameter.
 * @param[in] k Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), mbrCentroid(), haversineDistanceM(), push_back(), std::min(), std::partial_sort(), begin().
 */
std::unique_ptr<IRTreeCursor> GeoRTreeIndex::openKNNCursor(const Coordinate &query_point, std::size_t k) {
    if (!std::isfinite(query_point.x) || !std::isfinite(query_point.y) ||
        query_point.x < kWgs84LonMin || query_point.x > kWgs84LonMax ||
        query_point.y < kWgs84LatMin || query_point.y > kWgs84LatMax) {
        return std::make_unique<RTreeKNNCursor>(
            std::vector<GeoIndexEntry>{}, 0, impl_->version->load(),
            impl_->version, true);
    }
    std::shared_lock lock(impl_->mutex);
    const auto &all = impl_->entries;

    // Build (distance, entry) list
    std::vector<GeoIndexEntry> candidates = {};

    candidates.reserve(all.size());
    for (const auto &[key, geom] : all) {
        const auto centroid = mbrCentroid(geom);
        const double dist   = haversineDistanceM(query_point.x, query_point.y, centroid.x, centroid.y);
        candidates.push_back({key, geom, dist});
    }

    // Partial sort to get k nearest
    const std::size_t take = std::min(k, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(take), candidates.end(),
                      [](const GeoIndexEntry &a, const GeoIndexEntry &b) { return a.distance_m < b.distance_m; });
    candidates.resize(take);

    return std::make_unique<RTreeKNNCursor>(
        std::move(candidates), k, impl_->version->load(), impl_->version);
}

} // namespace geo
} // namespace themis
