/**
 * @file test_lookup_decoder.cpp
 * @brief Batch C.1 qualified in-memory prompt-lookup contract tests.
 */

#include "llm/lookup_decoder.h"

#include <gtest/gtest.h>

#include <thread>
#include <unordered_map>
#include <vector>

using themis::llm::LookupDecoder;
using themis::llm::LookupScope;

namespace {

LookupDecoder::Config config() {
    LookupDecoder::Config value;
    value.ngram_min = 2;
    value.ngram_max = 4;
    value.max_draft_tokens = 4;
    value.max_index_entries = 64;
    value.max_index_bytes = 64 * 1024;
    return value;
}

LookupScope scope(std::string tenant = "tenant-a",
                  std::string model = "model-a",
                  std::string tokenizer = "tokenizer-a") {
    return {std::move(tenant), std::move(model), std::move(tokenizer)};
}

TEST(LookupDecoderContract, InvalidBoundsAreRejected) {
    auto invalid = config();
    invalid.max_index_entries = 0;
    EXPECT_THROW(LookupDecoder{invalid}, std::invalid_argument);

    invalid = config();
    invalid.max_index_bytes = 0;
    EXPECT_THROW(LookupDecoder{invalid}, std::invalid_argument);

    invalid = config();
    invalid.max_draft_tokens = 0;
    EXPECT_THROW(LookupDecoder{invalid}, std::invalid_argument);
}

TEST(LookupDecoderContract, InvalidQualificationFailsClosed) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(LookupScope{"", "model", "tokenizer"},
                            {1, 2, 3, 4});

    const auto result =
        decoder.probe(LookupScope{"", "model", "tokenizer"}, {1, 2});
    EXPECT_EQ(result.outcome,
              LookupDecoder::ProbeOutcome::CAPABILITY_UNAVAILABLE);
    EXPECT_TRUE(result.proposed_token_ids.empty());
    EXPECT_EQ(decoder.getStats().index_entries, 0u);
}

TEST(LookupDecoderContract, HitIsAnExactTokenProposalRequiringVerification) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope(), {10, 20, 30, 40, 50});

    const auto result = decoder.probe(scope(), {99, 10, 20});
    ASSERT_EQ(result.outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
    EXPECT_TRUE(result.requiresVerification());
    EXPECT_EQ(result.proposed_token_ids, (std::vector<int>{30, 40, 50}));
    EXPECT_EQ(result.proposal_count, 3u);
    EXPECT_EQ(result.proposal_bytes, 3u * sizeof(int));
    EXPECT_EQ(result.accepted_tokens, 0u);
    EXPECT_EQ(result.rejected_tokens, 0u);
    EXPECT_EQ(result.net_yield_tokens, 0);
}

TEST(LookupDecoderContract, ProposalCountIsCappedByRequestAndConfiguration) {
    auto cfg = config();
    cfg.max_draft_tokens = 3;
    LookupDecoder decoder{cfg};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4, 5, 6, 7});

    EXPECT_EQ(decoder.probe(scope(), {1, 2}, 2).proposal_count, 2u);
    EXPECT_EQ(decoder.probe(scope(), {1, 2}, 99).proposal_count, 3u);
}

