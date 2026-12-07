#include "sharding/shard_transfer_store.h"
#include "sharding/shard_range_snapshot.h"
#include "sharding/shard_artifact_fragment_store.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/rocksdb_open_compat.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <cstdlib>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <rocksdb/db.h>
#include <rocksdb/env.h>
#include <rocksdb/statistics.h>
#include <rocksdb/utilities/transaction_db.h>

namespace themis::sharding {
namespace {

constexpr auto kA = "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb";
constexpr auto kB = "3e23e8160039594a33894f6564e1b1348bbd7a0088d42c4acb73eeaed59c009d";
constexpr auto kAB = "fb8e20fc2e4c3f248c60c39bd652f3c1347298bb977b8b4d5903b85055620603";
constexpr auto kABC = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
constexpr auto kEmpty = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

std::string encodeCatalogComponent(std::string_view value) {
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (const unsigned char byte : value) {
        encoded.push_back(digits[byte >> 4]);
        encoded.push_back(digits[byte & 0x0f]);
    }
    return encoded;
}

std::string catalogKey(std::string_view principal, std::string_view tenant,
                       std::string_view shard, std::string_view artifact) {
    return "themis/tensor-projection-catalog/v1/" +
           encodeCatalogComponent(principal) + "/" +
           encodeCatalogComponent(tenant) + "/" +
           encodeCatalogComponent(shard) + "/" +
           encodeCatalogComponent(artifact) + "/record";
}

std::vector<uint8_t> catalogRecord(std::string_view principal,
                                   std::string_view tenant,
                                   std::string_view shard,
                                   std::string_view artifact,
                                   uint64_t published_at_unix_ms) {
    const nlohmann::json record = {
        {"format", 1}, {"principal", principal}, {"tenant", tenant},
        {"shard", shard}, {"artifact", artifact},
        {"published_at_unix_ms", published_at_unix_ms}};
    const auto encoded = record.dump();
    return {encoded.begin(), encoded.end()};
}

class WalSyncFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_release);
    }

    bool shouldFailSync() noexcept {
        if (!armed_.exchange(false, std::memory_order_acq_rel)) {
            return false;
        }
        triggered_.store(true, std::memory_order_release);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class FaultInjectingWalFile final : public rocksdb::WritableFileWrapper {
public:
    FaultInjectingWalFile(std::unique_ptr<rocksdb::WritableFile> target,
                          WalSyncFailure& failure)
        : rocksdb::WritableFileWrapper(target.get())
        , target_(std::move(target))
        , failure_(failure) {}

    rocksdb::Status Sync() override {
        if (failure_.shouldFailSync()) {
            return rocksdb::Status::IOError("injected WAL sync failure");
        }
        return rocksdb::WritableFileWrapper::Sync();
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    WalSyncFailure& failure_;
};

class FaultInjectingWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit FaultInjectingWalEnv(WalSyncFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default())
        , failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = rocksdb::EnvWrapper::NewWritableFile(
            filename, result, options);
        constexpr std::string_view wal_suffix = ".log";
        if (!status.ok() || filename.size() < wal_suffix.size() ||
            filename.compare(filename.size() - wal_suffix.size(),
                             wal_suffix.size(), wal_suffix) != 0) {
            return status;
        }

        *result = std::make_unique<FaultInjectingWalFile>(
            std::move(*result), failure_);
        return status;
    }

private:
    WalSyncFailure& failure_;
};

TEST(ShardRangeSnapshot, UsesCanonicalRecordsAndRejectsRecordsOutsideTheAssignment) {
    const ShardTransferManifest assignment{"snapshot", "source", "target", "42", {}, 100, 200, 17};
    using namespace std::string_literals;
    std::string value = "a\0b"s;
    const auto snapshot = materializeShardRangeSnapshot(assignment, [&](const auto& visit) {
        visit(100, "a", value);
        visit(199, "z", "");
    });
    value = "changed";
    const auto expected = "\0\0\0\1\0\0\0\3aa\0b\0\0\0\1\0\0\0\0z"s;
    EXPECT_EQ(snapshot.manifest.bytes, expected.size());
    EXPECT_EQ(snapshot.manifest.chunks, 1u);
    EXPECT_EQ(snapshot.read_chunk(0), std::make_pair(expected, snapshot.manifest.sha256));
    EXPECT_THROW((void)snapshot.read_chunk(1), std::out_of_range);
    EXPECT_THROW((void)materializeShardRangeSnapshot(assignment, [](const auto& visit) {
        visit(200, "outside", "value");
    }), std::invalid_argument);
    EXPECT_THROW((void)materializeShardRangeSnapshot(assignment, [](const auto& visit) {
        visit(100, "a", "value");
        visit(101, "a", "duplicate");
    }), std::invalid_argument);

    const auto empty = materializeShardRangeSnapshot(assignment, [](const auto&) {});
    EXPECT_EQ(empty.manifest.chunks, 0u);
    EXPECT_EQ(empty.manifest.bytes, 0u);
    EXPECT_EQ(empty.manifest.sha256, kEmpty);
}

class ShardTransferStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::random_device random;
        const auto candidate = ".shard-transfer-store-test-" + std::to_string(random()) +
                               "-" + std::to_string(random());
        ASSERT_TRUE(std::filesystem::create_directory(candidate));
        path = candidate;
        reopen();
    }

    void TearDown() override {
        store.reset();
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    void reopen() {
        store.reset();
        store = std::make_unique<ShardTransferStore>(path, "target",
            [this](const auto&) { return current; });
    }

    std::string path;
    ShardTransferManifest manifest{"migration", "source", "target", "snapshot", kAB,
                                   10, 20, 7, 2, 2};
    bool current = true;
    std::unique_ptr<ShardTransferStore> store;
};

TEST_F(ShardTransferStoreTest, ResumesDurableCheckpointAndAcceptsOnlyIdenticalReplay) {
    EXPECT_THROW(store->prepare(manifest, "source"), std::logic_error);
    store->assign(manifest, "source");
    reopen();
    store->assign(manifest, "source");
    EXPECT_EQ(store->prepare(manifest, "source"), 0u);
    EXPECT_THROW(store->append(manifest.id, "source", 1, "b", kB), std::logic_error);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "a", kB), std::invalid_argument);
    EXPECT_EQ(store->append(manifest.id, "source", 0, "a", kA), 1u);
    EXPECT_THROW(store->verify(manifest.id, "source"), std::logic_error);
    reopen();
    EXPECT_EQ(store->prepare(manifest, "source"), 1u);
    EXPECT_EQ(store->append(manifest.id, "source", 0, "a", kA), 1u);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "b", kB), std::logic_error);
    EXPECT_EQ(store->append(manifest.id, "source", 1, "b", kB), 2u);
    EXPECT_NO_THROW(store->verify(manifest.id, "source"));
    reopen();
    EXPECT_EQ(store->prepare(manifest, "source"), 2u);
    EXPECT_NO_THROW(store->verify(manifest.id, "source"));
    EXPECT_THROW(store->append(manifest.id, "source", 2, "b", kB), std::logic_error);
}

TEST_F(ShardTransferStoreTest, ReportsDatabaseOpenFailure) {
    const auto invalid_path = (std::filesystem::path(path) / "CURRENT" / "store").string();
    EXPECT_THROW((void)ShardTransferStore(invalid_path, "target", [](const auto&) { return true; }),
                 std::runtime_error);
}

TEST_F(ShardTransferStoreTest, RequiresMatchingPrincipalManifestAndCurrentAssignment) {
    EXPECT_THROW(store->assign(manifest, "other"), std::logic_error);
    auto other_target = manifest;
    other_target.target = "other";
    EXPECT_THROW(store->assign(other_target, "source"), std::logic_error);
    current = false;
    EXPECT_THROW(store->assign(manifest, "source"), std::logic_error);
    current = true;
    store->assign(manifest, "source");
    auto other_manifest = manifest;
    ++other_manifest.epoch;
    EXPECT_THROW(store->assign(other_manifest, "source"), std::logic_error);
    EXPECT_THROW(store->prepare(other_manifest, "source"), std::logic_error);
    EXPECT_THROW(store->prepare(manifest, "other"), std::logic_error);
    EXPECT_EQ(store->prepare(manifest, "source"), 0u);
    EXPECT_THROW(store->append(manifest.id, "other", 0, "a", kA), std::logic_error);
    ASSERT_EQ(store->append(manifest.id, "source", 0, "a", kA), 1u);
    ASSERT_EQ(store->append(manifest.id, "source", 1, "b", kB), 2u);
    EXPECT_THROW(store->verify(manifest.id, "other"), std::logic_error);
    EXPECT_THROW(store->abort(manifest.id, "other"), std::logic_error);
    current = false;
    reopen();
    EXPECT_THROW(store->prepare(manifest, "source"), std::logic_error);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "a", kA), std::logic_error);
    EXPECT_THROW(store->verify(manifest.id, "source"), std::logic_error);
    EXPECT_THROW(store->abort(manifest.id, "source"), std::logic_error);
    current = true;
    EXPECT_NO_THROW(store->verify(manifest.id, "source"));
    current = false;
    std::size_t consumed = 0;
    EXPECT_THROW(store->readVerified(manifest, [&](std::string_view) { ++consumed; }),
                 std::logic_error);
    EXPECT_EQ(consumed, 0u);
}

