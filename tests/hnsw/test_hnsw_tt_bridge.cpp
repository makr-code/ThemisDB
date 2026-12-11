/*
 * ThemisDB | File: test_hnsw_tt_bridge.cpp | Version: 1.0.0
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

/**
 * @file test_hnsw_tt_bridge.cpp
 * @brief Unit tests for HnswTTBridge (Phase 1 + persistence).
 *
 * Acceptance criteria:
 *
 * HnswTTBridge basic operations — HTB-04..HTB-07
 *   HTB-04  add() + search() returns results
 *   HTB-05  save() on a populated bridge succeeds and creates a file
 *   HTB-06  load() after save() restores all vectors (size + searchability)
 *   HTB-07  load() with a non-existent path returns false
 *
 * Persistence hardening — HTB-13..HTB-18
 *   HTB-13  huge entry counts are bounded and rejected
 *   HTB-14  overflowing core payload sizes are rejected
 *   HTB-15  core payload metadata is validated
 *   HTB-16  duplicate entry IDs are rejected
 *   HTB-17  cross-entry mode shapes are validated
 *   HTB-18  broken TT rank chains are rejected
 *   HTB-19  truncated payloads are rejected
 *   HTB-20  trailing bytes are rejected
 *   HTB-21  invalid magic is rejected
 *   HTB-22  unsupported versions are rejected
 */

#include <gtest/gtest.h>

#include "tensor/hnsw_tt_bridge.h"

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace themis::tensor;
using namespace themis::storage;

