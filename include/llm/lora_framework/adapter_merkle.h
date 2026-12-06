/**
 * @file adapter_merkle.h
 * @brief Bounded-memory SHA-256 Merkle primitives for LoRA adapter chunks.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace themis::llm::lora {

/**
 * @brief SHA-256 Merkle primitives over ordered 1 MiB adapter chunks.
 *
 * Stable encoding: a leaf is SHA-256 of the 24 bytes
 * `THEMIS-ADAPTER-CHUNK-v1\0` followed by chunk bytes; an internal node is
 * SHA-256 of the 23 bytes `THEMIS-ADAPTER-NODE-v1\0`, then the left and right
 * 32-byte child digests. An unpaired final node at any level is duplicated.
 * The accumulator retains only O(log(chunks)) digests and can optionally
 * produce one selected leaf's inclusion proof.
 */
class AdapterMerkle final {
public:
    using Digest = std::array<std::byte, 32>;
    static constexpr std::size_t kChunkBytes = 1024U * 1024U;
    static constexpr std::size_t kMaxProofLeaves = 65536U;
    static constexpr std::size_t kMaxProofRange = 256U;

    /**
     * @brief Inclusion proof with exact leaf identity and sibling path.
     * @note Siblings are ordered from leaf to root; verification rejects a
     *       proof when its recorded index/count differ from caller arguments.
     */
    struct Proof final {
        /** @brief Total number of leaves committed by the proof. */
        std::uint64_t leaf_count{0};
        /** @brief Exact zero-based leaf index for which this proof was made. */
        std::uint64_t leaf_index{0};
        /** @brief Sibling digests, including self-duplication at odd levels. */
        std::vector<Digest> siblings;
    };

    /** @brief Root and optional inclusion proof produced by an accumulator. */
    struct Result final {
        Digest root{};
        std::uint64_t leaf_count{0};
        std::optional<Proof> proof;
    };

    /** @brief Root and ordered proofs for a contiguous leaf range. */
    struct RangeResult final {
        /** @brief Root of all input leaves. */
        Digest root{};
        /** @brief Inclusion proofs ordered by selected leaf index. */
        std::vector<Proof> proofs;
    };

    /**
     * @brief Build proofs from already domain-separated leaf hashes.
     * @param leaves Ordered leaf hashes, consumed by value and reduced in place.
     * @param first Zero-based first selected leaf.
     * @param count Number of selected leaves, 1–256.
     * @return Root and one ordered proof per selected leaf.
     * @throws std::invalid_argument for empty/over 65536 leaves or invalid range.
     * @throws std::runtime_error if the SHA-256 provider fails.
     * @note Hashes alone do not authenticate their source; the caller must
     *       bind the returned root to independently validated metadata.
     */
    [[nodiscard]] static RangeResult buildRangeProofs(
        std::vector<Digest> leaves, std::uint64_t first, std::uint64_t count);

    /**
     * @brief Incrementally builds a root and optionally a proof for one leaf.
     * @param proof_leaf_index Leaf to prove; no proof is retained when absent.
     *        The selected index must be appended before finishing.
     * @throws std::invalid_argument for empty/oversized chunks or a requested
     *         proof index not present in the accumulated tree.
     * @throws std::logic_error if append or finish is called after finish.
     * @throws std::runtime_error if the SHA-256 provider fails.
     * @note Memory use is O(log(number of chunks)); chunks are not retained.
     */
    explicit AdapterMerkle(
        std::optional<std::uint64_t> proof_leaf_index = std::nullopt);

    /**
     * @brief Adds the next chunk in order.
     * @param chunk Non-empty bytes, no larger than kChunkBytes. Every non-final
     *        chunk must be exactly kChunkBytes.
     * @throws std::invalid_argument if chunk geometry is invalid.
     * @throws std::logic_error if the accumulator has already been finished.
     * @throws std::runtime_error if the SHA-256 provider fails.
     */
    void append(std::span<const std::byte> chunk);

    /**
     * @brief Finalizes the Merkle tree and selected inclusion proof.
     * @return Tree root, leaf count, and optional requested proof.
     * @throws std::invalid_argument for an empty tree or absent requested leaf.
     * @throws std::logic_error if called more than once.
     * @throws std::runtime_error if the SHA-256 provider fails.
     */
    [[nodiscard]] Result finish();

    /**
     * @brief Computes SHA-256 of arbitrary bytes.
     * @param bytes Input bytes; empty input is valid.
     * @return Binary SHA-256 digest.
     * @throws std::runtime_error if the configured cryptographic provider fails.
     */
    [[nodiscard]] static Digest sha256(std::span<const std::byte> bytes);

    /**
     * @brief Computes the domain-separated leaf hash for one chunk.
     * @param chunk Non-empty chunk bytes, at most kChunkBytes.
     * @return SHA-256(`THEMIS-ADAPTER-CHUNK-v1\0` || chunk).
     * @throws std::invalid_argument for invalid chunk geometry.
     * @throws std::runtime_error if the SHA-256 provider fails.
     */
    [[nodiscard]] static Digest hashChunk(
        std::span<const std::byte> chunk);

    /**
     * @brief Returns a lowercase, 64-character hexadecimal digest.
     * @param digest Binary SHA-256 digest.
     * @return Lowercase hexadecimal representation.
     */
    [[nodiscard]] static std::string toHex(const Digest& digest);

    /**
     * @brief Verifies a chunk's SHA-256 Merkle inclusion proof.
     * @param chunk_index Zero-based chunk position.
     * @param leaf_count Total number of chunks; must be non-zero.
     * @param chunk Non-empty chunk bytes with valid 1 MiB chunk geometry.
     * @param proof Sibling digests in leaf-to-root order.
     * @param expected_root Root digest to authenticate.
     * @return True only if the supplied index/count match the proof shape,
     *         canonical odd-node duplication is respected, and the root matches.
     * @note Invalid arguments and malformed proofs return false.
     * @throws std::runtime_error if the SHA-256 provider fails.
     */
    [[nodiscard]] static bool verifyChunk(
        std::uint64_t chunk_index,
        std::uint64_t leaf_count,
        std::span<const std::byte> chunk,
        const Proof& proof,
        const Digest& expected_root);

private:
    struct Node final {
        Digest digest{};
        bool contains_proof_leaf{false};
    };

    std::optional<std::uint64_t> proof_leaf_index_;
    std::vector<std::optional<Node>> levels_;
    std::vector<Digest> proof_siblings_;
    std::uint64_t leaf_count_{0};
    bool previous_chunk_was_short_{false};
    bool finished_{false};
};

}  // namespace themis::llm::lora
