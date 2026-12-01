/**
 * @file geo_rtree.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.18
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "geo/geo_rtree.h"
#include "utils/logger.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <utility>

// ── Boost.Geometry R-tree backend ─────────────────────────────────────────
#if defined(THEMIS_GEO_BOOST_BACKEND)
#  if __has_include(<boost/geometry/index/rtree.hpp>)
#    include <boost/geometry.hpp>
#    include <boost/geometry/geometries/box.hpp>
#    include <boost/geometry/geometries/point_xy.hpp>
#    include <boost/geometry/index/rtree.hpp>
#    define THEMIS_RTREE_BOOST 1
#  else
#    define THEMIS_RTREE_BOOST 0
#  endif
#else
#  define THEMIS_RTREE_BOOST 0
#endif

namespace themis {
namespace geo {

namespace {

constexpr std::size_t kValidationDepthLimit = 16;

GeoErrorCode validateCoordinateForIndex(const Coordinate& coordinate) {
    if (!std::isfinite(coordinate.x) || !std::isfinite(coordinate.y)) {
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    if (coordinate.z.has_value() && !std::isfinite(*coordinate.z)) {
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    if (coordinate.x < kWgs84LonMin || coordinate.x > kWgs84LonMax ||
        coordinate.y < kWgs84LatMin || coordinate.y > kWgs84LatMax) {
        return GeoErrorCode::COORDINATE_OUT_OF_BOUNDS;
    }
    return GeoErrorCode::OK;
}

GeoErrorCode validateCoordinateRangeForIndex(
    const std::vector<Coordinate>& coordinates,
    std::size_t& coordinate_count,
    bool closed_ring = false) {
    if (coordinate_count > kMaxGeometryCoordinates ||
        coordinates.size() > kMaxGeometryCoordinates - coordinate_count) {
        return GeoErrorCode::GEOMETRY_TOO_LARGE;
    }
    coordinate_count += coordinates.size();
    for (const auto& coordinate : coordinates) {
        const auto status = validateCoordinateForIndex(coordinate);
        if (status != GeoErrorCode::OK) {
            return status;
        }
    }
    if (closed_ring &&
        (coordinates.size() < 4 || coordinates.front().x != coordinates.back().x ||
         coordinates.front().y != coordinates.back().y)) {
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    return GeoErrorCode::OK;
}

GeoErrorCode validateGeometryForIndexImpl(
    const GeometryInfo& geometry, std::size_t depth, std::size_t& coordinate_count) {
    if (depth > kValidationDepthLimit || geometry.srid != 4326 ||
        geometry.has_m) {
        return geometry.srid == 4326 ? GeoErrorCode::GEOMETRY_INVALID
                                     : GeoErrorCode::UNSUPPORTED_GEOMETRY_TYPE;
    }

    if (geometry.isPoint()) {
        if (geometry.coords.size() != 1) {
            return GeoErrorCode::GEOMETRY_INVALID;
        }
        return validateCoordinateRangeForIndex(geometry.coords, coordinate_count);
    }
    if (geometry.isLineString()) {
        if (geometry.coords.size() < 2) {
            return GeoErrorCode::GEOMETRY_INVALID;
        }
        return validateCoordinateRangeForIndex(geometry.coords, coordinate_count);
    }
    if (geometry.type == GeometryType::MultiPoint ||
        geometry.type == GeometryType::MultiPointZ) {
        if (!geometry.geometries.empty()) {
            for (const auto& point : geometry.geometries) {
                if (!point.isPoint()) {
                    return GeoErrorCode::GEOMETRY_INVALID;
                }
                const auto status =
                    validateGeometryForIndexImpl(
                        point, depth + 1, coordinate_count);
                if (status != GeoErrorCode::OK) {
                    return status;
                }
            }
            return GeoErrorCode::OK;
        }
        if (!geometry.coords.empty()) {
            return validateCoordinateRangeForIndex(
                geometry.coords, coordinate_count);
        }
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    if (geometry.type == GeometryType::MultiLineString ||
        geometry.type == GeometryType::MultiLineStringZ) {
        if (!geometry.geometries.empty()) {
            for (const auto& line : geometry.geometries) {
                if (!line.isLineString()) {
                    return GeoErrorCode::GEOMETRY_INVALID;
                }
                const auto status =
                    validateGeometryForIndexImpl(
                        line, depth + 1, coordinate_count);
                if (status != GeoErrorCode::OK) {
                    return status;
                }
            }
            return GeoErrorCode::OK;
        }
        if (!geometry.rings.empty()) {
            for (const auto& line : geometry.rings) {
                if (line.size() < 2) {
                    return GeoErrorCode::GEOMETRY_INVALID;
                }
                const auto status =
                    validateCoordinateRangeForIndex(line, coordinate_count);
                if (status != GeoErrorCode::OK) {
                    return status;
                }
            }
            return GeoErrorCode::OK;
        }
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    if (geometry.isPolygon() || geometry.isMultiPolygon()) {
        if (!geometry.rings.empty()) {
            for (const auto& ring : geometry.rings) {
                const auto status =
                    validateCoordinateRangeForIndex(ring, coordinate_count, true);
                if (status != GeoErrorCode::OK) {
                    return status;
                }
            }
        } else if (!geometry.geometries.empty() &&
                   geometry.isMultiPolygon()) {
            for (const auto& polygon : geometry.geometries) {
                if (!polygon.isPolygon()) {
                    return GeoErrorCode::GEOMETRY_INVALID;
                }
                const auto status =
                    validateGeometryForIndexImpl(polygon, depth + 1, coordinate_count);
                if (status != GeoErrorCode::OK) {
                    return status;
                }
            }
        } else {
            return GeoErrorCode::GEOMETRY_INVALID;
        }
        return GeoErrorCode::OK;
    }
    if (geometry.isGeometryCollection()) {
        if (geometry.geometries.empty()) {
            return GeoErrorCode::GEOMETRY_INVALID;
        }
        for (const auto& member : geometry.geometries) {
            const auto status =
                validateGeometryForIndexImpl(member, depth + 1, coordinate_count);
            if (status != GeoErrorCode::OK) {
                return status;
            }
        }
        return GeoErrorCode::OK;
    }
    return GeoErrorCode::UNSUPPORTED_GEOMETRY_TYPE;
}

GeoErrorCode validateGeometryForIndexImpl(const GeometryInfo& geometry) {
    std::size_t coordinate_count = 0;
    return validateGeometryForIndexImpl(geometry, 0, coordinate_count);
}

GeoErrorCode validateMbrForIndex(const MBR& mbr) {
    if (!std::isfinite(mbr.minx) || !std::isfinite(mbr.miny) ||
        !std::isfinite(mbr.maxx) || !std::isfinite(mbr.maxy) ||
        mbr.minx > mbr.maxx || mbr.miny > mbr.maxy) {
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    return GeoErrorCode::OK;
}

GeoRTreeQueryResult boundedResult(
    const std::vector<std::string>& candidates) {
    GeoRTreeQueryResult result;
    result.truncated = candidates.size() > kSpatialQueryMaxResults;
    result.status = result.truncated ? GeoErrorCode::QUERY_RESULT_TRUNCATED
                                     : GeoErrorCode::OK;
    result.keys.assign(candidates.begin(),
                       candidates.begin() +
                           static_cast<std::ptrdiff_t>(
                               std::min(candidates.size(), kSpatialQueryMaxResults)));
    return result;
}

}  // namespace

GeoErrorCode validateGeometryForIndex(const GeometryInfo& geometry) {
    return validateGeometryForIndexImpl(geometry);
}

// ──────────────────────────────────────────────────────────────────────────
// Pimpl implementation — two variants selected at compile time
// ──────────────────────────────────────────────────────────────────────────

#if THEMIS_RTREE_BOOST

namespace bg  = boost::geometry;
namespace bgi = boost::geometry::index;

using BgPoint = bg::model::point<double, 2, bg::cs::cartesian>;
using BgBox   = bg::model::box<BgPoint>;

// Each node stores (bounding-box, key-string)
using RtreeValue = std::pair<BgBox, std::string>;
using RtreeType  = bgi::rtree<RtreeValue, bgi::rstar<16>>;

/**
 * @brief To Box.
 * @param[in] mbr Input parameter.
 * @return Return value.
 * @details Calls: BgBox(), BgPoint().
 */
