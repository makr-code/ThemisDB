/**
 * @file lookup_decoder.cpp
 * @brief Bounded qualified in-memory prompt-lookup implementation.
 */

#include "llm/lookup_decoder.h"
#include "llm/lookup_table.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace themis {
namespace llm {
namespace {

size_t hashCombine(size_t seed, size_t value) noexcept {
    return seed ^ (value + 0x9e3779b9u + (seed << 6u) + (seed >> 2u));
}

size_t stringHash(const std::string& value) noexcept {
    return std::hash<std::string>{}(value);
}

} // namespace

bool LookupScope::operator==(const LookupScope& other) const noexcept {
    return tenant_id == other.tenant_id &&
           model_id == other.model_id &&
           tokenizer_id == other.tokenizer_id;
}

bool LookupScope::valid() const noexcept {
    return !tenant_id.empty() && !model_id.empty() && !tokenizer_id.empty();
}

size_t LookupDecoder::VectorHash::operator()(
    const std::vector<int>& values) const noexcept {
    size_t seed = values.size();
    for (const int value : values) {
        seed = hashCombine(seed, static_cast<size_t>(
            static_cast<unsigned int>(value)));
    }
    return seed;
}

size_t LookupDecoder::QualifiedKeyHash::operator()(
    const QualifiedKey& key) const noexcept {
    size_t seed = stringHash(key.scope.tenant_id);
    seed = hashCombine(seed, stringHash(key.scope.model_id));
    seed = hashCombine(seed, stringHash(key.scope.tokenizer_id));
    return hashCombine(seed, VectorHash{}(key.ngram));
}

bool LookupDecoder::QualifiedKey::operator==(
    const QualifiedKey& other) const noexcept {
    return scope == other.scope && ngram == other.ngram;
}

LookupDecoder::LookupDecoder() : config_{} {}

LookupDecoder::LookupDecoder(const Config& config) : config_(config) {
    if (config_.ngram_min == 0) {
        throw std::invalid_argument("LookupDecoder: ngram_min must be >= 1");
    }
    if (config_.ngram_max < config_.ngram_min) {
        throw std::invalid_argument(
            "LookupDecoder: ngram_max must be >= ngram_min");
    }
    if (config_.max_draft_tokens == 0) {
        throw std::invalid_argument(
            "LookupDecoder: max_draft_tokens must be >= 1");
    }
    if (config_.max_index_entries == 0) {
        throw std::invalid_argument(
            "LookupDecoder: max_index_entries must be >= 1");
    }
    if (config_.max_index_bytes == 0) {
        throw std::invalid_argument(
            "LookupDecoder: max_index_bytes must be >= 1");
    }
}

LookupDecoder::~LookupDecoder() = default;

double LookupDecoder::Stats::hit_rate() const noexcept {
    return total_probe_calls == 0
        ? 0.0
        : static_cast<double>(total_hits) / total_probe_calls;
}

int64_t LookupDecoder::Stats::net_yield_tokens() const noexcept {
    const auto accepted = total_accepted_tokens >
        static_cast<size_t>(std::numeric_limits<int64_t>::max())
        ? std::numeric_limits<int64_t>::max()
        : static_cast<int64_t>(total_accepted_tokens);
    const auto rejected = total_rejected_tokens >
        static_cast<size_t>(std::numeric_limits<int64_t>::max())
        ? std::numeric_limits<int64_t>::max()
        : static_cast<int64_t>(total_rejected_tokens);
    return accepted - rejected;
}

void LookupDecoder::buildFromPrompt(const LookupScope& scope,
                                    const std::vector<int>& tokens) {
    if (!scope.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = index_.begin(); it != index_.end();) {
        if (it->first.scope == scope) {
            index_bytes_ -= entryBytes(it->first, it->second.continuation);
            insertion_order_.erase(it->second.recency);
            it = index_.erase(it);
        } else {
            ++it;
        }
    }
    indexTokens(scope, tokens);
    stats_.index_entries = index_.size();
    stats_.index_bytes = index_bytes_;
}

void LookupDecoder::updateFromTokens(const LookupScope& scope,
                                     const std::vector<int>& new_tokens) {
    if (!scope.valid() || new_tokens.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    indexTokens(scope, new_tokens);
    stats_.index_entries = index_.size();
    stats_.index_bytes = index_bytes_;
}

void LookupDecoder::loadStaticNgrams(
    const LookupScope& scope,
    const std::unordered_map<std::vector<int>, std::vector<int>,
                             VectorHash>& ngrams) {
    if (!scope.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [ngram, continuation] : ngrams) {
        if (ngram.size() < config_.ngram_min ||
            ngram.size() > config_.ngram_max || continuation.empty()) {
            continue;
        }
        const auto proposal_end =
            continuation.begin() + static_cast<std::ptrdiff_t>(
                std::min(continuation.size(), config_.max_draft_tokens));
        insertEntry(QualifiedKey{scope, ngram},
                    std::vector<int>(continuation.begin(), proposal_end));
    }
    stats_.index_entries = index_.size();
    stats_.index_bytes = index_bytes_;
}

void LookupDecoder::clear(const LookupScope& scope) {
    if (!scope.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = index_.begin(); it != index_.end();) {
        if (it->first.scope == scope) {
            index_bytes_ -= entryBytes(it->first, it->second.continuation);
            insertion_order_.erase(it->second.recency);
            it = index_.erase(it);
        } else {
            ++it;
        }
    }
    stats_.index_entries = index_.size();
    stats_.index_bytes = index_bytes_;
}

bool LookupDecoder::loadLookupTable(
    const LookupScope& scope,
    const std::filesystem::path& path) {
    if (!scope.valid()) {
        return false;
    }
    LookupTable::Limits limits;
    limits.max_file_bytes = config_.max_index_bytes;
    limits.max_entries = config_.max_index_entries;
    limits.max_ngram_tokens = config_.ngram_max;
    limits.max_continuation_tokens = config_.max_draft_tokens;
    auto opened = LookupTable::open(path, scope, limits);
    if (opened.first != LookupTableStatus::OK || !opened.second) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = std::find_if(
        lookup_tables_.begin(), lookup_tables_.end(),
        [&scope](const ScopedLookupTable& table) {
            return table.scope == scope;
        });
    if (found == lookup_tables_.end()) {
        lookup_tables_.push_back({scope, std::move(opened.second)});
    } else {
        found->table = std::move(opened.second);
    }
    return true;
}

void LookupDecoder::clearLookupTable(const LookupScope& scope) {
    if (!scope.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    lookup_tables_.erase(
        std::remove_if(
            lookup_tables_.begin(), lookup_tables_.end(),
            [&scope](const ScopedLookupTable& table) {
                return table.scope == scope;
            }),
        lookup_tables_.end());
}

void LookupDecoder::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    index_.clear();
    insertion_order_.clear();
    index_bytes_ = 0;
    lookup_tables_.clear();
    stats_.index_entries = 0;
    stats_.index_bytes = 0;
}

LookupDecoder::ProbeResult LookupDecoder::probe(
    const LookupScope& scope,
    const std::vector<int>& context_tokens,
    size_t max_draft) const {
    ProbeResult result;
    result.probe_count = 1;

    std::lock_guard<std::mutex> lock(mutex_);
    ++stats_.total_probe_calls;
    if (!scope.valid()) {
        result.outcome = ProbeOutcome::CAPABILITY_UNAVAILABLE;
        ++stats_.total_capability_unavailable;
        return result;
    }

    if (max_draft == 0) {
        max_draft = config_.max_draft_tokens;
    }
    max_draft = std::min(max_draft, config_.max_draft_tokens);
    const auto table = std::find_if(
        lookup_tables_.begin(), lookup_tables_.end(),
        [&scope](const ScopedLookupTable& candidate) {
            return candidate.scope == scope;
        });
    if (table != lookup_tables_.end()) {
        const auto ssd = table->table->probe(
            scope, context_tokens, max_draft);
        result.served_from_ssd = true;
        result.ssd_io_bytes = ssd.ssd_io_bytes;
        result.ssd_io_operations = ssd.ssd_io_operations;
        result.table_digest = ssd.table_digest;
        stats_.total_ssd_io_operations += ssd.ssd_io_operations;
        stats_.total_ssd_io_bytes += ssd.ssd_io_bytes;
        if (ssd.status == LookupTableStatus::OK) {
            result.outcome = ProbeOutcome::VERIFICATION_REQUIRED;
            result.proposed_token_ids = ssd.proposed_token_ids;
            result.proposal_count = result.proposed_token_ids.size();
            result.proposal_bytes = ssd.proposal_bytes;
            ++stats_.total_hits;
            ++stats_.total_ssd_hits;
            stats_.total_draft_tokens_proposed += result.proposal_count;
            stats_.total_proposal_bytes += result.proposal_bytes;
            return result;
        }
        if (ssd.status != LookupTableStatus::MISS) {
            result.outcome = ProbeOutcome::CAPABILITY_UNAVAILABLE;
            result.storage_error = true;
            result.error = ssd.error;
            ++stats_.total_storage_errors;
            ++stats_.total_capability_unavailable;
            return result;
        }
        result.served_from_ssd = false;
    }
    if (context_tokens.empty() || index_.empty() || max_draft == 0) {
        return result;
    }

    for (size_t n = config_.ngram_max; n >= config_.ngram_min; --n) {
        if (context_tokens.size() < n) {
            continue;
        }
        QualifiedKey key{
            scope,
            std::vector<int>(
                context_tokens.end() - static_cast<std::ptrdiff_t>(n),
                context_tokens.end())};
        const auto found = index_.find(key);
        if (found == index_.end() || found->second.continuation.empty()) {
            continue;
        }

        const auto count =
            std::min(found->second.continuation.size(), max_draft);
        result.outcome = ProbeOutcome::VERIFICATION_REQUIRED;
        result.proposed_token_ids.assign(
            found->second.continuation.begin(),
            found->second.continuation.begin() +
                static_cast<std::ptrdiff_t>(count));
        result.proposal_count = result.proposed_token_ids.size();
        result.proposal_bytes = result.proposal_count * sizeof(int);

        ++stats_.total_hits;
        ++stats_.total_ram_hits;
        stats_.total_draft_tokens_proposed += result.proposal_count;
        stats_.total_proposal_bytes += result.proposal_bytes;
        return result;
    }

    return result;
}

LookupDecoder::Stats LookupDecoder::getStats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

void LookupDecoder::resetStats() {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto entries = stats_.index_entries;
    const auto bytes = stats_.index_bytes;
    stats_ = Stats{};
    stats_.index_entries = entries;
    stats_.index_bytes = bytes;
}

size_t LookupDecoder::entryBytes(
    const QualifiedKey& key,
    const std::vector<int>& continuation) noexcept {
    return key.scope.tenant_id.size() + key.scope.model_id.size() +
           key.scope.tokenizer_id.size() +
           (key.ngram.size() + continuation.size()) * sizeof(int);
}

void LookupDecoder::eraseEntry(const QualifiedKey& key) {
    const auto found = index_.find(key);
    if (found == index_.end()) {
        return;
    }
    index_bytes_ -= entryBytes(found->first, found->second.continuation);
    insertion_order_.erase(found->second.recency);
    index_.erase(found);
}

void LookupDecoder::insertEntry(QualifiedKey key,
                                std::vector<int> continuation) {
    if (continuation.empty()) {
        return;
    }
    continuation.resize(std::min(continuation.size(),
                                 config_.max_draft_tokens));
    const auto candidate_bytes = entryBytes(key, continuation);
    if (candidate_bytes > config_.max_index_bytes) {
        return;
    }

    eraseEntry(key);

    while (!insertion_order_.empty() &&
           (index_.size() + 1 > config_.max_index_entries ||
            index_bytes_ + candidate_bytes > config_.max_index_bytes)) {
        eraseEntry(insertion_order_.front());
    }
    if (index_.size() + 1 > config_.max_index_entries ||
        index_bytes_ + candidate_bytes > config_.max_index_bytes) {
        return;
    }

    insertion_order_.push_back(key);
    auto recency = std::prev(insertion_order_.end());
    if (!index_.emplace(key, IndexEntry{std::move(continuation), recency}).second) {
        insertion_order_.erase(recency);
        return;
    }
    index_bytes_ += candidate_bytes;
}

void LookupDecoder::indexTokens(const LookupScope& scope,
                                const std::vector<int>& tokens) {
    for (size_t n = config_.ngram_min; n <= config_.ngram_max; ++n) {
        if (tokens.size() <= n) {
            continue;
        }
        for (size_t start = 0; start + n < tokens.size(); ++start) {
            QualifiedKey key{
                scope,
                std::vector<int>(
                    tokens.begin() + static_cast<std::ptrdiff_t>(start),
                    tokens.begin() + static_cast<std::ptrdiff_t>(start + n))};
            const auto continuation_start = start + n;
            const auto continuation_end = std::min(
                continuation_start + config_.max_draft_tokens, tokens.size());
            insertEntry(
                std::move(key),
                std::vector<int>(
                    tokens.begin() +
                        static_cast<std::ptrdiff_t>(continuation_start),
                    tokens.begin() +
                        static_cast<std::ptrdiff_t>(continuation_end)));
        }
    }
}

} // namespace llm
} // namespace themis
