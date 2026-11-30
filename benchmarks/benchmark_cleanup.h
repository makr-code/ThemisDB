// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace themis::bench {

inline bool removeBenchmarkDirectory(const std::filesystem::path& path,
                                     std::error_code& error) {
    constexpr size_t cleanup_attempts = 6;
    for (size_t attempt = 0; attempt < cleanup_attempts; ++attempt) {
        error.clear();
        std::filesystem::remove_all(path, error);
        if (!error) {
            return true;
        }
        if (attempt + 1 < cleanup_attempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << attempt)));
        }
    }
    return false;
}

class ScopedBenchmarkDirectory {
public:
    ScopedBenchmarkDirectory(const std::filesystem::path& root, const std::string& prefix) {
        std::error_code error;
        std::filesystem::create_directories(root, error);
        if (error) {
            throw std::runtime_error("Cannot create benchmark directory root: " + error.message());
        }
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = root / (prefix + "_" +
                std::to_string(id) + "_" + std::to_string(attempt));
            error.clear();
            if (std::filesystem::create_directory(candidate, error)) {
                path_ = candidate;
                return;
            }
            if (error) {
                throw std::runtime_error("Cannot create benchmark directory: " +
                                         error.message());
            }
        }
        throw std::runtime_error("Cannot allocate unique benchmark directory");
    }

    ScopedBenchmarkDirectory(const ScopedBenchmarkDirectory&) = delete;
    ScopedBenchmarkDirectory& operator=(const ScopedBenchmarkDirectory&) = delete;

    bool cleanup(std::error_code& error) {
        error.clear();
        if (path_.empty()) {
            return true;
        }
        if (!removeBenchmarkDirectory(path_, error)) {
            return false;
        }
        path_.clear();
        return true;
    }

    /**
     * @brief Relinquish cleanup ownership when an output directory must persist.
     * @return The owned path, or an empty path if ownership was already released.
     * @note The caller becomes responsible for the directory. This operation is
     * not thread-safe with other operations on the same guard.
     */
    [[nodiscard]] std::filesystem::path release() noexcept {
        return std::exchange(path_, {});
    }

    ~ScopedBenchmarkDirectory() {
        std::error_code error;
        if (!cleanup(error)) {
            std::fprintf(stderr, "Benchmark directory cleanup failed: %s\n",
                         error.message().c_str());
        }
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace themis::bench