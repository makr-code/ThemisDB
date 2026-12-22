/**
 * @file wal_grpc_service.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <memory>
#include <string>

namespace themis {
namespace sharding {
class WALApplier;
}

namespace server {

// Canonical gRPC WAL Apply service wrapper.
class WalGrpcService {
public:
    /**
     * @brief Creates the registered shard gRPC service.
     * @param wal_applier Applies source-aware WAL batches. A null applier
     *        causes ApplyWalBatch to fail closed with FAILED_PRECONDITION.
     * @note Direct entity mutation through ReplicateData is unavailable by
     *       design; replicas must enter through ApplyWalBatch.
     * @note This wrapper is compiled only when generated shard gRPC stubs are
     *       available.
     */
    explicit WalGrpcService(
        std::shared_ptr<sharding::WALApplier> wal_applier,
        std::string expected_replica_id = {},
        std::string authorization_header = {});
    ~WalGrpcService();

    /**
     * @brief Service.
     * @return Pointer to the result.
     */
    void* service();

private:
    // Generated shard gRPC types are the only service implementation.
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace server
} // namespace themis
