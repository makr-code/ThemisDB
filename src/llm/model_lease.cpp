/**
 * @file model_lease.cpp
 * @brief Atomic generation-fenced inference lease accounting.
 */

#include "llm/model_lease.h"

#include <algorithm>
#include <limits>
#include <mutex>
#include <set>
#include <utility>

namespace themis::llm {

struct ModelLease::State {
    mutable std::mutex mutex;
    ModelHostInventory inventory;
    std::uint64_t ram_used = 0;
    std::map<std::string, std::uint64_t> vram_used;
    std::map<std::string, std::uint64_t> vram_capacity;
    std::uint64_t kv_used = 0;
    std::uint64_t lookup_used = 0;
    std::uint64_t next_id = 1;
    std::set<std::string> reservation_ids;
    std::map<std::uint64_t, ModelLeaseRequest> leases;
};

namespace {

[[noreturn]] void fail(ModelLeaseErrorCode code, std::string reason) {
    throw ModelLeaseError(code, std::move(reason));
}

std::uint64_t checkedAdd(std::uint64_t left, std::uint64_t right) {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        fail(ModelLeaseErrorCode::ReservationOverflow,
             "reservation byte arithmetic overflow");
    }
    return left + right;
}

void validateInventory(const ModelHostInventory& inventory) {
    if (inventory.generation == 0) {
        fail(ModelLeaseErrorCode::InvalidRequest,
             "host inventory generation must be non-zero");
    }
    std::set<std::string> names;
    for (const auto& device : inventory.device_capacity) {
        if (device.name.empty() || !names.insert(device.name).second) {
            fail(ModelLeaseErrorCode::InvalidRequest,
                 "host inventory contains an empty or duplicate device");
        }
    }
}

std::uint64_t ramRequirement(const ModelLeaseRequest& request) {
    return checkedAdd(request.ram_bytes,
                      checkedAdd(request.kv_bytes, request.lookup_table_bytes));
}

} // namespace

ModelLeaseError::ModelLeaseError(ModelLeaseErrorCode code, std::string reason)
    : std::runtime_error(std::move(reason)), code_(code) {}

ModelLeaseErrorCode ModelLeaseError::code() const noexcept {
    return code_;
}

const char* toString(ModelLeaseErrorCode code) {
    switch (code) {
        case ModelLeaseErrorCode::StaleHostInventory: return "STALE_HOST_INVENTORY";
        case ModelLeaseErrorCode::ReservationOverflow: return "RESERVATION_OVERFLOW";
        case ModelLeaseErrorCode::Overcommitted: return "OVERCOMMITTED";
        case ModelLeaseErrorCode::InvalidRequest: return "INVALID_REQUEST";
    }
    return "INVALID_REQUEST";
}

ModelLease::~ModelLease() {
    (void)release();
}

ModelLease::ModelLease(std::shared_ptr<State> state, std::uint64_t id,
                       std::string reservation_id)
    : state_(std::move(state)), id_(id),
      reservation_id_(std::move(reservation_id)) {}

ModelLease::ModelLease(ModelLease&& other) noexcept {
    *this = std::move(other);
}

ModelLease& ModelLease::operator=(ModelLease&& other) noexcept {
    if (this != &other) {
        (void)release();
        state_ = std::move(other.state_);
        id_ = other.id_;
        reservation_id_ = std::move(other.reservation_id_);
        other.id_ = 0;
        other.reservation_id_.clear();
    }
    return *this;
}

bool ModelLease::active() const noexcept {
    return state_ && id_ != 0;
}

const std::string& ModelLease::reservationId() const noexcept {
    return reservation_id_;
}

bool ModelLease::release() noexcept {
    if (!state_ || id_ == 0) return false;
    try {
        // Keep a strong State owner distinct from state_. The lease may own
        // the final State reference (for example after registry destruction);
        // resetting state_ while holding its mutex would destroy the mutex
        // before lock_guard unlocks it.
        auto state = state_;
        bool released = false;
        {
            std::lock_guard<std::mutex> guard(state->mutex);
            const auto it = state->leases.find(id_);
            if (it == state->leases.end()) {
                id_ = 0;
                reservation_id_.clear();
            } else {
                state->ram_used -= ramRequirement(it->second);
                state->kv_used -= it->second.kv_bytes;
                state->lookup_used -= it->second.lookup_table_bytes;
                for (const auto& [device, bytes] : it->second.vram_bytes) {
                    state->vram_used.at(device) -= bytes;
                }
                state->reservation_ids.erase(it->second.reservation_id);
                state->leases.erase(it);
                id_ = 0;
                reservation_id_.clear();
                released = true;
            }
        }
        state_.reset();
        return released;
    } catch (...) {
        return false;
    }
}

