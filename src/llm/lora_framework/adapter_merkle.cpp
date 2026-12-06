/**
 * @file adapter_merkle.cpp
 * @brief Streaming SHA-256 Merkle accumulator and proof verification.
 */

#include "llm/lora_framework/adapter_merkle.h"

#include <openssl/evp.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace themis::llm::lora {
namespace {

using Digest = AdapterMerkle::Digest;

constexpr std::string_view kLeafDomain{"THEMIS-ADAPTER-CHUNK-v1\0", 24};
constexpr std::string_view kNodeDomain{"THEMIS-ADAPTER-NODE-v1\0", 23};

[[nodiscard]] Digest hashParts(
    const std::string_view domain,
    const std::span<const std::byte> first,
    const std::span<const std::byte> second = {}) {
    using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    Context context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("OpenSSL SHA-256 initialization failed");
    }

    const auto domain_bytes =
        std::as_bytes(std::span(domain.data(), domain.size()));
    if (EVP_DigestUpdate(context.get(), domain_bytes.data(),
                         domain_bytes.size()) != 1 ||
        (!first.empty() &&
         EVP_DigestUpdate(context.get(), first.data(), first.size()) != 1) ||
        (!second.empty() &&
         EVP_DigestUpdate(context.get(), second.data(), second.size()) != 1)) {
        throw std::runtime_error("OpenSSL SHA-256 update failed");
    }

    Digest digest{};
    unsigned int digest_length = 0;
    if (EVP_DigestFinal_ex(
            context.get(),
            reinterpret_cast<unsigned char*>(digest.data()),
            &digest_length) != 1 ||
        digest_length != digest.size()) {
        throw std::runtime_error("OpenSSL SHA-256 finalization failed");
    }
    return digest;
}

[[nodiscard]] Digest hashPair(const Digest& left, const Digest& right) {
    return hashParts(kNodeDomain, left, right);
}

[[nodiscard]] bool isEqual(const Digest& left, const Digest& right) noexcept {
    unsigned char difference = 0;
    for (std::size_t i = 0; i < left.size(); ++i) {
        difference |= std::to_integer<unsigned char>(left[i] ^ right[i]);
    }
    return difference == 0;
}

}  // namespace

AdapterMerkle::AdapterMerkle(
    const std::optional<std::uint64_t> proof_leaf_index)
    : proof_leaf_index_(proof_leaf_index) {}

AdapterMerkle::RangeResult AdapterMerkle::buildRangeProofs(
    std::vector<Digest> leaves,
    const std::uint64_t first,
    const std::uint64_t count) {
    const auto leaf_count = static_cast<std::uint64_t>(leaves.size());
    if (leaf_count == 0U || leaf_count > kMaxProofLeaves || count == 0U ||
        count > kMaxProofRange || first >= leaf_count || count > leaf_count - first) {
        throw std::invalid_argument("invalid bounded Merkle proof range");
    }

    RangeResult result;
    result.proofs.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        result.proofs.push_back(Proof{leaf_count, first + i, {}});
    }
    std::size_t width = leaves.size();
    std::size_t level = 0;
    while (width > 1U) {
        for (auto& proof : result.proofs) {
            const auto position = static_cast<std::size_t>(
                proof.leaf_index >> level);
            const auto sibling = position ^ std::size_t{1};
            proof.siblings.push_back(
                leaves[sibling < width ? sibling : position]);
        }
        const auto next_width = width / 2U + width % 2U;
        for (std::size_t i = 0; i < next_width; ++i) {
            const auto left = i * 2U;
            const auto right = std::min(left + 1U, width - 1U);
            leaves[i] = hashPair(leaves[left], leaves[right]);
        }
        width = next_width;
        ++level;
    }
    result.root = leaves.front();
    return result;
}

void AdapterMerkle::append(const std::span<const std::byte> chunk) {
    if (finished_) {
        throw std::logic_error("cannot append to a finished Merkle accumulator");
    }
    if (chunk.empty() || chunk.size() > kChunkBytes ||
        previous_chunk_was_short_) {
        throw std::invalid_argument("invalid 1 MiB Merkle chunk geometry");
    }
    if (leaf_count_ == std::numeric_limits<std::uint64_t>::max()) {
        throw std::length_error("Merkle leaf count overflow");
    }

    Node current{hashChunk(chunk), proof_leaf_index_ == leaf_count_};
    auto level = std::size_t{0};
    while (level < levels_.size() && levels_[level].has_value()) {
        const auto left = *levels_[level];
        if (left.contains_proof_leaf) {
            proof_siblings_.push_back(current.digest);
        } else if (current.contains_proof_leaf) {
            proof_siblings_.push_back(left.digest);
        }
        current = Node{hashPair(left.digest, current.digest),
                       left.contains_proof_leaf || current.contains_proof_leaf};
        levels_[level].reset();
        ++level;
    }
    if (level == levels_.size()) {
        levels_.emplace_back();
    }
    levels_[level] = current;
    ++leaf_count_;
    previous_chunk_was_short_ = chunk.size() != kChunkBytes;
}

