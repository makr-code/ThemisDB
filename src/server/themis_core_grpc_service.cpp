/**
 * @file themis_core_grpc_service.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.1.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 96/100
 * @note Status: Production Ready — Wave 9 Block 1 wired (W9-1..W9-6)
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/themis_core_grpc_service.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include <stdexcept>
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/logger.h"
#include <atomic>
#include <charconv>
#include <chrono>
#include <exception>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <nlohmann/json.hpp>

// Conditionally compile the real service implementation when the protobuf
// stubs generated from proto/themis_core.proto are available on the include
// path.  This mirrors the pattern used by WalGrpcService / wal_grpc_service.cpp.
#if __has_include("themis_core.grpc.pb.h")
#  include <grpcpp/grpcpp.h>
#  include "themis_core.grpc.pb.h"
#  include "themis_core.pb.h"
#  define THEMIS_HAS_CORE_GRPC 1
#else
#  define THEMIS_HAS_CORE_GRPC 0
#endif

namespace themis {
namespace core {

namespace {
std::mutex g_core_grpc_instance_mutex;
ThemisCoreServiceImpl::ServiceInstanceFn g_core_grpc_instance_fn;

/**
 * @brief Storage Key.
 * @param[in] collection Input parameter.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Implements storageKey without additional internal calls.
 */
inline std::string storageKey(const std::string& collection, const std::string& key) {
    return collection + ":" + key;
}

#if THEMIS_HAS_CORE_GRPC
std::optional<TransactionManager::TransactionId> parseTransactionId(const std::string& value) {
    TransactionManager::TransactionId id{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), id);
    if (value.empty() || result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
        return std::nullopt;
    }
    return id;
}

bool grpcRequestIsCancelled(const void* state) noexcept {
    const auto* context = static_cast<const grpc::ServerContext*>(state);
    if (!context) {
        return false;
    }
    const auto deadline = context->deadline();
    return (deadline == std::chrono::system_clock::time_point::max() ||
            std::chrono::system_clock::now() < deadline) &&
           context->IsCancelled();
}

query::RequestContext makeRequestContext(const grpc::ServerContext* context) {
    using RequestContext = query::RequestContext;
    if (!context) {
        return {};
    }

    std::optional<RequestContext::TimePoint> deadline;
    const auto grpc_deadline = context->deadline();
    if (grpc_deadline != std::chrono::system_clock::time_point::max()) {
        const auto system_now = std::chrono::system_clock::now();
        const auto remaining = grpc_deadline > system_now
            ? grpc_deadline - system_now
            : std::chrono::system_clock::duration::zero();
        const auto steady_now = RequestContext::Clock::now();
        const auto steady_remaining =
            std::chrono::duration_cast<RequestContext::Clock::duration>(remaining);
        const auto maximum_remaining =
            RequestContext::TimePoint::max() - steady_now;
        deadline = steady_remaining >= maximum_remaining
            ? RequestContext::TimePoint::max()
            : steady_now + steady_remaining;
    }

    // The borrowed ServerContext remains alive throughout this synchronous RPC.
    return RequestContext(nullptr, deadline, &grpcRequestIsCancelled, context);
}

grpc::Status aqlStopStatus(query::StopReason reason) {
    return reason == query::StopReason::Cancelled
        ? grpc::Status(grpc::StatusCode::CANCELLED, "AQL query cancelled")
        : grpc::Status(grpc::StatusCode::DEADLINE_EXCEEDED,
                       "AQL query deadline exceeded");
}

grpc::Status stopAql(query::StopReason reason, AQLResponse* response) {
    response->set_success(false);
    response->clear_results();
    auto* error = response->mutable_error();
    error->set_code(reason == query::StopReason::Cancelled ? 499 : 408);
    error->set_message(reason == query::StopReason::Cancelled
                           ? "AQL query cancelled"
                           : "AQL query deadline exceeded");
    return aqlStopStatus(reason);
}
#endif
} // namespace

class ThemisCoreServiceImpl::Impl {
public:
#if THEMIS_HAS_CORE_GRPC

    Impl(std::shared_ptr<RocksDBWrapper>     db,
         std::shared_ptr<TransactionManager> txn_mgr,
         std::shared_ptr<AQLEngine>          aql_engine,
         ThemisCoreServiceImpl::HostConfig   host)
        : service_(std::move(db), std::move(txn_mgr), std::move(aql_engine),
                   std::move(host)) {}

    /**
     * @brief Get.
     * @return Pointer to the result.
     * @details Implements get without additional internal calls.
     */
    themis::core::ThemisCoreService::Service* get() { return &service_; }

private:
    // ─────────────────────────────────────────────────────────────────────────
    // ServiceImpl — concrete gRPC handler
    // ─────────────────────────────────────────────────────────────────────────
    class ServiceImpl final : public themis::core::ThemisCoreService::Service {
    public:
        ServiceImpl(std::shared_ptr<RocksDBWrapper>     db,
                    std::shared_ptr<TransactionManager> txn_mgr,
                    std::shared_ptr<AQLEngine>          aql_engine,
                    ThemisCoreServiceImpl::HostConfig   host)
            : db_(std::move(db))
            , txn_mgr_(std::move(txn_mgr))
            , aql_engine_(std::move(aql_engine))
            , auth_(std::move(host.auth))
            , policy_engine_(host.policy_engine)
            , entity_tenant_id_(std::move(host.entity_tenant_id))
            , start_time_(std::chrono::steady_clock::now()) {}