namespace {

std::vector<float> makeTestVec(size_t dim, float seed) {
    std::vector<float> v(dim);
    for (size_t i = 0; i < dim; ++i)
        v[i] = seed + static_cast<float>(i) * 0.05f;
    return v;
}

std::string htbTmpPath(const char* tag) {
    return std::string("/tmp/themis_htb_test_") + tag + ".bin";
}

template <typename T>
void writeHtbPod(std::ofstream& out, T value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void writeHtbHeader(std::ofstream& out, uint64_t entry_count) {
    out.write("THEMIS_HTB", 11);
    writeHtbPod<uint8_t>(out, 1);
    writeHtbPod<uint64_t>(out, entry_count);
}

void writeHtbSingleCoreEntry(std::ofstream& out, int64_t id,
                             uint64_t rl, uint64_t nn, uint64_t rr,
                             uint64_t nf, uint64_t floats_to_write) {
    writeHtbPod<int64_t>(out, id);
    writeHtbPod<uint32_t>(out, 1);
    writeHtbPod<uint64_t>(out, nn);
    writeHtbPod<double>(out, 1.0);
    writeHtbPod<double>(out, 0.0);
    writeHtbPod<uint32_t>(out, 1);
    writeHtbPod<uint64_t>(out, rl);
    writeHtbPod<uint64_t>(out, nn);
    writeHtbPod<uint64_t>(out, rr);
    writeHtbPod<uint64_t>(out, nf);
    for (uint64_t i = 0; i < floats_to_write; ++i) {
        writeHtbPod<float>(out, 1.0f);
    }
}

} // namespace

// ============================================================================
// HTB-04 — add + search round-trip
// ============================================================================

TEST(HnswTTBridge, HTB04_AddAndSearch) {
    HnswTTBridge bridge({}, 0);

    auto v1 = makeTestVec(8, 0.0f);
    auto v2 = makeTestVec(8, 1.0f);
    auto v3 = makeTestVec(8, 2.0f);

    ASSERT_TRUE(bridge.addFlat(1, v1.data(), v1.size()));
    ASSERT_TRUE(bridge.addFlat(2, v2.data(), v2.size()));
    ASSERT_TRUE(bridge.addFlat(3, v3.data(), v3.size()));
    EXPECT_EQ(bridge.size(), 3u);

    auto query = makeTestVec(8, 0.05f);
    auto results = bridge.searchFlat(query.data(), query.size(), 2);
    EXPECT_FALSE(results.empty());
    EXPECT_LE(results.size(), 2u);
    // Nearest neighbor should be id 1 (closest seed)
    EXPECT_EQ(results.front().id, 1);
}

// ============================================================================
// HTB-05 — save() on populated bridge creates a valid file
// ============================================================================

TEST(HnswTTBridge, HTB05_SavePopulatedBridgeSucceeds) {
    const std::string path = htbTmpPath("save");
    std::remove(path.c_str());

    HnswTTBridge bridge({}, 0);
    auto v1 = makeTestVec(8, 1.0f);
    auto v2 = makeTestVec(8, 2.0f);
    ASSERT_TRUE(bridge.addFlat(1, v1.data(), v1.size()));
    ASSERT_TRUE(bridge.addFlat(2, v2.data(), v2.size()));

    EXPECT_TRUE(bridge.save(path));

    std::ifstream chk(path, std::ios::binary);
    EXPECT_TRUE(chk.good());
}

// ============================================================================
// HTB-06 — load() after save() restores all vectors and search works
// ============================================================================

TEST(HnswTTBridge, HTB06_LoadAfterSaveRestoresVectorsAndSearch) {
    const std::string path = htbTmpPath("roundtrip");
    std::remove(path.c_str());

    auto v1 = makeTestVec(8, 0.0f);
    auto v2 = makeTestVec(8, 5.0f);
    auto v3 = makeTestVec(8, 10.0f);

    {
        HnswTTBridge bridge({}, 0);
        ASSERT_TRUE(bridge.addFlat(10, v1.data(), v1.size()));
        ASSERT_TRUE(bridge.addFlat(20, v2.data(), v2.size()));
        ASSERT_TRUE(bridge.addFlat(30, v3.data(), v3.size()));
        ASSERT_EQ(bridge.size(), 3u);
        ASSERT_TRUE(bridge.save(path));
    }

    HnswTTBridge loaded({}, 0);
    EXPECT_TRUE(loaded.load(path));
    EXPECT_EQ(loaded.size(), 3u);

    // Search should return results after load
    auto query = makeTestVec(8, 0.1f);
    auto results = loaded.searchFlat(query.data(), query.size(), 2);
    EXPECT_FALSE(results.empty());
    EXPECT_LE(results.size(), 2u);
}

// ============================================================================
// HTB-07 — load() with non-existent path returns false
// ============================================================================

TEST(HnswTTBridge, HTB07_LoadNonExistentPathReturnsFalse) {
    HnswTTBridge bridge({}, 0);
    EXPECT_FALSE(bridge.load("/tmp/no_such_htb_file_themis_test.bin"));
}

// ============================================================================
// HTB-08 — HNSW correctness at moderate scale
//
// Adds N vectors with linearly spaced seed values, queries with a seed very
// close to seed 0 and verifies that id 0 (nearest by construction) appears
// in the top-k results.  Validates recall correctness for both the hnswlib
// path (THEMIS_HNSW_ENABLED) and the linear-scan fallback.
// ============================================================================

TEST(HnswTTBridge, HTB08_RecallCorrectnessAtModerateScale) {
    constexpr int N = 120;
    constexpr size_t DIM = 16;

    HnswTTBridge bridge({}, 0);

    for (int i = 0; i < N; ++i) {
        auto v = makeTestVec(DIM, static_cast<float>(i) * 10.0f);
        ASSERT_TRUE(bridge.addFlat(static_cast<int64_t>(i), v.data(), v.size()));
    }
    EXPECT_EQ(bridge.size(), static_cast<size_t>(N));

    // Query extremely close to id 0
    auto query = makeTestVec(DIM, 0.001f);
    auto results = bridge.searchFlat(query.data(), query.size(), 5);
    ASSERT_FALSE(results.empty());
    EXPECT_LE(results.size(), 5u);

    // id 0 must be the top result (closest by seed)
    EXPECT_EQ(results.front().id, 0);

    // remove id 0, verify it is no longer returned
    EXPECT_TRUE(bridge.remove(0));
    EXPECT_EQ(bridge.size(), static_cast<size_t>(N - 1));

    auto results2 = bridge.searchFlat(query.data(), query.size(), 5);
    bool found_zero = false;
    for (const auto& r : results2) {
        if (r.id == 0) { found_zero = true; break; }
    }
    EXPECT_FALSE(found_zero);
}

// ============================================================================
// HTB-09 — save() / load() round-trip preserves HNSW search quality
// ============================================================================

TEST(HnswTTBridge, HTB09_PersistencePreservesSearchQuality) {
    const std::string path = htbTmpPath("scale_rt");
    std::remove(path.c_str());

    constexpr int N = 50;
    constexpr size_t DIM = 8;

    {
        HnswTTBridge bridge({}, 0);
        for (int i = 0; i < N; ++i) {
            auto v = makeTestVec(DIM, static_cast<float>(i));
            ASSERT_TRUE(bridge.addFlat(static_cast<int64_t>(i), v.data(), v.size()));
        }
        ASSERT_TRUE(bridge.save(path));
    }

    HnswTTBridge loaded({}, 0);
    ASSERT_TRUE(loaded.load(path));
    EXPECT_EQ(loaded.size(), static_cast<size_t>(N));

    // Nearest to seed ≈ 3.0 should be id 3
    auto query = makeTestVec(DIM, 3.05f);
    auto results = loaded.searchFlat(query.data(), query.size(), 3);
    ASSERT_FALSE(results.empty());
    EXPECT_EQ(results.front().id, 3);
}

// ============================================================================
// HTB-10 — fallback-only entries stay searchable and removable with HNSW live
// ============================================================================

TEST(HnswTTBridge, HTB10_FallbackOnlyEntryRemainsSearchableAndRemovable) {
    const std::string path = htbTmpPath("fallback_only");
    std::remove(path.c_str());

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(1, vector.data(), vector.size()));

