#include <gtest/gtest.h>
#include "geo/geo_rtree.h"
#include "utils/geo/ewkb.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace themis::geo;

class GeoRTreeTest : public ::testing::Test {
protected:
    GeoRTree tree_;

    // Helper: create a Point geometry
    static GeometryInfo makePoint(double x, double y) {
        GeometryInfo g(GeometryType::Point);
        g.coords.emplace_back(x, y);
        return g;
    }

    // Helper: create a Polygon geometry from a bounding box
    static GeometryInfo makeBox(double minx, double miny, double maxx, double maxy) {
        GeometryInfo g(GeometryType::Polygon);
        std::vector<Coordinate> ring = {
            {minx, miny}, {maxx, miny}, {maxx, maxy}, {minx, maxy}, {minx, miny}
        };
        g.rings.push_back(ring);
        return g;
    }

    static bool contains_key(const std::vector<std::string>& v, const std::string& key) {
        return std::find(v.begin(), v.end(), key) != v.end();
    }

    void insertOk(const std::string& key, const GeometryInfo& geometry) {
        ASSERT_EQ(tree_.insert(key, geometry), GeoErrorCode::OK);
    }

    void bulkLoadOk(
        const std::vector<std::pair<std::string, GeometryInfo>>& entries) {
        ASSERT_EQ(tree_.bulkLoad(entries), GeoErrorCode::OK);
    }
};

// ── Construction ──────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, DefaultConstructor_EmptyIndex) {
    EXPECT_EQ(tree_.size(), 0u);
    // memoryBytes() includes Impl struct overhead even when empty;
    // require it is non-zero (struct overhead) but below an unreasonable ceiling.
    EXPECT_GT(tree_.memoryBytes(), 0u);
    EXPECT_LT(tree_.memoryBytes(), 1024u);
    const auto backend = tree_.backend();
    EXPECT_TRUE(backend == GeoRTreeBackend::BOOST_RTREE ||
                backend == GeoRTreeBackend::LINEAR_FALLBACK);
}

// ── Insert ────────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, Insert_SinglePoint) {
    EXPECT_EQ(tree_.insert("p1", makePoint(13.4, 52.5)), GeoErrorCode::OK);
    EXPECT_EQ(tree_.size(), 1u);
}

TEST_F(GeoRTreeTest, Insert_MultipleGeometries) {
    insertOk("p1", makePoint(13.4, 52.5));
    insertOk("p2", makePoint(2.35, 48.85));
    insertOk("b1", makeBox(10.0, 50.0, 15.0, 55.0));
    EXPECT_EQ(tree_.size(), 3u);
}

// ── BulkLoad ──────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, BulkLoad_Empty) {
    bulkLoadOk({});
    EXPECT_EQ(tree_.size(), 0u);
}

TEST_F(GeoRTreeTest, BulkLoad_ReplacesPreviousContent) {
    insertOk("old", makePoint(0.0, 0.0));
    EXPECT_EQ(tree_.size(), 1u);

    bulkLoadOk({{"new1", makePoint(1.0, 1.0)}, {"new2", makePoint(2.0, 2.0)}});
    EXPECT_EQ(tree_.size(), 2u);

    // The old entry must no longer be reachable
    auto result = tree_.intersects(MBR(-0.5, -0.5, 0.5, 0.5));
    EXPECT_EQ(result.status, GeoErrorCode::OK);
    EXPECT_TRUE(result.empty());
}

TEST_F(GeoRTreeTest, BulkLoad_ManyPoints) {
    std::vector<std::pair<std::string, GeometryInfo>> entries;
    for (int i = 0; i < 200; ++i) {
        entries.emplace_back("pt_" + std::to_string(i),
                             makePoint(static_cast<double>(i) * 0.5,
                                       static_cast<double>(i) * 0.25));
    }
    bulkLoadOk(entries);
    EXPECT_EQ(tree_.size(), 200u);
}

