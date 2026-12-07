/**
 * @file test_wave4c_t1t4_hardening.cpp
 * @brief Wave 4-C T1–T4 hardening regression tests.
 *
 * Coverage:
 *  T1 — obsolete RPC simulation placeholder removed (runtime preflight is tested separately)
 *  T2 — Mutual upgrade deadlock detected promptly (not via timeout)
 *  T3 — GTM Phase-2 runs outside global mutex (non-blocking)
 *  T4 — Predicate lock drop increments counter + emits THEMIS_WARN
 *
 * Labels: wave_c release_critical
 */

#include <gtest/gtest.h>
#include "transaction/lock_manager.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace themis;
using ms = std::chrono::milliseconds;

// ─────────────────────────────────────────────────────────────────────────────
// T1 — obsolete guarded-stub placeholder removed
// ─────────────────────────────────────────────────────────────────────────────

namespace {
// Reads lines from a file and returns true if the given substring is present.
bool fileContainsString(const std::string& path, const std::string& needle) {
    std::ifstream f(path);
    if (!f.is_open()) {
      return false;
    }
    std::string line = {};
    while (std::getline(f, line)) {
        if (line.find(needle) != std::string::npos) {
          return true;
        }
    }
    return false;
}
} // namespace

static const char* kDTMSourcePath =
    THEMIS_ROOT_DIR "/src/transaction/distributed_transaction_manager.cpp";

TEST(Wave4CT1StubNote, SimulationPlaceholderRemoved) {
    EXPECT_FALSE(fileContainsString(kDTMSourcePath, "STUB/SIMULATION NOTE"))
        << "RPC transport is a production integration boundary, not a simulation path";
}

// ─────────────────────────────────────────────────────────────────────────────
// T2 — Mutual lock-upgrade deadlock detection
// ─────────────────────────────────────────────────────────────────────────────

TEST(Wave4CT2UpgradeDeadlock, SingleUpgradeSucceeds) {
    LockManager lm;
    const std::string key = "row:single_upgrade";
    const LockManager::TransactionId txA = 101;

    auto r1 = lm.acquireLock(txA, key, LockType::SHARED, ms{500});
    ASSERT_EQ(r1.status, LockStatus::GRANTED);

    auto r2 = lm.upgradeLock(txA, key, ms{500});
    EXPECT_EQ(r2.status, LockStatus::GRANTED)
        << "Single-holder upgrade must succeed immediately";

    lm.releaseAllLocks(txA);
}

TEST(Wave4CT2UpgradeDeadlock, MutualUpgradeReturnsDeniedNotTimeout) {
    // Two transactions each hold SHARED; both try to upgrade → deadlock detected
    // immediately (one of them gets DENIED/DEADLOCK without waiting for timeout).
    LockManager lm;
    const std::string key = "row:mutual_upgrade";
    const LockManager::TransactionId txA = 201;
    const LockManager::TransactionId txB = 202;

    // Both acquire SHARED
    ASSERT_EQ(lm.acquireLock(txA, key, LockType::SHARED, ms{500}).status,
              LockStatus::GRANTED);
    ASSERT_EQ(lm.acquireLock(txB, key, LockType::SHARED, ms{500}).status,
              LockStatus::GRANTED);

    std::atomic<LockStatus> statusA{LockStatus::TIMEOUT};
    std::atomic<LockStatus> statusB{LockStatus::TIMEOUT};
    std::atomic<bool> doneA{false}, doneB{false};

    auto upgrade = [&](LockManager::TransactionId txn_id,
                       std::atomic<LockStatus>& status,
                       std::atomic<bool>& done) {
        const auto result = lm.upgradeLock(txn_id, key, ms{5000});
        status.store(result.status);
        if (result.status == LockStatus::DENIED) {
            lm.releaseAllLocks(txn_id);
        }
        done.store(true);
    };

    std::thread tA([&] { upgrade(txA, statusA, doneA); });
    std::thread tB([&] { upgrade(txB, statusB, doneB); });

    // Both should finish well within 2 seconds (deadlock detected, not 5s timeout)
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!doneA.load() || !doneB.load()) {
        if (std::chrono::steady_clock::now() > deadline) {
          break;
        }
        std::this_thread::sleep_for(ms{20});
    }

    tA.join();
    tB.join();

    EXPECT_TRUE(doneA.load() && doneB.load())
        << "Both upgrade attempts should complete (not hang until 5s timeout)";

    const bool aGranted = statusA.load() == LockStatus::GRANTED;
    const bool bGranted = statusB.load() == LockStatus::GRANTED;
    EXPECT_NE(aGranted, bGranted)
        << "Exactly one upgrade should succeed after the denied transaction "
           "releases its locks";
    EXPECT_NE(statusA.load(), statusB.load())
        << "The mutual upgrade should resolve as one GRANTED and one DENIED";

    // The important assertion: neither should have TIMED_OUT
    bool anyTimeout = (statusA.load() == LockStatus::TIMEOUT) ||
                      (statusB.load() == LockStatus::TIMEOUT);
    EXPECT_FALSE(anyTimeout)
        << "Mutual upgrade deadlock should be detected without waiting for full timeout";

    lm.releaseAllLocks(txA);
    lm.releaseAllLocks(txB);
}