        // ── Health / Status ──────────────────────────────────────────────────

        grpc::Status HealthCheck(
            grpc::ServerContext*      /*ctx*/,
            const HealthCheckRequest* req,
            HealthCheckResponse*      resp
        ) override {
            resp->set_status(HealthCheckResponse::HEALTHY);
            resp->set_message("ThemisDB core gRPC service is running");
            auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - start_time_).count();
            resp->set_uptime_seconds(uptime);
            if (req->include_details()) {
                (*resp->mutable_details())["storage"] = db_        ? "ok" : "unavailable";
                (*resp->mutable_details())["txn_mgr"] = txn_mgr_   ? "ok" : "unavailable";
                (*resp->mutable_details())["aql"]     = aql_engine_ ? "ok" : "unavailable";
            }
            return grpc::Status::OK;
        }

        grpc::Status GetStatus(
            grpc::ServerContext*  /*ctx*/,
            const StatusRequest*  req,
            StatusResponse*       resp
        ) override {
            resp->set_version("1.0.0");
            auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - start_time_).count();
            resp->set_uptime_seconds(uptime);

            auto* ver = resp->mutable_api_version();
            ver->set_major(1); ver->set_minor(4); ver->set_patch(1);

            if (req->include_stats()) {
                auto* stats = resp->mutable_stats();
                // Basic stats — storage driver provides estimated counts.
                stats->set_total_collections(0);
                stats->set_total_documents(0);
                stats->set_storage_size_mb(0.0);
                stats->set_memory_usage_mb(0.0);
            }
            return grpc::Status::OK;
        }

        struct TransactionBinding {
            std::string principal;
            std::string credential_id;
        };

        grpc::Status authenticate(
            const grpc::ServerContext* context,
            AuthMiddleware::VerifiedIdentity& identity,
            std::string_view scope) const {
            if (!context || !auth_) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Core gRPC transport authentication is not configured"};
            }
            const auto range =
                context->client_metadata().equal_range("authorization");
            if (std::distance(range.first, range.second) != 1) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "Exactly one bearer credential is required"};
            }
            const auto& credential = range.first->second;
            const auto token = AuthMiddleware::extractBearerToken(
                std::string_view(credential.data(), credential.size()));
            if (!token) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "Invalid bearer credential"};
            }
            try {
                identity = auth_->authenticateCredential("bearer", *token);
                const auto decision = auth_->authorize(*token, scope);
                if (!identity.valid || identity.subject.empty() ||
                    !decision.authorized ||
                    decision.user_id != identity.subject ||
                    decision.tenant_id != identity.tenant_id) {
                    return {
                        decision.failure ==
                                AuthMiddleware::AuthResult::Failure::ValidatorUnavailable
                            ? grpc::StatusCode::UNAVAILABLE
                            : grpc::StatusCode::UNAUTHENTICATED,
                        "Core gRPC application authorization denied"};
                }
            } catch (const std::exception&) {
                return {grpc::StatusCode::UNAVAILABLE,
                        "Core gRPC credential validator unavailable"};
            }
            if (entity_tenant_id_.empty() ||
                identity.tenant_id != entity_tenant_id_) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "Credential tenant does not match the configured database tenant"};
            }
            return grpc::Status::OK;
        }

        grpc::Status authorizeCollection(
            const AuthMiddleware::VerifiedIdentity& identity,
            std::string_view collection,
            std::string_view action) const {
            if (!policy_engine_) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Core gRPC tenant collection policy is not configured"};
            }
            const auto decision = policy_engine_->authorizeTenantCollection(
                identity.subject, identity.tenant_id, collection, action);
            if (!decision.allowed || !decision.grant ||
                decision.grant->tenant_id != entity_tenant_id_ ||
                decision.grant->principal != identity.subject ||
                decision.grant->collection != collection ||
                decision.grant->action != action) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "Exact tenant collection grant denied"};
            }
            return grpc::Status::OK;
        }

        grpc::Status resolveTransaction(
            const std::string& encoded_id,
            const AuthMiddleware::VerifiedIdentity& identity,
            std::shared_ptr<TransactionManager::Transaction>& transaction,
            TransactionManager::TransactionId& transaction_id) const {
            if (encoded_id.empty()) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "transaction_id is required for Core CRUD and batch operations"};
            }
            const auto parsed = parseTransactionId(encoded_id);
            if (!parsed || *parsed == 0) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "invalid transaction_id"};
            }
            transaction_id = *parsed;
            if (!txn_mgr_) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "transaction manager not available"};
            }
            const auto state = txn_mgr_->getSessionState(transaction_id);
            if (state == TransactionManager::SessionState::Completed) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "transaction_id refers to a finished transaction"};
            }
            if (state == TransactionManager::SessionState::Unknown) {
                return {grpc::StatusCode::NOT_FOUND,
                        "transaction_id is unknown"};
            }
            transaction = txn_mgr_->getTransaction(transaction_id);
            if (!transaction || transaction->isFinished() ||
                transaction->getTenantId() != identity.tenant_id) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "transaction is not active for the authenticated tenant"};
            }
            std::lock_guard<std::mutex> lock(binding_mutex_);
            const auto binding = transaction_bindings_.find(transaction_id);
            if (binding == transaction_bindings_.end() ||
                binding->second.principal != identity.subject ||
                binding->second.credential_id != identity.credential_id) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "transaction is not owned by the authenticated principal"};
            }
            return grpc::Status::OK;
        }

        static grpc::Status transactionError(
            const TransactionManager::Status& status,
            grpc::StatusCode fallback =
                grpc::StatusCode::FAILED_PRECONDITION) {
            return {fallback, status.message};
        }

        grpc::Status stageOutboxPut(
            const std::shared_ptr<TransactionManager::Transaction>& transaction,
            std::string_view collection,
            std::string_view key,
            const std::string& entity_json,
            bool update,
            std::uint64_t batch_index,
            std::uint64_t batch_size) {
            nlohmann::json payload{
                {"representation", "entity-v1"},
                {"collection", std::string(collection)},
                {"primary_key", std::string(key)},
                {"entity", nlohmann::json::parse(entity_json)},
                {"batch_id", std::to_string(transaction->getId())},
                {"batch_index", batch_index},
                {"batch_size", batch_size},
            };
            TransactionManager::TransactionId operation_id = 0;
            const auto status = transaction->stageEntityWALOutbox(
                update ? "UPDATE" : "INSERT", payload.dump(), operation_id);
            if (!status.ok) {
                (void)transaction->rollbackOutcome();
                return transactionError(
                    status, grpc::StatusCode::INTERNAL);
            }
            return grpc::Status::OK;
        }

        grpc::Status stageOutboxDelete(
            const std::shared_ptr<TransactionManager::Transaction>& transaction,
            std::string_view collection,
            std::string_view key,
            std::uint64_t batch_index,
            std::uint64_t batch_size) {
            nlohmann::json payload{
                {"representation", "entity-v1"},
                {"collection", std::string(collection)},
                {"primary_key", std::string(key)},
                {"batch_id", std::to_string(transaction->getId())},
                {"batch_index", batch_index},
                {"batch_size", batch_size},
            };
            TransactionManager::TransactionId operation_id = 0;
            const auto status = transaction->stageEntityWALOutbox(
                "DELETE", payload.dump(), operation_id);
            if (!status.ok) {
                (void)transaction->rollbackOutcome();
                return transactionError(
                    status, grpc::StatusCode::INTERNAL);
            }
            return grpc::Status::OK;
        }

        // ── CRUD ─────────────────────────────────────────────────────────────

        grpc::Status Create(
            grpc::ServerContext*  ctx,
            const CreateRequest*  req,
            CreateResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("collection and key are required");
                return grpc::Status::OK;
            }
            status = authorizeCollection(identity, req->collection(), "write");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            try {
                auto existing =
                    transaction->readEntityJsonChecked(req->collection(), req->key());
                if (!existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            existing.error().message()};
                }
                if (*existing) {
                    return {grpc::StatusCode::ALREADY_EXISTS,
                            "document already exists"};
                }
                auto entity = BaseEntity::fromJson(
                    req->key(), std::string(req->data().begin(), req->data().end()));
                entity.setField("tenant_id", identity.tenant_id);
                const auto staged = transaction->putEntity(
                    req->collection(), entity,
                    {identity.tenant_id, identity.subject,
                     std::to_string(transaction_id), 0, 1});
                if (!staged.ok) {
                    (void)transaction->rollbackOutcome();
                    return transactionError(staged);
                }
                status = stageOutboxPut(
                    transaction, req->collection(), req->key(),
                    entity.toJson(), false, 0, 1);
                if (!status.ok()) return status;
            } catch (const std::exception& ex) {
                (void)transaction->rollbackOutcome();
                return {grpc::StatusCode::INVALID_ARGUMENT, ex.what()};
            }
            resp->set_success(true);
            resp->set_key(req->key());
            resp->set_timestamp(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
            return grpc::Status::OK;
        }

        grpc::Status Read(
            grpc::ServerContext* ctx,
            const ReadRequest*   req,
            ReadResponse*        resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:read");
            if (!status.ok()) return status;
            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("collection and key are required");
                return grpc::Status::OK;
            }
            status = authorizeCollection(identity, req->collection(), "read");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            auto value =
                transaction->readEntityJsonChecked(req->collection(), req->key());
            if (!value) {
                (void)transaction->rollbackOutcome();
                return {grpc::StatusCode::INTERNAL, value.error().message()};
            }
            if (!*value) {
                resp->set_success(false);
                resp->mutable_error()->set_code(404);
                resp->mutable_error()->set_message("document not found");
                return grpc::Status::OK;
            }
            resp->set_success(true);
            auto* doc = resp->mutable_document();
            doc->set_collection(req->collection());
            doc->set_key(req->key());
            doc->set_data((*value)->data(), (*value)->size());
            return grpc::Status::OK;
        }

        grpc::Status Update(
            grpc::ServerContext*  ctx,
            const UpdateRequest*  req,
            UpdateResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("collection and key are required");
                return grpc::Status::OK;
            }
            status = authorizeCollection(identity, req->collection(), "write");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            if (!req->create_if_missing()) {
                auto existing =
                    transaction->readEntityJsonChecked(
                        req->collection(), req->key());
                if (!existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            existing.error().message()};
                }
                if (!*existing) {
                    resp->set_success(false);
                    resp->mutable_error()->set_code(404);
                    resp->mutable_error()->set_message("document not found");
                    return grpc::Status::OK;
                }
            }
            try {
                auto entity = BaseEntity::fromJson(
                    req->key(), std::string(req->data().begin(), req->data().end()));
                entity.setField("tenant_id", identity.tenant_id);
                auto before =
                    transaction->readEntityJsonChecked(
                        req->collection(), req->key());
                if (!before) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            before.error().message()};
                }
                const auto staged = transaction->putEntity(
                    req->collection(), entity,
                    {identity.tenant_id, identity.subject,
                     std::to_string(transaction_id), 0, 1});
                if (!staged.ok) {
                    (void)transaction->rollbackOutcome();
                    return transactionError(staged);
                }
                status = stageOutboxPut(
                    transaction, req->collection(), req->key(),
                    entity.toJson(), before.value().has_value(), 0, 1);
                if (!status.ok()) return status;
            } catch (const std::exception& ex) {
                (void)transaction->rollbackOutcome();
                return {grpc::StatusCode::INVALID_ARGUMENT, ex.what()};
            }
            resp->set_success(true);
            resp->set_key(req->key());
            resp->set_timestamp(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
            return grpc::Status::OK;
        }

        grpc::Status Delete(
            grpc::ServerContext*  ctx,
            const DeleteRequest*  req,
            DeleteResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("collection and key are required");
                return grpc::Status::OK;
            }
            status = authorizeCollection(identity, req->collection(), "delete");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            auto existing =
                transaction->readEntityJsonChecked(req->collection(), req->key());
            if (!existing) {
                (void)transaction->rollbackOutcome();
                return {grpc::StatusCode::INTERNAL, existing.error().message()};
            }
            if (!*existing) {
                resp->set_success(false);
                resp->mutable_error()->set_code(404);
                resp->mutable_error()->set_message("document not found");
                return grpc::Status::OK;
            }
            const auto staged = transaction->eraseEntity(
                req->collection(), req->key(),
                {identity.tenant_id, identity.subject,
                 std::to_string(transaction_id), 0, 1});
            if (!staged.ok) {
                (void)transaction->rollbackOutcome();
                return transactionError(staged);
            }
            status = stageOutboxDelete(
                transaction, req->collection(), req->key(), 0, 1);
            if (!status.ok()) return status;
            resp->set_success(true);
            return grpc::Status::OK;
        }

        // ── Batch CRUD ───────────────────────────────────────────────────────

        grpc::Status BatchCreate(
            grpc::ServerContext*       ctx,
            const BatchCreateRequest*  req,
            BatchCreateResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            int created = 0;
            for (const auto& doc : req->documents()) {
                const std::string collection =
                    doc.collection().empty() ? req->collection() : doc.collection();
                status = authorizeCollection(identity, collection, "write");
                if (!status.ok() || collection.empty() || doc.key().empty()) {
                    (void)transaction->rollbackOutcome();
                    return status.ok()
                        ? grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                       "collection and key are required for every document")
                        : status;
                }
                auto existing =
                    transaction->readEntityJsonChecked(collection, doc.key());
                if (!existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            existing.error().message()};
                }
                if (*existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::ALREADY_EXISTS,
                            "batch document already exists: " + doc.key()};
                }
                try {
                    auto entity = BaseEntity::fromJson(
                        doc.key(), std::string(doc.data().begin(), doc.data().end()));
                    entity.setField("tenant_id", identity.tenant_id);
                    const auto staged = transaction->putEntity(
                        collection, entity,
                        {identity.tenant_id, identity.subject,
                         std::to_string(transaction_id),
                         static_cast<std::uint64_t>(created),
                         static_cast<std::uint64_t>(req->documents_size())});
                    if (!staged.ok) {
                        (void)transaction->rollbackOutcome();
                        return transactionError(staged);
                    }
                    status = stageOutboxPut(
                        transaction, collection, doc.key(), entity.toJson(),
                        false, static_cast<std::uint64_t>(created),
                        static_cast<std::uint64_t>(req->documents_size()));
                    if (!status.ok()) return status;
                } catch (const std::exception& ex) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INVALID_ARGUMENT, ex.what()};
                }
                resp->add_keys(doc.key());
                ++created;
            }
            resp->set_success(true);
            resp->set_created_count(created);
            return grpc::Status::OK;
        }

        grpc::Status BatchRead(
            grpc::ServerContext*     ctx,
            const BatchReadRequest*  req,
            BatchReadResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:read");
            if (!status.ok()) return status;
            status = authorizeCollection(identity, req->collection(), "read");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            for (const auto& key : req->keys()) {
                auto value =
                    transaction->readEntityJsonChecked(req->collection(), key);
                if (!value) {
                    resp->clear_documents();
                    resp->set_success(false);
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            value.error().message()};
                }
                if (*value) {
                    auto* doc = resp->add_documents();
                    doc->set_collection(req->collection());
                    doc->set_key(key);
                    doc->set_data((*value)->data(), (*value)->size());
                }
            }
            resp->set_success(true);
            return grpc::Status::OK;
        }

        grpc::Status BatchUpdate(
            grpc::ServerContext*       ctx,
            const BatchUpdateRequest*  req,
            BatchUpdateResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            int updated = 0;
            for (const auto& doc : req->documents()) {
                const std::string collection =
                    doc.collection().empty() ? req->collection() : doc.collection();
                status = authorizeCollection(identity, collection, "write");
                if (!status.ok() || collection.empty() || doc.key().empty()) {
                    (void)transaction->rollbackOutcome();
                    return status.ok()
                        ? grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                       "collection and key are required")
                        : status;
                }
                try {
                    auto entity = BaseEntity::fromJson(
                        doc.key(), std::string(doc.data().begin(), doc.data().end()));
                    entity.setField("tenant_id", identity.tenant_id);
                    auto existing =
                        transaction->readEntityJsonChecked(collection, doc.key());
                    if (!existing) {
                        (void)transaction->rollbackOutcome();
                        return {grpc::StatusCode::INTERNAL,
                                existing.error().message()};
                    }
                    const auto staged = transaction->putEntity(
                        collection, entity,
                        {identity.tenant_id, identity.subject,
                         std::to_string(transaction_id),
                         static_cast<std::uint64_t>(updated),
                         static_cast<std::uint64_t>(req->documents_size())});
                    if (!staged.ok) {
                        (void)transaction->rollbackOutcome();
                        return transactionError(staged);
                    }
                    status = stageOutboxPut(
                        transaction, collection, doc.key(), entity.toJson(),
                        existing.value().has_value(),
                        static_cast<std::uint64_t>(updated),
                        static_cast<std::uint64_t>(req->documents_size()));
                    if (!status.ok()) return status;
                } catch (const std::exception& ex) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INVALID_ARGUMENT, ex.what()};
                }
                ++updated;
            }
            resp->set_success(true);
            resp->set_updated_count(updated);
            return grpc::Status::OK;
        }

        grpc::Status BatchDelete(
            grpc::ServerContext*       ctx,
            const BatchDeleteRequest*  req,
            BatchDeleteResponse*       resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:write");
            if (!status.ok()) return status;
            status = authorizeCollection(identity, req->collection(), "delete");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            int deleted = 0;
            for (const auto& key : req->keys()) {
                auto existing =
                    transaction->readEntityJsonChecked(req->collection(), key);
                if (!existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::INTERNAL,
                            existing.error().message()};
                }
                if (!*existing) {
                    (void)transaction->rollbackOutcome();
                    return {grpc::StatusCode::NOT_FOUND,
                            "batch document not found: " + key};
                }
                const auto staged = transaction->eraseEntity(
                    req->collection(), key,
                    {identity.tenant_id, identity.subject,
                     std::to_string(transaction_id),
                     static_cast<std::uint64_t>(deleted),
                     static_cast<std::uint64_t>(req->keys_size())});
                if (!staged.ok) {
                    (void)transaction->rollbackOutcome();
                    return transactionError(staged);
                }
                status = stageOutboxDelete(
                    transaction, req->collection(), key,
                    static_cast<std::uint64_t>(deleted),
                    static_cast<std::uint64_t>(req->keys_size()));
                if (!status.ok()) return status;
                ++deleted;
            }
            resp->set_success(true);
            resp->set_deleted_count(deleted);
            return grpc::Status::OK;
        }

        // ── Transactions ─────────────────────────────────────────────────────

        grpc::Status BeginTransaction(
            grpc::ServerContext*              ctx,
            const BeginTransactionRequest*    req,
            BeginTransactionResponse*         resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authenticate(ctx, identity, "data:read");
            if (!auth_status.ok()) {
                return auth_status;
            }
            // These names were used by the former outbound 2PC adapter, but a
            // local BeginTransaction cannot prepare distributed writes or
            // bind a coordinator transaction ID.  Reject legacy requests
            // before touching TransactionManager so a false YES cannot be
            // inferred from a newly opened local transaction.
            constexpr const char* kReserved2pcOptions[] = {
                "2pc_prepare",
                "2pc_txn_id",
                "2pc_coordinator",
            };
            for (const char* option : kReserved2pcOptions) {
                if (req->options().find(std::string(option)) != req->options().end()) {
                    resp->set_success(false);
                    auto* error = resp->mutable_error();
                    error->set_code(400);
                    error->set_message(
                        std::string("reserved 2PC BeginTransaction option is unsupported: ") +
                        option);
                    error->set_details(
                        "Core BeginTransaction opens a local transaction only and "
                        "cannot accept 2PC prepare metadata");
                    return grpc::Status::OK;
                }
            }

            if (!txn_mgr_) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "transaction manager not available");
            }
            try {
                // Map proto IsolationLevel → themis IsolationLevel
                themis::IsolationLevel iso = themis::IsolationLevel::ReadCommitted;
                switch (req->isolation_level()) {
                    case BeginTransactionRequest::SERIALIZABLE:
                        iso = themis::IsolationLevel::SERIALIZABLE; break;
                    case BeginTransactionRequest::REPEATABLE_READ:
                        iso = themis::IsolationLevel::REPEATABLE_READ; break;
                    case BeginTransactionRequest::READ_UNCOMMITTED:
                    [[fallthrough]];
                    case BeginTransactionRequest::READ_COMMITTED:
                    [[fallthrough]];
                    default:
                        iso = themis::IsolationLevel::ReadCommitted; break;
                }
                const auto tid =
                    txn_mgr_->beginTransaction(identity.tenant_id, iso);
                if (tid == 0) {
                    resp->set_success(false);
                    resp->mutable_error()->set_code(400);
                    resp->mutable_error()->set_message(
                        "configured tenant is not a valid transaction namespace");
                    return grpc::Status::OK;
                }
                if (req->timeout_ms() > 0) {
                    auto txn = txn_mgr_->getTransaction(tid);
                    if (txn) {
                        txn->setTimeout(std::chrono::milliseconds(req->timeout_ms()));
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(binding_mutex_);
                    transaction_bindings_[tid] = TransactionBinding{
                        identity.subject, identity.credential_id};
                }
                resp->set_success(true);
                resp->set_transaction_id(std::to_string(tid));
            } catch (const std::exception& ex) {
                resp->set_success(false);
                resp->mutable_error()->set_code(500);
                resp->mutable_error()->set_message(ex.what());
            }
            return grpc::Status::OK;
        }

        grpc::Status CommitTransaction(
            grpc::ServerContext*              ctx,
            const CommitTransactionRequest*   req,
            CommitTransactionResponse*        resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:read");
            if (!status.ok()) return status;
            if (!txn_mgr_) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "transaction manager not available");
            }
            const auto tid = parseTransactionId(req->transaction_id());
            if (!tid) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("invalid transaction_id");
                return grpc::Status::OK;
            }
            try {
                std::shared_ptr<TransactionManager::Transaction> transaction;
                TransactionManager::TransactionId parsed_id = 0;
                status = resolveTransaction(
                    req->transaction_id(), identity, transaction, parsed_id);
                if (!status.ok()) return status;
                auto final_status = txn_mgr_->commitTransaction(*tid);
                resp->set_success(final_status.ok);
                if (!final_status.ok) {
                    resp->mutable_error()->set_code(409);
                    resp->mutable_error()->set_message(final_status.message);
                } else {
                    resp->set_commit_timestamp(
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count());
                }
            } catch (const std::exception& ex) {
                resp->set_success(false);
                resp->mutable_error()->set_code(500);
                resp->mutable_error()->set_message(ex.what());
            }
            return grpc::Status::OK;
        }

        grpc::Status RollbackTransaction(
            grpc::ServerContext*                ctx,
            const RollbackTransactionRequest*   req,
            RollbackTransactionResponse*        resp
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:read");
            if (!status.ok()) return status;
            if (!txn_mgr_) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "transaction manager not available");
            }
            const auto tid = parseTransactionId(req->transaction_id());
            if (!tid) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("invalid transaction_id");
                return grpc::Status::OK;
            }
            try {
                std::shared_ptr<TransactionManager::Transaction> transaction;
                TransactionManager::TransactionId parsed_id = 0;
                status = resolveTransaction(
                    req->transaction_id(), identity, transaction, parsed_id);
                if (!status.ok()) return status;
                const auto outcome =
                    txn_mgr_->rollbackTransactionOutcome(*tid);
                const bool ok =
                    outcome == TransactionManager::RollbackOutcome::RolledBack ||
                    outcome == TransactionManager::RollbackOutcome::
                                  RolledBackCompensationPending;
                resp->set_success(ok);
                if (!ok) {
                    resp->mutable_error()->set_code(404);
                    resp->mutable_error()->set_message(
                        "transaction rollback was not confirmed");
                }
            } catch (const std::exception& ex) {
                resp->set_success(false);
                resp->mutable_error()->set_code(500);
                resp->mutable_error()->set_message(ex.what());
            }
            return grpc::Status::OK;
        }

        // ── Query (AQL) ──────────────────────────────────────────────────────

        grpc::Status ExecuteAQL(
            grpc::ServerContext* ctx,
            const AQLRequest*    req,
            AQLResponse*         resp
        ) override {
            if (req->query().empty()) {
                resp->set_success(false);
                resp->mutable_error()->set_code(400);
                resp->mutable_error()->set_message("query string is required");
                return grpc::Status::OK;
            }
            if (!aql_engine_) {
                resp->set_success(false);
                resp->mutable_error()->set_code(501);
                resp->mutable_error()->set_message(
                    "AQL engine not wired — inject a themis::IQueryEngine via "
                    "ThemisCoreServiceImpl constructor");
                return grpc::Status(grpc::StatusCode::UNIMPLEMENTED,
                                    "AQL engine not available");
            }
            const auto t0 = std::chrono::steady_clock::now();
            // Serialize bind_vars proto map to a JSON object string.
            // bind_vars is a map<string,string>; pass "{}" when absent/empty.
            std::string bind_vars_json = "{}";
            if (req->bind_vars_size() > 0) {
                nlohmann::json bv = nlohmann::json::object();
                for (const auto& [k, v] : req->bind_vars()) {
                    bv[k] = v;
                }
                bind_vars_json = bv.dump();
            }
            const auto request = makeRequestContext(ctx);
            if (request.shouldStop()) {
                return stopAql(request.stopReason(), resp);
            }
            auto stop_reason = query::StopReason::None;
            auto result = aql_engine_->execute(
                req->query(), bind_vars_json, request, stop_reason);
            if (stop_reason != query::StopReason::None) {
                return stopAql(stop_reason, resp);
            }
            if (request.shouldStop()) {
                return stopAql(request.stopReason(), resp);
            }
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();

            if (!result) {
                resp->set_success(false);
                resp->mutable_error()->set_code(500);
                resp->mutable_error()->set_message(result.error().message());
                return grpc::Status::OK;
            }
            resp->set_success(true);
            auto* row = resp->add_results();
            row->set_data(*result);
            row->set_has_more(false);
            resp->mutable_stats()->set_execution_time_ms(elapsed_ms);
            resp->mutable_stats()->set_result_count(1);
            return grpc::Status::OK;
        }

        grpc::Status StreamQuery(
            grpc::ServerContext*                   ctx,
            const AQLRequest*                      req,
            grpc::ServerWriter<QueryResult>*       writer
        ) override {
            if (req->query().empty()) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "query string is required");
            }
            if (!aql_engine_) {
                return grpc::Status(grpc::StatusCode::UNIMPLEMENTED,
                                    "AQL engine not wired");
            }
            std::string stream_bind_vars_json = "{}";
            if (req->bind_vars_size() > 0) {
                nlohmann::json bv = nlohmann::json::object();
                for (const auto& [k, v] : req->bind_vars()) {
                    bv[k] = v;
                }
                stream_bind_vars_json = bv.dump();
            }
            const auto request = makeRequestContext(ctx);
            if (request.shouldStop()) {
                return aqlStopStatus(request.stopReason());
            }
            auto stop_reason = query::StopReason::None;
            auto result = aql_engine_->execute(
                req->query(), stream_bind_vars_json, request, stop_reason);
            if (stop_reason != query::StopReason::None) {
                return aqlStopStatus(stop_reason);
            }
            if (request.shouldStop()) {
                return aqlStopStatus(request.stopReason());
            }
            if (!result) {
                return grpc::Status(grpc::StatusCode::INTERNAL, result.error().message());
            }
            QueryResult qr;
            qr.set_data(*result);
            qr.set_has_more(false);
            if (!writer->Write(qr)) {
                const auto reason = request.stopReason();
                return reason == query::StopReason::None
                    ? grpc::Status(grpc::StatusCode::CANCELLED,
                                   "AQL stream write failed")
                    : aqlStopStatus(reason);
            }
            if (request.shouldStop()) {
                return aqlStopStatus(request.stopReason());
            }
            return grpc::Status::OK;
        }

        // ── Scan ─────────────────────────────────────────────────────────────

        grpc::Status ScanCollection(
            grpc::ServerContext*                ctx,
            const ScanRequest*                  req,
            grpc::ServerWriter<ScanResult>*     writer
        ) override {
            AuthMiddleware::VerifiedIdentity identity;
            auto status = authenticate(ctx, identity, "data:read");
            if (!status.ok()) return status;
            if (req->collection().empty()) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "collection is required");
            }
            if (!db_) {
                return grpc::Status(grpc::StatusCode::UNAVAILABLE,
                                    "storage not available");
            }
            status = authorizeCollection(
                identity, req->collection(), "read");
            if (!status.ok()) return status;
            std::shared_ptr<TransactionManager::Transaction> transaction;
            TransactionManager::TransactionId transaction_id = 0;
            status = resolveTransaction(
                req->transaction_id(), identity, transaction, transaction_id);
            if (!status.ok()) return status;
            const std::string table =
                "tenant:" + identity.tenant_id + ":" + req->collection();
            const std::string prefix =
                KeySchema::makeRelationalKey(table, {});
            bool cancelled = false;
            const auto scan = transaction->scanPrefix(
                prefix,
                [&](std::string_view raw_key, std::string_view value) -> bool {
                if (ctx->IsCancelled()) { cancelled = true; return false; }
                // Strip prefix to recover doc key.
                const std::string doc_key(raw_key.size() > prefix.size()
                    ? raw_key.substr(prefix.size())
                    : raw_key);

                ScanResult sr;
                auto* doc = sr.mutable_document();
                doc->set_collection(req->collection());
                doc->set_key(doc_key);
                try {
                    const std::vector<std::uint8_t> blob(
                        value.begin(), value.end());
                    doc->set_data(BaseEntity(doc_key, blob).toJson());
                } catch (const std::exception&) {
                    return false;
                }
                sr.set_has_more(true);
                return writer->Write(sr);
            });
            if (!scan) {
                (void)transaction->rollbackOutcome();
                return {grpc::StatusCode::INTERNAL, scan.error().message()};
            }
            if (cancelled) {
                return {grpc::StatusCode::CANCELLED, "Scan cancelled"};
            }
            return grpc::Status::OK;
        }

    private:
        std::shared_ptr<RocksDBWrapper>       db_;
        std::shared_ptr<TransactionManager>   txn_mgr_;
        std::shared_ptr<AQLEngine>            aql_engine_;
        std::shared_ptr<AuthMiddleware>       auth_;
        PolicyEngine*                         policy_engine_{nullptr};
        std::string                           entity_tenant_id_;
        std::chrono::steady_clock::time_point start_time_;
        mutable std::mutex                    binding_mutex_;
        std::unordered_map<
            TransactionManager::TransactionId,
            TransactionBinding>                transaction_bindings_;
    };

    ServiceImpl service_;

