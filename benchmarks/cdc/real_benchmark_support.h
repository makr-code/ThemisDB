// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <benchmark/benchmark.h>

#include "storage/rocksdb_wrapper.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <rocksdb/utilities/transaction_db.h>

namespace themis::bench::cdc_real {

inline double nearestRank(std::vector<double>& samples, double percentile) {
    if (samples.empty()) {
        return 0.0;
    }
    std::sort(samples.begin(), samples.end());
    const auto rank =
        static_cast<std::size_t>(
            std::ceil(percentile * static_cast<double>(samples.size())));
    return samples[std::max<std::size_t>(1, rank) - 1];
}

inline void publishLatencyCounters(
    benchmark::State& state,
    std::vector<double>& samples_us,
    uint64_t work_items,
    double elapsed_seconds) {
    state.counters["p50_us"] = nearestRank(samples_us, 0.50);
    state.counters["p95_us"] = nearestRank(samples_us, 0.95);
    state.counters["p99_us"] = nearestRank(samples_us, 0.99);
    state.counters["work_items"] = static_cast<double>(work_items);
    state.counters["throughput_items_per_sec"] =
        elapsed_seconds > 0.0
            ? static_cast<double>(work_items) / elapsed_seconds
            : 0.0;
    state.SetItemsProcessed(static_cast<int64_t>(work_items));
}

inline void publishRocksDbMemoryCounters(
    benchmark::State& state,
    themis::RocksDBWrapper& database) {
    uint64_t block_cache_usage = 0;
    uint64_t memtable_usage = 0;
    uint64_t live_data_size = 0;
    auto* raw = database.getRawDB();
    if (raw != nullptr) {
        raw->GetIntProperty(
            "rocksdb.block-cache-usage", &block_cache_usage);
        raw->GetIntProperty(
            "rocksdb.size-all-mem-tables", &memtable_usage);
        raw->GetIntProperty(
            "rocksdb.estimate-live-data-size", &live_data_size);
    }
    state.counters["rocksdb_block_cache_bytes"] =
        static_cast<double>(block_cache_usage);
    state.counters["rocksdb_memtable_bytes"] =
        static_cast<double>(memtable_usage);
    state.counters["rocksdb_live_data_bytes_estimate"] =
        static_cast<double>(live_data_size);
}

}  // namespace themis::bench::cdc_real
