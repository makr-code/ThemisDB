// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <benchmark/benchmark.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "storage/rocksdb_wrapper.h"

namespace themis::bench {

inline std::optional<std::vector<uint8_t>> readRequired(
    RocksDBWrapper& db,
    std::string_view key,
    benchmark::State& state) {
    auto result = db.get(key);
    if (!result) {
        state.SkipWithError(
            ("RocksDB read failed for '" + std::string(key) + "': " +
             result.error().message()).c_str());
        return std::nullopt;
    }
    if (!result.value()) {
        state.SkipWithError(
            ("RocksDB key not found: '" + std::string(key) + "'").c_str());
        return std::nullopt;
    }
    return std::move(result.value()).value();
}

inline std::optional<std::string> readStringRequired(
    RocksDBWrapper& db,
    std::string_view key,
    benchmark::State& state) {
    auto result = db.getString(key);
    if (!result) {
        state.SkipWithError(
            ("RocksDB read failed for '" + std::string(key) + "': " +
             result.error().message()).c_str());
        return std::nullopt;
    }
    if (!result.value()) {
        state.SkipWithError(
            ("RocksDB key not found: '" + std::string(key) + "'").c_str());
        return std::nullopt;
    }
    return std::move(result.value()).value();
}

inline void readRequiredForSetup(RocksDBWrapper& db, std::string_view key) {
    auto result = db.get(key);
    if (!result) {
        throw std::runtime_error(
            "RocksDB setup read failed for '" + std::string(key) + "': " +
            result.error().message());
    }
    if (!result.value()) {
        throw std::runtime_error(
            "RocksDB setup key not found: '" + std::string(key) + "'");
    }
}

}  // namespace themis::bench