TEST_F(ShardTransferStoreTest, ValidatesLimitsSizesAndOrderedDigest) {
    auto malformed = manifest;
    malformed.chunks = 65'537;
    EXPECT_THROW(store->assign(malformed, "source"), std::invalid_argument);
    malformed = manifest;
    malformed.bytes = 1024ull * 1024 * 1024 + 1;
    EXPECT_THROW(store->assign(malformed, "source"), std::invalid_argument);
    malformed = manifest;
    malformed.bytes = 0;
    EXPECT_THROW(store->assign(malformed, "source"), std::invalid_argument);
    malformed = manifest;
    malformed.range_end = malformed.range_start;
    EXPECT_THROW(store->assign(malformed, "source"), std::invalid_argument);
    malformed = manifest;
    malformed.watermark = "\xc0\x80";
    EXPECT_THROW(store->assign(malformed, "source"), std::invalid_argument);
    EXPECT_THROW(store->prepare(malformed, "source"), std::invalid_argument);

    store->assign(manifest, "source");
    EXPECT_EQ(store->prepare(manifest, "source"), 0u);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "", kEmpty), std::invalid_argument);
    EXPECT_THROW(store->append(manifest.id, "source", 0,
                               std::string(ShardTransferStore::kMaxChunkBytes + 1, 'a'), kA),
                 std::invalid_argument);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "abc", kABC), std::logic_error);
    EXPECT_EQ(store->append(manifest.id, "source", 0, "b", kB), 1u);
    EXPECT_EQ(store->append(manifest.id, "source", 1, "a", kA), 2u);
    EXPECT_THROW(store->verify(manifest.id, "source"), std::logic_error);
}

TEST_F(ShardTransferStoreTest, EmptyTransferStillRequiresCorrectDigestAndPrepare) {
    manifest.chunks = 0;
    manifest.bytes = 0;
    manifest.sha256 = kEmpty;
    store->assign(manifest, "source");
    EXPECT_THROW(store->verify(manifest.id, "source"), std::logic_error);
    EXPECT_EQ(store->prepare(manifest, "source"), 0u);
    EXPECT_THROW(store->append(manifest.id, "source", 0, "a", kA), std::logic_error);
    EXPECT_NO_THROW(store->verify(manifest.id, "source"));
    auto wrong = manifest;
    wrong.id += "-wrong";
    wrong.sha256 = kA;
    store->assign(wrong, "source");
    EXPECT_EQ(store->prepare(wrong, "source"), 0u);
    EXPECT_THROW(store->verify(wrong.id, "source"), std::logic_error);
}

TEST_F(ShardTransferStoreTest, DurableAbortRemovesOnlyItsChunksAndPreventsRevival) {
    auto other = manifest;
    other.id += "-other";
    for (const auto& m : {manifest, other}) {
        store->assign(m, "source");
        ASSERT_EQ(store->prepare(m, "source"), 0u);
        ASSERT_EQ(store->append(m.id, "source", 0, "a", kA), 1u);
    }
    store->abort(manifest.id, "source");
    store.reset();
    {
        rocksdb::DB* raw = nullptr;
        const auto status = themis::storage::detail::openDbCompat(rocksdb::Options{}, path, &raw);
        ASSERT_TRUE(status.ok()) << status.ToString();
        const std::unique_ptr<rocksdb::DB> db(raw);
        std::string value;
        const std::string key = "c" + manifest.id + std::string(9, '\0');
        EXPECT_TRUE(db->Get(rocksdb::ReadOptions{}, key, &value).IsNotFound());
    }
    reopen();
    EXPECT_NO_THROW(store->abort(manifest.id, "source"));
    EXPECT_THROW(store->assign(manifest, "source"), std::logic_error);
    EXPECT_THROW(store->prepare(manifest, "source"), std::logic_error);
    EXPECT_THROW(store->append(manifest.id, "source", 1, "b", kB), std::logic_error);
    EXPECT_THROW(store->verify(manifest.id, "source"), std::logic_error);
    EXPECT_EQ(store->prepare(other, "source"), 1u);
    EXPECT_EQ(store->append(other.id, "source", 1, "b", kB), 2u);
    EXPECT_NO_THROW(store->verify(other.id, "source"));
}

