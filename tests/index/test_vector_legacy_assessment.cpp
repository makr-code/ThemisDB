#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>

#include "index/detail/vector_ownership_schema.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "vector_legacy_tool.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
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
#ifndef THEMIS_VECTOR_TEST_RUNTIME_DIR
#error "THEMIS_VECTOR_TEST_RUNTIME_DIR must name the bounded test output directory"
#endif

namespace {

int runCli(std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), THEMIS_VECTOR_LEGACY_CLI);
#if defined(_WIN32)
    const std::filesystem::path executable(THEMIS_VECTOR_LEGACY_CLI);
    std::wstring command;
    for (const auto& argument : arguments) {
        if (!command.empty()) {
            command.push_back(L' ');
        }
        command.push_back(L'"');
        command.append(std::filesystem::path(argument).wstring());
        command.push_back(L'"');
    }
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
    const bool got_code =
        wait_result == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    return got_code ? static_cast<int>(exit_code) : -1;
#else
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

std::set<std::string> directoryFiles(const std::filesystem::path& path) {
    std::set<std::string> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(path)) {
        if (entry.is_regular_file()) {
            files.insert(entry.path().filename().string() + ":" +
                         std::to_string(entry.file_size()));
        }
    }
    return files;
}

nlohmann::json readJson(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    EXPECT_TRUE(input);
    return nlohmann::json::parse(input);
}

nlohmann::json stagePlan() {
    return {
        {"format", "themis.vector.legacy-stage-plan.v1"},
        {"namespaces", nlohmann::json::array({
            {
                {"tenant_id", "approved-tenant"},
                {"collection", "approved-collection"},
                {"logical_index_name", "embedding-index"},
                {"dimension", 2},
                {"metric", "COSINE"},
                {"vector_field", "embedding"},
                {"generation_contract", {
                    {"embedding_model_id", "legacy-model-approved"},
                    {"embedding_model_hash", "hash-model"},
                    {"embedding_dim", 2},
                    {"chunking_profile_id", "legacy-chunks-approved"},
                    {"chunking_profile_hash", "hash-chunks"},
                    {"index_schema_version", "2.0"},
#ifdef THEMIS_HNSW_ENABLED
                    {"ann_backend", "hnsw"}
#else
                    {"ann_backend", "brute-force"}
#endif
                }}
            }
        })}
    };
}

void writeJson(const std::filesystem::path& path, const nlohmann::json& value) {
    std::ofstream output(path, std::ios::binary);
    ASSERT_TRUE(output);
    output << value.dump(2) << '\n';
}

class VectorLegacyAssessmentTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<std::uint64_t> counter{0};
        const auto token =
            std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path runtime_root(THEMIS_VECTOR_TEST_RUNTIME_DIR);
        if (!std::filesystem::exists(runtime_root)) {
            ASSERT_TRUE(std::filesystem::create_directories(runtime_root));
        }
        root_ = runtime_root /
            ("themis-vector-legacy-" + std::to_string(token) + "-" +
             std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
        ASSERT_TRUE(std::filesystem::create_directories(root_));
        source_path_ = root_ / "source";
        ASSERT_TRUE(std::filesystem::create_directory(source_path_));

        themis::RocksDBWrapper::Config config;
        config.db_path = source_path_.string();
        themis::RocksDBWrapper source(config);
        ASSERT_TRUE(source.open());

        const themis::index::detail::VectorOwnership ownership{
            themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
            "claim-tenant", "claim-collection", "tenant-a-docs-chunk-a"
        };
        const auto encoded = themis::index::detail::encodeVectorOwnership(ownership);
        ASSERT_TRUE(encoded);
        const themis::BaseEntity owned("chunk-a", {
            {"vector_ownership", *encoded},
            {"embedding", std::vector<float>{0.25f, 0.75f}}
        });
        ASSERT_TRUE(source.put("vec:tenant-a:docs:chunk-a", owned.serialize()));
        const themis::BaseEntity missing("chunk-b", {
            {"embedding", std::vector<float>{0.5f, 0.5f}}
        });
        ASSERT_TRUE(source.put("vec:spelling-is-not-authority:chunk-b",
                                missing.serialize()));
        const themis::BaseEntity malformed("chunk-c", {
            {"vector_ownership", std::string("not-tvown")}
        });
        ASSERT_TRUE(source.put("vec:chunk-c", malformed.serialize()));
        ASSERT_TRUE(source.put("vec:corrupt", "{"));
        ASSERT_TRUE(source.put("entity:docs:unrelated", "not-a-vector"));
        source.close();
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        EXPECT_FALSE(error) << error.message();
    }

    nlohmann::json completeMapping(const nlohmann::json& inventory) const {
        nlohmann::json mapping = {
            {"format", "themis.vector.legacy-authority-mapping.v1"},
            {"source_snapshot_id", inventory["source"]["snapshot_id"]},
            {"records", nlohmann::json::array()}
        };
        std::size_t index = 0;
        for (const auto& record : inventory["records"]) {
            mapping["records"].push_back({
                {"key_hex", record["key_hex"]},
                {"key_sha256", record["key_sha256"]},
                {"value_sha256", record["value_sha256"]},
                {"tenant_id", "approved-tenant"},
                {"collection", "approved-collection"},
                {"logical_index_name", "embedding-index"},
                {"logical_pk", "approved-pk-" + std::to_string(index++)}
            });
        }
        return mapping;
    }

    std::filesystem::path root_;
    std::filesystem::path source_path_;
};

TEST_F(VectorLegacyAssessmentTest, InventoryIsExactReadOnlyAndLeavesClaimsUnresolved) {
    const auto files_before = directoryFiles(source_path_);
    const auto first = themis::vector_migration::assess(source_path_);
    const auto second = themis::vector_migration::assess(source_path_);

    EXPECT_EQ(first, second);
    EXPECT_EQ(directoryFiles(source_path_), files_before);
    EXPECT_EQ(first.at("format"), "themis.vector.legacy-inventory.v1");
    EXPECT_EQ(first.at("vector_record_count"), 4);
    EXPECT_EQ(first.at("source").at("total_records"), 5);
    EXPECT_EQ(first.at("owner_claim_counts").at("valid_tvown_v1_unverified"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("missing"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("malformed_or_unsupported"), 1);
    EXPECT_EQ(first.at("owner_claim_counts").at("entity_malformed"), 1);
    ASSERT_EQ(first.at("records").size(), 4u);
    for (const auto& record : first.at("records")) {
        EXPECT_EQ(record.at("status"), "unresolved");
        EXPECT_EQ(record.at("key_sha256").get<std::string>().size(), 64u);
        EXPECT_EQ(record.at("value_sha256").get<std::string>().size(), 64u);
        EXPECT_FALSE(record.contains("embedding"));
        EXPECT_FALSE(record.contains("vector"));
        EXPECT_FALSE(record.contains("value"));
        EXPECT_FALSE(record.contains("tenant_id"));
        EXPECT_FALSE(record.contains("collection"));
    }
}

TEST_F(VectorLegacyAssessmentTest, DefaultColumnFamilyIsTheOnlyInventoriedFamily) {
    themis::RocksDBWrapper::Config config;
    config.db_path = source_path_.string();
    themis::RocksDBWrapper source(config);
    ASSERT_TRUE(source.open());
    rocksdb::ColumnFamilyHandle* extra = nullptr;
    ASSERT_TRUE(source.getRawDB()->CreateColumnFamily(
        rocksdb::ColumnFamilyOptions{}, "extra", &extra).ok());
    const auto put = source.getRawDB()->Put(
        rocksdb::WriteOptions{}, extra, "vec:other:unlisted", "not-default");
    ASSERT_TRUE(put.ok());
    ASSERT_TRUE(source.getRawDB()->DestroyColumnFamilyHandle(extra).ok());
    source.close();

    const auto report = themis::vector_migration::assess(source_path_);
    EXPECT_EQ(report.at("vector_record_count"), 4);
    EXPECT_EQ(report.at("source").at("total_records"), 5);
}

TEST_F(VectorLegacyAssessmentTest, ReportPublishesOutsideSourceWithoutOverwrite) {
    EXPECT_THROW(themis::vector_migration::writeAssessment(
                     source_path_, source_path_ / "inventory.json"),
                 std::runtime_error);

    const auto report = root_ / "inventory.json";
    themis::vector_migration::writeAssessment(source_path_, report);
    ASSERT_TRUE(std::filesystem::exists(report));
    const auto original_size = std::filesystem::file_size(report);
    EXPECT_THROW(themis::vector_migration::writeAssessment(source_path_, report),
                 std::runtime_error);
    EXPECT_EQ(std::filesystem::file_size(report), original_size);
    EXPECT_EQ(readJson(report), themis::vector_migration::assess(source_path_));
}

TEST_F(VectorLegacyAssessmentTest, MappingMustCoverExactSnapshotAndHashesOnce) {
    const auto inventory = themis::vector_migration::assess(source_path_);
    const auto inventory_path = root_ / "inventory.json";
    const auto mapping_path = root_ / "mapping.json";
    writeJson(inventory_path, inventory);

    auto mapping = completeMapping(inventory);
    writeJson(mapping_path, mapping);
    EXPECT_EQ(themis::vector_migration::validateMapping(inventory_path, mapping_path),
              mapping);

    auto invalid = mapping;
    invalid["records"].erase(invalid["records"].begin());
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);

    invalid = mapping;
    invalid["source_snapshot_id"] = std::string(64, '0');
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);

    invalid = mapping;
    invalid["records"][1]["key_sha256"] = invalid["records"][0]["key_sha256"];
    invalid["records"][1]["key_hex"] = invalid["records"][0]["key_hex"];
    invalid["records"][1]["value_sha256"] = invalid["records"][0]["value_sha256"];
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);

    invalid = mapping;
    invalid["records"][0]["value_sha256"] = std::string(64, '0');
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);
}

