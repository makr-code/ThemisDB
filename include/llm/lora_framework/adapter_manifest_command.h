/**
 * @file adapter_manifest_command.h
 * @brief Strict codec for Raft-replicated LoRA manifest commands.
 */

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace themis::llm::lora {

/**
 * @brief Validated canonical envelope for one Raft LoRA manifest command.
 *
 * This codec validates command structure and bounded payload fields only. It
 * does not authorize the proposer, validate current ownership, or apply state;
 * those checks belong to the Raft admission and deterministic state machine.
 */
class AdapterManifestCommand final {
public:
    using Json = nlohmann::json;

    static constexpr std::string_view kPrefix =
        "themisdb.lora.manifest.v1:";
    static constexpr std::size_t kMaxCommandBytes = 64U * 1024U;

    /**
     * @brief Validate and encode a command as sorted-key canonical JSON.
     * @param payload JSON object containing the common envelope and operation
     *        fields. Empty tenant IDs remain syntactically valid so the
     *        authoritative apply path can record the specified tenant rejection.
     * @return Prefixed canonical command, including the prefix in its size cap.
     * @throws std::invalid_argument for malformed fields, unknown fields,
     *         non-canonical identities, unsupported operations, or payloads
     *         exceeding the Raft command limit.
     */
    [[nodiscard]] static std::string encode(const Json& payload);

    /**
     * @brief Decode one committed Raft command.
     * @param command Complete Raft command bytes.
     * @return Empty for a non-manifest command; otherwise a validated command.
     * @throws std::invalid_argument when a prefixed command is malformed,
     *         non-canonical, contains duplicate/unknown fields, or exceeds the
     *         command limit.
     */
    [[nodiscard]] static std::optional<AdapterManifestCommand> decode(
        std::string_view command);

    /** @brief Return the validated JSON payload with sorted object keys. */
    [[nodiscard]] const Json& payload() const noexcept { return payload_; }

    /** @brief Return the canonical JSON bytes without the Raft command prefix. */
    [[nodiscard]] const std::string& canonicalJson() const noexcept {
        return canonical_json_;
    }

    /** @brief Return the validated operation name. */
    [[nodiscard]] const std::string& operation() const noexcept {
        return operation_;
    }

    /** @brief Return the UUIDv4 idempotency key. */
    [[nodiscard]] const std::string& requestId() const noexcept {
        return request_id_;
    }

private:
    AdapterManifestCommand(
        Json payload,
        std::string canonical_json,
        std::string operation,
        std::string request_id);

    Json payload_;
    std::string canonical_json_;
    std::string operation_;
    std::string request_id_;
};

}  // namespace themis::llm::lora
