/**
 * @file training_snapshot.h
 * @brief MVCC snapshot capture, retention pinning and Merkle fingerprinting
 *        of LoRA/AdaLoRA training data (training-data snapshot governance).
 *
 * The fingerprint binds an adapter to the exact records it was trained on
 * without persisting the records themselves: only hashes, counts, the
 * selector specification and the HLC snapshot timestamp are stored in the
 * adapter metadata (`themis.training.snapshot.*`).
 *
 * ## Consistency limitation
 * Each read selects versions with HLC timestamp <= `T` from one RocksDB
 * sequence, but a later verification uses a new sequence. HLC timestamps can
 * be allocated before writes or transactions commit, and
 * explicit timestamps and independent clocks can also introduce older writes.
 * A pin protects versions from participating GC; it does not fence writers.
 * Reverification before signing detects a changed Merkle root only if the
 * change is already visible at that check. A delayed commit after verification
 * can invalidate reproducibility without being detected at publication.
 * A commit barrier or an equivalent durable snapshot contract is required
 * before claiming reproducible snapshot provenance across concurrent writes.
 * Key enumeration and selected records each have a 64 MiB accounted-byte
 * limit; key and version scans visit at most 10 million physical entries in
 * total. Exceeding a limit fails the read without returning partial rows; it
 * does not bound I/O time.
 * AQL collection scans are not used by this snapshot reader.
 *
 * ## Key layout
 * Dataset records use `lora_tenant_ds:v2:<hex tenant>:<hex collection>:<record_key>`,
 * with lowercase hex encoding of the UTF-8 bytes. Values are JSON with string
 * `input`/`output` and optional `context` fields (see LoRADatasetLoader).
 * An empty value is an MVCC tombstone and means "record absent".
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include "storage/hlc.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis {
class MVCCStore;
}

namespace themis {
namespace llm {
namespace lora {

/// @brief Raw SHA-256 digest.
using Sha256Digest = std::array<uint8_t, 32>;

/// @brief SHA-256 of @p bytes (OpenSSL EVP).  @throws std::runtime_error on EVP failure.
[[nodiscard]] Sha256Digest sha256Digest(std::string_view bytes);

/// @brief Lowercase hex encoding of a digest.
[[nodiscard]] std::string digestToHex(const Sha256Digest& d);

/// @brief Lowercase hex SHA-256 of @p bytes.
[[nodiscard]] std::string sha256Hex(std::string_view bytes);

/// @brief Metadata key names (single source of truth for C++).
namespace snapshot_keys {
inline constexpr const char* kCollection      = "themis.training.snapshot.collection";
inline constexpr const char* kTenantId        = "themis.training.snapshot.tenant_id";
inline constexpr const char* kHlcTs           = "themis.training.snapshot.hlc_ts";
inline constexpr const char* kQuery           = "themis.training.snapshot.query";
inline constexpr const char* kQuerySha256     = "themis.training.snapshot.query_sha256";
inline constexpr const char* kRecordCount     = "themis.training.snapshot.record_count";
inline constexpr const char* kMerkleRoot      = "themis.training.snapshot.merkle_root";
inline constexpr const char* kSplitSeed       = "themis.training.snapshot.split_seed";
inline constexpr const char* kHoldoutFraction = "themis.training.snapshot.holdout_fraction";
inline constexpr const char* kPinned          = "themis.training.snapshot.pinned";
}  // namespace snapshot_keys

/**
 * @brief One canonical Merkle leaf input: identifies a record version by hash.
 */
struct SnapshotRecordRef {
    std::string  collection;     ///< Dataset collection name.
    std::string  key;            ///< Record key (without the dataset prefix).
    uint64_t     version_ts = 0; ///< Raw HLC value of the version visible at T.
    Sha256Digest value_sha256{}; ///< SHA-256 of the stored value bytes.
};

/**
 * @brief Deterministic binary Merkle tree over snapshot records.
 *
 * - Leaf  = SHA256(0x00 ‖ u32be(len(collection)) ‖ collection ‖
 *                  u32be(len(key)) ‖ key ‖ u64be(version_ts) ‖ value_sha256)
 * - Node  = SHA256(0x01 ‖ left ‖ right)
 * - Leaves are sorted by key (bytewise) first, so the root is independent of
 *   input order.  An odd node at the end of a level is promoted unchanged
 *   (no duplication, avoiding the CVE-2012-2459 ambiguity).
 * - The root of an empty set is SHA256("").
 */
