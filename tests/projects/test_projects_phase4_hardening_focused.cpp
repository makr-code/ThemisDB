/**
 * @file test_projects_phase4_hardening_focused.cpp
 * @brief Phase 4 edge-case hardening tests for projects module.
 * @note Test IDs: PRH-01..PRH-08 (Phase 4 Hardening)
 * @note Focus: conflict-heavy merge, lifecycle edge cases, snapshot integrity, collaboration contention
 */

#include <gtest/gtest.h>
#include "projects/project_versioning.h"
#include "projects/project_diff.h"
#include "projects/project_lifecycle.h"
#include "projects/collaboration_manager.h"
#include "storage/rocksdb_wrapper.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace themis;
using namespace themis::projects;

class ProjectsPhase4Test : public ::testing::Test {
protected:
    void SetUp() override {
        tmp_dir_ = fs::temp_directory_path() / "themis_projects_p4_test";
        fs::remove_all(tmp_dir_);
        fs::create_directories(tmp_dir_);
        RocksDBWrapper::Config cfg;
        cfg.db_path = tmp_dir_.string();
        storage_ = std::make_shared<RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());
    }

    void TearDown() override {
        storage_.reset();
        fs::remove_all(tmp_dir_);
    }

    fs::path tmp_dir_;
    std::shared_ptr<RocksDBWrapper> storage_;
};

// ──────────────────────────────────────────────────────────────────────────────
// PRH-01: Empty project_id validation for lifecycle transitions
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH01_LifecycleRejectsEmptyProjectId) {
    ProjectLifecycle pl(storage_);
    
    // Attempt to initialize with empty project ID
    auto status = pl.initProject("", "actor");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("project_id"), std::string::npos)
        << "Error should mention empty project_id validation";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-02: Empty actor validation for audit trail
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH02_LifecycleRejectsEmptyActor) {
    ProjectLifecycle pl(storage_);
    
    // Initialize valid project
    auto init_status = pl.initProject("test-proj", "user1");
    ASSERT_TRUE(init_status.ok);
    
    // Attempt transition with empty actor (no audit trail)
    auto trans_status = pl.activate("test-proj", "");
    EXPECT_FALSE(trans_status.ok);
    EXPECT_NE(trans_status.message.find("actor"), std::string::npos)
        << "Error should mention empty actor validation";
}

TEST_F(ProjectsPhase4Test, PRH02A_LifecycleRejectsEmptyInitializationActor) {
    ProjectLifecycle pl(storage_);

    const auto status = pl.initProject("empty-actor-proj", "");

    EXPECT_FALSE(status.ok);
    EXPECT_FALSE(pl.getState("empty-actor-proj").has_value());
    EXPECT_TRUE(pl.getAuditTrail("empty-actor-proj").empty());
}

TEST_F(ProjectsPhase4Test, PRH02B_LifecycleRejectsNullStorage) {
    EXPECT_THROW(ProjectLifecycle(nullptr), std::invalid_argument);
}

TEST_F(ProjectsPhase4Test, PRH02C_LifecycleCommitFailureLeavesStateAndAuditUnchanged) {
    ProjectLifecycle pl(storage_);
    ASSERT_TRUE(pl.initProject("failed-transition-proj", "owner").ok);

    storage_->close();
    const auto status = pl.activate("failed-transition-proj", "operator");
    EXPECT_FALSE(status.ok);
    ASSERT_TRUE(storage_->open());

    ASSERT_EQ(pl.getState("failed-transition-proj"),
              std::optional<ProjectState>(ProjectState::CREATED));
    const auto audit = pl.getAuditTrailChecked("failed-transition-proj");
    EXPECT_TRUE(audit.isComplete()) << audit.message;
    ASSERT_EQ(audit.entries.size(), 1u);
    EXPECT_EQ(audit.entries.front().to_state, ProjectState::CREATED);
}

TEST_F(ProjectsPhase4Test, PRH02D_LifecycleAuditReadReportsMalformedEntries) {
    ProjectLifecycle pl(storage_);
    ASSERT_TRUE(pl.initProject("corrupt-audit-proj", "owner").ok);
    ASSERT_TRUE(storage_->put(
        "lifecycle_log:corrupt-audit-proj:9999999999999999999",
        R"({"project_id":"corrupt-audit-proj","to_state":"active"})"));

    const auto audit = pl.getAuditTrailChecked("corrupt-audit-proj");

    EXPECT_EQ(audit.state, ProjectAuditTrailState::DEGRADED);
    EXPECT_TRUE(audit.isDegraded());
    EXPECT_EQ(audit.invalid_entries, 1u);
    ASSERT_EQ(audit.entries.size(), 1u);
    EXPECT_EQ(audit.entries.front().to_state, ProjectState::CREATED);
}

