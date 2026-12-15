#pragma once

#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/shard_rpc_client.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

namespace themis::llm::lora {

/**
 * @brief Reconciles an owner's durable adapter projection into a consumer Raft group.
 *
 * The pinned federation must authorize the exact tenant/domain/base-model
 * owner/consumer tuple. Referenced CAS blobs are verified and retained before
 * proposing a strict follow command; runtime activation happens only after
 * the consumer apply proof succeeds.
 */
class DomainFollower final {
public:
    struct Config {
        std::string owner_shard_id;
        std::string owner_node_id;
        std::string consumer_shard_id;
        std::string consumer_node_id;
        std::string node_incarnation;
        std::string tenant_id;
        std::string domain;
        std::string adapter_id;
        std::string base_model_sha256;
        std::uint64_t owner_epoch = AdapterManifestStateMachine::kBootstrapOwnerEpoch;
        std::uint32_t read_timeout_ms = 5000;
        std::chrono::milliseconds proposal_timeout =
            std::chrono::milliseconds{5000};

        /**
         * @brief Fetch, verify and retain every manifest blob locally.
         * @return True only after all referenced blobs are durable and retained.
         * @note Runs before the consumer follow proposal.
         */
        std::function<bool(
            const std::string& shard_id,
            const nlohmann::json& manifest,
            const std::string& request_id,
            std::uint64_t owner_version,
            themis::sharding::ShardRPCClient& owner_client)>
            blob_retention_handler;

        /**
         * @brief Activate a locally retained serving artifact.
         * @return True only when the matching runtime registration succeeds.
         * @note Runs only after consumer Raft commit/apply is proven.
         */
        std::function<bool(
            const std::string& shard_id,
            const nlohmann::json& manifest,
            const std::string& request_id,
            std::uint64_t owner_version)>
            runtime_activation_handler;

        /**
         * @brief Admit the staged runtime adapter after Raft reports ACTIVE.
         */
        std::function<bool(
            const std::string& shard_id,
            const nlohmann::json& manifest,
            const std::string& request_id,
            std::uint64_t owner_version)>
            runtime_commit_handler;

        /** @brief Roll back a staged but not ACTIVE runtime adapter. */
        std::function<bool(
            const std::string& shard_id,
            const std::string& adapter_id)>
            runtime_rollback_handler;
    };

    struct Result {
        bool reconciled = false;
        std::uint64_t owner_version = 0;
        std::uint64_t owner_committed_index = 0;
        std::uint64_t consumer_raft_index = 0;
        std::uint64_t consumer_raft_term = 0;
        std::string request_id;
        std::string error;
    };

    /**
     * @brief Construct a fail-closed follower for one pinned domain.
     * @param config Complete owner/consumer identity and required callbacks.
     * @param manager Consumer shard's local Raft manager.
     * @param federation Immutable bootstrap federation authorizing the domain.
     * @throws std::invalid_argument if identity, dependencies or callbacks are incomplete.
     */
    DomainFollower(
        Config config,
        std::shared_ptr<themisdb::sharding::RaftShardManager> manager,
        std::shared_ptr<themis::sharding::StaticFederationConfig> federation);

    /**
     * @brief Reconcile one authenticated owner projection.
     * @param client Client bound to the configured owner endpoint.
     * @return Commit/apply and runtime activation evidence, or an explicit failure.
     * @note Blob retention completes before proposing into the consumer group.
     */
    [[nodiscard]] Result reconcile(
        themis::sharding::ShardRPCClient& client);

private:
    Config config_;
    std::shared_ptr<themisdb::sharding::RaftShardManager> manager_;
    std::shared_ptr<themis::sharding::StaticFederationConfig> federation_;
};

}  // namespace themis::llm::lora