// ── Remove ────────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, Remove_ExistingEntry) {
    auto geom = makePoint(13.4, 52.5);
    insertOk("berlin", geom);
    EXPECT_EQ(tree_.size(), 1u);

    bool removed = tree_.remove("berlin", geom);
    EXPECT_TRUE(removed);
    EXPECT_EQ(tree_.size(), 0u);
}

TEST_F(GeoRTreeTest, Remove_NonExistentKeyReturnsFalse) {
    auto geom = makePoint(1.0, 1.0);
    bool removed = tree_.remove("ghost", geom);
    EXPECT_FALSE(removed);
}

TEST_F(GeoRTreeTest, Remove_LeavesOtherEntriesIntact) {
    auto g1 = makePoint(1.0, 1.0);
    auto g2 = makePoint(5.0, 5.0);
    insertOk("a", g1);
    insertOk("b", g2);

    tree_.remove("a", g1);
    EXPECT_EQ(tree_.size(), 1u);

    auto result = tree_.intersects(MBR(4.0, 4.0, 6.0, 6.0));
    const auto& res = result.keys;
    ASSERT_EQ(res.size(), 1u);
    EXPECT_EQ(res[0], "b");
}

// ── Clear ─────────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, Clear_ResetsIndex) {
    insertOk("a", makePoint(1.0, 1.0));
    insertOk("b", makePoint(2.0, 2.0));
    tree_.clear();
    EXPECT_EQ(tree_.size(), 0u);
    EXPECT_TRUE(tree_.intersects(MBR(-180, -90, 180, 90)).empty());
}

// ── Intersects ────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, Intersects_PointInsideBBox) {
    insertOk("berlin", makePoint(13.4, 52.5));
    insertOk("paris",  makePoint(2.35, 48.85));

    auto result = tree_.intersects(MBR(12.0, 51.0, 15.0, 54.0));  // covers Berlin
    const auto& res = result.keys;
    ASSERT_EQ(res.size(), 1u);
    EXPECT_EQ(res[0], "berlin");
}

TEST_F(GeoRTreeTest, Intersects_NothingInBBox) {
    insertOk("berlin", makePoint(13.4, 52.5));
    auto result = tree_.intersects(MBR(0.0, 0.0, 1.0, 1.0));
    EXPECT_TRUE(result.empty());
}

TEST_F(GeoRTreeTest, Intersects_MultipleHits) {
    insertOk("a", makePoint(1.0, 1.0));
    insertOk("b", makePoint(2.0, 2.0));
    insertOk("c", makePoint(50.0, 50.0));

    auto result = tree_.intersects(MBR(0.0, 0.0, 3.0, 3.0));
    const auto& res = result.keys;
    ASSERT_EQ(res.size(), 2u);
    EXPECT_TRUE(contains_key(res, "a"));
    EXPECT_TRUE(contains_key(res, "b"));
    EXPECT_FALSE(contains_key(res, "c"));
}

TEST_F(GeoRTreeTest, Intersects_OverlappingPolygons) {
    // Box A: [0,0]-[4,4]
    insertOk("boxA", makeBox(0.0, 0.0, 4.0, 4.0));
    // Box B: [3,3]-[7,7]  overlaps A
    insertOk("boxB", makeBox(3.0, 3.0, 7.0, 7.0));
    // Box C: [10,10]-[15,15]  does not overlap query
    insertOk("boxC", makeBox(10.0, 10.0, 15.0, 15.0));

    // Query MBR intersects A and B
    auto result = tree_.intersects(MBR(2.0, 2.0, 5.0, 5.0));
    const auto& res = result.keys;
    EXPECT_TRUE(contains_key(res, "boxA"));
    EXPECT_TRUE(contains_key(res, "boxB"));
    EXPECT_FALSE(contains_key(res, "boxC"));
}

