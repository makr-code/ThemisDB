#include "llm/lora_framework/adapter_manifest_command.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace {

using themis::llm::lora::AdapterManifestCommand;
using Json = AdapterManifestCommand::Json;

constexpr char kRequestId[] = "123e4567-e89b-42d3-a456-426614174000";
constexpr char kDigest[] =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

Json validPublish() {
    return Json{
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "publish"},
        {"request_id", kRequestId},
        {"tenant_id", "tenant-1"},
        {"shard_id", "shard-a"},
        {"adapter_id", "legal"},
        {"proposer_node_id", "node-a"},
        {"expected_prev_version", 0},
        {"domain", {
            {"name", "legal"},
            {"owner_epoch", 1},
            {"domain_config_sha256", kDigest}}},
        {"base_model", {
            {"name", "base-8b"},
            {"gguf_sha256", kDigest},
            {"architecture", "llama"}}},
        {"method", "adalora"},
        {"engine", "peft"},
        {"scope", "attn+mlp"},
        {"rank_pattern_sha256", kDigest},
        {"final_rank", 16},
        {"metrics", {{"eval_loss", 0.25}, {"baseline_eval_loss", 0.5}}},
        {"training_snapshot", {
            {"merkle_root", kDigest},
            {"hlc_ts", "2026-12-05T18:00:00Z"},
            {"record_count", 32},
            {"classification", "internal"}}},
        {"voters", {"node-a", "node-b", "node-c"}},
        {"group_config_sha256", kDigest},
        {"artifacts", Json::array({
            {
                {"role", "serving"},
                {"format", "gguf"},
                {"sha256", kDigest},
                {"size", 1048576},
                {"chunk_size", 1048576},
                {"chunk_count", 1},
                {"chunk_merkle_root", kDigest}},
            {
                {"role", "portable"},
                {"format", "safetensors"},
                {"sha256", kDigest},
                {"size", 1048577},
                {"chunk_size", 1048576},
                {"chunk_count", 2},
                {"chunk_merkle_root", kDigest}}})},
        {"provenance", {
            {"canonical_sha256", kDigest},
            {"signature", "signature-bytes"},
            {"key_id", "signing-key-1"},
            {"alg", "ed25519"}}},
        {"activation", {{"policy", "all_voters"}, {"deadline_ms", 300000}}}
    };
}

TEST(AdapterManifestCommandTests, EncodesAndDecodesCanonicalPublish) {
    const auto encoded = AdapterManifestCommand::encode(validPublish());
    ASSERT_TRUE(encoded.starts_with(AdapterManifestCommand::kPrefix));

    const auto decoded = AdapterManifestCommand::decode(encoded);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->operation(), "publish");
    EXPECT_EQ(decoded->requestId(), kRequestId);
    EXPECT_EQ(decoded->payload(), validPublish());
    EXPECT_EQ(encoded,
              std::string(AdapterManifestCommand::kPrefix) +
                  decoded->canonicalJson());
}

TEST(AdapterManifestCommandTests, IgnoresNonManifestRaftEntries) {
    EXPECT_FALSE(AdapterManifestCommand::decode("themisdb.entity.put:v1").has_value());
}

