#include "llm/lora_framework/adapter_blob_store.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using themis::llm::lora::AdapterBlobStore;
using themis::llm::lora::AdapterMerkle;
using PublicationGrant = AdapterBlobStore::PublicationGrant;
using ReceiveMetadata = AdapterBlobStore::ReceiveMetadata;

constexpr std::string_view kGrantRequestId =
    "123e4567-e89b-42d3-a456-426614174000";
constexpr std::string_view kOtherGrantRequestId =
    "223e4567-e89b-42d3-a456-426614174001";

[[nodiscard]] std::vector<std::byte> bytesFrom(const std::string& value) {
    const auto source = std::as_bytes(std::span(value.data(), value.size()));
    return {source.begin(), source.end()};
}

[[nodiscard]] std::string digestOf(
    const std::span<const std::byte> bytes) {
    return AdapterMerkle::toHex(AdapterMerkle::sha256(bytes));
}

struct ReceiveFixture final {
    ReceiveMetadata metadata;
    std::vector<AdapterMerkle::Proof> proofs;
};

[[nodiscard]] ReceiveFixture receiveFixture(
    const std::span<const std::byte> payload,
    const std::string_view extension = "gguf") {
    const auto count = static_cast<std::uint64_t>(
        ((payload.size() - 1U) / AdapterMerkle::kChunkBytes) + 1U);
    AdapterMerkle tree;
    std::size_t offset = 0;
    while (offset < payload.size()) {
        const auto size = std::min(
            AdapterMerkle::kChunkBytes, payload.size() - offset);
        tree.append(payload.subspan(offset, size));
        offset += size;
    }
    const auto root = tree.finish().root;
    ReceiveFixture fixture{
        ReceiveMetadata{
            digestOf(payload), std::string(extension),
            static_cast<std::uint64_t>(payload.size()), count, root},
        {}};
    fixture.proofs.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t selected = 0; selected < count; ++selected) {
        AdapterMerkle proof_tree(selected);
        offset = 0;
        while (offset < payload.size()) {
            const auto size = std::min(
                AdapterMerkle::kChunkBytes, payload.size() - offset);
            proof_tree.append(payload.subspan(offset, size));
            offset += size;
        }
        fixture.proofs.push_back(*proof_tree.finish().proof);
    }
    return fixture;
}

[[nodiscard]] std::span<const std::byte> receiveChunkBytes(
    const std::span<const std::byte> payload,
    const std::uint64_t chunk_index) {
    const auto offset = static_cast<std::size_t>(
        chunk_index * AdapterMerkle::kChunkBytes);
    return payload.subspan(
        offset, std::min(AdapterMerkle::kChunkBytes, payload.size() - offset));
}

[[nodiscard]] std::vector<std::byte> makeBytes(const std::size_t count) {
    std::vector<std::byte> result(count);
    for (std::size_t index = 0; index < count; ++index) {
        result[index] = static_cast<std::byte>((index * 37U + 11U) & 0xffU);
    }
    return result;
}

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        static std::atomic<std::uint64_t> next_id{0};
        const auto stamp = std::chrono::steady_clock::now()
                               .time_since_epoch()
                               .count();
        path_ = std::filesystem::temp_directory_path() /
            ("themis-adapter-cas-" + std::to_string(stamp) + "-" +
             std::to_string(next_id.fetch_add(1, std::memory_order_relaxed)));
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void writeFile(
    const std::filesystem::path& path,
    const std::span<const std::byte> bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(output.is_open());
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    ASSERT_TRUE(output.good());
}

[[nodiscard]] std::size_t stagingEntryCount(
    const std::filesystem::path& root) {
    const auto staging = root / "staging";
    if (!std::filesystem::exists(staging)) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(
        std::filesystem::directory_iterator(staging),
        std::filesystem::directory_iterator{}));
}

TEST(AdapterMerkleTests, DomainSeparatedEncodingHasStableLeafVector) {
    const auto chunk = bytesFrom("abc");
    EXPECT_EQ(
        AdapterMerkle::toHex(AdapterMerkle::hashChunk(chunk)),
        "7d55850ea4ba82dae67ddbc1e2f3d023b4eeb74f80da192d68eda4f4b42f3cf9");
    EXPECT_NE(
        AdapterMerkle::hashChunk(chunk),
        AdapterMerkle::sha256(chunk));
}

TEST(AdapterMerkleTests, OddLeafIsDuplicatedAndProofBindsIndexAndCount) {
    const auto first = makeBytes(AdapterMerkle::kChunkBytes);
    const auto second = makeBytes(AdapterMerkle::kChunkBytes);
    const auto last = bytesFrom("odd final leaf");
    AdapterMerkle accumulator(2U);
    accumulator.append(first);
    accumulator.append(second);
    accumulator.append(last);
    const auto tree = accumulator.finish();

    ASSERT_TRUE(tree.proof.has_value());
    ASSERT_EQ(tree.leaf_count, 3U);
    ASSERT_EQ(tree.proof->leaf_count, 3U);
    ASSERT_EQ(tree.proof->leaf_index, 2U);
    ASSERT_EQ(tree.proof->siblings.size(), 2U);
    EXPECT_EQ(
        AdapterMerkle::toHex(tree.root),
        "cc89c01c1b0e695cd1d4217b4ba4ed05d215ccf46b214a7a0e219614250307a1");
    EXPECT_EQ(tree.proof->siblings.front(), AdapterMerkle::hashChunk(last));
    EXPECT_TRUE(AdapterMerkle::verifyChunk(
        2U, 3U, last, *tree.proof, tree.root));

    auto wrong_index = *tree.proof;
    wrong_index.leaf_index = 1U;
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        2U, 3U, last, wrong_index, tree.root));
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        2U, 4U, last, *tree.proof, tree.root));

    auto corrupt_duplicate = *tree.proof;
    corrupt_duplicate.siblings.front()[0] ^= std::byte{1};
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        2U, 3U, last, corrupt_duplicate, tree.root));

    auto extra_sibling = *tree.proof;
    extra_sibling.siblings.push_back(tree.root);
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        2U, 3U, last, extra_sibling, tree.root));
}

