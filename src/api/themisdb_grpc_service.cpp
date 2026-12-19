/**
 * @file themisdb_grpc_service.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "api/themisdb_grpc_service.h"
#include <stdexcept>
#include "api/aql_utils.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "transaction/transaction_manager.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_reader_resolver.h"
#include "utils/logger.h"

// IQueryEngine and IVectorIndex live in the base interface headers.
#include "themis/base/interfaces/query_interface.h"
#include "themis/base/interfaces/index_interface.h"
#include "query/request_context.h"

// Conditionally compile the real service implementation when the protobuf
// stubs generated from proto/themisdb.proto are available on the include path.
// This mirrors the pattern used by WalGrpcService / wal_grpc_service.cpp.
#if __has_include("themisdb.grpc.pb.h")
#  include <grpcpp/grpcpp.h>
#  ifdef _MSC_VER
#    pragma warning(push)
#    pragma warning(disable : 4267)
#  endif
#  include "themisdb.grpc.pb.h"
#  include "themisdb.pb.h"
#  ifdef _MSC_VER
#    pragma warning(pop)
#  endif
#  define THEMIS_HAS_API_GRPC 1
#else
#  define THEMIS_HAS_API_GRPC 0
#endif

#ifdef THEMIS_HAS_PROMETHEUS
#include <prometheus/counter.h>
#include <prometheus/family.h>
#include <prometheus/registry.h>
#endif

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <exception>
#include <iterator>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <regex>
#include <string>
#include <utility>
#include <vector>

// JSON parsing for StreamAQL result decomposition (nlohmann/json is available
// throughout the project via ModularBuild.cmake).
#if __has_include(<nlohmann/json.hpp>)
#  include <nlohmann/json.hpp>
#  define THEMIS_HAS_JSON 1
#else
#  define THEMIS_HAS_JSON 0
#endif

namespace {

using themis::api::aqlEscapeLiteral;
using themis::api::isValidAqlIdentifier;

std::shared_ptr<themis::api::ThemisDBGrpcService::ServiceFn> g_api_grpc_service_fn;
std::mutex g_api_grpc_service_fn_mutex;

[[maybe_unused]] inline std::string aqlEscape(const std::string& raw) {
    return aqlEscapeLiteral(raw);
}

[[maybe_unused]] inline bool isValidCollectionName(const std::string& name) {
    return isValidAqlIdentifier(name);
}

/// Accept only one statically enumerable, read-only FOR/RETURN collection scan.
/// Nested queries, bind/dynamic collection names, joins, graph and mutation forms
/// are intentionally rejected before the query engine is entered.
std::optional<std::string> aqlReadCollection(const std::string& query) {
    static const std::regex simple_read(
        R"(^\s*FOR\s+([A-Za-z_][A-Za-z0-9_]*)\s+IN\s+([A-Za-z_][A-Za-z0-9_]*)\s+RETURN\s+([A-Za-z_][A-Za-z0-9_]*)\s*;?\s*$)",
        std::regex_constants::icase | std::regex_constants::ECMAScript);
    std::smatch match;
    if (!std::regex_match(query, match, simple_read) ||
        match[1].str() != match[3].str() ||
        !isValidCollectionName(match[2].str())) {
        return std::nullopt;
    }
    return match[2].str();
}

[[maybe_unused]] inline std::string versionKey(const std::string& storage_key) {
    return "__ver/" + storage_key;
}

[[maybe_unused]] static constexpr int kMaxBatchItems = 10'000;

#if THEMIS_HAS_API_GRPC
/**
 * @brief Map Themis Error Code To Grpc Status Code.
 * @param[in] code Input parameter.
 * @return Return value.
 * @details Implements mapThemisErrorCodeToGrpcStatusCode without additional internal calls.
 */
grpc::StatusCode mapThemisErrorCodeToGrpcStatusCode(themis::errors::ErrorCode code) {
    using themis::errors::ErrorCode;
    switch (code) {
        case ErrorCode::ERR_API_UNAUTHORIZED:
            return grpc::StatusCode::UNAUTHENTICATED;

        case ErrorCode::ERR_QUERY_ACCESS_DENIED:
        [[fallthrough]];
        case ErrorCode::ERR_UTIL_PERMISSION_DENIED:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_PERMISSION_DENIED:
        [[fallthrough]];
        case ErrorCode::ERR_EXPORT_TENANT_UNAUTHORIZED:
        [[fallthrough]];
        case ErrorCode::ERR_EXPORT_POLICY_DENIED:
            return grpc::StatusCode::PERMISSION_DENIED;

        case ErrorCode::ERR_DOC_NOT_FOUND:
        [[fallthrough]];
        case ErrorCode::ERR_INDEX_NOT_FOUND:
        [[fallthrough]];
        case ErrorCode::ERR_SCHEMA_TABLE_NOT_FOUND:
        [[fallthrough]];
        case ErrorCode::ERR_BACKUP_NOT_FOUND:
        [[fallthrough]];
        case ErrorCode::ERR_PLUGIN_NOT_FOUND:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_FILE_NOT_FOUND:
            return grpc::StatusCode::NOT_FOUND;

        case ErrorCode::ERR_QUERY_INVALID_SYNTAX:
        [[fallthrough]];
        case ErrorCode::ERR_QUERY_INVALID:
        [[fallthrough]];
        case ErrorCode::ERR_QUERY_INVALID_INPUT:
        [[fallthrough]];
        case ErrorCode::ERR_UTIL_INVALID_ARGUMENT:
        [[fallthrough]];
        case ErrorCode::ERR_API_INVALID_REQUEST:
            return grpc::StatusCode::INVALID_ARGUMENT;

        case ErrorCode::ERR_QUERY_TIMEOUT:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_TIMEOUT:
        [[fallthrough]];
        case ErrorCode::ERR_NET_TIMEOUT:
        [[fallthrough]];
        case ErrorCode::ERR_LLM_INFERENCE_TIMEOUT:
            return grpc::StatusCode::DEADLINE_EXCEEDED;

        case ErrorCode::ERR_QUERY_CANCELLED:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_CANCELLED:
            return grpc::StatusCode::CANCELLED;

        case ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED:
        [[fallthrough]];
        case ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED:
        [[fallthrough]];
        case ErrorCode::ERR_API_RATE_LIMIT:
        [[fallthrough]];
        case ErrorCode::ERR_API_RESOURCE_EXHAUSTED:
        [[fallthrough]];
        case ErrorCode::ERR_MEMORY_POOL_EXHAUSTED:
        [[fallthrough]];
        case ErrorCode::ERR_MEMORY_ALLOCATION_FAILED:
        [[fallthrough]];
        case ErrorCode::ERR_LLM_GPU_OOM:
        [[fallthrough]];
        case ErrorCode::ERR_LLM_RAM_OOM:
        [[fallthrough]];
        case ErrorCode::ERR_CACHE_ENTRY_TOO_LARGE:
        [[fallthrough]];
        case ErrorCode::ERR_CACHE_FULL:
        [[fallthrough]];
        case ErrorCode::ERR_EXPORT_SIZE_LIMIT_EXCEEDED:
            return grpc::StatusCode::RESOURCE_EXHAUSTED;

        case ErrorCode::ERR_STORAGE_TRANSACTION_FAILED:
            return grpc::StatusCode::ABORTED;

        case ErrorCode::ERR_NET_CONNECTION_REFUSED:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_NOT_OPEN:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_IO_ERROR:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_BACKEND_ERROR:
        [[fallthrough]];
        case ErrorCode::ERR_NET_DNS_FAILURE:
            return grpc::StatusCode::UNAVAILABLE;

        case ErrorCode::ERR_PLUGIN_INCOMPATIBLE:
        [[fallthrough]];
        case ErrorCode::ERR_QUERY_TYPE_MISMATCH:
        [[fallthrough]];
        case ErrorCode::ERR_STORAGE_INVALID_STATE:
        [[fallthrough]];
        case ErrorCode::ERR_SCHEMA_INVALID_TYPE:
            return grpc::StatusCode::FAILED_PRECONDITION;

        default:
            return grpc::StatusCode::INTERNAL;
    }
}

/**
 * @brief Map Themis Error To Grpc Status.
 * @param[in] error Input parameter.
 * @return Return value.
 * @details Calls: grpc::Status(), mapThemisErrorCodeToGrpcStatusCode(), code(), message().
 */
grpc::Status mapThemisErrorToGrpcStatus(const themis::Error& error) {
    return grpc::Status(mapThemisErrorCodeToGrpcStatusCode(error.code()),
                        error.message());
}

/**
 * @brief Grpc Status Code Label.
 * @param[in] code Input parameter.
 * @return Pointer to the result.
 * @details Implements grpcStatusCodeLabel without additional internal calls.
 */
const char* grpcStatusCodeLabel(grpc::StatusCode code) {
    switch (code) {
        case grpc::StatusCode::OK: return "ok";
        case grpc::StatusCode::CANCELLED: return "cancelled";
        case grpc::StatusCode::UNKNOWN: return "unknown";
        case grpc::StatusCode::INVALID_ARGUMENT: return "invalid_argument";
        case grpc::StatusCode::DEADLINE_EXCEEDED: return "deadline_exceeded";
        case grpc::StatusCode::NOT_FOUND: return "not_found";
        case grpc::StatusCode::ALREADY_EXISTS: return "already_exists";
        case grpc::StatusCode::PERMISSION_DENIED: return "permission_denied";
        case grpc::StatusCode::UNAUTHENTICATED: return "unauthenticated";
        case grpc::StatusCode::RESOURCE_EXHAUSTED: return "resource_exhausted";
        case grpc::StatusCode::FAILED_PRECONDITION: return "failed_precondition";
        case grpc::StatusCode::ABORTED: return "aborted";
        case grpc::StatusCode::OUT_OF_RANGE: return "out_of_range";
        case grpc::StatusCode::UNIMPLEMENTED: return "unimplemented";
        case grpc::StatusCode::INTERNAL: return "internal";
        case grpc::StatusCode::UNAVAILABLE: return "unavailable";
        case grpc::StatusCode::DATA_LOSS: return "data_loss";
        default: return "other";
    }
}

bool grpcRequestIsCancelled(const void* state) noexcept {
    const auto* context = static_cast<const grpc::ServerContext*>(state);
    return context && context->IsCancelled();
}

themis::query::RequestContext makeRequestContext(
    const grpc::ServerContext* context) {
    using RequestContext = themis::query::RequestContext;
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

    // The synchronous handler polls ServerContext directly. This avoids a watcher
    // thread and keeps the borrowed gRPC context alive until all index work returns.
    return RequestContext(nullptr, deadline, &grpcRequestIsCancelled, context);
}