TEST_F(GeoRTreeTest, Intersects_WorldQuery_ReturnsAll) {
    insertOk("p1", makePoint(13.4, 52.5));
    insertOk("p2", makePoint(-74.0, 40.7));
    insertOk("p3", makePoint(139.7, 35.7));

    auto result = tree_.intersects(MBR(-180.0, -90.0, 180.0, 90.0));
    EXPECT_EQ(result.size(), 3u);
}

// ── Contains ──────────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, Contains_PointInsidePolygon) {
    // Box covering Germany roughly: [6,47]-[15,55]
    insertOk("germany", makeBox(6.0, 47.0, 15.0, 55.0));

    // Berlin (13.4, 52.5) is inside
    auto result = tree_.contains(13.4, 52.5);
    const auto& res = result.keys;
    ASSERT_EQ(res.size(), 1u);
    EXPECT_EQ(res[0], "germany");
}

TEST_F(GeoRTreeTest, Contains_PointOutsideAllGeometries) {
    insertOk("germany", makeBox(6.0, 47.0, 15.0, 55.0));

    // Tokyo (139.7, 35.7) is outside Germany's MBR
    auto result = tree_.contains(139.7, 35.7);
    EXPECT_TRUE(result.empty());
}

TEST_F(GeoRTreeTest, Contains_MultipleContainingBoxes) {
    insertOk("large",  makeBox(0.0, 0.0, 10.0, 10.0));
    insertOk("small",  makeBox(3.0, 3.0, 7.0, 7.0));
    insertOk("other",  makeBox(20.0, 20.0, 30.0, 30.0));

    // Point (5, 5) is inside both "large" and "small"
    auto result = tree_.contains(5.0, 5.0);
    const auto& res = result.keys;
    EXPECT_EQ(res.size(), 2u);
    EXPECT_TRUE(contains_key(res, "large"));
    EXPECT_TRUE(contains_key(res, "small"));
    EXPECT_FALSE(contains_key(res, "other"));
}

TEST_F(GeoRTreeTest, Contains_PointOnMBRBoundary) {
    insertOk("box", makeBox(0.0, 0.0, 5.0, 5.0));

    // Corners and edges should be inside (MBR::contains is inclusive)
    EXPECT_FALSE(tree_.contains(0.0, 0.0).empty());
    EXPECT_FALSE(tree_.contains(5.0, 5.0).empty());
    EXPECT_FALSE(tree_.contains(2.5, 0.0).empty());  // bottom edge
}

// ── Memory reporting ──────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, MemoryBytes_GrowsWithInserts) {
    std::size_t before = tree_.memoryBytes();
    insertOk("p1", makePoint(1.0, 1.0));
    insertOk("p2", makePoint(2.0, 2.0));
    std::size_t after = tree_.memoryBytes();
    EXPECT_GE(after, before);  // must not shrink
    EXPECT_GT(after, 0u);
}

TEST_F(GeoRTreeTest, MemoryBytes_BulkLoad) {
    std::vector<std::pair<std::string, GeometryInfo>> entries;
    for (int i = 0; i < 100; ++i) {
        entries.emplace_back("k" + std::to_string(i), makePoint(i * 0.1, i * 0.1));
    }
    bulkLoadOk(entries);
    EXPECT_GT(tree_.memoryBytes(), 0u);
}

// ── Move semantics ────────────────────────────────────────────────────────

TEST_F(GeoRTreeTest, MoveConstructor) {
    insertOk("p1", makePoint(1.0, 1.0));
    GeoRTree moved(std::move(tree_));
    EXPECT_EQ(moved.size(), 1u);
    auto result = moved.intersects(MBR(0.5, 0.5, 1.5, 1.5));
    const auto& res = result.keys;
    ASSERT_EQ(res.size(), 1u);
    EXPECT_EQ(res[0], "p1");
}

TEST_F(GeoRTreeTest, MoveAssignment) {
    insertOk("p1", makePoint(1.0, 1.0));
    GeoRTree other;
    other = std::move(tree_);
    EXPECT_EQ(other.size(), 1u);
}

