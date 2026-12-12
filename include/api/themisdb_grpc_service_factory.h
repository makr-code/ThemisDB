/**
 * @file themisdb_grpc_service_factory.h
 * @brief Factory for creating and configuring gRPC service instances.
 *
 * @details Provides factory methods to construct gRPC service implementations
 * with proper configuration, dependency injection, and lifecycle management.
 *
 * @version 0.0.12
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Status: Production Ready
 */


#pragma once

#include "api/themisdb_grpc_service.h"
#include <memory>
#include <string>

// Forward declarations
namespace themis {
class RocksDBWrapper;
class TransactionManager;
class IQueryEngine;
class IVectorIndex;
class AuthMiddleware;
class PolicyEngine;
} // namespace themis

namespace themis {
namespace api {

class ThemisDBGrpcServiceFactory {
public:
    ThemisDBGrpcServiceFactory() = default;

    /**
     * @brief With Db.
     * @param[in] db Input parameter.
     * @return Return value.
     * @details Calls: std::move().
     */
    ThemisDBGrpcServiceFactory& withDb(
        std::shared_ptr<RocksDBWrapper> db) {
        db_ = std::move(db);
        return *this;
    }

    /**
     * @brief With Txn Mgr.
     * @param[in] txn_mgr Input parameter.
     * @return Return value.
     * @details Calls: std::move().
     */
    ThemisDBGrpcServiceFactory& withTxnMgr(
        std::shared_ptr<TransactionManager> txn_mgr) {
        txn_mgr_ = std::move(txn_mgr);
        return *this;
    }

    /**
     * @brief With Query Engine.
     * @param[in] engine Input parameter.
     * @return Return value.
     * @details Calls: std::move().
     */
    ThemisDBGrpcServiceFactory& withQueryEngine(
        std::shared_ptr<themis::IQueryEngine> engine) {
        aql_engine_ = std::move(engine);
        return *this;
    }

    /**
     * @brief With Vector Index.
     * @param[in] index Input parameter.
     * @return Return value.
     * @details Calls: std::move().
     */
    ThemisDBGrpcServiceFactory& withVectorIndex(
        std::shared_ptr<themis::IVectorIndex> index) {
        vector_index_ = std::move(index);
        return *this;
    }

    /**
     * @brief Set the shared authentication provider used by RPC handlers.
     * @param auth Host-owned authentication middleware; may be empty to fail closed.
     * @return This factory for fluent construction.
     */
    ThemisDBGrpcServiceFactory& withAuthMiddleware(
        std::shared_ptr<AuthMiddleware> auth) {
        auth_ = std::move(auth);
        return *this;
    }

    /**
     * @brief Set the exact collection policy engine.
     * @param policy_engine Borrowed policy provider; it must outlive the built service.
     * @return This factory for fluent construction.
     */
    ThemisDBGrpcServiceFactory& withPolicyEngine(
        themis::PolicyEngine* policy_engine) {
        policy_engine_ = policy_engine;
        return *this;
    }

    /**
     * @brief Set the server-owned tenant identity used for collection authorization.
     * @param tenant_id Configured tenant identifier; empty values cause search to fail closed.
     * @return This factory for fluent construction.
     */
    ThemisDBGrpcServiceFactory& withEntityTenantId(std::string tenant_id) {
        entity_tenant_id_ = std::move(tenant_id);
        return *this;
    }

    /**
     * @brief Register the host-owned, collection-scoped vector resolver.
     * @param resolver Resolves only exact verified tenant/collection pairs.
     * @return This factory for fluent construction.
     * @note Missing mappings remain unavailable; the global vector index is
     *       never used as a fallback for scoped RPC searches.
     */
    ThemisDBGrpcServiceFactory& withScopedVectorIndexResolver(
        ScopedVectorIndexResolver resolver) {
        scoped_vector_index_resolver_ = std::move(resolver);
        return *this;
    }

    std::unique_ptr<ThemisDBGrpcService> build() const {
        return std::make_unique<ThemisDBGrpcService>(
            db_,
            txn_mgr_,
            aql_engine_,
            vector_index_,
            auth_,
            policy_engine_,
            entity_tenant_id_,
            scoped_vector_index_resolver_
        );
    }

private:
    std::shared_ptr<RocksDBWrapper>         db_;
    std::shared_ptr<TransactionManager>     txn_mgr_;
    std::shared_ptr<themis::IQueryEngine>   aql_engine_;
    std::shared_ptr<themis::IVectorIndex>   vector_index_;
    std::shared_ptr<AuthMiddleware>         auth_;
    themis::PolicyEngine*                   policy_engine_{nullptr};
    std::string                             entity_tenant_id_;
    ScopedVectorIndexResolver              scoped_vector_index_resolver_;
};

} // namespace api
} // namespace themis