TEST_F(ShardTransferStoreTest, RejectsPersistedMissingChunkEvenAfterVerification) {
    store->assign(manifest, "source");
    ASSERT_EQ(store->prepare(manifest, "source"), 0u);
    ASSERT_EQ(store->append(manifest.id, "source", 0, "a", kA), 1u);
    ASSERT_EQ(store->append(manifest.id, "source", 1, "b", kB), 2u);
    store->verify(manifest.id, "source");
    store.reset();
    {
        rocksdb::DB* raw = nullptr;
        const auto status = themis::storage::detail::openDbCompat(rocksdb::Options{}, path, &raw);
        ASSERT_TRUE(status.ok()) << status.ToString();
        const std::unique_ptr<rocksdb::DB> db(raw);
        const std::string key = "c" + manifest.id + std::string(9, '\0');
        rocksdb::WriteOptions options;
        options.sync = true;
        const auto deleted = db->Delete(options, key);
        ASSERT_TRUE(deleted.ok()) << deleted.ToString();
    }
    reopen();
    EXPECT_THROW(store->append(manifest.id, "source", 0, "a", kA), std::runtime_error);
    EXPECT_THROW(store->verify(manifest.id, "source"), std::runtime_error);
    std::size_t consumed = 0;
    EXPECT_THROW(store->readVerified(manifest, [&](std::string_view) { ++consumed; }),
                 std::runtime_error);
    EXPECT_EQ(consumed, 0u);
}

class ShardArtifactFragmentStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        path = std::filesystem::temp_directory_path() /
               ("themis-shard-artifact-fragments-" + suffix);
        ASSERT_TRUE(std::filesystem::create_directory(path));
        ASSERT_TRUE(openDatabase());
    }

    void TearDown() override {
        fragment_store.reset();
        if (database) {
            database->close();
            database.reset();
        }
        std::error_code error;
        std::filesystem::remove_all(path, error);
        EXPECT_FALSE(error) << error.message();
    }

    bool openDatabase(bool disable_wal_for_benchmark = false,
                      rocksdb::Env* env = nullptr,
                      themis::RocksDBWrapper::Config::WritePolicy write_policy =
                          themis::RocksDBWrapper::Config::WritePolicy::WriteUnprepared,
                      bool force_sync_on_write = false) {
        themis::RocksDBWrapper::Config config;
        config.db_path = path.string();
        config.disable_wal_for_benchmark = disable_wal_for_benchmark;
        config.env = env;
        config.write_policy = write_policy;
        config.force_sync_on_write = force_sync_on_write;
        database = std::make_shared<themis::RocksDBWrapper>(config);
        if (!database->open()) {
            return false;
        }
        fragment_store =
            std::make_unique<ShardArtifactFragmentStore>(database, 16);
        return true;
    }

    std::filesystem::path path;
    std::shared_ptr<themis::RocksDBWrapper> database;
    std::unique_ptr<ShardArtifactFragmentStore> fragment_store;
};