TEST(AdapterMerkleTests, RejectsOverflowingUntrustedLeafCount) {
    const auto first = makeBytes(AdapterMerkle::kChunkBytes);
    auto second = makeBytes(AdapterMerkle::kChunkBytes);
    second.front() ^= std::byte{1};
    AdapterMerkle accumulator(0U);
    accumulator.append(first);
    accumulator.append(second);
    const auto tree = accumulator.finish();

    ASSERT_TRUE(tree.proof.has_value());
    auto malformed_proof = *tree.proof;
    const auto oversized_count = std::numeric_limits<std::uint64_t>::max();
    malformed_proof.leaf_count = oversized_count;
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        0U, oversized_count, first, malformed_proof, tree.root));
}

TEST(AdapterMerkleTests, RejectsInvalidChunkGeometryAndEmptyTree) {
    AdapterMerkle empty;
    EXPECT_THROW((void)empty.finish(), std::invalid_argument);

    AdapterMerkle partial_then_more;
    const auto short_chunk = bytesFrom("short");
    const auto full_chunk = makeBytes(AdapterMerkle::kChunkBytes);
    partial_then_more.append(short_chunk);
    EXPECT_THROW(partial_then_more.append(full_chunk), std::invalid_argument);

    AdapterMerkle invalid_proof_target(1U);
    invalid_proof_target.append(short_chunk);
    EXPECT_THROW((void)invalid_proof_target.finish(), std::invalid_argument);
}

TEST(AdapterMerkleTests, OneChunkProofHasNoSiblings) {
    const auto only = bytesFrom("single chunk");
    AdapterMerkle accumulator(0U);
    accumulator.append(only);
    const auto tree = accumulator.finish();

    ASSERT_TRUE(tree.proof.has_value());
    EXPECT_EQ(tree.proof->leaf_count, 1U);
    EXPECT_EQ(tree.proof->leaf_index, 0U);
    EXPECT_TRUE(tree.proof->siblings.empty());
    EXPECT_TRUE(AdapterMerkle::verifyChunk(
        0U, 1U, only, *tree.proof, tree.root));
    EXPECT_FALSE(AdapterMerkle::verifyChunk(
        0U, 2U, only, *tree.proof, tree.root));
}

TEST(AdapterBlobStoreTests, PutAndFetchStreamWithVerifiedMerkleProof) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(2U * AdapterMerkle::kChunkBytes + 37U);
    const auto source = temporary.path() / "adapter.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");

    const auto expected_digest = digestOf(payload);
    const auto blob = store.putFile(source, expected_digest, "gguf");
    EXPECT_EQ(blob.sha256, expected_digest);
    EXPECT_EQ(blob.size_bytes, payload.size());
    EXPECT_EQ(blob.chunk_count, 3U);
    EXPECT_EQ(store.usedBytes(), payload.size());
    EXPECT_TRUE(std::filesystem::is_regular_file(
        temporary.path() / "cas" / "sha256" / expected_digest.substr(0, 2) /
        (expected_digest + ".gguf")));

    std::vector<std::byte> fetched;
    const auto chunk = store.fetchChunkToSink(
        expected_digest, "gguf", 2U,
        [&](const std::span<const std::byte> bytes) {
            fetched.assign(bytes.begin(), bytes.end());
        });
    const auto expected_last = std::span(payload).subspan(
        2U * AdapterMerkle::kChunkBytes);
    EXPECT_EQ(fetched.size(), expected_last.size());
    EXPECT_TRUE(std::equal(fetched.begin(), fetched.end(), expected_last.begin()));
    EXPECT_EQ(chunk.chunk_index, 2U);
    EXPECT_EQ(chunk.chunk_count, 3U);
    EXPECT_EQ(chunk.merkle_root, blob.merkle_root);
    EXPECT_TRUE(AdapterMerkle::verifyChunk(
        chunk.chunk_index, chunk.chunk_count, fetched, chunk.proof,
        chunk.merkle_root));
}

TEST(AdapterBlobStoreTests, PutStreamBoundsInputAndVerifiesContent) {
    TemporaryDirectory temporary;
    AdapterBlobStore store(temporary.path() / "cas");
    const std::string payload(256U * 1024U + 13U, 'a');
    const auto payload_bytes =
        std::as_bytes(std::span(payload.data(), payload.size()));
    const auto expected_digest = digestOf(payload_bytes);

    const auto blob = store.putStream(
        expected_digest, "gguf", payload.size(),
        [&payload](const AdapterBlobStore::BlobStreamSink& sink) {
            constexpr std::size_t frame_bytes = 16U * 1024U;
            for (std::size_t offset = 0; offset < payload.size();
                 offset += frame_bytes) {
                const auto frame_size =
                    std::min(frame_bytes, payload.size() - offset);
                sink(std::span<const char>(
                    payload.data() + offset, frame_size));
            }
        });
    EXPECT_EQ(blob.sha256, expected_digest);
    EXPECT_EQ(blob.size_bytes, payload.size());
    ASSERT_TRUE(store.inspectBlob(expected_digest, "gguf").has_value());
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);

    EXPECT_THROW(
        store.putStream(
            expected_digest, "gguf", payload.size(),
            [](const AdapterBlobStore::BlobStreamSink& sink) {
                sink(std::span<const char>("short", 5U));
            }),
        std::runtime_error);
    EXPECT_THROW(
        store.putStream(
            expected_digest, "gguf", 4U,
            [](const AdapterBlobStore::BlobStreamSink& sink) {
                sink(std::span<const char>("oversized", 9U));
            }),
        std::length_error);
    const std::string wrong_content(payload.size(), 'b');
    EXPECT_THROW(
        store.putStream(
            expected_digest, "gguf", wrong_content.size(),
            [&wrong_content](const AdapterBlobStore::BlobStreamSink& sink) {
                sink(std::span<const char>(
                    wrong_content.data(), wrong_content.size()));
            }),
        std::runtime_error);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, PutStreamCleansUpAfterProducerFailure) {
    TemporaryDirectory temporary;
    AdapterBlobStore store(temporary.path() / "cas");
    const std::string payload = "adapter bytes";
    const auto digest =
        digestOf(std::as_bytes(std::span(payload.data(), payload.size())));

    EXPECT_THROW(
        (void)store.putStream(
            digest, "gguf", payload.size(),
            [&payload](const AdapterBlobStore::BlobStreamSink& sink) {
                sink(std::span<const char>(payload.data(), 3U));
                throw std::runtime_error("producer failed");
            }),
        std::runtime_error);
    EXPECT_EQ(store.usedBytes(), 0U);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
    EXPECT_FALSE(store.inspectBlob(digest, "gguf").has_value());

    const auto stored = store.putStream(
        digest, "gguf", payload.size(),
        [&payload](const AdapterBlobStore::BlobStreamSink& sink) {
            sink(std::span<const char>(payload.data(), payload.size()));
        });
    EXPECT_EQ(stored.sha256, digest);
    EXPECT_EQ(store.usedBytes(), payload.size());
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, PutStreamRejectsInvalidSizeBeforeCallingProducer) {
    TemporaryDirectory temporary;
    AdapterBlobStore store(
        temporary.path() / "cas", AdapterBlobStore::Limits{8U, 8U});
    bool producer_called = false;
    const auto producer = [&producer_called](
                              const AdapterBlobStore::BlobStreamSink&) {
        producer_called = true;
    };
    const std::string digest(64, 'a');

    EXPECT_THROW((void)store.putStream(digest, "gguf", 0U, producer),
                 std::invalid_argument);
    EXPECT_THROW((void)store.putStream(digest, "gguf", 9U, producer),
                 std::length_error);
    EXPECT_FALSE(producer_called);
    EXPECT_EQ(store.usedBytes(), 0U);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, InspectBlobReturnsVerifiedMetadataOrAbsence) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(AdapterMerkle::kChunkBytes + 17U);
    const auto source = temporary.path() / "adapter.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);

    EXPECT_FALSE(store.inspectBlob(digest, "gguf").has_value());
    const auto inserted = store.putFile(source, digest, "gguf");
    const auto inspected = store.inspectBlob(digest, "gguf");

    ASSERT_TRUE(inspected.has_value());
    EXPECT_EQ(inspected->sha256, inserted.sha256);
    EXPECT_EQ(inspected->size_bytes, inserted.size_bytes);
    EXPECT_EQ(inspected->chunk_count, inserted.chunk_count);
    EXPECT_EQ(inspected->merkle_root, inserted.merkle_root);
    const auto path = store.verifiedBlobPath(digest, "gguf");
    ASSERT_TRUE(path.has_value());
    EXPECT_TRUE(std::filesystem::is_regular_file(*path));
    EXPECT_FALSE(store.verifiedBlobPath(digest, "safetensors").has_value());
}