static BgBox toBox(const MBR& mbr) {
    return BgBox(BgPoint(mbr.minx, mbr.miny), BgPoint(mbr.maxx, mbr.maxy));
}

/**
 * @brief Geometry Box.
 * @param[in] geom Input parameter.
 * @return Return value.
 * @details Calls: computeMBR(), toBox().
 */
static BgBox geometryBox(const GeometryInfo& geom) {
    MBR mbr = geom.computeMBR();
    // For a 2D point, computeMBR returns minx==maxx, miny==maxy — that's fine.
    return toBox(mbr);
}

struct GeoRTree::Impl {
    RtreeType tree;
    mutable std::shared_mutex mutex;

    GeoErrorCode bulkLoad(const std::vector<std::pair<std::string, GeometryInfo>>& entries) {
        // Build value range for bulk constructor (STR packing)
        std::vector<RtreeValue> values = {};

        values.reserve(entries.size());
        for (const auto& [key, geom] : entries) {
            values.emplace_back(geometryBox(geom), key);
        }
        // Reconstruct with bulk-insert constructor for STR packing
        RtreeType replacement(values.begin(), values.end());
        std::unique_lock lock(mutex);
        tree = std::move(replacement);
        return GeoErrorCode::OK;
    }

    /**
     * @brief Insert.
     * @param[in] key Input parameter.
     * @param[in] geom Input parameter.
     * @details Calls: RtreeValue(), geometryBox().
     */
    GeoErrorCode insert(const std::string& key, const GeometryInfo& geom) {
        std::unique_lock lock(mutex);
        if (tree.size() >= kSpatialIndexMaxEntries) {
            return GeoErrorCode::INDEX_CAPACITY_EXCEEDED;
        }
        tree.insert(RtreeValue(geometryBox(geom), key));
        return GeoErrorCode::OK;
    }