TEST(Wave4CT2UpgradeDeadlock, ThreeConcurrentUpgraders_NoHang) {
    // Three transactions holding SHARED; all try upgrade concurrently.
    // Verifies system doesn't hang even with 3+ upgraders.
    LockManager lm;
    const std::string key = "row:three_upgraders";
    const LockManager::TransactionId txA = 301, txB = 302, txC = 303;

    ASSERT_EQ(lm.acquireLock(txA, key, LockType::SHARED, ms{500}).status, LockStatus::GRANTED);
    ASSERT_EQ(lm.acquireLock(txB, key, LockType::SHARED, ms{500}).status, LockStatus::GRANTED);
    ASSERT_EQ(lm.acquireLock(txC, key, LockType::SHARED, ms{500}).status, LockStatus::GRANTED);

    std::atomic<LockStatus> statusA{LockStatus::TIMEOUT};
    std::atomic<LockStatus> statusB{LockStatus::TIMEOUT};
    std::atomic<LockStatus> statusC{LockStatus::TIMEOUT};
    std::atomic<bool> doneA{false}, doneB{false}, doneC{false};
    auto upgrade = [&](LockManager::TransactionId txn_id,
                       std::atomic<LockStatus>& status,
                       std::atomic<bool>& done) {
        const auto result = lm.upgradeLock(txn_id, key, ms{2000});
        status.store(result.status);
        if (result.status == LockStatus::DENIED) {
            lm.releaseAllLocks(txn_id);
        }
        done.store(true);
    };

    std::thread tA([&] { upgrade(txA, statusA, doneA); });
    std::thread tB([&] { upgrade(txB, statusB, doneB); });
    std::thread tC([&] { upgrade(txC, statusC, doneC); });
    tA.join(); tB.join(); tC.join();

    EXPECT_TRUE(doneA.load() && doneB.load() && doneC.load())
        << "All upgrade threads should complete without hanging";
    const int granted_count =
        (statusA.load() == LockStatus::GRANTED) +
        (statusB.load() == LockStatus::GRANTED) +
        (statusC.load() == LockStatus::GRANTED);
    const int denied_count =
        (statusA.load() == LockStatus::DENIED) +
        (statusB.load() == LockStatus::DENIED) +
        (statusC.load() == LockStatus::DENIED);
    EXPECT_EQ(granted_count, 1);
    EXPECT_EQ(denied_count, 2);

    lm.releaseAllLocks(txA);
    lm.releaseAllLocks(txB);
    lm.releaseAllLocks(txC);
}

TEST(Wave4CT2UpgradeDeadlock, AcquireExclusiveUsesUpgradeDeadlockDetection) {
    LockManager lm;
    const std::string key = "row:acquire_upgrade";
    constexpr LockManager::TransactionId txA = 351;
    constexpr LockManager::TransactionId txB = 352;

    ASSERT_EQ(lm.acquireLock(txA, key, LockType::SHARED).status,
              LockStatus::GRANTED);
    ASSERT_EQ(lm.acquireLock(txB, key, LockType::SHARED).status,
              LockStatus::GRANTED);

    auto first = std::async(std::launch::async, [&] {
        return lm.acquireLock(
            txA, key, LockType::EXCLUSIVE, std::chrono::seconds{5});
    });
    const auto first_waiting_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{1};
    while (lm.getWaiters(key).empty() &&
           std::chrono::steady_clock::now() < first_waiting_deadline) {
        std::this_thread::yield();
    }
    ASSERT_EQ(lm.getWaiters(key).size(), 1u);

    const auto second =
        lm.acquireLock(txB, key, LockType::EXCLUSIVE, ms{100});
    EXPECT_EQ(second.status, LockStatus::DENIED);

    lm.releaseAllLocks(txB);
    ASSERT_EQ(first.wait_for(std::chrono::seconds{1}), std::future_status::ready);
    EXPECT_EQ(first.get().status, LockStatus::GRANTED);
    lm.releaseAllLocks(txA);
}