TEST(AdapterMerkleTests, RangeProofsMatchStreamingTreeAcrossOddWidths) {
    const auto full = makeBytes(AdapterMerkle::kChunkBytes);
    const auto tail = bytesFrom("tail");
    for (std::size_t count : {1U, 2U, 3U, 5U, 7U, 8U, 9U}) {
        std::vector<AdapterMerkle::Digest> leaves;
        AdapterMerkle streaming;
        for (std::size_t i = 0; i < count; ++i) {
            const auto bytes = i + 1U == count
                ? std::span<const std::byte>(tail)
                : std::span<const std::byte>(full);
            leaves.push_back(AdapterMerkle::hashChunk(bytes));
            streaming.append(bytes);
        }
        const auto result = AdapterMerkle::buildRangeProofs(leaves, 0, count);
        EXPECT_EQ(result.root, streaming.finish().root);
        ASSERT_EQ(result.proofs.size(), count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto bytes = i + 1U == count
                ? std::span<const std::byte>(tail)
                : std::span<const std::byte>(full);
            EXPECT_TRUE(AdapterMerkle::verifyChunk(
                i, count, bytes, result.proofs[i], result.root));
        }
    }
    std::vector<AdapterMerkle::Digest> one{AdapterMerkle::hashChunk(tail)};
    EXPECT_THROW((void)AdapterMerkle::buildRangeProofs(one, 0, 0),
                 std::invalid_argument);
    EXPECT_THROW((void)AdapterMerkle::buildRangeProofs(one, UINT64_MAX, 2),
                 std::invalid_argument);
    EXPECT_THROW((void)AdapterMerkle::buildRangeProofs(one, 0, 257),
                 std::invalid_argument);
    EXPECT_THROW((void)AdapterMerkle::buildRangeProofs(
        std::vector<AdapterMerkle::Digest>(65537), 0, 1),
        std::invalid_argument);
    auto many = std::vector<AdapterMerkle::Digest>(257, one.front());
    const auto bounded = AdapterMerkle::buildRangeProofs(many, 1, 256);
    ASSERT_EQ(bounded.proofs.size(), 256U);
    EXPECT_EQ(bounded.proofs.back().leaf_index, 256U);
    EXPECT_TRUE(AdapterMerkle::verifyChunk(
        256U, 257U, tail, bounded.proofs.back(), bounded.root));
}

TEST(AdapterBlobStoreTests, RangeFetchVerifiesMetadataAndProofsOncePerRange) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(4U * AdapterMerkle::kChunkBytes + 37U);
    const auto source = temporary.path() / "adapter.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto blob = store.putFile(source, digestOf(payload), "gguf");
    ReceiveMetadata metadata{
        blob.sha256, "gguf", blob.size_bytes, blob.chunk_count, blob.merkle_root};
    AdapterBlobStore receiver(temporary.path() / "receiver");
    EXPECT_EQ(receiver.nextReceiveChunk(metadata), 0U);
    store.fetchRangeToSink(metadata, 0, 5, {},
        [&](const std::span<const std::byte> bytes,
            const AdapterBlobStore::FetchedChunk& chunk) {
            EXPECT_EQ(store.usedBytes(), blob.size_bytes);
            receiver.receiveChunk(metadata, chunk.chunk_index, bytes, chunk.proof);
        });
    EXPECT_EQ(receiver.finalizeReceive(metadata).merkle_root, blob.merkle_root);
    std::uint64_t delivered = 0;
    store.fetchRangeToSink(metadata, 1, 4, {},
        [&](const std::span<const std::byte> bytes,
            const AdapterBlobStore::FetchedChunk& chunk) {
            const auto expected = receiveChunkBytes(payload, 1U + delivered);
            EXPECT_TRUE(std::equal(bytes.begin(), bytes.end(), expected.begin(),
                                   expected.end()));
            EXPECT_EQ(chunk.chunk_index, 1U + delivered);
            EXPECT_EQ(chunk.chunk_sha256, AdapterMerkle::sha256(bytes));
            EXPECT_TRUE(AdapterMerkle::verifyChunk(
                chunk.chunk_index, metadata.chunk_count, bytes, chunk.proof,
                metadata.merkle_root));
            ++delivered;
        });
    EXPECT_EQ(delivered, 4U);

    const auto sink = [&](std::span<const std::byte>,
                          const AdapterBlobStore::FetchedChunk&) { ++delivered; };
    EXPECT_THROW(store.fetchRangeToSink(metadata, 0, 0, {}, sink), std::invalid_argument);
    EXPECT_THROW(store.fetchRangeToSink(metadata, UINT64_MAX, 2, {}, sink), std::invalid_argument);
    EXPECT_THROW(store.fetchRangeToSink(metadata, 4, 2, {}, sink), std::invalid_argument);
    EXPECT_THROW(store.fetchRangeToSink(metadata, 0, 257, {}, sink), std::invalid_argument);
    EXPECT_THROW(store.fetchRangeToSink(metadata, 0, 1, {}, {}), std::invalid_argument);
    auto bad = metadata;
    bad.merkle_root[0] ^= std::byte{1};
    EXPECT_THROW(store.fetchRangeToSink(bad, 0, 1, {}, sink), std::runtime_error);
    bad = metadata;
    ++bad.size_bytes;
    EXPECT_THROW(store.fetchRangeToSink(bad, 0, 1, {}, sink), std::runtime_error);
    EXPECT_EQ(delivered, 4U);

    std::size_t calls = 0;
    EXPECT_THROW(store.fetchRangeToSink(metadata, 0, 3, {},
        [&](std::span<const std::byte>, const AdapterBlobStore::FetchedChunk&) {
            if (++calls == 2U) throw std::runtime_error("cancelled");
        }), std::runtime_error);
    EXPECT_EQ(calls, 2U);

    auto corrupted = payload;
    corrupted[0] ^= std::byte{1};
    const auto cas_file = temporary.path() / "cas" / "sha256" /
        blob.sha256.substr(0, 2) / (blob.sha256 + ".gguf");
    writeFile(cas_file, corrupted);
    EXPECT_THROW(store.fetchRangeToSink(metadata, 1, 2, {}, sink), std::runtime_error);
    EXPECT_EQ(delivered, 4U);
}

