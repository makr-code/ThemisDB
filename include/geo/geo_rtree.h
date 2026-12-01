/**
 * @file geo_rtree.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.18
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "geo/geo_api_contract.h"
#include "utils/geo/ewkb.h"
#include <string>
#include <vector>
#include <memory>
#include <cstddef>

namespace themis {
namespace geo {

/**
 * @brief Result of a bounded GeoRTree range or point query.
 *
 * `status == OK` means the key set is complete. `QUERY_RESULT_TRUNCATED`
 * means @ref keys contains the first kSpatialQueryMaxResults hits and callers
 * must narrow the query or use a cursor-aware integration. Other error codes
 * indicate that the query was rejected and @ref keys is empty.
 */
struct GeoRTreeQueryResult {
    std::vector<std::string> keys;
    GeoErrorCode status{GeoErrorCode::OK};
    bool truncated{false};

    [[nodiscard]] bool empty() const noexcept { return keys.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return keys.size(); }
    [[nodiscard]] const std::string& operator[](std::size_t index) const {
        return keys[index];
    }
    [[nodiscard]] auto begin() const noexcept { return keys.begin(); }
    [[nodiscard]] auto end() const noexcept { return keys.end(); }
};

enum class GeoRTreeBackend {
    BOOST_RTREE,     ///< Spatial subdivision is available.
    LINEAR_FALLBACK, ///< Complete but degraded O(n) behavior.
};

/**
 * @brief Validates geometry accepted by a GeoRTree without publishing it.
 * @param geometry Geometry to validate as finite WGS84 SRID 4326 input.
 * @return OK or the canonical geometry validation error.
 */
[[nodiscard]] GeoErrorCode validateGeometryForIndex(
    const GeometryInfo& geometry);

class GeoRTree {
public:
    GeoRTree();
    ~GeoRTree();

    // Non-copyable, movable
    GeoRTree(const GeoRTree&) = delete;
    GeoRTree& operator=(const GeoRTree&) = delete;
    GeoRTree(GeoRTree&&) noexcept;
    GeoRTree& operator=(GeoRTree&&) noexcept;

    // ── Build ──────────────────────────────────────────────────────────────

    /**
     * @brief Validates and atomically replaces all indexed entries.
     *
     * @param entries Key/geometry pairs. Keys must be non-empty and geometries
     *        must be finite, structurally valid WGS84 geometry.
     * @return OK on replacement, or INDEX_CAPACITY_EXCEEDED/validation error
     *         without changing the previous index.
     * @note The operation is thread-safe. On failure, the prior index remains
     *       queryable.
     */
    [[nodiscard]] GeoErrorCode bulkLoad(
        const std::vector<std::pair<std::string, GeometryInfo>>& entries);

    /**
     * @brief Validates and inserts one geometry.
     * @param key Non-empty identifier returned by queries.
     * @param geom Finite, structurally valid WGS84 geometry.
     * @return OK or a geometry/capacity error; rejected input is not inserted.
     * @note Safe for concurrent readers and serialized with concurrent writes.
     */
    [[nodiscard]] GeoErrorCode insert(const std::string& key, const GeometryInfo& geom);

    /**
     * @brief Remove.
     * @param[in] key Input parameter.
     * @param[in] geom Input parameter.
     * @return True when the operation succeeds.
     */
    bool remove(const std::string& key, const GeometryInfo& geom);

    /**
     * @brief Clear.
     */
    void clear();


    /**
     * @brief Intersects.
     * @param[in] query_bbox Input parameter.
     * @return Return value.
     */
    [[nodiscard]] GeoRTreeQueryResult intersects(const MBR& query_bbox) const;

    /**
     * @brief Contains.
     * @param[in] x Input parameter.
     * @param[in] y Input parameter.
     * @return Return value.
     */
    [[nodiscard]] GeoRTreeQueryResult contains(double x, double y) const;


    /**
     * @brief Size.
     * @return Return value.
     */
    std::size_t size() const;

    /**
     * @brief Memory Bytes.
     * @return Return value.
     */
    std::size_t memoryBytes() const;

    /// @brief Reports the compiled query implementation; callers must label a
    ///        LINEAR_FALLBACK deployment as degraded for latency claims.
    [[nodiscard]] GeoRTreeBackend backend() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace geo
}  // namespace themis