#if defined(__linux__)
TEST(ShardArtifactFragmentProcessRecovery, CommittedBatchSurvivesImmediateExit) {
    constexpr char child_path_env[] = "THEMIS_FRAGMENT_CRASH_TEST_DB=";
    constexpr int committed_exit_code = 77;
    const std::vector<uint8_t> payload{'p', 'r', 'o', 'j', 0, 'x'};
    const std::vector<uint8_t> manifest{'m', 'a', 'n', 'i', 0, 'y'};
    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite> fragments{
        {"artifact-crash", payload}, {"tspjm1-artifact-crash", manifest}};
    const auto key = catalogKey("principal-a", "tenant-a", "shard-1", "artifact-crash");
    const auto record = catalogRecord(
        "principal-a", "tenant-a", "shard-1", "artifact-crash", 100);
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> extra{
        {key, record, ShardArtifactFragmentStore::ImmutableExtraRecord::WriteMode::
                          CreateIfAbsentWithNewFragment}};

    if (const char* child_path = std::getenv("THEMIS_FRAGMENT_CRASH_TEST_DB")) {
        themis::RocksDBWrapper::Config config;
        config.db_path = child_path;
        auto database = std::make_shared<themis::RocksDBWrapper>(config);
        if (!database->open()) {
            ::_exit(2);
        }
        ShardArtifactFragmentStore store(database, 16);
        const auto result = store.putBatch("principal-a", "shard-1", fragments, extra);
        // Bypass both the store and RocksDB destructors immediately after commit.
        ::_exit(result == ShardArtifactFragmentStore::PutResult::Stored
                    ? committed_exit_code : 3);
    }

    const auto path = std::filesystem::path(".") /
        (".shard-fragment-crash-" + std::to_string(::getpid()));
    ASSERT_TRUE(std::filesystem::create_directory(path));
    struct DirectoryCleanup {
        std::filesystem::path path;
        ~DirectoryCleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            EXPECT_FALSE(error) << error.message();
        }
    } cleanup{path};

    std::string child_env = child_path_env + std::filesystem::absolute(path).string();
    std::vector<char*> child_environment;
    for (char** entry = environ; *entry != nullptr; ++entry) {
        if (std::string_view(*entry).substr(0, sizeof(child_path_env) - 1) != child_path_env) {
            child_environment.push_back(*entry);
        }
    }
    child_environment.push_back(child_env.data());
    child_environment.push_back(nullptr);
    char executable[] = "/proc/self/exe";
    char child_filter[] = "--gtest_filter=ShardArtifactFragmentProcessRecovery.CommittedBatchSurvivesImmediateExit";
    char* args[] = {executable, child_filter, nullptr};
    pid_t pid = -1;
    ASSERT_EQ(::posix_spawn(&pid, executable, nullptr, nullptr, args,
                            child_environment.data()), 0);
    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    ASSERT_EQ(waited, pid);
    ASSERT_TRUE(WIFEXITED(status));
    ASSERT_EQ(WEXITSTATUS(status), committed_exit_code);

    themis::RocksDBWrapper::Config config;
    config.db_path = path.string();
    auto database = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database->open());
    ShardArtifactFragmentStore store(database, 16);
    const auto restored_payload = store.read("principal-a", "shard-1", "artifact-crash", 16);
    const auto restored_manifest = store.read(
        "principal-a", "shard-1", "tspjm1-artifact-crash", 16);
    const auto restored_catalog = database->get(key);
    ASSERT_TRUE(restored_payload);
    ASSERT_TRUE(restored_manifest);
    ASSERT_TRUE(restored_catalog);
    EXPECT_EQ(restored_payload->bytes, payload);
    EXPECT_EQ(restored_manifest->bytes, manifest);
    EXPECT_EQ(*restored_catalog, record);
    const auto page = store.listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 1000, 1000, 10, {});
    ASSERT_EQ(page.entries.size(), 1u);
    EXPECT_EQ(page.entries.front().artifact_id, "artifact-crash");
    EXPECT_EQ(page.entries.front().published_at_unix_ms, 100u);
    EXPECT_EQ(store.putBatch("principal-a", "shard-1", fragments, extra),
              ShardArtifactFragmentStore::PutResult::Unchanged);
}
#endif

TEST_F(ShardArtifactFragmentStoreTest, ForceSyncOnWriteRequestsWalFsync) {
    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase(false, nullptr,
                             themis::RocksDBWrapper::Config::WritePolicy::WriteCommitted,
                             true));

    EXPECT_TRUE(database->getConfig().force_sync_on_write);
    auto statistics = database->getRawDB()->GetOptions().statistics;
    ASSERT_TRUE(statistics);
    const auto sync_count = statistics->getTickerCount(rocksdb::WAL_FILE_SYNCED);

    const std::vector<uint8_t> payload{'s', 'y', 'n', 'c'};
    ASSERT_EQ(fragment_store->put(
                  "tenant-a", "shard-1", "artifact-force-sync", payload),
              ShardArtifactFragmentStore::PutResult::Stored);

    EXPECT_GT(statistics->getTickerCount(rocksdb::WAL_FILE_SYNCED),
              sync_count);
    fragment_store.reset();
    database->close();
    database.reset();
}

TEST_F(ShardArtifactFragmentStoreTest, SyncsWalForNewAndRepeatedFragments) {
    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase(true));
    auto statistics = database->getRawDB()->GetOptions().statistics;
    ASSERT_TRUE(statistics);
    auto sync_count = statistics->getTickerCount(rocksdb::WAL_FILE_SYNCED);
    const std::vector<uint8_t> payload{'a', 'b', 'c'};

    ASSERT_EQ(fragment_store->put("tenant-a", "shard-1", "artifact", payload),
              ShardArtifactFragmentStore::PutResult::Stored);
    auto after_write = statistics->getTickerCount(rocksdb::WAL_FILE_SYNCED);
    EXPECT_GT(after_write, sync_count);
    ASSERT_EQ(fragment_store->put("tenant-a", "shard-1", "artifact", payload),
              ShardArtifactFragmentStore::PutResult::Unchanged);
    EXPECT_GT(statistics->getTickerCount(rocksdb::WAL_FILE_SYNCED), after_write);
    EXPECT_TRUE(database->getConfig().disable_wal_for_benchmark);
    EXPECT_FALSE(database->getConfig().force_sync_on_write);

    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase(true));
    const auto restored = fragment_store->read("tenant-a", "shard-1", "artifact", 3);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->bytes, payload);
}

