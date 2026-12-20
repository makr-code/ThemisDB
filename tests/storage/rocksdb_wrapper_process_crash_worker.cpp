// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "storage/rocksdb_wrapper.h"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using CommitOutcome = themis::RocksDBWrapper::CommitOutcome;

const char* outcomeName(CommitOutcome outcome) {
    switch (outcome) {
        case CommitOutcome::Committed:
            return "Committed";
        case CommitOutcome::Failed:
            return "Failed";
        case CommitOutcome::RetryableConflict:
            return "RetryableConflict";
        case CommitOutcome::DurabilityUnconfirmed:
            return "DurabilityUnconfirmed";
        case CommitOutcome::UnsupportedDurability:
            return "UnsupportedDurability";
    }
    return "Unknown";
}

std::vector<std::uint8_t> bytes(const std::string& value) {
    return std::vector<std::uint8_t>(value.begin(), value.end());
}

std::string keyFor(std::string_view api, std::uint64_t sequence) {
    return std::string(api) + "/ack/" + std::to_string(sequence);
}

std::string valueFor(std::string_view api, std::uint64_t sequence) {
    return std::string(api) + "-value-" + std::to_string(sequence);
}

bool parseCount(std::string_view text, std::uint64_t& count) {
    const auto result =
        std::from_chars(text.data(), text.data() + text.size(), count);
    return result.ec == std::errc{} &&
           result.ptr == text.data() + text.size() && count > 0;
}

themis::RocksDBWrapper::Config makeConfig(const std::string& directory) {
    themis::RocksDBWrapper::Config config;
    config.db_path = directory;
    config.enable_wal = true;
    config.wal_enabled = true;
    config.disable_wal_for_benchmark = false;
    config.force_sync_on_write = true;
    config.enable_statistics = false;
    config.enable_blobdb = false;
    config.memtable_size_mb = 16;
    config.block_cache_size_mb = 8;
    config.db_write_buffer_size_mb = 32;
    config.max_background_jobs = 1;
    config.max_write_buffer_number = 2;
    return config;
}

CommitOutcome commitOne(themis::RocksDBWrapper& db, std::string_view api,
                        std::uint64_t sequence) {
    const auto key = keyFor(api, sequence);
    const auto value = valueFor(api, sequence);
    if (api == "direct") {
        return db.putWithOutcome(key, bytes(value));
    }
    if (api == "transaction") {
        themis::RocksDBWrapper::TransactionWrapper transaction(
            &db, themis::RocksDBWrapper::TransactionIsolationLevel::ReadCommitted,
            true);
        if (!transaction.isActive() || !transaction.put(key, bytes(value))) {
            return CommitOutcome::Failed;
        }
        return transaction.commitWithOutcome();
    }
    if (api == "batch") {
        auto batch = db.createWriteBatch();
        if (!batch || !batch->putChecked(key, bytes(value))) {
            return CommitOutcome::Failed;
        }
        return batch->commitWithOutcome();
    }
    if (api == "batch-with-index") {
        auto batch = db.createWriteBatchWithIndex();
        if (!batch || !batch->putChecked(key, bytes(value))) {
            return CommitOutcome::Failed;
        }
        return batch->commitWithOutcome();
    }
    return CommitOutcome::Failed;
}

int runWriter(const std::string& api, const std::string& directory,
              std::uint64_t count) {
    themis::RocksDBWrapper db(makeConfig(directory));
    if (!db.open()) {
        std::cerr << "WRITER_OPEN_FAILED\n";
        return 2;
    }
    if (db.localWriteDurability() !=
        themis::RocksDBWrapper::LocalWriteDurability::SynchronousWal) {
        std::cerr << "WRITER_UNSUPPORTED_DURABILITY\n";
        return 3;
    }

    std::cout << "READY " << api << " SynchronousWal\n" << std::flush;
    for (std::uint64_t sequence = 1; sequence <= count; ++sequence) {
        const auto outcome = commitOne(db, api, sequence);
        if (outcome != CommitOutcome::Committed) {
            std::cerr << "COMMIT_OUTCOME " << outcomeName(outcome) << '\n';
            return 4;
        }
        std::cout << "ACK " << sequence << ' ' << outcomeName(outcome) << '\n'
                  << std::flush;
        std::string permission;
        if (!std::getline(std::cin, permission) || permission != "continue") {
            return 5;
        }
    }
    return 0;
}

int runVerifier(const std::string& api, const std::string& directory,
                std::uint64_t expected_count) {
    themis::RocksDBWrapper db(makeConfig(directory));
    if (!db.open()) {
        std::cerr << "VERIFY_OPEN_FAILED\n";
        return 2;
    }

    for (std::uint64_t sequence = 1; sequence <= expected_count; ++sequence) {
        const auto recovered = db.getString(keyFor(api, sequence));
        if (!recovered || !recovered.value().has_value() ||
            recovered.value().value() != valueFor(api, sequence)) {
            std::cerr << "RECOVERY_MISMATCH " << sequence << '\n';
            return 6;
        }
    }

    // The parent kills only after an acknowledged write while the worker is
    // blocked for permission. The first unacknowledged key must be absent.
    const auto unexpected =
        db.getString(keyFor(api, expected_count + 1));
    if (!unexpected || unexpected.value().has_value()) {
        std::cerr << "UNACKNOWLEDGED_VALUE_RECOVERED " << expected_count + 1
                  << '\n';
        return 7;
    }

    std::cout << "VERIFIED " << api << ' ' << expected_count << '\n';
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc != 5) {
        std::cerr << "Usage: rocksdb_wrapper_process_crash_worker "
                     "<write|verify> "
                     "<direct|transaction|batch|batch-with-index> "
                     "<directory> <count>\n";
        return 1;
    }

    std::uint64_t count = 0;
    if (!parseCount(argv[4], count)) {
        std::cerr << "Count must be a positive integer\n";
        return 1;
    }

    const std::string mode(argv[1]);
    const std::string api(argv[2]);
    if (api != "direct" && api != "transaction" &&
        api != "batch" && api != "batch-with-index") {
        std::cerr << "Unknown wrapper API: " << api << '\n';
        return 1;
    }
    if (mode == "write") {
        return runWriter(api, argv[3], count);
    }
    if (mode == "verify") {
        return runVerifier(api, argv[3], count);
    }
    std::cerr << "Unknown mode: " << mode << '\n';
    return 1;
}