template <typename Response>
grpc::Status stopGrpcSearch(
    themis::query::StopReason reason,
    Response* response) {
    if (reason == themis::query::StopReason::None) {
        return grpc::Status::OK;
    }

    response->set_success(false);
    response->clear_hits();
    auto* error = response->mutable_error();
    if (reason == themis::query::StopReason::Cancelled) {
        error->set_code(499);
        error->set_message("search cancelled");
        return grpc::Status(grpc::StatusCode::CANCELLED, "search cancelled");
    }

    error->set_code(408);
    error->set_message("search deadline exceeded");
    return grpc::Status(grpc::StatusCode::DEADLINE_EXCEEDED,
                        "search deadline exceeded");
}

template <typename Response>
grpc::Status stopGrpcSearch(
    const themis::query::RequestContext& request,
    Response* response) {
    return stopGrpcSearch(request.stopReason(), response);
}

#if THEMIS_HAS_JSON
class ScopedAttributeFilterEvaluator final
    : public themis::IExpressionEvaluator {
public:
    enum class Operation {
        Equal,
        NotEqual,
        GreaterThan,
        GreaterEqual,
        LessThan,
        LessEqual,
        In
    };

    struct Predicate {
        std::string field;
        Operation operation;
        nlohmann::json value;
    };

    static std::optional<ScopedAttributeFilterEvaluator> build(
        const themis::api::FilteredVectorSearchRequest& request,
        std::string& error) {
        if (request.filters_size() == 0) {
            error = "at least one attribute filter is required";
            return std::nullopt;
        }

        std::vector<Predicate> predicates;
        predicates.reserve(static_cast<std::size_t>(request.filters_size()));
        for (const auto& filter : request.filters()) {
            if (!isValidAqlIdentifier(filter.field())) {
                error = "filter field must be an exact top-level identifier";
                return std::nullopt;
            }

            Operation operation;
            if (filter.operator_() == "eq") {
                operation = Operation::Equal;
            } else if (filter.operator_() == "ne") {
                operation = Operation::NotEqual;
            } else if (filter.operator_() == "gt") {
                operation = Operation::GreaterThan;
            } else if (filter.operator_() == "gte") {
                operation = Operation::GreaterEqual;
            } else if (filter.operator_() == "lt") {
                operation = Operation::LessThan;
            } else if (filter.operator_() == "lte") {
                operation = Operation::LessEqual;
            } else if (filter.operator_() == "in") {
                operation = Operation::In;
            } else {
                error = "unsupported filter operator";
                return std::nullopt;
            }

            nlohmann::json value;
            try {
                value = nlohmann::json::parse(filter.value());
            } catch (const nlohmann::json::parse_error&) {
                error = "filter value must be valid JSON";
                return std::nullopt;
            }
            if (operation == Operation::In) {
                if (!value.is_array()) {
                    error = "in filter value must be a JSON array";
                    return std::nullopt;
                }
                for (const auto& member : value) {
                    if (!member.is_primitive()) {
                        error = "in filter members must be JSON scalars";
                        return std::nullopt;
                    }
                }
            } else if (!value.is_primitive()) {
                error = "filter value must be a JSON scalar";
                return std::nullopt;
            }

            if (operation == Operation::GreaterThan ||
                operation == Operation::GreaterEqual ||
                operation == Operation::LessThan ||
                operation == Operation::LessEqual) {
                if (!value.is_number() && !value.is_string()) {
                    error = "ordered filter value must be a number or string";
                    return std::nullopt;
                }
            }
            predicates.push_back({filter.field(), operation, std::move(value)});
        }
        return ScopedAttributeFilterEvaluator(std::move(predicates));
    }

    [[nodiscard]] bool evaluate(
        const std::string& expression,
        const void* context) const override {
        if (expression != get_expression_type() || !context) {
            return false;
        }
        const auto* document = static_cast<const nlohmann::json*>(context);
        if (!document || !document->is_object()) {
            return false;
        }
        for (const auto& predicate : predicates_) {
            const auto member = document->find(predicate.field);
            if (member == document->end() || !matches(*member, predicate)) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] std::string get_expression_type() const override {
        return "themis_json_context_v1";
    }

private:
    explicit ScopedAttributeFilterEvaluator(std::vector<Predicate> predicates)
        : predicates_(std::move(predicates)) {}

    [[nodiscard]] static bool matches(
        const nlohmann::json& actual,
        const Predicate& predicate) {
        if (!actual.is_primitive()) {
            return false;
        }
        switch (predicate.operation) {
            case Operation::Equal:
                return actual == predicate.value;
            case Operation::NotEqual:
                return actual != predicate.value;
            case Operation::In:
                return std::find(predicate.value.begin(), predicate.value.end(),
                                 actual) != predicate.value.end();
            case Operation::GreaterThan:
            case Operation::GreaterEqual:
            case Operation::LessThan:
            case Operation::LessEqual:
                if (actual.is_number() && predicate.value.is_number()) {
                    const auto left = actual.get<long double>();
                    const auto right = predicate.value.get<long double>();
                    if (!std::isfinite(left) || !std::isfinite(right)) {
                        return false;
                    }
                    return ordered(left, right, predicate.operation);
                }
                if (actual.is_string() && predicate.value.is_string()) {
                    return ordered(actual.get_ref<const std::string&>(),
                                   predicate.value.get_ref<const std::string&>(),
                                   predicate.operation);
                }
                return false;
        }
        return false;
    }

    template <typename T>
    [[nodiscard]] static bool ordered(
        const T& actual, const T& expected, Operation operation) {
        switch (operation) {
            case Operation::GreaterThan: return actual > expected;
            case Operation::GreaterEqual: return actual >= expected;
            case Operation::LessThan: return actual < expected;
            case Operation::LessEqual: return actual <= expected;
            default: return false;
        }
    }

    std::vector<Predicate> predicates_;
};
#endif

/// Distinct cancellation / deadline status for AQL RPCs (reason must not be None).
grpc::Status aqlStopStatus(themis::query::StopReason reason) {
    return reason == themis::query::StopReason::Cancelled
        ? grpc::Status(grpc::StatusCode::CANCELLED, "AQL query cancelled")
        : grpc::Status(grpc::StatusCode::DEADLINE_EXCEEDED,
                       "AQL query deadline exceeded");
}

/// Unary ExecuteAQL stop: discard every row and report the stop.
grpc::Status stopGrpcAql(themis::query::StopReason reason,
                         themis::api::AQLQueryResponse* response) {
    response->set_success(false);
    response->clear_rows();
    auto* error = response->mutable_error();
    error->set_code(reason == themis::query::StopReason::Cancelled ? 499 : 408);
    error->set_message(reason == themis::query::StopReason::Cancelled
                           ? "AQL query cancelled"
                           : "AQL query deadline exceeded");
    return aqlStopStatus(reason);
}
#endif

} // namespace

namespace themis {
namespace api {

// ============================================================================
// Impl (only compiled when proto stubs are present)
// ============================================================================

class ThemisDBGrpcService::Impl {
public:
#if THEMIS_HAS_API_GRPC

    Impl(std::shared_ptr<RocksDBWrapper>                 db,
         std::shared_ptr<TransactionManager>             txn_mgr,
         std::shared_ptr<themis::IQueryEngine>     aql_engine,
         std::shared_ptr<themis::server::ScopedVectorReaderResolver> vector_reader,
         std::shared_ptr<AuthMiddleware> auth,
         themis::PolicyEngine* policy_engine,
         std::string entity_tenant_id)
        : service_(std::move(db), std::move(txn_mgr),
                   std::move(aql_engine), std::move(vector_reader), std::move(auth),
                   policy_engine, std::move(entity_tenant_id)) {}

    /**
     * @brief Get.
     * @return Pointer to the result.
     * @details Implements get without additional internal calls.
     */
    themis::api::ThemisDBService::Service* get() { return &service_; }

#ifdef THEMIS_HAS_PROMETHEUS
    /**
     * @brief Set Prometheus Registry.
     * @param[in] registry Input parameter.
     * @details Calls: std::move().
     */
    void setPrometheusRegistry(std::shared_ptr<prometheus::Registry> registry) {
        service_.setPrometheusRegistry(std::move(registry));
    }
#endif

private:

    // -------------------------------------------------------------------------
    // Concrete gRPC service implementation
    // -------------------------------------------------------------------------
    class ServiceImpl final : public themis::api::ThemisDBService::Service {
    public:
        ServiceImpl(std::shared_ptr<RocksDBWrapper>                db,
                    std::shared_ptr<TransactionManager>            txn_mgr,
                    std::shared_ptr<themis::IQueryEngine>    aql_engine,
                    std::shared_ptr<themis::server::ScopedVectorReaderResolver> vector_reader,
                    std::shared_ptr<AuthMiddleware> auth,
                    themis::PolicyEngine* policy_engine,
                    std::string entity_tenant_id)
            : db_(std::move(db))
            , txn_mgr_(std::move(txn_mgr))
            , auth_(std::move(auth))
            , aql_engine_(std::move(aql_engine))
            , vector_reader_(std::move(vector_reader))
            , policy_engine_(policy_engine)
            , entity_tenant_id_(std::move(entity_tenant_id))
            , start_time_(std::chrono::steady_clock::now()) {}

