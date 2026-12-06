/**
 * @file test_static_federation_config.cpp
 * @brief Focused tests for strict static federation configuration validation.
 */

#include "sharding/static_federation_config.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using themis::sharding::BaseModelCatalogEntry;
using themis::sharding::StaticFederationConfig;

constexpr char kBaseDigest[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

nlohmann::json validConfig() {
    const std::vector<BaseModelCatalogEntry> models{{"base-8b", kBaseDigest}};
    const auto catalog_digest = StaticFederationConfig::computeCatalogDigest(models);
    return {
        {"schema_version", 2},
        {"cluster_id", "cluster-a"},
        {"authority_shard_id", "shard-a"},
        {"shards", nlohmann::json::array({
            {{"shard_id", "shard-a"}, {"voters", {"node-a", "node-b"}}},
            {{"shard_id", "shard-b"}, {"voters", {"node-c"}}},
            {{"shard_id", "shard-c"}, {"voters", {"node-d"}}},
        })},
        {"base_model_catalog", {
            {"digest", catalog_digest},
            {"models", {{{"model_id", "base-8b"}, {"sha256", kBaseDigest}}}},
        }},
        {"domains", nlohmann::json::array({
            {
                {"tenant_id", "tenant-1"},
                {"domain", "legal"},
                {"base_model_digest", kBaseDigest},
                {"catalog_digest", catalog_digest},
                {"owner_shard", "shard-a"},
                {"consumer_shards", {"shard-b", "shard-c"}},
            },
        })},
    };
}

void expectInvalid(const nlohmann::json& value) {
    EXPECT_THROW((void)StaticFederationConfig::fromJson(value.dump()),
                 std::invalid_argument);
}

TEST(StaticFederationConfigTests, NormalizesMembershipAndHasStableCanonicalIdentity) {
    auto first = validConfig();
    auto second = validConfig();
    first["shards"][0]["voters"] = {"node-b", "node-a"};
    first["domains"][0]["consumer_shards"] = {"shard-c", "shard-b"};
    std::swap(second["shards"][0], second["shards"][2]);

    const auto config_a = StaticFederationConfig::fromJson(first.dump());
    const auto config_b = StaticFederationConfig::fromJson(second.dump());

    ASSERT_EQ(config_a.shards().size(), 3U);
    EXPECT_EQ(config_a.shards()[0].shard_id, "shard-a");
    EXPECT_EQ(config_a.shards()[0].voters,
              (std::vector<std::string>{"node-a", "node-b"}));
    EXPECT_EQ(config_a.domains()[0].consumer_shards,
              (std::vector<std::string>{"shard-b", "shard-c"}));
    EXPECT_EQ(config_a.canonicalSerialization(), config_b.canonicalSerialization());
    EXPECT_EQ(config_a.digest(), config_b.digest());
    EXPECT_EQ(config_a.clusterId(), "cluster-a");
    EXPECT_EQ(config_a.authorityShardId(), "shard-a");
    EXPECT_EQ(config_a.authorityVoters(),
              (std::vector<std::string>{"node-a", "node-b"}));
    EXPECT_EQ(config_a.catalogDigest(), config_a.domains()[0].catalog_digest);
    EXPECT_TRUE(config_a.matchesShardVoters(
        "shard-a", {"node-b", "node-a"}));
    EXPECT_FALSE(config_a.matchesShardVoters("missing", {"node-a"}));
    EXPECT_FALSE(config_a.matchesShardVoters(
        "shard-a", {"node-a", "node-a"}));
    EXPECT_FALSE(config_a.matchesShardVoters("shard-a", {"node-a"}));

    const auto round_trip =
        StaticFederationConfig::fromJson(config_a.canonicalSerialization());
    EXPECT_EQ(round_trip.digest(), config_a.digest());
}

TEST(StaticFederationConfigTests, CatalogDigestIsIndependentOfInputOrder) {
    const std::vector<BaseModelCatalogEntry> forward{
        {"base-8b", kBaseDigest},
        {"base-3b", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"},
    };
    auto reverse = forward;
    std::reverse(reverse.begin(), reverse.end());
    EXPECT_EQ(StaticFederationConfig::computeCatalogDigest(forward),
              StaticFederationConfig::computeCatalogDigest(reverse));
}

TEST(StaticFederationConfigTests, AuthorityBootstrapIdentityAffectsCanonicalDigest) {
    const auto baseline = StaticFederationConfig::fromJson(validConfig().dump());

    auto changed = validConfig();
    changed["cluster_id"] = "cluster-b";
    const auto other_cluster = StaticFederationConfig::fromJson(changed.dump());
    EXPECT_NE(other_cluster.digest(), baseline.digest());

    changed = validConfig();
    changed["authority_shard_id"] = "shard-b";
    const auto other_authority = StaticFederationConfig::fromJson(changed.dump());
    EXPECT_NE(other_authority.digest(), baseline.digest());
    EXPECT_EQ(other_authority.authorityVoters(),
              (std::vector<std::string>{"node-c"}));
}

TEST(StaticFederationConfigTests, RejectsMalformedAndDuplicateJsonKeys) {
    auto json = validConfig();
    EXPECT_THROW((void)StaticFederationConfig::fromJson("{"),
                 std::invalid_argument);
    EXPECT_THROW((void)StaticFederationConfig::fromJson("[]"),
                 std::invalid_argument);
    EXPECT_THROW((void)StaticFederationConfig::fromJson(
        R"({"schema_version":2,"schema_version":2})"), std::invalid_argument);
    auto encoded = validConfig().dump();
    const std::string tenant_field = "\"tenant_id\":\"tenant-1\"";
    const auto tenant_position = encoded.find(tenant_field);
    ASSERT_NE(tenant_position, std::string::npos);
    encoded.replace(tenant_position, tenant_field.size(),
                    "\"tenant_id\":\"tenant-1\",\"tenant_id\":\"tenant-1\"");
    EXPECT_THROW((void)StaticFederationConfig::fromJson(encoded),
                 std::invalid_argument);
    EXPECT_THROW((void)StaticFederationConfig::fromJson(
        R"({"schema_version":2,"cluster_id":"cluster-a","authority_shard_id":"shard-a","shards":[],"base_model_catalog":{},"domains":[],"extra":true})"),
        std::invalid_argument);

    json["unexpected"] = true;
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, RejectsMissingFieldsAndWrongFieldTypes) {
    auto json = validConfig();
    json.erase("domains");
    expectInvalid(json);

    json = validConfig();
    json["shards"][0].erase("voters");
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["consumer_shards"] = "shard-b";
    expectInvalid(json);

    json = validConfig();
    json["schema_version"] = "1";
    expectInvalid(json);

    json = validConfig();
    json["schema_version"] = 1;
    expectInvalid(json);

    json = validConfig();
    json.erase("cluster_id");
    expectInvalid(json);

    json = validConfig();
    json.erase("authority_shard_id");
    expectInvalid(json);

    json = validConfig();
    json["authority_shard_id"] = "not-configured";
    expectInvalid(json);

    json = validConfig();
    json["cluster_id"] = "invalid cluster";
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, EnforcesIdentifierLengthAndAllowsNoConsumers) {
    auto json = validConfig();
    json["domains"][0]["tenant_id"] = std::string(128, 't');
    json["domains"][0]["consumer_shards"] = nlohmann::json::array();
    EXPECT_NO_THROW((void)StaticFederationConfig::fromJson(json.dump()));

    json["domains"][0]["tenant_id"] = std::string(129, 't');
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, RejectsEmptyOrInvalidVoterMembership) {
    auto json = validConfig();
    json["shards"][0]["voters"] = nlohmann::json::array();
    expectInvalid(json);

    json = validConfig();
    json["shards"][0]["voters"] = {"node-a", "node-a"};
    expectInvalid(json);

    json = validConfig();
    json["shards"][0]["voters"] = {"bad voter"};
    expectInvalid(json);

    json = validConfig();
    json["shards"].push_back(json["shards"][0]);
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, RejectsInvalidAndUnknownCatalogReferences) {
    auto json = validConfig();
    json["base_model_catalog"]["digest"] =
        "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["catalog_digest"] =
        "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["base_model_digest"] =
        "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["base_model_digest"] =
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
    expectInvalid(json);

    json = validConfig();
    json["base_model_catalog"]["models"][0]["sha256"] = "123";
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, RejectsAmbiguousOwnersAndInvalidShardReferences) {
    auto json = validConfig();
    auto duplicate = json["domains"][0];
    duplicate["owner_shard"] = "shard-b";
    json["domains"].push_back(duplicate);
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["owner_shard"] = "missing-shard";
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["consumer_shards"] = {"missing-shard"};
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["consumer_shards"] = {"shard-a"};
    expectInvalid(json);

    json = validConfig();
    json["domains"][0]["consumer_shards"] = {"shard-b", "shard-b"};
    expectInvalid(json);
}

TEST(StaticFederationConfigTests, EnforcesCatalogSizeAndUniqueModelIdentity) {
    EXPECT_THROW((void)StaticFederationConfig::computeCatalogDigest({}),
                 std::invalid_argument);
    EXPECT_NO_THROW((void)StaticFederationConfig::computeCatalogDigest({
        {"m1", kBaseDigest}, {"m2", kBaseDigest},
        {"m3", kBaseDigest}, {"m4", kBaseDigest}}));
    EXPECT_THROW((void)StaticFederationConfig::computeCatalogDigest({
        {"same", kBaseDigest}, {"same", kBaseDigest}}),
        std::invalid_argument);
    EXPECT_THROW((void)StaticFederationConfig::computeCatalogDigest({
        {"m1", kBaseDigest}, {"m2", kBaseDigest}, {"m3", kBaseDigest},
        {"m4", kBaseDigest}, {"m5", kBaseDigest}}), std::invalid_argument);
}

}  // namespace
