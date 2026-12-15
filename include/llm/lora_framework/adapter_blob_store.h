/**
 * @file adapter_blob_store.h
 * @brief Durable file-backed content-addressed storage for adapter artifacts.
 */

#pragma once

#include "llm/lora_framework/adapter_merkle.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace themis::llm::lora {

/**
 * @brief Local file-backed SHA-256 content-addressed adapter blob storage.
 *
 * Immutable blobs are stored at `<root>/sha256/<aa>/<digest>.<ext>`. Writes
 * stream through temporary staging files and become visible only after a
 * digest check, file flush, atomic no-replace placement, and directory
 * durability flush. Publication grants and version references are local
 * retention metadata only; they do not authorize a caller or participate in
 * Raft state. Garbage collection requires the caller to supply an
 * already-authoritative purge/grace deadline. This class provides no network
 * transfer or Raft integration. The caller owns root access controls and any
 * at-rest filesystem encryption.
 */
class AdapterBlobStore final {
public:
    /**
     * @brief Local retention metadata for seed blobs awaiting publication.
     *
     * This record is persisted beside the local CAS and is not Raft state.
     * `created_at_unix_s` is caller-supplied retention metadata; it is never
     * read from a clock or used as an apply-time input by this store.
     */
    struct PublicationGrant final {
        /** @brief Safe local shard identifier. */
        std::string shard_id;
        /** @brief Sorted, unique lowercase SHA-256 digests retained by grant. */
        std::vector<std::string> digests;
        /** @brief UUIDv4 idempotency key for this grant. */
        std::string request_id;
        /** @brief Caller-supplied Unix timestamp through 9999-12-31 UTC. */
        std::uint64_t created_at_unix_s{0};
    };

    /**
     * @brief Local reference from an immutable shard adapter version to blobs.
     *
     * This record covers the complete set of blobs needed by that version
     * across local groups. Digests must be sorted and unique. A reference is
     * retained until its caller observes a committed purge and records a
     * conservative local GC deadline.
     */
    struct VersionReference final {
        /** @brief Safe local shard identifier. */
        std::string shard_id;
        /** @brief Safe immutable adapter identifier. */
        std::string adapter_id;
        /** @brief Immutable version number within the shard and adapter. */
        std::uint64_t version{0};
        /** @brief Sorted, unique lowercase SHA-256 digests retained by version. */
        std::vector<std::string> digests;
    };

    /** @brief Outcome of one explicit local garbage-collection pass. */
    struct GarbageCollectionResult final {
        /** @brief Number of immutable CAS files durably removed. */
        std::uint64_t removed_blob_files{0};
        /** @brief Number of CAS bytes durably removed. */
        std::uint64_t removed_bytes{0};
        /** @brief Number of expired purge-reference records durably removed. */
        std::uint64_t removed_version_references{0};
    };

    /** @brief Resource limits; both limits must be positive. */
    struct Limits final {
        /** @brief Maximum individual file size accepted by put/fetch/receive. */
        std::uint64_t max_blob_bytes{4ULL * 1024ULL * 1024ULL * 1024ULL};
        /** @brief Maximum sum of immutable files under the CAS namespace. */
        std::uint64_t max_store_bytes{32ULL * 1024ULL * 1024ULL * 1024ULL};
    };

    /** @brief Immutable identity and Merkle metadata for a stored blob. */
    struct Blob final {
        /** @brief Lowercase SHA-256 identity of the complete file bytes. */
        std::string sha256;
        /** @brief File size in bytes. */
        std::uint64_t size_bytes{0};
        /** @brief Number of 1 MiB chunks, including a possible short final chunk. */
        std::uint64_t chunk_count{0};
        /** @brief Domain-separated Merkle root over the ordered chunks. */
        AdapterMerkle::Digest merkle_root{};
    };

    /** @brief Stable identity and expected integrity metadata for one receive. */
    struct ReceiveMetadata final {
        /** @brief Lowercase SHA-256 identity of the complete file bytes. */
        std::string sha256;
        /** @brief Safe filename extension for the finalized CAS path. */
        std::string extension;
        /** @brief Exact expected file size in bytes. */
        std::uint64_t size_bytes{0};
        /** @brief Exact expected number of 1 MiB chunks. */
        std::uint64_t chunk_count{0};
        /** @brief Expected domain-separated root over all chunks. */
        AdapterMerkle::Digest merkle_root{};
    };