TEST_F(GeoRTreeTest, InsertRejectsInvalidGeometryWithoutMutation) {
    GeometryInfo invalid(GeometryType::Point);
    EXPECT_EQ(tree_.insert("invalid", invalid), GeoErrorCode::GEOMETRY_INVALID);
    EXPECT_EQ(tree_.size(), 0u);
}

TEST_F(GeoRTreeTest, InsertRejectsNonFiniteAndOutOfBoundsCoordinates) {
    GeometryInfo non_finite(GeometryType::Point);
    non_finite.coords.emplace_back(
        std::numeric_limits<double>::quiet_NaN(), 0.0);
    EXPECT_EQ(tree_.insert("nan", non_finite), GeoErrorCode::GEOMETRY_INVALID);

    GeometryInfo out_of_bounds(GeometryType::Point);
    out_of_bounds.coords.emplace_back(181.0, 0.0);
    EXPECT_EQ(tree_.insert("east", out_of_bounds),
              GeoErrorCode::COORDINATE_OUT_OF_BOUNDS);
    EXPECT_EQ(tree_.size(), 0u);
}

TEST_F(GeoRTreeTest, BulkLoadFailureIsAtomic) {
    ASSERT_EQ(tree_.insert("existing", makePoint(1.0, 1.0)),
              GeoErrorCode::OK);

    GeometryInfo invalid(GeometryType::Polygon);
    invalid.rings.push_back({{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}});
    EXPECT_EQ(tree_.bulkLoad({{"invalid", invalid}}),
              GeoErrorCode::GEOMETRY_INVALID);
    EXPECT_EQ(tree_.size(), 1u);
    EXPECT_EQ(tree_.intersects(MBR(0.5, 0.5, 1.5, 1.5)).keys,
              std::vector<std::string>{"existing"});
}

TEST_F(GeoRTreeTest, InvalidQueryFailsClosed) {
    ASSERT_EQ(tree_.insert("p1", makePoint(1.0, 1.0)), GeoErrorCode::OK);

    const auto invalid_bbox =
        tree_.intersects(MBR(2.0, 0.0, 1.0, 1.0));
    EXPECT_EQ(invalid_bbox.status, GeoErrorCode::GEOMETRY_INVALID);
    EXPECT_TRUE(invalid_bbox.empty());

    const auto invalid_point =
        tree_.contains(std::numeric_limits<double>::infinity(), 1.0);
    EXPECT_EQ(invalid_point.status, GeoErrorCode::GEOMETRY_INVALID);
    EXPECT_TRUE(invalid_point.empty());
}

TEST_F(GeoRTreeTest, RejectsNonWgs84Geometry) {
    auto geometry = makePoint(1.0, 1.0);
    geometry.srid = 3857;
    EXPECT_EQ(tree_.insert("web-mercator", geometry),
              GeoErrorCode::UNSUPPORTED_GEOMETRY_TYPE);
    EXPECT_EQ(tree_.size(), 0u);
}

TEST_F(GeoRTreeTest, QueryResultLimitIsExplicitAndBounded) {
    std::vector<std::pair<std::string, GeometryInfo>> entries;
    entries.reserve(kSpatialQueryMaxResults + 1);
    for (std::size_t i = 0; i < kSpatialQueryMaxResults + 1; ++i) {
        entries.emplace_back("p" + std::to_string(i), makePoint(0.0, 0.0));
    }
    ASSERT_EQ(tree_.bulkLoad(entries), GeoErrorCode::OK);

    const auto result =
        tree_.intersects(MBR(-1.0, -1.0, 1.0, 1.0));
    EXPECT_EQ(result.status, GeoErrorCode::QUERY_RESULT_TRUNCATED);
    EXPECT_TRUE(result.truncated);
    EXPECT_EQ(result.size(), kSpatialQueryMaxResults);
}