        grpc::Status authorizeDocument(
            const grpc::ServerContext* context, std::string_view scope,
            AuthMiddleware::VerifiedIdentity& identity) const {
            if (!auth_ || !context) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "Application credentials required"};
            }
            const auto& metadata = context->client_metadata();
            const auto range = metadata.equal_range("authorization");
            if (std::distance(range.first, range.second) != 1) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "Exactly one bearer credential required"};
            }
            const auto& value = range.first->second;
            const auto token = AuthMiddleware::extractBearerToken(
                std::string_view(value.data(), value.size()));
            if (!token) {
                return {grpc::StatusCode::UNAUTHENTICATED, "Invalid credentials"};
            }
            try {
                // authenticateCredential accepts static tokens/JWT only here,
                // never the certificate-text fallback of authorize().
                identity = auth_->authenticateCredential("bearer", *token);
                if (!identity.valid || identity.subject.empty()) {
                    return {grpc::StatusCode::UNAUTHENTICATED, "Invalid credentials"};
                }
                const auto decision = auth_->authorize(*token, scope);
                if (!decision.authorized) {
                    return {decision.failure == AuthMiddleware::AuthResult::Failure::ValidatorUnavailable
                                ? grpc::StatusCode::UNAVAILABLE
                                : decision.failure == AuthMiddleware::AuthResult::Failure::InvalidCredentials
                                    ? grpc::StatusCode::UNAUTHENTICATED
                                    : grpc::StatusCode::PERMISSION_DENIED,
                            "Application authorization denied"};
                }
                if (decision.user_id != identity.subject ||
                    decision.tenant_id != identity.tenant_id) {
                    return {grpc::StatusCode::UNAUTHENTICATED, "Credential identity changed"};
                }
            } catch (const std::exception&) {
                return {grpc::StatusCode::UNAVAILABLE, "Application validator unavailable"};
            }
            return grpc::Status::OK;
        }

        grpc::Status checkTransactionTenant(
            const AuthMiddleware::VerifiedIdentity& identity,
            const std::shared_ptr<TransactionManager::Transaction>& txn) const {
            if (txn && txn->getTenantId() != identity.tenant_id) {
                return {grpc::StatusCode::PERMISSION_DENIED, "Transaction tenant mismatch"};
            }
            return grpc::Status::OK;
        }

        grpc::Status authorizeCollectionRead(
            const AuthMiddleware::VerifiedIdentity& identity,
            std::string_view collection) const {
            if (!policy_engine_ || entity_tenant_id_.empty()) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Tenant collection policy is not configured"};
            }
            if (identity.tenant_id.empty() ||
                identity.tenant_id != entity_tenant_id_) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "Credential tenant does not match the configured database tenant"};
            }
            if (!isValidCollectionName(std::string(collection)) ||
                !themis::PolicyEngine::canonicalTenantCollectionResource(
                    entity_tenant_id_, collection)) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "A valid collection is required"};
            }
            const auto decision = policy_engine_->authorizeTenantCollection(
                identity.subject, entity_tenant_id_, collection, "read");
            if (!decision.allowed || !decision.grant ||
                decision.grant->principal != identity.subject ||
                decision.grant->tenant_id != entity_tenant_id_ ||
                decision.grant->collection != collection ||
                decision.grant->action != "read") {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "Exact tenant collection read grant denied"};
            }
            return grpc::Status::OK;
        }

        struct DocumentTransaction {
            std::shared_ptr<TransactionManager::Transaction> txn;
            std::shared_ptr<TransactionManager> manager;
            TransactionManager::TransactionId id = 0;
            bool owned = false;
            ~DocumentTransaction() {
                if (owned && txn && manager) {
                    (void)manager->rollbackTransactionOutcome(id);
                }
            }
        };

        grpc::Status prepareDocumentTransaction(
            const AuthMiddleware::VerifiedIdentity& identity,
            const std::string& id, DocumentTransaction& state) {
            if (!txn_mgr_) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Document mutations require TransactionManager"};
            }
            if (id.empty()) {
                const auto transaction_id = txn_mgr_->beginTransaction(identity.tenant_id);
                state.manager = txn_mgr_;
                state.id = transaction_id;
                state.txn = txn_mgr_->getTransaction(transaction_id);
                state.owned = true;
                if (!state.txn) {
                    return {grpc::StatusCode::UNAVAILABLE, "Transaction unavailable"};
                }
            } else {
                const auto status = resolveActiveTransaction(id, &state.txn);
                if (!status.ok()) return status;
            }
            return checkTransactionTenant(identity, state.txn);
        }

        grpc::Status finishDocumentTransaction(DocumentTransaction& state) {
            if (!state.owned) return grpc::Status::OK;
            const auto result = state.manager->commitTransaction(state.id);
            if (!result.ok) {
                return {grpc::StatusCode::ABORTED, "Document transaction commit failed"};
            }
            return grpc::Status::OK;
        }

        /**
         * @brief Resolve Active Transaction.
         * @param[in] transaction_id Identifier of the transaction.
         * @param[in,out] out_txn Input/output parameter.
         * @return Return value.
         * @details Calls: empty(), grpc::Status(), std::stoull(), getTransaction(), isFinished(), std::move().
         */
        grpc::Status resolveActiveTransaction(
            const std::string& transaction_id,
            std::shared_ptr<TransactionManager::Transaction>* out_txn
        ) {
            if (out_txn) {
                *out_txn = nullptr;
            }
            if (transaction_id.empty()) {
                return grpc::Status::OK;
            }
            if (!txn_mgr_) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "transaction_id provided but TransactionManager is not wired");
            }

            uint64_t parsed_id = 0;
            try {
                if (transaction_id.find_first_not_of("0123456789") != std::string::npos) {
                    throw std::invalid_argument("invalid transaction id");
                }
                parsed_id = std::stoull(transaction_id);
            } catch (const std::exception&) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "transaction_id must be an unsigned integer string");
            }

            auto txn = txn_mgr_->getTransaction(parsed_id);
            if (!txn || txn->isFinished()) {
                return grpc::Status(grpc::StatusCode::NOT_FOUND,
                                    "transaction_id does not reference an active transaction");
            }

            if (out_txn) {
                *out_txn = std::move(txn);
            }
            return grpc::Status::OK;
        }

        template<typename Fn>
        /**
         * @brief With Rpc Metrics.
         * @param[in] method Input parameter.
         * @param[in] fn Input parameter.
         * @return Return value.
         * @details Calls: fn(), recordRpcStatus(), error_code().
         */
        grpc::Status withRpcMetrics(const char* method, Fn&& fn) {
            const grpc::Status status = fn();
            recordRpcStatus(method, status.error_code());
            return status;
        }

#ifdef THEMIS_HAS_PROMETHEUS
        /**
         * @brief Set Prometheus Registry.
         * @param[in] registry Input parameter.
         * @details Calls: prometheus::BuildCounter(), Name(), Help(), Register(), THEMIS_WARN(), what(), reset(), lock().
         */
        void setPrometheusRegistry(std::shared_ptr<prometheus::Registry> registry) {
            // Build the Prometheus counter family OUTSIDE the mutex to avoid
            // circular_lock_ordering: prometheus::Register() acquires its own
            // internal registry lock, so holding grpc_metrics_mutex_ during
            // Register() risks a lock-order cycle with any path that holds the
            // prometheus lock first and then calls back into this service.
            // (Wave C finding: circular_lock_ordering in themisdb_grpc_service.cpp)
            prometheus::Family<prometheus::Counter>* new_family = nullptr;
            if (registry) {
                try {
                    new_family = &prometheus::BuildCounter()
                                     .Name("grpc_requests_total")
                                     .Help("Total number of gRPC requests by method and transport status.")
                                     .Register(*registry);
                } catch (const std::exception& e) {
                    THEMIS_WARN("ThemisDBGrpcService: failed to register grpc_requests_total: {}",
                                e.what());
                    registry.reset();
                    new_family = nullptr;
                } catch (...) {
                    THEMIS_WARN("ThemisDBGrpcService: failed to register grpc_requests_total");
                    registry.reset();
                    new_family = nullptr;
                }
            }

            // Swap state under lock — only fast in-memory operations here;
            // no external calls that could acquire a foreign lock.
            std::lock_guard<std::mutex> lock(grpc_metrics_mutex_);
            prom_registry_         = std::move(registry);
            grpc_requests_family_  = new_family;
            grpc_request_counters_.clear();
        }
#endif

        /**
         * @brief Record Rpc Status.
         * @param[in] method Input parameter.
         * @param[in] code Input parameter.
         * @details Calls: grpcStatusCodeLabel(), lock(), find(), end(), Increment(), Add(), emplace(), else().
         */
        void recordRpcStatus(const std::string& method, grpc::StatusCode code) {
#ifdef THEMIS_HAS_PROMETHEUS
            // Two-phase approach to avoid holding grpc_metrics_mutex_ while
            // calling prometheus::Family::Add(), which acquires its own internal
            // registry lock.  Holding grpc_metrics_mutex_ during Add() creates
            // a potential lock-order cycle with paths that hold the prometheus
            // lock first (second circular_lock_ordering finding, Wave C).
            //
            // Phase 1: look up cached counter under lock (fast, no external calls).
            const char* status_label = grpcStatusCodeLabel(code);
            const std::string key    = method + "|" + status_label;

            prometheus::Family<prometheus::Counter>* family_snapshot = nullptr;
            {
                std::lock_guard<std::mutex> lock(grpc_metrics_mutex_);
                if (!grpc_requests_family_) {
                    return;
                }
                auto it = grpc_request_counters_.find(key);
                if (it != grpc_request_counters_.end()) {
                    it->second->Increment(1.0);
                    return;
                }
                // Counter not cached yet — capture family pointer for Phase 2.
                family_snapshot = grpc_requests_family_;
            }

            // Phase 2: create counter OUTSIDE the lock (prometheus::Add() is
            // idempotent for the same label set, so concurrent creation is safe).
            auto& counter = family_snapshot->Add(
                {{"method", method}, {"status", status_label}});

            // Phase 3: insert into cache under lock and increment.
            {
                std::lock_guard<std::mutex> lock(grpc_metrics_mutex_);
                // Re-check: another thread may have inserted while we were in Phase 2.
                auto [it, inserted] = grpc_request_counters_.emplace(key, &counter);
                it->second->Increment(1.0);
            }
#else
            (void)method;
            (void)code;
#endif
        }

        /**
         * @brief Resolve a stored document only for the configured tenant.
         * @param expected_tenant Exact server-configured tenant required on the
         *        stored document.
         * @param collection Validated logical collection name.
         * @param key Exact document key.
         * @param body Receives the authorized JSON document body.
         * @param found True only when an exact document exists and is authorized.
         * @return FAILED_PRECONDITION for missing, empty, or mismatched
         *         tenant metadata; INTERNAL for storage or decoding failures.
         * @details Direct JSON and serialized BaseEntity storage are inspected
         *          before either representation can be attached to a response.
         */
        [[nodiscard]] grpc::Status resolveTenantDocumentBody(
            std::string_view expected_tenant,
            std::string_view collection,
            std::string_view key,
            std::string& body,
            bool& found) const {
            found = false;
            if (expected_tenant.empty()) {
                return grpc::Status(
                    grpc::StatusCode::FAILED_PRECONDITION,
                    "tenant document resolution requires a configured entity tenant");
            }
            if (!db_) {
                return grpc::Status(grpc::StatusCode::INTERNAL, "storage read failed: database unavailable");
            }

            const std::string direct_key = std::string(collection) + "/" + std::string(key);
            const auto direct = db_->get(direct_key);
            if (!direct) {
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "storage read failed: " + direct.error().message());
            }
            if (direct.value()) {
#if THEMIS_HAS_JSON
                try {
                    const auto document = nlohmann::json::parse(
                        direct.value()->begin(), direct.value()->end());
                    if (!document.is_object()) {
                        throw std::runtime_error("direct document JSON root is not an object");
                    }
                    const auto tenant_it = document.find("tenant_id");
                    if (tenant_it == document.end() ||
                        !tenant_it->is_string() ||
                        tenant_it->get_ref<const std::string&>().empty() ||
                        std::string_view(
                            tenant_it->get_ref<const std::string&>()) !=
                            expected_tenant) {
                        return grpc::Status(
                            grpc::StatusCode::FAILED_PRECONDITION,
                            "stored document tenant does not match the configured tenant");
                    }
                } catch (const nlohmann::json::exception& e) {
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "direct document JSON is corrupt: " + std::string(e.what()));
                } catch (const std::exception& e) {
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "direct document JSON is invalid: " + std::string(e.what()));
                }
                body.assign(direct.value()->begin(), direct.value()->end());
                found = true;
                return grpc::Status::OK;
#else
                return grpc::Status(
                    grpc::StatusCode::INTERNAL,
                    "direct document tenant validation requires JSON support");