TEST(AdapterBlobStoreTests, RangeFetchRejectsExcessiveProofLeavesBeforeOpening) {
    TemporaryDirectory temporary;
    constexpr std::uint64_t chunks = AdapterMerkle::kMaxProofLeaves + 1U;
    constexpr std::uint64_t size = chunks * AdapterMerkle::kChunkBytes;
    AdapterBlobStore store(temporary.path() / "cas",
                           AdapterBlobStore::Limits{size, size});
    ReceiveMetadata metadata{std::string(64, '0'), "gguf", size, chunks, {}};
    EXPECT_THROW(store.fetchRangeToSink(metadata, 0, 1, {},
        [](std::span<const std::byte>, const AdapterBlobStore::FetchedChunk&) {}),
        std::length_error);
}

TEST(AdapterBlobStoreTests, RangeReadCancellationAndDeadlineDoNotReportCompletion) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(2U * AdapterMerkle::kChunkBytes + 1U);
    const auto source = temporary.path() / "adapter.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto blob = store.putFile(source, digestOf(payload), "gguf");
    const ReceiveMetadata metadata{
        blob.sha256, "gguf", blob.size_bytes, blob.chunk_count, blob.merkle_root};
    std::size_t delivered = 0;
    const auto sink = [&](std::span<const std::byte>,
                          const AdapterBlobStore::FetchedChunk&) { ++delivered; };
    const auto expect_error = [](const auto& operation, const std::errc expected) {
        try {
            operation();
            FAIL() << "expected an interrupted range read";
        } catch (const std::system_error& error) {
            EXPECT_EQ(error.code(), std::make_error_code(expected));
        }
    };

    std::stop_source cancelled;
    cancelled.request_stop();
    expect_error([&] {
        store.fetchRangeToSink(metadata, 0, 3, {cancelled.get_token()}, sink);
    }, std::errc::operation_canceled);
    expect_error([&] {
        store.fetchRangeToSink(metadata, 0, 3,
            {{}, std::chrono::steady_clock::now()}, sink);
    }, std::errc::timed_out);
    EXPECT_EQ(delivered, 0U);

    std::stop_source interrupted;
    AdapterBlobStore receiver(temporary.path() / "receiver");
    ASSERT_EQ(receiver.nextReceiveChunk(metadata), 0U);
    expect_error([&] {
        store.fetchRangeToSink(metadata, 0, 3, {interrupted.get_token()},
            [&](const std::span<const std::byte> bytes,
                const AdapterBlobStore::FetchedChunk& chunk) {
                receiver.receiveChunk(metadata, chunk.chunk_index, bytes, chunk.proof);
                interrupted.request_stop();
            });
    }, std::errc::operation_canceled);
    EXPECT_EQ(receiver.nextReceiveChunk(metadata), 1U);
    store.fetchRangeToSink(metadata, 1, 2, {},
        [&](const std::span<const std::byte> bytes,
            const AdapterBlobStore::FetchedChunk& chunk) {
            receiver.receiveChunk(metadata, chunk.chunk_index, bytes, chunk.proof);
        });
    EXPECT_EQ(receiver.finalizeReceive(metadata).sha256, blob.sha256);

    AdapterBlobStore::RangeReadControl expires_during_sink;
    expect_error([&] {
        store.fetchRangeToSink(metadata, 2, 1, expires_during_sink,
            [&](std::span<const std::byte>, const AdapterBlobStore::FetchedChunk&) {
                expires_during_sink.deadline = std::chrono::steady_clock::now();
            });
    }, std::errc::timed_out);
}

