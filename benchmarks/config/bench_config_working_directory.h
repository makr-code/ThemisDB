// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include "../benchmark_cleanup.h"

#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

namespace themis::config::bench::detail {

/**
 * @brief Owns a unique benchmark directory and optionally makes it the process CWD.
 * @note The process CWD is shared state; do not use this guard concurrently with
 * other CWD changes. Restore the original CWD before explicitly cleaning the
 * directory. Destruction restores it first; if restoration fails, cleanup
 * ownership is released so an active working directory is never recursively removed.
 */
class ScopedBenchmarkWorkingDirectory {
public:
    /**
     * @brief Create the owned directory and capture the current process CWD.
     * @param root Parent directory in which the unique temporary directory is created.
     * @param prefix Prefix used when creating the unique directory.
     * @throws std::runtime_error if directory creation fails.
     * @throws std::filesystem::filesystem_error if reading the current CWD fails.
     */
    ScopedBenchmarkWorkingDirectory(const std::filesystem::path& root,
                                    const std::string& prefix)
        : directory_(root, prefix), original_cwd_(std::filesystem::current_path()) {}

    ScopedBenchmarkWorkingDirectory(const ScopedBenchmarkWorkingDirectory&) = delete;
    ScopedBenchmarkWorkingDirectory& operator=(const ScopedBenchmarkWorkingDirectory&) = delete;

    /**
     * @brief Change the process CWD to the owned benchmark directory.
     * @throws std::filesystem::filesystem_error if changing the CWD fails.
     */
    void enter() {
        std::filesystem::current_path(directory_.path());
        active_ = true;
    }

    /**
     * @brief Restore the CWD captured at construction.
     * @throws std::runtime_error if restoring the CWD fails; the destructor retries.
     */
    void restore() {
        if (!active_) {
            return;
        }
        std::error_code error;
        std::filesystem::current_path(original_cwd_, error);
        if (error) {
            throw std::runtime_error("Cannot restore benchmark working directory: " +
                                     error.message());
        }
        active_ = false;
    }

    /**
     * @brief Clean the owned directory after the original CWD has been restored.
     * @throws std::logic_error if this directory is still the process CWD.
     * @throws std::runtime_error if directory cleanup fails.
     */
    void cleanup() {
        if (active_) {
            throw std::logic_error(
                "Cannot clean benchmark directory while it is the working directory");
        }
        std::error_code error;
        if (!directory_.cleanup(error)) {
            throw std::runtime_error("Cannot clean benchmark directory: " + error.message());
        }
    }

    /** @brief Return the unique directory owned by this guard. */
    [[nodiscard]] const std::filesystem::path& path() const { return directory_.path(); }

    ~ScopedBenchmarkWorkingDirectory() {
        if (!active_) {
            return;
        }
        std::error_code error;
        std::filesystem::current_path(original_cwd_, error);
        if (error) {
            std::fprintf(stderr, "Cannot restore benchmark working directory: %s\n",
                         error.message().c_str());
            (void)directory_.release();
            return;
        }
        active_ = false;
    }

private:
    themis::bench::ScopedBenchmarkDirectory directory_;
    std::filesystem::path original_cwd_;
    bool active_ = false;
};

} // namespace themis::config::bench::detail