TEST_F(ProjectsPhase4Test, PRH02E_LifecycleAuditReadReportsUnavailableStorage) {
    ProjectLifecycle pl(storage_);
    ASSERT_TRUE(pl.initProject("unavailable-audit-proj", "owner").ok);

    storage_->close();
    const auto audit = pl.getAuditTrailChecked("unavailable-audit-proj");

    EXPECT_EQ(audit.state, ProjectAuditTrailState::UNAVAILABLE);
    EXPECT_TRUE(audit.isDegraded());
    EXPECT_FALSE(audit.isComplete());
}

TEST_F(ProjectsPhase4Test, PRH02F_LifecycleAuditReadRetainsHistoricalUnattributedEntry) {
    ProjectLifecycle pl(storage_);
    ASSERT_TRUE(pl.initProject("legacy-audit-proj", "owner").ok);
    ASSERT_TRUE(storage_->put(
        "lifecycle_log:legacy-audit-proj:9999999999999999999",
        R"({"project_id":"legacy-audit-proj","from_state":"active",)"
        R"("to_state":"archived","timestamp":1,"actor":"","reason":"legacy"})"));

    const auto audit = pl.getAuditTrailChecked("legacy-audit-proj");

    EXPECT_EQ(audit.state, ProjectAuditTrailState::DEGRADED);
    EXPECT_EQ(audit.unattributed_entries, 1u);
    ASSERT_EQ(audit.entries.size(), 2u);
    EXPECT_TRUE(std::any_of(
        audit.entries.begin(), audit.entries.end(),
        [](const auto& entry) { return entry.actor.empty(); }));
}