TEST(AdapterBlobStoreTests, ConcurrentDuplicateWritesAreEquivalent) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(8192U);
    const auto source = temporary.path() / "adapter.safetensors";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto expected_digest = digestOf(payload);

    std::vector<std::future<AdapterBlobStore::Blob>> writes;
    for (int i = 0; i < 6; ++i) {
        writes.emplace_back(std::async(std::launch::async, [&] {
            return store.putFile(source, expected_digest, "safetensors");
        }));
    }
    for (auto& write : writes) {
        const auto blob = write.get();
        EXPECT_EQ(blob.sha256, expected_digest);
        EXPECT_EQ(blob.size_bytes, payload.size());
    }
    EXPECT_EQ(store.usedBytes(), payload.size());
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, ConcurrentDistinctBlobsSharePrefixDirectory) {
    TemporaryDirectory temporary;
    AdapterBlobStore store(temporary.path() / "cas");

    struct Candidate final {
        std::filesystem::path source;
        std::string digest;
    };
    std::vector<Candidate> candidates;
    std::string shared_prefix;
    for (std::size_t index = 0;
         index < 10000U && candidates.size() < 8U;
         ++index) {
        const auto payload = bytesFrom("shared-prefix-" + std::to_string(index));
        const auto digest = digestOf(payload);
        const auto prefix = digest.substr(0, 2);
        if (shared_prefix.empty()) {
            shared_prefix = prefix;
        }
        if (prefix != shared_prefix) {
            continue;
        }
        const auto source = temporary.path() /
            ("adapter_" + std::to_string(index) + ".gguf");
        writeFile(source, payload);
        candidates.push_back(Candidate{source, digest});
    }
    ASSERT_EQ(candidates.size(), 8U);

    std::promise<void> start_promise;
    const auto start = start_promise.get_future().share();
    std::vector<std::future<AdapterBlobStore::Blob>> writes;
    for (const auto& candidate : candidates) {
        writes.emplace_back(std::async(
            std::launch::async,
            [&store, start, source = candidate.source, digest = candidate.digest] {
                start.wait();
                return store.putFile(source, digest, "gguf");
            }));
    }
    start_promise.set_value();

    std::uint64_t total_bytes = 0;
    for (auto& write : writes) {
        const auto blob = write.get();
        EXPECT_EQ(blob.sha256.substr(0, 2), shared_prefix);
        total_bytes += blob.size_bytes;
    }
    EXPECT_EQ(store.usedBytes(), total_bytes);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, RejectsMalformedIdentityAndMismatchedContent) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("adapter bytes");
    const auto source = temporary.path() / "adapter.bin";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");

    EXPECT_THROW(
        (void)store.putFile(source, std::string(64U, 'A'), "bin"),
        std::invalid_argument);
    EXPECT_THROW(
        (void)store.putFile(source, digestOf(payload), "../bin"),
        std::invalid_argument);
    EXPECT_THROW(
        (void)store.putFile(
            source, std::string(64U, '0'), "bin"),
        std::runtime_error);
    EXPECT_THROW(
        (void)store.putFile(
            temporary.path() / "missing.bin", digestOf(payload), "bin"),
        std::runtime_error);
    EXPECT_EQ(store.usedBytes(), 0U);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, RejectsCorruptedStoredBytesBeforeCallingSink) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(1024U);
    const auto source = temporary.path() / "adapter.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);
    const auto blob = store.putFile(source, digest, "gguf");
    const auto stored = temporary.path() / "cas" / "sha256" /
        digest.substr(0, 2) / (digest + ".gguf");

    auto corrupted = payload;
    corrupted.front() ^= std::byte{1};
    writeFile(stored, corrupted);

    EXPECT_THROW(
        (void)store.inspectBlob(digest, "gguf"),
        std::runtime_error);
    bool sink_called = false;
    EXPECT_THROW(
        (void)store.fetchChunkToSink(
            blob.sha256, "gguf", 0U,
            [&sink_called](const std::span<const std::byte>) {
                sink_called = true;
            }),
        std::runtime_error);
    EXPECT_FALSE(sink_called);
}

TEST(AdapterBlobStoreTests, EnforcesBlobAndStoreLimitsAndCleansFailedStaging) {
    TemporaryDirectory temporary;
    const auto too_large = makeBytes(11U);
    const auto first = makeBytes(6U);
    auto second = makeBytes(6U);
    second.front() ^= std::byte{1};
    const auto large_path = temporary.path() / "large.bin";
    const auto first_path = temporary.path() / "first.bin";
    const auto second_path = temporary.path() / "second.bin";
    writeFile(large_path, too_large);
    writeFile(first_path, first);
    writeFile(second_path, second);

    AdapterBlobStore store(
        temporary.path() / "cas",
        AdapterBlobStore::Limits{10U, 10U});
    EXPECT_THROW(
        (void)store.putFile(large_path, digestOf(too_large), "bin"),
        std::length_error);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);

    (void)store.putFile(first_path, digestOf(first), "bin");
    EXPECT_THROW(
        (void)store.putFile(second_path, digestOf(second), "bin"),
        std::length_error);
    EXPECT_EQ(store.usedBytes(), first.size());
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, EmptyInputAndFetchBoundsFailClosed) {
    TemporaryDirectory temporary;
    const std::vector<std::byte> empty;
    const auto empty_path = temporary.path() / "empty.bin";
    writeFile(empty_path, empty);
    const auto payload = bytesFrom("one chunk");
    const auto source = temporary.path() / "valid.bin";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");

    EXPECT_THROW(
        (void)store.putFile(empty_path, digestOf(empty), "bin"),
        std::invalid_argument);
    const auto blob = store.putFile(source, digestOf(payload), "bin");
    EXPECT_THROW(
        (void)store.fetchChunkToSink(
            blob.sha256, "bin", 1U,
            [](std::span<const std::byte>) {}),
        std::invalid_argument);
    EXPECT_THROW(
        (void)store.fetchChunkToSink(
            std::string(64U, 'A'), "bin", 0U,
            [](std::span<const std::byte>) {}),
        std::invalid_argument);
    EXPECT_EQ(stagingEntryCount(temporary.path() / "cas"), 0U);
}

TEST(AdapterBlobStoreTests, ReceiveResumesExactlyAfterStoreReopenAndFinalizes) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = makeBytes(AdapterMerkle::kChunkBytes + 29U);
    const auto fixture = receiveFixture(payload);
    {
        AdapterBlobStore store(root);
        EXPECT_EQ(store.nextReceiveChunk(fixture.metadata), 0U);
        store.receiveChunk(
            fixture.metadata, 0U, receiveChunkBytes(payload, 0U),
            fixture.proofs[0]);
        EXPECT_EQ(store.nextReceiveChunk(fixture.metadata), 1U);
    }
    {
        std::ofstream interrupted_part(
            root / "staging" / (fixture.metadata.sha256 + ".part"),
            std::ios::binary | std::ios::app);
        const auto uncommitted = receiveChunkBytes(payload, 1U);
        interrupted_part.write(
            reinterpret_cast<const char*>(uncommitted.data()),
            static_cast<std::streamsize>(uncommitted.size()));
        ASSERT_TRUE(interrupted_part.good());
    }

    AdapterBlobStore reopened(root);
    EXPECT_EQ(reopened.nextReceiveChunk(fixture.metadata), 1U);
    reopened.receiveChunk(
        fixture.metadata, 1U, receiveChunkBytes(payload, 1U),
        fixture.proofs[1]);
    EXPECT_EQ(
        reopened.nextReceiveChunk(fixture.metadata),
        fixture.metadata.chunk_count);
    const auto blob = reopened.finalizeReceive(fixture.metadata);
    EXPECT_EQ(blob.sha256, fixture.metadata.sha256);
    EXPECT_EQ(blob.size_bytes, payload.size());
    EXPECT_EQ(blob.chunk_count, fixture.metadata.chunk_count);
    EXPECT_EQ(blob.merkle_root, fixture.metadata.merkle_root);
    EXPECT_EQ(reopened.usedBytes(), payload.size());

    std::vector<std::byte> fetched;
    (void)reopened.fetchChunkToSink(
        fixture.metadata.sha256, fixture.metadata.extension, 1U,
        [&](const std::span<const std::byte> bytes) {
            fetched.assign(bytes.begin(), bytes.end());
        });
    const auto expected = receiveChunkBytes(payload, 1U);
    EXPECT_TRUE(std::equal(fetched.begin(), fetched.end(), expected.begin()));
    EXPECT_EQ(stagingEntryCount(root), 0U);
}