#endif
            }

            const std::string entity_key = "entity:" + std::string(collection) + ":" + std::string(key);
            const auto entity = db_->get(entity_key);
            if (!entity) {
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "storage read failed: " + entity.error().message());
            }
            if (!entity.value()) {
                return grpc::Status::OK;
            }

            try {
                const auto decoded =
                    BaseEntity::deserialize(key, *entity.value());
                const auto tenant = decoded.getField("tenant_id");
                if (!tenant || !std::holds_alternative<std::string>(*tenant) ||
                    std::get<std::string>(*tenant).empty() ||
                std::string_view(std::get<std::string>(*tenant)) !=
                    expected_tenant) {
                    return grpc::Status(
                        grpc::StatusCode::FAILED_PRECONDITION,
                        "stored entity tenant does not match the configured tenant");
                }
                body = decoded.toJson();
            } catch (const std::exception& e) {
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "entity deserialization failed: " + std::string(e.what()));
            }
            found = true;
            return grpc::Status::OK;
        }

        // ── Document CRUD ──────────────────────────────────────────────────

        grpc::Status CreateDocument(
            grpc::ServerContext*           ctx,
            const CreateDocumentRequest*   req,
            CreateDocumentResponse*        resp
        ) override {
            return withRpcMetrics("CreateDocument", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:write", identity);
            if (!auth_status.ok()) return auth_status;
            DocumentTransaction transaction;
            const auto txn_status = prepareDocumentTransaction(identity, req->transaction_id(), transaction);
            const auto& active_txn = transaction.txn;
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }

            if (!req->has_document()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("document field is required");
                return grpc::Status::OK;
            }
            const auto& doc = req->document();
            if (doc.collection().empty() || doc.key().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("document.collection and document.key are required");
                return grpc::Status::OK;
            }

            const std::string body(doc.body().begin(), doc.body().end());

            if (active_txn) {
                try {
                    auto entity = BaseEntity::fromJson(doc.key(), body);
                    const auto version_result =
                        active_txn->getEntityVersion(doc.collection(), doc.key());
                    if (!version_result) {
                        return {grpc::StatusCode::INTERNAL,
                                version_result.error().message()};
                    }
                    const auto& version = version_result.value();
                    if (!version) {
                        return {grpc::StatusCode::FAILED_PRECONDITION, "Document version unavailable"};
                    }
                    const auto existing =
                        active_txn->readEntityJson(doc.collection(), doc.key());
                    if (!existing) {
                        return {grpc::StatusCode::INTERNAL,
                                existing.error().message()};
                    }
                    if (existing.value()) {
                        return {grpc::StatusCode::ALREADY_EXISTS, "Document already exists"};
                    }
                    const auto st = active_txn->optimisticPut(doc.collection(), entity, *version);
                    if (!st.ok) {
                        resp->set_success(false);
                        auto* err = resp->mutable_error();
                        err->set_code(static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
                        err->set_message(st.message);
                        return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, st.message);
                    }
                } catch (const std::exception& e) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                    err->set_message(e.what());
                    return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, e.what());
                }

                const auto version_result =
                    active_txn->getEntityVersion(doc.collection(), doc.key());
                if (!version_result) {
                    return {grpc::StatusCode::INTERNAL,
                            version_result.error().message()};
                }
                const auto& version = version_result.value();
                if (!version) return {grpc::StatusCode::INTERNAL, "Document version unavailable"};
                const auto commit = finishDocumentTransaction(transaction);
                if (!commit.ok()) return commit;
                resp->set_success(true);
                resp->set_key(doc.key());
                resp->set_version(*version);
                return grpc::Status::OK;
            }
            return {grpc::StatusCode::INTERNAL, "Transaction unavailable"};
            });
        }

        grpc::Status GetDocument(
            grpc::ServerContext*        ctx,
            const GetDocumentRequest*   req,
            GetDocumentResponse*        resp
        ) override {
            return withRpcMetrics("GetDocument", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) return auth_status;
            std::shared_ptr<TransactionManager::Transaction> active_txn;
            const auto txn_status = resolveActiveTransaction(req->transaction_id(), &active_txn);
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }
            const auto tenant_status = checkTransactionTenant(identity, active_txn);
            if (!tenant_status.ok()) return tenant_status;
            if (!active_txn && !identity.tenant_id.empty()) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Tenant document reads require an active tenant transaction"};
            }

            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("collection and key are required");
                return grpc::Status::OK;
            }

            std::string body = {};

            if (active_txn) {
                auto tx_body = active_txn->readEntityJson(req->collection(), req->key());
                if (!tx_body) {
                    return {grpc::StatusCode::INTERNAL,
                            tx_body.error().message()};
                }
                if (!tx_body.value()) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(404);
                    err->set_message("document not found");
                    return grpc::Status::OK;
                }
                body = std::move(tx_body.value().value());
            } else {
                bool found = false;
                const auto read_status = resolveTenantDocumentBody(
                    entity_tenant_id_, req->collection(), req->key(), body, found);
                if (!read_status.ok()) {
                    resp->set_success(false);
                    return read_status;
                }
                if (!found) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(404);
                    err->set_message("document not found");
                    return grpc::Status::OK;
                }
            }

            resp->set_success(true);
            auto* doc = resp->mutable_document();
            doc->set_collection(req->collection());
            doc->set_key(req->key());
            doc->set_body(body.data(),body.size());
            return grpc::Status::OK;
            });
        }

        grpc::Status UpdateDocument(
            grpc::ServerContext*           ctx,
            const UpdateDocumentRequest*   req,
            UpdateDocumentResponse*        resp
        ) override {
            return withRpcMetrics("UpdateDocument", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:write", identity);
            if (!auth_status.ok()) return auth_status;
            DocumentTransaction transaction;
            const auto txn_status = prepareDocumentTransaction(identity, req->transaction_id(), transaction);
            const auto& active_txn = transaction.txn;
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }

            if (!req->has_document()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("document field is required");
                return grpc::Status::OK;
            }
            const auto& doc = req->document();
            if (doc.collection().empty() || doc.key().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("document.collection and document.key are required");
                return grpc::Status::OK;
            }

            const std::string body(doc.body().begin(), doc.body().end());
            if (doc.version() < 0) {
                return {grpc::StatusCode::INVALID_ARGUMENT, "Document version must be non-negative"};
            }

            if (active_txn) {
                try {
                    auto entity = BaseEntity::fromJson(doc.key(), body);
                    const auto version_result =
                        active_txn->getEntityVersion(doc.collection(), doc.key());
                    if (!version_result) {
                        return {grpc::StatusCode::INTERNAL,
                                version_result.error().message()};
                    }
                    const auto& version = version_result.value();
                    if (!version) return {grpc::StatusCode::FAILED_PRECONDITION, "Document version unavailable"};
                    if (doc.version() > 0 && *version != static_cast<uint64_t>(doc.version())) {
                        return {grpc::StatusCode::ABORTED, "Stale document version"};
                    }
                    if (!req->create_if_missing()) {
                        const auto existing =
                            active_txn->readEntityJson(
                                doc.collection(), doc.key());
                        if (!existing) {
                            return {grpc::StatusCode::INTERNAL,
                                    existing.error().message()};
                        }
                        if (!existing.value()) {
                            return {grpc::StatusCode::NOT_FOUND,
                                    "Document not found"};
                        }
                    }
                    const auto st = active_txn->optimisticPut(doc.collection(), entity, *version);
                    if (!st.ok) {
                        resp->set_success(false);
                        auto* err = resp->mutable_error();
                        err->set_code(static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
                        err->set_message(st.message);
                        return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, st.message);
                    }
                } catch (const std::exception& e) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                    err->set_message(e.what());
                    return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, e.what());
                }

                const auto version_result =
                    active_txn->getEntityVersion(doc.collection(), doc.key());
                if (!version_result) {
                    return {grpc::StatusCode::INTERNAL,
                            version_result.error().message()};
                }
                const auto& version = version_result.value();
                if (!version) return {grpc::StatusCode::INTERNAL, "Document version unavailable"};
                const auto commit = finishDocumentTransaction(transaction);
                if (!commit.ok()) return commit;
                resp->set_success(true);
                resp->set_key(doc.key());
                resp->set_version(*version);
                return grpc::Status::OK;
            }
            return {grpc::StatusCode::INTERNAL, "Transaction unavailable"};
            });
        }

        grpc::Status DeleteDocument(
            grpc::ServerContext*           ctx,
            const DeleteDocumentRequest*   req,
            DeleteDocumentResponse*        resp
        ) override {
            return withRpcMetrics("DeleteDocument", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:write", identity);
            if (!auth_status.ok()) return auth_status;
            DocumentTransaction transaction;
            const auto txn_status = prepareDocumentTransaction(identity, req->transaction_id(), transaction);
            const auto& active_txn = transaction.txn;
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }

            if (req->collection().empty() || req->key().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("collection and key are required");
                return grpc::Status::OK;
            }

            if (req->expected_version() < 0) {
                return {grpc::StatusCode::INVALID_ARGUMENT, "Expected version must be non-negative"};
            }

            if (active_txn) {
                const auto version_result =
                    active_txn->getEntityVersion(req->collection(), req->key());
                if (!version_result) {
                    return {grpc::StatusCode::INTERNAL,
                            version_result.error().message()};
                }
                const auto& version = version_result.value();
                if (!version) return {grpc::StatusCode::FAILED_PRECONDITION, "Document version unavailable"};
                if (req->expected_version() > 0 &&
                    *version != static_cast<uint64_t>(req->expected_version())) {
                    return {grpc::StatusCode::ABORTED, "Stale document version"};
                }
                const auto st = active_txn->optimisticErase(req->collection(), req->key(), *version);
                if (!st.ok) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
                    err->set_message(st.message);
                    return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, st.message);
                }
                const auto commit = finishDocumentTransaction(transaction);
                if (!commit.ok()) return commit;
                resp->set_success(true);
                return grpc::Status::OK;
            }
            return {grpc::StatusCode::INTERNAL, "Transaction unavailable"};
            });
        }

        // ── Batch operations ───────────────────────────────────────────────

        grpc::Status BatchWrite(
            grpc::ServerContext*       ctx,
            const BatchWriteRequest*   req,
            BatchWriteResponse*        resp
        ) override {
            return withRpcMetrics("BatchWrite", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:write", identity);
            if (!auth_status.ok()) return auth_status;
            DocumentTransaction transaction;
            const auto txn_status = prepareDocumentTransaction(identity, req->transaction_id(), transaction);
            const auto& active_txn = transaction.txn;
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }

            // Reject oversized batches before allocating any per-item resources.
            if (req->upserts_size() + req->deletes_size() > kMaxBatchItems) {
                return grpc::Status(
                    grpc::StatusCode::RESOURCE_EXHAUSTED,
                    "batch exceeds maximum of " + std::to_string(kMaxBatchItems) + " items; "
                    "split the request into smaller batches");
            }

            int upserted = 0;
            int deleted  = 0;
            bool all_ok  = true;
            std::string failure_message;
            auto failure_finalization =
                TransactionManager::FinalizationOutcome::NotAttempted;

            for (const auto& doc : req->upserts()) {
                const std::string body(doc.body().begin(), doc.body().end());
                if (active_txn) {
                    try {
                        if (doc.collection().empty() || doc.key().empty() || doc.version() < 0) {
                            all_ok = false;
                            failure_message = "Invalid document key or version";
                            break;
                        }
                        auto entity = BaseEntity::fromJson(doc.key(), body);
                        const auto version_result =
                            active_txn->getEntityVersion(doc.collection(), doc.key());
                        if (!version_result) {
                            all_ok = false;
                            failure_message = version_result.error().message();
                            break;
                        }
                        const auto& version = version_result.value();
                        if (!version || (doc.version() > 0 &&
                            *version != static_cast<uint64_t>(doc.version()))) {
                            all_ok = false;
                            failure_message = "Document version unavailable or stale";
                            break;
                        }
                        auto st = active_txn->optimisticPut(doc.collection(), entity, *version);
                        if (st.ok) {
                            ++upserted;
                        } else {
                            all_ok = false;
                            failure_message = st.message;
                            failure_finalization = st.finalization_outcome;
                            break;
                        }
                    } catch (const std::exception& e) {
                        all_ok = false;
                        failure_message = std::string("invalid document JSON: ") + e.what();
                        break;
                    }
                }
            }

            for (const auto& del_key : req->deletes()) {
                if (active_txn && !all_ok) {
                    break;
                }
                if (active_txn) {
                    // Batch delete keys use the canonical "collection/key" form.
                    const auto sep = del_key.find('/');
                    if (sep == std::string::npos || sep == 0 || sep + 1 >= del_key.size()) {
                        all_ok = false;
                        failure_message = "delete key must use collection/key form";
                        break;
                    }
                    const std::string collection = del_key.substr(0, sep);
                    const std::string key = del_key.substr(sep + 1);
                    auto st = active_txn->eraseEntity(collection, key);
                    if (st.ok) {
                        ++deleted;
                    } else {
                        all_ok = false;
                        failure_message = st.message;
                        failure_finalization = st.finalization_outcome;
                        break;
                    }
                }
            }

            if (active_txn && !all_ok) {
                bool rollback_confirmed =
                    failure_finalization ==
                        TransactionManager::FinalizationOutcome::RolledBack ||
                    failure_finalization ==
                        TransactionManager::FinalizationOutcome::CommitFailedRolledBack;
                if (!rollback_confirmed) {
                    rollback_confirmed =
                        active_txn->rollbackOutcome() ==
                        TransactionManager::RollbackOutcome::RolledBack;
                }

                upserted = 0;
                deleted = 0;
                resp->set_success(false);
                resp->set_upserted_count(0);
                resp->set_deleted_count(0);
                auto* err = resp->mutable_error();
                err->set_code(207);
                err->set_message(
                    rollback_confirmed
                        ? "transaction aborted; all staged transaction operations "
                          "were rolled back: " + failure_message
                        : "transaction failed and rollback was not confirmed; storage "
                          "outcome is unknown: " + failure_message);
                return grpc::Status::OK;
            }

            const auto commit = finishDocumentTransaction(transaction);
            if (!commit.ok()) return commit;
            resp->set_success(all_ok);
            resp->set_upserted_count(upserted);
            resp->set_deleted_count(deleted);
            if (!all_ok) {
                const int expected = req->upserts_size() + req->deletes_size();
                const int done     = upserted + deleted;
                auto* err = resp->mutable_error();
                err->set_code(207);
                err->set_message("partial failure: " + std::to_string(done) +
                                 "/" + std::to_string(expected) +
                                 " operations succeeded");
            }
            return grpc::Status::OK;
            });
        }

        grpc::Status BatchRead(
            grpc::ServerContext*      ctx,
            const BatchReadRequest*   req,
            BatchReadResponse*        resp
        ) override {
            return withRpcMetrics("BatchRead", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) return auth_status;
            std::shared_ptr<TransactionManager::Transaction> active_txn;
            const auto txn_status = resolveActiveTransaction(req->transaction_id(), &active_txn);
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }
            const auto tenant_status = checkTransactionTenant(identity, active_txn);
            if (!tenant_status.ok()) return tenant_status;
            if (!active_txn && !identity.tenant_id.empty()) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Tenant document reads require an active tenant transaction"};
            }

            // Reject oversized key lists before allocating any per-item resources.
            if (req->keys_size() > kMaxBatchItems) {
                return grpc::Status(
                    grpc::StatusCode::RESOURCE_EXHAUSTED,
                    "batch exceeds maximum of " + std::to_string(kMaxBatchItems) + " keys; "
                    "split the request into smaller batches");
            }

            for (const auto& key : req->keys()) {
                std::string body = {};

                bool found = false;
                if (active_txn) {
                    auto tx_body = active_txn->readEntityJson(req->collection(), key);
                    if (!tx_body) {
                        resp->clear_documents();
                        resp->clear_missing_keys();
                        resp->set_success(false);
                        return {grpc::StatusCode::INTERNAL,
                                tx_body.error().message()};
                    }
                    if (tx_body.value()) {
                        body = std::move(tx_body.value().value());
                        found = true;
                    }
                } else {
                    const auto read_status = resolveTenantDocumentBody(
                        entity_tenant_id_, req->collection(), key, body, found);
                    if (!read_status.ok()) {
                        resp->clear_documents();
                        resp->clear_missing_keys();
                        resp->set_success(false);
                        return read_status;
                    }
                }

                if (found) {
                    auto* doc = resp->add_documents();
                    doc->set_collection(req->collection());
                    doc->set_key(key);
                    doc->set_body(body.data(),body.size());
                } else {
                    resp->add_missing_keys(key);
                }
            }

            resp->set_success(true);
            return grpc::Status::OK;
            });
        }

        // ── AQL ────────────────────────────────────────────────────────────

        grpc::Status ExecuteAQL(
            grpc::ServerContext*       ctx,
            const AQLQueryRequest*     req,
            AQLQueryResponse*          resp
        ) override {
            return withRpcMetrics("ExecuteAQL", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                resp->set_success(false);
                return auth_status;
            }
            if (req->query().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("query string is required");
                return grpc::Status::OK;
            }

            const auto collection = aqlReadCollection(req->query());
            if (!collection) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message(
                    "AQL gRPC reads currently accept only FOR <var> IN <collection> RETURN <var>");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "AQL collection references cannot be safely enumerated"};
            }
            const auto resource_status =
                authorizeCollectionRead(identity, *collection);
            if (!resource_status.ok()) {
                resp->set_success(false);
                return resource_status;
            }

            const auto txn_status = resolveActiveTransaction(req->transaction_id(), nullptr);
            if (!txn_status.ok()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(txn_status.error_code()));
                err->set_message(txn_status.error_message());
                return txn_status;
            }

            if (!aql_engine_) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(501);
                err->set_message("AQL execution requires an AQLEngine; "
                                 "wire one in via ThemisDBGrpcServiceFactory");
                return grpc::Status(grpc::StatusCode::UNIMPLEMENTED,
                                    "AQL engine not wired into this service instance");
            }

            // Borrowed ServerContext is polled synchronously; no worker thread.
            const auto request_context = makeRequestContext(ctx);
            if (request_context.shouldStop()) {
                return stopGrpcAql(request_context.stopReason(), resp);
            }

            auto stop_reason = themis::query::StopReason::None;
            auto result = aql_engine_->execute(req->query(), "{}", request_context, stop_reason);
            if (stop_reason != themis::query::StopReason::None) {
                // Result (success or error) is discarded; nothing partial is surfaced.
                return stopGrpcAql(stop_reason, resp);
            }
            if (request_context.shouldStop()) {
                return stopGrpcAql(request_context.stopReason(), resp);
            }
            if (!result) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                const auto status = mapThemisErrorToGrpcStatus(result.error());
                err->set_code(static_cast<int>(status.error_code()));
                err->set_message(status.error_message());
                return status;
            }

            resp->set_success(true);
            // Poll between rows; on stop all rows are cleared.
            const auto stopped = [&]() -> bool {
                return request_context.shouldStop();
            };
