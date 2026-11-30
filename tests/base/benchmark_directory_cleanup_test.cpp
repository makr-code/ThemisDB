#include <gtest/gtest.h>

#include "../../benchmarks/benchmark_cleanup.h"

#include <filesystem>
#include <fstream>
#include <system_error>

TEST(BenchmarkDirectoryCleanup, ExplicitCleanupReleasesOwnership) {
    namespace fs = std::filesystem;
    themis::bench::ScopedBenchmarkDirectory root(fs::temp_directory_path(), "cleanup_test");
    fs::path released;
    {
        themis::bench::ScopedBenchmarkDirectory child(root.path(), "child");
        released = child.path();
        std::error_code error;
        ASSERT_TRUE(child.cleanup(error)) << error.message();
        ASSERT_FALSE(fs::exists(released));
        ASSERT_TRUE(fs::create_directory(released));
        std::ofstream marker(released / "marker");
        ASSERT_TRUE(marker.is_open());
        marker << "preserve";
        marker.close();
        ASSERT_FALSE(marker.fail());
    }
    EXPECT_TRUE(fs::exists(released / "marker"));
}

TEST(BenchmarkDirectoryCleanup, DestructorRemovesOwnedDirectory) {
    namespace fs = std::filesystem;
    themis::bench::ScopedBenchmarkDirectory root(fs::temp_directory_path(), "cleanup_test");
    fs::path owned;
    {
        themis::bench::ScopedBenchmarkDirectory child(root.path(), "child");
        owned = child.path();
        ASSERT_TRUE(fs::exists(owned));
    }
    EXPECT_FALSE(fs::exists(owned));
}

TEST(BenchmarkDirectoryCleanup, ReleasePreservesDirectoryAndTransfersOwnership) {
    namespace fs = std::filesystem;
    themis::bench::ScopedBenchmarkDirectory root(fs::temp_directory_path(), "cleanup_test");
    fs::path released;
    {
        themis::bench::ScopedBenchmarkDirectory child(root.path(), "child");
        const auto original = child.path();
        released = child.release();
        EXPECT_EQ(released, original);
        EXPECT_TRUE(child.path().empty());
        EXPECT_TRUE(child.release().empty());
    }
    EXPECT_TRUE(fs::is_directory(released));
}