    /**
     * @brief Remove.
     * @param[in] key Input parameter.
     * @param[in] geom Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: RtreeValue(), geometryBox().
     */
    bool remove(const std::string& key, const GeometryInfo& geom) {
        std::unique_lock lock(mutex);
        return tree.remove(RtreeValue(geometryBox(geom), key)) > 0;
    }

    /**
     * @brief Clear.
     * @details Implements clear without additional internal calls.
     */
    void clear() {
        std::unique_lock lock(mutex);
        tree.clear();
    }

    std::size_t size() const {
        std::shared_lock lock(mutex);
        return tree.size();
    }

    std::vector<std::string> intersects(const MBR& query_bbox) const {
        std::shared_lock lock(mutex);
        BgBox qbox = toBox(query_bbox);
        std::vector<std::string> result = {};

        const auto result_limit = std::min(
            tree.size(), kSpatialQueryMaxResults + 1);
        result.reserve(result_limit);
        for (auto it = tree.qbegin(bgi::intersects(qbox)); it != tree.qend(); ++it) {
            result.push_back(it->second);
            if (result.size() == kSpatialQueryMaxResults + 1) {
                break;
            }
        }
        return result;
    }

    std::vector<std::string> contains(double x, double y) const {
        std::shared_lock lock(mutex);
        /**
         * @brief A geometry "contains" a point when the point lies within its MBR.
         * @param[in] x Input parameter.
         * @param[in] y Input parameter.
         * @return Return value.
         * @details We query with a degenerate box (point) and check containment.
         */
        BgPoint qpt(x, y);
        /**
         * @brief Qbox.
         * @param[in] qpt Input parameter.
         * @param[in] qpt Input parameter.
         * @return Return value.
         */
        BgBox   qbox(qpt, qpt);  // zero-area box at the query point
        std::vector<std::string> result = {};

        result.reserve(std::min(tree.size(), kSpatialQueryMaxResults + 1));
        for (auto it = tree.qbegin(bgi::intersects(qbox)); it != tree.qend(); ++it) {
            // The candidate MBR intersects the point; now verify containment.
            const BgBox& b = it->first;
            if (bg::get<0>(b.min_corner()) <= x && x <= bg::get<0>(b.max_corner()) &&
                bg::get<1>(b.min_corner()) <= y && y <= bg::get<1>(b.max_corner())) {
                result.push_back(it->second);
                if (result.size() == kSpatialQueryMaxResults + 1) {
                    break;
                }
            }
        }
        return result;
    }

