/**
 * @file entity_wal_outbox_schema.h
 * @brief Internal RocksDB key schema for primary entity logical-WAL publication.
 */

#pragma once

#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

namespace themis::storage {

/** @brief Reserved RocksDB namespace for the primary entity WAL outbox. */
inline constexpr std::string_view kEntityWALOutboxPrefix =
    "__themis_internal/entity_wal_outbox/";
/** @brief Singleton transaction-owned operation sequence key. */
inline constexpr std::string_view kEntityWALOutboxSequenceKey =
    "__themis_internal/entity_wal_outbox/sequence/v1";
/** @brief Pending records committed with the local entity transaction. */
inline constexpr std::string_view kEntityWALOutboxPendingPrefix =
    "__themis_internal/entity_wal_outbox/pending/v1/";
/** @brief Records whose external WAL append has been durably reconciled. */
inline constexpr std::string_view kEntityWALOutboxPublishedPrefix =
    "__themis_internal/entity_wal_outbox/published/v1/";
/** @brief Versioned JSON codec identity stored at pending/published keys. */
inline constexpr std::string_view kEntityWALOutboxCodec =
    "themis.entity-wal-outbox/v1";
/** @brief Stable external WAL transaction-ID prefix for logical deduplication. */
inline constexpr std::string_view kEntityWALOutboxTransactionIdPrefix =
    "entity-wal-outbox/v1/";

/**
 * @brief Format a monotonic operation ID as a fixed-width lexicographically
 *        sortable decimal component.
 * @param operation_id Positive persisted operation identity.
 * @return Twenty-digit decimal text.
 */
[[nodiscard]] inline std::string formatEntityWALOutboxOperationId(
    uint64_t operation_id) {
    std::ostringstream stream;
    stream << std::setfill('0') << std::setw(20) << operation_id;
    return stream.str();
}

/**
 * @brief Build the pending-key suffix for one operation ID.
 * @param operation_id Positive persisted operation identity.
 * @return Reserved pending record key.
 */
[[nodiscard]] inline std::string entityWALOutboxPendingKey(
    uint64_t operation_id) {
    std::string key(kEntityWALOutboxPendingPrefix);
    key += formatEntityWALOutboxOperationId(operation_id);
    return key;
}

/**
 * @brief Build the published-key suffix for one operation ID.
 * @param operation_id Positive persisted operation identity.
 * @return Reserved published record key.
 */
[[nodiscard]] inline std::string entityWALOutboxPublishedKey(
    uint64_t operation_id) {
    std::string key(kEntityWALOutboxPublishedPrefix);
    key += formatEntityWALOutboxOperationId(operation_id);
    return key;
}

/**
 * @brief Build the stable external WAL transaction identity for one outbox operation.
 * @param operation_id Positive persisted operation identity.
 * @return Stable identity reused during crash reconciliation.
 */
[[nodiscard]] inline std::string entityWALOutboxTransactionId(
    uint64_t operation_id) {
    std::string id(kEntityWALOutboxTransactionIdPrefix);
    id += formatEntityWALOutboxOperationId(operation_id);
    return id;
}

}  // namespace themis::storage