class SnapshotMerkleTree {
public:
    /// @brief Hash of one leaf (see class docs).
    [[nodiscard]] static Sha256Digest leafHash(const SnapshotRecordRef& rec);

    /**
     * @brief Compute the Merkle root (lowercase hex).
     * @param records Records in any order.
     * @param error   Receives a message on failure (duplicate keys).
     * @return Hex root, or std::nullopt if two records share a key.
     */
    [[nodiscard]] static std::optional<std::string> root(std::vector<SnapshotRecordRef> records,
                                                         std::string* error = nullptr);
};

/**
 * @brief Selector specification of a snapshot dataset.
 *
 * Selection rule: all base keys under keyPrefix() that are visible (not a
 * tombstone) at the snapshot timestamp, in ascending bytewise key order,
 * truncated to the first @c limit keys.
 */
struct SnapshotSelector {
    std::string tenant_id;    ///< Explicit tenant namespace; not an authorization.
    std::string collection;   ///< Must satisfy LoRADatasetLoader::isValidCollectionName.
    std::size_t limit = 0;    ///< Maximum records, in [1, LoRADatasetLoader::kMaxSamples].

    /// @brief MVCC key prefix for the tenant and collection.
    [[nodiscard]] std::string keyPrefix() const;
    /// @brief MVCC key prefix for the explicit tenant and collection.
    [[nodiscard]] static std::string keyPrefixFor(std::string_view tenant_id, std::string_view collection);
    /// @brief Validate tenant, collection and limit. Fills @p error on failure.
    [[nodiscard]] bool validate(std::string* error = nullptr) const;
    /**
     * @brief Canonical selector JSON (sorted keys, no whitespace), e.g.
     * Includes tenant_id and the version 2 scoped key prefix.
     */
    [[nodiscard]] std::string canonicalJson() const;
    /// @brief SHA-256 (hex) of canonicalJson().
    [[nodiscard]] std::string sha256() const;
    /// @brief Parse canonical selector JSON produced by canonicalJson().
    [[nodiscard]] static std::optional<SnapshotSelector> fromCanonicalJson(std::string_view json,
                                                                          std::string* error = nullptr);
};

/**
 * @brief Hash-only fingerprint of a training snapshot (no data).
 */
struct TrainingSnapshotFingerprint {
    std::string tenant_id;          ///< Tenant bound into signed metadata and selector.
    std::string collection;         ///< Dataset collection.
    uint64_t    hlc_ts = 0;         ///< Raw HLC snapshot timestamp T.
    std::string query;              ///< Canonical selector JSON.
    std::string query_sha256;       ///< SHA-256 of #query.
    uint64_t    record_count = 0;   ///< Number of records in the Merkle tree.
    std::string merkle_root;        ///< Hex Merkle root over the records.
    uint64_t    split_seed = 0;     ///< Train/holdout split seed.
    double      holdout_fraction = 0.0; ///< Holdout fraction.
    bool        pinned = false;     ///< Whether a GC retention pin was held at capture.

    /// @brief Serialise to `themis.training.snapshot.*` string metadata.
    [[nodiscard]] std::map<std::string, std::string> toMetadata() const;

    /**
     * @brief Parse from metadata (extra keys are ignored).
     * @return std::nullopt with @p error set if a key is missing/malformed or
     *         query_sha256 does not match the query.
     */
    [[nodiscard]] static std::optional<TrainingSnapshotFingerprint> fromMetadata(
        const std::map<std::string, std::string>& metadata, std::string* error = nullptr);

    /// @brief True iff tenant, collection, timestamp, selector hash, count and root match.
    [[nodiscard]] bool sameData(const TrainingSnapshotFingerprint& other) const;
};

/// @brief Error categories of snapshot operations.
enum class SnapshotErrorCode {
    None,
    InvalidSelector,
    NoStore,
    PinFailed,
    InvalidRecord,
    SnapshotUnavailable,   ///< Data needed for the snapshot has been pruned.
    FingerprintMismatch,   ///< Data at T no longer matches the fingerprint.
    Internal,
    StorageFailure       ///< A key or version scan failed; no snapshot is returned.
};

