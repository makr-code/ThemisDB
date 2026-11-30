#include "index/ann_index.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {

using themis::index::ScaNN;
using themis::index::ScaNNConfig;

class SnapshotFile {
public:
    SnapshotFile() {
        std::random_device random;
        const auto root = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 32; ++attempt) {
            auto candidate = root / ("themis-scann-snapshot-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate)) {
                directory_ = std::move(candidate);
                path_ = directory_ / "snapshot.bin";
                return;
            }
        }
        throw std::runtime_error("Unable to create a unique ScaNN test directory");
    }

    ~SnapshotFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
        std::filesystem::remove(directory_, ignored);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
};

TEST(ScannSnapshot, BufferedVectorsCannotOverwriteExistingSnapshot) {
    SnapshotFile file;
    {
        std::ofstream existing(file.path(), std::ios::binary);
        ASSERT_TRUE(existing << "existing snapshot");
    }
    ScaNNConfig config;
    config.num_leaves = 1;
    config.pq_num_subspaces = 1;
    ScaNN index(config);
    EXPECT_FALSE(index.save(file.path().string()));
    const float value[] = {1, 0};
    ASSERT_TRUE(index.add(7, value, 2));
    EXPECT_FALSE(index.save(file.path().string()));
    std::ifstream existing(file.path(), std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(existing)), {});
    EXPECT_EQ(contents, "existing snapshot");
    existing.close();
    EXPECT_EQ(index.size(), 1);
    ASSERT_EQ(index.search(value, 2, 1).size(), 1);
    ASSERT_TRUE(index.save(file.path().string()));
    ScaNN restored(config);
    ASSERT_TRUE(restored.load(file.path().string()));
    const auto results = restored.search(value, 2, 1);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].id, 7);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
}

TEST(ScannSnapshot, FailedLoadPreservesExistingIndex) {
    ScaNNConfig config;
    config.num_leaves = 1;
    config.pq_num_subspaces = 1;
    ScaNN index(config);
    const float value[] = {1, 0};
    const int64_t label = 7;
    ASSERT_TRUE(index.build(value, &label, 1, 2));
    SnapshotFile file;
    {
        std::ofstream out(file.path(), std::ios::binary);
        const size_t dim = 2;
        const size_t leaves = 1;
        out.write(reinterpret_cast<const char*>(&dim), sizeof(dim));
        out.write(reinterpret_cast<const char*>(&leaves), sizeof(leaves));
        out.write(reinterpret_cast<const char*>(value), sizeof(float));
        ASSERT_TRUE(out.good());
    }
    EXPECT_FALSE(index.load(file.path().string()));
    const auto results = index.search(value, 2, 1);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].id, label);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
}

TEST(ScannSnapshot, LoadReplacesBufferedAndTrainedState) {
    ScaNNConfig config;
    config.num_leaves = 1;
    config.num_leaves_to_search = 1;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    const float replacement[] = {0, 1};
    const int64_t newLabel = 3;
    ScaNN source(config);
    ASSERT_TRUE(source.build(replacement, &newLabel, 1, 2));
    SnapshotFile file;
    ASSERT_TRUE(source.save(file.path().string()));

    const float old[] = {1, 0, -1, 0};
    const int64_t oldLabels[] = {1, 2};
    for (bool trained : {false, true}) {
        SCOPED_TRACE(trained);
        ScaNN index(config);
        if (trained) ASSERT_TRUE(index.build(old, oldLabels, 2, 2));
        else ASSERT_TRUE(index.add(1, old, 2));
        ASSERT_TRUE(index.load(file.path().string()));
        EXPECT_EQ(index.size(), 1);
        const auto results = index.search(replacement, 2, 2);
        ASSERT_EQ(results.size(), 1);
        EXPECT_EQ(results[0].id, newLabel);
        ASSERT_TRUE(index.add(4, old, 2));
        EXPECT_EQ(index.size(), 2);
    }
}

