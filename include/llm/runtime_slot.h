#pragma once

/**
 * @file runtime_slot.h
 * @brief Frozen versioned contracts for independent inference runtime slots.
 *
 * This file intentionally defines identity, validation, reservation conversion,
 * status and plugin-provider boundaries only. It does not create, own or
 * schedule runtimes.
 */

#include "llm/inference_placement_plan.h"
#include "llm/model_lease.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace themis::llm {

/// Stable machine-readable outcomes for runtime-slot contract operations.
enum class RuntimeSlotErrorCode {
    None,
    InvalidSchema,
    InvalidIdentity,
    DuplicateSlot,
    DuplicateDevice,
    ReservationOverflow,
    DigestMismatch,
    SlotMismatch,
    InvalidLoraBinding,
    IncompatibleModelIdentity,
    ProviderUnavailable
};

[[nodiscard]] const char* toString(RuntimeSlotErrorCode code);

/**
 * @brief Typed fail-closed result used by the runtime-slot boundaries.
 * @tparam T Value returned on success. Failure must not carry a success value.
 */
template <typename T>
struct RuntimeSlotOutcome {
    RuntimeSlotErrorCode code = RuntimeSlotErrorCode::InvalidIdentity;
    std::string detail;
    std::optional<T> value;

    /// @return True exactly when the operation completed successfully.
    [[nodiscard]] bool ok() const noexcept {
        return code == RuntimeSlotErrorCode::None;
    }

    static RuntimeSlotOutcome success(T result) {
        return {RuntimeSlotErrorCode::None, {}, std::move(result)};
    }

    static RuntimeSlotOutcome failure(RuntimeSlotErrorCode error,
                                      std::string message) {
        return {error, std::move(message), std::nullopt};
    }
};

/// Result carrying no value, used for deterministic contract validation.
struct RuntimeSlotValidation {
    RuntimeSlotErrorCode code = RuntimeSlotErrorCode::None;
    std::string detail;

    [[nodiscard]] bool ok() const noexcept {
        return code == RuntimeSlotErrorCode::None;
    }
};

/// Immutable model identity bound to one runtime slot.
struct RuntimeSlotIdentity {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    std::string runtime_slot_id;
    std::string model_id;
    std::string artifact_sha256;
    std::string quantization_digest;
    std::string placement_decision_digest;

    [[nodiscard]] nlohmann::json toJson() const;
};

/// Exact immutable identity of a LoRA adapter bound to one base model/runtime.
struct RuntimeLoRABindingIdentity {
    std::string adapter_id;
    std::string artifact_sha256;
    std::string runtime_slot_id;
    std::string base_model_id;
    std::string base_model_sha256;
    std::uint64_t adapter_bytes = 0;

    [[nodiscard]] nlohmann::json toJson() const;
};

/**
 * @brief Complete immutable configuration for one independent runtime.
 *
 * @note `runtime_slot_digest` is SHA-256 of the canonical identity, placement
 * and LoRA bindings. Any field change therefore invalidates the binding.
 */
struct RuntimeSlotConfig {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    RuntimeSlotIdentity identity;
    std::string runtime_backend;
    InferencePlacementPlan placement;
    std::vector<RuntimeLoRABindingIdentity> lora_bindings;
    std::string runtime_slot_digest;

    [[nodiscard]] nlohmann::json toJson(bool include_digest = true) const;
};

/// Lifecycle observations. Mutation is owned by a future runtime manager.
enum class RuntimeSlotLifecycle {
    Unregistered,
    Reserved,
    Loading,
    Ready,
    Draining,
    Failed,
    Unloaded
};

/// Versioned read-only runtime status contract.
struct RuntimeSlotStatus {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    std::string runtime_slot_id;
    RuntimeSlotLifecycle lifecycle = RuntimeSlotLifecycle::Unregistered;
    std::string reservation_id;
    std::string placement_decision_digest;
    RuntimeSlotErrorCode error_code = RuntimeSlotErrorCode::None;
    std::string error_detail;

    [[nodiscard]] nlohmann::json toJson() const;
};

/**
 * @brief Abstract plugin instance scoped to exactly one validated runtime slot.
 *
 * Creation and lifetime management remain integration-agent responsibilities.
 */
class RuntimePlugin {
public:
    virtual ~RuntimePlugin() = default;
    [[nodiscard]] virtual const RuntimeSlotIdentity& identity() const noexcept = 0;
    [[nodiscard]] virtual RuntimeSlotStatus status() const = 0;
};

/// Factory boundary for one runtime backend. Implementations must reject rather
/// than reinterpret an invalid config.
class RuntimePluginFactory {
public:
    virtual ~RuntimePluginFactory() = default;

    [[nodiscard]] virtual RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>
    create(const RuntimeSlotConfig& config) = 0;
};

/// Stable provider lookup boundary. The provider owns factory lifetime.
class RuntimePluginProvider {
public:
    virtual ~RuntimePluginProvider() = default;

    [[nodiscard]] virtual RuntimeSlotOutcome<RuntimePluginFactory*>
    factoryFor(const std::string& runtime_backend) = 0;
};

/// @return SHA-256 over the canonical config with `runtime_slot_digest` omitted.
[[nodiscard]] std::string runtimeSlotDigest(const RuntimeSlotConfig& config);

/// Strictly decode the canonical JSON emitted by `ModelHostInventory::toJson`.
[[nodiscard]] ModelHostInventory modelHostInventoryFromJson(
    const nlohmann::json& value);

/// Strictly decode the canonical JSON emitted by `RuntimeSlotConfig::toJson`.
[[nodiscard]] RuntimeSlotConfig runtimeSlotConfigFromJson(
    const nlohmann::json& value);

/// Validate one complete slot config and all nested identities/reservations.
[[nodiscard]] RuntimeSlotValidation validateRuntimeSlot(
    const RuntimeSlotConfig& config);

/// Validate a multi-slot configuration set, including duplicate slot identity.
[[nodiscard]] RuntimeSlotValidation validateRuntimeSlots(
    const std::vector<RuntimeSlotConfig>& configs);

/**
 * @brief Convert a validated slot into the existing atomic lease-accounting
 * request.
 * @note This delegates byte accounting to `ModelLeaseRegistry::forModelLoad`;
 *       no second resource-accounting model is introduced.
 */
[[nodiscard]] RuntimeSlotOutcome<ModelLeaseRequest> runtimeModelLeaseRequest(
    const RuntimeSlotConfig& config);

[[nodiscard]] const char* toString(RuntimeSlotLifecycle lifecycle);

} // namespace themis::llm

