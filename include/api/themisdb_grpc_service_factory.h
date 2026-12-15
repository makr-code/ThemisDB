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

// Forward declarations
namespace themis {
class RocksDBWrapper;
class TransactionManager;
class IQueryEngine;
class IVectorIndex;
class AuthMiddleware;
class PolicyEngine;
namespace server {
class ScopedVectorReaderResolver;
}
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
     * @brief With exact scoped vector reader resolver.
     * @param[in] resolver Input parameter.
     * @return Return value.
     * @details Calls: std::move().
     */
    ThemisDBGrpcServiceFactory& withScopedVectorReaderResolver(
        std::shared_ptr<themis::server::ScopedVectorReaderResolver> resolver) {
        vector_reader_ = std::move(resolver);
        return *this;
    }

    /**
     * @brief Configure the bearer-credential verifier.
     * @param auth Shared verifier retained by the produced service.
     * @return This factory for fluent chaining.
     * @note A null verifier leaves protected service methods fail-closed.
     */
    ThemisDBGrpcServiceFactory& withAuth(
        std::shared_ptr<AuthMiddleware> auth) {
        auth_ = std::move(auth);
        return *this;
    }

    /**
     * @brief Configure exact tenant/collection read policy authority.
     * @param policy_engine Borrowed engine that must outlive the service.
     * @return This factory for fluent chaining.
     */
    ThemisDBGrpcServiceFactory& withPolicyEngine(
        PolicyEngine* policy_engine) {
        policy_engine_ = policy_engine;
        return *this;
    }

    /**
     * @brief Configure the server-owned entity tenant.
     * @param entity_tenant_id Exact tenant identity; empty disables scoped reads.
     * @return This factory for fluent chaining.
     */
    ThemisDBGrpcServiceFactory& withEntityTenantId(
        std::string entity_tenant_id) {
        entity_tenant_id_ = std::move(entity_tenant_id);
        return *this;
    }

    std::unique_ptr<ThemisDBGrpcService> build() const {
        return std::make_unique<ThemisDBGrpcService>(
            db_,
            txn_mgr_,
            aql_engine_,
            vector_reader_,
            auth_,
            policy_engine_,
            entity_tenant_id_
        );
    }

private:
    std::shared_ptr<RocksDBWrapper>         db_;
    std::shared_ptr<TransactionManager>     txn_mgr_;
    std::shared_ptr<themis::IQueryEngine>   aql_engine_;
    std::shared_ptr<themis::server::ScopedVectorReaderResolver> vector_reader_;
    std::shared_ptr<AuthMiddleware>         auth_;
    PolicyEngine*                            policy_engine_ = nullptr;
    std::string                             entity_tenant_id_;
};

} // namespace api
} // namespace themis