#if THEMIS_HAS_JSON
            try {
                const auto json = nlohmann::json::parse(*result);
                if (stopped()) {
                    return stopGrpcAql(request_context.stopReason(), resp);
                }
                if (json.is_array()) {
                    for (const auto& element : json) {
                        if (stopped()) {
                            return stopGrpcAql(request_context.stopReason(), resp);
                        }
                        auto* row = resp->add_rows();
                        row->set_data(element.dump());
                        row->set_has_more(false);
                    }
                } else {
                    auto* row = resp->add_rows();
                    row->set_data(*result);
                    row->set_has_more(false);
                }
            } catch (...) {
                // Fall back to raw payload when response is not valid JSON.
                resp->clear_rows();
                if (stopped()) {
                    return stopGrpcAql(request_context.stopReason(), resp);
                }
                auto* row = resp->add_rows();
                row->set_data(*result);
                row->set_has_more(false);
            }
#else
            auto* row = resp->add_rows();
            row->set_data(*result);
            row->set_has_more(false);
#endif
            if (stopped()) {
                return stopGrpcAql(request_context.stopReason(), resp);
            }
            return grpc::Status::OK;
            });
        }

        // ── StreamAQL (server-side streaming) ─────────────────────────────

        grpc::Status StreamAQL(
            grpc::ServerContext*                  ctx,
            const AQLQueryRequest*                req,
            grpc::ServerWriter<AQLRow>*           writer
        ) override {
            return withRpcMetrics("StreamAQL", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                return auth_status;
            }
            if (req->query().empty()) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "query string is required");
            }

            const auto collection = aqlReadCollection(req->query());
            if (!collection) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "AQL collection references cannot be safely enumerated"};
            }
            const auto resource_status =
                authorizeCollectionRead(identity, *collection);
            if (!resource_status.ok()) {
                return resource_status;
            }

            const auto txn_status = resolveActiveTransaction(req->transaction_id(), nullptr);
            if (!txn_status.ok()) {
                return txn_status;
            }

            if (!aql_engine_) {
                return grpc::Status(grpc::StatusCode::UNIMPLEMENTED,
                                    "AQL engine not wired into this service instance; "
                                    "inject one via ThemisDBGrpcServiceFactory");
            }

            const auto request_context = makeRequestContext(ctx);
            if (request_context.shouldStop()) {
                return aqlStopStatus(request_context.stopReason());
            }

            auto stop_reason = themis::query::StopReason::None;
            auto result = aql_engine_->execute(req->query(), "{}", request_context, stop_reason);
            if (stop_reason != themis::query::StopReason::None) {
                return aqlStopStatus(stop_reason);
            }
            if (request_context.shouldStop()) {
                return aqlStopStatus(request_context.stopReason());
            }
            if (!result) {
                return mapThemisErrorToGrpcStatus(result.error());
            }

            const auto write_failed = grpc::Status(
                grpc::StatusCode::CANCELLED, "AQL stream write failed");
            const auto write_failure_status = [&]() {
                const auto reason = request_context.stopReason();
                return reason == themis::query::StopReason::None
                    ? write_failed
                    : aqlStopStatus(reason);
            };

            // Stream each element of the JSON result array as a separate row.