TEST(ScannSnapshot, RejectsInvalidLengthsAndNonFiniteDataWithoutMutation) {
    ScaNNConfig config;
    config.num_leaves = 1;
    config.pq_num_subspaces = 1;
    ScaNN index(config);
    const float value[] = {1, 0};
    const int64_t label = 7;
    ASSERT_TRUE(index.build(value, &label, 1, 2));
    SnapshotFile file;
    for (int scenario = 0; scenario < 6; ++scenario) {
        SCOPED_TRACE(scenario);
        {
            std::ofstream out(file.path(), std::ios::binary | std::ios::trunc);
            const size_t dim = scenario == 0 ? std::numeric_limits<size_t>::max() : 2;
            const size_t leaves = scenario == 1 ? std::numeric_limits<size_t>::max() : 1;
            const size_t count = scenario == 2 ? std::numeric_limits<size_t>::max() : 1;
            const float centroid[] = {scenario == 3 ? std::numeric_limits<float>::quiet_NaN() : 1, 0};
            const float stored[] = {scenario == 4 ? std::numeric_limits<float>::infinity() : 1, 0};
            out.write(reinterpret_cast<const char*>(&dim), sizeof(dim));
            out.write(reinterpret_cast<const char*>(&leaves), sizeof(leaves));
            out.write(reinterpret_cast<const char*>(centroid), sizeof(centroid));
            out.write(reinterpret_cast<const char*>(&count), sizeof(count));
            out.write(reinterpret_cast<const char*>(&label), sizeof(label));
            out.write(reinterpret_cast<const char*>(stored), sizeof(stored));
            if (scenario == 5) out.put('\0');
            ASSERT_TRUE(out.good());
        }
        EXPECT_FALSE(index.load(file.path().string()));
        const auto results = index.search(value, 2, 1);
        ASSERT_EQ(results.size(), 1);
        EXPECT_EQ(results[0].id, label);
    }
}

TEST(ScannUpsert, RebuildReplacesPreviouslyBuiltVectors) {
    ScaNNConfig config;
    config.num_leaves = 1;
    config.num_leaves_to_search = 1;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    ScaNN index(config);
    const float old[] = {1, 0, -1, 0};
    const int64_t oldLabels[] = {1, 2};
    ASSERT_TRUE(index.build(old, oldLabels, 2, 2));
    const float replacement[] = {0, 1};
    const int64_t newLabel = 3;
    ASSERT_TRUE(index.build(replacement, &newLabel, 1, 2));
    EXPECT_EQ(index.size(), 1);
    const auto results = index.search(replacement, 2, 3);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].id, newLabel);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
    const float invalid[] = {std::numeric_limits<float>::quiet_NaN(), 0};
    EXPECT_FALSE(index.build(invalid, &newLabel, 1, 2));
    EXPECT_FALSE(index.build(replacement, &newLabel, std::numeric_limits<size_t>::max(), 2));
    const float huge[] = {std::numeric_limits<float>::max(), 0,
                          std::numeric_limits<float>::max(), 0};
    EXPECT_FALSE(index.build(huge, nullptr, 2, 2));
    const auto afterFailure = index.search(replacement, 2, 1);
    ASSERT_EQ(afterFailure.size(), 1);
    EXPECT_EQ(afterFailure[0].id, newLabel);
}

TEST(ScannUpsert, FailedLazyTrainingPreservesBufferedVectors) {
    ScaNNConfig config;
    config.num_leaves = 0;
    ScaNN index(config);
    const float value[] = {1, 0};
    ASSERT_TRUE(index.add(7, value, 2));
    EXPECT_TRUE(index.search(value, 1, 1).empty());
    EXPECT_EQ(index.size(), 1);
    EXPECT_THROW(index.search(value, 2, 1), std::runtime_error);
    EXPECT_EQ(index.size(), 1);
    SnapshotFile file;
    EXPECT_FALSE(index.save(file.path().string()));
}

TEST(ScannUpsert, ReplacesLabelsBeforeAndAfterTraining) {
    for (bool use_ah : {false, true}) {
        SCOPED_TRACE(use_ah);
        ScaNNConfig config;
        config.num_leaves = 2;
        config.num_leaves_to_search = 2;
        config.enable_ah = use_ah;
        config.pq_num_subspaces = 1;
        config.pq_bits_per_subspace = 2;
        ScaNN index(config);

        const float initial[] = {1, 0};
        const float replacement[] = {0, 1};
        const float other[] = {-1, 0};
        ASSERT_TRUE(index.add(1, initial, 2));
        ASSERT_TRUE(index.add(1, replacement, 2));
        ASSERT_TRUE(index.add(2, other, 2));

        auto results = index.search(replacement, 2, 3);
        ASSERT_EQ(results.size(), 2);
        EXPECT_EQ(results[0].id, 1);
        EXPECT_FLOAT_EQ(results[0].distance, 0);
        EXPECT_EQ(index.size(), 2);

        EXPECT_FALSE(index.add(1, nullptr, 2));
        EXPECT_FALSE(index.add(1, initial, 1));
        const float invalid[] = {std::numeric_limits<float>::infinity(), 0};
        EXPECT_FALSE(index.add(1, invalid, 2));
        ASSERT_TRUE(index.add(1, initial, 2));
        results = index.search(initial, 2, 3);
        ASSERT_EQ(results.size(), 2);
        EXPECT_EQ(results[0].id, 1);
        EXPECT_FLOAT_EQ(results[0].distance, 0);
        EXPECT_EQ(results[1].id, 2);
        EXPECT_EQ(index.size(), 2);
    }
}