TEST_F(ShardArtifactFragmentStoreTest,
       CommitSyncFailureRecoversAtomicPublicationAndAllowsRetry) {
    fragment_store.reset();
    database->close();
    database.reset();

    WalSyncFailure failure;
    FaultInjectingWalEnv env(failure);
    ASSERT_EQ(themis::RocksDBWrapper::Config{}.write_policy,
              themis::RocksDBWrapper::Config::WritePolicy::WriteCommitted);
    ASSERT_TRUE(openDatabase(false, &env));

    const std::vector<uint8_t> payload{'p', 'r', 'o', 'j'};
    const std::vector<uint8_t> manifest{'m', 'a', 'n', 'i'};
    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite> fragments{
        {"artifact-failed", payload},
        {"tspjm1-artifact-failed", manifest}};
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> extra{
        {catalogKey("principal-a", "tenant-a", "shard-1", "artifact-failed"),
         catalogRecord("principal-a", "tenant-a", "shard-1",
                       "artifact-failed", 100),
         ShardArtifactFragmentStore::ImmutableExtraRecord::WriteMode::
             CreateIfAbsentWithNewFragment}};

    failure.arm();
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", fragments, extra),
              ShardArtifactFragmentStore::PutResult::StorageError);
    ASSERT_TRUE(failure.triggered())
        << "the injected RocksDB WAL sync failure was not reached";

    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase(false, &env));

    const auto restored_payload = fragment_store->read(
        "principal-a", "shard-1", "artifact-failed", 16);
    const auto restored_manifest = fragment_store->read(
        "principal-a", "shard-1", "tspjm1-artifact-failed", 16);
    const auto catalog = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 1000, 1000, 10, {});
    ASSERT_EQ(restored_payload.has_value(), restored_manifest.has_value());
    ASSERT_EQ(restored_payload.has_value(), !catalog.entries.empty());
    if (restored_payload) {
        EXPECT_EQ(restored_payload->bytes, payload);
        EXPECT_EQ(restored_manifest->bytes, manifest);
        ASSERT_EQ(catalog.entries.size(), 1u);
        EXPECT_EQ(catalog.entries.front().artifact_id, "artifact-failed");
    } else {
        EXPECT_TRUE(catalog.entries.empty());
    }
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", fragments, extra),
              restored_payload
                  ? ShardArtifactFragmentStore::PutResult::Unchanged
                  : ShardArtifactFragmentStore::PutResult::Stored);

    fragment_store.reset();
    database->close();
    database.reset();
}

TEST_F(ShardArtifactFragmentStoreTest, CheckedTransactionReadDistinguishesAbsenceAndFailure) {
    auto transaction = database->beginTransaction();
    ASSERT_TRUE(transaction);
    ASSERT_TRUE(transaction->isActive());
    const auto missing = transaction->getChecked("missing-key");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing->has_value());
    ASSERT_TRUE(transaction->put("present-key", std::vector<uint8_t>{'x'}));
    const auto present = transaction->getChecked("present-key");
    ASSERT_TRUE(present);
    ASSERT_TRUE(present->has_value());
    EXPECT_EQ(**present, (std::vector<uint8_t>{'x'}));
    transaction->rollback();
    EXPECT_FALSE(transaction->getChecked("missing-key"));
}