    // Conservative memory estimate: each node ≈ 2 doubles × 2 corners + key
    std::size_t memoryBytes() const {
        std::shared_lock lock(mutex);
        constexpr std::size_t kNodeOverhead = 4 * sizeof(double) + 32;  // box + key avg
        return tree.size() * kNodeOverhead + sizeof(RtreeType);
    }
};

#else  // ── Linear-scan fallback (no Boost) ──────────────────────────────

struct Entry {
    MBR     mbr;
    std::string key = {};
};

struct GeoRTree::Impl {
    std::vector<Entry> entries;
    mutable std::shared_mutex mutex;

    GeoErrorCode bulkLoad(const std::vector<std::pair<std::string, GeometryInfo>>& in) {
        std::vector<Entry> replacement;
        replacement.reserve(in.size());
        for (const auto& [key, geom] : in) {
            replacement.push_back({geom.computeMBR(), key});
        }
        std::unique_lock lock(mutex);
        entries.swap(replacement);
        return GeoErrorCode::OK;
    }

    /**
     * @brief Insert.
     * @param[in] key Input parameter.
     * @param[in] geom Input parameter.
     * @details Calls: push_back(), computeMBR().
     */
    GeoErrorCode insert(const std::string& key, const GeometryInfo& geom) {
        std::unique_lock lock(mutex);
        if (entries.size() >= kSpatialIndexMaxEntries) {
            return GeoErrorCode::INDEX_CAPACITY_EXCEEDED;
        }
        entries.push_back({geom.computeMBR(), key});
        return GeoErrorCode::OK;
    }