TEST_F(VectorLegacyAssessmentTest, MappingRejectsMalformedAndDuplicateAuthorityTargets) {
    const auto inventory = themis::vector_migration::assess(source_path_);
    const auto inventory_path = root_ / "inventory.json";
    const auto mapping_path = root_ / "mapping.json";
    writeJson(inventory_path, inventory);

    auto invalid = completeMapping(inventory);
    invalid["records"][0]["tenant_id"] = "";
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);

    invalid = completeMapping(inventory);
    for (const char* field :
         {"tenant_id", "collection", "logical_index_name", "logical_pk"}) {
        invalid["records"][1][field] = invalid["records"][0][field];
    }
    writeJson(mapping_path, invalid);
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);

    std::ofstream malformed(mapping_path);
    malformed << '{';
    malformed.close();
    EXPECT_THROW((void)themis::vector_migration::validateMapping(inventory_path, mapping_path),
                 std::runtime_error);
}

TEST_F(VectorLegacyAssessmentTest, CliHelpAndFailurePathsAreStrictAndStageIsGated) {
    EXPECT_EQ(runCli({"--help"}), 0);
    EXPECT_EQ(runCli({"assess", "--help"}), 0);
    EXPECT_EQ(runCli({"validate-mapping", "--help"}), 0);
    EXPECT_EQ(runCli({}), 2);
    EXPECT_EQ(runCli({"unknown"}), 2);
    EXPECT_EQ(runCli({"stage", "--help"}), 0);
    EXPECT_EQ(runCli({"stage"}), 2);
    EXPECT_EQ(runCli({"assess", "--source", source_path_.string()}), 2);
    EXPECT_EQ(runCli({"assess", "--source", source_path_.string(),
                      "--unknown", "value"}), 2);

    const auto report = root_ / "cli-inventory.json";
    EXPECT_EQ(runCli({"assess", "--source", source_path_.string(),
                      "--report", report.string()}), 0);
    EXPECT_EQ(readJson(report).at("vector_record_count"), 4);

    const auto inventory = themis::vector_migration::assess(source_path_);
    const auto inventory_path = root_ / "cli-validation-inventory.json";
    const auto mapping_path = root_ / "cli-validation-mapping.json";
    writeJson(inventory_path, inventory);
    writeJson(mapping_path, completeMapping(inventory));
    EXPECT_EQ(runCli({"validate-mapping",
                      "--inventory", inventory_path.string(),
                      "--mapping", mapping_path.string()}), 0);
    EXPECT_EQ(runCli({"validate-mapping",
                      "--inventory", inventory_path.string()}), 2);
}

