/**
 * @file test_lookup_table_persistence.cpp
 * @brief Immutable RAM/SSD lookup-table persistence contract tests.
 */

#include "llm/lookup_decoder.h"
#include "llm/lookup_table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using themis::llm::LookupDecoder;
using themis::llm::LookupScope;
using themis::llm::LookupTable;
using themis::llm::LookupTableEntry;
using themis::llm::LookupTableStatus;

class ScratchTable final {
public:
    ScratchTable() {
        path_ = fs::temp_directory_path() /
            ("themis-lookup-table-" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
    }
    ~ScratchTable() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    fs::path file(std::string name = "table.bin") const {
        return path_ / name;
    }
private:
    fs::path path_;
};

LookupScope selectedScope(
    std::string tenant = "tenant-a",
    std::string model = "0123456789abcdef-model",
    std::string tokenizer = "fedcba9876543210-tokenizer") {
    return {std::move(tenant), std::move(model), std::move(tokenizer)};
}

std::vector<LookupTableEntry> entries() {
    return {
        {{10, 20}, {30, 40, 50}},
        {{7}, {8}},
        {{10, 20, 30}, {99}}
    };
}

TEST(LookupTablePersistence, VersionedMmapRoundTripAndExactProposal) {
    ScratchTable scratch;
    ASSERT_EQ(LookupTable::persist(
                  scratch.file(), selectedScope(), entries()),
              LookupTableStatus::OK);
    auto opened = LookupTable::open(scratch.file(), selectedScope());
    ASSERT_EQ(opened.first, LookupTableStatus::OK);
    ASSERT_NE(opened.second, nullptr);
    EXPECT_EQ(opened.second->metadata().format_version, 1u);
    EXPECT_EQ(opened.second->metadata().entry_count, 3u);
    EXPECT_FALSE(opened.second->metadata().table_digest.empty());
    const auto proposal = opened.second->probe(
        selectedScope(), {1, 10, 20, 30}, 10);
    EXPECT_TRUE(proposal.requiresVerification());
    EXPECT_EQ(proposal.proposed_token_ids, (std::vector<int>{99}));
    EXPECT_EQ(proposal.ssd_io_operations, 1u);
    EXPECT_GT(proposal.ssd_io_bytes, proposal.proposal_bytes);
    EXPECT_EQ(proposal.table_digest,
              opened.second->metadata().table_digest);
}

TEST(LookupTablePersistence, ScopeIdentityIsFailClosed) {
    ScratchTable scratch;
    ASSERT_EQ(LookupTable::persist(
                  scratch.file(), selectedScope(), entries()),
              LookupTableStatus::OK);
    for (const auto& mismatch : {
             selectedScope("tenant-b"),
             selectedScope("tenant-a", "different-model"),
             selectedScope("tenant-a", "0123456789abcdef-model",
                           "different-tokenizer")}) {
        EXPECT_EQ(LookupTable::open(scratch.file(), mismatch).first,
                  LookupTableStatus::CAPABILITY_UNAVAILABLE);
    }
}

TEST(LookupTablePersistence, CorruptionAndBoundsAreRejected) {
    ScratchTable scratch;
    ASSERT_EQ(LookupTable::persist(
                  scratch.file(), selectedScope(), entries()),
              LookupTableStatus::OK);
    auto bytes = std::filesystem::file_size(scratch.file());
    {
        std::fstream file(scratch.file(), std::ios::in |
                                               std::ios::out |
                                               std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file.seekp(static_cast<std::streamoff>(bytes - 1));
        char original = 0;
        file.seekg(static_cast<std::streamoff>(bytes - 1));
        file.read(&original, 1);
        file.clear();
        file.seekp(static_cast<std::streamoff>(bytes - 1));
        const char value = static_cast<char>(original ^ 0x5a);
        file.write(&value, 1);
    }
    EXPECT_EQ(LookupTable::open(scratch.file(), selectedScope()).first,
              LookupTableStatus::CORRUPT);

    LookupTable::Limits limits;
    limits.max_file_bytes =
        static_cast<uint64_t>(std::filesystem::file_size(scratch.file())) - 1;
    EXPECT_EQ(LookupTable::open(
                  scratch.file(), selectedScope(), limits).first,
              LookupTableStatus::BOUNDS_EXCEEDED);
}

TEST(LookupTablePersistence, FailedValidationNeverReplacesPublishedTable) {
    ScratchTable scratch;
    const auto path = scratch.file();
    ASSERT_EQ(LookupTable::persist(path, selectedScope(), entries()),
              LookupTableStatus::OK);
    const auto before = fs::file_size(path);
    LookupTable::Limits limits;
    limits.max_entries = 2;
    EXPECT_EQ(LookupTable::persist(
                  path, selectedScope(), entries(), limits),
              LookupTableStatus::BOUNDS_EXCEEDED);
    EXPECT_EQ(fs::file_size(path), before);
    EXPECT_EQ(LookupTable::open(path, selectedScope()).first,
              LookupTableStatus::OK);
}

TEST(LookupTablePersistence, DefaultLimitsMatchExplicitLimits) {
    ScratchTable scratch;
    const LookupTable::Limits limits;
    std::vector<LookupTableEntry> records{
        {std::vector<int>(limits.max_ngram_tokens + 1, 1), {2}}};
    EXPECT_EQ(LookupTable::persist(scratch.file(), selectedScope(), records),
              LookupTableStatus::BOUNDS_EXCEEDED);
    EXPECT_EQ(LookupTable::persist(scratch.file(), selectedScope(), records, limits),
              LookupTableStatus::BOUNDS_EXCEEDED);

    auto relaxed = limits;
    ++relaxed.max_ngram_tokens;
    ASSERT_EQ(LookupTable::persist(scratch.file(), selectedScope(), records, relaxed),
              LookupTableStatus::OK);
    EXPECT_EQ(LookupTable::open(scratch.file(), selectedScope()).first,
              LookupTableStatus::BOUNDS_EXCEEDED);
    EXPECT_EQ(LookupTable::open(scratch.file(), selectedScope(), limits).first,
              LookupTableStatus::BOUNDS_EXCEEDED);
    EXPECT_EQ(LookupTable::open(scratch.file(), selectedScope(), relaxed).first,
              LookupTableStatus::OK);
}

TEST(LookupTablePersistence, DecoderReportsSsdIoSeparatelyFromRamHits) {
    ScratchTable scratch;
    ASSERT_EQ(LookupTable::persist(
                  scratch.file(), selectedScope(), entries()),
              LookupTableStatus::OK);
    LookupDecoder::Config config;
    config.ngram_min = 1;
    config.ngram_max = 3;
    config.max_draft_tokens = 3;
    config.max_index_entries = 16;
    config.max_index_bytes = 64 * 1024;
    LookupDecoder decoder(config);
    ASSERT_TRUE(decoder.loadLookupTable(selectedScope(), scratch.file()));

    const auto ssd = decoder.probe(selectedScope(), {10, 20}, 2);
    EXPECT_TRUE(ssd.requiresVerification());
    EXPECT_TRUE(ssd.served_from_ssd);
    EXPECT_EQ(ssd.proposed_token_ids, (std::vector<int>{30, 40}));
    EXPECT_GT(ssd.ssd_io_bytes, 0u);
    EXPECT_EQ(ssd.ssd_io_operations, 1u);

    decoder.buildFromPrompt(selectedScope(), {100, 101, 102});
    const auto ram_after_ssd_miss =
        decoder.probe(selectedScope(), {100, 101}, 1);
    EXPECT_TRUE(ram_after_ssd_miss.requiresVerification());
    EXPECT_FALSE(ram_after_ssd_miss.served_from_ssd);
    EXPECT_GT(ram_after_ssd_miss.ssd_io_bytes, 0u);
    EXPECT_EQ(ram_after_ssd_miss.ssd_io_operations, 1u);

    decoder.clearLookupTable(selectedScope());
    decoder.buildFromPrompt(selectedScope(), {1, 2, 3, 4});
    const auto ram = decoder.probe(selectedScope(), {1, 2}, 2);
    EXPECT_TRUE(ram.requiresVerification());
    EXPECT_FALSE(ram.served_from_ssd);
    EXPECT_EQ(ram.ssd_io_bytes, 0u);
    EXPECT_EQ(ram.ssd_io_operations, 0u);
    const auto stats = decoder.getStats();
    EXPECT_EQ(stats.total_ssd_hits, 1u);
    EXPECT_EQ(stats.total_ram_hits, 2u);
    EXPECT_GT(stats.total_ssd_io_bytes, 0u);
}

} // namespace