    /** @brief Metadata returned after a chunk is verified and sent to a sink. */
    struct FetchedChunk final {
        /** @brief Zero-based selected chunk position. */
        std::uint64_t chunk_index{0};
        /** @brief Total number of chunks in the file. */
        std::uint64_t chunk_count{0};
        /** @brief SHA-256 of raw chunk bytes (not the domain-separated leaf). */
        AdapterMerkle::Digest chunk_sha256{};
        /** @brief Domain-separated Merkle root verified against the chunk. */
        AdapterMerkle::Digest merkle_root{};
        /** @brief Inclusion proof bound to chunk_index and chunk_count. */
        AdapterMerkle::Proof proof;
    };

    /** @brief Receives one complete chunk; the supplied memory is borrowed. */
    using ChunkSink =
        std::function<void(std::span<const std::byte> chunk_bytes)>;

    /** @brief Receives borrowed stream bytes that must be consumed immediately. */
    using BlobStreamSink = std::function<void(std::span<const char> bytes)>;

    /**
     * @brief Synchronously produces ordered bytes for one blob receive.
     * @note The producer must finish before returning and must not retain the
     *       sink callback.
     */
    using BlobStreamProducer =
        std::function<void(const BlobStreamSink& sink)>;

    /** @brief Receives borrowed, verified bytes and proof for one range chunk. */
    using RangeChunkSink = std::function<void(
        std::span<const std::byte> chunk_bytes, const FetchedChunk& chunk)>;

    /** @brief Cooperative cancellation and monotonic deadline for a range read. */
    struct RangeReadControl final {
        /** @brief Caller-owned cancellation state, retained by the token. */
        std::stop_token cancellation;
        /** @brief Absolute monotonic deadline; max means no deadline. */
        std::chrono::steady_clock::time_point deadline{
            std::chrono::steady_clock::time_point::max()};
    };

    /**
     * @brief Opens or initializes an owned CAS root with default limits.
     * @param root Storage root; created if absent. `sha256`, `staging`,
     *        `publication_grants`, and `version_references` are managed by
     *        this store.
     * @throws std::invalid_argument for an empty root.
     * @throws std::system_error if the root cannot be inspected, created, or
     *         durably initialized.
     * @throws std::runtime_error if persisted grants/references are malformed
     *         or corrupt, if a grant or active reference points to missing
     *         content.
     * @note Default limits are 4 GiB per blob and 32 GiB for CAS data. Existing
     *       CAS files count toward the quota on construction. Corrupt retention
     *       records and active references to missing content fail startup.
     *       Concurrent operations on one instance are thread-safe; external
     *       root mutation while the store is live is unsupported. Files are
     *       not encrypted by this class.
     */
    explicit AdapterBlobStore(std::filesystem::path root);

    /**
     * @brief Opens or initializes an owned CAS root with explicit limits.
     * @param root Storage root; created if absent.
     * @param limits Maximum accepted blob size and total on-disk CAS bytes.
     * @throws std::invalid_argument for an empty root or non-positive limits.
     * @throws std::system_error if the root cannot be inspected, created, or
     *         durably initialized.
     * @throws std::runtime_error if persisted grants/references are malformed
     *         or corrupt, if a grant or active reference points to missing
     *         content.
     */
    AdapterBlobStore(std::filesystem::path root, Limits limits);

    AdapterBlobStore(const AdapterBlobStore&) = delete;
    AdapterBlobStore& operator=(const AdapterBlobStore&) = delete;

    /**
     * @brief Streams a file into immutable content-addressed storage.
     * @param source_file Existing regular file to read; it is never modified.
     * @param expected_sha256 Expected lowercase 64-character SHA-256 digest.
     *        The stored path is derived from this value and content is checked
     *        against it before publication.
     * @param extension Safe filename extension (1-16 lowercase ASCII letters,
     *        digits, `_` or `-`; first character must be alphanumeric).
     * @return Verified blob identity, size, chunk count, and Merkle root.
     * @throws std::invalid_argument for malformed digest/extension or an empty
     *         source file.
     * @throws std::length_error when the blob or store quota limit is exceeded.
     * @throws std::runtime_error for content mismatch, I/O, durability, or
     *         cryptographic-provider failures; std::system_error for
     *         filesystem operations. Failed writes remove staging files; a
     *         file already atomically placed remains accounted for.
     * @note At most one 1 MiB chunk plus fixed I/O buffers and O(log(chunks))
     *       Merkle digests are retained. Writes for the same digest serialize.
     */
    [[nodiscard]] Blob putFile(
        const std::filesystem::path& source_file,
        std::string_view expected_sha256,
        std::string_view extension);