#if THEMIS_HAS_JSON
            nlohmann::json json;
            bool is_json = true;
            try {
                json = nlohmann::json::parse(*result);
            } catch (const nlohmann::json::parse_error&) {
                is_json = false;  // Not JSON; emit as-is in a single row
            }
            if (request_context.shouldStop()) {
                return aqlStopStatus(request_context.stopReason());
            }
            if (is_json && json.is_array()) {
                for (const auto& element : json) {
                    if (request_context.shouldStop()) {
                        return aqlStopStatus(request_context.stopReason());
                    }
                    AQLRow row;
                    row.set_data(element.dump());
                    if (!writer->Write(row)) {
                        return write_failure_status();
                    }
                }
            } else {
                AQLRow row;
                row.set_data(*result);
                if (!writer->Write(row)) {
                    return write_failure_status();
                }
            }
#else
            // JSON library not available; emit entire result as one row
            AQLRow row;
            row.set_data(*result);
            if (!writer->Write(row)) {
                return write_failure_status();
            }
#endif
            if (request_context.shouldStop()) {
                return aqlStopStatus(request_context.stopReason());
            }
            return grpc::Status::OK;
            });
        }

        // ── Vector search ──────────────────────────────────────────────────

        grpc::Status VectorSearch(
            grpc::ServerContext*           ctx,
            const VectorSearchRequest*     req,
            VectorSearchResponse*          resp
        ) override {
            return withRpcMetrics("VectorSearch", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                resp->set_success(false);
                return auth_status;
            }
            const auto resource_status =
                authorizeCollectionRead(identity, req->collection());
            if (!resource_status.ok()) {
                resp->set_success(false);
                return resource_status;
            }
            const auto request_context = makeRequestContext(ctx);
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }

            if (!req->has_query_vector() ||
                req->query_vector().values_size() == 0) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("query_vector is required");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "query_vector is required"};
            }

            if (req->fetch_docs()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("fetch_docs is not supported for scoped vector search");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "fetch_docs is not supported"};
            }
            if (req->ef_search() != 0) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("ef_search overrides are not supported");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "client ef_search override is not permitted"};
            }
            if (req->k() < 0 || req->k() > 1000) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("k must be zero (default 10) or in [1, 1000]");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "k is outside the supported range"};
            }
            const auto k = req->k() == 0 ? 10u : static_cast<uint32_t>(req->k());

            std::shared_ptr<themis::IVectorIndex> provider;
            try {
                provider = vector_reader_
                    ? vector_reader_->resolve(entity_tenant_id_, req->collection())
                    : nullptr;
            } catch (const std::exception&) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider resolution failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider resolution failed"};
            }
            if (!provider) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(
                    static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
                err->set_message("scoped vector provider is not configured");
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "scoped vector provider is not configured"};
            }
            themis::VectorSearchOutcome outcome;
            try {
                if (req->query_vector().values_size() !=
                    static_cast<int>(provider->getDimension())) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(
                        static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                    err->set_message(
                        "query_vector dimension does not match the scoped index");
                    return {grpc::StatusCode::INVALID_ARGUMENT,
                            "query_vector dimension does not match the scoped index"};
                }
                for (const float value : req->query_vector().values()) {
                    if (!std::isfinite(value)) {
                        resp->set_success(false);
                        auto* err = resp->mutable_error();
                        err->set_code(
                            static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                        err->set_message("query_vector values must be finite");
                        return {grpc::StatusCode::INVALID_ARGUMENT,
                                "query_vector values must be finite"};
                    }
                }

                if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                    return stop;
                }
                std::vector<float> query_vector(
                    req->query_vector().values().begin(),
                    req->query_vector().values().end());
                outcome = provider->search(
                    query_vector, k, nullptr, request_context);
            } catch (const std::exception&) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider failed"};
            } catch (...) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider failed"};
            }
            if (auto stop = stopGrpcSearch(outcome.stop_reason, resp); !stop.ok()) {
                return stop;
            }
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            if (outcome.provider_error) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message(*outcome.provider_error);
                return {grpc::StatusCode::UNAVAILABLE,
                        *outcome.provider_error};
            }

            resp->clear_hits();
            resp->set_success(true);
            for (const auto& result : outcome.results) {
                auto* hit = resp->add_hits();
                hit->set_collection(req->collection());
                hit->set_key(result.primary_key);
                hit->set_score(result.distance);
            }
            return grpc::Status::OK;
            });
        }

        grpc::Status FilteredVectorSearch(
            grpc::ServerContext*                  ctx,
            const FilteredVectorSearchRequest*    req,
            VectorSearchResponse*                 resp
        ) override {
            return withRpcMetrics("FilteredVectorSearch", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                resp->set_success(false);
                return auth_status;
            }
            const auto resource_status =
                authorizeCollectionRead(identity, req->collection());
            if (!resource_status.ok()) {
                resp->set_success(false);
                return resource_status;
            }
            const auto request_context = makeRequestContext(ctx);
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }

            if (!req->has_query_vector() ||
                req->query_vector().values_size() == 0) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("query_vector is required");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "query_vector is required"};
            }

            if (req->fetch_docs()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("fetch_docs is not supported for scoped vector search");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "fetch_docs is not supported"};
            }
            if (req->ef_search() != 0) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("ef_search overrides are not supported");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "client ef_search override is not permitted"};
            }
            if (req->k() < 0 || req->k() > 1000) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message("k must be zero (default 10) or in [1, 1000]");
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "k is outside the supported range"};
            }
            const auto k = req->k() == 0 ? 10u : static_cast<uint32_t>(req->k());

#if THEMIS_HAS_JSON
            std::string filter_error;
            auto evaluator = ScopedAttributeFilterEvaluator::build(
                *req, filter_error);
            if (!evaluator) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                err->set_message(filter_error);
                return {grpc::StatusCode::INVALID_ARGUMENT, filter_error};
            }
#else
            resp->set_success(false);
            auto* unsupported = resp->mutable_error();
            unsupported->set_code(
                static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
            unsupported->set_message(
                "filtered vector search requires JSON evaluator support");
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "filtered vector search requires JSON evaluator support"};
#endif

            std::shared_ptr<themis::IVectorIndex> provider;
            try {
                provider = vector_reader_
                    ? vector_reader_->resolve(entity_tenant_id_, req->collection())
                    : nullptr;
            } catch (const std::exception&) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider resolution failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider resolution failed"};
            }
            if (!provider) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(
                    static_cast<int>(grpc::StatusCode::FAILED_PRECONDITION));
                err->set_message("scoped vector provider is not configured");
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "scoped vector provider is not configured"};
            }

            themis::VectorSearchOutcome outcome;
            try {
                if (req->query_vector().values_size() !=
                    static_cast<int>(provider->getDimension())) {
                    resp->set_success(false);
                    auto* err = resp->mutable_error();
                    err->set_code(
                        static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                    err->set_message(
                        "query_vector dimension does not match the scoped index");
                    return {grpc::StatusCode::INVALID_ARGUMENT,
                            "query_vector dimension does not match the scoped index"};
                }
                for (const float value : req->query_vector().values()) {
                    if (!std::isfinite(value)) {
                        resp->set_success(false);
                        auto* err = resp->mutable_error();
                        err->set_code(
                            static_cast<int>(grpc::StatusCode::INVALID_ARGUMENT));
                        err->set_message("query_vector values must be finite");
                        return {grpc::StatusCode::INVALID_ARGUMENT,
                                "query_vector values must be finite"};
                    }
                }

                if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                    return stop;
                }
                std::vector<float> query_vector(
                    req->query_vector().values().begin(),
                    req->query_vector().values().end());
                outcome = provider->search(
                    query_vector, k, &*evaluator, request_context);
            } catch (const std::exception&) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider failed"};
            } catch (...) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message("scoped vector provider failed");
                return {grpc::StatusCode::UNAVAILABLE,
                        "scoped vector provider failed"};
            }
            if (auto stop = stopGrpcSearch(outcome.stop_reason, resp); !stop.ok()) {
                return stop;
            }
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            if (outcome.provider_error) {
                resp->set_success(false);
                resp->clear_hits();
                auto* err = resp->mutable_error();
                err->set_code(static_cast<int>(grpc::StatusCode::UNAVAILABLE));
                err->set_message(*outcome.provider_error);
                return {grpc::StatusCode::UNAVAILABLE,
                        *outcome.provider_error};
            }

            resp->clear_hits();
            resp->set_success(true);
            for (const auto& result : outcome.results) {
                auto* hit = resp->add_hits();
                hit->set_collection(req->collection());
                hit->set_key(result.primary_key);
                hit->set_score(result.distance);
            }
            return grpc::Status::OK;
            });
        }

        grpc::Status HybridSearch(
            grpc::ServerContext*       ctx,
            const HybridSearchRequest* req,
            HybridSearchResponse*      resp
        ) override {
            return withRpcMetrics("HybridSearch", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                resp->set_success(false);
                return auth_status;
            }
            const auto request_context = makeRequestContext(ctx);
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }

            const auto resource_status =
                authorizeCollectionRead(identity, req->collection());
            if (!resource_status.ok()) {
                resp->set_success(false);
                return resource_status;
            }

            const bool has_dense = req->has_dense_vector();
            const bool has_sparse = !req->sparse_query().empty();
            const auto fail = [&](grpc::StatusCode code,
                                  const std::string& message) {
                resp->set_success(false);
                resp->clear_hits();
                auto* error = resp->mutable_error();
                error->set_code(static_cast<int>(code));
                error->set_message(message);
                return grpc::Status(code, message);
            };

            if (!has_dense && !has_sparse) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "at least one dense or sparse component is required");
            }
            if (req->k() < 0 || req->k() > 1000) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "k must be zero (default 10) or in [1, 1000]");
            }
            if (!std::isfinite(req->alpha()) ||
                req->alpha() < 0.0f || req->alpha() > 1.0f) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "alpha must be finite and in [0, 1]");
            }
            const uint32_t k =
                req->k() == 0 ? 10u : static_cast<uint32_t>(req->k());
            // Proto3 cannot distinguish an omitted alpha from explicit zero.
            // Preserve the established 0 => 0.5 default convention.
            const float alpha =
                req->alpha() == 0.0f ? 0.5f : req->alpha();

            if (has_dense && req->dense_vector().values_size() == 0) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "dense_vector must contain values");
            }
            for (const float value : req->dense_vector().values()) {
                if (!std::isfinite(value)) {
                    return fail(grpc::StatusCode::INVALID_ARGUMENT,
                                "dense_vector values must be finite");
                }
            }
            if (has_dense && req->fetch_docs()) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "fetch_docs is not supported for dense hybrid search");
            }
            if (has_sparse && !isValidCollectionName(req->collection())) {
                return fail(grpc::StatusCode::INVALID_ARGUMENT,
                            "invalid collection name: must match [a-zA-Z_][a-zA-Z0-9_]*");
            }

            std::shared_ptr<themis::IVectorIndex> provider;
            themis::VectorSearchOutcome dense_outcome;
            if (has_dense) {
                try {
                    provider = vector_reader_
                        ? vector_reader_->resolve(
                            entity_tenant_id_, req->collection())
                        : nullptr;
                } catch (const std::exception&) {
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "scoped vector provider resolution failed");
                } catch (...) {
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "scoped vector provider resolution failed");
                }
                if (!provider) {
                    return fail(grpc::StatusCode::FAILED_PRECONDITION,
                                "scoped vector provider is not configured");
                }

                try {
                    if (req->dense_vector().values_size() !=
                        static_cast<int>(provider->getDimension())) {
                        return fail(
                            grpc::StatusCode::INVALID_ARGUMENT,
                            "dense_vector dimension does not match the scoped index");
                    }
                    if (auto stop = stopGrpcSearch(request_context, resp);
                        !stop.ok()) {
                        return stop;
                    }
                    const std::vector<float> query(
                        req->dense_vector().values().begin(),
                        req->dense_vector().values().end());
                    dense_outcome =
                        provider->search(query, k, nullptr, request_context);
                } catch (const std::exception&) {
                    if (auto stop = stopGrpcSearch(request_context, resp);
                        !stop.ok()) {
                        return stop;
                    }
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "scoped vector provider failed");
                } catch (...) {
                    if (auto stop = stopGrpcSearch(request_context, resp);
                        !stop.ok()) {
                        return stop;
                    }
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "scoped vector provider failed");
                }
                if (auto stop = stopGrpcSearch(
                        dense_outcome.stop_reason, resp);
                    !stop.ok()) {
                    return stop;
                }
                if (auto stop = stopGrpcSearch(request_context, resp);
                    !stop.ok()) {
                    return stop;
                }
                if (dense_outcome.provider_error) {
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                *dense_outcome.provider_error);
                }
            }

            if (has_sparse && !aql_engine_) {
                return fail(grpc::StatusCode::UNIMPLEMENTED,
                            "sparse hybrid search requires an AQL engine");
            }

            if (req->fetch_docs() && !db_) {
                return fail(grpc::StatusCode::INTERNAL,
                            "storage read failed: database unavailable");
            }

            struct FusedHit {
                double score = 0.0;
            };
            std::unordered_map<std::string, FusedHit> fused;
            std::unordered_map<std::string, bool> dense_seen;
            std::unordered_map<std::string, std::string> hydrated_documents;
            for (std::size_t rank = 0;
                 rank < dense_outcome.results.size(); ++rank) {
                const auto& result = dense_outcome.results[rank];
                if (result.primary_key.empty()) {
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "scoped vector provider returned an empty key");
                }
                if (!dense_seen.emplace(result.primary_key, true).second) {
                    continue;
                }
                fused[result.primary_key].score +=
                    static_cast<double>(alpha) /
                    static_cast<double>(rank + 1);
                if (dense_seen.size() >= k) {
                    break;
                }
            }

            // Sparse component (AQL full-text via engine).
            // Collection name is an AQL identifier (validated above); the query
            // string is embedded inside a single-quoted literal (escaped below).
            if (has_sparse) {
                const std::string aql =
                    "FOR doc IN " + req->collection() +
                    " FILTER FULLTEXT(doc.text, '" + aqlEscape(req->sparse_query()) + "')"
                    " LIMIT " + std::to_string(k) + " RETURN doc";
                themis::query::StopReason sparse_stop = themis::query::StopReason::None;
                std::optional<themis::Result<std::string>> result;
                try {
                    result = aql_engine_->execute(
                        aql, "{}", request_context, sparse_stop);
                } catch (const std::exception&) {
                    if (auto stop = stopGrpcSearch(request_context, resp);
                        !stop.ok()) {
                        return stop;
                    }
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "sparse hybrid AQL search failed");
                } catch (...) {
                    if (auto stop = stopGrpcSearch(request_context, resp);
                        !stop.ok()) {
                        return stop;
                    }
                    return fail(grpc::StatusCode::UNAVAILABLE,
                                "sparse hybrid AQL search failed");
                }
                if (auto stop = stopGrpcSearch(sparse_stop, resp); !stop.ok()) {
                    return stop;
                }
                if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                    return stop;
                }
                if (!*result) {
                    resp->set_success(false);
                    resp->clear_hits();
                    const auto status =
                        mapThemisErrorToGrpcStatus(result->error());
                    auto* error = resp->mutable_error();
                    error->set_code(
                        static_cast<int>(status.error_code()));
                    error->set_message(status.error_message());
                    return status;
                }
