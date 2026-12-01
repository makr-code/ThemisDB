// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file test_scheduler_coordination_failures.cpp
 * @brief Production-path coordination failure and recovery tests.
 */

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "scheduler/distributed_task_coordinator.h"
#include "scheduler/scheduler_api_contract.h"
#include "sharding/distributed_coordinator.h"
#include "sharding/gossip_config_manager.h"
#include "sharding/shard_topology.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

using namespace themis;
using namespace themis::sharding;
using namespace std::chrono_literals;

class SchedulerCoordinationFailureTest : public ::testing::Test {
protected:
    void SetUp() override {
#ifdef _WIN32
        GTEST_SKIP() << "Distributed coordinator fixture is not supported on Windows CI.";
#endif
        TaskScheduler::RequestContext context;
        context.user_id = "scheduler-coordination-failure-test";
        context.granted_permissions = {
            "task:register", "task:unregister", "task:update", "task:execute",
            "task:register_function"};
        context.authorization_justification =
            "deterministic coordination failure test";
        TaskScheduler::setRequestContext(context);

        const auto suffix = std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count();
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("themis_scheduler_coordination_" + std::to_string(suffix)))
                       .string();

        RocksDBWrapper::Config db_config;
        db_config.db_path = db_path_ + "/db";
        db_config.enable_blobdb = false;
        storage_ = std::make_unique<RocksDBWrapper>(db_config);
        ASSERT_TRUE(storage_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*storage_);
        engine_ = std::make_unique<QueryEngine>(*storage_, *index_);

        TaskScheduler::Config scheduler_config;
        scheduler_config.max_concurrent_tasks = 2;
        scheduler_config.check_interval = 5ms;
        scheduler_config.enable_audit_logging = false;
        scheduler_config.enable_anomaly_detection = false;
        scheduler_ = std::make_unique<TaskScheduler>(engine_.get(), scheduler_config);

        topology_ = std::make_shared<ShardTopology>();
        ShardInfo shard;
        shard.shard_id = "node-1";
        shard.primary_endpoint = "localhost:50001";
        shard.is_healthy = true;
        topology_->addShard(shard);

        GossipConfigManagerConfig gossip_config;
        gossip_config.local_shard_id = shard.shard_id;
        gossip_config.local_endpoint = shard.primary_endpoint;
        gossip_config.enabled = false;
        gossip_ = std::make_shared<GossipConfigManager>(gossip_config, topology_);

        DistributedCoordinator::Config coordinator_config;
        coordinator_config.enable_automatic_failover = false;
        coordinator_config.election_timeout_ms = 60000;
        coordinator_ = std::make_unique<DistributedCoordinator>(
            shard.shard_id, topology_, gossip_, coordinator_config);
        coordinator_->start();

        DistributedTaskCoordinator::Config task_coordinator_config;
        task_coordinator_config.heartbeat_check_interval = 5ms;
        task_coordinator_config.auto_manage_scheduler = true;
        task_coordinator_ = std::make_unique<DistributedTaskCoordinator>(
            scheduler_.get(), coordinator_.get(), task_coordinator_config);
    }

    void TearDown() override {
        if (task_coordinator_) {
            task_coordinator_->stop();
        }
        coordinator_.reset();
        scheduler_.reset();
        engine_.reset();
        index_.reset();
        if (storage_) {
            storage_->close();
        }
        storage_.reset();
        std::filesystem::remove_all(db_path_);
        TaskScheduler::clearRequestContext();
    }

    std::string registerCountingTask() {
        scheduler_->registerFunction("coordination_task_fn", [&](const nlohmann::json&) {
            ++calls_;
            return nlohmann::json{{"ok", true}};
        });
        ScheduledTask task;
        task.name = "coordination_task";
        task.type = ScheduledTask::TaskType::FUNCTION;
        task.function_name = "coordination_task_fn";
        task.trigger_type = ScheduledTask::TriggerType::MANUAL;
        return scheduler_->registerTask(task);
    }

    std::string db_path_;
    std::atomic<int> calls_{0};
    std::unique_ptr<RocksDBWrapper> storage_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::unique_ptr<QueryEngine> engine_;
    std::unique_ptr<TaskScheduler> scheduler_;
    std::shared_ptr<ShardTopology> topology_;
    std::shared_ptr<GossipConfigManager> gossip_;
    std::unique_ptr<DistributedCoordinator> coordinator_;
    std::unique_ptr<DistributedTaskCoordinator> task_coordinator_;
};

TEST_F(SchedulerCoordinationFailureTest, DispatchFailsClosedBeforeLeadership) {
    const auto task_id = registerCountingTask();
    task_coordinator_->start();

    const auto result = scheduler_->executeTaskNow(task_id);
    EXPECT_TRUE(result.contains("error"));
    EXPECT_EQ(result.value("code", 0),
              static_cast<int>(SchedulerError::kCoordinationError));
    EXPECT_EQ(calls_.load(), 0);
}

TEST_F(SchedulerCoordinationFailureTest, LeadershipLossClosesGateAndStopsDispatch) {
    const auto task_id = registerCountingTask();
    task_coordinator_->start();
    coordinator_->becomeLeader();
    ASSERT_TRUE(task_coordinator_->isSchedulerActive());

    task_coordinator_->onLeaderElected("node-2");
    EXPECT_FALSE(task_coordinator_->isSchedulerActive());
    const auto result = scheduler_->executeTaskNow(task_id);
    EXPECT_EQ(result.value("code", 0),
              static_cast<int>(SchedulerError::kCoordinationError));
    EXPECT_EQ(calls_.load(), 0);
}

TEST_F(SchedulerCoordinationFailureTest, LeadershipRecoveryReopensGateForNewDispatches) {
    const auto task_id = registerCountingTask();
    task_coordinator_->start();
    coordinator_->becomeLeader();
    ASSERT_TRUE(task_coordinator_->isSchedulerActive());
    task_coordinator_->onLeaderElected("node-2");
    ASSERT_FALSE(task_coordinator_->isSchedulerActive());

    task_coordinator_->onLeaderElected("node-1");
    ASSERT_TRUE(task_coordinator_->isSchedulerActive());
    const auto result = scheduler_->executeTaskNow(task_id);
    EXPECT_FALSE(result.contains("error")) << result.dump();
    EXPECT_EQ(calls_.load(), 1);
}
