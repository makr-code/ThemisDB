/**
 * @file wal_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "sharding/wal_manager.h"
#include "sharding/detail/two_phase_commit_coordinator_wal_codec.h"
#include "sharding/metadata_wal.h"
#include "sharding/participant_wal_codec.h"
#include "storage/wal_storage.h"
#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <string_view>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace themis::sharding {

namespace detail {

struct ParticipantWALSharedRecoveryState {
    using StreamState =
        std::unordered_map<std::string, ParticipantWALRecoveryState>;

    explicit ParticipantWALSharedRecoveryState(size_t stream_count)
        : streams(stream_count) {}

    std::vector<StreamState> streams;
};

struct CoordinatorWALSharedRecoveryState {
    explicit CoordinatorWALSharedRecoveryState(size_t stream_count)
        : streams(stream_count) {}

    std::vector<
        themis::transaction::TwoPhaseCommitWALRecovery::RecoveredTransactions>
        streams;
};

} // namespace detail

namespace {

constexpr uint32_t kSharedEnvelopeMagic = 0x454c5754; // "TWLE"
constexpr uint16_t kSharedEnvelopeVersion = 2;
constexpr std::string_view kSharedEnvelopeKey = "themis.shared_wal.entry.v2";
constexpr uint32_t kSharedManifestMagic = 0x4d574c54; // "TLWM"
constexpr uint16_t kSharedManifestVersion = 1;
constexpr std::string_view kSharedManifestKey =
    "themis.shared_wal.manifest.v1";
constexpr uint32_t kMaximumIdentityBytes = 4096;

void appendLittleEndian16(std::string& out, uint16_t value) {
    for (int shift = 0; shift < 16; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

void appendLittleEndian32(std::string& out, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

[[nodiscard]] uint16_t decodeLittleEndian16(const std::string_view bytes,
                                            size_t offset) {
    return static_cast<uint16_t>(
        static_cast<unsigned char>(bytes[offset]) |
        (static_cast<uint16_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8));
}

[[nodiscard]] uint32_t decodeLittleEndian32(const std::string_view bytes,
                                            size_t offset) {
    uint32_t value = 0;
    for (int index = 0; index < 4; ++index) {
        value |= static_cast<uint32_t>(
                     static_cast<unsigned char>(bytes[offset + static_cast<size_t>(index)]))
                 << (index * 8);
    }
    return value;
}

struct DecodedSharedEnvelope {
    std::string stream_id;
    std::string codec_id;
    std::string shard_id;
    std::string payload;
};

struct DecodedSharedManifest {
    std::vector<WALManagerStreamRegistration> streams;
};

[[nodiscard]] bool decodeSharedEnvelope(
    std::string_view value, DecodedSharedEnvelope& decoded,
    std::string& error) {
    // magic + version + reserved + stream + codec + shard + payload lengths
    constexpr size_t kHeaderBytes = 24;
    if (value.size() < kHeaderBytes) {
        error = "shared WAL envelope is missing versioned identity";
        return false;
    }
    if (decodeLittleEndian32(value, 0) != kSharedEnvelopeMagic) {
        error = "shared WAL envelope magic is missing; unmarked WAL is unsupported";
        return false;
    }
    if (decodeLittleEndian16(value, 4) != kSharedEnvelopeVersion) {
        error = "shared WAL envelope version is unsupported";
        return false;
    }
    if (decodeLittleEndian16(value, 6) != 0) {
        error = "shared WAL envelope reserved field is non-zero";
        return false;
    }

    const auto stream_bytes = decodeLittleEndian32(value, 8);
    const auto codec_bytes = decodeLittleEndian32(value, 12);
    const auto shard_bytes = decodeLittleEndian32(value, 16);
    const auto payload_bytes = decodeLittleEndian32(value, 20);
    const uint64_t required =
        static_cast<uint64_t>(kHeaderBytes) + stream_bytes + codec_bytes +
        shard_bytes + payload_bytes;
    if (required != value.size()) {
        error = "shared WAL envelope lengths do not exactly match the record";
        return false;
    }
    if (stream_bytes == 0 || codec_bytes == 0 || shard_bytes == 0) {
        error = "shared WAL stream, codec, or shard identity is missing";
        return false;
    }

    size_t cursor = kHeaderBytes;
    decoded.stream_id.assign(value.data() + cursor, stream_bytes);
    cursor += stream_bytes;
    decoded.codec_id.assign(value.data() + cursor, codec_bytes);
    cursor += codec_bytes;
    decoded.shard_id.assign(value.data() + cursor, shard_bytes);
    cursor += shard_bytes;
    decoded.payload.assign(value.data() + cursor, payload_bytes);
    return true;
}

[[nodiscard]] uint64_t fnv1a64(const std::string_view bytes) {
    uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

void appendLittleEndian64(std::string& out, uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

[[nodiscard]] uint64_t decodeLittleEndian64(
    const std::string_view bytes, size_t offset) {
    uint64_t value = 0;
    for (int index = 0; index < 8; ++index) {
        value |= static_cast<uint64_t>(
                     static_cast<unsigned char>(
                         bytes[offset + static_cast<size_t>(index)]))
                 << (index * 8);
    }
    return value;
}

[[nodiscard]] std::string encodeSharedManifest(
    const std::vector<WALManagerStreamRegistration>& streams) {
    std::string payload;
    payload.reserve(64);
    appendLittleEndian32(payload, kSharedManifestMagic);
    appendLittleEndian16(payload, kSharedManifestVersion);
    appendLittleEndian16(payload, 0);
    appendLittleEndian32(payload,
                         static_cast<uint32_t>(streams.size()));
    for (const auto& stream : streams) {
        appendLittleEndian32(
            payload, static_cast<uint32_t>(stream.stream_id.size()));
        appendLittleEndian32(
            payload, static_cast<uint32_t>(stream.codec_id.size()));
        appendLittleEndian32(
            payload, static_cast<uint32_t>(stream.shard_id.size()));
        payload.append(stream.stream_id);
        payload.append(stream.codec_id);
        payload.append(stream.shard_id);
    }
    appendLittleEndian64(payload, fnv1a64(payload));
    return payload;
}

[[nodiscard]] bool decodeSharedManifest(
    const std::string_view value, uint32_t max_manifest_bytes,
    DecodedSharedManifest& manifest, std::string& error) {
    constexpr size_t kFixedHeader = 12;
    constexpr size_t kChecksumBytes = 8;
    if (value.size() < kFixedHeader + kChecksumBytes ||
        value.size() > max_manifest_bytes) {
        error = "shared WAL manifest size is invalid";
        return false;
    }
    const auto checksum_offset = value.size() - kChecksumBytes;
    if (decodeLittleEndian64(value, checksum_offset) !=
        fnv1a64(value.substr(0, checksum_offset))) {
        error = "shared WAL manifest checksum mismatch";
        return false;
    }
    if (decodeLittleEndian32(value, 0) != kSharedManifestMagic) {
        error = "shared WAL manifest magic is invalid";
        return false;
    }
    if (decodeLittleEndian16(value, 4) != kSharedManifestVersion) {
        error = "shared WAL manifest version is unsupported";
        return false;
    }
    if (decodeLittleEndian16(value, 6) != 0) {
        error = "shared WAL manifest reserved field is non-zero";
        return false;
    }
    const auto stream_count = decodeLittleEndian32(value, 8);
    if (stream_count == 0) {
        error = "shared WAL manifest has no streams";
        return false;
    }
    if (stream_count >
        (max_manifest_bytes - kFixedHeader - kChecksumBytes) / 12u) {
        error = "shared WAL manifest stream count exceeds its byte bound";
        return false;
    }
    manifest.streams.reserve(stream_count);
    size_t cursor = kFixedHeader;
    std::string previous_stream;
    for (uint32_t index = 0; index < stream_count; ++index) {
        if (cursor + 12 > checksum_offset) {
            error = "shared WAL manifest stream lengths are truncated";
            return false;
        }
        const auto stream_bytes = decodeLittleEndian32(value, cursor);
        const auto codec_bytes = decodeLittleEndian32(value, cursor + 4);
        const auto shard_bytes = decodeLittleEndian32(value, cursor + 8);
        cursor += 12;
        if (stream_bytes == 0 || codec_bytes == 0 || shard_bytes == 0 ||
            stream_bytes > kMaximumIdentityBytes ||
            codec_bytes > kMaximumIdentityBytes ||
            shard_bytes > kMaximumIdentityBytes) {
            error = "shared WAL manifest identity length is invalid";
            return false;
        }
        const uint64_t required =
            static_cast<uint64_t>(stream_bytes) + codec_bytes + shard_bytes;
        if (required > checksum_offset - cursor) {
            error = "shared WAL manifest identity is truncated";
            return false;
        }
        WALManagerStreamRegistration stream;
        stream.stream_id.assign(value.data() + cursor, stream_bytes);
        cursor += stream_bytes;
        stream.codec_id.assign(value.data() + cursor, codec_bytes);
        cursor += codec_bytes;
        stream.shard_id.assign(value.data() + cursor, shard_bytes);
        cursor += shard_bytes;
        if (previous_stream >= stream.stream_id) {
            error = "shared WAL manifest streams are not unique and sorted";
            return false;
        }
        if (stream.codec_id != kParticipant2PCSharedWALCodec &&
            stream.codec_id != kMetadataSharedWALCodec &&
            stream.codec_id != kCoordinator2PCSharedWALCodec &&
            stream.codec_id != kTransactionSharedWALCodec) {
            error = "shared WAL manifest codec identity is unsupported";
            return false;
        }
        previous_stream = stream.stream_id;
        manifest.streams.push_back(std::move(stream));
    }
    if (cursor != checksum_offset) {
        error = "shared WAL manifest has trailing bytes";
        return false;
    }
    return true;
}

[[nodiscard]] std::string encodeSharedEnvelope(
    std::string_view stream_id, std::string_view codec_id,
    std::string_view shard_id,
    std::string_view payload) {
    if (stream_id.empty() || codec_id.empty() || shard_id.empty() ||
        stream_id.size() > std::numeric_limits<uint32_t>::max() ||
        codec_id.size() > std::numeric_limits<uint32_t>::max() ||
        shard_id.size() > std::numeric_limits<uint32_t>::max() ||
        payload.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument(
            "shared WAL envelope identity or payload is outside the supported range");
    }
    std::string value;
    value.reserve(24 + stream_id.size() + codec_id.size() +
                  shard_id.size() + payload.size());
    appendLittleEndian32(value, kSharedEnvelopeMagic);
    appendLittleEndian16(value, kSharedEnvelopeVersion);
    appendLittleEndian16(value, 0);
    appendLittleEndian32(value, static_cast<uint32_t>(stream_id.size()));
    appendLittleEndian32(value, static_cast<uint32_t>(codec_id.size()));
    appendLittleEndian32(value, static_cast<uint32_t>(shard_id.size()));
    appendLittleEndian32(value, static_cast<uint32_t>(payload.size()));
    value.append(stream_id);
    value.append(codec_id);
    value.append(shard_id);
    value.append(payload);
    return value;
}

[[nodiscard]] bool isAllowedWALType(WALEntryType type, WALTypeDomain domain) {
    const auto value = static_cast<uint8_t>(type);
    switch (domain) {
    case WALTypeDomain::CANONICAL:
        return value == static_cast<uint8_t>(WALEntryType::INSERT) ||
               value == static_cast<uint8_t>(WALEntryType::UPDATE) ||
               value == static_cast<uint8_t>(WALEntryType::DELETE) ||
               value == static_cast<uint8_t>(WALEntryType::BEGIN_TX) ||
               value == static_cast<uint8_t>(WALEntryType::COMMIT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::ABORT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::CHECKPOINT) ||
               value == static_cast<uint8_t>(WALEntryType::PREPARE_TX);
    case WALTypeDomain::PAXOS:
        return value == 110 || value == 111 || value == 112 || value == 113 ||
               value == 114 || value == 115 || value == 116;
    case WALTypeDomain::METADATA:
        return value == 120 || value == 121 || value == 122;
    case WALTypeDomain::TRANSACTION:
        return value == 130 || value == 131 || value == 132 || value == 133 ||
               value == 134 || value == 135 || value == 136 || value == 137;
    case WALTypeDomain::PARTICIPANT_2PC:
        return value == static_cast<uint8_t>(WALEntryType::PREPARE_TX) ||
               value == static_cast<uint8_t>(WALEntryType::COMMIT_INTENT) ||
               value == static_cast<uint8_t>(WALEntryType::COMMIT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::ABORT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::CHECKPOINT);
    case WALTypeDomain::COORDINATOR_2PC:
        return value == static_cast<uint8_t>(WALEntryType::BEGIN_TX) ||
               value == static_cast<uint8_t>(WALEntryType::PREPARE_TX) ||
               value == static_cast<uint8_t>(WALEntryType::COMMIT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::ABORT_TX) ||
               value == static_cast<uint8_t>(WALEntryType::CHECKPOINT);
    }
    throw std::invalid_argument("Unknown WAL type domain");
}

[[nodiscard]] std::string walDomainName(WALTypeDomain domain) {
    switch (domain) {
    case WALTypeDomain::CANONICAL:
        return "canonical";
    case WALTypeDomain::PAXOS:
        return "paxos";
    case WALTypeDomain::METADATA:
        return "metadata";
    case WALTypeDomain::TRANSACTION:
        return "transaction";
    case WALTypeDomain::PARTICIPANT_2PC:
        return "participant_2pc";
    case WALTypeDomain::COORDINATOR_2PC:
        return "coordinator_2pc";
    }
    throw std::invalid_argument("Unknown WAL type domain");
}

void validateWALType(WALEntryType type, WALTypeDomain domain) {
    if (!isAllowedWALType(type, domain)) {
        throw std::runtime_error(
            "WAL entry type " + std::to_string(static_cast<unsigned>(type)) +
            " is not allowed in the " + walDomainName(domain) + " type domain");
    }
}

constexpr uint8_t kTransactionPrepareType = 131;
constexpr uint8_t kTransactionPreparedType = 132;
constexpr uint8_t kTransactionCommittedType = 134;
constexpr uint8_t kTransactionAbortedType = 136;
constexpr uint8_t kTransactionCompensateType = 137;

void validateTransactionSharedWALEntry(const WALEntry& entry) {
    validateWALType(entry.type, WALTypeDomain::TRANSACTION);
    if (!entry.data.is_object()) {
        throw std::runtime_error(
            "transaction WAL payload must be a JSON object");
    }

    const auto transaction_id = entry.data.find("transaction_id");
    if (transaction_id == entry.data.end() ||
        !transaction_id->is_string() ||
        transaction_id->get<std::string>().empty()) {
        throw std::runtime_error(
            "transaction WAL payload requires a non-empty transaction_id");
    }

    const auto protocol = entry.data.find("protocol");
    if (protocol == entry.data.end() || !protocol->is_number_integer()) {
        throw std::runtime_error(
            "transaction WAL payload requires an integer protocol");
    }
    const auto protocol_value = protocol->get<int64_t>();
    if (protocol_value < 0 || protocol_value > 4) {
        throw std::runtime_error(
            "transaction WAL payload protocol is unsupported");
    }

    if (const auto participants = entry.data.find("participants");
        participants != entry.data.end()) {
        if (!participants->is_array()) {
            throw std::runtime_error(
                "transaction WAL participants must be an array");
        }
        for (const auto& participant : *participants) {
            if (!participant.is_string()) {
                throw std::runtime_error(
                    "transaction WAL participant identity must be a string");
            }
        }
    }

    const auto participant_id = entry.data.find("participant_id");
    if (participant_id != entry.data.end() &&
        !participant_id->is_string()) {
        throw std::runtime_error(
            "transaction WAL participant_id must be a string");
    }
    if (const auto vote = entry.data.find("vote");
        vote != entry.data.end() && !vote->is_boolean()) {
        throw std::runtime_error(
            "transaction WAL vote must be a boolean");
    }
    if (const auto reason = entry.data.find("reason");
        reason != entry.data.end() && !reason->is_string()) {
        throw std::runtime_error(
            "transaction WAL reason must be a string");
    }

    const auto type = static_cast<uint8_t>(entry.type);
    if ((type == kTransactionPrepareType ||
         type == kTransactionPreparedType ||
         type == kTransactionCommittedType ||
         type == kTransactionAbortedType ||
         type == kTransactionCompensateType) &&
        (participant_id == entry.data.end() ||
         !participant_id->is_string() ||
         participant_id->get<std::string>().empty())) {
        throw std::runtime_error(
            "transaction WAL participant record requires participant_id");
    }
    if (type == kTransactionPreparedType) {
        const auto vote = entry.data.find("vote");
        if (vote == entry.data.end() || !vote->is_boolean()) {
            throw std::runtime_error(
                "transaction WAL PREPARED record requires a boolean vote");
        }
    }
}

[[nodiscard]] WALTypeDomain sharedDomainForCodec(std::string_view codec_id) {
    if (codec_id == kParticipant2PCSharedWALCodec) {
        return WALTypeDomain::PARTICIPANT_2PC;
    }
    if (codec_id == kMetadataSharedWALCodec) {
        return WALTypeDomain::METADATA;
    }
    if (codec_id == kCoordinator2PCSharedWALCodec) {
        return WALTypeDomain::COORDINATOR_2PC;
    }
    if (codec_id == kTransactionSharedWALCodec) {
        return WALTypeDomain::TRANSACTION;
    }
    throw std::invalid_argument(
        "shared WAL codec identity is unsupported: " + std::string(codec_id));
}

void validateSharedCodecPayload(
    const WALEntry& entry, std::string_view codec_id) {
    (void)sharedDomainForCodec(codec_id);
    if (codec_id == kMetadataSharedWALCodec) {
        (void)themisdb::sharding::MetadataWALEntry::fromWALEntry(entry);
    } else if (codec_id == kTransactionSharedWALCodec) {
        validateTransactionSharedWALEntry(entry);
    }
}

} // namespace

// ============================================================================
// WALManagerSharedOwner Implementation
// ============================================================================

WALManagerSharedOwner::WALManagerSharedOwner(
    const WALManagerSharedConfig& config)
    : config_(config),
      participant_recovery_(
          std::make_unique<detail::ParticipantWALSharedRecoveryState>(
              config.streams.size())),
      coordinator_recovery_(
          std::make_unique<detail::CoordinatorWALSharedRecoveryState>(
              config.streams.size())) {
    if (config_.wal_directory.empty()) {
        throw std::invalid_argument(
            "shared WAL owner requires a non-empty wal_directory");
    }
    if (config_.streams.empty()) {
        throw std::invalid_argument(
            "shared WAL owner requires at least one stream registration");
    }
    if (config_.streams.size() >
        std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument(
            "shared WAL stream registration count exceeds the supported range");
    }
    if (config_.max_entry_bytes == 0 ||
        config_.max_entry_bytes > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument(
            "shared WAL max_entry_bytes is outside the supported range");
    }
    if (config_.max_manifest_bytes == 0) {
        throw std::invalid_argument(
            "shared WAL max_manifest_bytes must be non-zero");
    }

    std::unordered_set<std::string> stream_ids;
    uint64_t manifest_bytes = 20;
    for (const auto& stream : config_.streams) {
        if (stream.stream_id.empty() || stream.codec_id.empty() ||
            stream.shard_id.empty()) {
            throw std::invalid_argument(
                "shared WAL stream, codec, and shard identities must be non-empty");
        }
        if (stream.stream_id.size() > std::numeric_limits<uint32_t>::max() ||
            stream.codec_id.size() > std::numeric_limits<uint32_t>::max() ||
            stream.shard_id.size() > std::numeric_limits<uint32_t>::max() ||
            stream.stream_id.size() > kMaximumIdentityBytes ||
            stream.codec_id.size() > kMaximumIdentityBytes ||
            stream.shard_id.size() > kMaximumIdentityBytes) {
            throw std::invalid_argument(
                "shared WAL stream identity exceeds the supported range");
        }
        if (stream.codec_id != kParticipant2PCSharedWALCodec &&
            stream.codec_id != kMetadataSharedWALCodec &&
            stream.codec_id != kCoordinator2PCSharedWALCodec &&
            stream.codec_id != kTransactionSharedWALCodec) {
            throw std::invalid_argument(
                "shared WAL owner codec identity is unsupported: " +
                    stream.codec_id);
        }
        if (!stream_ids.insert(stream.stream_id).second) {
            throw std::invalid_argument(
                "shared WAL stream registration is duplicated: " +
                stream.stream_id);
        }
        const auto identity_bytes =
            static_cast<uint64_t>(12) + stream.stream_id.size() +
            stream.codec_id.size() + stream.shard_id.size();
        if (identity_bytes > std::numeric_limits<uint64_t>::max() -
                                 manifest_bytes) {
            throw std::invalid_argument(
                "shared WAL manifest size calculation overflow");
        }
        manifest_bytes += identity_bytes;
        if (manifest_bytes > config_.max_manifest_bytes) {
            throw std::invalid_argument(
                "shared WAL manifest exceeds max_manifest_bytes");
        }
        stream_indices_.emplace(
            stream.stream_id, static_cast<uint32_t>(stream_indices_.size()));
    }
}

Result<std::shared_ptr<WALManagerSharedOwner>> WALManagerSharedOwner::open(
    const WALManagerSharedConfig& config) {
    try {
        auto owner = std::shared_ptr<WALManagerSharedOwner>(
            new WALManagerSharedOwner(config));
        auto sorted_streams = config.streams;
        std::sort(sorted_streams.begin(), sorted_streams.end(),
                  [](const auto& lhs, const auto& rhs) {
                      return lhs.stream_id < rhs.stream_id;
                  });
        owner->stream_indices_.clear();
        for (size_t index = 0; index < sorted_streams.size(); ++index) {
            const auto stream_index = static_cast<uint32_t>(index);
            owner->stream_indices_.emplace(
                sorted_streams[index].stream_id, stream_index);
        }
        owner->manifest_payload_ = encodeSharedManifest(sorted_streams);
        if (owner->manifest_payload_.size() > config.max_manifest_bytes) {
            throw std::invalid_argument(
                "shared WAL manifest exceeds max_manifest_bytes");
        }
        std::string recovery_error;
        themis::WALStorage::Config storage_config;
        storage_config.dir = config.wal_directory;
        storage_config.rotation_threshold_bytes = config.segment_size;
        storage_config.fsync_on_write = config.sync_on_write;
        storage_config.recovery_mode =
            themis::WALStorage::RecoveryMode::Strict;
        storage_config.reject_incomplete_tail = true;
        storage_config.max_key_bytes =
            static_cast<uint32_t>(std::max(
                kSharedEnvelopeKey.size(), kSharedManifestKey.size()));
        uint64_t max_envelope_bytes =
            static_cast<uint64_t>(config.max_entry_bytes) + 24u;
        for (const auto& stream : config.streams) {
            max_envelope_bytes = std::max(
                max_envelope_bytes,
                static_cast<uint64_t>(config.max_entry_bytes) + 24u +
                    stream.stream_id.size() + stream.codec_id.size() +
                    stream.shard_id.size());
        }
        const uint64_t max_physical_value =
            std::max(max_envelope_bytes,
                     static_cast<uint64_t>(owner->manifest_payload_.size()));
        if (max_physical_value > std::numeric_limits<uint32_t>::max()) {
            throw std::invalid_argument(
                "shared WAL record exceeds the physical replay limit");
        }
        storage_config.max_value_bytes =
            static_cast<uint32_t>(max_physical_value);
        if (owner->manifest_payload_.size() >
            owner->config_.max_recovery_bytes ||
            owner->config_.max_recovery_records < 1) {
            throw std::invalid_argument(
                "shared WAL manifest exceeds recovery capacity");
        }

        uint64_t recovered_bytes = 0;
        uint64_t recovered_records = 0;
        bool saw_manifest = false;
        auto open_result = themis::WALStorage::open(
            storage_config,
            [&owner, &recovery_error, &recovered_bytes, &recovered_records,
             &saw_manifest, &sorted_streams](
                const themis::WALStorage::Entry& entry) {
                if (entry.type != themis::WALStorage::EntryType::PUT ||
                    (entry.key != kSharedEnvelopeKey &&
                     entry.key != kSharedManifestKey)) {
                    recovery_error =
                        "shared WAL contains a record without the versioned stream identity";
                    return false;
                }
                ++recovered_records;
                if (recovered_records >
                    owner->config_.max_recovery_records) {
                    recovery_error =
                        "shared WAL recovery exceeds configured record limit";
                    return false;
                }
                owner->physical_record_count_ = recovered_records;
                if (entry.key == kSharedManifestKey) {
                    if (entry.sequence != 1 || saw_manifest) {
                        recovery_error =
                            "shared WAL contains an unexpected manifest record";
                        return false;
                    }
                    DecodedSharedManifest manifest;
                    if (!decodeSharedManifest(
                            entry.value,
                            owner->config_.max_manifest_bytes,
                            manifest, recovery_error)) {
                        return false;
                    }
                    if (entry.value != owner->manifest_payload_) {
                        recovery_error =
                            "shared WAL manifest identity set differs from configuration";
                        return false;
                    }
                    saw_manifest = true;
                    recovered_bytes += entry.value.size();
                    if (recovered_bytes >
                        owner->config_.max_recovery_bytes) {
                        recovery_error =
                            "shared WAL manifest exceeds recovery byte limit";
                        return false;
                    }
                    owner->retained_payload_bytes_ = recovered_bytes;
                    return true;
                }
                if (!saw_manifest || entry.sequence == 1) {
                    recovery_error =
                        "shared WAL data precedes the required manifest";
                    return false;
                }
                DecodedSharedEnvelope envelope;
                if (!decodeSharedEnvelope(
                        entry.value, envelope, recovery_error)) {
                    return false;
                }
                const auto stream_index =
                    owner->stream_indices_.find(envelope.stream_id);
                if (stream_index == owner->stream_indices_.end()) {
                    recovery_error =
                        "shared WAL contains unknown stream identity '" +
                        envelope.stream_id + "'";
                    return false;
                }
                const auto expected_stream =
                    sorted_streams[stream_index->second];
                if (expected_stream.codec_id != envelope.codec_id ||
                    expected_stream.shard_id != envelope.shard_id) {
                    recovery_error =
                        "shared WAL data identity does not match manifest";
                    return false;
                }
                if (envelope.payload.size() >
                    owner->config_.max_entry_bytes) {
                    recovery_error =
                        "shared WAL payload exceeds the configured codec limit";
                    return false;
                }
                try {
                    std::vector<uint8_t> payload(
                        envelope.payload.begin(), envelope.payload.end());
                    const auto decoded = WALEntry::deserialize(
                        payload,
                        sharedDomainForCodec(envelope.codec_id));
                    if (envelope.codec_id == kParticipant2PCSharedWALCodec) {
                        auto& stream_state =
                            owner->participant_recovery_->streams.at(
                                stream_index->second);
                        const auto existing =
                            stream_state.find(decoded.transaction_id);
                        const auto transition =
                            evaluateParticipantWALTransition(
                                decoded, envelope.shard_id,
                                existing == stream_state.end()
                                    ? nullptr
                                    : &existing->second);
                        if (!transition.ignored) {
                            stream_state.insert_or_assign(
                                decoded.transaction_id,
                                *transition.state);
                        }
                    } else if (envelope.codec_id ==
                               kCoordinator2PCSharedWALCodec) {
                        auto& stream_state =
                            owner->coordinator_recovery_->streams.at(
                                stream_index->second);
                        detail::validateTwoPhaseCommitCoordinatorSharedWALEntry(
                            stream_state, decoded, envelope.shard_id);
                        themis::transaction::TwoPhaseCommitWALRecovery::
                            applyEntry(stream_state, decoded);
                    } else {
                        validateSharedCodecPayload(
                            decoded, envelope.codec_id);
                    }
                    if (decoded.lsn.segment != 1 ||
                        decoded.lsn.offset != entry.sequence) {
                        recovery_error =
                            "shared WAL payload LSN does not match authoritative physical sequence";
                        return false;
                    }
                    if (decoded.data.contains("shard_id") &&
                        (!decoded.data["shard_id"].is_string() ||
                         decoded.data["shard_id"].get<std::string>() !=
                             envelope.shard_id)) {
                        recovery_error =
                            "shared WAL payload shard identity conflicts with persisted envelope";
                        return false;
                    }
                } catch (const std::exception& error) {
                    recovery_error =
                        "shared WAL codec rejected record: " +
                        std::string(error.what());
                    return false;
                }
                if (recovered_bytes > owner->config_.max_recovery_bytes ||
                    envelope.payload.size() >
                        owner->config_.max_recovery_bytes - recovered_bytes) {
                    recovery_error =
                        "shared WAL recovery exceeds configured record or byte limits";
                    return false;
                }
                recovered_bytes += envelope.payload.size();
                owner->records_.emplace_back(
                    owner->stream_indices_.at(envelope.stream_id),
                    entry.sequence, envelope.payload);
                owner->retained_payload_bytes_ = recovered_bytes;
                return true;
            },
            &owner->recovery_result_);
        if (!open_result) {
            const auto reason = recovery_error.empty()
                                    ? open_result.error().context()
                                    : recovery_error;
            return Err<std::shared_ptr<WALManagerSharedOwner>>(
                open_result.error().code(), reason);
        }
        if (owner->recovery_result_.status !=
            themis::WALStorage::RecoveryStatus::Complete) {
            return Err<std::shared_ptr<WALManagerSharedOwner>>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "shared WAL recovery did not complete strictly");
        }
        owner->storage_ = std::move(*open_result);
        if (recovered_records == 0) {
            auto manifest_result = owner->storage_->appendPut(
                kSharedManifestKey, owner->manifest_payload_);
            if (!manifest_result || *manifest_result != 1) {
                return Err<std::shared_ptr<WALManagerSharedOwner>>(
                    manifest_result
                        ? errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED
                        : manifest_result.error().code(),
                    manifest_result
                        ? "shared WAL manifest did not receive physical sequence 1"
                        : "cannot persist shared WAL manifest: " +
                            manifest_result.error().context());
            }
            owner->physical_record_count_ = 1;
            owner->retained_payload_bytes_ =
                owner->manifest_payload_.size();
        } else {
            if (!saw_manifest) {
                return Err<std::shared_ptr<WALManagerSharedOwner>>(
                    errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    "shared WAL is missing its required initial manifest");
            }
        }
        auto flush_result = owner->storage_->flush();
        if (!flush_result) {
            return Err<std::shared_ptr<WALManagerSharedOwner>>(
                flush_result.error().code(),
                "cannot durably publish shared WAL manifest: " +
                    flush_result.error().context());
        }
        return Ok(owner);
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception& error) {
        return Err<std::shared_ptr<WALManagerSharedOwner>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED, error.what());
    }
}

WALManagerSharedOwner::~WALManagerSharedOwner() = default;

std::string WALManagerSharedOwner::codecForStream(
    const std::string& stream_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = stream_indices_.find(stream_id);
    if (found == stream_indices_.end()) {
        throw std::invalid_argument(
            "shared WAL stream is not registered: " + stream_id);
    }
    DecodedSharedManifest manifest;
    std::string error;
    if (!decodeSharedManifest(
            manifest_payload_, config_.max_manifest_bytes,
            manifest, error)) {
        throw std::runtime_error(error);
    }
    return manifest.streams[found->second].codec_id;
}

bool WALManagerSharedOwner::syncOnWrite() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.sync_on_write;
}

bool WALManagerSharedOwner::healthy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<bool>(storage_) && !append_blocked_;
}

void WALManagerSharedOwner::registerConsumer(
    const std::string& stream_id, const std::string& shard_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stream_indices_.find(stream_id) == stream_indices_.end()) {
        throw std::invalid_argument(
            "shared WAL stream is not registered: " + stream_id);
    }
    DecodedSharedManifest manifest;
    std::string error;
    if (!decodeSharedManifest(
            manifest_payload_, config_.max_manifest_bytes,
            manifest, error) ||
        manifest.streams[stream_indices_.at(stream_id)].shard_id != shard_id) {
        throw std::invalid_argument(
            "shared WAL stream-to-shard assignment does not match persisted identity: " +
            stream_id);
    }
    if (append_blocked_) {
        throw std::runtime_error(
            "shared WAL owner requires strict recovery after uncertain I/O");
    }
    if (!active_stream_consumers_.insert(stream_id).second) {
        throw std::runtime_error(
            "shared WAL stream already has an active consumer: " + stream_id);
    }
}

void WALManagerSharedOwner::releaseConsumer(
    const std::string& stream_id) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)active_stream_consumers_.erase(stream_id);
}

void WALManagerSharedOwner::failConsumerRecovery() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    append_blocked_ = true;
}

void WALManagerSharedOwner::failAppendPublication() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    append_blocked_ = true;
}

std::vector<WALManagerSharedOwner::RecoveredRecord>
WALManagerSharedOwner::recordsForStream(
    const std::string& stream_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto registration = stream_indices_.find(stream_id);
    if (registration == stream_indices_.end()) {
        throw std::invalid_argument(
            "shared WAL stream is not registered: " + stream_id);
    }

    std::vector<RecoveredRecord> result;
    const auto requested_index = stream_indices_.find(stream_id);
    if (requested_index == stream_indices_.end()) {
        throw std::invalid_argument(
            "shared WAL stream index is missing: " + stream_id);
    }
    for (const auto& [stream_index, sequence, payload] : records_) {
        if (stream_index != requested_index->second) {
            continue;
        }
        result.push_back(RecoveredRecord{sequence, payload});
    }
    return result;
}

Result<uint64_t>
WALManagerSharedOwner::append(const std::string& stream_id,
                              const std::string& shard_id,
                              WALEntry& entry,
                              uint64_t timestamp,
                              size_t max_entry_bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (append_blocked_) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL owner is fail-closed until strict recovery");
    }
    const auto registered_index = stream_indices_.find(stream_id);
    if (registered_index == stream_indices_.end()) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL stream is not registered: " + stream_id);
    }
    DecodedSharedManifest manifest;
    std::string manifest_error;
    if (!decodeSharedManifest(
            manifest_payload_, config_.max_manifest_bytes,
            manifest, manifest_error)) {
        append_blocked_ = true;
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            manifest_error);
    }
    const auto& registered = manifest.streams[registered_index->second];
    if (registered.shard_id != shard_id) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL stream-to-shard assignment changed before append");
    }
    if (!storage_) {
        append_blocked_ = true;
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL physical owner is unavailable");
    }
    if (max_entry_bytes > config_.max_entry_bytes) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL consumer allocation limit exceeds physical owner policy");
    }

    // These allocations and serializations occur before physical I/O, so a
    // failure here is a rejected request rather than an uncertain append.
    WALEntry entry_copy = entry;
    entry_copy.timestamp = timestamp;
    const uint64_t predicted_sequence = storage_->lastSequence() + 1;
    entry_copy.lsn = LSN(1, predicted_sequence);
    std::optional<ParticipantWALTransition> participant_transition;
    std::optional<
        themis::transaction::TwoPhaseCommitWALRecovery::
            RecoveredTransactions>
        coordinator_candidate;
    try {
        if (registered.codec_id ==
            kParticipant2PCSharedWALCodec) {
            auto& stream_state =
                participant_recovery_->streams.at(
                    registered_index->second);
            const auto existing =
                stream_state.find(entry_copy.transaction_id);
            participant_transition =
                evaluateParticipantWALTransition(
                    entry_copy, registered.shard_id,
                    existing == stream_state.end()
                        ? nullptr
                        : &existing->second);
        } else if (registered.codec_id ==
                   kCoordinator2PCSharedWALCodec) {
            const auto& stream_state =
                coordinator_recovery_->streams.at(
                    registered_index->second);
            coordinator_candidate.emplace();
            const auto existing = stream_state.find(entry_copy.transaction_id);
            if (existing != stream_state.end()) {
                coordinator_candidate->emplace(
                    existing->first, existing->second);
            }
            detail::validateTwoPhaseCommitCoordinatorSharedWALEntry(
                *coordinator_candidate, entry_copy, registered.shard_id);
            themis::transaction::TwoPhaseCommitWALRecovery::applyEntry(
                *coordinator_candidate, entry_copy);
        } else {
            validateSharedCodecPayload(entry_copy, registered.codec_id);
        }
    } catch (const std::exception& error) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL codec rejected record before I/O: " +
                std::string(error.what()));
    }
    const auto payload = entry_copy.serialize();
    if (payload.size() > max_entry_bytes ||
        payload.size() > config_.max_entry_bytes) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL entry exceeds max_entry_bytes");
    }
    if (entry_copy.data.contains("shard_id") &&
        (!entry_copy.data["shard_id"].is_string() ||
         entry_copy.data["shard_id"].get<std::string>() != shard_id)) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL payload shard identity conflicts with stream assignment");
    }
    if (physical_record_count_ >= config_.max_recovery_records) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL live record capacity exhausted; reopen would fail recovery limits");
    }
    if (retained_payload_bytes_ > config_.max_recovery_bytes ||
        payload.size() >
            config_.max_recovery_bytes - retained_payload_bytes_) {
        return Err<uint64_t>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL live byte capacity exhausted; reopen would fail recovery limits");
    }
    const auto envelope =
        encodeSharedEnvelope(stream_id, registered.codec_id,
                             registered.shard_id,
                             std::string_view(
                                 reinterpret_cast<const char*>(payload.data()),
                                 payload.size()));

    try {
        auto result =
            storage_->appendPut(kSharedEnvelopeKey, envelope);
        if (!result) {
            append_blocked_ = true;
            return Err<uint64_t>(
                result.error().code(), result.error().context());
        }
        if (*result != predicted_sequence) {
            throw std::runtime_error(
                "shared WAL physical sequence diverged from serialized logical LSN");
        }
#if defined(THEMIS_TEST_BUILD)
        const char* throw_after_append =
            std::getenv("THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE");
        if (throw_after_append != nullptr &&
            std::string_view(throw_after_append) == "1") {
#if defined(_WIN32)
            _putenv_s("THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE", "");
#else
            (void)::unsetenv(
                "THEMIS_TEST_WAL_THROW_AFTER_SHARED_APPEND_ONCE");
#endif
            throw std::runtime_error(
                "injected exception after physical shared WAL append");
        }
#endif
        records_.emplace_back(
            stream_indices_.at(stream_id), *result,
            std::string(reinterpret_cast<const char*>(payload.data()),
                        payload.size()));
        if (registered.codec_id ==
                kParticipant2PCSharedWALCodec &&
            participant_transition.has_value() &&
            !participant_transition->ignored) {
            participant_recovery_->streams.at(
                registered_index->second)
                .insert_or_assign(
                    entry_copy.transaction_id,
                    *participant_transition->state);
        } else if (registered.codec_id ==
                       kCoordinator2PCSharedWALCodec &&
                   coordinator_candidate.has_value() &&
                   !entry_copy.transaction_id.empty()) {
            auto& stream_state =
                coordinator_recovery_->streams.at(
                    registered_index->second);
            stream_state.insert_or_assign(
                entry_copy.transaction_id,
                coordinator_candidate->at(entry_copy.transaction_id));
        }
        ++physical_record_count_;
        retained_payload_bytes_ += payload.size();
        entry_copy.lsn = LSN(1, *result);
        entry = std::move(entry_copy);
        return Ok(*result);
    } catch (...) {
        // appendPut may have completed a write or fsync before throwing, and
        // cache publication failure can leave a durable prefix absent from
        // records_. Recovery is the only safe way to reconcile either case.
        append_blocked_ = true;
        throw;
    }
}

Result<void> WALManagerSharedOwner::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (append_blocked_) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                       "shared WAL owner is fail-closed until strict recovery");
    }
    if (!storage_) {
        append_blocked_ = true;
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                       "shared WAL physical owner is unavailable");
    }
    try {
        auto result = storage_->flush();
        if (!result) {
            append_blocked_ = true;
        }
        return result;
    } catch (const std::exception& error) {
        append_blocked_ = true;
        return ErrVoid(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL flush threw after possible I/O: " +
                std::string(error.what()));
    } catch (...) {
        append_blocked_ = true;
        return ErrVoid(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "shared WAL flush threw after possible I/O");
    }
}

uint64_t WALManagerSharedOwner::lastSequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return storage_ ? storage_->lastSequence() : 0;
}

size_t WALManagerSharedOwner::segmentCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return storage_ ? storage_->segmentCount() : 0;
}

themis::WALStorage::RecoveryResult
WALManagerSharedOwner::recoveryResult() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recovery_result_;
}

// ============================================================================
// LSN Implementation
// ============================================================================

LSN LSN::fromString(const std::string& str) {
    size_t pos = str.find('/');
    if (pos == std::string::npos) {
        throw std::invalid_argument("Invalid LSN format: " + str);
    }

    uint64_t segment = std::stoull(str.substr(0, pos));
    uint64_t offset = std::stoull(str.substr(pos + 1));

    return LSN(segment, offset);
}

// ============================================================================
// WALEntry Implementation
// ============================================================================

std::vector<uint8_t> WALEntry::serialize() const {
    std::vector<uint8_t> result;

    // Format: [type:1][timestamp:8][lsn_segment:8][lsn_offset:8][tx_id_len:4][tx_id][data_len:4][data]
    result.push_back(static_cast<uint8_t>(type));

    for (int i = 7; i >= 0; --i) {
        result.push_back((timestamp >> (i * 8)) & 0xFF);
    }
    for (int i = 7; i >= 0; --i) {
        result.push_back((lsn.segment >> (i * 8)) & 0xFF);
    }
    for (int i = 7; i >= 0; --i) {
        result.push_back((lsn.offset >> (i * 8)) & 0xFF);
    }

    uint32_t tx_id_len = static_cast<uint32_t>(transaction_id.size());
    for (int i = 3; i >= 0; --i) {
        result.push_back((tx_id_len >> (i * 8)) & 0xFF);
    }
    result.insert(result.end(), transaction_id.begin(), transaction_id.end());

    std::string data_str = data.dump();
    uint32_t data_len = static_cast<uint32_t>(data_str.size());
    for (int i = 3; i >= 0; --i) {
        result.push_back((data_len >> (i * 8)) & 0xFF);
    }
    result.insert(result.end(), data_str.begin(), data_str.end());

    return result;
}

WALEntry WALEntry::deserialize(const std::vector<uint8_t>& bytes) {
    return deserialize(bytes, WALTypeDomain::CANONICAL);
}

WALEntry WALEntry::deserialize(const std::vector<uint8_t>& bytes,
                               WALTypeDomain domain) {
    if (bytes.size() < 29) {
        throw std::runtime_error("WAL entry too small");
    }

    WALEntry entry;
    size_t pos = 0;

    entry.type = static_cast<WALEntryType>(bytes[pos++]);

    entry.timestamp = 0;
    for (int i = 0; i < 8; ++i) {
        entry.timestamp = (entry.timestamp << 8) | bytes[pos++];
    }

    entry.lsn.segment = 0;
    for (int i = 0; i < 8; ++i) {
        entry.lsn.segment = (entry.lsn.segment << 8) | bytes[pos++];
    }

    entry.lsn.offset = 0;
    for (int i = 0; i < 8; ++i) {
        entry.lsn.offset = (entry.lsn.offset << 8) | bytes[pos++];
    }

    uint32_t tx_id_len = 0;
    for (int i = 0; i < 4; ++i) {
        tx_id_len = (tx_id_len << 8) | bytes[pos++];
    }

    if (pos + tx_id_len > bytes.size()) {
        throw std::runtime_error("WAL entry truncated: transaction_id overruns buffer");
    }
    entry.transaction_id = std::string(bytes.begin() + pos, bytes.begin() + pos + tx_id_len);
    pos += tx_id_len;

    if (pos + 4 > bytes.size()) {
        throw std::runtime_error("WAL entry truncated: missing data_len field");
    }
    uint32_t data_len = 0;
    for (int i = 0; i < 4; ++i) {
        data_len = (data_len << 8) | bytes[pos++];
    }

    if (pos + data_len != bytes.size()) {
        throw std::runtime_error("WAL entry truncated: data overruns buffer");
    }
    std::string data_str(bytes.begin() + pos, bytes.begin() + pos + data_len);
    entry.data = nlohmann::json::parse(data_str);
    validateWALType(entry.type, domain);

    return entry;
}

size_t WALEntry::size() const {
    return 1 + 8 + 8 + 8 + 4 + transaction_id.size() + 4 + data.dump().size();
}

// ============================================================================
// WALManager Implementation
// ============================================================================

WALManager::WALManager(const WALManagerConfig& config)
    : WALManager(config, WALTypeDomain::CANONICAL) {
}

WALManager::WALManager(const WALManagerConfig& config, WALTypeDomain domain)
    : config_(config), type_domain_(domain), current_lsn_(1, 0),
      oldest_lsn_(1, 0) {
    // Validate even for an empty/new directory before any storage side effect.
    (void)walDomainName(type_domain_);
    if (config_.max_entry_bytes == 0 ||
        config_.max_entry_bytes > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument("WAL max_entry_bytes is outside the supported range");
    }
    if (config_.shared_owner) {
        if (config_.shared_stream_id.empty()) {
            throw std::invalid_argument(
                "shared WALManager requires an explicit shared_stream_id");
        }
        if (config_.shared_shard_id.empty()) {
            throw std::invalid_argument(
                "shared WALManager requires an explicit shared_shard_id");
        }
        const auto registered_codec =
            config_.shared_owner->codecForStream(config_.shared_stream_id);
        if (config_.shared_codec_id.empty() ||
            registered_codec != config_.shared_codec_id) {
            throw std::invalid_argument(
                "shared WALManager codec registration does not match the owner");
        }
        if (sharedDomainForCodec(registered_codec) != type_domain_) {
            throw std::invalid_argument(
                "shared WALManager type domain does not match the registered codec");
        }
        if (config_.sync_on_write !=
            config_.shared_owner->syncOnWrite()) {
            throw std::invalid_argument(
                "shared WAL manager sync policy must match the physical owner");
        }
        try {
            config_.shared_owner->registerConsumer(
                config_.shared_stream_id, config_.shared_shard_id);
            shared_consumer_registered_ = true;
            uint64_t stream_bytes = 0;
            uint64_t stream_records = 0;
            for (const auto& recovered :
                 config_.shared_owner->recordsForStream(
                     config_.shared_stream_id)) {
                if (recovered.payload.size() > config_.max_entry_bytes) {
                    throw std::runtime_error(
                        "shared WAL stream payload exceeds max_entry_bytes");
                }
                std::vector<uint8_t> payload(
                    recovered.payload.begin(), recovered.payload.end());
                WALEntry entry =
                    WALEntry::deserialize(payload, type_domain_);
                entry.lsn = sequenceToLsn(recovered.physical_sequence);
                if (config_.recovery_callback &&
                    !config_.recovery_callback(entry)) {
                    throw std::runtime_error(
                        "shared WAL recovery callback aborted for stream " +
                        config_.shared_stream_id);
                }
                entries_.push_back(entry);
                cached_bytes_ += payload.size();
                trimInMemoryEntries();
                ++stream_records;
                stream_bytes += payload.size();
            }
            total_entries_ = stream_records;
            total_bytes_ = stream_bytes;
            config_.recovery_callback = {};
            recovery_result_ = config_.shared_owner->recoveryResult();
            current_lsn_ = sequenceToLsn(
                config_.shared_owner->lastSequence() + 1);
            if (!entries_.empty()) {
                oldest_lsn_ = entries_.front().lsn;
            }
            if (recovery_result_.status !=
                themis::WALStorage::RecoveryStatus::Complete) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                throw std::runtime_error(
                    "shared WAL owner published without complete strict recovery");
            }
        } catch (...) {
            if (shared_consumer_registered_) {
                config_.shared_owner->failConsumerRecovery();
                config_.shared_owner->releaseConsumer(
                    config_.shared_stream_id);
                shared_consumer_registered_ = false;
            }
            throw;
        }
        return;
    }
    std::error_code ec = {};
    std::filesystem::create_directories(config_.wal_directory, ec);

    themis::WALStorage::Config durability_cfg;
    durability_cfg.dir = config_.wal_directory;
    durability_cfg.rotation_threshold_bytes = config_.segment_size;
    durability_cfg.fsync_on_write = config_.sync_on_write;
    durability_cfg.reject_incomplete_tail = config_.reject_incomplete_tail;
    durability_cfg.max_key_bytes = 4096;
    durability_cfg.max_value_bytes =
        static_cast<uint32_t>(config_.max_entry_bytes);

    uint64_t previous_sequence = 0;
    uint64_t recovery_records = 0;
    uint64_t recovery_bytes = 0;
    auto open_res = themis::WALStorage::open(
        durability_cfg,
        [this, &previous_sequence, &recovery_records, &recovery_bytes](
            const themis::WALStorage::Entry& recovered) {
            if (recovered.sequence != previous_sequence + 1) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
            }
            previous_sequence = recovered.sequence;
            current_lsn_ = sequenceToLsn(recovered.sequence + 1);
            ++recovery_records;
            if (recovery_records > config_.max_recovery_records ||
                recovered.value.size() >
                    config_.max_recovery_bytes - recovery_bytes) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            recovery_bytes += recovered.value.size();
            if (recovered.type != themis::WALStorage::EntryType::PUT) {
                if (type_domain_ == WALTypeDomain::METADATA) {
                    recovery_replay_complete_ = false;
                    complete_history_ = false;
                    return false;
                }
                return true;
            }
            if (recovered.key != "wal_entry") {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            if (recovered.value.size() > config_.max_entry_bytes) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }

            std::vector<uint8_t> payload(recovered.value.begin(), recovered.value.end());
            WALEntry entry;
            try {
                entry = WALEntry::deserialize(payload, type_domain_);
            } catch (...) {
                recovery_replay_complete_ = false;
                complete_history_ = false;
                return false;
            }
            entry.lsn = sequenceToLsn(recovered.sequence);
            if (config_.recovery_callback && !config_.recovery_callback(entry)) {
                return false;
            }
            entries_.push_back(entry);
            cached_bytes_ += payload.size();
            trimInMemoryEntries();
            total_entries_++;
            total_bytes_ += payload.size();
            return true;
        },
        &recovery_result_);

    if (!open_res) {
        throw std::runtime_error(
            "Failed to initialize WALStorage for sharding WAL manager: " +
            open_res.error().context());
    }

    durability_wal_ = std::move(*open_res);
    config_.recovery_callback = {};
    if (recovery_result_.status != themis::WALStorage::RecoveryStatus::Complete) {
        recovery_replay_complete_ = false;
        complete_history_ = false;
    }
    if (!entries_.empty()) {
        oldest_lsn_ = entries_.front().lsn;
    }
}

WALManager::~WALManager() {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)flushUnlocked();
    if (shared_consumer_registered_ && config_.shared_owner) {
        config_.shared_owner->releaseConsumer(config_.shared_stream_id);
        shared_consumer_registered_ = false;
    }
}

LSN WALManager::append(const WALEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!durability_wal_ && !config_.shared_owner) {
        throw std::runtime_error("WALManager append called before durability WAL initialization");
    }
    validateWALType(entry.type, type_domain_);

    WALEntry entry_copy = entry;
    entry_copy.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    // Any append advances the tail and invalidates our durable-flush marker.
    // Set this before the storage operation so even a partial/failed append
    // cannot leave a stale "durable" result visible to a later flushDurable().
    durability_confirmed_ = false;
    const bool history_was_complete = complete_history_;
    complete_history_ = false;
    std::vector<uint8_t> payload;
    uint64_t appended_sequence = 0;
    bool shared_append_committed = false;
    try {
        if (config_.shared_owner) {
            auto append_res = [&] {
                return config_.shared_owner->append(
                    config_.shared_stream_id, config_.shared_shard_id,
                    entry_copy,
                    entry_copy.timestamp, config_.max_entry_bytes);
            }();
            if (!append_res) {
                throw std::runtime_error(
                    "WALManager durable append failed: " +
                    append_res.error().context());
            }
            shared_append_committed = true;
            appended_sequence = *append_res;
            payload = entry_copy.serialize();
        } else {
            entry_copy.lsn =
                sequenceToLsn(durability_wal_->lastSequence() + 1);
            payload = entry_copy.serialize();
            if (payload.size() > config_.max_entry_bytes) {
                throw std::runtime_error(
                    "WAL entry exceeds configured max_entry_bytes");
            }
            std::string value(payload.begin(), payload.end());
            auto append_res = [&] {
                return durability_wal_->appendPut("wal_entry", value);
            }();
            if (!append_res) {
                throw std::runtime_error(
                    "WALManager durable append failed: " +
                    append_res.error().context());
            }
            appended_sequence = *append_res;
            entry_copy.lsn = sequenceToLsn(appended_sequence);
        }

#if defined(THEMIS_TEST_BUILD)
        if (shared_append_committed) {
            const char* inject =
                std::getenv(
                    "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE");
            if (inject != nullptr && std::string_view(inject) == "1") {
#if defined(_WIN32)
                _putenv_s(
                    "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE",
                    "");
#else
                (void)::unsetenv(
                    "THEMIS_TEST_WAL_THROW_AFTER_SHARED_MANAGER_APPEND_ONCE");
#endif
                throw std::runtime_error(
                    "injected shared WAL manager publication exception");
            }
        }
#endif
        entries_.push_back(entry_copy);
        cached_bytes_ += payload.size();
        const auto entries_before_trim = entries_.size();
        trimInMemoryEntries();
        const bool retained_all = entries_.size() == entries_before_trim;
        current_lsn_ = sequenceToLsn(appended_sequence + 1);
        if (entries_.size() == 1) {
            oldest_lsn_ = entry_copy.lsn;
        }

        total_entries_++;
        total_bytes_ += payload.size();
        complete_history_ = history_was_complete && retained_all;

        if (config_.sync_on_write) {
            // WALStorage::appendPut() applies its fsync_on_write policy and reports
            // sync failures before returning. Do not issue a second fsync here.
            durability_confirmed_ = true;
        }
        return entry_copy.lsn;
    } catch (...) {
        if (config_.shared_owner) {
            // Pre-I/O admission rejection is recoverable and does not poison
            // either the physical owner or this consumer. The owner marks
            // itself unhealthy for uncertain write/flush outcomes.
            if (shared_append_committed) {
                config_.shared_owner->failAppendPublication();
                recovery_replay_complete_ = false;
            } else if (!config_.shared_owner->healthy()) {
                recovery_replay_complete_ = false;
            } else {
                complete_history_ = history_was_complete;
            }
        } else {
            recovery_replay_complete_ = false;
        }
        throw;
    }
}

std::optional<WALEntry> WALManager::read(const LSN& lsn) {
    auto entries = readRange(lsn, LSN(lsn.segment, lsn.offset + 1));
    if (entries.empty()) {
        return std::nullopt;
    }
    return entries[0];
}

std::vector<WALEntry> WALManager::readRange(const LSN& start_lsn,
                                            const std::optional<LSN>& end_lsn) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_.shared_owner && !config_.shared_owner->healthy()) {
        throw std::runtime_error(
            "shared WAL owner is unhealthy; cached reads require strict reopen");
    }

    std::vector<WALEntry> result = {};
    result.reserve(entries_.size());
    for (const auto& entry : entries_) {
        if (entry.lsn < start_lsn) {
            continue;
        }
        if (end_lsn.has_value() && entry.lsn >= *end_lsn) {
            break;
        }
        result.push_back(entry);
    }
    return result;
}

std::vector<WALEntry> WALManager::readCompleteHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!complete_history_ ||
        (config_.shared_owner && !config_.shared_owner->healthy())) {
        throw std::runtime_error(
            "WAL history is not provably complete; reconciliation required");
    }
    return entries_;
}

bool WALManager::hasCompleteRecoveryReplay() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recovery_replay_complete_ &&
           (!config_.shared_owner || config_.shared_owner->healthy());
}

LSN WALManager::getCurrentLSN() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_.shared_owner) {
        return sequenceToLsn(config_.shared_owner->lastSequence() + 1);
    }
    return current_lsn_;
}

LSN WALManager::getOldestLSN() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return oldest_lsn_;
}

void WALManager::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)flushUnlocked();
}

bool WALManager::flushDurable() {
    std::lock_guard<std::mutex> lock(mutex_);
    // A synchronous append already flushed and validated its stable-storage
    // operation. A caller's immediate confirmation must not repeat that I/O.
    // Buffered WAL policy still performs every explicitly requested flush.
    // Shared mode never trusts a consumer-local marker: another stream may
    // have invalidated the common owner since this consumer's last append.
    if (!config_.shared_owner &&
        config_.sync_on_write && durability_confirmed_) {
        return true;
    }
    const bool flushed = flushUnlocked();
    if (flushed) {
        durability_confirmed_ = true;
    } else {
        recovery_replay_complete_ = false;
    }
    return flushed;
}

bool WALManager::flushUnlocked() {
    if (config_.shared_owner) {
        auto shared_flush = config_.shared_owner->flush();
        if (!shared_flush) {
            THEMIS_WARN("Sharding shared WALManager flush failed: {}",
                        shared_flush.error().context());
            recovery_replay_complete_ = false;
            return false;
        }
        return true;
    }
    if (!durability_wal_) {
        THEMIS_WARN("Sharding WALManager flush failed: WAL storage is unavailable");
        return false;
    }
    auto flush_res = durability_wal_->flush();
    if (!flush_res) {
        THEMIS_WARN("Sharding WALManager flush failed: {}", flush_res.error().context());
        return false;
    }
    return true;
}

LSN WALManager::checkpoint() {
    if (config_.shared_owner) {
        throw std::runtime_error(
            "shared WAL retention/checkpoint is disabled");
    }
    WALEntry checkpoint_entry;
    checkpoint_entry.type = WALEntryType::CHECKPOINT;
    checkpoint_entry.data = {
        {"checkpoint_lsn", getCurrentLSN().toString()}
    };

    const LSN lsn = append(checkpoint_entry);

    std::lock_guard<std::mutex> lock(mutex_);
    // The checkpoint marker is a separate storage operation after append().
    // Do not let a later explicit flush be elided by the append's marker.
    durability_confirmed_ = false;
    if (durability_wal_) {
        const bool history_was_complete = complete_history_;
        complete_history_ = false;
        try {
            auto res = durability_wal_->checkpoint(false);
            if (res) {
                complete_history_ = history_was_complete;
                current_lsn_ = sequenceToLsn(*res + 1);
            } else {
                recovery_replay_complete_ = false;
                THEMIS_WARN("Sharding WALManager checkpoint durability marker failed: {}",
                            res.error().context());
            }
        } catch (...) {
            recovery_replay_complete_ = false;
            throw;
        }
    }
    return lsn;
}

void WALManager::truncate(const LSN& lsn) {
    // Destructive cleanup requires proof stronger than a logical tail:
    // WALStorage::checkpoint(true) deletes complete segments and the manager
    // has no durable snapshot manifest or transaction tying `lsn` to an
    // installed recovery image. Keep this public boundary fail-closed until
    // such a protocol exists. In particular, do not evict serving-cache state
    // before physical cleanup has been made atomically recoverable.
    (void)lsn;
    throw std::runtime_error(
        "WALManager truncate is disabled: no verified durable snapshot anchor "
        "protocol is available for segment deletion");
}

WALManager::Statistics WALManager::getStatistics() const {
    std::lock_guard<std::mutex> lock(mutex_);

    Statistics stats;
    stats.total_entries = total_entries_;
    stats.total_bytes = total_bytes_;
    stats.current_lsn = config_.shared_owner
        ? sequenceToLsn(config_.shared_owner->lastSequence() + 1)
        : current_lsn_;
    stats.oldest_lsn = oldest_lsn_;
    stats.segments = config_.shared_owner
        ? config_.shared_owner->segmentCount()
        : (durability_wal_ ? durability_wal_->segmentCount() : 0);
    return stats;
}

themis::WALStorage::RecoveryResult WALManager::getRecoveryResult() const {
    return recovery_result_;
}

void WALManager::trimInMemoryEntries() {
    if (config_.max_in_memory_entries == 0) {
        if (!entries_.empty()) {
            complete_history_ = false;
        }
        cached_bytes_ = 0;
        entries_.clear();
        oldest_lsn_ = current_lsn_;
        return;
    }

    size_t drop_count = 0;
    while (drop_count < entries_.size() &&
           (entries_.size() - drop_count > config_.max_in_memory_entries ||
            cached_bytes_ > config_.max_in_memory_bytes)) {
        cached_bytes_ -= entries_[drop_count].size();
        ++drop_count;
    }
    if (drop_count == 0) {
        if (!entries_.empty()) {
            oldest_lsn_ = entries_.front().lsn;
        }
        return;
    }

    complete_history_ = false;
    entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(drop_count));
    if (!entries_.empty()) {
        oldest_lsn_ = entries_.front().lsn;
    }
}

LSN WALManager::sequenceToLsn(uint64_t sequence) const {
    if (sequence == 0) {
        return LSN(1, 0);
    }
    return LSN(1, sequence);
}

} // namespace themis::sharding