#if THEMIS_HAS_JSON
                try {
                    const auto json = nlohmann::json::parse(**result);
                    const nlohmann::json* rows = nullptr;
                    if (json.is_array()) {
                        rows = &json;
                    } else if (json.is_object()) {
                        const auto rows_it = json.find("results");
                        if (rows_it != json.end() && rows_it->is_array()) {
                            rows = &*rows_it;
                        }
                    }
                    if (!rows) {
                        return fail(grpc::StatusCode::INTERNAL,
                                    "sparse hybrid AQL result has no result array");
                    }
                    if (rows->size() > k) {
                        return fail(grpc::StatusCode::INTERNAL,
                                    "sparse hybrid AQL result exceeds requested k");
                    }
                    std::unordered_map<std::string, bool> sparse_seen;
                    for (std::size_t rank = 0;
                         rank < rows->size(); ++rank) {
                        const auto& element = (*rows)[rank];
                        if (!element.is_object()) {
                            return fail(grpc::StatusCode::INTERNAL,
                                        "sparse hybrid AQL result contains a non-object");
                        }
                        const auto key_it = element.find("_key");
                        if (key_it == element.end() ||
                            !key_it->is_string() ||
                            key_it->get_ref<const std::string&>().empty()) {
                            return fail(grpc::StatusCode::INTERNAL,
                                        "sparse hybrid AQL result contains an invalid key");
                        }
                        const auto key = key_it->get<std::string>();
                        if (req->fetch_docs()) {
                            const auto tenant_it = element.find("tenant_id");
                            if (tenant_it == element.end() ||
                                !tenant_it->is_string() ||
                                tenant_it->get_ref<const std::string&>() !=
                                    entity_tenant_id_) {
                                return fail(
                                    grpc::StatusCode::FAILED_PRECONDITION,
                                    "sparse hybrid result tenant does not match the configured tenant");
                            }
                            std::string body;
                            bool found = false;
                            const auto read_status =
                                resolveTenantDocumentBody(
                                    entity_tenant_id_, req->collection(),
                                    key, body, found);
                            if (!read_status.ok()) {
                                return fail(
                                    read_status.error_code(),
                                    read_status.error_message());
                            }
                            if (!found) {
                                body = element.dump();
                            }
                            hydrated_documents.emplace(key, std::move(body));
                        }
                        if (sparse_seen.emplace(key, true).second) {
                            fused[key].score +=
                                static_cast<double>(1.0f - alpha) /
                                static_cast<double>(rank + 1);
                        }
                        if (auto stop = stopGrpcSearch(request_context, resp);
                            !stop.ok()) {
                            return stop;
                        }
                    }
                } catch (const nlohmann::json::exception&) {
                    return fail(grpc::StatusCode::INTERNAL,
                                "sparse hybrid AQL result is malformed");
                }
#else
                return fail(
                    grpc::StatusCode::FAILED_PRECONDITION,
                    "sparse hybrid search requires JSON result support");
#endif
            }

            std::vector<std::pair<std::string, double>> ordered;
            ordered.reserve(fused.size());
            for (auto& entry : fused) {
                ordered.emplace_back(entry.first, entry.second.score);
            }
            std::sort(
                ordered.begin(), ordered.end(),
                [](const auto& lhs, const auto& rhs) {
                    if (lhs.second != rhs.second) {
                        return lhs.second > rhs.second;
                    }
                    return lhs.first < rhs.first;
                });
            if (ordered.size() > k) {
                ordered.resize(k);
            }

            resp->clear_hits();
            resp->set_success(true);
            for (const auto& [key, score] : ordered) {
                if (auto stop = stopGrpcSearch(request_context, resp);
                    !stop.ok()) {
                    return stop;
                }
                auto* hit = resp->add_hits();
                hit->set_collection(req->collection());
                hit->set_key(key);
                hit->set_score(static_cast<float>(score));
                if (req->fetch_docs()) {
                    const auto document_it = hydrated_documents.find(key);
                    if (document_it != hydrated_documents.end()) {
                        hit->set_document(
                            document_it->second.data(),
                            document_it->second.size());
                    }
                }
            }

            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            return grpc::Status::OK;
            });
        }

        grpc::Status FullTextSearch(
            grpc::ServerContext*           ctx,
            const FullTextSearchRequest*   req,
            FullTextSearchResponse*        resp
        ) override {
            return withRpcMetrics("FullTextSearch", [&]() -> grpc::Status {
            AuthMiddleware::VerifiedIdentity identity;
            const auto auth_status = authorizeDocument(ctx, "data:read", identity);
            if (!auth_status.ok()) {
                resp->set_success(false);
                return auth_status;
            }
            const auto request_context = makeRequestContext(ctx);
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            if (!aql_engine_) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(501);
                err->set_message("full-text search requires an AQL engine; "
                                 "wire one in via ThemisDBGrpcServiceFactory");
                return grpc::Status(grpc::StatusCode::UNIMPLEMENTED,
                                    "AQL engine not wired into this service instance");
            }

            if (req->query().empty() || req->collection().empty()) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("query and collection are required");
                return grpc::Status::OK;
            }

            // Validate the collection name used as an AQL identifier.
            if (!isValidCollectionName(req->collection())) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                err->set_code(400);
                err->set_message("invalid collection name: must match [a-zA-Z_][a-zA-Z0-9_]*");
                return grpc::Status::OK;
            }

            const auto resource_status =
                authorizeCollectionRead(identity, req->collection());
            if (!resource_status.ok()) {
                resp->set_success(false);
                return resource_status;
            }
            const auto fail = [&](grpc::StatusCode code,
                                  const std::string& message) {
                resp->set_success(false);
                resp->clear_hits();
                auto* error = resp->mutable_error();
                error->set_code(static_cast<int>(code));
                error->set_message(message);
                return grpc::Status(code, message);
            };
            if (req->fetch_docs() && entity_tenant_id_.empty()) {
                return fail(
                    grpc::StatusCode::FAILED_PRECONDITION,
                    "document fetch requires a configured entity tenant");
            }
            if (req->fetch_docs() && !db_) {
                return fail(
                    grpc::StatusCode::INTERNAL,
                    "storage read failed: database unavailable");
            }

            const int limit = req->max_results() > 0 ? req->max_results() : 10;
            // Collection name is a validated AQL identifier; query is embedded
            // inside a single-quoted AQL literal and escaped accordingly.
            const std::string aql =
                "FOR doc IN " + req->collection() +
                " FILTER FULLTEXT(doc.text, '" + aqlEscape(req->query()) + "')"
                " LIMIT " + std::to_string(limit) + " RETURN doc";

            themis::query::StopReason stop_reason = themis::query::StopReason::None;
            auto result = aql_engine_->execute(aql, "{}", request_context, stop_reason);
            if (auto stop = stopGrpcSearch(stop_reason, resp); !stop.ok()) {
                return stop;
            }
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            if (!result) {
                resp->set_success(false);
                auto* err = resp->mutable_error();
                const auto status = mapThemisErrorToGrpcStatus(result.error());
                err->set_code(static_cast<int>(status.error_code()));
                err->set_message(status.error_message());
                return status;
            }

            resp->set_success(true);