TEST(AdapterManifestCommandTests, RejectsDuplicateJsonKeys) {
    const std::string command =
        std::string(AdapterManifestCommand::kPrefix) +
        R"({"adapter_id":"legal","adapter_id":"other"})";
    EXPECT_THROW((void)AdapterManifestCommand::decode(command), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, RejectsNonCanonicalJson) {
    const auto canonical = AdapterManifestCommand::encode(validPublish());
    const auto json_part = canonical.substr(AdapterManifestCommand::kPrefix.size());
    const auto noncanonical =
        std::string(AdapterManifestCommand::kPrefix) + " " + json_part;
    EXPECT_THROW((void)AdapterManifestCommand::decode(noncanonical), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, RejectsUnknownAndMissingFields) {
    auto unknown = validPublish();
    unknown["unexpected"] = true;
    EXPECT_THROW((void)AdapterManifestCommand::encode(unknown), std::invalid_argument);

    auto missing = validPublish();
    missing.erase("proposer_node_id");
    EXPECT_THROW((void)AdapterManifestCommand::encode(missing), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, RejectsMalformedIdentityAndDigest) {
    auto bad_request = validPublish();
    bad_request["request_id"] = "123e4567-e89b-12d3-a456-426614174000";
    EXPECT_THROW((void)AdapterManifestCommand::encode(bad_request), std::invalid_argument);

    auto bad_digest = validPublish();
    bad_digest["base_model"]["gguf_sha256"] = std::string(64, 'A');
    EXPECT_THROW((void)AdapterManifestCommand::encode(bad_digest), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, RejectsUnsortedMembershipAndInvalidChunkGeometry) {
    auto unsorted = validPublish();
    unsorted["voters"] = Json::array({"node-b", "node-a"});
    EXPECT_THROW((void)AdapterManifestCommand::encode(unsorted), std::invalid_argument);

    auto invalid_chunks = validPublish();
    invalid_chunks["artifacts"][0]["chunk_count"] = 2;
    EXPECT_THROW((void)AdapterManifestCommand::encode(invalid_chunks), std::invalid_argument);

    auto unordered_artifacts = validPublish();
    std::swap(unordered_artifacts["artifacts"][0], unordered_artifacts["artifacts"][1]);
    EXPECT_THROW((void)AdapterManifestCommand::encode(unordered_artifacts), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, RejectsOversizedCommands) {
    auto oversized = validPublish();
    oversized["provenance"]["signature"] =
        std::string(AdapterManifestCommand::kMaxCommandBytes, 'x');
    EXPECT_THROW((void)AdapterManifestCommand::encode(oversized), std::invalid_argument);

    EXPECT_THROW(
        (void)AdapterManifestCommand::decode(
            std::string(AdapterManifestCommand::kPrefix) +
            std::string(AdapterManifestCommand::kMaxCommandBytes, ' ')),
        std::invalid_argument);
}

TEST(AdapterManifestCommandTests, AllowsEmptyTenantForRecordedApplyRejection) {
    auto empty_tenant = validPublish();
    empty_tenant["tenant_id"] = "";
    EXPECT_NO_THROW((void)AdapterManifestCommand::encode(empty_tenant));
}

TEST(AdapterManifestCommandTests, ValidatesRetireVersionOrAllForms) {
    Json retire{
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "retire"},
        {"request_id", kRequestId},
        {"tenant_id", "tenant-1"},
        {"shard_id", "shard-a"},
        {"adapter_id", "legal"},
        {"proposer_node_id", "node-a"},
        {"version", 1}};
    EXPECT_NO_THROW((void)AdapterManifestCommand::encode(retire));

    retire.erase("version");
    retire["all"] = true;
    EXPECT_NO_THROW((void)AdapterManifestCommand::encode(retire));

    retire["version"] = 1;
    EXPECT_THROW((void)AdapterManifestCommand::encode(retire), std::invalid_argument);
}

TEST(AdapterManifestCommandTests, ValidatesReceiptShapeAndIncarnationEncoding) {
    Json receipt{
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "receipt"},
        {"request_id", kRequestId},
        {"tenant_id", "tenant-1"},
        {"shard_id", "shard-a"},
        {"adapter_id", "legal"},
        {"proposer_node_id", "node-a"},
        {"version", 1},
        {"round_id", "round-1"},
        {"node_id", "node-a"},
        {"node_incarnation", "0123456789abcdef0123456789abcdef"},
        {"seq", 0},
        {"node_state", "loaded"},
        {"serving_sha256", kDigest}};
    EXPECT_NO_THROW((void)AdapterManifestCommand::encode(receipt));

    receipt["node_incarnation"] = "invalid";
    EXPECT_THROW((void)AdapterManifestCommand::encode(receipt), std::invalid_argument);
}

}  // namespace