    /**
     * @brief Remove.
     * @param[in] key Input parameter.
     * @param[in] geom Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: computeMBR(), begin(), end(), erase().
     */
    bool remove(const std::string& key, const GeometryInfo& geom) {
        std::unique_lock lock(mutex);
        MBR mbr = geom.computeMBR();
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (it->key == key &&
                it->mbr.minx == mbr.minx && it->mbr.maxx == mbr.maxx &&
                it->mbr.miny == mbr.miny && it->mbr.maxy == mbr.maxy) {
                entries.erase(it);
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Clear.
     * @details Implements clear without additional internal calls.
     */
    void clear() {
        std::unique_lock lock(mutex);
        entries.clear();
    }

    std::size_t size() const {
        std::shared_lock lock(mutex);
        return entries.size();
    }

    std::vector<std::string> intersects(const MBR& query_bbox) const {
        std::shared_lock lock(mutex);
        std::vector<std::string> result = {};

        result.reserve(
            std::min(entries.size(), kSpatialQueryMaxResults + 1));
        for (const auto& e : entries) {
            if (e.mbr.intersects(query_bbox)) {
                result.push_back(e.key);
                if (result.size() == kSpatialQueryMaxResults + 1) {
                    break;
                }
            }
        }
        return result;
    }

    std::vector<std::string> contains(double x, double y) const {
        std::shared_lock lock(mutex);
        std::vector<std::string> result = {};

        result.reserve(
            std::min(entries.size(), kSpatialQueryMaxResults + 1));
        for (const auto& e : entries) {
            if (e.mbr.contains(x, y)) {
                result.push_back(e.key);
                if (result.size() == kSpatialQueryMaxResults + 1) {
                    break;
                }
            }
        }
        return result;
    }

    std::size_t memoryBytes() const {
        std::shared_lock lock(mutex);
        constexpr std::size_t kEntrySize = sizeof(Entry);
        return entries.capacity() * kEntrySize + sizeof(*this);
    }
};

#endif  // THEMIS_RTREE_BOOST

// ──────────────────────────────────────────────────────────────────────────
// GeoRTree public API
// ──────────────────────────────────────────────────────────────────────────

GeoRTree::GeoRTree()  : impl_(std::make_unique<Impl>()) {}
GeoRTree::~GeoRTree() = default;

GeoRTree::GeoRTree(GeoRTree&&) noexcept            = default;
GeoRTree& GeoRTree::operator=(GeoRTree&&) noexcept = default;

GeoErrorCode GeoRTree::bulkLoad(
    const std::vector<std::pair<std::string, GeometryInfo>>& entries) {
    if (entries.size() > kSpatialIndexMaxEntries) {
        return GeoErrorCode::INDEX_CAPACITY_EXCEEDED;
    }
    for (const auto& [key, geometry] : entries) {
        if (key.empty()) {
            return GeoErrorCode::GEOMETRY_INVALID;
        }
        const auto status = validateGeometryForIndex(geometry);
        if (status != GeoErrorCode::OK) {
            return status;
        }
    }

    try {
        const auto status = impl_->bulkLoad(entries);
        if (status != GeoErrorCode::OK) {
            return status;
        }
    } catch (const std::exception& ex) {
        THEMIS_ERROR("GeoRTree::bulkLoad failed: {}", ex.what());
        return GeoErrorCode::INTERNAL_ERROR;
    }
    THEMIS_INFO("GeoRTree::bulkLoad completed: entries={}, geo_index_bytes_allocated={}",
                impl_->size(), impl_->memoryBytes());
    return GeoErrorCode::OK;
}

/**
 * @brief Insert.
 * @param[in] key Input parameter.
 * @param[in] geom Input parameter.
 * @details Calls: THEMIS_INFO(), memoryBytes().
 */
GeoErrorCode GeoRTree::insert(const std::string& key, const GeometryInfo& geom) {
    if (key.empty()) {
        return GeoErrorCode::GEOMETRY_INVALID;
    }
    const auto validation = validateGeometryForIndex(geom);
    if (validation != GeoErrorCode::OK) {
        return validation;
    }
    try {
        const auto status = impl_->insert(key, geom);
        if (status != GeoErrorCode::OK) {
            return status;
        }
    } catch (const std::exception& ex) {
        THEMIS_ERROR("GeoRTree::insert failed for key='{}': {}", key, ex.what());
        return GeoErrorCode::INTERNAL_ERROR;
    }
    THEMIS_INFO("GeoRTree::insert: key={}, geo_index_bytes_allocated={}",
                key, impl_->memoryBytes());
    return GeoErrorCode::OK;
}

/**
 * @brief Remove.
 * @param[in] key Input parameter.
 * @param[in] geom Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_WARN().
 */
bool GeoRTree::remove(const std::string& key, const GeometryInfo& geom) {
    bool removed = impl_->remove(key, geom);
    if (!removed) {
        THEMIS_WARN("GeoRTree::remove: key='{}' not found in index", key);
    }
    return removed;
}

/**
 * @brief Clear.
 * @details Implements clear without additional internal calls.
 */
void GeoRTree::clear() {
    impl_->clear();
}

GeoRTreeQueryResult GeoRTree::intersects(const MBR& query_bbox) const {
    if (validateMbrForIndex(query_bbox) != GeoErrorCode::OK) {
        return {{}, GeoErrorCode::GEOMETRY_INVALID, false};
    }
    return boundedResult(impl_->intersects(query_bbox));
}

GeoRTreeQueryResult GeoRTree::contains(double x, double y) const {
    const auto status = validateCoordinateForIndex(Coordinate{x, y});
    if (status != GeoErrorCode::OK) {
        return {{}, status, false};
    }
    return boundedResult(impl_->contains(x, y));
}

std::size_t GeoRTree::size() const {
    return impl_->size();
}

std::size_t GeoRTree::memoryBytes() const {
    return impl_->memoryBytes();
}

GeoRTreeBackend GeoRTree::backend() const noexcept {
#if THEMIS_RTREE_BOOST
    return GeoRTreeBackend::BOOST_RTREE;
#else
    return GeoRTreeBackend::LINEAR_FALLBACK;
#endif
}

}  // namespace geo
}  // namespace themis
