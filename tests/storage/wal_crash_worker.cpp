// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "storage/wal_storage.h"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

#ifdef THEMIS_STO07_HAS_ROCKSDB
#include <rocksdb/db.h>
#include <rocksdb/options.h>
#include <rocksdb/utilities/checkpoint.h>
#endif

namespace {

#ifdef THEMIS_STO07_HAS_ROCKSDB
int runRocksDbWorker(const std::string& directory, bool checkpoint_mode,
                     uint64_t checkpoint_after) {
    rocksdb::Options options;
    options.create_if_missing = true;
    rocksdb::DB* raw_db = nullptr;
    const auto open_status = rocksdb::DB::Open(options, directory, &raw_db);
    if (!open_status.ok()) {
        std::cerr << "RocksDB open failed: " << open_status.ToString() << '\n';
        return 1;
    }
    std::unique_ptr<rocksdb::DB> db(raw_db);

    std::cout << "READY\n" << std::flush;
    for (uint64_t sequence = 1; sequence <= 8; ++sequence) {
        rocksdb::WriteOptions write_options;
        write_options.sync = true;
        write_options.disableWAL = false;
        const auto key = "key_" + std::to_string(sequence);
        const auto value = "value_" + std::to_string(sequence);
        const auto write_status = db->Put(write_options, key, value);
        if (!write_status.ok()) {
            std::cerr << "RocksDB write failed: " << write_status.ToString()
                      << '\n';
            return 1;
        }

        std::cout << "ACK " << sequence << '\n' << std::flush;
        char command = '\0';
        if (!std::cin.get(command) || command != 'C') {
            return 0;
        }

        if (checkpoint_mode && sequence == checkpoint_after) {
            const auto checkpoint_directory = directory + "_checkpoint";
            std::filesystem::remove_all(checkpoint_directory);
            rocksdb::Checkpoint* raw_checkpoint = nullptr;
            auto checkpoint_status =
                rocksdb::Checkpoint::Create(db.get(), &raw_checkpoint);
            if (!checkpoint_status.ok()) {
                std::cerr << "RocksDB checkpoint creation failed: "
                          << checkpoint_status.ToString() << '\n';
                return 1;
            }
            std::unique_ptr<rocksdb::Checkpoint> checkpoint(raw_checkpoint);
            checkpoint_status =
                checkpoint->CreateCheckpoint(checkpoint_directory);
            if (!checkpoint_status.ok()) {
                std::cerr << "RocksDB checkpoint failed: "
                          << checkpoint_status.ToString() << '\n';
                return 1;
            }
            std::cout << "CHECKPOINT " << sequence << '\n' << std::flush;
            if (!std::cin.get(command) || command != 'C') {
                return 0;
            }
        }
    }
    return 0;
}
#endif

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        return 2;
    }

    const std::string backend = argv[1];
    if (backend == "rocksdb" || backend == "rocksdb-checkpoint") {
#ifdef THEMIS_STO07_HAS_ROCKSDB
        return runRocksDbWorker(
            argv[2], backend == "rocksdb-checkpoint", std::stoull(argv[4]));
#else
        std::cerr << "RocksDB support is unavailable in this build\n";
        return 2;
#endif
    }
    if (backend != "wal") {
        return 2;
    }

    themis::WALStorage::Config config;
    config.dir = argv[2];
    config.rotation_threshold_bytes = std::stoull(argv[3]);
    config.fsync_on_write = true;

    auto opened = themis::WALStorage::open(config);
    if (!opened) {
        std::cerr << opened.error().context() << '\n';
        return 1;
    }

    const auto checkpoint_after = std::stoull(argv[4]);
    std::cout << "READY\n" << std::flush;

    for (uint64_t sequence = 1; sequence <= 8; ++sequence) {
        const auto key = "key_" + std::to_string(sequence);
        const auto value = "value_" + std::to_string(sequence);
        auto appended = (*opened)->appendPut(key, value);
        if (!appended) {
            std::cerr << appended.error().context() << '\n';
            return 1;
        }

        std::cout << "ACK " << sequence << '\n' << std::flush;
        char command = '\0';
        if (!std::cin.get(command) || command != 'C') {
            return 0;
        }

        if (sequence == checkpoint_after) {
            auto checkpoint = (*opened)->checkpoint(false);
            if (!checkpoint) {
                std::cerr << checkpoint.error().context() << '\n';
                return 1;
            }

            std::cout << "CHECKPOINT " << sequence << '\n' << std::flush;
            if (!std::cin.get(command) || command != 'C') {
                return 0;
            }
        }
    }

    return 0;
}
