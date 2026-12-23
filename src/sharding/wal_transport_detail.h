/**
 * @file wal_transport_detail.h
 * @brief Internal WAL shipper wire construction and acknowledgement checks.
 */

#pragma once

#include "sharding/wal_manager.h"
#include "sharding/wal_shipper.h"

#include <string>
#include <string_view>
#include <vector>

namespace themis::sharding::detail {

/**
 * @brief Build the request object consumed by `MTLSClient::post`.
 * @param entries Exact batch to transmit.
 * @param primary_id Source identifier written into the request.
 * @param compression Configured compression policy.
 * @param compression_level Codec level/acceleration used for compressed payloads.
 * @param[out] request Parsed request object. On failure it is left reset.
 * @param[out] error Explicit serialization or policy error.
 * @return true only for a supported JSON-object request.
 * @note Payloads over 1 KiB use a JSON array of bytes; `json::binary` is not
 *       used because its in-memory type is not preserved by JSON text.
 *       A codec disabled in the build yields false instead of sending an
 *       uncompressed payload under a compressed contract.
 */
[[nodiscard]] bool buildTransportRequest(
    const std::vector<WALEntry>& entries,
    const std::string& primary_id,
    uint64_t source_epoch,
    WALShipperConfig::CompressionType compression,
    int compression_level,
    nlohmann::json& request,
    std::string& error);

/**
 * @brief Measure one entry exactly as required by the batching path.
 * @param entry Entry whose serialized payload size is required.
 * @param[out] size Serialized size on success; zero on failure.
 * @param[out] error Explicit size/UTF-8 failure.
 * @return false without escaping an entry serialization exception.
 */
[[nodiscard]] bool transportEntrySize(
    const WALEntry& entry, size_t& size, std::string& error);

/**
 * @brief Decode an incoming WAL request into its entries array.
 * @param payload Parsed request object from the WAL HTTP endpoint.
 * @param max_output_bytes Maximum decoded JSON size accepted by this call.
 * @param[out] entries Parsed entry array, reset on every failure.
 * @param[out] error Explicit request, codec, or size validation error.
 * @return true only for a raw array or validated zstd/LZ4 byte payload.
 * @note Raw requests remain compatible. Compressed requests require one
 *       matching codec name, an unsigned-byte array and an original size.
 */
[[nodiscard]] bool decodeTransportEntries(
    const nlohmann::json& payload,
    size_t max_output_bytes,
    nlohmann::json& entries,
    std::string& error);

/**
 * @brief Hydrate and strictly validate one replica-apply entry JSON object.
 * @param value Exact HTTP/compressed-gRPC entry representation.
 * @param[out] entry Fully parsed internal entry.
 * @param[out] error Field, LSN, type or semantic representation failure.
 * @return true only for a supported canonical apply operation.
 */
[[nodiscard]] bool parseReplicaApplyEntry(
    const nlohmann::json& value,
    WALEntry& entry,
    std::string& error);

/**
 * @brief Validate the exact apply acknowledgement from raw HTTP bytes.
 * @param raw_body Response bytes, independent of Content-Type.
 * @param entries Exact transmitted batch.
 * @param[out] error Explicit validation error.
 * @return true only for `success:true`, exact count and exact tail LSN.
 */
[[nodiscard]] bool validateTransportAcknowledgement(
    std::string_view raw_body,
    const std::vector<WALEntry>& entries,
    std::string& error);

}  // namespace themis::sharding::detail