#if THEMIS_HAS_JSON
            try {
                const auto json = nlohmann::json::parse(*result);
                const nlohmann::json* rows = nullptr;
                if (json.is_array()) {
                    rows = &json;
                } else if (json.is_object()) {
                    const auto rows_it = json.find("results");
                    if (rows_it != json.end() && rows_it->is_array()) {
                        rows = &*rows_it;
                    }
                }
                if (rows != nullptr) {
                    for (const auto& element : *rows) {
                        if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                            return stop;
                        }
                        auto* h = resp->add_hits();
                        h->set_collection(req->collection());
                        if (!element.is_object()) {
                            if (req->fetch_docs()) {
                                return fail(
                                    grpc::StatusCode::INTERNAL,
                                    "full-text AQL result contains a non-object");
                            }
                            continue;
                        }
                        const auto key_it = element.find("_key");
                        if (key_it == element.end() ||
                            !key_it->is_string() ||
                            key_it->get_ref<const std::string&>().empty()) {
                            if (req->fetch_docs()) {
                                return fail(
                                    grpc::StatusCode::INTERNAL,
                                    "full-text AQL result contains an invalid key");
                            }
                            continue;
                        }
                        h->set_key(key_it->get<std::string>());
                        if (req->fetch_docs()) {
                            const auto tenant_it = element.find("tenant_id");
                            if (tenant_it == element.end() ||
                                !tenant_it->is_string() ||
                                tenant_it->get_ref<const std::string&>() !=
                                    entity_tenant_id_) {
                                return fail(
                                    grpc::StatusCode::FAILED_PRECONDITION,
                                    "full-text result tenant does not match the configured tenant");
                            }
                            std::string body;
                            bool found = false;
                            const auto read_status =
                                resolveTenantDocumentBody(
                                    entity_tenant_id_, req->collection(),
                                    key_it->get_ref<const std::string&>(),
                                    body, found);
                            if (!read_status.ok()) {
                                return fail(
                                    read_status.error_code(),
                                    read_status.error_message());
                            }
                            if (found) {
                                h->set_document(body.data(), body.size());
                            } else {
                                const auto aql_document = element.dump();
                                h->set_document(
                                    aql_document.data(), aql_document.size());
                            }
                        }
                    }
                }
            } catch (const nlohmann::json::exception& e) {
                if (req->fetch_docs()) {
                    return fail(
                        grpc::StatusCode::INTERNAL,
                        "full-text AQL result is malformed: " +
                            std::string(e.what()));
                }
                // AQL engine returned non-JSON (or malformed JSON) – pass through
                // in degraded mode and log so that engine issues are diagnosable.
                THEMIS_WARN("ThemisDBGrpcService: FullTextSearch – AQL result is not "
                            "valid JSON ({}); degraded mode, no hits emitted", e.what());
            }
#endif
            if (auto stop = stopGrpcSearch(request_context, resp); !stop.ok()) {
                return stop;
            }
            return grpc::Status::OK;
            });
        }

        // ── Health ─────────────────────────────────────────────────────────

        grpc::Status HealthCheck(
            grpc::ServerContext*         /*ctx*/,
            const HealthCheckRequest*    req,
            HealthCheckResponse*         resp
        ) override {
            return withRpcMetrics("HealthCheck", [&]() -> grpc::Status {
            resp->set_status(HealthCheckResponse::HEALTHY);
            resp->set_message("ThemisDB gRPC service is running");

            auto now = std::chrono::steady_clock::now();
            auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                now - start_time_).count();
            resp->set_uptime_seconds(uptime);

            if (req->include_details()) {
                (*resp->mutable_details())["storage"]  = db_           ? "ok" : "unavailable";
                (*resp->mutable_details())["txn_mgr"]  = txn_mgr_      ? "ok" : "unavailable";
                (*resp->mutable_details())["aql"]      = aql_engine_    ? "ok" : "not wired";
                (*resp->mutable_details())["vector"]   = vector_reader_ ? "ok" : "not wired";
            }

            return grpc::Status::OK;
            });
        }

    private:
        std::shared_ptr<RocksDBWrapper>              db_;
        std::shared_ptr<TransactionManager>          txn_mgr_;
        std::shared_ptr<AuthMiddleware>              auth_;
        std::shared_ptr<themis::IQueryEngine>  aql_engine_;
        std::shared_ptr<themis::server::ScopedVectorReaderResolver> vector_reader_;
        themis::PolicyEngine*                         policy_engine_; // borrowed
        std::string                                   entity_tenant_id_;
        std::chrono::steady_clock::time_point        start_time_;

#ifdef THEMIS_HAS_PROMETHEUS
        std::shared_ptr<prometheus::Registry>        prom_registry_;
        prometheus::Family<prometheus::Counter>*     grpc_requests_family_{nullptr};
        std::unordered_map<std::string, prometheus::Counter*> grpc_request_counters_;
        std::mutex                                   grpc_metrics_mutex_;
#endif
    }; // class ServiceImpl

    ServiceImpl service_;

#endif // THEMIS_HAS_API_GRPC
};

// ============================================================================
// ThemisDBGrpcService – public interface
// ============================================================================

ThemisDBGrpcService::ThemisDBGrpcService(
    std::shared_ptr<RocksDBWrapper>     db,
    std::shared_ptr<TransactionManager> txn_mgr,
    std::shared_ptr<AuthMiddleware> auth)
    : db_(std::move(db))
    , txn_mgr_(std::move(txn_mgr))
    , auth_(std::move(auth))
{
    buildImpl();
}

ThemisDBGrpcService::ThemisDBGrpcService(
    std::shared_ptr<RocksDBWrapper>                  db,
    std::shared_ptr<TransactionManager>              txn_mgr,
    std::shared_ptr<themis::IQueryEngine>      aql_engine,
    std::shared_ptr<themis::server::ScopedVectorReaderResolver> vector_reader,
    std::shared_ptr<AuthMiddleware> auth,
    themis::PolicyEngine* policy_engine,
    std::string entity_tenant_id)
    : db_(std::move(db))
    , txn_mgr_(std::move(txn_mgr))
    , auth_(std::move(auth))
    , aql_engine_(std::move(aql_engine))
    , vector_reader_(std::move(vector_reader))
    , policy_engine_(policy_engine)
    , entity_tenant_id_(std::move(entity_tenant_id))
{
    buildImpl();
}

/**
 * @brief Build Impl.
 * @details Calls: THEMIS_WARN(), lock(), fn(), THEMIS_ERROR(), what().
 */
void ThemisDBGrpcService::buildImpl() {
#if THEMIS_HAS_API_GRPC
    impl_ = std::make_unique<Impl>(
        db_, txn_mgr_, aql_engine_, vector_reader_, auth_,
        policy_engine_, entity_tenant_id_);
#else
    // STUB/SIMULATION NOTE:
    // Purpose: Allow ThemisDBGrpcService to be constructed and linked without
    //   the generated protobuf/gRPC stub files for themisdb.proto.  The
    //   service instance is null; service() returns nullptr so the gRPC server
    //   omits this service from its handler list.
    // Activation: THEMIS_HAS_API_GRPC == 0 (default when protoc has not been
    //   run against proto/themisdb.proto, or when themisdb.grpc.pb.h is not
    //   on the include path).
    // Production Delta: ThemisDBService is completely absent from the gRPC
    //   server; gRPC clients receive UNIMPLEMENTED for every method.  Document
    //   reads/writes, transaction operations, and vector search are inaccessible
    //   via the primary gRPC API surface.
    // Removal Plan: Run `cmake -DTHEMIS_ENABLE_GRPC=ON` with protoc installed;
    //   themisdb.grpc.pb.{h,cc} will be generated and THEMIS_HAS_API_GRPC set
    //   to 1.  This #else block becomes dead code.
    // Roadmap ref: src/api/FUTURE_ENHANCEMENTS.md §"gRPC API Service Activation"
    THEMIS_WARN("ThemisDBGrpcService: themisdb.grpc.pb.h not found; "
                "service will be a no-op until protoc generates the stubs");

    // Try injected accessor (for non-proto builds wiring an external service).
    ServiceFn fn;
    {
        std::shared_ptr<themis::api::ThemisDBGrpcService::ServiceFn> fn_ptr;
        {
            std::lock_guard<std::mutex> lock(g_api_grpc_service_fn_mutex);
            fn_ptr = g_api_grpc_service_fn;
        }
        if (fn_ptr) {
            fn = *fn_ptr;
        }
    }
    if (fn) {
        try {
            service_ptr_ = fn();
        } catch (const std::exception& e) {
            THEMIS_ERROR("ThemisDBGrpcService: service callback failed: {}", e.what());
            service_ptr_ = nullptr;
        } catch (const std::string&) {
            THEMIS_ERROR("ThemisDBGrpcService: service callback failed: unknown error");
            service_ptr_ = nullptr;
        } catch (const char*) {
            THEMIS_ERROR("ThemisDBGrpcService: service callback failed: unknown error");
            service_ptr_ = nullptr;
        }
    }
#endif
}

ThemisDBGrpcService::~ThemisDBGrpcService() = default;

/**
 * @brief Set Service Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void ThemisDBGrpcService::setServiceFn(ServiceFn fn) {
    std::lock_guard<std::mutex> lock(g_api_grpc_service_fn_mutex);
    g_api_grpc_service_fn = fn ? std::make_shared<ServiceFn>(std::move(fn))
                               : std::shared_ptr<ServiceFn>{};
}

#ifdef THEMIS_HAS_PROMETHEUS
/**
 * @brief Set Prometheus Registry.
 * @param[in] registry Input parameter.
 * @details Calls: std::move(), else().
 */
void ThemisDBGrpcService::setPrometheusRegistry(std::shared_ptr<prometheus::Registry> registry) {
#if THEMIS_HAS_API_GRPC
    if (impl_) {
        impl_->setPrometheusRegistry(std::move(registry));
    }
#else
    (void)registry;
#endif
}
#endif

/**
 * @brief Service.
 * @return Pointer to the result.
 * @details Calls: get().
 */
void* ThemisDBGrpcService::service() {
#if THEMIS_HAS_API_GRPC
    return impl_ ? static_cast<void*>(impl_->get()) : nullptr;
#else
    return service_ptr_;
#endif
}

} // namespace api
} // namespace themis
