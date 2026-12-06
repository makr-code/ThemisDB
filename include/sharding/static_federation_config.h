/**
 * @file static_federation_config.h
 * @brief Immutable validation contract for static shard and domain federation configuration.
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace themis::sharding {

/**
 * @brief One configured shard and its initial Raft voter identifiers.
 *
 * Voters are node identifiers, not shard identifiers. Membership is static
 * input data only; this type does not establish committed Raft membership.
 */
struct StaticShardVoters {
    std::string shard_id;
    std::vector<std::string> voters;
};

/**
 * @brief A catalog model identity pinned by its lowercase SHA-256 digest.
 */
struct BaseModelCatalogEntry {
    std::string model_id;
    std::string sha256;
};

/**
 * @brief Static ownership and consumer eligibility for one domain identity.
 *
 * `base_model_digest` and `catalog_digest` are lowercase 64-character
 * hexadecimal SHA-256 values. Consumer identifiers are sorted by the validated
 * configuration factory and never include the owner shard.
 */
struct StaticDomainOwnership {
    std::string tenant_id;
    std::string domain;
    std::string base_model_digest;
    std::string catalog_digest;
    std::string owner_shard;
    std::vector<std::string> consumer_shards;
};

/**
 * @brief Validated, immutable bootstrap identity and configuration for federation.
 *
 * Create instances only through `fromJson`. Parsing is strict: all required
 * fields must be present, unknown fields and duplicate JSON object keys are
 * rejected, identifiers and digests are validated, and every shard/model
 * reference must resolve. Returned collections are read-only and normalized
 * into deterministic order.
 *
 * This is a static bootstrap contract. It does not authenticate the source of
 * the configuration, prove cross-partition authority, establish committed
 * membership, fence runtime side effects, or enforce server startup policy.
 */
class StaticFederationConfig final {
public:
    /**
     * @brief Parse and validate the version-2 static federation JSON contract.
     * @param json_text UTF-8 JSON object conforming to the documented schema.
     * @return Validated configuration with deterministic ordering.
     * @throws std::invalid_argument On malformed JSON, unknown/missing fields,
     *         duplicate keys, invalid identities/digests, duplicate entries,
     *         empty voter sets, or unknown references.
     * @throws std::runtime_error If the SHA-256 provider fails.
     */
    [[nodiscard]] static StaticFederationConfig fromJson(std::string_view json_text);

    /**
     * @brief Compute the catalog identity for validated model entries.
     * @param entries One to four model entries; model IDs and digests must be valid.
     * @return Lowercase SHA-256 of the deterministic catalog representation.
     * @throws std::invalid_argument For invalid entries or duplicate model IDs.
     * @throws std::runtime_error If the SHA-256 provider fails.
     *
     * This hashes catalog identity metadata; it does not inspect or verify model
     * files. The returned digest is the value required by `base_model_catalog.digest`.
     */
    [[nodiscard]] static std::string computeCatalogDigest(
        std::vector<BaseModelCatalogEntry> entries);

    /**
     * @brief Return the pinned cluster identity from the bootstrap contract.
     * @return The validated cluster identifier, stable for this object's lifetime.
     */
    [[nodiscard]] const std::string& clusterId() const noexcept {
        return cluster_id_;
    }

    /**
     * @brief Return the single configured Raft group designated as authority.
     * @return The configured authority shard ID, stable for this object's lifetime.
     */
    [[nodiscard]] const std::string& authorityShardId() const noexcept {
        return authority_shard_id_;
    }

    /**
     * @brief Return the normalized voter IDs pinned for the authority group.
     * @return Sorted, duplicate-free voter IDs, stable for this object's lifetime.
     */
    [[nodiscard]] const std::vector<std::string>& authorityVoters() const noexcept {
        return authority_voters_;
    }

    /**
     * @brief Check whether an initial Raft voter set exactly matches static configuration.
     * @param shard_id Configured logical group ID; invalid or unknown IDs fail the match.
     * @param configured_voters Initial member IDs supplied to the Raft group;
     *        the list must be non-empty, valid and duplicate-free.
     * @return True only for a known group with a non-empty, duplicate-free voter
     *         set exactly matching the normalized static voter IDs.
     * @note This detects local configuration mismatch only; it does not prove
     *       authenticated peer identity, committed membership, or uniqueness
     *       of this bootstrap configuration across network partitions.
     */
    [[nodiscard]] bool matchesShardVoters(
        std::string_view shard_id,
        const std::vector<std::string>& configured_voters) const;

    /** @brief Return the normalized shard voter configurations. */
    [[nodiscard]] const std::vector<StaticShardVoters>& shards() const noexcept {
        return shards_;
    }

    /** @brief Return the normalized base-model catalog entries. */
    [[nodiscard]] const std::vector<BaseModelCatalogEntry>& baseModels() const noexcept {
        return base_models_;
    }

    /** @brief Return the verified digest of the normalized base-model catalog. */
    [[nodiscard]] const std::string& catalogDigest() const noexcept {
        return catalog_digest_;
    }

    /** @brief Return ownership records sorted by (tenant, domain, base digest). */
    [[nodiscard]] const std::vector<StaticDomainOwnership>& domains() const noexcept {
        return domains_;
    }

    /**
     * @brief Return deterministic compact JSON for the validated configuration.
     * @return Canonical UTF-8 JSON with normalized array ordering and fixed key order.
     */
    [[nodiscard]] const std::string& canonicalSerialization() const noexcept {
        return canonical_serialization_;
    }

    /**
     * @brief Return lowercase SHA-256 of `canonicalSerialization()`.
     * @return Stable configuration identity for equivalent validated inputs.
     */
    [[nodiscard]] const std::string& digest() const noexcept {
        return digest_;
    }

private:
    StaticFederationConfig(
        std::string cluster_id,
        std::string authority_shard_id,
        std::vector<std::string> authority_voters,
        std::vector<StaticShardVoters> shards,
        std::vector<BaseModelCatalogEntry> base_models,
        std::string catalog_digest,
        std::vector<StaticDomainOwnership> domains,
        std::string canonical_serialization,
        std::string digest);

    std::string cluster_id_;
    std::string authority_shard_id_;
    std::vector<std::string> authority_voters_;
    std::vector<StaticShardVoters> shards_;
    std::vector<BaseModelCatalogEntry> base_models_;
    std::string catalog_digest_;
    std::vector<StaticDomainOwnership> domains_;
    std::string canonical_serialization_;
    std::string digest_;
};

}  // namespace themis::sharding
