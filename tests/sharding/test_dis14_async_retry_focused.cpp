#include <gtest/gtest.h>

#include "sharding/stream_protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <system_error>
#endif

using namespace themisdb::streaming;
using namespace std::chrono_literals;

namespace {

std::string uniqueTestId() {
    return "dis14-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
}

std::optional<std::size_t> currentThreadCount() {
#ifdef __linux__
    std::error_code ec;
    std::size_t count = 0;
    for (std::filesystem::directory_iterator it("/proc/self/task", ec), end;
         !ec && it != end;
         it.increment(ec)) {
        ++count;
    }
    if (!ec) {
        return count;
    }
#endif
    return std::nullopt;
}

bool waitUntil(const std::function<bool()>& predicate, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(1ms);
    }
    return predicate();
}

void writeSource(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    ASSERT_TRUE(out.good());
    out.put('x');
    ASSERT_TRUE(out.good());
}

StreamFileInfo makeFileInfo(
    const std::string& file_id,
    const std::filesystem::path& source_path
) {
    StreamFileInfo file{};
    file.collection_name = "dis14-test";
    file.file_id = file_id;
    file.source_path = source_path.string();
    file.file_size = 1;
    file.compression = CompressionAlgorithm::NONE;
    return file;
}

StreamSessionConfig makeConfig() {
    StreamSessionConfig config{};
    config.chunk_size = 1;
    config.compression = CompressionAlgorithm::NONE;
    config.timeout_ms = 10000;
    config.max_retries = 2;
    config.retry_delay_ms = 5;
    return config;
}

} // namespace

TEST(StreamTransferRetryDIS14, RetriesTransientStagingFailureWithoutBlockingWorker) {
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);

    auto config = makeConfig();
    config.retry_delay_ms = 250;
    auto file = makeFileInfo(id + "/file", source);
    StreamTransferTask task(file, nullptr, config);

    ASSERT_TRUE(task.start());
    ASSERT_TRUE(waitUntil(
        [&task] { return task.getProgress().retry_count == 1; },
        2s));

    std::filesystem::create_directories(staging_root);
    EXPECT_TRUE(waitUntil([&task] { return task.isComplete(); }, 2s));
    EXPECT_FALSE(task.isFailed());
    EXPECT_EQ(task.getProgress().retry_count, 1u);
    EXPECT_TRUE(std::filesystem::exists(staging_root / "file_chunk_0.dat"));

    task.abort();
    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}

TEST(StreamTransferRetryDIS14, AbortBeforeStartIsTerminal) {
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);
    std::filesystem::create_directories(staging_root);

    auto config = makeConfig();
    auto file = makeFileInfo(id + "/file", source);
    StreamTransferTask task(file, nullptr, config);

    task.abort();
    EXPECT_TRUE(task.isFailed());
    EXPECT_FALSE(task.start());
    std::this_thread::sleep_for(20ms);

    EXPECT_FALSE(task.isComplete());
    EXPECT_FALSE(std::filesystem::exists(staging_root / "file_chunk_0.dat"));

    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}

TEST(StreamTransferRetryDIS14, AckForFinalChunkCompletesWithoutRetryDelay) {
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);

    auto config = makeConfig();
    config.retry_delay_ms = 5000;
    auto file = makeFileInfo(id + "/missing-parent/file", source);
    StreamTransferTask task(file, nullptr, config);

    ASSERT_TRUE(task.start());
    ASSERT_TRUE(waitUntil(
        [&task] { return task.getProgress().retry_count == 1; },
        2s));
    task.onChunkAck(0);

    EXPECT_TRUE(waitUntil([&task] { return task.isComplete(); }, 1s));
    EXPECT_FALSE(task.isFailed());
    EXPECT_EQ(task.getProgress().retry_count, 1u);

    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}

TEST(StreamTransferRetryDIS14, StopsAfterConfiguredRetryLimit) {
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);

    auto config = makeConfig();
    config.max_retries = 2;
    config.retry_delay_ms = 5;
    auto file = makeFileInfo(id + "/missing-parent/file", source);
    StreamTransferTask task(file, nullptr, config);

    ASSERT_TRUE(task.start());
    EXPECT_TRUE(waitUntil([&task] { return task.isFailed(); }, 2s));
    EXPECT_FALSE(task.isComplete());
    EXPECT_EQ(task.getProgress().retry_count, 2u);

    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}

TEST(StreamTransferRetryDIS14, DeadlineBoundsScheduledRetryDelay) {
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);

    auto config = makeConfig();
    config.timeout_ms = 150;
    config.max_retries = 8;
    config.retry_delay_ms = 2000;
    auto file = makeFileInfo(id + "/missing-parent/file", source);
    StreamTransferTask task(file, nullptr, config);

    const auto started_at = std::chrono::steady_clock::now();
    ASSERT_TRUE(task.start());
    EXPECT_TRUE(waitUntil([&task] { return task.isFailed(); }, 2s));
    EXPECT_LT(std::chrono::steady_clock::now() - started_at, 1s);
    EXPECT_EQ(task.getProgress().retry_count, 1u);

    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}

TEST(StreamTransferRetryDIS14, OneThousandFailuresUseBoundedWorkers) {
    constexpr std::size_t task_count = 1000;
    const auto id = uniqueTestId();
    const auto root = std::filesystem::temp_directory_path() / id;
    const auto source = root / "source.bin";
    const auto staging_root = std::filesystem::temp_directory_path() /
                              "themis_stream_staging" / id;
    std::filesystem::remove_all(staging_root);
    writeSource(source);

    auto config = makeConfig();
    config.max_retries = 1;
    config.retry_delay_ms = 1;
    std::vector<std::unique_ptr<StreamTransferTask>> tasks;
    tasks.reserve(task_count);

    const auto baseline_threads = currentThreadCount();
    for (std::size_t i = 0; i < task_count; ++i) {
        const auto file_id = id + "/missing-" + std::to_string(i) + "/file";
        tasks.push_back(std::make_unique<StreamTransferTask>(
            makeFileInfo(file_id, source), nullptr, config));
        ASSERT_TRUE(tasks.back()->start());
    }

    EXPECT_TRUE(waitUntil([&tasks] {
        return std::all_of(tasks.begin(), tasks.end(), [](const auto& task) {
            return task->isFailed();
        });
    }, 15s));

    if (baseline_threads) {
        const auto final_threads = currentThreadCount();
        ASSERT_TRUE(final_threads.has_value());
        EXPECT_LE(*final_threads, *baseline_threads + 4)
            << "the process-wide stream worker pool must not grow with task count";
    }
    for (const auto& task : tasks) {
        EXPECT_EQ(task->getProgress().retry_count, 1u);
    }

    tasks.clear();
    std::filesystem::remove_all(staging_root);
    std::filesystem::remove_all(root);
}