AdapterMerkle::Result AdapterMerkle::finish() {
    if (finished_) {
        throw std::logic_error("Merkle accumulator already finished");
    }
    finished_ = true;
    if (leaf_count_ == 0) {
        throw std::invalid_argument("an empty Merkle tree is not supported");
    }
    if (proof_leaf_index_.has_value() &&
        *proof_leaf_index_ >= leaf_count_) {
        throw std::invalid_argument("requested Merkle proof leaf is absent");
    }

    std::optional<Node> accumulated;
    std::size_t accumulated_level = 0;
    for (std::size_t level = 0; level < levels_.size(); ++level) {
        if (!levels_[level].has_value()) {
            continue;
        }
        if (!accumulated.has_value()) {
            accumulated = *levels_[level];
            accumulated_level = level;
            continue;
        }
        while (accumulated_level < level) {
            if (accumulated->contains_proof_leaf) {
                proof_siblings_.push_back(accumulated->digest);
            }
            accumulated->digest = hashPair(
                accumulated->digest, accumulated->digest);
            ++accumulated_level;
        }

        const auto left = *levels_[level];
        if (left.contains_proof_leaf) {
            proof_siblings_.push_back(accumulated->digest);
        } else if (accumulated->contains_proof_leaf) {
            proof_siblings_.push_back(left.digest);
        }
        accumulated = Node{
            hashPair(left.digest, accumulated->digest),
            left.contains_proof_leaf || accumulated->contains_proof_leaf};
        accumulated_level = level + 1U;
    }

    if (!accumulated.has_value()) {
        throw std::logic_error("Merkle accumulator lost all tree levels");
    }

    Result result{accumulated->digest, leaf_count_, std::nullopt};
    if (proof_leaf_index_.has_value()) {
        result.proof = Proof{
            leaf_count_, *proof_leaf_index_, std::move(proof_siblings_)};
    }
    return result;
}

AdapterMerkle::Digest AdapterMerkle::sha256(
    const std::span<const std::byte> bytes) {
    using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    Context context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        (!bytes.empty() &&
         EVP_DigestUpdate(context.get(), bytes.data(), bytes.size()) != 1)) {
        throw std::runtime_error("OpenSSL SHA-256 initialization/update failed");
    }

    Digest digest{};
    unsigned int digest_length = 0;
    if (EVP_DigestFinal_ex(
            context.get(),
            reinterpret_cast<unsigned char*>(digest.data()),
            &digest_length) != 1 ||
        digest_length != digest.size()) {
        throw std::runtime_error("OpenSSL SHA-256 finalization failed");
    }
    return digest;
}

AdapterMerkle::Digest AdapterMerkle::hashChunk(
    const std::span<const std::byte> chunk) {
    if (chunk.empty() || chunk.size() > kChunkBytes) {
        throw std::invalid_argument("invalid 1 MiB Merkle chunk geometry");
    }
    return hashParts(kLeafDomain, chunk);
}

std::string AdapterMerkle::toHex(const Digest& digest) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string result(digest.size() * 2U, '0');
    for (std::size_t index = 0; index < digest.size(); ++index) {
        const auto byte = std::to_integer<unsigned char>(digest[index]);
        result[index * 2U] = kHex[byte >> 4U];
        result[index * 2U + 1U] = kHex[byte & 0x0fU];
    }
    return result;
}

bool AdapterMerkle::verifyChunk(
    const std::uint64_t chunk_index,
    const std::uint64_t leaf_count,
    const std::span<const std::byte> chunk,
    const Proof& proof,
    const Digest& expected_root) {
    if (leaf_count == 0 || chunk_index >= leaf_count ||
        proof.leaf_count != leaf_count || proof.leaf_index != chunk_index ||
        chunk.empty() ||
        chunk.size() > kChunkBytes ||
        (chunk_index + 1U < leaf_count && chunk.size() != kChunkBytes)) {
        return false;
    }

    auto current = hashChunk(chunk);
    auto index = chunk_index;
    auto level_count = leaf_count;
    std::size_t proof_position = 0;
    while (level_count > 1U) {
        if (proof_position >= proof.siblings.size()) {
            return false;
        }
        const auto& sibling = proof.siblings[proof_position++];
        const bool duplicate_last = (index % 2U == 0U) &&
                                    (index + 1U == level_count);
        if (duplicate_last && !isEqual(sibling, current)) {
            return false;
        }
        current = (index % 2U == 0U)
            ? hashPair(current, sibling)
            : hashPair(sibling, current);
        index /= 2U;
        level_count = level_count / 2U + level_count % 2U;
    }
    return proof_position == proof.siblings.size() &&
           isEqual(current, expected_root);
}

}  // namespace themis::llm::lora