TEST(AdapterBlobStoreTests, ReceiveRejectsBadProofOrderAndChangedMetadata) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = makeBytes(AdapterMerkle::kChunkBytes + 5U);
    const auto fixture = receiveFixture(payload);
    AdapterBlobStore store(root);
    EXPECT_EQ(store.nextReceiveChunk(fixture.metadata), 0U);

    auto invalid_proof = fixture.proofs[0];
    invalid_proof.siblings.push_back(fixture.metadata.merkle_root);
    EXPECT_THROW(
        store.receiveChunk(
            fixture.metadata, 0U, receiveChunkBytes(payload, 0U), invalid_proof),
        std::invalid_argument);
    EXPECT_EQ(store.nextReceiveChunk(fixture.metadata), 0U);

    EXPECT_THROW(
        store.receiveChunk(
            fixture.metadata, 1U, receiveChunkBytes(payload, 1U),
            fixture.proofs[1]),
        std::invalid_argument);
    auto changed = fixture.metadata;
    changed.extension = "safetensors";
    EXPECT_THROW((void)store.nextReceiveChunk(changed), std::runtime_error);
    EXPECT_EQ(store.nextReceiveChunk(fixture.metadata), 0U);
}

TEST(AdapterBlobStoreTests, ReceiveRejectsFinalDigestRootAndSizeMismatches) {
    const auto payload = makeBytes(97U);
    const auto fixture = receiveFixture(payload);

    {
        TemporaryDirectory temporary;
        auto wrong_digest = fixture.metadata;
        wrong_digest.sha256 = std::string(64U, '0');
        AdapterBlobStore store(temporary.path() / "cas");
        (void)store.nextReceiveChunk(wrong_digest);
        store.receiveChunk(
            wrong_digest, 0U, payload, fixture.proofs[0]);
        EXPECT_THROW(
            (void)store.finalizeReceive(wrong_digest), std::runtime_error);
        EXPECT_FALSE(std::filesystem::exists(
            temporary.path() / "cas" / "staging" /
            (wrong_digest.sha256 + ".part")));
        EXPECT_EQ(store.nextReceiveChunk(wrong_digest), 0U);
    }
    {
        TemporaryDirectory temporary;
        auto altered = payload;
        altered.back() ^= std::byte{1};
        auto wrong_root = fixture.metadata;
        wrong_root.sha256 = digestOf(altered);
        AdapterBlobStore store(temporary.path() / "cas");
        (void)store.nextReceiveChunk(wrong_root);
        store.receiveChunk(
            wrong_root, 0U, payload, fixture.proofs[0]);
        writeFile(
            temporary.path() / "cas" / "staging" /
                (wrong_root.sha256 + ".part"),
            altered);
        EXPECT_THROW(
            (void)store.finalizeReceive(wrong_root), std::runtime_error);
        EXPECT_FALSE(std::filesystem::exists(
            temporary.path() / "cas" / "staging" /
            (wrong_root.sha256 + ".progress")));
        EXPECT_EQ(store.nextReceiveChunk(wrong_root), 0U);
    }
    {
        TemporaryDirectory temporary;
        AdapterBlobStore store(temporary.path() / "cas");
        (void)store.nextReceiveChunk(fixture.metadata);
        store.receiveChunk(
            fixture.metadata, 0U, payload, fixture.proofs[0]);
        auto oversized = payload;
        oversized.push_back(std::byte{0});
        writeFile(
            temporary.path() / "cas" / "staging" /
                (fixture.metadata.sha256 + ".part"),
            oversized);
        EXPECT_THROW(
            (void)store.finalizeReceive(fixture.metadata), std::runtime_error);
        EXPECT_FALSE(std::filesystem::exists(
            temporary.path() / "cas" / "staging" /
            (fixture.metadata.sha256 + ".part")));
    }
}

TEST(AdapterBlobStoreTests, ReceiveAcceptsOnlyIdenticalLastChunkRetransmission) {
    TemporaryDirectory temporary;
    const auto payload = makeBytes(AdapterMerkle::kChunkBytes + 11U);
    const auto fixture = receiveFixture(payload);
    AdapterBlobStore store(temporary.path() / "cas");
    (void)store.nextReceiveChunk(fixture.metadata);
    for (std::uint64_t index = 0; index < fixture.metadata.chunk_count; ++index) {
        const auto bytes = receiveChunkBytes(payload, index);
        store.receiveChunk(fixture.metadata, index, bytes, fixture.proofs[index]);
    }
    store.receiveChunk(
        fixture.metadata, fixture.metadata.chunk_count - 1U,
        receiveChunkBytes(payload, fixture.metadata.chunk_count - 1U),
        fixture.proofs.back());
    EXPECT_EQ(
        store.nextReceiveChunk(fixture.metadata),
        fixture.metadata.chunk_count);
    EXPECT_NO_THROW((void)store.finalizeReceive(fixture.metadata));
}