    /**
     * @brief Stream bytes through private staging into immutable CAS storage.
     * @param expected_sha256 Expected lowercase SHA-256 digest.
     * @param extension Safe filename extension for the final CAS object.
     * @param expected_size Exact positive number of bytes the producer must emit.
     * @param producer Synchronous source that emits ordered borrowed byte spans.
     * @return Verified blob identity, size, chunk count, and Merkle root.
     * @throws std::invalid_argument for malformed identity, zero size, or an
     *         empty producer.
     * @throws std::length_error when the expected size exceeds the configured
     *         per-blob limit or the producer emits excess bytes.
     * @throws std::runtime_error for a short stream, digest mismatch, I/O,
     *         durability, or cryptographic-provider failures.
     * @throws std::system_error for filesystem operations; producer exceptions
     *         propagate to the caller.
     * @note Staging uses exclusive files under this store's managed staging
     *       directory; the caller remains responsible for root access controls.
     *       Memory use is bounded by the producer's current frame plus fixed
     *       CAS verification buffers.
     */
    [[nodiscard]] Blob putStream(
        std::string_view expected_sha256,
        std::string_view extension,
        std::uint64_t expected_size,
        const BlobStreamProducer& producer);

    /**
     * @brief Verifies and streams one stored 1 MiB chunk to a caller sink.
     * @param sha256 Lowercase content digest identifying the blob.
     * @param extension Safe extension used by the stored filename.
     * @param chunk_index Zero-based index; must be below the blob chunk count.
     * @param sink Required callback invoked once with borrowed chunk bytes.
     *        The callback must consume/copy them before returning.
     * @return Chunk digest, blob root/count, and Merkle inclusion proof.
     * @throws std::invalid_argument for malformed identity, invalid index, or
     *         an empty callback.
     * @throws std::runtime_error if stored bytes are missing, corrupt, or
     *         unreadable; exceptions thrown by the sink are propagated.
     * @note The complete file is verified in bounded-memory streaming mode
     *       before the sink receives bytes; the requested chunk is then read
     *       and rechecked to avoid emitting data changed between passes.
     */
    [[nodiscard]] FetchedChunk fetchChunkToSink(
        std::string_view sha256,
        std::string_view extension,
        std::uint64_t chunk_index,
        const ChunkSink& sink) const;

    /**
     * @brief Verify a CAS file once and deliver an ordered chunk range with proofs.
     * @param metadata Exact expected content identity, size, count and Merkle root.
     * @param first Zero-based first chunk.
     * @param count Number of chunks, 1–256, entirely within the blob.
     * @param control Cooperative cancellation token and monotonic deadline.
     * @param sink Required callback; bytes and metadata are borrowed for the call.
     * @throws std::invalid_argument for invalid metadata, range or callback.
     * @throws std::length_error for more than 65536 blob chunks.
     * @throws std::runtime_error for inconsistent or corrupt bytes/metadata.
     * @throws std::system_error for file I/O, cancellation (operation_canceled),
     *         or expiry (timed_out); sink exceptions propagate.
     * @note One full file pass precedes any callback; each selected chunk is
     *       reread and proof-verified before delivery. Proof memory is bounded
     *       by 65536 leaf digests plus 256 paths, with one 1 MiB byte buffer.
     *       A later I/O or sink failure can follow earlier deliveries; callers
     *       must reject incomplete streams. The sink runs without store locks,
     *       but the file remains open; concurrent GC may fail on Windows.
     *       Cancellation and deadlines are checked cooperatively before and
     *       after lock acquisition, between scan and delivery chunks, and after
     *       proof construction and callbacks. They do not interrupt a lock
     *       wait, file I/O, proof construction, or a running sink callback.
     *       Callers requiring a hard RPC deadline must enforce it separately.
     *       External CAS mutation is unsupported. This API neither authorizes
     *       readers nor establishes the authority of the supplied metadata.
     */
    void fetchRangeToSink(
        const ReceiveMetadata& metadata,
        std::uint64_t first,
        std::uint64_t count,
        const RangeReadControl& control,
        const RangeChunkSink& sink) const;

