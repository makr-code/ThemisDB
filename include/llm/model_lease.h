#pragma once

/**
 * @file model_lease.h
 * @brief Atomic, generation-fenced inference resource reservations.
 */

#include "llm/inference_placement_plan.h"

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace themis::llm {

enum class ModelLeaseErrorCode {
    StaleHostInventory,
    ReservationOverflow,
    Overcommitted,
    InvalidRequest
};

class ModelLeaseError : public std::runtime_error {
public:
    ModelLeaseError(ModelLeaseErrorCode code, std::string reason);

    [[nodiscard]] ModelLeaseErrorCode code() const noexcept;

private:
    ModelLeaseErrorCode code_;
};

/// Exact resource deltas reserved in one atomic operation.
struct ModelLeaseRequest {
    std::uint64_t host_inventory_generation = 0;
    std::string reservation_id;
    std::uint64_t ram_bytes = 0;
    std::map<std::string, std::uint64_t> vram_bytes;
    std::uint64_t kv_bytes = 0;
    std::uint64_t lookup_table_bytes = 0;
};

/// Current exact reservation accounting for diagnostics and admission tests.
struct ModelLeaseSnapshot {
    std::uint64_t generation = 0;
    std::uint64_t ram_bytes = 0;
    std::uint64_t ram_capacity_bytes = 0;
    std::map<std::string, std::uint64_t> vram_bytes;
    std::map<std::string, std::uint64_t> vram_capacity_bytes;
    std::uint64_t kv_bytes = 0;
    std::uint64_t lookup_table_bytes = 0;
    std::uint64_t active_leases = 0;
};

class ModelLeaseRegistry;

/**
 * @brief Move-only, idempotent RAII resource lease.
 *
 * A moved-from lease is inactive. `release()` and destruction never release
 * twice. The lease state remains valid if its registry is destroyed first.
 */
class ModelLease {
public:
    ModelLease() = default;
    ~ModelLease();
    ModelLease(const ModelLease&) = delete;
    ModelLease& operator=(const ModelLease&) = delete;
    ModelLease(ModelLease&& other) noexcept;
    ModelLease& operator=(ModelLease&& other) noexcept;

    /// @return True exactly when one live reservation is owned.
    [[nodiscard]] bool active() const noexcept;

    /// @return Stable reservation identifier, empty for an inactive lease.
    [[nodiscard]] const std::string& reservationId() const noexcept;

    /// Release once; repeated calls are safe and return false.
    [[nodiscard]] bool release() noexcept;

private:
    friend class ModelLeaseRegistry;
    struct State;
    ModelLease(std::shared_ptr<State> state, std::uint64_t id,
               std::string reservation_id);
    std::shared_ptr<State> state_;
    std::uint64_t id_ = 0;
    std::string reservation_id_;
};

/**
 * @brief One thread-safe owner of atomic inference capacity accounting.
 *
 * Acquisitions and inventory replacement are serialized. A changed generation
 * rejects all leases computed under the prior inventory.
 */
class ModelLeaseRegistry {
public:
    /// @param inventory Initial capacity snapshot; generation must be non-zero.
    explicit ModelLeaseRegistry(ModelHostInventory inventory);

    ModelLeaseRegistry(const ModelLeaseRegistry&) = delete;
    ModelLeaseRegistry& operator=(const ModelLeaseRegistry&) = delete;
    ModelLeaseRegistry(ModelLeaseRegistry&&) = delete;
    ModelLeaseRegistry& operator=(ModelLeaseRegistry&&) = delete;

    /**
     * @brief Atomically reserve one complete request or fail without mutation.
     * @throws ModelLeaseError for stale generation, overflow or overcommit.
     */
    [[nodiscard]] ModelLease acquire(const ModelLeaseRequest& request);

    /**
     * @brief Replace capacity generation without releasing active leases.
     * @throws ModelLeaseError if the inventory is invalid or the generation
     * is not strictly greater than the current generation.
     */
    void replaceInventory(ModelHostInventory inventory);

    /// @return Exact current usage and capacity while holding one snapshot lock.
    [[nodiscard]] ModelLeaseSnapshot snapshot() const;

    /**
     * @return A model-load request reserving exact plan model, context and
     * compute bytes. Mapped file bytes are excluded unless mlocked.
     */
    [[nodiscard]] static ModelLeaseRequest forModelLoad(
        const InferencePlacementPlan& plan,
        std::string reservation_id);

    /**
     * @return A request-level KV/lookup reservation with checked arithmetic.
     * @throws ModelLeaseError when the request cannot be represented.
     */
    [[nodiscard]] static ModelLeaseRequest forAdmission(
        std::uint64_t generation,
        std::string reservation_id,
        std::uint64_t kv_bytes,
        std::uint64_t lookup_table_bytes);

private:
    std::shared_ptr<ModelLease::State> state_;
};

[[nodiscard]] const char* toString(ModelLeaseErrorCode code);

} // namespace themis::llm
