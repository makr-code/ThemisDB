#pragma once

/**
 * @file lookup_decoder.h
 * @brief Bounded, qualified in-memory prompt-lookup proposals.
 */

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis {
namespace llm {

class LookupTable;

/**
 * Prompt-lookup storage and lookup are valid only inside this exact identity.
 *
 * The model and tokenizer values are expected to be immutable digests or IDs.
 * Token integers have no meaning across tokenizer identities.
 */
struct LookupScope {
    std::string tenant_id;
    std::string model_id;
    std::string tokenizer_id;

    bool operator==(const LookupScope& other) const noexcept;
    [[nodiscard]] bool valid() const noexcept;
};

class LookupDecoder {
public:
    struct VectorHash {
        size_t operator()(const std::vector<int>& v) const noexcept;
    };

    struct Config {
        size_t ngram_min = 2;
        size_t ngram_max = 4;
        size_t max_draft_tokens = 8;
        size_t max_index_entries = 32768;
        size_t max_index_bytes = 4 * 1024 * 1024;
    };

    /**
     * A proposal is never a generation success. A hit remains verification-
     * required until BatchCCore supplies exact target verification.
     */
    enum class ProbeOutcome {
        MISS,
        VERIFICATION_REQUIRED,
        CAPABILITY_UNAVAILABLE
    };

    struct ProbeResult {
        ProbeOutcome outcome = ProbeOutcome::MISS;
        std::vector<int> proposed_token_ids;
        size_t probe_count = 0;
        size_t proposal_count = 0;
        size_t proposal_bytes = 0;
        size_t accepted_tokens = 0;
        size_t rejected_tokens = 0;
        int64_t net_yield_tokens = 0;
        bool served_from_ssd = false;
        bool storage_error = false;
        size_t ssd_io_bytes = 0;
        size_t ssd_io_operations = 0;
        std::string table_digest;
        std::string error;

        [[nodiscard]] bool requiresVerification() const noexcept {
            return outcome == ProbeOutcome::VERIFICATION_REQUIRED;
        }
    };

    struct Stats {
        size_t total_probe_calls = 0;
        size_t total_hits = 0;
        size_t total_draft_tokens_proposed = 0;
        size_t total_proposal_bytes = 0;
        size_t total_accepted_tokens = 0;
        size_t total_rejected_tokens = 0;
        size_t total_capability_unavailable = 0;
        size_t total_ram_hits = 0;
        size_t total_ssd_hits = 0;
        size_t total_ssd_io_operations = 0;
        size_t total_ssd_io_bytes = 0;
        size_t total_storage_errors = 0;
        size_t index_entries = 0;
        size_t index_bytes = 0;

        double hit_rate() const noexcept;
        int64_t net_yield_tokens() const noexcept;
    };

    LookupDecoder();
    explicit LookupDecoder(const Config& config);
    ~LookupDecoder();
    LookupDecoder(LookupDecoder&&) = delete;
    LookupDecoder& operator=(LookupDecoder&&) = delete;

    /**
     * Qualified construction and lookup. These are the only storage/lookup
     * APIs that may produce prompt-lookup proposals.
     */
    void buildFromPrompt(const LookupScope& scope,
                         const std::vector<int>& tokens);
    void updateFromTokens(const LookupScope& scope,
                          const std::vector<int>& new_tokens);
    void loadStaticNgrams(
        const LookupScope& scope,
        const std::unordered_map<std::vector<int>, std::vector<int>,
                                 VectorHash>& ngrams);
    void clear(const LookupScope& scope);
    /**
     * Validate and attach one immutable mmap table for an exact scope. A failed
     * open does not alter an existing attachment. SSD failures during probing
     * are returned as STORAGE/CAPABILITY errors and never fall back to RAM.
     */
    bool loadLookupTable(const LookupScope& scope,
                         const std::filesystem::path& path);
    void clearLookupTable(const LookupScope& scope);
    [[nodiscard]] ProbeResult probe(const LookupScope& scope,
                                    const std::vector<int>& context_tokens,
                                    size_t max_draft = 0) const;

    void clear();
    [[nodiscard]] Stats getStats() const;
    void resetStats();

private:
    struct QualifiedKey {
        LookupScope scope;
        std::vector<int> ngram;

        bool operator==(const QualifiedKey& other) const noexcept;
    };

    struct QualifiedKeyHash {
        size_t operator()(const QualifiedKey& key) const noexcept;
    };

    struct IndexEntry {
        std::vector<int> continuation;
        std::list<QualifiedKey>::iterator recency;
    };

    Config config_;
    using NGramMap = std::unordered_map<QualifiedKey, IndexEntry,
                                        QualifiedKeyHash>;
    NGramMap index_;
    std::list<QualifiedKey> insertion_order_;
    size_t index_bytes_ = 0;
    mutable std::mutex mutex_;
    mutable Stats stats_;
    struct ScopedLookupTable {
        LookupScope scope;
        std::unique_ptr<LookupTable> table;
    };
    std::vector<ScopedLookupTable> lookup_tables_;

    void insertEntry(QualifiedKey key, std::vector<int> continuation);
    void indexTokens(const LookupScope& scope,
                     const std::vector<int>& tokens);
    static size_t entryBytes(const QualifiedKey& key,
                             const std::vector<int>& continuation) noexcept;
    void eraseEntry(const QualifiedKey& key);
};

} // namespace llm
} // namespace themis