TEST(AdapterBlobStoreTests, ReceiveQuotaFailurePreservesResumableState) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = makeBytes(113U);
    const auto fixture = receiveFixture(payload);
    const AdapterBlobStore::Limits limits{
        static_cast<std::uint64_t>(payload.size()),
        static_cast<std::uint64_t>(payload.size() - 1U)};
    {
        AdapterBlobStore store(root, limits);
        (void)store.nextReceiveChunk(fixture.metadata);
        store.receiveChunk(
            fixture.metadata, 0U, payload, fixture.proofs[0]);
        EXPECT_THROW(
            (void)store.finalizeReceive(fixture.metadata), std::length_error);
        EXPECT_TRUE(std::filesystem::is_regular_file(
            root / "staging" / (fixture.metadata.sha256 + ".part")));
        EXPECT_TRUE(std::filesystem::is_regular_file(
            root / "staging" / (fixture.metadata.sha256 + ".progress")));
    }
    AdapterBlobStore reopened(root, limits);
    EXPECT_EQ(
        reopened.nextReceiveChunk(fixture.metadata),
        fixture.metadata.chunk_count);
    EXPECT_THROW(
        (void)reopened.finalizeReceive(fixture.metadata), std::length_error);
}

TEST(AdapterBlobStoreTests, PublicationGrantPersistsAcrossReopen) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    const auto root = temporary.path() / "cas";
    const auto digest = digestOf(payload);
    const PublicationGrant expected{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    {
        AdapterBlobStore store(root);
        (void)store.putFile(source, digest, "gguf");
        (void)store.putFile(source, digest, "safetensors");
        EXPECT_TRUE(store.createPublicationGrant(expected));
        ASSERT_EQ(store.publicationGrants().size(), 1U);
    }

    AdapterBlobStore reopened(root);
    const auto grants = reopened.publicationGrants();
    ASSERT_EQ(grants.size(), 1U);
    EXPECT_FALSE(reopened.createPublicationGrant(expected));
    EXPECT_EQ(grants.front().shard_id, expected.shard_id);
    EXPECT_EQ(grants.front().digests, expected.digests);
    EXPECT_EQ(grants.front().request_id, expected.request_id);
    EXPECT_EQ(grants.front().created_at_unix_s, expected.created_at_unix_s);
    std::vector<std::byte> fetched;
    (void)reopened.fetchChunkToSink(
        digest, "safetensors", 0U,
        [&](const std::span<const std::byte> bytes) {
            fetched.assign(bytes.begin(), bytes.end());
        });
    EXPECT_EQ(fetched, payload);
}

TEST(AdapterBlobStoreTests, PublicationGrantCreateIsIdempotentAndRejectsConflict) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("idempotent publication seed");
    const auto source = temporary.path() / "seed.safetensors";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);
    (void)store.putFile(source, digest, "safetensors");
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    EXPECT_TRUE(store.createPublicationGrant(grant));
    EXPECT_FALSE(store.createPublicationGrant(grant));

    auto conflict = grant;
    conflict.created_at_unix_s += 1U;
    EXPECT_THROW(
        (void)store.createPublicationGrant(conflict), std::invalid_argument);
    EXPECT_EQ(store.publicationGrants().size(), 1U);
}

TEST(AdapterBlobStoreTests, ConcurrentPublicationGrantCreateIsIdempotent) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("concurrent publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);
    (void)store.putFile(source, digest, "gguf");
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    std::vector<std::future<bool>> writes;
    for (int index = 0; index < 8; ++index) {
        writes.emplace_back(std::async(
            std::launch::async,
            [&store, &grant] { return store.createPublicationGrant(grant); }));
    }

    std::size_t created_count = 0;
    for (auto& write : writes) {
        created_count += write.get() ? 1U : 0U;
    }
    EXPECT_EQ(created_count, 1U);
    EXPECT_EQ(store.publicationGrants().size(), 1U);
}

TEST(AdapterBlobStoreTests, PublicationGrantReleasePersistsAcrossReopen) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("releasable publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    const auto root = temporary.path() / "cas";
    const auto digest = digestOf(payload);
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    {
        AdapterBlobStore store(root);
        (void)store.putFile(source, digest, "gguf");
        ASSERT_TRUE(store.createPublicationGrant(grant));
        EXPECT_TRUE(store.releasePublicationGrant(grant.request_id));
        EXPECT_FALSE(store.releasePublicationGrant(grant.request_id));
    }

    AdapterBlobStore reopened(root);
    EXPECT_TRUE(reopened.publicationGrants().empty());
}

TEST(AdapterBlobStoreTests, PublicationGrantRejectsInvalidOrMissingDigests) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);
    (void)store.putFile(source, digest, "gguf");

    auto invalid_digest = PublicationGrant{
        "shard-1", {std::string(64U, 'A')}, std::string(kGrantRequestId), 0U};
    EXPECT_THROW(
        (void)store.createPublicationGrant(invalid_digest),
        std::invalid_argument);

    auto missing_digest = PublicationGrant{
        "shard-1", {std::string(64U, '0')}, std::string(kOtherGrantRequestId), 0U};
    EXPECT_THROW(
        (void)store.createPublicationGrant(missing_digest),
        std::runtime_error);
    EXPECT_TRUE(store.publicationGrants().empty());
    EXPECT_FALSE(std::filesystem::exists(
        temporary.path() / "cas" / "publication_grants" /
        (std::string(kOtherGrantRequestId) + ".grant")));
}

TEST(AdapterBlobStoreTests, PublicationGrantRejectsCorruptStoredBlob) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("corrupt publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    AdapterBlobStore store(temporary.path() / "cas");
    const auto digest = digestOf(payload);
    (void)store.putFile(source, digest, "gguf");

    auto corrupted = payload;
    corrupted.front() ^= std::byte{1};
    writeFile(
        temporary.path() / "cas" / "sha256" / digest.substr(0, 2) /
            (digest + ".gguf"),
        corrupted);
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    EXPECT_THROW(
        (void)store.createPublicationGrant(grant), std::runtime_error);
    EXPECT_TRUE(store.publicationGrants().empty());
}

TEST(AdapterBlobStoreTests, CorruptPublicationGrantMetadataFailsStartup) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("corruptible publication seed");
    const auto source = temporary.path() / "seed.gguf";
    writeFile(source, payload);
    const auto root = temporary.path() / "cas";
    const auto digest = digestOf(payload);
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};
    {
        AdapterBlobStore store(root);
        (void)store.putFile(source, digest, "gguf");
        ASSERT_TRUE(store.createPublicationGrant(grant));
    }

    const auto record = root / "publication_grants" /
        (std::string(kGrantRequestId) + ".grant");
    const auto corrupt = bytesFrom("not a publication grant");
    writeFile(record, corrupt);
    EXPECT_THROW((void)AdapterBlobStore(root), std::runtime_error);
}

