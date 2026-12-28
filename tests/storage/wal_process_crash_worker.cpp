#include "storage/wal_storage.h"
#include "storage/rocksdb_wrapper.h"

#include <charconv>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

bool parseCount(std::string_view text, uint64_t& count) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), count);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
           count > 0;
}

int runWriter(const std::string& directory, uint64_t count) {
    themis::WALStorage::Config config;
    config.dir = directory;
    config.rotation_threshold_bytes = 96;
    config.fsync_on_write = true;

    auto opened = themis::WALStorage::open(config);
    if (!opened) {
        std::cerr << "WAL open failed: " << opened.error().context() << '\n';
        return 2;
    }

    auto wal = std::move(opened.value());
    for (uint64_t index = 1; index <= count; ++index) {
        const auto key = "ack_" + std::to_string(index);
        const auto value = "value_" + std::to_string(index);
        std::cout << "APPEND_STARTED " << index << std::endl;
        auto appended = wal->appendPut(key, value);
        if (!appended) {
            std::cerr << "WAL append failed: " << appended.error().context() << '\n';
            return 3;
        }

        std::cout << "ACK " << index << ' ' << appended.value() << std::endl;
        std::string permission;
        if (!std::getline(std::cin, permission) || permission != "continue") {
            return 4;
        }
    }
    return 0;
}

int runVerifier(const std::string& directory, uint64_t expected_count) {
    themis::WALStorage::Config config;
    config.dir = directory;
    config.rotation_threshold_bytes = 96;
    config.fsync_on_write = true;

    std::vector<themis::WALStorage::Entry> recovered;
    auto opened = themis::WALStorage::open(
        config, [&recovered](const themis::WALStorage::Entry& entry) {
            recovered.push_back(entry);
            return true;
        });
    if (!opened) {
        std::cerr << "WAL recovery failed: " << opened.error().context() << '\n';
        return 5;
    }

    if (recovered.size() != expected_count) {
        std::cerr << "Expected " << expected_count << " recovered entries, got "
                  << recovered.size() << '\n';
        return 6;
    }

    for (uint64_t index = 1; index <= expected_count; ++index) {
        const auto& entry = recovered[static_cast<std::size_t>(index - 1)];
        if (entry.sequence != index ||
            entry.type != themis::WALStorage::EntryType::PUT ||
            entry.key != "ack_" + std::to_string(index) ||
            entry.value != "value_" + std::to_string(index)) {
            std::cerr << "Recovered entry mismatch at index " << index << '\n';
            return 7;
        }
    }

    std::cout << "VERIFIED " << recovered.size() << '\n';
    return 0;
}

int runOwnershipHolder(const std::string& directory) {
    themis::WALStorage::Config config;
    config.dir = directory;
    config.rotation_threshold_bytes = 96;
    config.fsync_on_write = true;

    auto opened = themis::WALStorage::open(config);
    if (!opened) {
        std::cerr << "WAL ownership holder open failed: "
                  << opened.error().context() << '\n';
        return 2;
    }

    std::cout << "OWNED" << std::endl;
    std::string command;
    if (!std::getline(std::cin, command) || command != "close") {
        return 3;
    }
    opened->reset();
    std::cout << "CLOSED" << std::endl;
    return 0;
}

int runOwnershipProbe(const std::string& directory) {
    themis::WALStorage::Config config;
    config.dir = directory;
    config.rotation_threshold_bytes = 96;
    config.fsync_on_write = true;

    auto opened = themis::WALStorage::open(config);
    if (!opened) {
        std::cout << "OPEN_FAILED " << opened.error().context() << '\n';
        return 10;
    }

    std::cout << "OPEN_OK" << '\n';
    return 0;
}

int runRocksDbOwnershipHolder(const std::string& directory) {
    themis::RocksDBWrapper::Config config;
    config.db_path = directory;
    themis::RocksDBWrapper db(config);
    if (!db.open()) {
        std::cerr << "RocksDB ownership holder open failed\n";
        return 2;
    }

    std::cout << "OWNED" << std::endl;
    std::string command;
    if (!std::getline(std::cin, command) || command != "close") {
        return 3;
    }
    db.close();
    std::cout << "CLOSED" << std::endl;
    return 0;
}

int runRocksDbOwnershipProbe(const std::string& directory) {
    themis::RocksDBWrapper::Config config;
    config.db_path = directory;
    themis::RocksDBWrapper db(config);
    if (!db.open()) {
        std::cout << "OPEN_FAILED RocksDB ownership lock\n";
        return 10;
    }
    db.close();
    std::cout << "OPEN_OK" << '\n';
    return 0;
}

int runRocksDbRestoreHolder(const std::string& directory,
                            const std::string& checkpoint) {
    themis::RocksDBWrapper::Config config;
    config.db_path = directory;
    themis::RocksDBWrapper db(config);
    if (!db.open() ||
        !db.put("restore-owner", std::string("active")) ||
        !db.createCheckpoint(checkpoint)) {
        return 2;
    }
    std::cout << "OWNED" << std::endl;
    std::string command;
    if (!std::getline(std::cin, command) || command != "close") {
        return 3;
    }
    db.close();
    std::cout << "CLOSED" << std::endl;
    return 0;
}

int runRocksDbRestoreProbe(const std::string& directory,
                           const std::string& checkpoint) {
    themis::RocksDBWrapper::Config config;
    config.db_path = directory;
    themis::RocksDBWrapper db(config);
    const auto result = db.restoreFromCheckpointDetailed(checkpoint);
    if (!result.ok) {
        std::cout << "RESTORE_BLOCKED " << static_cast<int>(result.phase)
                  << " " << result.message << "\n";
        return 10;
    }
    db.close();
    std::cout << "RESTORE_OK\n";
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc != 4) {
        std::cerr << "Usage: wal_process_crash_worker "
                     "<write|verify|ownership-hold|ownership-probe> "
                     "<directory> <count>\n";
        return 1;
    }

    const std::string mode(argv[1]);
    if (mode == "rocksdb-restore-hold") {
        return runRocksDbRestoreHolder(argv[2], argv[3]);
    }
    if (mode == "rocksdb-restore-probe") {
        return runRocksDbRestoreProbe(argv[2], argv[3]);
    }
    uint64_t count = 0;
    if (!parseCount(argv[3], count)) {
        std::cerr << "Count must be a positive integer\n";
        return 1;
    }

    if (mode == "write") {
        return runWriter(argv[2], count);
    }
    if (mode == "verify") {
        return runVerifier(argv[2], count);
    }
    if (mode == "ownership-hold") {
        return runOwnershipHolder(argv[2]);
    }
    if (mode == "ownership-probe") {
        return runOwnershipProbe(argv[2]);
    }
    if (mode == "rocksdb-ownership-hold") {
        return runRocksDbOwnershipHolder(argv[2]);
    }
    if (mode == "rocksdb-ownership-probe") {
        return runRocksDbOwnershipProbe(argv[2]);
    }

    std::cerr << "Unknown mode: " << mode << '\n';
    return 1;
}