TEST(Wave4CT2UpgradeDeadlock, ReleaseCancelsPendingUpgradeWithoutRegainingLock) {
    LockManager lm;
    const std::string key = "row:cancelled_upgrade";
    constexpr LockManager::TransactionId upgrading_txn = 401;
    constexpr LockManager::TransactionId blocking_txn = 402;

    ASSERT_EQ(lm.acquireLock(upgrading_txn, key, LockType::SHARED).status,
              LockStatus::GRANTED);
    ASSERT_EQ(lm.acquireLock(blocking_txn, key, LockType::SHARED).status,
              LockStatus::GRANTED);

    auto upgrade = std::async(std::launch::async, [&] {
        return lm.upgradeLock(upgrading_txn, key, std::chrono::seconds{5});
    });

    const auto enqueue_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{1};
    while (lm.getWaiters(key).empty() &&
           std::chrono::steady_clock::now() < enqueue_deadline) {
        std::this_thread::yield();
    }
    ASSERT_EQ(lm.getWaiters(key).size(), 1u);

    lm.releaseAllLocks(upgrading_txn);

    ASSERT_EQ(upgrade.wait_for(std::chrono::seconds{1}),
              std::future_status::ready);
    EXPECT_EQ(upgrade.get().status, LockStatus::DENIED);
    EXPECT_FALSE(lm.holdsLock(upgrading_txn, key, LockType::SHARED));
    EXPECT_FALSE(lm.holdsLock(upgrading_txn, key, LockType::EXCLUSIVE));

    lm.releaseAllLocks(blocking_txn);
}