/// @brief Result of a snapshot read.
struct TrainingSnapshotRead {
    bool ok = false;
    SnapshotErrorCode code = SnapshotErrorCode::None;
    std::string error;
    TrainingSnapshotFingerprint fingerprint;  ///< Valid iff ok.
    nlohmann::json rows = nlohmann::json::array(); ///< Parsed documents in key order (iff ok).
    /// On success, the acquired lease. On failure, a lease whose release
    /// failed or could not be confirmed, requiring operator follow-up.
    std::optional<std::string> lease_id;
    /// True only when the acquired lease uses synchronous persistent storage.
    bool lease_durable = false;
};

/**
 * @brief Captures, re-reads and verifies MVCC training snapshots.
 *
 * Thread-safe; each reader is bound to an explicit tenant. The caller must
 * independently authenticate and authorize that tenant and collection.
 */
class TrainingSnapshotReader {
public:
    /**
     * @param store MVCC store holding scoped dataset records. Its attached
     *              MVCCSnapshotPinRegistry (if any) is used for leases.
     * @param tenant_id Nonempty tenant namespace from a trusted caller.
     * @throws std::invalid_argument for a malformed tenant.
     */
    TrainingSnapshotReader(std::shared_ptr<MVCCStore> store, std::string tenant_id);

    [[nodiscard]] const std::string& tenantId() const noexcept { return tenant_id_; }

    /**
     * @brief Capture a new snapshot at a fresh HLC timestamp T and read it.
     *
     * With a registry, the fresh HLC tick and pin acquisition execute under
     * the same exclusive GC interlock before reading at T. Without a registry
     * the returned snapshot is unpinned and is not retained against GC.
     *
     * @param selector Dataset and record limit; must pass selector validation.
     * @param split_seed Seed recorded for reproducible training/holdout splits.
     * @param holdout_fraction Fraction in [0, 1).
     * @param owner Diagnostic owner suffix for the tenant-scoped pin.
     * @return ok=false on invalid selector, pin failure, invalid record or
     *         storage scan failure. On failure, release is attempted; if it
     *         fails, lease_id identifies the pin requiring follow-up and the
     *         original error code is retained.
     */
    [[nodiscard]] TrainingSnapshotRead capture(const SnapshotSelector& selector,
                                               uint64_t split_seed,
                                               double holdout_fraction,
                                               std::string_view owner);

    /**
     * @brief Read the snapshot at an explicit timestamp (no pinning).
     * @param pinned Value recorded in the returned fingerprint.
     * @return StorageFailure without rows or fingerprint on a scan error.
     */
    [[nodiscard]] TrainingSnapshotRead readAt(const SnapshotSelector& selector,
                                              HLCTimestamp ts,
                                              uint64_t split_seed,
                                              double holdout_fraction,
                                              bool pinned) const;

    /**
     * @brief Re-read the data described by @p expected and compare.
     *
     * If @p acquire_pin is true, a registry is required and a lease at
     * expected.hlc_ts is acquired first (release is attempted on failure) so
     * that the verified data cannot be pruned before it is used.
     *
     * @param expected Previously recorded fingerprint and selector.
     * @param acquire_pin Whether to acquire a retention lease before reading.
     * @param owner Diagnostic owner suffix for an acquired tenant-scoped pin.
     * @return ok=true with rows on exact match.  Otherwise
     *         SnapshotUnavailable (record count lower than recorded, i.e. a
     *         referenced version was pruned or never existed),
     *         FingerprintMismatch (any other difference), PinFailed if the
     *         requested registry or lease is unavailable, or another error.
     *         A failed or unconfirmed pin release is reported in error and
     *         lease_id, even when ok=false; the original error code is retained.
     */
    [[nodiscard]] TrainingSnapshotRead verify(const TrainingSnapshotFingerprint& expected,
                                              bool acquire_pin,
                                              std::string_view owner);

    /**
     * @brief Release a reader-generated pin for this tenant, including failed cleanup.
     * @param lease_id Opaque lease ID; the same registry must remain attached.
     * @return false for absent, foreign, legacy/unmarked pins or a failed
     *         deletion; true only after removal, durable for a persistent registry.
     * @note Reader owners use `lora-training-snapshot:v1:<hex tenant>:<owner>`.
     *       The tag is not authentication: trusted callers must authorize the
     *       tenant, and direct registry access remains privileged. Older pins
     *       without this marking are retained and require separate privileged
     *       operational cleanup. Readers of the same tenant share a namespace.
     */
    [[nodiscard]] bool releasePin(std::string_view lease_id);

private:
    std::shared_ptr<MVCCStore> store_;
    const std::string tenant_id_;
};

}  // namespace lora
}  // namespace llm
}  // namespace themis
