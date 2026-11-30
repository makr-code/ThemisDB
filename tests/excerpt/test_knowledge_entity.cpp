#include "excerpt/knowledge_entity.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <variant>

namespace {
using nlohmann::json;
using namespace themis::excerpt;

json validDomain() {
    return {
        {"base", {
            {"schema_version", 1}, {"knowledge_entity_id", "entity-1"},
            {"knowledge_entity_kind", "domain"}, {"tenant_id", "tenant-1"},
            {"workspace_id", "workspace-1"}, {"owner_ref", "owner-1"},
            {"policy_ref", "policy-1"}, {"revision", 1}, {"state", "active"},
            {"created_at_ms", 100}, {"updated_at_ms", 101}
        }},
        {"domain_profile", {
            {"schema_version", 1}, {"profile_revision", 2},
            {"knowledge_entity_ref", {{"tenant_id", "tenant-1"},
                                      {"knowledge_entity_id", "entity-1"}}},
            {"domain_ref", "domain-1"}, {"scope", "Study of sources"}
        }}
    };
}

json validPersonal() {
    auto doc = validDomain();
    doc["base"]["knowledge_entity_kind"] = "personal";
    doc["personal_profile"] = doc["domain_profile"];
    doc.erase("domain_profile");
    doc["personal_profile"].erase("domain_ref");
    doc["personal_profile"]["subject_ref"] = "subject-1";
    return doc;
}

TEST(KnowledgeEntityContract, DecodesDistinctDomainAndPersonalProfiles) {
    const auto domain = decodeKnowledgeEntity(validDomain().dump());
    ASSERT_TRUE(domain);
    EXPECT_EQ(domain->base.kind, KnowledgeEntityKind::Domain);
    ASSERT_TRUE(std::holds_alternative<DomainEntityProfile>(domain->profile));
    EXPECT_EQ(std::get<DomainEntityProfile>(domain->profile).profile_revision, 2);

    const auto personal = decodeKnowledgeEntity(validPersonal().dump());
    ASSERT_TRUE(personal);
    ASSERT_TRUE(std::holds_alternative<PersonalEntityProfile>(personal->profile));
    EXPECT_EQ(std::get<PersonalEntityProfile>(personal->profile).subject_ref, "subject-1");
    EXPECT_NE(personal->base.owner_ref,
              std::get<PersonalEntityProfile>(personal->profile).subject_ref);
}

TEST(KnowledgeEntityContract, RejectsMissingMixedAndWrongKindProfiles) {
    auto doc = validDomain();
    doc.erase("domain_profile");
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["personal_profile"] = validPersonal()["personal_profile"];
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["base"]["knowledge_entity_kind"] = "personal";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["domain_profile"]["subject_ref"] = "subject-1";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
}

TEST(KnowledgeEntityContract, RejectsReferenceMismatchAndUnknownVersions) {
    auto doc = validDomain();
    doc["domain_profile"]["knowledge_entity_ref"]["tenant_id"] = "other-tenant";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["domain_profile"]["knowledge_entity_ref"]["knowledge_entity_id"] = "other";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["base"]["schema_version"] = 2;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validDomain();
    doc["domain_profile"]["schema_version"] = 2;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
}

TEST(KnowledgeEntityContract, RejectsInvalidValuesWithoutLeakingInput) {
    auto doc = validPersonal();
    doc["base"]["revision"] = 0;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["personal_profile"]["profile_revision"] = -1;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["updated_at_ms"] = 99;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["owner_ref"] = "private value";
    const auto result = decodeKnowledgeEntity(doc.dump());
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), KnowledgeEntityErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().context().find("private value"), std::string::npos);
    EXPECT_FALSE(result.error().message().empty());
    doc = validPersonal();
    doc["personal_profile"]["scope"] = "  ";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["state"] = "published";
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["schema_version"] = 1.0;
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["knowledge_entity_id"] = std::string(257, 'a');
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["personal_profile"]["scope"] = std::string("x\0y", 3);
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
    doc = validPersonal();
    doc["base"]["grants"] = json::array();
    EXPECT_FALSE(decodeKnowledgeEntity(doc.dump()));
}

TEST(KnowledgeEntityContract, RejectsMalformedDuplicateAndExcessiveInput) {
    EXPECT_FALSE(decodeKnowledgeEntity("{"));
    EXPECT_FALSE(decodeKnowledgeEntity(std::string(65537, 'x')));
    auto encoded = validDomain().dump();
    encoded.insert(1, R"("base":{},)");
    EXPECT_FALSE(decodeKnowledgeEntity(encoded));
    encoded = validDomain().dump();
    const auto position = encoded.find(R"("tenant_id":"tenant-1")");
    ASSERT_NE(position, std::string::npos);
    encoded.insert(position, R"("tenant_id":"tenant-1",)");
    EXPECT_FALSE(decodeKnowledgeEntity(encoded));
    EXPECT_FALSE(decodeKnowledgeEntity(std::string(40, '[') + "0" + std::string(40, ']')));
    EXPECT_FALSE(decodeKnowledgeEntity("{\"number\":1e9999}"));
    EXPECT_FALSE(decodeKnowledgeEntity(std::string("{\"x\":\"") + '\xff' + "\"}"));
}

TEST(KnowledgeEntityContract, EncodesBothProfilesForRoundTrip) {
    for (const auto& source : {validDomain(), validPersonal()}) {
        const auto decoded = decodeKnowledgeEntity(source.dump());
        ASSERT_TRUE(decoded);
        const auto encoded = encodeKnowledgeEntity(*decoded);
        ASSERT_TRUE(encoded);
        EXPECT_EQ(json::parse(*encoded), source);
        EXPECT_TRUE(decodeKnowledgeEntity(*encoded));
    }
}

TEST(KnowledgeEntityContract, EncodingRevalidatesMutableValues) {
    const KnowledgeEntityDocument empty{};
    EXPECT_FALSE(encodeKnowledgeEntity(empty));
    auto doc = decodeKnowledgeEntity(validDomain().dump());
    ASSERT_TRUE(doc);
    doc->base.kind = KnowledgeEntityKind::Personal;
    EXPECT_FALSE(encodeKnowledgeEntity(*doc));
    doc->base.kind = KnowledgeEntityKind::Domain;
    std::get<DomainEntityProfile>(doc->profile).knowledge_entity_ref.tenant_id = "other";
    EXPECT_FALSE(encodeKnowledgeEntity(*doc));
    std::get<DomainEntityProfile>(doc->profile).knowledge_entity_ref.tenant_id = "tenant-1";
    doc->base.schema_version = 2;
    EXPECT_FALSE(encodeKnowledgeEntity(*doc));
    doc->base.schema_version = 1;
    doc->base.state = static_cast<KnowledgeEntityState>(-1);
    EXPECT_FALSE(encodeKnowledgeEntity(*doc));
    doc->base.state = KnowledgeEntityState::Active;
    doc->base.owner_ref = std::string(257, 'x');
    EXPECT_FALSE(encodeKnowledgeEntity(*doc));
    doc->base.owner_ref = std::string(1, '\xff');
    const auto invalid_utf8 = encodeKnowledgeEntity(*doc);
    ASSERT_FALSE(invalid_utf8);
    EXPECT_EQ(invalid_utf8.error().code(), KnowledgeEntityErrorCode::InvalidArgument);
}
} // namespace