    /**
     * @brief Return the next sequential chunk index for a durable local receive.
     * @param metadata Stable digest, extension, size, count, and Merkle root;
     *        later calls for this digest must provide identical values.
     * @return Next zero-based chunk index, or chunk_count when all chunks are
     *         present and ready for finalization.
     * @throws std::invalid_argument for unsafe identity or inconsistent size
     *         and chunk-count geometry.
     * @throws std::runtime_error for conflicting metadata or corrupt progress.
     * @throws std::system_error for staging or durability failures.
     * @note Progress is checksummed at `<root>/staging/<digest>.progress`;
     *       bytes are stored at `<root>/staging/<digest>.part`. A crash after
     *       writing a chunk but before advancing progress causes at most that
     *       one chunk to be requested again. This local primitive does not
     *       authorize peers or validate stream correlation.
     */
    [[nodiscard]] std::uint64_t nextReceiveChunk(
        const ReceiveMetadata& metadata);

    /**
     * @brief Verify and durably append the next chunk of a local receive.
     * @param metadata Exact stable receive metadata previously requested.
     * @param chunk_index Must be the next index; an identical, verified retry
     *        of the immediately previous committed chunk is idempotent.
     * @param chunk Non-empty chunk bytes with the exact expected chunk size.
     * @param proof Merkle inclusion proof bound to this index and chunk count.
     * @throws std::invalid_argument for unsafe identity, invalid index or
     *         chunk geometry, or a Merkle proof that does not match the root.
     * @throws std::runtime_error for conflicting/corrupt staging state.
     * @throws std::system_error for write or durability failures.
     * @note Chunk bytes are flushed before checksummed progress is atomically
     *       advanced. Caller remains responsible for authorization and stream
     *       correlation; this method is only a local storage primitive.
     */
    void receiveChunk(
        const ReceiveMetadata& metadata,
        std::uint64_t chunk_index,
        std::span<const std::byte> chunk,
        const AdapterMerkle::Proof& proof);

    /**
     * @brief Verify and atomically publish a complete staged receive to CAS.
     * @param metadata Exact stable receive metadata used for all chunks.
     * @return Verified immutable CAS blob.
     * @throws std::invalid_argument for unsafe or inconsistent metadata.
     * @throws std::length_error if the blob or store quota is exceeded; staged
     *         bytes and progress remain resumable.
     * @throws std::runtime_error if progress, full-file digest, size, chunk
     *         count, Merkle root, or an existing CAS destination is invalid.
     * @throws std::system_error for filesystem or durability failures.
     * @note Successful finalization removes durable staging files. An
     *       equivalent existing CAS object is idempotent. No peer
     *       authorization, Raft state, version reference, or GC operation is
     *       performed by finalization.
     */
    [[nodiscard]] Blob finalizeReceive(const ReceiveMetadata& metadata);

    /**
     * @brief Persist a local retention grant for verified CAS blobs.
     * @param grant Bounded grant record with a safe shard ID, UUIDv4 request
     *        ID, 1-256 sorted unique digests already present as verified CAS
     *        content, and a Unix timestamp no later than 9999-12-31 UTC.
     * @return `true` when created; `false` for an exact existing duplicate.
     * @throws std::invalid_argument for malformed fields or a request-ID
     *         conflict with a different grant.
     * @throws std::runtime_error if a digest is absent/corrupt or durable
     *         persistence fails.
     * @throws std::system_error for filesystem failures.
     * @note Persistence is local retention metadata, not authorization.
     *       Admission and authorization remain the caller's responsibility.
     *       This method does not consult the clock and the timestamp must not
     *       be consumed as an apply-time input.
     */
    [[nodiscard]] bool createPublicationGrant(const PublicationGrant& grant);

    /**
     * @brief Explicitly remove a persisted grant by its UUIDv4 request ID.
     * @param request_id Grant idempotency key.
     * @return `true` if a grant was durably released, otherwise `false`.
     * @throws std::invalid_argument for a malformed request ID.
     * @throws std::runtime_error if a persisted record is corrupt or its CAS
     *         content is missing/corrupt.
     * @throws std::system_error if removal or directory durability fails.
     */
    [[nodiscard]] bool releasePublicationGrant(std::string_view request_id);

    /**
     * @brief Return all currently persisted local retention grants.
     * @return Grants sorted by request ID.
     * @note This metadata does not authorize requests; callers must perform
     *       admission and authorization independently.
     */
    [[nodiscard]] std::vector<PublicationGrant> publicationGrants() const;

    /**
     * @brief Persist an active local reference for an immutable adapter version.
     * @param reference Safe `(shard_id, adapter_id, version)` identity and
     *        1-256 sorted unique digests already present as verified CAS
     *        content.
     * @return `true` when created; `false` for an exact existing reference.
     * @throws std::invalid_argument for malformed fields or a conflicting
     *        reference with the same version identity.
     * @throws std::runtime_error if a digest is absent/corrupt or durable
     *        persistence fails.
     * @throws std::system_error for filesystem failures.
     * @note Callers must add this reference for every locally retained,
     *       committed version before allowing GC to run. The store rejects
     *       more than 65,536 total digest references. This metadata is local
     *       retention state, not authorization or Raft state.
     */
    [[nodiscard]] bool retainVersionReference(
        const VersionReference& reference);

