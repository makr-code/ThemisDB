/**
 * @file rocksdb_startup_config.h
 * @brief Resolve the RocksDB wrapper settings used by themis_server startup.
 */

#pragma once

#include "server/server_listen_settings.h"
#include "storage/rocksdb_wrapper.h"

#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace themis::server {

/// @brief Effective RocksDB startup configuration or a validation error.
struct RocksDBStartupResolution {
    bool ok = false;
    RocksDBWrapper::Config config;
    std::string error;
    std::string force_sync_source = "default";
    std::string wal_bytes_per_sync_source = "default";
};

namespace detail {

[[nodiscard]] inline std::optional<std::uint64_t> jsonUnsigned64(
    const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer()) {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value >= 0) {
            return static_cast<std::uint64_t>(signed_value);
        }
    }
    return std::nullopt;
}

[[nodiscard]] inline std::optional<bool> parseBooleanSetting(
    const std::string& value) {
    if (value == "1" || value == "true" || value == "TRUE" ||
        value == "yes" || value == "YES" || value == "on" ||
        value == "ON") {
        return true;
    }
    if (value == "0" || value == "false" || value == "FALSE" ||
        value == "no" || value == "NO" || value == "off" ||
        value == "OFF") {
        return false;
    }
    return std::nullopt;
}

} // namespace detail

/**
 * @brief Resolve the RocksDB options selected by the server process.
 *
 * @param db_path Effective data directory already resolved from CLI,
 *        environment, config, and defaults.
 * @param worker_threads Effective server worker count.
 * @param config Parsed server configuration, if one was loaded.
 * @param env Environment lookup used for `THEMIS_ROCKSDB_SYNC`.
 * @return `ok == true` with the exact `RocksDBWrapper::Config` to construct,
 *         otherwise an error identifying the malformed setting.
 *
 * `THEMIS_ROCKSDB_SYNC` overrides `storage.force_sync_on_write`.
 * `storage.wal_bytes_per_sync` accepts a non-negative 64-bit integer in bytes.
 * Missing values retain the wrapper's selected startup defaults.
 * Malformed durability values fail closed before RocksDB is opened.
 */
[[nodiscard]] inline RocksDBStartupResolution resolveRocksDBStartupConfig(
    std::string db_path,
    std::size_t worker_threads,
    const std::optional<nlohmann::json>& config,
    const EnvLookupFn& env) {
    RocksDBStartupResolution result;
    auto& db = result.config;

    db.db_path = std::move(db_path);
    db.memtable_size_mb = 512;
    db.block_cache_size_mb = 512;
    db.enable_wal = true;
    db.enable_blobdb = false;

    auto fail = [&](std::string message) {
        result.ok = false;
        result.error = std::move(message);
        return result;
    };

    if (config && config->is_object() && config->contains("storage")) {
        const auto& storage = (*config)["storage"];
        if (!storage.is_object()) {
            return fail("config.storage must be an object");
        }

        if (storage.contains("memtable_size_mb")) {
            const auto value =
                detail::jsonUnsigned64(storage["memtable_size_mb"]);
            if (!value || *value == 0 ||
                *value > std::numeric_limits<std::size_t>::max()) {
                return fail(
                    "config.storage.memtable_size_mb must be a positive integer");
            }
            db.memtable_size_mb = static_cast<std::size_t>(*value);
        }
        if (storage.contains("block_cache_size_mb")) {
            const auto value =
                detail::jsonUnsigned64(storage["block_cache_size_mb"]);
            if (!value || *value == 0 ||
                *value > std::numeric_limits<std::size_t>::max()) {
                return fail(
                    "config.storage.block_cache_size_mb must be a positive integer");
            }
            db.block_cache_size_mb = static_cast<std::size_t>(*value);
        }
        if (storage.contains("enable_blobdb")) {
            if (!storage["enable_blobdb"].is_boolean()) {
                return fail(
                    "config.storage.enable_blobdb must be a boolean");
            }
            db.enable_blobdb = storage["enable_blobdb"].get<bool>();
        }
        if (storage.contains("force_sync_on_write")) {
            if (!storage["force_sync_on_write"].is_boolean()) {
                return fail(
                    "config.storage.force_sync_on_write must be a boolean");
            }
            db.force_sync_on_write =
                storage["force_sync_on_write"].get<bool>();
            result.force_sync_source =
                "config.storage.force_sync_on_write";
        }
        if (storage.contains("wal_bytes_per_sync")) {
            const auto value =
                detail::jsonUnsigned64(storage["wal_bytes_per_sync"]);
            if (!value) {
                return fail(
                    "config.storage.wal_bytes_per_sync must be a non-negative integer");
            }
            db.wal_bytes_per_sync = *value;
            result.wal_bytes_per_sync_source =
                "config.storage.wal_bytes_per_sync";
        }
        if (storage.contains("enable_high_parallel_tuning")) {
            if (!storage["enable_high_parallel_tuning"].is_boolean()) {
                return fail(
                    "config.storage.enable_high_parallel_tuning must be a boolean");
            }
            db.enable_high_parallel_tuning =
                storage["enable_high_parallel_tuning"].get<bool>();
        }
        if (storage.contains("high_parallel_thread_threshold")) {
            const auto value =
                detail::jsonUnsigned64(storage["high_parallel_thread_threshold"]);
            if (!value || *value == 0 ||
                *value > static_cast<std::uint64_t>(
                             std::numeric_limits<int>::max())) {
                return fail(
                    "config.storage.high_parallel_thread_threshold must be a positive integer");
            }
            db.high_parallel_thread_threshold =
                static_cast<int>(*value);
        }
        if (storage.contains("compression")) {
            const auto& compression = storage["compression"];
            if (!compression.is_object()) {
                return fail("config.storage.compression must be an object");
            }
            if (compression.contains("default")) {
                if (!compression["default"].is_string()) {
                    return fail(
                        "config.storage.compression.default must be a string");
                }
                db.compression_default =
                    compression["default"].get<std::string>();
            }
            if (compression.contains("bottommost")) {
                if (!compression["bottommost"].is_string()) {
                    return fail(
                        "config.storage.compression.bottommost must be a string");
                }
                db.compression_bottommost =
                    compression["bottommost"].get<std::string>();
            }
        }
    }

    if (env) {
        if (const auto raw = env("THEMIS_ROCKSDB_SYNC")) {
            const auto parsed = detail::parseBooleanSetting(*raw);
            if (!parsed) {
                return fail(
                    "env.THEMIS_ROCKSDB_SYNC must be 1/0, true/false, yes/no, or on/off");
            }
            db.force_sync_on_write = *parsed;
            result.force_sync_source = "env.THEMIS_ROCKSDB_SYNC";
        }
    }

    if (!db.enable_high_parallel_tuning &&
        worker_threads >=
            static_cast<std::size_t>(db.high_parallel_thread_threshold)) {
        db.enable_high_parallel_tuning = true;
    }

    result.ok = true;
    return result;
}

} // namespace themis::server
