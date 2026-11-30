// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/synthesis_draft.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

namespace {
using nlohmann::json;
using namespace themis::excerpt;

json validSynthesis() {
    return {
        {"schema_version", 1}, {"synthesis_id", "synthesis-1"},
        {"knowledge_entity_ref", {{"tenant_id", "tenant-1"}, {"knowledge_entity_id", "entity-1"}}},
        {"revision", 2}, {"state", "draft"},
        {"claims", json::array({
            {{"text", "A claim"},
             {"supporting_excerpts", json::array({{{"excerpt_id", "excerpt-1"}, {"revision", 2}}})},
             {"counterevidence", json::array({{{"excerpt_id", "excerpt-2"}, {"revision", 3}}})}}
        })},
        {"unresolved_questions", json::array({{{"text", "What remains unknown?"}}})}
    };
}

ExcerptDraft excerpt(std::string id, std::uint64_t revision) {
    return {1, std::move(id), {"tenant-1", "entity-1"}, revision, "Question",
            {{ExcerptEntryKind::Quotation, "Text",
              {"source-1", "source-revision-1", "page", "p.1"}}}, {}};
}

TEST(SynthesisDraftContract, RoundTripsSeparateSupportingAndCounterevidence) {
    const auto source = validSynthesis();
    const auto draft = decodeSynthesisDraft(source.dump());
    ASSERT_TRUE(draft);
    ASSERT_EQ(draft->claims.size(), 1);
    ASSERT_EQ(draft->claims[0].supporting_excerpts.size(), 1);
    EXPECT_EQ(draft->claims[0].supporting_excerpts[0].revision, 2);
    ASSERT_EQ(draft->claims[0].counterevidence.size(), 1);
    EXPECT_EQ(draft->claims[0].counterevidence[0].excerpt_id, "excerpt-2");
    ASSERT_EQ(draft->unresolved_questions.size(), 1);
    const auto encoded = encodeSynthesisDraft(*draft);
    ASSERT_TRUE(encoded);
    EXPECT_EQ(json::parse(*encoded), source);
}

TEST(SynthesisDraftContract, RejectsUnsupportedOrUnscopedClaims) {
    auto doc = validSynthesis();
    doc["claims"][0]["supporting_excerpts"] = json::array();
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["claims"][0]["supporting_excerpts"][0]["revision"] = 0;
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["claims"][0]["counterevidence"][0]["tenant_id"] = "other-tenant";
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["knowledge_entity_ref"]["tenant_id"] = "";
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["state"] = "published";
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["schema_version"] = 2;
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["claims"][0]["supporting_excerpts"][0]["synthesis_id"] = "synthesis-2";
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
}

TEST(SynthesisDraftContract, RejectsMalformedDuplicateAndSensitiveInputs) {
    EXPECT_FALSE(decodeSynthesisDraft("{"));
    EXPECT_FALSE(decodeSynthesisDraft(std::string(65537, 'x')));
    auto input = validSynthesis().dump();
    input.insert(1, R"("revision":1,)");
    EXPECT_FALSE(decodeSynthesisDraft(input));
    input = validSynthesis().dump();
    const auto position = input.find(R"("excerpt_id":"excerpt-1")");
    ASSERT_NE(position, std::string::npos);
    input.insert(position, R"("excerpt_id":"excerpt-1",)");
    EXPECT_FALSE(decodeSynthesisDraft(input));
    EXPECT_FALSE(decodeSynthesisDraft(std::string(40, '[') + "0" + std::string(40, ']')));
    auto doc = validSynthesis();
    doc["claims"][0]["text"] = "private content";
    doc["claims"][0]["supporting_excerpts"] = nullptr;
    const auto failure = decodeSynthesisDraft(doc.dump());
    ASSERT_FALSE(failure);
    EXPECT_EQ(failure.error().context().find("private content"), std::string::npos);
}

TEST(SynthesisDraftContract, EnforcesLimitsAndRevalidatesMutableValues) {
    auto doc = validSynthesis();
    const auto claim = doc["claims"][0];
    doc["claims"] = json::array();
    doc["unresolved_questions"] = json::array();
    for (int i = 0; i < 64; ++i) {
        doc["claims"].push_back(claim);
        doc["unresolved_questions"].push_back({{"text", "question"}});
    }
    ASSERT_TRUE(decodeSynthesisDraft(doc.dump()));
    doc["claims"].push_back(claim);
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["claims"][0]["supporting_excerpts"] = json::array();
    doc["claims"][0]["counterevidence"] = json::array();
    for (int i = 0; i < 64; ++i) {
        doc["claims"][0]["supporting_excerpts"].push_back({{"excerpt_id", "a"}, {"revision", 1}});
        doc["claims"][0]["counterevidence"].push_back({{"excerpt_id", "b"}, {"revision", 1}});
    }
    ASSERT_TRUE(decodeSynthesisDraft(doc.dump()));
    doc["claims"][0]["supporting_excerpts"].push_back({{"excerpt_id", "a"}, {"revision", 1}});
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc["claims"][0]["supporting_excerpts"].erase(64);
    doc["claims"][0]["counterevidence"].push_back({{"excerpt_id", "b"}, {"revision", 1}});
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["unresolved_questions"] = json::array();
    for (int i = 0; i < 65; ++i) {
        doc["unresolved_questions"].push_back({{"text", "question"}});
    }
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));
    doc = validSynthesis();
    doc["claims"][0]["text"] = std::string(4096, 'x');
    ASSERT_TRUE(decodeSynthesisDraft(doc.dump()));
    doc["claims"][0]["text"] = std::string(4097, 'x');
    EXPECT_FALSE(decodeSynthesisDraft(doc.dump()));

    auto draft = decodeSynthesisDraft(validSynthesis().dump());
    ASSERT_TRUE(draft);
    draft->claims[0].supporting_excerpts[0].revision = 0;
    EXPECT_FALSE(encodeSynthesisDraft(*draft));
    draft->claims[0].supporting_excerpts[0].revision = 1;
    draft->claims[0].text = std::string(1, '\xff');
    EXPECT_FALSE(encodeSynthesisDraft(*draft));
    draft->claims[0].text = std::string(4096, 'x');
    const auto example = draft->claims[0];
    draft->claims.assign(17, example);
    EXPECT_FALSE(encodeSynthesisDraft(*draft));
}