TEST_F(VectorLegacyAssessmentTest, StageCreatesReopenableSchemaV2DestinationOnly) {
    const auto source = root_ / "stage-source";
    const auto inventory_path = root_ / "stage-inventory.json";
    const auto mapping_path = root_ / "stage-mapping.json";
    const auto plan_path = root_ / "stage-plan.json";
    const auto destination = root_ / "stage-destination";
    {
        themis::RocksDBWrapper::Config config;
        config.db_path = source.string();
        themis::RocksDBWrapper database(config);
        ASSERT_TRUE(database.open());
        ASSERT_TRUE(database.put("vec:old:first", themis::BaseEntity(
            "legacy-first", {
                {"embedding", std::vector<float>{1.0f, 0.0f}},
                {"source_ref", std::string("source:first")}
            }).serialize()));
        ASSERT_TRUE(database.put("vec:old:second", themis::BaseEntity(
            "legacy-second", {
                {"embedding", std::vector<float>{0.0f, 1.0f}},
                {"source_ref", std::string("source:second")}
            }).serialize()));
        ASSERT_TRUE(database.put("ordinary:row", "not vector data"));
        database.close();
    }

    const auto inventory = themis::vector_migration::assess(source);
    auto mapping = nlohmann::json{
        {"format", "themis.vector.legacy-authority-mapping.v1"},
        {"source_snapshot_id", inventory["source"]["snapshot_id"]},
        {"records", nlohmann::json::array()}
    };
    std::size_t logical = 0;
    for (const auto& record : inventory["records"]) {
        mapping["records"].push_back({
            {"key_hex", record["key_hex"]},
            {"key_sha256", record["key_sha256"]},
            {"value_sha256", record["value_sha256"]},
            {"tenant_id", "approved-tenant"},
            {"collection", "approved-collection"},
            {"logical_index_name", "embedding-index"},
            {"logical_pk", "staged-" + std::to_string(logical++)}
        });
    }
    const auto plan = stagePlan();
    writeJson(inventory_path, inventory);
    writeJson(mapping_path, mapping);
    writeJson(plan_path, plan);

    const auto source_files_before = directoryFiles(source);
    const auto result = themis::vector_migration::stage({
        source, inventory_path, mapping_path, plan_path, destination});
    EXPECT_EQ(result.staged_records, 2u);
    EXPECT_EQ(result.status.at("status"), "complete_reopen_validated");
    EXPECT_EQ(directoryFiles(source), source_files_before);
    ASSERT_TRUE(std::filesystem::is_directory(destination));

    themis::RocksDBWrapper::Config config;
    config.db_path = destination.string();
    config.create_if_missing = false;
    themis::RocksDBWrapper database(config);
    ASSERT_TRUE(database.open());
    std::size_t vector_keys = 0;
    std::size_t manifest_keys = 0;
    std::size_t generation_keys = 0;
    std::set<std::string> observed_pks;
    ASSERT_TRUE(database.scanPrefixChecked(
        "v2:vec:", [&](std::string_view, std::string_view value) {
            ++vector_keys;
            const auto entity = themis::BaseEntity::deserialize(
                "inspection",
                themis::BaseEntity::Blob(value.begin(), value.end()));
            const auto owner = entity.getFieldAsString("vector_ownership");
            if (!owner) {
                ADD_FAILURE() << "staged entity lacks vector_ownership";
                return false;
            }
            const auto decoded =
                themis::index::detail::decodeVectorOwnership(*owner);
            if (!decoded) {
                ADD_FAILURE() << "staged ownership is invalid";
                return false;
            }
            EXPECT_EQ(decoded.value->tenant_id, "approved-tenant");
            EXPECT_EQ(decoded.value->collection, "approved-collection");
            observed_pks.insert(decoded.value->logical_pk);
            EXPECT_TRUE(entity.hasField("source_ref"));
            EXPECT_TRUE(entity.getFieldAsVector("embedding"));
            return true;
        }));
    ASSERT_TRUE(database.scanPrefixChecked(
        "v2:vec-meta:", [&](std::string_view key, std::string_view value) {
            if (key.ends_with(":generation")) {
                ++generation_keys;
                EXPECT_TRUE(std::string(value).starts_with(
                    "themis.scoped-vector-generation:v1:"));
                return true;
            }
            ++manifest_keys;
            const auto manifest = nlohmann::json::parse(value);
            EXPECT_EQ(manifest.at("schema_version"), 2);
            EXPECT_EQ(manifest.at("entry_count"), 2u);
            EXPECT_EQ(manifest.at("content_sha256").get<std::string>().size(), 64u);
            EXPECT_EQ(manifest.at("generation_contract"),
                      plan["namespaces"][0]["generation_contract"]);
            return true;
        }));
    bool legacy_key = false;
    ASSERT_TRUE(database.scanPrefixChecked(
        "vec:", [&](std::string_view, std::string_view) {
            legacy_key = true;
            return true;
        }));
    database.close();
    EXPECT_EQ(vector_keys, 2u);
    EXPECT_EQ(manifest_keys, 1u);
    EXPECT_EQ(generation_keys, 1u);
    EXPECT_FALSE(legacy_key);
    EXPECT_EQ(observed_pks, (std::set<std::string>{"staged-0", "staged-1"}));

    EXPECT_EQ(runCli({"stage",
        "--source", source.string(),
        "--inventory", inventory_path.string(),
        "--mapping", mapping_path.string(),
        "--plan", plan_path.string(),
        "--destination", (root_ / "cli-destination").string()}), 0);
}

