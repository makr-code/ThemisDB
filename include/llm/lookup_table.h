#pragma once

/**
 * @file lookup_table.h
 * @brief Immutable, versioned lookup tables for bounded RAM/SSD proposals.
 */

#include "llm/lookup_decoder.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace themis {
namespace llm {

/**
 * One exact token-sequence proposal. Proposals are not accepted output; the
 * target backend must verify them before any token is committed.
 */
struct LookupTableEntry {
    std::vector<int> ngram;
    std::vector<int> continuation;
};

struct LookupTableMetadata {
    uint32_t format_version = 1;
    uint64_t entry_count = 0;
    uint64_t file_bytes = 0;
    std::string tenant_digest;
    std::string model_digest;
    std::string tokenizer_digest;
    std::string table_digest;
};

enum class LookupTableStatus {
    OK,
    MISS,
    CAPABILITY_UNAVAILABLE,
    IO_ERROR,
    CORRUPT,
    BOUNDS_EXCEEDED
};

struct LookupTableProbe {
    LookupTableStatus status = LookupTableStatus::MISS;
    std::vector<int> proposed_token_ids;
    size_t proposal_bytes = 0;
    size_t ssd_io_bytes = 0;
    size_t ssd_io_operations = 0;
    std::string table_digest;
    std::string error;

    [[nodiscard]] bool hit() const noexcept {
        return status == LookupTableStatus::OK &&
               !proposed_token_ids.empty();
    }
    [[nodiscard]] bool requiresVerification() const noexcept {
        return hit();
    }
};

/**
 * A read-only mmap over an immutable v1 lookup-table file.
 *
 * Opening performs identity, schema, bounds and whole-file digest validation.
 * No C++ map or duplicate token table is materialized. Lookup reads records
 * directly from the mapped bytes and accounts the bytes actually inspected.
 */
class LookupTable {
public:
    struct Limits {
        uint64_t max_file_bytes = 1024ULL * 1024 * 1024;
        uint64_t max_entries = 4 * 1024 * 1024;
        size_t max_ngram_tokens = 64;
        size_t max_continuation_tokens = 4096;
    };

    LookupTable();
    ~LookupTable();
    LookupTable(LookupTable&&) noexcept;
    LookupTable& operator=(LookupTable&&) noexcept;
    LookupTable(const LookupTable&) = delete;
    LookupTable& operator=(const LookupTable&) = delete;

    /**
     * Open and fully validate a table for the exact scope. Corrupt, oversized,
     * mismatched or unreadable files return a status and never a usable map.
     */
    static std::pair<LookupTableStatus, std::unique_ptr<LookupTable>>
    open(const std::filesystem::path& path,
         const LookupScope& scope,
         const Limits& limits = {1024ULL * 1024 * 1024, 4 * 1024 * 1024, 64, 4096});

    /**
     * Serialize, fsync and atomically replace path. The staged file is never
     * published unless every record, bound and digest validates first.
     */
    static LookupTableStatus persist(
        const std::filesystem::path& path,
        const LookupScope& scope,
        const std::vector<LookupTableEntry>& entries,
        const Limits& limits = {1024ULL * 1024 * 1024, 4 * 1024 * 1024, 64, 4096});

    [[nodiscard]] LookupTableProbe probe(
        const LookupScope& scope,
        const std::vector<int>& context_tokens,
        size_t max_draft = 0) const;

    [[nodiscard]] const LookupTableMetadata& metadata() const noexcept;
    [[nodiscard]] const std::filesystem::path& path() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    LookupTable(std::unique_ptr<Impl> impl);
};

} // namespace llm
} // namespace themis