    // An empty train has no sketch and is retained outside the HNSW graph.
    const TTTrain fallback_only_train;
    ASSERT_TRUE(bridge.add(2, fallback_only_train));
    EXPECT_EQ(bridge.size(), 2u);
    ASSERT_TRUE(bridge.save(path));

    HnswTTBridge loaded({}, 0);
    ASSERT_TRUE(loaded.load(path));
    EXPECT_EQ(loaded.size(), 2u);

    auto results = loaded.searchFlat(vector.data(), vector.size(), 2);
    ASSERT_EQ(results.size(), 2u);
    EXPECT_TRUE(std::any_of(results.begin(), results.end(),
                            [](const TensorSearchResult& result) {
                                return result.id == 2;
                            }));

    ASSERT_TRUE(loaded.remove(2));
    EXPECT_EQ(loaded.size(), 1u);

    results = loaded.searchFlat(vector.data(), vector.size(), 2);
    EXPECT_TRUE(std::none_of(results.begin(), results.end(),
                             [](const TensorSearchResult& result) {
                                 return result.id == 2;
                             }));
    std::remove(path.c_str());
}

// ============================================================================
// HTB-11 — concurrent searches keep the diagnostic counter accurate
// ============================================================================

TEST(HnswTTBridge, HTB11_ConcurrentSearchesKeepSearchCountAccurate) {
    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(1, vector.data(), vector.size()));

    const TTTrain* stored_train = bridge.get(1);
    ASSERT_NE(stored_train, nullptr);
    const TTTrain query = *stored_train;

    constexpr size_t kThreadCount = 8;
    constexpr size_t kSearchesPerThread = 64;
    std::vector<std::thread> workers;
    workers.reserve(kThreadCount);

    for (size_t i = 0; i < kThreadCount; ++i) {
        workers.emplace_back([&bridge, &query, kSearchesPerThread] {
            for (size_t search = 0; search < kSearchesPerThread; ++search) {
                (void)bridge.search(query, 1);
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_EQ(bridge.stats().total_searches,
              kThreadCount * kSearchesPerThread);
}

// ============================================================================
// HTB-12 — incompatible vector dimensions are rejected before HNSW access
// ============================================================================

TEST(HnswTTBridge, HTB12_DimensionMismatchDoesNotChangeIndex) {
    HnswTTBridge bridge({}, 0);
    auto vector8 = makeTestVec(8, 1.0f);
    auto vector4 = makeTestVec(4, 1.0f);
    ASSERT_TRUE(bridge.addFlat(1, vector8.data(), vector8.size()));

    EXPECT_FALSE(bridge.addFlat(2, vector4.data(), vector4.size()));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_TRUE(bridge.searchFlat(vector4.data(), vector4.size(), 1).empty());
    EXPECT_EQ(bridge.stats().total_searches, 0u);

    const auto results = bridge.searchFlat(vector8.data(), vector8.size(), 1);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().id, 1);
    EXPECT_EQ(bridge.stats().total_searches, 1u);
}

// ============================================================================
// HTB-13 — untrusted entry counts are bounded by remaining file bytes
// ============================================================================

TEST(HnswTTBridge, HTB13_HugeEntryCountRejectedWithoutChangingContents) {
    const std::string path = htbTmpPath("huge_count");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, uint64_t{1} << 60);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-14 — overflowing core payload sizes reject without allocating them
// ============================================================================

TEST(HnswTTBridge, HTB14_OverflowingCorePayloadRejectedWithoutChangingContents) {
    const std::string path = htbTmpPath("overflowing_core");
    const uint64_t mode_size = std::numeric_limits<uint64_t>::max() / 2;
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 1);
        writeHtbPod<int64_t>(out, 9);
        writeHtbPod<uint32_t>(out, 1);
        writeHtbPod<uint64_t>(out, mode_size);
        writeHtbPod<double>(out, 1.0);
        writeHtbPod<double>(out, 0.0);
        writeHtbPod<uint32_t>(out, 1);
        writeHtbPod<uint64_t>(out, 1);
        writeHtbPod<uint64_t>(out, mode_size);
        writeHtbPod<uint64_t>(out, 1);
        writeHtbPod<uint64_t>(out, mode_size);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-15 — payload metadata must match the actual TT core shape
// ============================================================================

TEST(HnswTTBridge, HTB15_CorePayloadMismatchRejectedAndContentsKept) {
    const std::string path = htbTmpPath("core_payload_mismatch");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 1);
        writeHtbSingleCoreEntry(out, 9, 1, 2, 1, 3, 3);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    bool loaded = true;
    EXPECT_NO_THROW(loaded = bridge.load(path));
    EXPECT_FALSE(loaded);
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-16 — duplicate IDs are rejected before state replacement
// ============================================================================

TEST(HnswTTBridge, HTB16_DuplicateIdRejectedAndContentsKept) {
    const std::string path = htbTmpPath("duplicate_id");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 2);
        writeHtbSingleCoreEntry(out, 9, 1, 2, 1, 2, 2);
        writeHtbSingleCoreEntry(out, 9, 1, 2, 1, 2, 2);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-17 — non-empty entries must share one TT mode shape
// ============================================================================

TEST(HnswTTBridge, HTB17_ModeShapeMismatchRejectedAndContentsKept) {
    const std::string path = htbTmpPath("mode_shape_mismatch");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 2);
        writeHtbSingleCoreEntry(out, 9, 1, 2, 1, 2, 2);
        writeHtbSingleCoreEntry(out, 10, 1, 3, 1, 3, 3);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-18 — TT rank chains must start and end at rank one
// ============================================================================

TEST(HnswTTBridge, HTB18_BrokenRankChainRejectedAndContentsKept) {
    const std::string path = htbTmpPath("rank_chain");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 1);
        writeHtbSingleCoreEntry(out, 9, 1, 2, 2, 4, 4);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-19 — truncated payloads are rejected without exceptions
// ============================================================================

TEST(HnswTTBridge, HTB19_TruncatedPayloadRejectedAndContentsKept) {
    const std::string path = htbTmpPath("truncated_payload");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 1);
        writeHtbPod<int64_t>(out, 9);
        writeHtbPod<uint32_t>(out, 1);
        writeHtbPod<uint64_t>(out, 2);
        writeHtbPod<double>(out, 1.0);
        writeHtbPod<double>(out, 0.0);
        writeHtbPod<uint32_t>(out, 1);
        writeHtbPod<uint64_t>(out, 1);
        writeHtbPod<uint64_t>(out, 2);
        writeHtbPod<uint64_t>(out, 1);
        writeHtbPod<uint64_t>(out, 2);
        writeHtbPod<float>(out, 1.0f);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    bool loaded = true;
    EXPECT_NO_THROW(loaded = bridge.load(path));
    EXPECT_FALSE(loaded);
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-20 — unexpected trailing bytes are rejected transactionally
// ============================================================================

TEST(HnswTTBridge, HTB20_TrailingBytesRejectedAndContentsKept) {
    const std::string path = htbTmpPath("trailing_bytes");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        writeHtbHeader(out, 0);
        writeHtbPod<uint32_t>(out, 0xDEADBEEF);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-21 — invalid file magic is rejected transactionally
// ============================================================================

TEST(HnswTTBridge, HTB21_InvalidMagicRejectedAndContentsKept) {
    const std::string path = htbTmpPath("invalid_magic");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write("NOT_THEMIS", 11);
        writeHtbPod<uint8_t>(out, 1);
        writeHtbPod<uint64_t>(out, 0);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    EXPECT_FALSE(bridge.load(path));
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}

// ============================================================================
// HTB-22 — unsupported file versions are rejected transactionally
// ============================================================================

TEST(HnswTTBridge, HTB22_UnsupportedVersionRejectedAndContentsKept) {
    const std::string path = htbTmpPath("unsupported_version");
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write("THEMIS_HTB", 11);
        writeHtbPod<uint8_t>(out, 0xFF);
        writeHtbPod<uint64_t>(out, 0);
    }

    HnswTTBridge bridge({}, 0);
    auto vector = makeTestVec(8, 1.0f);
    ASSERT_TRUE(bridge.addFlat(7, vector.data(), vector.size()));

    bool loaded = true;
    EXPECT_NO_THROW(loaded = bridge.load(path));
    EXPECT_FALSE(loaded);
    EXPECT_EQ(bridge.size(), 1u);
    EXPECT_NE(bridge.get(7), nullptr);
    std::remove(path.c_str());
}