TEST_F(ProjectsPhase4Test, PRH02G_ConcurrentManagersAcceptOneTransition) {
    ProjectLifecycle first(storage_);
    ProjectLifecycle second(storage_);
    ASSERT_TRUE(first.initProject("racing-transition-proj", "owner").ok);
    ASSERT_TRUE(first.activate("racing-transition-proj", "operator").ok);

    std::atomic<bool> start = false;
    Status first_result(false);
    Status second_result(false);
    std::thread first_thread([&] {
        while (!start.load()) {}
        first_result = first.archive("racing-transition-proj", "first");
    });
    std::thread second_thread([&] {
        while (!start.load()) {}
        second_result = second.archive("racing-transition-proj", "second");
    });
    start = true;
    first_thread.join();
    second_thread.join();

    EXPECT_NE(first_result.ok, second_result.ok);
    EXPECT_EQ(first.getState("racing-transition-proj"),
              std::optional<ProjectState>(ProjectState::ARCHIVED));
    const auto audit = first.getAuditTrailChecked("racing-transition-proj");
    EXPECT_TRUE(audit.isComplete()) << audit.message;
    EXPECT_EQ(audit.entries.size(), 3u);
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-03: Snapshot checksum integrity validation
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH03_SnapshotIntegrityValidation) {
    ProjectVersioning pv(storage_);
    
    // Create valid snapshot
    auto result = pv.createSnapshot("proj-1", "test snapshot");
    ASSERT_TRUE(std::holds_alternative<SnapshotId>(result));
    const auto snap_id = std::get<SnapshotId>(result);
    
    // Verify snapshot passes integrity check
    bool is_intact = pv.verifySnapshot(snap_id);
    EXPECT_TRUE(is_intact) << "Newly created snapshot should pass integrity check";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-04: Snapshot restore fails on corrupted content
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH04_SnapshotRestoreDetectsCorruption) {
    ProjectVersioning pv(storage_);
    
    // Create snapshot with content
    auto create_result = pv.createSnapshot("proj-1", "snapshot");
    ASSERT_TRUE(std::holds_alternative<SnapshotId>(create_result));
    const auto snap_id = std::get<SnapshotId>(create_result);

    // Corrupt snapshot payload without updating metadata checksum.
    const std::string snap_uuid = snap_id.substr(5);
    const std::string data_key = "snap_data:" + snap_uuid;
    std::string original_payload = {};
    ASSERT_TRUE(storage_->get(data_key, original_payload));
    ASSERT_TRUE(storage_->put(data_key, original_payload + "corrupt"));

    bool is_intact = pv.verifySnapshot(snap_id);
    EXPECT_FALSE(is_intact) << "Corrupted snapshot must fail integrity check";

    auto restore_status = pv.restoreSnapshot(snap_id, "proj-restore");
    EXPECT_FALSE(restore_status.ok);
    EXPECT_NE(restore_status.message.find("checksum mismatch"), std::string::npos)
        << "Restore should reject corrupted snapshot content";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-05: Lock contention with detailed diagnostic messages
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH05_LockContentionDiagnostics) {
    CollaborationManager cm(storage_);
    
    // User A locks object
    auto lock_a = cm.lockObject("proj-1", "obj-1", "user-a");
    EXPECT_TRUE(lock_a.ok) << "First lock should succeed";
    
    // User B tries to lock same object
    auto lock_b = cm.lockObject("proj-1", "obj-1", "user-b");
    EXPECT_FALSE(lock_b.ok) << "Second lock should fail";
    
    // Verify error message includes both locker IDs for diagnostics
    EXPECT_NE(lock_b.message.find("user-a"), std::string::npos)
        << "Error should mention holder (user-a)";
    EXPECT_NE(lock_b.message.find("user-b"), std::string::npos)
        << "Error should mention requester (user-b)";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-06: Permission validation rejects empty user IDs
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH06_CollaborationRejectsEmptyUserId) {
    CollaborationManager cm(storage_);
    
    std::vector<User> users = {{""}, {"valid-user"}};  // Mixed valid and invalid
    auto status = cm.shareProject("proj-1", users, Permission::WRITE);
    
    // Should reject the batch due to empty user ID
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("user"), std::string::npos)
        << "Error should mention user validation";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-07: Unlock validation prevents wrong-locker removal
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH07_UnlockValidateLockerMatch) {
    CollaborationManager cm(storage_);
    
    // User A locks object
    auto lock = cm.lockObject("proj-1", "obj-1", "user-a");
    ASSERT_TRUE(lock.ok);
    
    // User B tries to unlock (should fail)
    auto wrong_unlock = cm.unlockObject("proj-1", "obj-1", "user-b");
    EXPECT_FALSE(wrong_unlock.ok) << "Wrong locker should not be able to unlock";
    
    // Error message should clarify the mismatch
    EXPECT_NE(wrong_unlock.message.find("locker"), std::string::npos)
        << "Error should mention locker mismatch";
    
    // User A can unlock (should succeed)
    auto correct_unlock = cm.unlockObject("proj-1", "obj-1", "user-a");
    EXPECT_TRUE(correct_unlock.ok) << "Correct locker should be able to unlock";
}

// ──────────────────────────────────────────────────────────────────────────────
// PRH-08: Fail-safe error message consistency across modules
// ──────────────────────────────────────────────────────────────────────────────
TEST_F(ProjectsPhase4Test, PRH08_ErrorMessageConsistency) {
    // Verify that error messages follow consistent format:
    // "<FunctionName>: <diagnostic detail>"
    
    ProjectLifecycle pl(storage_);
    ProjectVersioning pv(storage_);
    CollaborationManager cm(storage_);
    
    ASSERT_TRUE(pl.initProject("proj-1", "owner").ok);

    // Lifecycle transition validation should have function prefix
    auto lc_err = pl.activate("proj-1", "");
    EXPECT_NE(lc_err.message.find("applyTransition:"), std::string::npos)
        << "Lifecycle errors should include function name";
    
    // Version error message should have function prefix
    auto pv_err = pv.createSnapshot("", "desc");
    EXPECT_TRUE(std::holds_alternative<Status>(pv_err));
    if (std::holds_alternative<Status>(pv_err)) {
        const auto err = std::get<Status>(pv_err);
        EXPECT_NE(err.message.find("createSnapshot:"), std::string::npos)
            << "Versioning errors should include function name";
    }
    
    // Collaboration error message should have function prefix
    auto cm_err = cm.lockObject("", "obj", "locker");
    EXPECT_NE(cm_err.message.find("lockObject:"), std::string::npos)
        << "Collaboration errors should include function name";
}
