#include "cdc/changefeed.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/key_schema.h"
#include "storage/pitr_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/snapshot_manager.h"

#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>

using namespace themis;

namespace {

BaseEntity entity(const std::string& pk, const std::string& name) {
    return BaseEntity::fromJson(
        pk, nlohmann::json{{"name", name}}.dump());
}

Changefeed::ChangeEvent event(const std::string& value,
                              const std::optional<std::string>& before,
                              const std::string& operation,
                              uint64_t tx_id,
                              uint64_t version) {
    Changefeed::ChangeEvent result;
    result.type = Changefeed::ChangeEventType::EVENT_PUT;
    result.key = "users:1";
    result.value = value;
    result.before_snapshot = before;
    result.after_snapshot = value;
    result.metadata = {
        {"collection", "users"}, {"pk", "1"},
        {"cdc_operation", operation},
        {"tx_id", tx_id}, {"entity_version", version}};
    result.timestamp_ms = static_cast<int64_t>(version);
    return result;
}

int prepare(const std::string& path) {
    RocksDBWrapper::Config config;
    config.db_path = path;
    RocksDBWrapper db(config);
    if (!db.open()) {
        return 2;
    }
    SecondaryIndexManager index(db);
    if (!index.createIndex("users", "name").ok) {
        return 3;
    }
    Changefeed feed(db.getRawDB(), nullptr);
    const auto old_value = entity("1", "old");
    const auto new_value = entity("1", "new");
    {
        auto transaction = db.beginDurableTransaction();
        if (!transaction || !index.put("users", old_value, *transaction).ok ||
            !transaction->put(
                storage::makeEntityOCCVersionKey("users", "1"),
                storage::encodeEntityOCCVersion(1)) ||
            !transaction->commit()) {
            return 4;
        }
    }
    feed.recordEvent(event(old_value.toJson(), std::nullopt, "INSERT", 10, 1));
    {
        auto transaction = db.beginDurableTransaction();
        if (!transaction || !index.put("users", new_value, *transaction).ok ||
            !transaction->put(
                storage::makeEntityOCCVersionKey("users", "1"),
                storage::encodeEntityOCCVersion(2)) ||
            !transaction->commit()) {
            return 5;
        }
    }
    feed.recordEvent(event(new_value.toJson(), old_value.toJson(), "UPDATE",
                           20, 2));
    std::cout << "PREPARED\n";
    return 0;
}

int restore(const std::string& path, bool pause_before_commit) {
    RocksDBWrapper db(RocksDBWrapper::Config{.db_path = path});
    if (!db.open()) {
        return 2;
    }
    Changefeed feed(db.getRawDB(), nullptr);
    transaction::SnapshotManager snapshots(db, feed);
    PITRManager manager(&db, &feed, &snapshots);
    if (pause_before_commit) {
        PITRManager::TestHooks::pauseBeforeCommit();
    }
    PITRManager::RestoreOptions options;
    options.create_backup = false;
    const auto status = manager.restoreToSequence(1, options);
    if (!status.ok) {
        std::cerr << "RESTORE_FAILED " << status.message << "\n";
        return 3;
    }
    PITRManager::TestHooks::clear();
    std::cout << "COMMITTED\n" << std::flush;
    std::string input;
    std::getline(std::cin, input);
    return 0;
}

int verify(const std::string& path, const std::string& expected) {
    RocksDBWrapper::Config config;
    config.db_path = path;
    RocksDBWrapper db(config);
    if (!db.open()) {
        return 2;
    }
    const auto value =
        db.get(KeySchema::makeRelationalKey("users", "1"));
    if (!value || !value.value()) {
        return 3;
    }
    const auto stored = BaseEntity::deserialize("1", *value.value());
    const auto name = nlohmann::json::parse(stored.toJson())
                          .at("name").get<std::string>();
    if (name != expected) {
        std::cerr << "WRONG_VALUE " << name << "\n";
        return 4;
    }
    std::cout << "VERIFIED " << expected << "\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        return 64;
    }
    const std::string command = argv[1];
    const std::string path = argv[2];
    if (command == "prepare") {
        return prepare(path);
    }
    if (command == "restore-uncommitted") {
        RocksDBWrapper db(RocksDBWrapper::Config{.db_path = path});
        if (!db.open()) {
            return 2;
        }
        Changefeed feed(db.getRawDB(), nullptr);
        transaction::SnapshotManager snapshots(db, feed);
        PITRManager manager(&db, &feed, &snapshots);
        PITRManager::TestHooks::pauseBeforeCommit();
        PITRManager::RestoreOptions options;
        options.create_backup = false;
        std::thread thread([&] {
            const auto status = manager.restoreToSequence(1, options);
            if (!status.ok) {
                std::cerr << "RESTORE_FAILED " << status.message << "\n";
            }
        });
        if (!PITRManager::TestHooks::waitUntilCommitPaused(30000)) {
            return 3;
        }
        std::cout << "PAUSED_BEFORE_COMMIT\n" << std::flush;
        std::string input;
        std::getline(std::cin, input);
        PITRManager::TestHooks::resumeCommit();
        thread.join();
        return 0;
    }
    if (command == "restore-committed") {
        return restore(path, false);
    }
    if (argc == 4 && command == "verify") {
        return verify(path, argv[3]);
    }
    return 64;
}