TEST_F(VectorLegacyAssessmentTest, StageRejectsInvalidMappingAndPlanWithoutDestination) {
    const auto inventory = themis::vector_migration::assess(source_path_);
    const auto inventory_path = root_ / "stage-invalid-inventory.json";
    const auto mapping_path = root_ / "stage-invalid-mapping.json";
    const auto plan_path = root_ / "stage-invalid-plan.json";
    const auto destination = root_ / "invalid-destination";
    writeJson(inventory_path, inventory);
    auto mapping = completeMapping(inventory);
    writeJson(mapping_path, mapping);

    auto plan = stagePlan();
    plan["namespaces"].push_back(plan["namespaces"][0]);
    writeJson(plan_path, plan);
    EXPECT_THROW((void)themis::vector_migration::stage(
                     {source_path_, inventory_path, mapping_path,
                      plan_path, destination}),
                 std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(destination));

    plan = stagePlan();
    plan["namespaces"][0].erase("generation_contract");
    writeJson(plan_path, plan);
    EXPECT_THROW((void)themis::vector_migration::stage(
                     {source_path_, inventory_path, mapping_path,
                      plan_path, destination}),
                 std::runtime_error);

    plan = stagePlan();
    plan["namespaces"][0]["collection"] = "not-the-mapped-collection";
    writeJson(plan_path, plan);
    EXPECT_THROW((void)themis::vector_migration::stage(
                     {source_path_, inventory_path, mapping_path,
                      plan_path, destination}),
                 std::runtime_error);

    plan = stagePlan();
    writeJson(plan_path, plan);
    mapping["records"][0]["value_sha256"] = std::string(64, '0');
    writeJson(mapping_path, mapping);
    EXPECT_THROW((void)themis::vector_migration::stage(
                     {source_path_, inventory_path, mapping_path,
                      plan_path, destination}),
                 std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(destination));
}

} // namespace
