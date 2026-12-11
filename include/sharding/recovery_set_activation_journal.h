/**
 * @file recovery_set_activation_journal.h
 * @brief Local durable selector for immutable sharding recovery-set artifacts.
 */

// Copyright 2026 ThemisDB
// Licensed under MIT License

#pragma once

#include "storage/wal_storage.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis::sharding {

/**
 * @brief Append-only local selector for a fully staged sharding recovery set.
 *
 * The journal stores a checksummed manifest only after the caller has made all
 * referenced DB/index, Raft, 2PC, and participant artifacts durable and
 * immutable. The most recent valid journal record is authoritative. If its
 * artifact set cannot be verified, opening the journal or reading the active
 * set fails; older records are never selected as a fallback.
 *
 * This component does not capture or restore those artifacts, coordinate their
 * durability barriers, bind the configured identities to an external
 * authority, or make the Raft and DB runtime select the manifest. A successful
 * append is therefore only a local selector operation, not proof of
 * end-to-end recovery or power-loss durability.
 *
 * @note Calls are serialized and thread-safe. The journal owns its
 *       `WALStorage` directory for this object's lifetime. Artifact paths must
 *       remain immutable and retained while selected.
 */
class RecoverySetActivationJournal {
public:
    /** Required recovery-set component roles. */
    enum class ArtifactRole {
        DatabaseCheckpoint,       ///< RocksDB checkpoint including indexes.
        RaftSnapshot,              ///< Snapshot matching the manifest boundary.
        TwoPhaseCommitDecisions,   ///< Durable coordinator decision state.
        ParticipantRecoveryState,  ///< Participant state needed for replay.
    };

    /** Immutable artifact reference stored in an activation record. */
    struct Artifact {
        ArtifactRole role;        ///< One required role; duplicates are rejected.
        std::string relative_path;///< Canonical path below the artifact root.
        std::string sha256;       ///< Lowercase SHA-256 of the file or directory.
    };

    /** Complete recovery-set identity and declared DB/Raft boundary. */
    struct Manifest {
        std::string raft_group_id;          ///< Must match the journal config.
        std::string database_generation;    ///< Must match the journal config.
        uint64_t activation_epoch = 0;       ///< Starts at 1 and advances by 1.
        uint64_t snapshot_index = 0;         ///< Strictly advances on activation.
        uint64_t snapshot_term = 0;          ///< Must not regress.
        uint64_t database_applied_index = 0; ///< Must equal snapshot_index.
        uint64_t database_applied_term = 0;  ///< Must equal snapshot_term.
        std::string database_command_digest; ///< Lowercase SHA-256 from watermark.
        std::vector<Artifact> artifacts;     ///< Exactly one of each required role.
    };

    /** Configuration bound to one local Raft group and DB generation. */
    struct Config {
        std::filesystem::path journal_directory;  ///< WALStorage-owned directory.
        std::filesystem::path artifact_root;      ///< Existing immutable-set root.
        std::string expected_raft_group_id;       ///< Required group identity.
        std::string expected_database_generation; ///< Required DB generation.
        size_t max_journal_records = 4096;        ///< Lifetime append/replay cap.
        uint32_t max_manifest_bytes = 4 * 1024 * 1024; ///< Per-record size cap.
    };

    /**
     * @brief Open or create a strict, append-only activation journal.
     * @param config Journal/artifact roots and the identities this journal may
     *               activate; both identity strings must be non-empty.
     * @throws std::invalid_argument for invalid limits, roots, or identities.
     * @throws std::runtime_error if WAL recovery is incomplete/corrupt, exceeds
     *         its configured record limit, or the latest selected artifacts
     *         are missing or differ from their recorded hashes.
     * @note The journal rejects incomplete tails, uses synchronous WAL appends,
     *       and never truncates history. Windows power-loss durability for a
     *       newly created WAL segment directory entry is not guaranteed by
     *       `WALStorage`.
     */
    explicit RecoverySetActivationJournal(Config config);

    ~RecoverySetActivationJournal() = default;

    RecoverySetActivationJournal(const RecoverySetActivationJournal&) = delete;
    RecoverySetActivationJournal& operator=(
        const RecoverySetActivationJournal&) = delete;

    /**
     * @brief Compute the canonical SHA-256 digest for a staged artifact.
     * @param relative_path File or directory path below the configured artifact
     *                      root, using canonical `/` separators.
     * @return Lowercase 64-character SHA-256 digest. Directory digests include
     *         sorted relative names, entry types, and file contents.
     * @throws std::invalid_argument for absolute, non-canonical, escaping, or
     *         symlink/reparse paths.
     * @throws std::runtime_error if an artifact is missing, changes during
     *         hashing, contains unsupported entries, or cannot be read.
     */
    [[nodiscard]] std::string calculateArtifactDigest(
        std::string_view relative_path) const;

    /**
     * @brief Persist a new activation decision for a complete staged set.
     * @param manifest Expected group/generation, matching declared DB/Raft
     *                 boundary, strictly newer activation, and exactly one
     *                 descriptor per required artifact role. Each SHA-256
     *                 digest must match the immutable staged data.
     * @throws std::invalid_argument if identity, boundary, roles, paths, or
     *         digest encoding is invalid, or the boundary is not strictly newer.
     * @throws std::runtime_error if WAL append fails or durability is uncertain.
     *         After an append error this instance rejects further publication;
     *         strict reopen is required to determine the durable prefix.
     *         Artifact I/O errors or digest mismatches also fail publication.
     * @note The journal validates the declared DB watermark but does not parse
     *       the DB checkpoint to prove it matches the checkpoint contents.
     *       The caller must verify this correspondence and any retained Raft
     *       entry digest, durably flush staged data and parent directory
     *       entries before calling, and prevent concurrent changes while
     *       validation/publication is in progress.
     */
    void activate(Manifest manifest);

    /**
     * @brief Return and revalidate the latest selected recovery set.
     * @return The selected manifest, or `std::nullopt` when no activation
     *         record exists. An empty journal does not authorize genesis.
     * @throws std::runtime_error if the journal instance is poisoned or any
     *         selected artifact no longer matches its recorded digest.
     */
    [[nodiscard]] std::optional<Manifest> active() const;

private:
    void recoverEntry(const themis::WALStorage::Entry& entry);
    void validateManifestStructure(const Manifest& manifest) const;
    void verifyManifestArtifacts(const Manifest& manifest) const;
    [[nodiscard]] std::string digestArtifactPath(
        const std::filesystem::path& path) const;
    [[nodiscard]] std::filesystem::path resolveArtifactPath(
        std::string_view relative_path) const;

    Config config_;
    std::filesystem::path artifact_root_;
    std::filesystem::path journal_directory_;
    std::unique_ptr<themis::WALStorage> wal_;
    std::optional<Manifest> active_manifest_;
    uint64_t last_replayed_sequence_ = 0;
    size_t recovered_record_count_ = 0;
    bool poisoned_ = false;
    mutable std::mutex mutex_;
};

}  // namespace themis::sharding