TEST(LookupDecoderContract, LookupIsTenantIsolated) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope("tenant-a"), {1, 2, 30, 40});

    EXPECT_EQ(decoder.probe(scope("tenant-a"), {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
    EXPECT_EQ(decoder.probe(scope("tenant-b"), {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::MISS);
}

TEST(LookupDecoderContract, LookupIsModelAndTokenizerIsolated) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope("tenant-a", "model-a", "tokenizer-a"),
                            {1, 2, 30});

    EXPECT_EQ(
        decoder.probe(scope("tenant-a", "model-b", "tokenizer-a"), {1, 2})
            .outcome,
        LookupDecoder::ProbeOutcome::MISS);
    EXPECT_EQ(
        decoder.probe(scope("tenant-a", "model-a", "tokenizer-b"), {1, 2})
            .outcome,
        LookupDecoder::ProbeOutcome::MISS);
}

TEST(LookupDecoderContract, QualifiedBuildReplacementDoesNotEraseOtherScopes) {
    LookupDecoder decoder{config()};
    const auto a = scope("tenant-a");
    const auto b = scope("tenant-b");
    decoder.buildFromPrompt(a, {1, 2, 3, 4});
    decoder.buildFromPrompt(b, {1, 2, 8, 9});

    decoder.buildFromPrompt(a, {10, 11, 12});

    EXPECT_EQ(decoder.probe(a, {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::MISS);
    EXPECT_EQ(decoder.probe(b, {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
}

TEST(LookupDecoderContract, RepeatedReplacementKeepsQueueMemoryBounded) {
    auto cfg = config();
    cfg.ngram_min = 2;
    cfg.ngram_max = 2;
    cfg.max_index_entries = 4;
    LookupDecoder decoder{cfg};
    for (int i = 0; i < 1000; ++i) {
        std::unordered_map<std::vector<int>, std::vector<int>,
                           LookupDecoder::VectorHash> table;
        table[{1, 2}] = {i};
        decoder.loadStaticNgrams(scope(), table);
    }

    const auto stats = decoder.getStats();
    EXPECT_EQ(stats.index_entries, 1u);
    EXPECT_EQ(decoder.probe(scope(), {1, 2}).proposed_token_ids,
              (std::vector<int>{999}));
}

TEST(LookupDecoderContract, UpdateAndStaticLoadUseQualification) {
    LookupDecoder decoder{config()};
    const auto selected = scope();
    decoder.updateFromTokens(selected, {5, 6, 7, 8});

    std::unordered_map<std::vector<int>, std::vector<int>,
                       LookupDecoder::VectorHash> table;
    table[{20, 21}] = {22, 23};
    decoder.loadStaticNgrams(selected, table);

    EXPECT_EQ(decoder.probe(selected, {5, 6}).proposed_token_ids,
              (std::vector<int>{7, 8}));
    EXPECT_EQ(decoder.probe(selected, {20, 21}).proposed_token_ids,
              (std::vector<int>{22, 23}));
}

TEST(LookupDecoderContract, EntryBudgetIsHardBounded) {
    auto cfg = config();
    cfg.ngram_min = 1;
    cfg.ngram_max = 1;
    cfg.max_index_entries = 2;
    LookupDecoder decoder{cfg};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4, 5});

    const auto stats = decoder.getStats();
    EXPECT_LE(stats.index_entries, cfg.max_index_entries);
    EXPECT_LE(stats.index_bytes, cfg.max_index_bytes);
}

TEST(LookupDecoderContract, ByteBudgetIsHardBounded) {
    auto cfg = config();
    cfg.ngram_min = 1;
    cfg.ngram_max = 1;
    cfg.max_index_bytes =
        scope().tenant_id.size() + scope().model_id.size() +
        scope().tokenizer_id.size() + 2 * sizeof(int);
    cfg.max_index_entries = 100;
    LookupDecoder decoder{cfg};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4, 5});

    const auto stats = decoder.getStats();
    EXPECT_EQ(stats.index_entries, 1u);
    EXPECT_LE(stats.index_bytes, cfg.max_index_bytes);
    EXPECT_EQ(decoder.probe(scope(), {4}).outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
}

TEST(LookupDecoderContract, LongestExactTokenSuffixWins) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4, 5});

    const auto result = decoder.probe(scope(), {90, 1, 2, 3});
    ASSERT_EQ(result.outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
    EXPECT_EQ(result.proposed_token_ids, (std::vector<int>{4, 5}));
}

TEST(LookupDecoderContract, TelemetryDistinguishesHitsAndVerificationState) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4});
    (void)decoder.probe(scope(), {1, 2});
    (void)decoder.probe(scope(), {7, 8});

    const auto stats = decoder.getStats();
    EXPECT_EQ(stats.total_probe_calls, 2u);
    EXPECT_EQ(stats.total_hits, 1u);
    EXPECT_EQ(stats.total_draft_tokens_proposed, 2u);
    EXPECT_EQ(stats.total_proposal_bytes, 2u * sizeof(int));
    EXPECT_EQ(stats.total_accepted_tokens, 0u);
    EXPECT_EQ(stats.total_rejected_tokens, 0u);
    EXPECT_EQ(stats.net_yield_tokens(), 0);
    EXPECT_DOUBLE_EQ(stats.hit_rate(), 0.5);
}

TEST(LookupDecoderContract, ClearIsScoped) {
    LookupDecoder decoder{config()};
    const auto a = scope("tenant-a");
    const auto b = scope("tenant-b");
    decoder.buildFromPrompt(a, {1, 2, 3});
    decoder.buildFromPrompt(b, {1, 2, 4});

    decoder.clear(a);
    EXPECT_EQ(decoder.probe(a, {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::MISS);
    EXPECT_EQ(decoder.probe(b, {1, 2}).outcome,
              LookupDecoder::ProbeOutcome::VERIFICATION_REQUIRED);
}

TEST(LookupDecoderContract, ConcurrentQualifiedAccessIsSerialized) {
    LookupDecoder decoder{config()};
    decoder.buildFromPrompt(scope(), {1, 2, 3, 4, 5});

    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back([&decoder, i] {
            for (int n = 0; n < 50; ++n) {
                (void)decoder.probe(scope(), {1, 2});
                decoder.updateFromTokens(scope(), {i + 10, i + 20, i + 30});
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_LE(decoder.getStats().index_entries, config().max_index_entries);
    EXPECT_LE(decoder.getStats().index_bytes, config().max_index_bytes);
}

} // namespace