    /**
     * @brief Record the local GC deadline for an observed committed purge.
     * @param reference Exact reference previously retained.
     * @param eligible_after_unix_s Caller-computed conservative purge-grace
     *        deadline, no later than 9999-12-31 UTC.
     * @return `true` when newly marked; `false` for the same existing deadline.
     * @throws std::invalid_argument for malformed identity/deadline or a
     *         deadline conflicting with existing purge state.
     * @throws std::runtime_error if the reference is absent or its identity
     *         and digest set conflict with the retained record.
     * @throws std::system_error for durable persistence failures.
     * @note The caller must only call this after observing the authoritative
     *       committed purge and must include the configured grace period.
     *       The store does not consult a clock or infer Raft state.
     */
    [[nodiscard]] bool markVersionPurged(
        const VersionReference& reference,
        std::uint64_t eligible_after_unix_s);

    /**
     * @brief Remove expired, unreferenced CAS files and purge metadata.
     * @param now_unix_s Caller-supplied current Unix timestamp through
     *        9999-12-31 UTC.
     * @return Counts of CAS files/bytes and purge references durably removed.
     * @throws std::invalid_argument for a timestamp beyond year 9999.
     * @throws std::runtime_error for corrupt CAS or retention metadata.
     * @throws std::system_error for deletion or durability failures.
     * @note Active version references, unexpired purge references, and
     *       publication grants retain their digests. Unreferenced blobs
     *       without an expired purge reference are deliberately left alone.
     *       The caller must serialize this operation with authoritative
     *       reference reconciliation across all local groups.
     */
    [[nodiscard]] GarbageCollectionResult collectGarbage(
        std::uint64_t now_unix_s);

    /**
     * @brief Returns currently accounted stored bytes.
     * @return CAS file bytes counted at initialization and successful placement,
     *         less bytes durably removed by GC.
     * @note Staging files are excluded; external root mutation is unsupported.
     */
    [[nodiscard]] std::uint64_t usedBytes() const;

    /**
     * @brief Verify a CAS blob and return its complete-file and Merkle metadata.
     * @param digest Lowercase SHA-256 digest.
     * @param extension Safe file extension used by the CAS identity.
     * @return Verified metadata, or std::nullopt when the blob is absent.
     * @throws std::invalid_argument for malformed identity.
     * @throws std::runtime_error or std::system_error for unsafe or corrupt
     *         stored content.
     */
    [[nodiscard]] std::optional<Blob> inspectBlob(
        std::string_view digest,
        std::string_view extension) const;

    /**
     * @brief Return the immutable CAS path only for an existing verified blob.
     * @param digest Lowercase SHA-256 digest.
     * @param extension Safe blob extension.
     * @return Canonical managed path, or nullopt when the blob is absent.
     * @throws std::invalid_argument for an unsafe identity.
     * @throws std::runtime_error or std::system_error for corrupt/unreadable content.
     * @note The result is valid only while the store is lifetime-owned and
     *       external CAS mutation is forbidden.
     */
    [[nodiscard]] std::optional<std::filesystem::path> verifiedBlobPath(
        std::string_view digest,
        std::string_view extension) const;

private:
    struct StoredVersionReference final {
        VersionReference reference;
        std::optional<std::uint64_t> eligible_after_unix_s;
    };

    [[nodiscard]] std::filesystem::path blobPath(
        std::string_view digest,
        std::string_view extension) const;
    [[nodiscard]] std::shared_ptr<std::mutex> digestMutex(
        std::string_view digest) const;
    [[nodiscard]] bool hasVerifiedBlob(std::string_view digest) const;

    std::filesystem::path root_;
    Limits limits_;
    mutable std::mutex quota_mutex_;
    std::uint64_t used_bytes_{0};
    mutable std::mutex digest_locks_mutex_;
    mutable std::unordered_map<std::string, std::weak_ptr<std::mutex>>
        digest_locks_;
    mutable std::mutex grants_mutex_;
    std::unordered_map<std::string, PublicationGrant> grants_;
    mutable std::mutex references_mutex_;
    std::unordered_map<std::string, StoredVersionReference> references_;
    std::size_t reference_digest_count_{0};
};

}  // namespace themis::llm::lora