#endif // THEMIS_HAS_CORE_GRPC
};

ThemisCoreServiceImpl::ThemisCoreServiceImpl(
    std::shared_ptr<RocksDBWrapper>    db,
    std::shared_ptr<TransactionManager> txn_mgr,
    std::shared_ptr<AQLEngine>          aql_engine)
    : ThemisCoreServiceImpl(
          std::move(db), std::move(txn_mgr), std::move(aql_engine), HostConfig{}) {}

ThemisCoreServiceImpl::ThemisCoreServiceImpl(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<TransactionManager> txn_mgr,
    std::shared_ptr<AQLEngine> aql_engine,
    HostConfig host)
    : db_(std::move(db))
    , txn_mgr_(std::move(txn_mgr))
    , aql_engine_(std::move(aql_engine))
{
#if THEMIS_HAS_CORE_GRPC
    impl_ = std::make_unique<Impl>(
        db_, txn_mgr_, aql_engine_, std::move(host));
    THEMIS_INFO("ThemisCoreServiceImpl: initialized with gRPC protocol support");
#else
    ServiceInstanceFn fn;
    {
        /**
         * @brief Lock.
         * @param[in] g_core_grpc_instance_mutex Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(g_core_grpc_instance_mutex);
        fn = g_core_grpc_instance_fn;
    }
    if (!fn) {
        const std::string error =
            "ThemisCoreServiceImpl requires generated core gRPC stubs or an "
            "injected non-null ServiceInstanceFn in non-proto builds";
        THEMIS_CRITICAL("{}", error);
        /**
         * @brief Runtime error.
         * @param[in] error Input parameter.
         * @return Return value.
         */
        throw std::runtime_error(error);
    }
    try {
        service_ptr_ = fn();
    } catch (const std::exception& e) {
        THEMIS_ERROR("ThemisCoreServiceImpl: service-instance callback failed: {}", e.what());
        throw std::runtime_error("ThemisCoreServiceImpl service callback threw an exception");
    } catch (...) {
        THEMIS_ERROR("ThemisCoreServiceImpl: service-instance callback failed: unknown error");
        throw std::runtime_error("ThemisCoreServiceImpl service callback threw an unknown exception");
    }
    if (!service_ptr_) {
        const std::string error =
            "ThemisCoreServiceImpl ServiceInstanceFn returned nullptr in non-proto build";
        THEMIS_CRITICAL("{}", error);
        /**
         * @brief Runtime error.
         * @param[in] error Input parameter.
         * @return Return value.
         */
        throw std::runtime_error(error);
    }
#endif
}

ThemisCoreServiceImpl::~ThemisCoreServiceImpl() = default;

/**
 * @brief Set Service Instance Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void ThemisCoreServiceImpl::setServiceInstanceFn(ServiceInstanceFn fn) {
    std::lock_guard<std::mutex> lock(g_core_grpc_instance_mutex);
    g_core_grpc_instance_fn = std::move(fn);
}

/**
 * @brief Get Service Instance.
 * @return Pointer to the result.
 * @details Calls: get().
 */
void* ThemisCoreServiceImpl::getServiceInstance() {
#if THEMIS_HAS_CORE_GRPC
    return impl_ ? static_cast<void*>(impl_->get()) : nullptr;
#else
    return service_ptr_;
#endif
}

} // namespace core
} // namespace themis
