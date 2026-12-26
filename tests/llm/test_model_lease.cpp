#include "llm/model_lease.h"

#include <gtest/gtest.h>

#include <atomic>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace themis::llm {
namespace {

ModelHostInventory inventory(std::uint64_t ram = 1000) {
    return {
        1, 7, ram, 500, 0, {"cuda", "cpu"}, {"gpu0"},
        {{"gpu0", "cuda", 500}}
    };
}

ModelLeaseRequest request(std::string id, std::uint64_t ram,
                          std::uint64_t vram = 0) {
    ModelLeaseRequest result;
    result.host_inventory_generation = 7;
    result.reservation_id = std::move(id);
    result.ram_bytes = ram;
    if (vram != 0) result.vram_bytes["gpu0"] = vram;
    return result;
}

TEST(ModelLeaseTest, AtomicallyPreventsRamAndVramOvercommit) {
    ModelLeaseRegistry registry(inventory());
    auto first = registry.acquire(request("model-a", 700, 350));
    EXPECT_TRUE(first.active());
    EXPECT_THROW(
        {
            try {
                (void)registry.acquire(request("model-b", 301, 151));
            } catch (const ModelLeaseError& error) {
                EXPECT_EQ(error.code(), ModelLeaseErrorCode::Overcommitted);
                throw;
            }
        },
        ModelLeaseError);
    auto snapshot = registry.snapshot();
    EXPECT_EQ(snapshot.active_leases, 1);
    EXPECT_EQ(snapshot.ram_bytes, 700);
    EXPECT_EQ(snapshot.vram_bytes.at("gpu0"), 350);
}

TEST(ModelLeaseTest, ReleaseIsMoveOnlyLateReleaseAndIdempotent) {
    ModelLeaseRegistry registry(inventory());
    ModelLease moved;
    {
        auto original = registry.acquire(request("moving", 100, 100));
        moved = std::move(original);
        EXPECT_FALSE(original.active());
        EXPECT_TRUE(moved.active());
    }
    EXPECT_EQ(registry.snapshot().active_leases, 1);
    EXPECT_TRUE(moved.release());
    EXPECT_FALSE(moved.release());
    EXPECT_FALSE(moved.active());
    EXPECT_EQ(registry.snapshot().active_leases, 0);
}

TEST(ModelLeaseTest, RegistryDestructionDoesNotInvalidateLateRelease) {
    std::shared_ptr<ModelLeaseRegistry> registry;
    registry = std::make_shared<ModelLeaseRegistry>(inventory());
    auto lease = registry->acquire(request("late", 100, 100));
    registry.reset();
    EXPECT_TRUE(lease.active());
    EXPECT_TRUE(lease.release());
}

TEST(ModelLeaseTest, FinalStateOwnerDoesNotDestroyMutexWhileItIsLocked) {
    // Regression: release() must keep State alive until lock_guard unlocks
    // when the registry and lease together are the final owners.
    for (int i = 0; i < 64; ++i) {
        auto registry = std::make_unique<ModelLeaseRegistry>(inventory());
        auto lease = registry->acquire(
            request("destructor-" + std::to_string(i), 10, 5));
        registry.reset();
        EXPECT_TRUE(lease.active());
        // Scope exit is the reproducer: destructor performs the final release
        // and state_ is the final State owner.
    }
}

TEST(ModelLeaseTest, StaleGenerationIsRejectedWithoutMutation) {
    ModelLeaseRegistry registry(inventory());
    auto replacement = inventory(1200);
    replacement.generation = 8;
    registry.replaceInventory(std::move(replacement));
    EXPECT_THROW(
        {
            try {
                (void)registry.acquire(request("stale", 10));
            } catch (const ModelLeaseError& error) {
                EXPECT_EQ(error.code(), ModelLeaseErrorCode::StaleHostInventory);
                throw;
            }
        },
        ModelLeaseError);
    EXPECT_EQ(registry.snapshot().active_leases, 0);
}

TEST(ModelLeaseTest, CurrentGenerationReplacementKeepsOldLeasesAccounted) {
    ModelLeaseRegistry registry(inventory());
    auto existing = registry.acquire(request("existing", 600, 400));
    auto replacement = inventory(100);
    replacement.generation = 8;
    registry.replaceInventory(std::move(replacement));
    EXPECT_TRUE(existing.active());
    EXPECT_EQ(registry.snapshot().ram_bytes, 600);
    EXPECT_EQ(registry.snapshot().ram_capacity_bytes, 100);
    EXPECT_THROW((void)registry.acquire({
        8, "new", 1, {}, 0, 0
    }), ModelLeaseError);
    EXPECT_TRUE(existing.release());
}

TEST(ModelLeaseTest, ConcurrentAcquisitionCannotDoubleBookLastCapacity) {
    ModelLeaseRegistry registry(inventory(1000));
    std::atomic<int> successes{0};
    std::vector<std::thread> workers;
    std::vector<ModelLease> leases(16);
    for (std::size_t i = 0; i < leases.size(); ++i) {
        workers.emplace_back([&, i] {
            try {
                leases[i] = registry.acquire(request("worker-" + std::to_string(i), 100, 50));
                successes.fetch_add(1, std::memory_order_relaxed);
            } catch (const ModelLeaseError& error) {
                EXPECT_EQ(error.code(), ModelLeaseErrorCode::Overcommitted);
            }
        });
    }
    for (auto& worker : workers) worker.join();
    EXPECT_EQ(successes.load(), 10);
    EXPECT_EQ(registry.snapshot().ram_bytes, 1000);
    EXPECT_EQ(registry.snapshot().vram_bytes.at("gpu0"), 500);
    for (auto& lease : leases) (void)lease.release();
    EXPECT_EQ(registry.snapshot().active_leases, 0);
}

TEST(ModelLeaseTest, ModelAndAdmissionReservationsPreserveExactBytes) {
    InferencePlacementPlan plan;
    plan.schema_version = 2;
    plan.decision_digest = "test-plan-digest";
    plan.host_inventory_generation = 7;
    plan.cpu_resident_bytes = 100;
    plan.mlock_resident_bytes = 20;
    plan.draft_resident_bytes = 30;
    plan.lookup_table_bytes = 40;
    plan.moe_resident_bytes = 50;
    plan.model_bytes_per_device["gpu0"] = 100;
    plan.context_bytes_per_device["gpu0"] = 200;
    plan.compute_bytes_per_device["gpu0"] = 300;
    const auto model = ModelLeaseRegistry::forModelLoad(plan, "model");
    EXPECT_EQ(model.ram_bytes, 240);
    EXPECT_EQ(model.vram_bytes.at("gpu0"), 600);
    const auto admission = ModelLeaseRegistry::forAdmission(7, "request", 25, 5);
    EXPECT_EQ(admission.kv_bytes, 25);
    EXPECT_EQ(admission.lookup_table_bytes, 5);
}

TEST(ModelLeaseTest, AdmissionReleaseReturnsKvAndLookupCapacity) {
    ModelLeaseRegistry registry(inventory(100));
    {
        auto lease =
            registry.acquire(ModelLeaseRegistry::forAdmission(7, "request", 40, 10));
        EXPECT_EQ(registry.snapshot().ram_bytes, 50);
        EXPECT_EQ(registry.snapshot().kv_bytes, 40);
        EXPECT_EQ(registry.snapshot().lookup_table_bytes, 10);
    }
    const auto snapshot = registry.snapshot();
    EXPECT_EQ(snapshot.ram_bytes, 0);
    EXPECT_EQ(snapshot.kv_bytes, 0);
    EXPECT_EQ(snapshot.lookup_table_bytes, 0);
}

TEST(ModelLeaseTest, ModelLeaseUsesUnionOfEveryDeviceMemoryMap) {
    InferencePlacementPlan plan;
    plan.schema_version = 2;
    plan.decision_digest = "digest";
    plan.host_inventory_generation = 7;
    plan.context_bytes_per_device["gpu0"] = 2;
    plan.compute_bytes_per_device["gpu1"] = 3;
    plan.model_bytes_per_device["gpu2"] = 5;
    const auto lease =
        ModelLeaseRegistry::forModelLoad(plan, "model-union");
    EXPECT_EQ(lease.vram_bytes.size(), 3);
    EXPECT_EQ(lease.vram_bytes.at("gpu0"), 2);
    EXPECT_EQ(lease.vram_bytes.at("gpu1"), 3);
    EXPECT_EQ(lease.vram_bytes.at("gpu2"), 5);
}

TEST(ModelLeaseTest, DeviceUnionSumsAreOverflowChecked) {
    InferencePlacementPlan plan;
    plan.schema_version = 2;
    plan.decision_digest = "digest";
    plan.host_inventory_generation = 7;
    plan.model_bytes_per_device["gpu0"] =
        std::numeric_limits<std::uint64_t>::max();
    plan.context_bytes_per_device["gpu0"] = 1;
    EXPECT_THROW(
        {
            try {
                (void)ModelLeaseRegistry::forModelLoad(plan, "overflow");
            } catch (const ModelLeaseError& error) {
                EXPECT_EQ(error.code(),
                          ModelLeaseErrorCode::ReservationOverflow);
                throw;
            }
        },
        ModelLeaseError);
}

TEST(ModelLeaseTest, MappedModelIsOnlyReservedWhenLocked) {
    InferencePlacementPlan plan;
    plan.schema_version = 2;
    plan.decision_digest = "digest";
    plan.host_inventory_generation = 7;
    plan.cpu_resident_bytes = 20;
    plan.mmap_resident_bytes = 100;
    auto mapped = ModelLeaseRegistry::forModelLoad(plan, "mapped");
    EXPECT_EQ(mapped.ram_bytes, 20);
    plan.mlock_resident_bytes = 100;
    auto locked = ModelLeaseRegistry::forModelLoad(plan, "locked");
    EXPECT_EQ(locked.ram_bytes, 120);
}

} // namespace
} // namespace themis::llm
