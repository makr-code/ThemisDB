#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <rocksdb/utilities/transaction_db.h>

#include "index/detail/graph_key_codec.h"
#include "storage/rocksdb_wrapper.h"
#include "legacy_graph_tool.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#ifndef THEMIS_GRAPH_LEGACY_CLI
#error "THEMIS_GRAPH_LEGACY_CLI must name the staging CLI"
#endif

namespace {

using themis::RocksDBWrapper;
using themis::graph_migration::assess;
using themis::graph_migration::stage;

// Owns only the process it creates. Destruction also reaps a child on failure.
class StagingChild {
public:
    StagingChild() = default;
    StagingChild(const StagingChild&) = delete;
    StagingChild& operator=(const StagingChild&) = delete;
    ~StagingChild() {
#if defined(_WIN32)
        if (process_) {
            if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) {
                TerminateProcess(process_, 197);
                WaitForSingleObject(process_, INFINITE);
            }
            CloseHandle(process_);
        }
#else
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            int status = 0;
            while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        }
#endif
    }

    [[nodiscard]] bool start(const std::filesystem::path& source,
                             const std::filesystem::path& inventory,
                             const std::filesystem::path& mapping,
                             const std::filesystem::path& destination) {
#if defined(_WIN32)
        const std::filesystem::path executable(THEMIS_GRAPH_LEGACY_CLI);
        auto quote = [](const std::filesystem::path& path) {
            return L"\"" + path.wstring() + L"\"";
        };
        auto command = quote(executable) + L" stage --source " + quote(source) +
            L" --inventory " + quote(inventory) + L" --mapping " + quote(mapping) +
            L" --destination " + quote(destination);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr,
                            FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) {
            return false;
        }
        CloseHandle(info.hThread);
        process_ = info.hProcess;
        return true;
#else
        const std::vector<std::string> arguments = {
            THEMIS_GRAPH_LEGACY_CLI, "stage", "--source", source.string(),
            "--inventory", inventory.string(), "--mapping", mapping.string(),
            "--destination", destination.string()
        };
        std::vector<char*> argv;
        for (const auto& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
        argv.push_back(nullptr);
        pid_t child = -1;
        if (::posix_spawn(&child, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
            return false;
        }
        pid_ = child;
        return true;
#endif
    }

    [[nodiscard]] bool running() {
#if defined(_WIN32)
        return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT;
#else
        if (pid_ <= 0) return false;
        int status = 0;
        const auto result = ::waitpid(pid_, &status, WNOHANG);
        if (result == 0 || (result < 0 && errno == EINTR)) return true;
        pid_ = -1;
        return false;
#endif
    }

    [[nodiscard]] bool killAndWait() {
#if defined(_WIN32)
        if (!process_ || WaitForSingleObject(process_, 0) != WAIT_TIMEOUT ||
            !TerminateProcess(process_, 197) ||
            WaitForSingleObject(process_, INFINITE) != WAIT_OBJECT_0) return false;
        DWORD code = 0;
        return GetExitCodeProcess(process_, &code) && code == 197;
#else
        if (pid_ <= 0 || ::kill(pid_, SIGKILL) != 0) return false;
        int status = 0;
        pid_t result;
        do { result = ::waitpid(pid_, &status, 0); } while (result < 0 && errno == EINTR);
        pid_ = -1;
        return result > 0 && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
#endif
    }

private:
#if defined(_WIN32)
    HANDLE process_ = nullptr;
#else
    pid_t pid_ = -1;
#endif
};

class GraphLegacyAssessmentTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<std::uint64_t> counter{0};
        const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 64; ++attempt) {
            root_ = std::filesystem::temp_directory_path() /
                ("themis-graph-legacy-assessment-" + std::to_string(token) + "-" +
                 std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
            std::error_code error;
            if (std::filesystem::create_directory(root_, error)) break;
            ASSERT_TRUE(!error || error == std::errc::file_exists) << error.message();
            root_.clear();
        }
        ASSERT_FALSE(root_.empty());
        sourcePath_ = root_ / "source";
        ASSERT_TRUE(std::filesystem::create_directory(sourcePath_));

        RocksDBWrapper::Config config;
        config.db_path = sourcePath_.string();
        source_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(source_->open());
        firstValue_ = std::string("node-bytes\0tail", 15);
        secondValue_ = "relationship-value";
        // Seed an isolated database as if it had been written by the old format.
        ASSERT_TRUE(source_->getRawDB()->Put(
            rocksdb::WriteOptions{}, "node:social:alice", firstValue_).ok());
        ASSERT_TRUE(source_->getRawDB()->Put(
            rocksdb::WriteOptions{}, "graph:out:social:alice:e1", secondValue_).ok());
        unrelatedValue_ = "not-a-graph-record";
        ASSERT_TRUE(source_->put("unrelated:record", unrelatedValue_));
        source_->close();
        source_.reset();
    }

    void TearDown() override {
        if (source_) {
            source_->close();
            source_.reset();
        }
        if (!root_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(root_, error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    static std::string sha256(const std::string& bytes) {
        unsigned char digest[EVP_MAX_MD_SIZE]{};
        unsigned int size = 0;
        if (EVP_Digest(bytes.data(), bytes.size(), digest, &size,
                       EVP_sha256(), nullptr) != 1) {
            throw std::runtime_error("test SHA-256 failed");
        }
        std::ostringstream result;
        result << std::hex << std::setfill('0');
        for (unsigned int i = 0; i < size; ++i) {
            result << std::setw(2) << static_cast<unsigned int>(digest[i]);
        }
        return result.str();
    }

    static std::string hex(std::string_view bytes) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string output;
        for (unsigned char byte : bytes) {
            output.push_back(digits[byte >> 4]);
            output.push_back(digits[byte & 0x0f]);
        }
        return output;
    }

    static nlohmann::json reviewedMapping(const nlohmann::json& inventory) {
        nlohmann::json mapping = {
            {"format", "themis.graph.legacy-mapping.v1"},
            {"reviewed", true},
            {"reviewer", "focused-test-reviewer"},
            {"inventory_sha256", inventory.at("inventory_sha256")},
            {"snapshot_id", inventory.at("source").at("snapshot_id")},
            {"records", nlohmann::json::array()}
        };
        for (const auto& record : inventory.at("records")) {
            const auto key = record.at("key_hex").get<std::string>();
            nlohmann::json entry = {
                {"source_key_hex", key},
                {"source_value_sha256", record.at("value_sha256")}
            };
            if (key == hex("node:social:alice")) {
                entry["family"] = "property";
                entry["kind"] = "node";
                entry["components_hex"] = nlohmann::json::array(
                    {hex("social"), hex("alice")});
            } else {
                EXPECT_EQ(key, hex("graph:out:social:alice:e1"));
                entry["family"] = "property";
                entry["kind"] = "out";
                entry["components_hex"] = nlohmann::json::array(
                    {hex("social"), hex("alice"), hex("e1")});
            }
            mapping["records"].push_back(std::move(entry));
        }
        mapping["mapping_sha256"] = sha256(mapping.dump());
        return mapping;
    }

    std::filesystem::path root_;
    std::filesystem::path sourcePath_;
    std::unique_ptr<RocksDBWrapper> source_;
    std::string firstValue_;
    std::string secondValue_;
    std::string unrelatedValue_;
};

TEST_F(GraphLegacyAssessmentTest, AssessmentIsDeterministicAndLeavesEveryCandidateUnresolved) {
    const auto first = assess(sourcePath_);
    const auto second = assess(sourcePath_);
    EXPECT_EQ(first, second);
    ASSERT_EQ(first.at("graph_candidate_count"), 2);
    ASSERT_EQ(first.at("records").size(), 2u);
    EXPECT_EQ(first.at("records")[0].at("key_hex"), hex("graph:out:social:alice:e1"));
    EXPECT_EQ(first.at("records")[1].at("key_hex"), hex("node:social:alice"));
    for (const auto& record : first.at("records")) {
        EXPECT_EQ(record.at("status"), "unresolved");
        EXPECT_EQ(record.at("classification"), "ambiguous_legacy_key_ownership");
        EXPECT_EQ(record.at("key_sha256").get<std::string>().size(), 64u);
        EXPECT_EQ(record.at("value_sha256").get<std::string>().size(), 64u);
    }
}

TEST_F(GraphLegacyAssessmentTest, AssessmentOpensAllColumnFamiliesButScansOnlyDefault) {
    RocksDBWrapper::Config config;
    config.db_path = sourcePath_.string();
    RocksDBWrapper source(config);
    ASSERT_TRUE(source.open());
    rocksdb::ColumnFamilyHandle* extra = nullptr;
    ASSERT_TRUE(source.getRawDB()->CreateColumnFamily(
        rocksdb::ColumnFamilyOptions{}, "extra", &extra).ok());
    const auto putStatus = source.getRawDB()->Put(
        rocksdb::WriteOptions{}, extra, "node:extra", "ignored");
    ASSERT_TRUE(source.getRawDB()->DestroyColumnFamilyHandle(extra).ok());
    ASSERT_TRUE(putStatus.ok());
    source.close();

    const auto inventory = assess(sourcePath_);
    EXPECT_EQ(inventory.at("graph_candidate_count"), 2);
    EXPECT_EQ(inventory.at("records").size(), 2u);
    EXPECT_EQ(assess(sourcePath_), inventory);
}

TEST_F(GraphLegacyAssessmentTest, ReviewedMappingStagesAtomicallyResumesAndPreservesSource) {
    const auto inventory = assess(sourcePath_);
    const auto inventoryPath = root_ / "inventory.json";
    const auto mappingPath = root_ / "mapping.json";
    const auto destinationPath = root_ / "staging-generation";
    themis::graph_migration::writeAssessment(sourcePath_, inventoryPath);
    EXPECT_NO_THROW(themis::graph_migration::writeAssessment(sourcePath_, inventoryPath));
    const auto mapping = reviewedMapping(inventory);
    {
        std::ofstream output(mappingPath, std::ios::binary);
        output << mapping.dump(2);
        ASSERT_TRUE(output.good());
    }

    const auto paused = stage({sourcePath_, inventoryPath, mappingPath, destinationPath, 1});
    EXPECT_FALSE(paused.complete);
    EXPECT_EQ(paused.completed_records, 1u);
    EXPECT_EQ(paused.status.at("phase"), "paused");

    const auto resumed = stage({sourcePath_, inventoryPath, mappingPath, destinationPath, 0});
    EXPECT_TRUE(resumed.complete);
    EXPECT_EQ(resumed.completed_records, 2u);
    EXPECT_EQ(resumed.status.at("phase"), "staging_complete_validated");
    EXPECT_EQ(resumed.status.at("mode"), "staging_only_not_runtime_cutover");

    // The assessment uses a genuinely read-only open and fingerprints all
    // default-column-family keys, values, and the snapshot sequence.
    EXPECT_EQ(assess(sourcePath_), inventory);

    RocksDBWrapper::Config destinationConfig;
    destinationConfig.db_path = destinationPath.string();
    destinationConfig.create_if_missing = false;
    RocksDBWrapper destination(destinationConfig);
    ASSERT_TRUE(destination.open());
    {
        auto iteratorResult = destination.newSafeIterator();
        ASSERT_TRUE(iteratorResult);
        auto iterator = std::move(iteratorResult).value();
        std::size_t encodedKeys = 0;
        iterator.SeekToFirst();
        while (iterator.Valid()) {
            if (themis::index::detail::decodeGraphKey(iterator.key())) ++encodedKeys;
            iterator.Next();
        }
        EXPECT_TRUE(iterator.statusMessage().empty());
        EXPECT_EQ(encodedKeys, 2u);
    }
    destination.close();
}

TEST_F(GraphLegacyAssessmentTest, AbruptProcessCrashRecoversExactPrefixAndResumes) {
    constexpr std::size_t extraRecords = 2000;
    std::map<std::string, std::string> sourceValues = {
        {hex("node:social:alice"), firstValue_},
        {hex("graph:out:social:alice:e1"), secondValue_}
    };
    RocksDBWrapper::Config sourceConfig;
    sourceConfig.db_path = sourcePath_.string();
    {
        RocksDBWrapper source(sourceConfig);
        ASSERT_TRUE(source.open());
        for (std::size_t i = 0; i < extraRecords; ++i) {
            const auto key = "node:crash:" + std::to_string(i);
            const auto value = "value-" + std::to_string(i) + std::string(256, 'x');
            ASSERT_TRUE(source.getRawDB()->Put(rocksdb::WriteOptions{}, key, value).ok());
            sourceValues.emplace(hex(key), value);
        }
        source.close();
    }

    const auto inventory = assess(sourcePath_);
    ASSERT_EQ(inventory.at("records").size(), extraRecords + 2);
    const auto inventoryPath = root_ / "inventory.json";
    const auto mappingPath = root_ / "mapping.json";
    const auto destinationPath = root_ / "staging-generation";
    themis::graph_migration::writeAssessment(sourcePath_, inventoryPath);

    nlohmann::json mapping = {
        {"format", "themis.graph.legacy-mapping.v1"}, {"reviewed", true},
        {"reviewer", "isolated-crash-test"}, {"inventory_sha256", inventory.at("inventory_sha256")},
        {"snapshot_id", inventory.at("source").at("snapshot_id")},
        {"records", nlohmann::json::array()}
    };
    std::vector<std::pair<std::string, std::string>> expected;
    for (const auto& record : inventory.at("records")) {
        const auto key = record.at("key_hex").get<std::string>();
        const auto value = sourceValues.find(key);
        ASSERT_NE(value, sourceValues.end());
        const auto id = std::to_string(expected.size());
        mapping["records"].push_back({
            {"source_key_hex", key}, {"source_value_sha256", record.at("value_sha256")},
            {"family", "property"}, {"kind", "node"},
            {"components_hex", nlohmann::json::array({hex("crash"), hex(id)})}
        });
        expected.emplace_back(themis::index::detail::graphKey(
            themis::index::detail::GraphKeyFamily::property,
            themis::index::detail::GraphKeyKind::node, {"crash", id}), value->second);
    }
    mapping["mapping_sha256"] = sha256(mapping.dump());
    {
        std::ofstream output(mappingPath, std::ios::binary);
        output << mapping.dump(2);
        ASSERT_TRUE(output.good());
    }

    StagingChild child;
    ASSERT_TRUE(child.start(sourcePath_, inventoryPath, mappingPath, destinationPath));
    // The WAL size is only a trigger, never proof of progress: the recovered
    // manifest and exact prefix below must independently prove a mid-run crash.
    bool observedWal = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (std::chrono::steady_clock::now() < deadline && child.running()) {
        std::error_code error;
        std::filesystem::directory_iterator iterator(destinationPath, error);
        if (!error) {
            for (const auto& entry : iterator) {
                if (entry.path().extension() == ".log" &&
                    entry.file_size(error) >= 32768 && !error) {
                    observedWal = true;
                    break;
                }
                error.clear();
            }
        }
        if (observedWal) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(observedWal) << "child exited or timed out before WAL progress";
    ASSERT_TRUE(child.killAndWait()) << "staging child was not abruptly terminated";

    constexpr char manifestKeyBytes[] = "\0themis.graph.staging.manifest.v1";
    const std::string manifestKey(manifestKeyBytes, sizeof(manifestKeyBytes) - 1);
    RocksDBWrapper::Config stagingConfig;
    stagingConfig.db_path = destinationPath.string();
    stagingConfig.create_if_missing = false;
    auto verifyDestination = [&](bool complete) -> std::size_t {
        RocksDBWrapper destination(stagingConfig);
        if (!destination.open()) {
            ADD_FAILURE() << "cannot open recovered staging database";
            return 0;
        }
        const auto read = destination.get(manifestKey);
        if (!read) {
            ADD_FAILURE() << "recovered staging manifest read failed: "
                          << read.error().message();
            return 0;
        }
        const auto& bytes = read.value();
        if (!bytes) {
            ADD_FAILURE() << "recovered staging manifest missing";
            return 0;
        }
        const auto manifest = nlohmann::json::parse(bytes->begin(), bytes->end());
        const auto count = manifest.at("next_record").get<std::size_t>();
        EXPECT_EQ(manifest.at("record_count"), expected.size());
        EXPECT_EQ(manifest.at("mapping_sha256"), mapping.at("mapping_sha256"));
        EXPECT_EQ(manifest.at("mode"), "staging_only_not_runtime_cutover");
        if (complete) {
            EXPECT_EQ(count, expected.size());
            EXPECT_EQ(manifest.at("phase"), "staging_complete_validated");
        } else {
            EXPECT_GT(count, 0u);
            EXPECT_LT(count, expected.size());
            EXPECT_NE(manifest.at("phase"), "staging_complete_validated");
        }
        std::map<std::string, std::string> actual;
        {
            auto iteratorResult = destination.newSafeIterator();
            if (!iteratorResult) {
                ADD_FAILURE() << "cannot scan recovered staging database";
                return 0;
            }
            auto iterator = std::move(iteratorResult).value();
            iterator.SeekToFirst();
            while (iterator.Valid()) {
                const std::string key(iterator.key());
                if (key != manifestKey) actual.emplace(key, std::string(iterator.value()));
                iterator.Next();
            }
            EXPECT_TRUE(iterator.statusMessage().empty());
        }
        std::map<std::string, std::string> prefix;
        for (std::size_t i = 0; i < std::min(count, expected.size()); ++i) {
            prefix.emplace(expected[i]);
        }
        EXPECT_EQ(actual, prefix);
        destination.close();
        return count;
    };

    const auto recovered = verifyDestination(false);
    ASSERT_GT(recovered, 0u);
    ASSERT_LT(recovered, expected.size());
    ASSERT_FALSE(HasFailure());
    std::cout << "Recovered " << recovered << " of " << expected.size()
              << " staged records after abrupt termination\n";
    const auto resumed = stage({sourcePath_, inventoryPath, mappingPath, destinationPath, 0});
    EXPECT_TRUE(resumed.complete);
    EXPECT_EQ(resumed.completed_records, expected.size());
    EXPECT_EQ(verifyDestination(true), expected.size());
    EXPECT_EQ(assess(sourcePath_), inventory);
    RecordProperty("crash_recovered_prefix", std::to_string(recovered));
}

TEST_F(GraphLegacyAssessmentTest, ChangedSnapshotCannotCreateAStagingGeneration) {
    const auto inventory = assess(sourcePath_);
    const auto inventoryPath = root_ / "inventory.json";
    const auto mappingPath = root_ / "mapping.json";
    const auto destinationPath = root_ / "must-not-exist";
    themis::graph_migration::writeAssessment(sourcePath_, inventoryPath);
    const auto mapping = reviewedMapping(inventory);
    {
        std::ofstream output(mappingPath, std::ios::binary);
        output << mapping.dump(2);
        ASSERT_TRUE(output.good());
    }
    {
        RocksDBWrapper::Config config;
        config.db_path = sourcePath_.string();
        RocksDBWrapper changed(config);
        ASSERT_TRUE(changed.open());
        ASSERT_TRUE(changed.getRawDB()->Put(
            rocksdb::WriteOptions{}, "node:social:alice", "changed-after-review").ok());
        changed.close();
    }
    const auto sourceBeforeRejectedStage = assess(sourcePath_);
    EXPECT_THROW(stage({sourcePath_, inventoryPath, mappingPath, destinationPath, 0}),
                 std::runtime_error);
    EXPECT_EQ(assess(sourcePath_), sourceBeforeRejectedStage);
    EXPECT_FALSE(std::filesystem::exists(destinationPath));
}

TEST_F(GraphLegacyAssessmentTest, AssessmentOutputCannotBePlacedInsideSourceDatabase) {
    EXPECT_THROW(
        themis::graph_migration::writeAssessment(sourcePath_, sourcePath_ / "inventory.json"),
        std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(sourcePath_ / "inventory.json"));
}

} // namespace