TEST(ScannUpsert, MovesUpdatedVectorToNearestLeaf) {
    ScaNNConfig config;
    config.num_leaves = 2;
    config.num_leaves_to_search = 1;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    ScaNN index(config);
    const float first[] = {1, 0};
    const float second[] = {-1, 0};
    const float replacement[] = {-0.75f, 0};
    ASSERT_TRUE(index.add(1, first, 2));
    ASSERT_TRUE(index.add(2, second, 2));
    ASSERT_FALSE(index.search(first, 2, 1).empty());
    ASSERT_TRUE(index.add(1, replacement, 2));

    const auto results = index.search(replacement, 2, 2);
    ASSERT_EQ(results.size(), 2);
    EXPECT_EQ(results[0].id, 1);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
    EXPECT_EQ(results[1].id, 2);
    EXPECT_EQ(index.size(), 2);
}

TEST(ScannUpsert, RemovesExistingDuplicatesAcrossLeaves) {
    ScaNNConfig config;
    config.num_leaves = 2;
    config.num_leaves_to_search = 2;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    ScaNN index(config);
    const float vectors[] = {1, 0, -1, 0, 0, 1};
    const int64_t labels[] = {1, 1, 2};
    const float replacement[] = {0, -1};
    ASSERT_TRUE(index.build(vectors, labels, 3, 2));
    ASSERT_TRUE(index.add(1, replacement, 2));

    const auto results = index.search(replacement, 2, 3);
    ASSERT_EQ(results.size(), 2);
    EXPECT_EQ(results[0].id, 1);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
    EXPECT_EQ(results[1].id, 2);
    EXPECT_EQ(index.size(), 2);
}

TEST(ScannUpsert, RemovesLabelsBeforeAndAfterTraining) {
    ScaNNConfig config;
    config.num_leaves = 2;
    config.num_leaves_to_search = 2;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    ScaNN index(config);
    const float first[] = {1, 0};
    const float second[] = {-1, 0};
    ASSERT_TRUE(index.add(1, first, 2));
    ASSERT_TRUE(index.add(2, second, 2));
    ASSERT_TRUE(index.remove(1));
    ASSERT_TRUE(index.remove(1));
    EXPECT_EQ(index.size(), 1);
    ASSERT_EQ(index.search(second, 2, 2).size(), 1);
    ASSERT_TRUE(index.add(1, first, 2));
    ASSERT_TRUE(index.remove(2));
    const auto results = index.search(first, 2, 2);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].id, 1);
    EXPECT_FLOAT_EQ(results[0].distance, 0);
    EXPECT_EQ(index.size(), 1);
}

TEST(ScannUpsert, RemovalClearsExistingDuplicatesAcrossLeaves) {
    ScaNNConfig config;
    config.num_leaves = 2;
    config.num_leaves_to_search = 2;
    config.pq_num_subspaces = 1;
    config.pq_bits_per_subspace = 2;
    ScaNN index(config);
    const float vectors[] = {1, 0, -1, 0, 0, 1};
    const int64_t labels[] = {1, 1, 2};
    ASSERT_TRUE(index.build(vectors, labels, 3, 2));
    ASSERT_TRUE(index.remove(1));
    const auto results = index.search(vectors, 2, 3);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].id, 2);
    EXPECT_EQ(index.size(), 1);
}

TEST(ScannUpsert, ExplicitBuildReplacesBufferedState) {
    ScaNNConfig config;
    config.num_leaves = 1;
    config.enable_ah = false;
    config.pq_num_subspaces = 1;
    ScaNN index(config);
    const float buffered[] = {1, 0};
    const float built[] = {0, 1};
    const int64_t label = 1;
    ASSERT_TRUE(index.add(label, buffered, 2));
    ASSERT_TRUE(index.build(built, &label, 1, 2));
    EXPECT_EQ(index.size(), 1);
    EXPECT_TRUE(index.add(label, built, 2));
    SnapshotFile file;
    EXPECT_TRUE(index.save(file.path().string()));
}

} // namespace
