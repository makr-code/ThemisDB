// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/source_binding.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

namespace {
using nlohmann::json;
using namespace themis::excerpt;

json validSourceRevision() {
    return {
        {"schema_version", 1},
        {"source_id", "source-1"},
        {"source_revision_id", "revision-1"},
        {"content_digest_algorithm", "sha256"},
        {"content_digest", std::string(64, 'a')},
        {"origin_ref", "origin-1"},
        {"captured_at_ms", 1760000000000ULL},
        {"rights_record_ref", "rights-1"}
    };
}

json validEntitySourceBinding() {
    return {
        {"schema_version", 1},
        {"binding_id", "binding-1"},
        {"knowledge_entity_ref", {
            {"tenant_id", "tenant-1"},
            {"knowledge_entity_id", "entity-1"}
        }},
        {"binding_revision", 2},
        {"source_id", "source-1"},
        {"source_revision_id", "revision-1"},
        {"binding_policy_ref", "entity-policy-1"},
        {"state", "active"},
        {"created_at_ms", 1760000000000ULL}
    };
}

TEST(SourceRevisionContract, RoundTripsVersionedSourceIdentityAndRightsReference) {
    const auto source = validSourceRevision();
    const auto decoded = decodeSourceRevision(source.dump());
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->source_id, "source-1");
    EXPECT_EQ(decoded->source_revision_id, "revision-1");
    EXPECT_EQ(decoded->content_digest, std::string(64, 'a'));
    EXPECT_EQ(decoded->rights_record_ref, "rights-1");

    const auto encoded = encodeSourceRevision(*decoded);
    ASSERT_TRUE(encoded);
    EXPECT_EQ(json::parse(*encoded), source);
}

TEST(SourceRevisionContract, RejectsInvalidDigestAlgorithmAndCaptureTime) {
    auto source = validSourceRevision();
    source["content_digest"] = std::string(63, 'a');
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["content_digest"] = std::string(63, 'a') + "G";
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["content_digest"] = std::string(64, 'A');
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["content_digest_algorithm"] = "md5";
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source.erase("rights_record_ref");
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["captured_at_ms"] = 0;
    EXPECT_FALSE(decodeSourceRevision(source.dump()));
}

TEST(SourceRevisionContract, RejectsUnsupportedVersionAndNonUnsignedTimestamp) {
    auto source = validSourceRevision();
    source["schema_version"] = 2;
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["captured_at_ms"] = -1;
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    source = validSourceRevision();
    source["captured_at_ms"] = 1.5;
    EXPECT_FALSE(decodeSourceRevision(source.dump()));

    auto document = validSourceRevision().dump();
    const auto timestamp = std::to_string(1760000000000ULL);
    const auto timestamp_position = document.find(timestamp);
    ASSERT_NE(timestamp_position, std::string::npos);
    document.replace(timestamp_position, timestamp.size(), "18446744073709551616");
    EXPECT_FALSE(decodeSourceRevision(document));
}

TEST(SourceRevisionContract, RejectsOpenShapesAndRevalidatesEncoding) {
    auto source = validSourceRevision();
    source["content"] = "private source text";
    const auto extra_field = decodeSourceRevision(source.dump());
    ASSERT_FALSE(extra_field);
    EXPECT_EQ(extra_field.error().message().find("private source text"),
              std::string::npos);

    const std::string duplicate =
        R"({"schema_version":1,"source_id":"source-1","source_id":"source-2",)"
        R"("source_revision_id":"revision-1","content_digest_algorithm":"sha256",)"
        R"("content_digest":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",)"
        R"("origin_ref":"origin-1","captured_at_ms":1760000000000,"rights_record_ref":"rights-1"})";
    EXPECT_FALSE(decodeSourceRevision(duplicate));

    auto decoded = decodeSourceRevision(validSourceRevision().dump());
    ASSERT_TRUE(decoded);
    decoded->content_digest[0] = 'A';
    const auto invalid = encodeSourceRevision(*decoded);
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code(), KnowledgeEntityErrorCode::InvalidArgument);
}

TEST(SourceRevisionContract, EnforcesMaximumDocumentSize) {
    auto document = validSourceRevision().dump();
    ASSERT_LT(document.size(), 65536U);
    document.append(65536U - document.size(), ' ');
    EXPECT_TRUE(decodeSourceRevision(document));
    document.push_back(' ');
    EXPECT_FALSE(decodeSourceRevision(document));
}

TEST(EntitySourceBindingContract, RoundTripsExactEntityAndActiveOrRevokedState) {
    const auto active_json = validEntitySourceBinding();
    const auto active = decodeEntitySourceBinding(active_json.dump());
    ASSERT_TRUE(active);
    EXPECT_EQ(active->knowledge_entity_ref.tenant_id, "tenant-1");
    EXPECT_EQ(active->binding_revision, 2);
    EXPECT_EQ(active->state, EntitySourceBindingState::Active);

    const auto encoded_active = encodeEntitySourceBinding(*active);
    ASSERT_TRUE(encoded_active);
    EXPECT_EQ(json::parse(*encoded_active), active_json);

    auto revoked_json = validEntitySourceBinding();
    revoked_json["binding_revision"] = 3;
    revoked_json["state"] = "revoked";
    const auto revoked = decodeEntitySourceBinding(revoked_json.dump());
    ASSERT_TRUE(revoked);
    EXPECT_EQ(revoked->state, EntitySourceBindingState::Revoked);
}

TEST(EntitySourceBindingContract, RejectsInvalidStateIdentityAndRevision) {
    auto binding = validEntitySourceBinding();
    binding["state"] = "suspended";
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["binding_revision"] = 0;
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["created_at_ms"] = 0;
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["knowledge_entity_ref"]["tenant_id"] = "";
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["authorization"] = "allow";
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));
}

TEST(EntitySourceBindingContract, RejectsUnsupportedVersionAndNonUnsignedValues) {
    auto binding = validEntitySourceBinding();
    binding["schema_version"] = 2;
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["binding_revision"] = -1;
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["binding_revision"] = 2.5;
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));

    binding = validEntitySourceBinding();
    binding["created_at_ms"] = "1760000000000";
    EXPECT_FALSE(decodeEntitySourceBinding(binding.dump()));
}

TEST(EntitySourceBindingContract, EnforcesMaximumDocumentSize) {
    auto document = validEntitySourceBinding().dump();
    ASSERT_LT(document.size(), 65536U);
    document.append(65536U - document.size(), ' ');
    EXPECT_TRUE(decodeEntitySourceBinding(document));
    document.push_back(' ');
    EXPECT_FALSE(decodeEntitySourceBinding(document));
}

TEST(EntitySourceBindingContract, EncoderRejectsUnknownEnumValues) {
    auto decoded = decodeEntitySourceBinding(validEntitySourceBinding().dump());
    ASSERT_TRUE(decoded);
    decoded->state = static_cast<EntitySourceBindingState>(-1);
    EXPECT_FALSE(encodeEntitySourceBinding(*decoded));
}

} // namespace