TEST_F(ShardArtifactFragmentStoreTest, EnforcesImmutablePrincipalScopedManifestMapping) {
    const std::vector<uint8_t> payload{'a', 'b', 'c'};
    EXPECT_EQ(fragment_store->put("tenant-a", "shard-1", "artifact-7", payload),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(fragment_store->put("tenant-a", "shard-1", "artifact-7", payload),
              ShardArtifactFragmentStore::PutResult::Unchanged);

    const auto fetched = fragment_store->read("tenant-a", "shard-1", "artifact-7", 3);
    ASSERT_TRUE(fetched);
    EXPECT_EQ(fetched->bytes, payload);
    EXPECT_EQ(fetched->sha256,
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    EXPECT_FALSE(fragment_store->read("tenant-b", "shard-1", "artifact-7", 3));
    EXPECT_FALSE(fragment_store->read("tenant-a", "shard-2", "artifact-7", 3));
    EXPECT_FALSE(fragment_store->read("tenant-a", "shard-1", "artifact-7", 2));
    EXPECT_EQ(fragment_store->put("tenant-a", "shard-1", "artifact-7",
                                  std::vector<uint8_t>{'a', 'b', 'd'}),
              ShardArtifactFragmentStore::PutResult::Conflict);
    EXPECT_EQ(fragment_store->put("tenant-a", "shard-1", "oversized",
                                  std::vector<uint8_t>(17, 0)),
              ShardArtifactFragmentStore::PutResult::InvalidInput);
    EXPECT_EQ(fragment_store->put("tenant-a", "shard-1", "empty",
                                  std::vector<uint8_t>{}),
              ShardArtifactFragmentStore::PutResult::Stored);
    const auto empty = fragment_store->read("tenant-a", "shard-1", "empty", 1);
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->bytes.empty());
    EXPECT_EQ(empty->sha256,
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase());
    const auto after_restart =
        fragment_store->read("tenant-a", "shard-1", "artifact-7", 3);
    ASSERT_TRUE(after_restart);
    EXPECT_EQ(after_restart->bytes, payload);
}

TEST_F(ShardArtifactFragmentStoreTest, AtomicPublicationBatchAndDurableRevocation) {
    const std::vector<uint8_t> projection{'a', 'b', 'c'};
    const std::vector<uint8_t> manifest{'m', 'e', 't', 'a'};
    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite> fragments{
        {"artifact-7", projection},
        {"tspjm1-artifact-7", manifest}};
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> extra{
        {"themis/tensor-projection-manifest/v1/tenant-a/artifact-7", manifest}};

    EXPECT_EQ(fragment_store->putBatch(
                  "tenant-a", "shard-1", fragments, extra),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(fragment_store->putBatch(
                  "tenant-a", "shard-1", fragments, extra),
              ShardArtifactFragmentStore::PutResult::Unchanged);

    const auto stored_projection =
        fragment_store->read("tenant-a", "shard-1", "artifact-7", 16);
    ASSERT_TRUE(stored_projection);
    EXPECT_EQ(stored_projection->bytes, projection);
    const auto stored_manifest =
        fragment_store->read("tenant-a", "shard-1", "tspjm1-artifact-7", 16);
    ASSERT_TRUE(stored_manifest);
    EXPECT_EQ(stored_manifest->bytes, manifest);

    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite> conflicting{
        {"artifact-new", std::vector<uint8_t>{'x'}},
        {"tspjm1-artifact-new", std::vector<uint8_t>{'y'}}};
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> conflicting_extra{
        {"themis/tensor-projection-manifest/v1/tenant-a/artifact-7",
         std::vector<uint8_t>{'d', 'i', 'f', 'f'}}};
    EXPECT_EQ(fragment_store->putBatch(
                  "tenant-a", "shard-1", conflicting, conflicting_extra),
              ShardArtifactFragmentStore::PutResult::Conflict);
    EXPECT_FALSE(fragment_store->read(
        "tenant-a", "shard-1", "artifact-new", 16));
    EXPECT_FALSE(fragment_store->read(
        "tenant-a", "shard-1", "tspjm1-artifact-new", 16));

    EXPECT_EQ(fragment_store->revokeBatch(
                  "tenant-a", "shard-1",
                  {"artifact-7", "tspjm1-artifact-7"}),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(fragment_store->revokeBatch(
                  "tenant-a", "shard-1",
                  {"artifact-7", "tspjm1-artifact-7"}),
              ShardArtifactFragmentStore::PutResult::Unchanged);
    EXPECT_FALSE(fragment_store->read("tenant-a", "shard-1", "artifact-7", 16));
    EXPECT_FALSE(fragment_store->read(
        "tenant-a", "shard-1", "tspjm1-artifact-7", 16));
    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase());
    EXPECT_FALSE(fragment_store->read("tenant-a", "shard-1", "artifact-7", 16));
    EXPECT_FALSE(fragment_store->read(
        "tenant-a", "shard-1", "tspjm1-artifact-7", 16));
    EXPECT_EQ(fragment_store->putBatch(
                  "tenant-a", "shard-1", fragments, extra),
              ShardArtifactFragmentStore::PutResult::Conflict);
}

TEST_F(ShardArtifactFragmentStoreTest, ListsFreshTenantScopedArtifactsWithStablePagination) {
    using WriteMode = ShardArtifactFragmentStore::ImmutableExtraRecord::WriteMode;
    const auto publish = [&](const std::string& tenant,
                             const std::string& artifact,
                             uint64_t published_at_unix_ms) {
        const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite>
            fragments{{artifact, std::vector<uint8_t>{'x'}}};
        const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord>
            extra{{catalogKey("principal-a", tenant, "shard-1", artifact),
                   catalogRecord("principal-a", tenant, "shard-1", artifact,
                                 published_at_unix_ms),
                   WriteMode::CreateIfAbsentWithNewFragment}};
        return fragment_store->putBatch("principal-a", "shard-1", fragments, extra);
    };

    EXPECT_EQ(publish("tenant-a", "artifact-a", 9950),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(publish("tenant-a", "artifact-b", 5000),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(publish("tenant-a", "artifact-c", 9960),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(publish("tenant-b", "artifact-d", 9970),
              ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_EQ(fragment_store->revokeBatch(
                  "principal-a", "shard-1", {"artifact-c"}),
              ShardArtifactFragmentStore::PutResult::Stored);

    const auto first = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 10000, 100, 1, {});
    ASSERT_EQ(first.entries.size(), 1u);
    EXPECT_EQ(first.entries.front().artifact_id, "artifact-a");
    EXPECT_EQ(first.entries.front().tenant_id, "tenant-a");
    EXPECT_EQ(first.entries.front().published_at_unix_ms, 9950u);
    EXPECT_EQ(first.next_after_artifact_id, "artifact-a");

    const auto second = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 10000, 100, 1,
        first.next_after_artifact_id);
    EXPECT_TRUE(second.entries.empty());
    EXPECT_EQ(second.next_after_artifact_id, "artifact-b");

    const auto final = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 10000, 100, 1,
        second.next_after_artifact_id);
    EXPECT_TRUE(final.entries.empty());
    EXPECT_TRUE(final.next_after_artifact_id.empty());

    const auto other_tenant = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-b", "shard-1", 10000, 100, 10, {});
    ASSERT_EQ(other_tenant.entries.size(), 1u);
    EXPECT_EQ(other_tenant.entries.front().artifact_id, "artifact-d");
    EXPECT_TRUE(fragment_store->listTensorArtifacts(
        "principal-b", "tenant-a", "shard-1", 10000, 100, 10, {}).entries.empty());
    EXPECT_TRUE(fragment_store->listTensorArtifacts(
        "principal-a", "tenant-missing", "shard-1", 10000, 100, 10, {}).entries.empty());

    EXPECT_THROW((void)fragment_store->listTensorArtifacts(
                     "principal-a", "tenant-a", "shard-1", 10000, 0, 10, {}),
                 std::invalid_argument);
    EXPECT_THROW((void)fragment_store->listTensorArtifacts(
                     "principal-a", "tenant-a", "shard-1", 10000, 100, 0, {}),
                 std::invalid_argument);
}

TEST_F(ShardArtifactFragmentStoreTest, CatalogTimestampCannotBeRefreshedByReplayingOldFragments) {
    using WriteMode = ShardArtifactFragmentStore::ImmutableExtraRecord::WriteMode;
    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite>
        fragments{{"artifact-old", std::vector<uint8_t>{'x'}}};
    const auto key = catalogKey("principal-a", "tenant-a", "shard-1", "artifact-old");
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> first_extra{
        {key, catalogRecord("principal-a", "tenant-a", "shard-1",
                            "artifact-old", 100), WriteMode::CreateIfAbsentWithNewFragment}};
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", fragments, first_extra),
              ShardArtifactFragmentStore::PutResult::Stored);

    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord> replay_extra{
        {key, catalogRecord("principal-a", "tenant-a", "shard-1",
                            "artifact-old", 950), WriteMode::CreateIfAbsentWithNewFragment}};
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", fragments, replay_extra),
              ShardArtifactFragmentStore::PutResult::Unchanged);
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", fragments, first_extra),
              ShardArtifactFragmentStore::PutResult::Unchanged);
    const auto page = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 1000, 100, 10, {});
    EXPECT_TRUE(page.entries.empty());
    const auto retained_catalog = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 1000, 950, 10, {});
    ASSERT_EQ(retained_catalog.entries.size(), 1u);
    EXPECT_EQ(retained_catalog.entries.front().published_at_unix_ms, 100u);

    fragment_store.reset();
    database->close();
    database.reset();
    ASSERT_TRUE(openDatabase());
    const auto restored = fragment_store->listTensorArtifacts(
        "principal-a", "tenant-a", "shard-1", 1000, 100, 10, {});
    EXPECT_TRUE(restored.entries.empty());

    const std::vector<ShardArtifactFragmentStore::ImmutableFragmentWrite>
        pre_catalog_fragments{{"artifact-pre-catalog", std::vector<uint8_t>{'y'}}};
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", pre_catalog_fragments),
              ShardArtifactFragmentStore::PutResult::Stored);
    const std::vector<ShardArtifactFragmentStore::ImmutableExtraRecord>
        late_catalog{{
            catalogKey("principal-a", "tenant-a", "shard-1",
                       "artifact-pre-catalog"),
            catalogRecord("principal-a", "tenant-a", "shard-1",
                          "artifact-pre-catalog", 950),
            WriteMode::CreateIfAbsentWithNewFragment}};
    EXPECT_EQ(fragment_store->putBatch(
                  "principal-a", "shard-1", pre_catalog_fragments, late_catalog),
              ShardArtifactFragmentStore::PutResult::Conflict);
}

} // namespace
} // namespace themis::sharding
