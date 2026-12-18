#include <gtest/gtest.h>
#include <rocksdb/utilities/transaction_db.h>

#include "index/detail/vector_ownership_schema.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "vector_legacy_tool.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#ifndef THEMIS_VECTOR_LEGACY_CLI
#error "THEMIS_VECTOR_LEGACY_CLI must name the vector inventory CLI"
#endif

namespace {

int runInventoryCli(const std::filesystem::path& source,
                    const std::filesystem::path& report) {
#if defined(_WIN32)
    const std::filesystem::path executable(THEMIS_VECTOR_LEGACY_CLI);
    auto quote = [](const std::filesystem::path& path) {
        return L"\"" + path.wstring() + L"\"";
    };
    auto command = quote(executable) + L" assess --source " + quote(source) +
        L" --report " + quote(report);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr,
                        FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        return -1;
    }
    CloseHandle(process.hThread);
    const auto wait_result = WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = static_cast<DWORD>(-1);
    const bool got_exit_code =
        wait_result == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    return got_exit_code ? static_cast<int>(exit_code) : -1;
#else
    const std::vector<std::string> arguments = {
        THEMIS_VECTOR_LEGACY_CLI, "assess", "--source", source.string(),
        "--report", report.string()
    };
    std::vector<char*> argv;
    for (const auto& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    pid_t child = -1;
    if (::posix_spawn(&child, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
        return -1;
    }
    int status = 0;
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

class VectorLegacyAssessmentTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<std::uint64_t> counter{0};
        const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
        root_ = std::filesystem::temp_directory_path() /
            ("themis-vector-legacy-assessment-" + std::to_string(token) + "-" +
             std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
        ASSERT_TRUE(std::filesystem::create_directories(root_));
        source_path_ = root_ / "source";
        ASSERT_TRUE(std::filesystem::create_directory(source_path_));

        themis::RocksDBWrapper::Config config;
        config.db_path = source_path_.string();
        source_ = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(source_->open());

        const themis::index::detail::VectorOwnership ownership{
            themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
            "tenant-a",
            "docs",
            "chunk-a"
        };
        const auto encoded = themis::index::detail::encodeVectorOwnership(ownership);
        ASSERT_TRUE(encoded);
        const themis::BaseEntity owned_entity("chunk-a", {
            {"vector_ownership", *encoded},
            {"embedding", std::vector<float>{0.25f, 0.75f}}
        });
        ASSERT_TRUE(source_->put("vec:embedding-index:chunk-a", owned_entity.serialize()));
        const themis::BaseEntity missing_owner_entity("chunk-b", {
            {"embedding", std::vector<float>{0.5f, 0.5f}}
        });
        ASSERT_TRUE(source_->put("vec:embedding-index:chunk-b", missing_owner_entity.serialize()));
        const themis::BaseEntity malformed_owner_entity("chunk-c", {
            {"vector_ownership", std::string("not-a-valid-tvown-value")}
        });
        ASSERT_TRUE(source_->put(
            "vec:embedding-index:chunk-c", malformed_owner_entity.serialize()));
        ASSERT_TRUE(source_->put("vec:embedding-index:corrupt", "{"));
        ASSERT_TRUE(source_->put("entity:docs:unrelated", "not-a-vector"));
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

    std::filesystem::path root_;
    std::filesystem::path source_path_;
    std::unique_ptr<themis::RocksDBWrapper> source_;
};

TEST_F(VectorLegacyAssessmentTest, SnapshotInventoryIsDeterministicAndLeavesCandidatesUnresolved) {
    const auto first = themis::vector_migration::assess(source_path_);
    const auto second = themis::vector_migration::assess(source_path_);

    EXPECT_EQ(first, second);
    EXPECT_EQ(first.at("format"), "themis.vector.legacy-inventory.v1");
    EXPECT_EQ(first.at("vector_record_count"), 4);
    EXPECT_EQ(first.at("owner_claim_counts").at("valid_tvown_v1_unverified"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("missing"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("malformed_or_unsupported"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("entity_malformed"), 1);
    ASSERT_EQ(first.at("records").size(), 4u);
    EXPECT_EQ(first.at("records")[0].at("classification"),
              "valid_tvown_v1_unverified");
    EXPECT_EQ(first.at("records")[1].at("classification"), "owner_missing");
    EXPECT_EQ(first.at("records")[2].at("classification"),
              "owner_malformed_or_unsupported");
    EXPECT_EQ(first.at("records")[3].at("classification"), "entity_malformed");
    for (const auto& record : first.at("records")) {
        EXPECT_EQ(record.at("status"), "unresolved");
        EXPECT_TRUE(record.contains("key_hex"));
        EXPECT_EQ(record.at("key_sha256").get<std::string>().size(), 64u);
        EXPECT_EQ(record.at("value_sha256").get<std::string>().size(), 64u);
        EXPECT_FALSE(record.contains("vector"));
        EXPECT_FALSE(record.contains("embedding"));
    }
}

TEST_F(VectorLegacyAssessmentTest, MappingRejectsIncompleteAndStaleRecords) {
    const auto inventory = themis::vector_migration::assess(source_path_);
    const auto inventory_path = root_ / "inventory.json";
    themis::vector_migration::writeAssessment(source_path_, inventory_path);

    nlohmann::json mapping = {
        {"format", "themis.vector.legacy-migration-mapping.v1"},
        {"source_snapshot_id", inventory["source"]["snapshot_id"]},
        {"records", nlohmann::json::array({
            {
                {"key_hex", inventory["records"][0]["key_hex"]},
                {"key_sha256", inventory["records"][0]["key_sha256"]},
                {"value_sha256", inventory["records"][0]["value_sha256"]},
                {"tenant_id", "tenant-a"},
                {"collection", "docs"},
                {"logical_index_name", "embedding-index"},
                {"logical_pk", "chunk-a"}
            }
        })}
    };
    const auto mapping_path = root_ / "mapping.json";
    {
        std::ofstream file(mapping_path);
        file << mapping.dump(2) << '\n';
    }
    EXPECT_THROW(
        themis::vector_migration::validateMapping(inventory_path, mapping_path),
        std::runtime_error);

    mapping["records"].clear();
    for (const auto& record : inventory["records"]) {
        mapping["records"].push_back({
            {"key_hex", record["key_hex"]},
            {"key_sha256", record["key_sha256"]},
            {"value_sha256", record["value_sha256"]},
            {"tenant_id", "tenant-a"},
            {"collection", "docs"},
            {"logical_index_name", "embedding-index"},
            {"logical_pk", record["key_hex"].get<std::string>()}
        });
    }
    {
        std::ofstream file(mapping_path);
        file << mapping.dump(2) << '\n';
    }
    mapping["source_snapshot_id"] = "changed-snapshot";
    {
        std::ofstream file(mapping_path);
        file << mapping.dump(2) << '\n';
    }
    EXPECT_THROW(
        themis::vector_migration::validateMapping(inventory_path, mapping_path),
        std::runtime_error);
}

TEST_F(VectorLegacyAssessmentTest, StageCreatesOneScopedNamespaceFromAuthoritativeMapping) {
    const auto stage_source = root_ / "stage-source";
    ASSERT_TRUE(std::filesystem::create_directory(stage_source));
    themis::RocksDBWrapper::Config config;
    config.db_path = stage_source.string();
    themis::RocksDBWrapper source(config);
    ASSERT_TRUE(source.open());
    const themis::index::detail::VectorOwnership legacy_owner{
        themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
        "tenant-a",
        "docs",
        "single"
    };
    const auto encoded = themis::index::detail::encodeVectorOwnership(legacy_owner);
    ASSERT_TRUE(encoded);
    const themis::BaseEntity entity("single", {
        {"vector_ownership", *encoded},
        {"embedding", std::vector<float>{0.1f, 0.2f, 0.3f}}
    });
    ASSERT_TRUE(source.put("vec:legacy-index:single", entity.serialize()));
    source.close();

    const auto inventory = themis::vector_migration::assess(stage_source);
    ASSERT_EQ(inventory["records"].size(), 1u);
    const auto inventory_path = root_ / "stage-inventory.json";
    themis::vector_migration::writeAssessment(stage_source, inventory_path);

    nlohmann::json mapping = {
        {"format", "themis.vector.legacy-migration-mapping.v1"},
        {"source_snapshot_id", inventory["source"]["snapshot_id"]},
        {"records", nlohmann::json::array({
            {
                {"key_hex", inventory["records"][0]["key_hex"]},
                {"key_sha256", inventory["records"][0]["key_sha256"]},
                {"value_sha256", inventory["records"][0]["value_sha256"]},
                {"tenant_id", "tenant-a"},
                {"collection", "docs"},
                {"logical_index_name", "embedding-index"},
                {"logical_pk", "single"}
            }
        })}
    };
    const auto mapping_path = root_ / "stage-mapping.json";
    {
        std::ofstream file(mapping_path);
        file << mapping.dump(2) << '\n';
    }
    const auto destination = root_ / "staged-db";
    themis::vector_migration::stageMapping(
        stage_source, inventory_path, mapping_path, destination);
    ASSERT_TRUE(std::filesystem::is_directory(destination));

    rocksdb::Options options;
    std::unique_ptr<rocksdb::DB> staged;
    const auto open_status = rocksdb::DB::Open(
        options, destination.string(), &staged);
    ASSERT_TRUE(open_status.ok()) << open_status.ToString();
    std::string scoped_key("v2:vec:");
    for (const auto& value : {"tenant-a", "docs", "embedding-index", "single"}) {
        const auto bytes = std::string(value);
        scoped_key.push_back(static_cast<char>((bytes.size() >> 24) & 0xff));
        scoped_key.push_back(static_cast<char>((bytes.size() >> 16) & 0xff));
        scoped_key.push_back(static_cast<char>((bytes.size() >> 8) & 0xff));
        scoped_key.push_back(static_cast<char>(bytes.size() & 0xff));
        scoped_key.append(bytes);
    }
    std::string staged_value;
    const auto get_status = staged->Get(
        rocksdb::ReadOptions{}, scoped_key, &staged_value);
    ASSERT_TRUE(get_status.ok()) << get_status.ToString();
    std::vector<uint8_t> staged_bytes(
        staged_value.begin(), staged_value.end());
    const auto staged_entity =
        themis::BaseEntity::deserialize("single", staged_bytes);
    const auto ownership =
        staged_entity.getFieldAsString("vector_ownership");
    ASSERT_TRUE(ownership);
    const auto decoded =
        themis::index::detail::decodeVectorOwnership(*ownership);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value->tenant_id, "tenant-a");
    EXPECT_EQ(decoded.value->collection, "docs");
    EXPECT_EQ(decoded.value->logical_pk, "single");
}

TEST_F(VectorLegacyAssessmentTest, ReportMustBeOutsideSourceAndDoesNotOverwriteExistingFiles) {
    const auto source_inventory = themis::vector_migration::assess(source_path_);
    EXPECT_THROW(
        themis::vector_migration::writeAssessment(
            source_path_, source_path_ / "inventory.json"),
        std::runtime_error);

    const auto report = root_ / "inventory.json";
    themis::vector_migration::writeAssessment(source_path_, report);
    ASSERT_TRUE(std::filesystem::exists(report));
    const auto original = std::filesystem::file_size(report);
    EXPECT_THROW(
        themis::vector_migration::writeAssessment(source_path_, report),
        std::runtime_error);
    EXPECT_EQ(std::filesystem::file_size(report), original);

    std::ifstream input(report, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(input)),
                              std::istreambuf_iterator<char>());
    EXPECT_NE(content.find("\"status\": \"unresolved\""), std::string::npos);
    EXPECT_EQ(themis::vector_migration::assess(source_path_), source_inventory);
}

TEST_F(VectorLegacyAssessmentTest, SnapshotInventoryScansOnlyTheDefaultColumnFamily) {
    themis::RocksDBWrapper::Config config;
    config.db_path = source_path_.string();
    themis::RocksDBWrapper source(config);
    ASSERT_TRUE(source.open());

    rocksdb::ColumnFamilyHandle* extra = nullptr;
    ASSERT_TRUE(source.getRawDB()->CreateColumnFamily(
        rocksdb::ColumnFamilyOptions{}, "extra", &extra).ok());
    const auto put_status = source.getRawDB()->Put(
        rocksdb::WriteOptions{}, extra, "vec:other:unlisted", "not-in-default");
    ASSERT_TRUE(source.getRawDB()->DestroyColumnFamilyHandle(extra).ok());
    ASSERT_TRUE(put_status.ok());
    source.close();

    const auto report = themis::vector_migration::assess(source_path_);
    EXPECT_EQ(report.at("vector_record_count"), 4);
    EXPECT_EQ(report.at("source").at("total_records"), 5);
}

TEST_F(VectorLegacyAssessmentTest, CliWritesAnUnresolvedInventoryFromAClosedDatabase) {
    const auto report = root_ / "cli-inventory.json";
    ASSERT_EQ(runInventoryCli(source_path_, report), 0);
    ASSERT_TRUE(std::filesystem::exists(report));
    std::ifstream input(report, std::ios::binary);
    ASSERT_TRUE(input);
    const auto inventory = nlohmann::json::parse(input);
    EXPECT_EQ(inventory.at("format"), "themis.vector.legacy-inventory.v1");
    EXPECT_EQ(inventory.at("vector_record_count"), 4);
    for (const auto& record : inventory.at("records")) {
        EXPECT_EQ(record.at("status"), "unresolved");
    }
}

} // namespace