TEST(SynthesisDraftReferences, RequiresExactSupportingAndOpposingRevisions) {
    const auto synthesis = decodeSynthesisDraft(validSynthesis().dump());
    ASSERT_TRUE(synthesis);
    std::vector<ExcerptDraft> candidates{excerpt("excerpt-1", 2), excerpt("excerpt-2", 3)};
    EXPECT_TRUE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates[1].revision = 4;
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates.push_back(excerpt("excerpt-2", 3));
    EXPECT_TRUE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates.erase(candidates.begin());
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
}

TEST(SynthesisDraftReferences, RejectsCrossEntityDuplicateAndInvalidCandidates) {
    const auto synthesis = decodeSynthesisDraft(validSynthesis().dump());
    ASSERT_TRUE(synthesis);
    std::vector<ExcerptDraft> candidates{excerpt("excerpt-1", 2), excerpt("excerpt-2", 3)};
    candidates[1].knowledge_entity_ref.tenant_id = "other-tenant";
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates[1].knowledge_entity_ref.tenant_id = "tenant-1";
    candidates[1].knowledge_entity_ref.knowledge_entity_id = "other-entity";
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates[1].knowledge_entity_ref.knowledge_entity_id = "entity-1";
    candidates.push_back(candidates[0]);
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates.pop_back();
    candidates[1].entries[0].source.value.clear();
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
    candidates[1].entries[0].source.value = "p. 1";
    auto invalid_synthesis = *synthesis;
    invalid_synthesis.claims[0].text = std::string(1, '\xff');
    EXPECT_FALSE(checkSynthesisDraftReferences(invalid_synthesis, candidates));
}

TEST(SynthesisDraftReferences, ReportsFailureWithoutLeakingIdentifiers) {
    auto source = validSynthesis();
    source["claims"][0]["supporting_excerpts"][0]["excerpt_id"] = "private-id";
    const auto synthesis = decodeSynthesisDraft(source.dump());
    ASSERT_TRUE(synthesis);
    const std::vector<ExcerptDraft> candidates{excerpt("excerpt-2", 3)};
    const auto result = checkSynthesisDraftReferences(*synthesis, candidates);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), KnowledgeEntityErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message().find("private-id"), std::string::npos);
}

TEST(SynthesisDraftReferences, EnforcesCandidateCountAndEncodedSizeBudget) {
    auto synthesis = decodeSynthesisDraft(validSynthesis().dump());
    ASSERT_TRUE(synthesis);
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, std::vector<ExcerptDraft>(8193)));

    synthesis->claims[0].supporting_excerpts = {{"candidate-0", 2}};
    synthesis->claims[0].counterevidence.clear();
    std::vector<ExcerptDraft> maximum_count;
    maximum_count.reserve(8192);
    for (int i = 0; i < 8192; ++i) {
        maximum_count.push_back(excerpt("candidate-" + std::to_string(i), 2));
    }
    EXPECT_TRUE(checkSynthesisDraftReferences(*synthesis, maximum_count));

    synthesis->claims[0].supporting_excerpts = {{"id-000", 2}};
    auto item = excerpt("id-000", 2);
    const auto entry = item.entries[0];
    item.entries.assign(8, entry);
    for (std::size_t i = 0; i < 7; ++i) {
        item.entries[i].text.assign(8192, 'x');
    }
    const auto initial = encodeExcerptDraft(item);
    ASSERT_TRUE(initial);
    ASSERT_LT(initial->size(), 65536);
    item.entries.back().text.append(65536 - initial->size(), 'x');
    const auto full = encodeExcerptDraft(item);
    ASSERT_TRUE(full);
    ASSERT_EQ(full->size(), 65536);

    std::vector<ExcerptDraft> candidates;
    candidates.reserve(129);
    for (int i = 0; i < 129; ++i) {
        item.excerpt_id = "id-" + std::to_string(1000 + i).substr(1);
        candidates.push_back(item);
    }
    EXPECT_TRUE(checkSynthesisDraftReferences(*synthesis,
        std::span<const ExcerptDraft>(candidates.data(), 128)));
    EXPECT_FALSE(checkSynthesisDraftReferences(*synthesis, candidates));
}
} // namespace