ModelLeaseRegistry::ModelLeaseRegistry(ModelHostInventory inventory)
    : state_(std::make_shared<ModelLease::State>()) {
    validateInventory(inventory);
    state_->inventory = std::move(inventory);
    for (const auto& device : state_->inventory.device_capacity) {
        state_->vram_capacity.emplace(device.name, device.available_vram_bytes);
        state_->vram_used.emplace(device.name, 0);
    }
}

ModelLease ModelLeaseRegistry::acquire(const ModelLeaseRequest& request) {
    if (request.reservation_id.empty()) {
        fail(ModelLeaseErrorCode::InvalidRequest,
             "reservation_id must be non-empty");
    }
    std::lock_guard<std::mutex> guard(state_->mutex);
    if (request.host_inventory_generation != state_->inventory.generation) {
        fail(ModelLeaseErrorCode::StaleHostInventory,
             "reservation was computed from a stale host inventory generation");
    }
    if (state_->reservation_ids.contains(request.reservation_id)) {
        fail(ModelLeaseErrorCode::InvalidRequest,
             "reservation_id is already active");
    }
    const auto ram_required = ramRequirement(request);
    const auto ram_total = checkedAdd(state_->ram_used, ram_required);
    if (ram_total > state_->inventory.available_ram_bytes) {
        fail(ModelLeaseErrorCode::Overcommitted,
             "RAM and request KV reservation would overcommit host capacity");
    }
    for (const auto& [device, bytes] : request.vram_bytes) {
        const auto capacity = state_->vram_capacity.find(device);
        const auto used = state_->vram_used.find(device);
        if (capacity == state_->vram_capacity.end() ||
            used == state_->vram_used.end()) {
            fail(ModelLeaseErrorCode::InvalidRequest,
                 "reservation references unknown accelerator '" + device + "'");
        }
        if (used->second >= capacity->second
                ? bytes != 0
                : bytes > capacity->second - used->second) {
            fail(ModelLeaseErrorCode::Overcommitted,
                 "VRAM reservation would overcommit accelerator '" + device + "'");
        }
    }

    if (state_->next_id == std::numeric_limits<std::uint64_t>::max()) {
        fail(ModelLeaseErrorCode::ReservationOverflow,
             "lease identifier space exhausted");
    }
    const auto id = state_->next_id;
    ModelLease lease(state_, id, request.reservation_id);
    state_->leases.emplace(id, request);
    try {
        if (!state_->reservation_ids.insert(request.reservation_id).second) {
            state_->leases.erase(id);
            fail(ModelLeaseErrorCode::InvalidRequest,
                 "reservation_id became active concurrently");
        }
    } catch (...) {
        state_->leases.erase(id);
        throw;
    }
    ++state_->next_id;
    state_->ram_used = ram_total;
    state_->kv_used = checkedAdd(state_->kv_used, request.kv_bytes);
    state_->lookup_used =
        checkedAdd(state_->lookup_used, request.lookup_table_bytes);
    for (const auto& [device, bytes] : request.vram_bytes) {
        state_->vram_used.at(device) += bytes;
    }
    return lease;
}

void ModelLeaseRegistry::replaceInventory(ModelHostInventory inventory) {
    validateInventory(inventory);
    std::lock_guard<std::mutex> guard(state_->mutex);
    if (inventory.generation <= state_->inventory.generation) {
        fail(ModelLeaseErrorCode::StaleHostInventory,
             "replacement host inventory generation must advance");
    }
    std::map<std::string, std::uint64_t> new_capacity;
    for (const auto& device : inventory.device_capacity) {
        new_capacity.emplace(device.name, device.available_vram_bytes);
    }
    for (const auto& [device, used] : state_->vram_used) {
        if (used > 0 && !new_capacity.contains(device)) {
            fail(ModelLeaseErrorCode::InvalidRequest,
                 "replacement inventory removes an accelerator with active leases");
        }
    }
    auto new_used = state_->vram_used;
    for (const auto& [device, capacity] : new_capacity) {
        (void)capacity;
        new_used.try_emplace(device, 0);
    }
    state_->inventory = std::move(inventory);
    state_->vram_capacity = std::move(new_capacity);
    state_->vram_used = std::move(new_used);
}