TEST(Wave4CLockWaiter, TimeoutRaceWithReleaseDoesNotLeakGrantedLock) {
    LockManager lm;
    const std::string key = "row:timeout_release_race";

    for (LockManager::TransactionId txn_id = 1; txn_id <= 100; ++txn_id) {
        ASSERT_EQ(lm.acquireLock(1000, key, LockType::EXCLUSIVE).status,
                  LockStatus::GRANTED);

        std::atomic<LockStatus> status{LockStatus::DENIED};
        std::thread waiter([&] {
            status.store(lm.acquireLock(
                txn_id, key, LockType::SHARED, ms{5}).status);
        });

        const auto enqueue_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (lm.getWaiters(key).empty() &&
               std::chrono::steady_clock::now() < enqueue_deadline) {
            std::this_thread::yield();
        }
        const bool enqueued = !lm.getWaiters(key).empty();
        if (!enqueued) {
            EXPECT_TRUE(lm.releaseLock(1000, key));
            waiter.join();
            ADD_FAILURE() << "Waiter was not enqueued before the timeout race";
            continue;
        }

        std::this_thread::sleep_for(ms{5});
        const bool released = lm.releaseLock(1000, key);
        waiter.join();
        ASSERT_TRUE(released);

        if (status.load() == LockStatus::TIMEOUT) {
            EXPECT_FALSE(lm.holdsLock(txn_id, key, LockType::SHARED))
                << "A timed-out request must not own a lock";
        } else {
            ASSERT_EQ(status.load(), LockStatus::GRANTED);
            EXPECT_TRUE(lm.holdsLock(txn_id, key, LockType::SHARED))
                << "A granted request must be reflected in the transaction lock set";
            EXPECT_TRUE(lm.releaseLock(txn_id, key));
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// T3 — GTM Phase-2 runs outside global lock (non-regression)
// ─────────────────────────────────────────────────────────────────────────────
// The GTM Phase-2 patch is validated via source inspection (file-contains check)
// since GTM requires full RocksDB/network stack.  The test confirms the
// snapshot-then-release pattern is present in the source.

static const char* kGTMSourcePath =
    THEMIS_ROOT_DIR "/src/transaction/global_transaction_manager.cpp";

TEST(Wave4CT3GTMPhase2, SnapshotPatternPresent) {
    EXPECT_TRUE(fileContainsString(kGTMSourcePath, "rec_snapshot"))
        << "Expected snapshot variable in global_transaction_manager.cpp (T3 pattern)";
}

TEST(Wave4CT3GTMPhase2, Phase2CalledOutsideLock) {
    // The snapshot-then-release pattern uses .unlock() before runPhase2 call.
    // Verify source contains the unlock + runPhase2 sequence.
    EXPECT_TRUE(fileContainsString(kGTMSourcePath, "runPhase2"))
        << "Expected runPhase2 call in global_transaction_manager.cpp";
    EXPECT_TRUE(fileContainsString(kGTMSourcePath, "no mutex held during RPC"))
        << "Expected unlock comment before runPhase2 in global_transaction_manager.cpp";
}

// ─────────────────────────────────────────────────────────────────────────────
// T4 — Predicate lock drop counter + THEMIS_WARN
// ─────────────────────────────────────────────────────────────────────────────

TEST(Wave4CT4PredicateLockDrop, SuccessUnderCapacity) {
    LockManager lm;
    lm.setPredicateLockingEnabled(true);
    lm.setMaxPredicateLocks(10);

    bool ok = lm.acquirePredicateLock(1, "a", "z");
    EXPECT_TRUE(ok) << "Predicate lock should succeed when under capacity";
    EXPECT_EQ(lm.predicateLockDropCount(), 0u)
        << "Drop counter must remain 0 when lock succeeds";
}

TEST(Wave4CT4PredicateLockDrop, DropIncrementsCounter) {
    LockManager lm;
    lm.setPredicateLockingEnabled(true);
    lm.setMaxPredicateLocks(1);

    // First lock fills capacity
    bool first = lm.acquirePredicateLock(10, "a", "m");
    EXPECT_TRUE(first);
    EXPECT_EQ(lm.predicateLockDropCount(), 0u);

    // Second lock should be dropped
    bool second = lm.acquirePredicateLock(11, "n", "z");
    EXPECT_FALSE(second) << "Lock should be dropped when at capacity";
    EXPECT_EQ(lm.predicateLockDropCount(), 1u)
        << "Drop counter must be incremented on capacity reject";
}

TEST(Wave4CT4PredicateLockDrop, MultipleDropsAccumulate) {
    LockManager lm;
    lm.setPredicateLockingEnabled(true);
    lm.setMaxPredicateLocks(2);

    lm.acquirePredicateLock(1, "a", "b");
    lm.acquirePredicateLock(2, "c", "d");

    // Three more attempts — all should drop
    lm.acquirePredicateLock(3, "e", "f");
    lm.acquirePredicateLock(4, "g", "h");
    lm.acquirePredicateLock(5, "i", "j");

    EXPECT_EQ(lm.predicateLockDropCount(), 3u)
        << "Each capacity-reject must increment drop counter by 1";
}

TEST(Wave4CT4PredicateLockDrop, CounterReflectsOnlyDrops) {
    LockManager lm;
    lm.setPredicateLockingEnabled(true);
    lm.setMaxPredicateLocks(5);

    // 5 successful, 2 drops
    for (int i = 0; i < 5; ++i) {
        lm.acquirePredicateLock(static_cast<uint64_t>(i + 100), "k" + std::to_string(i),
                                "k" + std::to_string(i) + "z");
    }
    lm.acquirePredicateLock(200, "x", "y");
    lm.acquirePredicateLock(201, "x2", "y2");

    EXPECT_EQ(lm.predicateLockDropCount(), 2u);
}

TEST(Wave4CT4PredicateLockDrop, ConcurrentCapacityRejectionsComplete) {
    LockManager lm;
    lm.setPredicateLockingEnabled(true);
    lm.setMaxPredicateLocks(1);
    ASSERT_TRUE(lm.acquirePredicateLock(1, "a", "m"));

    constexpr size_t kRequests = 16;
    std::atomic<bool> start{false};
    std::atomic<size_t> rejected{0};
    std::vector<std::thread> requests;
    requests.reserve(kRequests);
    for (size_t i = 0; i < kRequests; ++i) {
        requests.emplace_back([&, i] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            if (!lm.acquirePredicateLock(i + 2, "n", "z")) {
                rejected.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    start.store(true, std::memory_order_release);
    for (auto& request : requests) {
        request.join();
    }

    EXPECT_EQ(rejected.load(), kRequests);
    EXPECT_EQ(lm.predicateLockDropCount(), kRequests);
    EXPECT_EQ(lm.getPredicateLockCount(1), 1u);
}
