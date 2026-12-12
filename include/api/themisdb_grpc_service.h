/**
 * @file themisdb_grpc_service.h
 * @brief gRPC service implementation for ThemisDB database operations.
 *
 * @details Implements the generated gRPC service stub, translating protobuf
 * messages to/from internal data structures and delegating to core service logic.
 *
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Status: Production Ready
 */


#pragma once

#include <functional>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#ifdef THEMIS_HAS_PROMETHEUS
#include <prometheus/registry.h>
#endif

// Forward declarations of the internal components required by the service.
namespace themis {
class RocksDBWrapper;
class TransactionManager;
class AuthMiddleware;
class PolicyEngine;
} // namespace themis

// Interface forward declarations (always available without proto stubs)
namespace themis {
class IQueryEngine;
class IVectorIndex;
using IQueryEnginePtr = std::shared_ptr<IQueryEngine>;
} // namespace themis

namespace themis {
namespace api {

/**
 * @brief Resolves a server-owned vector provider for an authorized namespace.
 * @param tenant_id Verified tenant identity; never taken from caller metadata.
 * @param collection Collection already authorized for the verified principal.
 * @return The scoped provider, or an empty pointer when no namespace is registered.
 * @note Implementations must only return providers bound to the exact pair and
 *       must not fall back to a global/unscoped index. The service invokes this
 *       callback only after authentication and collection authorization.
 * @note The callback can be invoked concurrently by gRPC workers; it must be
 *       thread-safe, non-throwing, and return shared ownership of the provider.
 */
using ScopedVectorIndexResolver =
    std::function<std::shared_ptr<themis::IVectorIndex>(
        std::string_view tenant_id, std::string_view collection)>;

class ThemisDBGrpcService {
public:
    using ServiceFn = std::function<void*()>;

    /**
     * @brief Construct the built-in document adapter with shared authentication.
     * @param db Shared storage owner.
     * @param txn_mgr Shared transaction manager; required for mutations.
     * @param auth Shared application credential validator; null denies document calls.
     * @note Only provider-verified bearer credentials grant access; TLS peer
     *       certificates and client identity/tenant metadata never grant scopes.
     */
    ThemisDBGrpcService(
        std::shared_ptr<RocksDBWrapper>     db,
        std::shared_ptr<TransactionManager> txn_mgr,
        std::shared_ptr<AuthMiddleware> auth = {}
    );

    /**
     * @brief Construct the document and query adapter.
     * @param db Shared storage owner.
     * @param txn_mgr Shared transaction manager; required for mutations.
     * @param aql_engine Shared query engine, optionally absent.
     * @param vector_index Shared vector index, optionally absent.
     * @param auth Shared application validator; null denies document calls.
     * @param policy_engine Borrowed server-owned exact resource policy engine.
     * @param entity_tenant_id Server-configured tenant for the database.
     * @param scoped_vector_index_resolver Host-owned exact namespace resolver;
     *        absent mappings remain unavailable rather than falling back.
     * @note The policy engine must outlive the service. Missing policy/tenant
     *       configuration fails closed for query/search RPCs.
     */
    ThemisDBGrpcService(
        std::shared_ptr<RocksDBWrapper>          db,
        std::shared_ptr<TransactionManager>      txn_mgr,
        std::shared_ptr<themis::IQueryEngine>    aql_engine,
        std::shared_ptr<themis::IVectorIndex>    vector_index,
        std::shared_ptr<AuthMiddleware> auth = {},
        themis::PolicyEngine* policy_engine = nullptr,
        std::string entity_tenant_id = {},
        ScopedVectorIndexResolver scoped_vector_index_resolver = {}
    );

    ~ThemisDBGrpcService();

    /**
     * @brief Service.
     * @return Pointer to the result.
     */
    void* service();

    /**
     * @brief Set Service Fn.
     * @param[in] fn Input parameter.
     */
    static void setServiceFn(ServiceFn fn);

#ifdef THEMIS_HAS_PROMETHEUS
    /**
     * @brief Set Prometheus Registry.
     * @param[in] registry Input parameter.
     */
    void setPrometheusRegistry(std::shared_ptr<prometheus::Registry> registry);
#endif

private:
    std::shared_ptr<RocksDBWrapper>             db_;
    std::shared_ptr<TransactionManager>         txn_mgr_;
    std::shared_ptr<AuthMiddleware>             auth_;
    std::shared_ptr<themis::IQueryEngine>       aql_engine_;
    std::shared_ptr<themis::IVectorIndex>       vector_index_;
    ScopedVectorIndexResolver                  scoped_vector_index_resolver_;
    themis::PolicyEngine*                       policy_engine_ = nullptr; // borrowed
    std::string                                 entity_tenant_id_;

    void* service_ptr_ = nullptr;

    class Impl;
    std::unique_ptr<Impl> impl_;

    /**
     * @brief Build Impl.
     */
    void buildImpl();
};

} // namespace api
} // namespace themis