ModelLeaseSnapshot ModelLeaseRegistry::snapshot() const {
    std::lock_guard<std::mutex> guard(state_->mutex);
    ModelLeaseSnapshot result;
    result.generation = state_->inventory.generation;
    result.ram_bytes = state_->ram_used;
    result.ram_capacity_bytes = state_->inventory.available_ram_bytes;
    result.vram_bytes = state_->vram_used;
    result.vram_capacity_bytes = state_->vram_capacity;
    result.kv_bytes = state_->kv_used;
    result.lookup_table_bytes = state_->lookup_used;
    result.active_leases = state_->leases.size();
    return result;
}

ModelLeaseRequest ModelLeaseRegistry::forModelLoad(
    const InferencePlacementPlan& plan, std::string reservation_id) {
    if (plan.schema_version != 4 || plan.host_inventory_generation == 0 ||
        reservation_id.empty() || plan.decision_digest.empty() ||
        plan.reason_code != ModelSelectionReasonCode::Selected) {
        fail(ModelLeaseErrorCode::InvalidRequest,
             "model lease requires a Phase 2 plan and reservation_id");
    }
    ModelLeaseRequest result;
    result.host_inventory_generation = plan.host_inventory_generation;
    result.reservation_id = std::move(reservation_id);
    result.ram_bytes = checkedAdd(
        plan.cpu_resident_bytes,
        checkedAdd(plan.mlock_resident_bytes,
                   checkedAdd(plan.compute_bytes_host,
                   checkedAdd(plan.kv_bytes_host,
                   checkedAdd(plan.draft_resident_bytes,
                              checkedAdd(plan.lookup_table_bytes,
                                         checkedAdd(plan.moe_resident_bytes,
                                                    plan.safety_reserve_bytes)))))));
    std::set<std::string> devices;
    for (const auto& reservation : plan.device_reservations) {
        if (!devices.insert(reservation.device).second) {
            fail(ModelLeaseErrorCode::InvalidRequest,
                 "model plan contains duplicate runtime device '" +
                     reservation.device + "'");
        }
    }
    if (devices.empty()) {
        for (const auto& [device, bytes] : plan.model_bytes_per_device) {
            (void)bytes;
            devices.insert(device);
        }
        for (const auto& [device, bytes] : plan.kv_bytes_per_device) {
            (void)bytes;
            devices.insert(device);
        }
        for (const auto& [device, bytes] : plan.compute_bytes_per_device) {
            (void)bytes;
            devices.insert(device);
        }
    }
    for (const auto& device : devices) {
        std::uint64_t bytes = 0;
        if (auto reservation = std::find_if(
                plan.device_reservations.begin(), plan.device_reservations.end(),
                [&](const RuntimeDeviceReservation& item) {
                    return item.device == device;
                });
            reservation != plan.device_reservations.end()) {
            bytes = checkedAdd(bytes, reservation->model_bytes);
            bytes = checkedAdd(bytes, reservation->context_bytes);
            bytes = checkedAdd(bytes, reservation->compute_bytes);
            bytes = checkedAdd(bytes, reservation->adapter_bytes);
        } else {
            if (const auto it = plan.model_bytes_per_device.find(device);
                it != plan.model_bytes_per_device.end()) {
                bytes = checkedAdd(bytes, it->second);
            }
            if (const auto it = plan.kv_bytes_per_device.find(device);
                it != plan.kv_bytes_per_device.end()) {
                bytes = checkedAdd(bytes, it->second);
            }
            if (const auto it = plan.compute_bytes_per_device.find(device);
                it != plan.compute_bytes_per_device.end()) {
                bytes = checkedAdd(bytes, it->second);
            }
        }
        bytes = checkedAdd(bytes, plan.safety_reserve_bytes);
        result.vram_bytes.emplace(device, bytes);
    }
    return result;
}

ModelLeaseRequest ModelLeaseRegistry::forAdmission(
    std::uint64_t generation,
    std::string reservation_id,
    std::uint64_t kv_bytes,
    std::uint64_t lookup_table_bytes) {
    if (generation == 0 || reservation_id.empty() ||
        (kv_bytes == 0 && lookup_table_bytes == 0)) {
        fail(ModelLeaseErrorCode::InvalidRequest,
             "request admission requires generation, ID and non-zero bytes");
    }
    (void)checkedAdd(kv_bytes, lookup_table_bytes);
    return {
        generation, std::move(reservation_id), 0, {},
        kv_bytes, lookup_table_bytes
    };
}

} // namespace themis::llm