TEST(AdapterBlobStoreTests, VersionReferencePersistsAndGcHonorsDeadline) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = bytesFrom("referenced adapter version");
    const auto source = temporary.path() / "version.gguf";
    writeFile(source, payload);
    const auto digest = digestOf(payload);
    const auto blob_path = root / "sha256" / digest.substr(0, 2) /
        (digest + ".gguf");
    const auto portable_path = root / "sha256" / digest.substr(0, 2) /
        (digest + ".safetensors");
    const AdapterBlobStore::VersionReference reference{
        "shard-1", "adapter-a", 1U, {digest}};

    {
        AdapterBlobStore store(root);
        (void)store.putFile(source, digest, "gguf");
        (void)store.putFile(source, digest, "safetensors");
        EXPECT_TRUE(store.retainVersionReference(reference));
        EXPECT_FALSE(store.retainVersionReference(reference));
        EXPECT_TRUE(store.markVersionPurged(reference, 200U));
        EXPECT_FALSE(store.markVersionPurged(reference, 200U));

        const auto before_deadline = store.collectGarbage(199U);
        EXPECT_EQ(before_deadline.removed_blob_files, 0U);
        EXPECT_EQ(before_deadline.removed_version_references, 0U);
        EXPECT_TRUE(std::filesystem::is_regular_file(blob_path));
    }

    AdapterBlobStore reopened(root);
    const auto before_deadline = reopened.collectGarbage(199U);
    EXPECT_EQ(before_deadline.removed_blob_files, 0U);
    const auto after_deadline = reopened.collectGarbage(200U);
    EXPECT_EQ(after_deadline.removed_blob_files, 2U);
    EXPECT_EQ(after_deadline.removed_bytes, 2U * payload.size());
    EXPECT_EQ(after_deadline.removed_version_references, 1U);
    EXPECT_EQ(reopened.usedBytes(), 0U);
    EXPECT_FALSE(std::filesystem::exists(blob_path));
    EXPECT_FALSE(std::filesystem::exists(portable_path));
    EXPECT_EQ(reopened.collectGarbage(200U).removed_blob_files, 0U);
}

TEST(AdapterBlobStoreTests, SharedVersionReferenceAndGrantPreventGc) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = bytesFrom("shared retained adapter bytes");
    const auto source = temporary.path() / "shared.gguf";
    writeFile(source, payload);
    const auto digest = digestOf(payload);
    const auto blob_path = root / "sha256" / digest.substr(0, 2) /
        (digest + ".gguf");
    const AdapterBlobStore::VersionReference old_version{
        "shard-1", "adapter-a", 1U, {digest}};
    const AdapterBlobStore::VersionReference active_version{
        "shard-2", "adapter-b", 3U, {digest}};
    const PublicationGrant grant{
        "shard-1", {digest}, std::string(kGrantRequestId), 1'797'000'000U};

    AdapterBlobStore store(root);
    (void)store.putFile(source, digest, "gguf");
    ASSERT_TRUE(store.retainVersionReference(old_version));
    ASSERT_TRUE(store.retainVersionReference(active_version));
    ASSERT_TRUE(store.createPublicationGrant(grant));
    ASSERT_TRUE(store.markVersionPurged(old_version, 100U));

    auto shared = store.collectGarbage(100U);
    EXPECT_EQ(shared.removed_blob_files, 0U);
    EXPECT_EQ(shared.removed_version_references, 0U);
    EXPECT_TRUE(std::filesystem::is_regular_file(blob_path));

    ASSERT_TRUE(store.markVersionPurged(active_version, 150U));
    auto grant_retained = store.collectGarbage(150U);
    EXPECT_EQ(grant_retained.removed_blob_files, 0U);
    EXPECT_TRUE(std::filesystem::is_regular_file(blob_path));

    ASSERT_TRUE(store.releasePublicationGrant(grant.request_id));
    const auto collected = store.collectGarbage(150U);
    EXPECT_EQ(collected.removed_blob_files, 1U);
    EXPECT_EQ(collected.removed_version_references, 2U);
    EXPECT_EQ(store.usedBytes(), 0U);
}

TEST(AdapterBlobStoreTests, VersionReferencesRejectConflictsAndMissingContent) {
    TemporaryDirectory temporary;
    const auto payload = bytesFrom("version reference validation");
    const auto source = temporary.path() / "valid.gguf";
    writeFile(source, payload);
    const auto digest = digestOf(payload);
    AdapterBlobStore store(temporary.path() / "cas");
    (void)store.putFile(source, digest, "gguf");

    const AdapterBlobStore::VersionReference reference{
        "shard-1", "adapter-a", 1U, {digest}};
    ASSERT_TRUE(store.retainVersionReference(reference));

    auto changed = reference;
    changed.digests = {std::string(64U, '0')};
    EXPECT_THROW(
        (void)store.retainVersionReference(changed), std::invalid_argument);
    EXPECT_THROW(
        (void)store.markVersionPurged(changed, 100U), std::runtime_error);
    EXPECT_THROW(
        (void)store.markVersionPurged(reference, 253402300800ULL),
        std::invalid_argument);
    EXPECT_THROW((void)store.collectGarbage(253402300800ULL),
                 std::invalid_argument);

    const AdapterBlobStore::VersionReference missing{
        "shard-1", "adapter-a", 2U, {std::string(64U, '0')}};
    EXPECT_THROW(
        (void)store.retainVersionReference(missing), std::runtime_error);
    EXPECT_EQ(store.collectGarbage(100U).removed_blob_files, 0U);
}

TEST(AdapterBlobStoreTests, ActiveVersionReferenceCorruptionFailsStartup) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "cas";
    const auto payload = bytesFrom("durable active version");
    const auto source = temporary.path() / "active.gguf";
    writeFile(source, payload);
    const auto digest = digestOf(payload);
    const AdapterBlobStore::VersionReference reference{
        "shard-1", "adapter-a", 7U, {digest}};
    {
        AdapterBlobStore store(root);
        (void)store.putFile(source, digest, "gguf");
        ASSERT_TRUE(store.retainVersionReference(reference));
    }

    std::filesystem::remove(
        root / "sha256" / digest.substr(0, 2) / (digest + ".gguf"));
    EXPECT_THROW((void)AdapterBlobStore(root), std::runtime_error);
}

}  // namespace
