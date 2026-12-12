#pragma once

#include "sharding/raft_shard_manager.h"
#include "sharding/shard_rpc_client.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

namespace themis::llm::lora {

/**
 * @brief Reconciles one owner-domain projection into a consumer Raft group.
 *
 * The follower reads owner metadata only; it never sends a network follow
 * command. The pinned federation must authorize the configured owner and
 * consumer for the exact tenant/domain/base-model tuple. After verification,
 * it creates a strict follow payload and proposes it through the consumer
 * group's local Raft leader.
 */
class DomainFollower final {
public:
    struct Config {
        std::string owner_shard_id;
        std::string consumer_shard_id;
        std::string consumer_node_id;
        std::string tenant_id;
        std::string domain;
        std::string base_model_sha256;
        std::uint64_t owner_epoch = 1;
        std::uint32_t read_timeout_ms = 5000;
        std::chrono::milliseconds proposal_timeout =
            std::chrono::milliseconds{5000};
        /**
         * @brief Fetches and verifies all referenced blobs and installs local retention.
         * @note Required. Runs before the consumer Raft follow proposal; false
         *       or an exception prevents that proposal.
         */
        std::function<bool(const std::string& shard_id,
                           const nlohmann::json& manifest,
                           const std::string& request_id,
                           uint64_t owner_version,
                           themis::sharding::ShardRPCClient& owner_client)>
            blob_retention_handler;
        /**
         * @brief Activates the verified adapter after consumer follow apply.
         * @note Required. A failure is reported without claiming successful
         *       reconciliation; a retry may re-apply the idempotent follow.
         */
        std::function<bool(const std::string& shard_id,
                           const nlohmann::json& manifest,
                           const std::string& request_id,
                           uint64_t owner_version)>
            runtime_activation_handler;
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

    DomainFollower(
        Config config,
        std::shared_ptr<themisdb::sharding::RaftShardManager> manager,
        std::shared_ptr<themis::sharding::StaticFederationConfig> federation);

    /**
     * @brief Read and reconcile one owner projection.
     * @param client Authenticated client bound to the owner endpoint.
     * @return Local consumer commit/apply proof and successful runtime
     *         activation, or an explicit failure. Blob fetch/verification and
     *         retention complete before any consumer follow is proposed.
     * @throws std::invalid_argument or std::runtime_error only for malformed
     *         transport/state input. Normal rejection is returned in Result.
     */
    [[nodiscard]] Result reconcile(
        themis::sharding::ShardRPCClient& client);

private:
    Config config_;
    std::shared_ptr<themisdb::sharding::RaftShardManager> manager_;
    std::shared_ptr<themis::sharding::StaticFederationConfig> federation_;
};

}  // namespace themis::llm::lora
