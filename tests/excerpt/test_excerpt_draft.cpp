// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/excerpt_draft.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

namespace {
using nlohmann::json;
using namespace themis::excerpt;

json validDraft() {
    return {
        {"schema_version", 1}, {"excerpt_id", "excerpt-1"}, {"revision", 2},
        {"knowledge_entity_ref", {{"tenant_id", "tenant-1"}, {"knowledge_entity_id", "entity-1"}}},
        {"question", "What did the source say?"}, {"state", "draft"},
        {"entries", json::array({
            {{"kind", "quotation"}, {"text", "Original words"}, {"source", {
                {"source_id", "source-1"}, {"revision_id", "revision-1"},
                {"scheme", "page"}, {"value", "p. 7"}
            }}},
            {{"kind", "paraphrase"}, {"text", "Summary"}, {"source", {
                {"source_id", "source-1"}, {"revision_id", "revision-2"},
                {"scheme", "page"}, {"value", "p. 8"}
            }}}
        })},
        {"annotations", json::array({{{"entry_index", 1}, {"text", "Question this"}}})}
    };
}

TEST(ExcerptDraftContract, RoundTripsSeparateStatementsAndAnnotations) {
    const auto source = validDraft();
    const auto decoded = decodeExcerptDraft(source.dump());
    ASSERT_TRUE(decoded);
    ASSERT_EQ(decoded->entries.size(), 2);
    EXPECT_EQ(decoded->entries[0].kind, ExcerptEntryKind::Quotation);
    EXPECT_EQ(decoded->entries[1].kind, ExcerptEntryKind::Paraphrase);
    EXPECT_EQ(decoded->entries[1].source.revision_id, "revision-2");
    ASSERT_EQ(decoded->annotations.size(), 1);
    EXPECT_EQ(decoded->annotations[0].entry_index, 1);
    const auto encoded = encodeExcerptDraft(*decoded);
    ASSERT_TRUE(encoded);
    EXPECT_EQ(json::parse(*encoded), source);
}

TEST(ExcerptDraftContract, RejectsUnattributedOrPublishedEvidence) {
    auto doc = validDraft();
    doc["entries"][0]["source"].erase("revision_id");
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["entries"][0]["source"]["value"] = " ";
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["entries"][0]["kind"] = "comment";
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["state"] = "published";
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["entries"][0]["source"]["grants"] = json::array();
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["knowledge_entity_ref"]["tenant_id"] = "";
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["schema_version"] = 2;
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
}

TEST(ExcerptDraftContract, RejectsInvalidAnnotationIndicesAndCollections) {
    auto doc = validDraft();
    doc["annotations"][0]["entry_index"] = 2;
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc["annotations"][0]["entry_index"] = -1;
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["entries"] = json::array();
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["entries"] = json::array();
    for (int i = 0; i < 65; ++i) {
        doc["entries"].push_back(validDraft()["entries"][0]);
    }
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["annotations"] = json::array();
    for (int i = 0; i < 65; ++i) {
        doc["annotations"].push_back({{"entry_index", 0}, {"text", "note"}});
    }
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
    doc = validDraft();
    doc["annotations"] = json::array();
    EXPECT_TRUE(decodeExcerptDraft(doc.dump()));
}

TEST(ExcerptDraftContract, RejectsMalformedDuplicateAndOversizedInputs) {
    EXPECT_FALSE(decodeExcerptDraft("{"));
    EXPECT_FALSE(decodeExcerptDraft(std::string(65537, 'x')));
    auto input = validDraft().dump();
    input.insert(1, R"("revision":1,)");
    EXPECT_FALSE(decodeExcerptDraft(input));
    input = validDraft().dump();
    const auto position = input.find(R"("source_id":"source-1")");
    ASSERT_NE(position, std::string::npos);
    input.insert(position, R"("source_id":"source-1",)");
    EXPECT_FALSE(decodeExcerptDraft(input));
    EXPECT_FALSE(decodeExcerptDraft(std::string(40, '[') + "0" + std::string(40, ']')));
    EXPECT_FALSE(decodeExcerptDraft(std::string("{\"x\":\"") + '\xff' + "\"}"));
    auto doc = validDraft();
    doc["entries"][0]["text"] = std::string(8193, 'a');
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));
}

TEST(ExcerptDraftContract, EncodingRevalidatesMutableValues) {
    EXPECT_FALSE(encodeExcerptDraft(ExcerptDraft{}));
    auto decoded = decodeExcerptDraft(validDraft().dump());
    ASSERT_TRUE(decoded);
    decoded->annotations[0].entry_index = 2;
    EXPECT_FALSE(encodeExcerptDraft(*decoded));
    decoded->annotations[0].entry_index = 0;
    decoded->entries[0].kind = static_cast<ExcerptEntryKind>(-1);
    EXPECT_FALSE(encodeExcerptDraft(*decoded));
    decoded->entries[0].kind = ExcerptEntryKind::Quotation;
    decoded->entries[0].text = std::string(1, '\xff');
    const auto invalid = encodeExcerptDraft(*decoded);
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code(), KnowledgeEntityErrorCode::InvalidArgument);
    EXPECT_FALSE(invalid.error().message().empty());
}

TEST(ExcerptDraftContract, EnforcesExactCollectionAndEncodedSizeLimits) {
    auto doc = validDraft();
    const auto entry = doc["entries"][0];
    doc["entries"] = json::array();
    doc["annotations"] = json::array();
    for (int i = 0; i < 64; ++i) {
        doc["entries"].push_back(entry);
        doc["annotations"].push_back({{"entry_index", i}, {"text", "note"}});
    }
    doc["excerpt_id"] = std::string(256, 'x');
    ASSERT_TRUE(decodeExcerptDraft(doc.dump()));
    doc["excerpt_id"] = std::string(257, 'x');
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));

    doc = validDraft();
    doc["entries"][0]["text"] = std::string(8192, 'x');
    ASSERT_TRUE(decodeExcerptDraft(doc.dump()));
    doc["entries"][0]["source"]["value"] = std::string(4097, 'x');
    EXPECT_FALSE(decodeExcerptDraft(doc.dump()));

    doc = validDraft();
    auto decoded = decodeExcerptDraft(doc.dump());
    ASSERT_TRUE(decoded);
    const auto entry_value = decoded->entries[0];
    decoded->entries.assign(9, entry_value);
    for (auto& item : decoded->entries) {
        item.text = std::string(8192, 'x');
    }
    EXPECT_FALSE(encodeExcerptDraft(*decoded));
}
} // namespace
