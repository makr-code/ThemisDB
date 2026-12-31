/**
 * @file query_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Ensure correct WinSock include order on Windows
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <stdexcept>
#include <windows.h>
#endif

// Windows macros undefine - MUST be before any includes
#ifdef FAILURE
#undef FAILURE
#endif

#include "server/query_api_handler.h"
#include "server/policy_engine.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "query/query_engine.h"
#include "query/query_optimizer.h"
#include "query/aql_parser.h"
#include "query/aql_runner.h"
#include "query/aql_translator.h"
#include "query/query_resource_limits.h"
#include "query/terminal_outcome.h"
#include "analytics/automl.h"
#include "analytics/model_artifact_store.h"
#include "llm/llm_interaction_store.h"
#include "prompt_engineering/prompt_manager.h"
#include "cache/semantic_cache.h"
#include "server/auth_middleware.h"
#include "server/chunked_response_writer.h"
#include "server/group_decryption_guard.h"
#include "security/encryption.h"
#include "security/pki_key_provider.h"
#include "metadata/index_recommender.h"
#include "metadata/statistics_collector.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/hkdf_helper.h"
#include "utils/input_validator.h"
#include "utils/cursor.h"
#include "utils/type_conversion.h"
#include "utils/uuid.h"

#include <queue>
#include <ctime>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <ostream>
#include <streambuf>
#include <unordered_map>

namespace themis {
namespace server {

using json = nlohmann::json;

namespace {

class ModelArtifactServingLease final {
public:
    using Store = themisdb::analytics::ModelArtifactStore;

    ModelArtifactServingLease(
        std::shared_ptr<Store> store,
        themisdb::analytics::ModelArtifactIdentity identity,
        int64_t ttl_ms)
        : store_(std::move(store))
        , identity_(std::move(identity))
        , lease_id_("query-" + ::utils::generate_uuid_v4())
        , status_(store_->acquireServingLease(identity_, lease_id_, ttl_ms)) {
    }

    ModelArtifactServingLease(const ModelArtifactServingLease&) = delete;
    ModelArtifactServingLease& operator=(
        const ModelArtifactServingLease&) = delete;

    ~ModelArtifactServingLease() {
        if (status_ == Store::ServingLeaseStatus::Acquired ||
            status_ == Store::ServingLeaseStatus::Renewed) {
            (void)store_->releaseServingLease(identity_, lease_id_);
        }
    }

    [[nodiscard]] Store::ServingLeaseStatus status() const noexcept {
        return status_;
    }

private:
    std::shared_ptr<Store> store_;
    themisdb::analytics::ModelArtifactIdentity identity_;
    std::string lease_id_;
    Store::ServingLeaseStatus status_;
};

std::optional<std::vector<uint8_t>> checkedQueryApiRead(
    RocksDBWrapper& storage, std::string_view key) {
    auto read = storage.get(key);
    if (!read) {
        throw std::runtime_error(
            "Query API storage read failed: " + read.error().message());
    }
    return std::move(read.value());
}

struct ResponseSizeLimitExceeded {};

constexpr uint64_t kMaxAqlAutoMLArtifactBytes = 10ull * 1024ull * 1024ull;
constexpr std::string_view kAutoMLArtifactReadScope = "analytics:artifacts:read";

struct AutoMLQueryUsage {
    bool found{false};
    bool valid{true};
    size_t call_count{0};
    std::string model_id;
    std::string immutable_version;
};

bool hasAstType(const nlohmann::json& node, const char* type) {
    if (!node.is_object()) {
        return false;
    }
    const auto it = node.find("type");
    return it != node.end() && it->is_string() && *it == type;
}

void inspectAutoMLCalls(const nlohmann::json& node, AutoMLQueryUsage& usage) {
    if (node.is_object()) {
        const auto duplicates = node.find("duplicate_keys");
        if (hasAstType(node, "object_construct") &&
            duplicates != node.end() && duplicates->is_boolean() &&
            duplicates->get<bool>()) {
            usage.valid = false;
        }
        if (hasAstType(node, "function_call")) {
            const auto name = node.find("name");
            auto function_name = name != node.end() && name->is_string()
                ? name->get<std::string>() : std::string{};
            std::transform(function_name.begin(), function_name.end(),
                function_name.begin(), [](unsigned char ch) {
                    return static_cast<char>(std::toupper(ch));
                });
            if (function_name == "AUTOML_PREDICT") {
                usage.found = true;
                ++usage.call_count;
                const auto arguments = node.find("arguments");
                if (arguments == node.end() || !arguments->is_array() ||
                    arguments->size() != 3 ||
                    !hasAstType((*arguments)[0], "literal") ||
                    !(*arguments)[0].contains("value") ||
                    !(*arguments)[0]["value"].is_string() ||
                    !hasAstType((*arguments)[1], "literal") ||
                    !(*arguments)[1].contains("value") ||
                    !(*arguments)[1]["value"].is_string()) {
                    usage.valid = false;
                } else {
                    const auto model_id = (*arguments)[0]["value"].get<std::string>();
                    const auto version = (*arguments)[1]["value"].get<std::string>();
                    if ((!usage.model_id.empty() &&
                         (usage.model_id != model_id ||
                          usage.immutable_version != version)) ||
                        model_id.empty() || version.empty()) {
                        usage.valid = false;
                    } else {
                        usage.model_id = model_id;
                        usage.immutable_version = version;
                    }
                }
            }
        }
        for (const auto& [key, value] : node.items()) {
            (void)key;
            inspectAutoMLCalls(value, usage);
        }
    } else if (node.is_array()) {
        for (const auto& value : node) {
            inspectAutoMLCalls(value, usage);
        }
    }
}

AutoMLQueryUsage inspectAutoMLQuery(const themis::query::Query& query) {
    AutoMLQueryUsage usage;
    for (const auto& let : query.let_nodes) {
        if (let.expression) {
            inspectAutoMLCalls(let.expression->toJSON(), usage);
        }
    }
    AutoMLQueryUsage all_query_calls;
    inspectAutoMLCalls(query.toJSON(), all_query_calls);
    usage.found = usage.found || all_query_calls.found;
    if (all_query_calls.call_count != usage.call_count) {
        usage.valid = false;
    }
    return usage;
}

class BoundedResponseBuffer final : public std::streambuf {
public:
    explicit BoundedResponseBuffer(size_t limit) : limit_(limit) {}

    std::string take() { return std::move(buffer_); }

protected:
    int_type overflow(int_type ch) override {
        if (traits_type::eq_int_type(ch, traits_type::eof())) {
            return traits_type::not_eof(ch);
        }
        if (buffer_.size() == limit_) {
            throw ResponseSizeLimitExceeded{};
        }
        buffer_.push_back(traits_type::to_char_type(ch));
        return ch;
    }

    std::streamsize xsputn(const char* data, std::streamsize count) override {
        const auto size = static_cast<size_t>(count);
        if (size > limit_ - buffer_.size()) {
            throw ResponseSizeLimitExceeded{};
        }
        buffer_.append(data, size);
        return count;
    }

private:
    size_t limit_;
    std::string buffer_;
};

} // namespace

struct QueryExecStatus {
    bool ok = 0;
    std::string message;
    errors::ErrorCode code = errors::ErrorCode::ERR_UNKNOWN;

    /**
     * @brief OK.
     * @return Return value.
     * @details Implements OK without additional internal calls.
     */
    static QueryExecStatus OK() {
        return QueryExecStatus{true, "", errors::ErrorCode::ERR_UNKNOWN};
    }
};

static http::status queryErrorStatus(errors::ErrorCode code) {
    switch (code) {
        case errors::ErrorCode::ERR_QUERY_CANCELLED:
        case errors::ErrorCode::ERR_STORAGE_CANCELLED:
            return static_cast<http::status>(499);
        case errors::ErrorCode::ERR_QUERY_TIMEOUT:
        case errors::ErrorCode::ERR_STORAGE_TIMEOUT:
            return http::status::request_timeout;
        case errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED:
        case errors::ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED:
            return http::status::payload_too_large;
        case errors::ErrorCode::ERR_STORAGE_NOT_OPEN:
        case errors::ErrorCode::ERR_STORAGE_CLOSING:
        case errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED:
        case errors::ErrorCode::ERR_STORAGE_PERMISSION_DENIED:
        case errors::ErrorCode::ERR_STORAGE_DISK_FULL:
        case errors::ErrorCode::ERR_STORAGE_IO_ERROR:
        case errors::ErrorCode::ERR_STORAGE_BACKEND_ERROR:
        case errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED:
            return http::status::service_unavailable;
        case errors::ErrorCode::ERR_STORAGE_CORRUPTION:
            return http::status::internal_server_error;
        default:
            return http::status::bad_request;
    }
}

static std::string queryErrorBody(const Error& error, http::status status) {
    const auto outcome = query::terminalOutcomeFromError(error);
    return nlohmann::json{
        {"error", true},
        {"message", error.context()},
        {"status_code", static_cast<int>(status)},
        {"error_code", static_cast<int>(error.code())},
        {"terminal_outcome", query::terminalOutcomeName(outcome)},
        {"truncated", outcome == query::TerminalOutcome::TruncatedByCap}
    }.dump();
}

static Error fulltextQueryError(
    const SecondaryIndexManager::Status& status,
    std::string_view operation) {
    if (status.storage_error) {
        return Error(status.storage_error->code(),
                     std::string(operation) + ": " +
                         status.storage_error->context());
    }
    return Error(
        status.outcome == SecondaryIndexManager::Status::Outcome::Unavailable
            ? errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED
            : errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
        std::string(operation) + ": " + status.message);
}

/**
 * @brief Portable time conversion helpers (static)
 * @param[in] tmin Input parameter.
 * @return Return value.
 * @details Calls: _mkgmtime(), timegm().
 */
static inline time_t portable_mkgmtime_impl(std::tm const* tmin) {
#ifdef _WIN32
    return _mkgmtime(const_cast<std::tm*>(tmin));
#else
    return timegm(const_cast<std::tm*>(tmin));
#endif
}

/**
 * @brief Portable gmtime r impl.
 * @param[in] t Input parameter.
 * @param[in,out] out Input/output parameter.
 * @details Calls: gmtime_s(), gmtime_r().
 */
static inline void portable_gmtime_r_impl(const time_t* t, std::tm* out) {
#ifdef _WIN32
    gmtime_s(out, t);
#else
    gmtime_r(t, out);
#endif
}

static inline bool nearly_equal(double lhs, double rhs,
                                double abs_epsilon = 1e-12,
                                double rel_epsilon = 1e-9) {
    const double diff = std::fabs(lhs - rhs);
    if (diff <= abs_epsilon) {
        return true;
    }
    const double scale = std::max(std::fabs(lhs), std::fabs(rhs));
    return diff <= (scale * rel_epsilon);
}

QueryApiHandler::QueryApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index,
    std::shared_ptr<FieldEncryption> field_encryption,
    std::shared_ptr<KeyProvider> key_provider,
    std::shared_ptr<SemanticCache> semantic_cache,
    std::shared_ptr<LLMInteractionStore> llm_store,
    std::shared_ptr<themis::prompt_engineering::PromptManager> prompt_manager,
    std::shared_ptr<::themis::AuthMiddleware> auth,
    bool feature_llm_query_enhancement,
    bool feature_llm_store,
    size_t full_scan_entry_limit,
    size_t max_rows,
    size_t max_memory_bytes,
    std::string tenant_id,
    bool trusted_single_tenant_mode,
    themis::PolicyEngine* policy_engine
)
    : storage_(std::move(storage))
    , secondary_index_(std::move(secondary_index))
    , graph_index_(std::move(graph_index))
    , field_encryption_(std::move(field_encryption))
    , key_provider_(std::move(key_provider))
    , semantic_cache_(std::move(semantic_cache))
    , llm_store_(std::move(llm_store))
    , prompt_manager_(std::move(prompt_manager))
    , auth_(std::move(auth))
    , tenant_id_(std::move(tenant_id))
    , trusted_single_tenant_mode_(trusted_single_tenant_mode)
    , policy_engine_(policy_engine)
    , feature_llm_query_enhancement_(feature_llm_query_enhancement)
    , feature_llm_store_(feature_llm_store)
    , full_scan_entry_limit_(full_scan_entry_limit)
    , max_rows_(max_rows)
    , max_memory_bytes_(max_memory_bytes)
{
}

// Helper methods implementations
/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> QueryApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    nlohmann::json error_body = {
        {"error", true},
        {"message", message},
        {"status_code", static_cast<int>(status)}
    };
    return makeResponse(status, error_body.dump(), req);
}

/**
 * @brief Make Response.
 * @param[in] status Input parameter.
 * @param[in] body Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: version(), set(), keep_alive(), body(), prepare_payload().
 */
http::response<http::string_body> QueryApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    res.prepare_payload();
    return res;
}

/**
 * @brief Apply Masking.
 * @param[in] entities Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 */
nlohmann::json QueryApiHandler::applyMasking(
    const nlohmann::json& entities,
    const http::request<http::string_body>& req)
{
    auto masking_policy = std::atomic_load_explicit(&masking_policy_, std::memory_order_acquire);
    if (!masking_policy) {
        return entities;
    }
    auto auth_ctx = extractAuthContext(req);
    if (!entities.is_array()) {
        return masking_policy->maskResultSet(entities, auth_ctx.groups);
    }

    auto structured = entities;
    std::vector<std::size_t> serialized_indices;
    for (std::size_t i = 0; i < structured.size(); ++i) {
        if (!structured[i].is_string()) {
            continue;
        }
        auto value = nlohmann::json::parse(
            structured[i].get_ref<const std::string&>(), nullptr, false);
        if (value.is_object() || value.is_array()) {
            structured[i] = std::move(value);
            serialized_indices.push_back(i);
        }
    }
    auto masked = masking_policy->maskResultSet(structured, auth_ctx.groups);
    for (const auto i : serialized_indices) {
        masked[i] = masked[i] == structured[i] ? entities[i] : nlohmann::json(masked[i].dump());
    }
    return masked;
}

static nlohmann::json canonicalizeAqlProjectionValue(
    const nlohmann::json& value) {
    if (value.is_boolean()) {
        return value.get<bool>() ? std::string{"true"} : std::string{"false"};
    }
    if (value.is_array()) {
        if (std::all_of(value.begin(), value.end(),
                        [](const nlohmann::json& item) {
                            return item.is_string();
                        })) {
            return value;
        }
        return nullptr;
    }
    if (value.is_object()) {
        nlohmann::json object = nlohmann::json::object();
        for (auto it = value.begin(); it != value.end(); ++it) {
            object[it.key()] = canonicalizeAqlProjectionValue(it.value());
        }
        return object;
    }
    return value;
}

/**
 * @brief Implementation extracted from http_server.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details cpp (lines 5950-6222) Calls: isEnabled(), std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), setStatus().
 */
http::response<http::string_body> QueryApiHandler::handleQuery(
    const http::request<http::string_body>& req
) {
    return handleQuery(req, query::RequestContext{});
}

http::response<http::string_body> QueryApiHandler::handleQuery(
    const http::request<http::string_body>& req,
    const query::RequestContext& incoming_context
) {
    const auto request_context =
        incoming_context.withFullScanEntryLimit(full_scan_entry_limit_);
    if (auth_ && auth_->isEnabled()) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(req, "data:read", "query", path_only)) {
          return *resp;
        }
    }
    auto span = Tracer::startSpan("POST /query");
    if (!storage_ || !secondary_index_) {
        span.setStatus(false, "query_dependencies_unavailable");
        const Error error(
            errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
            "Query service dependencies are not available");
        const auto status = http::status::service_unavailable;
        return makeResponse(status, queryErrorBody(error, status), req);
    }
    
    try {
        auto body = json::parse(req.body());
        constexpr uint32_t kMaxQueryTimeoutMs = 120000;

        uint32_t timeout_ms = 0;
        if (body.contains("timeout_ms")) {
            if (!body["timeout_ms"].is_number_unsigned()) {
                span.setStatus(false, "Invalid timeout_ms");
                return makeErrorResponse(http::status::bad_request,
                    "'timeout_ms' must be an unsigned integer", req);
            }
            timeout_ms = body["timeout_ms"].get<uint32_t>();
            if (timeout_ms > kMaxQueryTimeoutMs) {
                span.setStatus(false, "timeout_ms too large");
                return makeErrorResponse(http::status::bad_request,
                    "'timeout_ms' exceeds maximum of " + std::to_string(kMaxQueryTimeoutMs) + " ms", req);
            }
        }

        const auto query_context = timeout_ms == 0
            ? request_context
            : request_context.child(std::chrono::milliseconds(timeout_ms));
        enum class TimeoutSource { None, Server, Body, Cancelled };
        auto timeout_source = TimeoutSource::None;
        auto isTimedOut = [&]() {
            if (request_context.shouldStop()) {
                timeout_source = request_context.stopReason() == query::StopReason::Cancelled
                    ? TimeoutSource::Cancelled
                    : TimeoutSource::Server;
                return true;
            }
            if (timeout_ms != 0 && query_context.isDeadlineExceeded()) {
                timeout_source = TimeoutSource::Body;
                return true;
            }
            timeout_source = TimeoutSource::None;
            return false;
        };
        auto timeoutResponse = [&]() {
            if (timeout_source == TimeoutSource::Cancelled) {
                span.setStatus(false, "query cancelled");
                const Error error(errors::ErrorCode::ERR_QUERY_CANCELLED,
                                  "query request was cancelled");
                const auto status = static_cast<http::status>(499);
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            if (timeout_source == TimeoutSource::Server) {
                span.setStatus(false, "query request deadline");
                const Error error(errors::ErrorCode::ERR_QUERY_TIMEOUT,
                                  "query request deadline exceeded");
                const auto status = http::status::gateway_timeout;
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            span.setStatus(false, "query timeout");
            const Error error(errors::ErrorCode::ERR_QUERY_TIMEOUT,
                              "query exceeded timeout of " +
                                  std::to_string(timeout_ms) + " ms");
            const auto status = http::status::request_timeout;
            return makeResponse(status, queryErrorBody(error, status), req);
        };
        auto stoppedResponse = [&](query::StopReason reason) {
            if (reason == query::StopReason::Cancelled) {
                timeout_source = TimeoutSource::Cancelled;
            } else if (request_context.stopReason() == query::StopReason::DeadlineExceeded) {
                timeout_source = TimeoutSource::Server;
            } else {
                timeout_source = TimeoutSource::Body;
            }
            return timeoutResponse();
        };
        if (isTimedOut()) {
            return timeoutResponse();
        }

        if (!body.contains("table")) {
            span.setStatus(false, "Missing table");
            return makeErrorResponse(http::status::bad_request, "Missing 'table'", req);
        }

        std::string table = body["table"].get<std::string>();

        AuthContext query_auth_context;
        if (auto denied = requireTenantAndCollectionAccess(
                req, "read", table, query_auth_context)) {
            span.setStatus(false, "Query tenant or collection authorization denied");
            return *denied;
        }

        // QW-46 Guard: Fail-closed collection name validation
        {
            utils::InputValidator validator;
            if (!validator.validateStringLength(table, 256) || 
                !validator.validatePathSegment(table)) {
                THEMIS_ERROR("QW-46 Guard: Invalid table name from request; only alphanumeric, underscore, and hyphen allowed; max 256 characters");
                span.setStatus(false, "QW-46 Guard: Invalid table name");
                return makeErrorResponse(http::status::bad_request,
                    "Invalid table name: only alphanumeric, underscore, and hyphen allowed; max 256 characters", req);
            }
        }
        
        span.setAttribute("query.table", table);
         
        std::vector<themis::PredicateEq> preds = {};

        if (body.contains("predicates")) {
            const auto& pred_array = body["predicates"];
            preds.reserve(pred_array.size());
            for (const auto& p : pred_array) {
                if (!p.contains("column") || !p.contains("value")) {
                    span.setStatus(false, "Invalid predicate");
                    return makeErrorResponse(http::status::bad_request, "Each predicate needs 'column' and 'value'", req);
                }
                preds.push_back({p["column"].get<std::string>(), p["value"].get<std::string>()});
            }
        }

        span.setAttribute("query.predicates_count", static_cast<int64_t>(preds.size()));

        // Range predicates (optional)
        std::vector<themis::PredicateRange> rpreds = {};

        if (body.contains("range")) {
            const auto& range_array = body["range"];
            rpreds.reserve(range_array.size());
            for (const auto& r : range_array) {
                if (!r.contains("column")) {
                    return makeErrorResponse(http::status::bad_request, "Each range needs 'column'", req);
                }
                themis::PredicateRange pr;
                pr.column = r["column"].get<std::string>();
                if (r.contains("gte")) {
                  pr.lower = r["gte"].get<std::string>();
                }
                if (r.contains("lte")) {
                  pr.upper = r["lte"].get<std::string>();
                }
                pr.includeLower = true; pr.includeUpper = true;
                if (r.contains("includeLower")) {
                  pr.includeLower = r["includeLower"].get<bool>();
                }
                if (r.contains("includeUpper")) {
                  pr.includeUpper = r["includeUpper"].get<bool>();
                }
                rpreds.push_back(std::move(pr));
            }
        }

        // Optional ORDER BY
        std::optional<themis::OrderBy> orderBy = {};

        if (body.contains("order_by")) {
            const auto& ob = body["order_by"];
            if (!ob.contains("column")) {
              return makeErrorResponse(http::status::bad_request, "order_by requires 'column'", req);
            }
            themis::OrderBy o; o.column = ob["column"].get<std::string>();
            o.desc = ob.contains("desc") ? ob["desc"].get<bool>() : false;
            o.limit = ob.contains("limit") ? ob["limit"].get<size_t>() : 1000;
            orderBy = o;
        }

    bool optimize = body.contains("optimize") ? body["optimize"].get<bool>() : true;
    bool allow_full_scan = body.contains("allow_full_scan") ? body["allow_full_scan"].get<bool>() : false;
    bool explain = body.contains("explain") ? body["explain"].get<bool>() : false;
    std::string ret = body.contains("return") ? body["return"].get<std::string>() : std::string("entities");
    bool decrypt = body.contains("decrypt") ? body["decrypt"].get<bool>() : false;
    bool stream = body.contains("stream") ? body["stream"].get<bool>() : false;

    themis::ConjunctiveQuery q{table, preds, {}, {}, {}, {}};
    q.rangePredicates = std::move(rpreds);
    q.orderBy = orderBy;
    q.fulltextPredicate = {};
    q.spatialPredicate = {};
    struct QueryExecStatus {
        bool ok = false;
        std::string message = {};
        errors::ErrorCode code = errors::ErrorCode::ERR_UNKNOWN;
    };

    auto make_ok_status = []() -> QueryExecStatus {
        return QueryExecStatus{true, "", errors::ErrorCode::ERR_UNKNOWN};
    };
    auto make_error_status = [](const Error& error) -> QueryExecStatus {
        return QueryExecStatus{false, error.context(), error.code()};
    };
        themis::query::QueryEngine engine(*storage_, *secondary_index_);
        auto* stats_collector = stats_collector_.load(std::memory_order_acquire);
        if (stats_collector) {
          engine.setStatisticsCollector(stats_collector);
        }

        if (isTimedOut()) {
            return timeoutResponse();
        }

        // Optional plan/explain info
        std::string exec_mode = {};
        nlohmann::json plan_json;

        if (ret == "count") {
            std::pair<QueryExecStatus, size_t> res = {};

            if (allow_full_scan) {
                exec_mode = "full_scan_fallback";
                query::StopReason stop_reason = query::StopReason::None;
                auto result = engine.executeAndKeysWithFallback(
                    q, optimize, query_context, &stop_reason);
                if (stop_reason != query::StopReason::None) {
                    if (!isTimedOut()) {
                        timeout_source = stop_reason == query::StopReason::Cancelled ||
                                (request_context.hasDeadline() &&
                                 request_context.isDeadlineExceeded())
                            ? TimeoutSource::Server
                            : TimeoutSource::Body;
                    }
                    return stoppedResponse(stop_reason);
                }
                if (isTimedOut()) {
                    return timeoutResponse();
                }
                if (!result) {
                    res = {make_error_status(result.error()), 0};
                } else {
                    res = {make_ok_status(), result.value().size()};
                }
            } else {
                if (optimize) {
                    themis::query::QueryOptimizer opt(*secondary_index_);
                    auto plan = opt.chooseOrderForAndQuery(q);
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto keys_result = opt.executeOptimizedCount(
                        engine, q, plan, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    if (!keys_result) {
                        res = {make_error_status(keys_result.error()), 0};
                    } else {
                        res = {make_ok_status(), *keys_result};
                    }
                    exec_mode = "index_optimized";
                    if (explain) {
                        plan_json["mode"] = exec_mode;
                        plan_json["order"] = nlohmann::json::array();
                        for (const auto& p : plan.orderedPredicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                        plan_json["estimates"] = nlohmann::json::array();
                        for (const auto& d : plan.details) {
                            plan_json["estimates"].push_back({
                                {"column", d.pred.column}, {"value", d.pred.value},
                                {"estimatedCount", d.estimatedCount}, {"capped", d.capped}
                            });
                        }
                    }
                } else {
                    exec_mode = "index_parallel";
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto keys_result = engine.executeAndKeys(q, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    Result<std::size_t> result = keys_result
                        ? Ok(keys_result->size())
                        : Err<std::size_t>(keys_result.error().code(), keys_result.error().message());
                    if (!result) {
                        res = {make_error_status(result.error()), 0};
                    } else {
                        res = {make_ok_status(), *result};
                    }
                    if (explain) {
                        plan_json = {
                            {"mode", exec_mode},
                            {"order", nlohmann::json::array()}
                        };
                        for (const auto& p : q.predicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                    }
                }
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            if (!res.first.ok) {
                span.setStatus(false, res.first.message);
                const Error error(res.first.code, res.first.message);
                const auto status = queryErrorStatus(error.code());
                return makeResponse(status, queryErrorBody(error, status), req);
            }

            span.setAttribute("query.exec_mode", exec_mode);
            span.setAttribute("query.result_count", static_cast<int64_t>(res.second));
            span.setStatus(true);

            json j = {
                {"table", table}, {"count", res.second},
                {"terminal_outcome", "exhausted_complete"},
                {"truncated", false}
            };
            if (explain && !plan_json.is_null()) {
              j["plan"] = plan_json;
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            return makeResponse(http::status::ok, j.dump(), req);
        } else if (ret == "keys") {
            std::pair<QueryExecStatus, std::vector<std::string>> res;
            if (allow_full_scan) {
                exec_mode = "full_scan_fallback";
                query::StopReason stop_reason = query::StopReason::None;
                auto result = engine.executeAndKeysWithFallback(
                    q, optimize, query_context, &stop_reason);
                if (stop_reason != query::StopReason::None) {
                    if (!isTimedOut()) {
                        timeout_source = stop_reason == query::StopReason::Cancelled ||
                                (request_context.hasDeadline() &&
                                 request_context.isDeadlineExceeded())
                            ? TimeoutSource::Server
                            : TimeoutSource::Body;
                    }
                    return stoppedResponse(stop_reason);
                }
                if (isTimedOut()) {
                    return timeoutResponse();
                }
                if (!result) {
                    res = {make_error_status(result.error()), std::vector<std::string>{}};
                } else {
                    res = {make_ok_status(), std::move(*result)};
                }
            } else {
                if (optimize) {
                    themis::query::QueryOptimizer opt(*secondary_index_);
                    auto plan = opt.chooseOrderForAndQuery(q);
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto result = opt.executeOptimizedKeys(
                        engine, q, plan, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    if (!result) {
                        res = {make_error_status(result.error()), std::vector<std::string>{}};
                    } else {
                        res = {make_ok_status(), std::move(*result)};
                    }
                    exec_mode = "index_optimized";
                    if (explain) {
                        plan_json["mode"] = exec_mode;
                        plan_json["order"] = nlohmann::json::array();
                        for (const auto& p : plan.orderedPredicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                        plan_json["estimates"] = nlohmann::json::array();
                        for (const auto& d : plan.details) {
                            plan_json["estimates"].push_back({
                                {"column", d.pred.column}, {"value", d.pred.value},
                                {"estimatedCount", d.estimatedCount}, {"capped", d.capped}
                            });
                        }
                    }
                } else {
                    exec_mode = "index_parallel";
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto result = engine.executeAndKeys(q, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    if (!result) {
                        res = {make_error_status(result.error()), std::vector<std::string>{}};
                    } else {
                        res = {make_ok_status(), std::move(*result)};
                    }
                    if (explain) {
                        plan_json = {
                            {"mode", exec_mode},
                            {"order", nlohmann::json::array()}
                        };
                        for (const auto& p : q.predicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                    }
                }
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            if (!res.first.ok) {
                span.setStatus(false, res.first.message);
                const Error error(res.first.code, res.first.message);
                const auto status = queryErrorStatus(error.code());
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            
            span.setAttribute("query.exec_mode", exec_mode);
            span.setAttribute("query.result_count", static_cast<int64_t>(res.second.size()));
            span.setStatus(true);
            
            json j = {
                {"table", table}, {"count",res.second.size()},
                {"keys", res.second},
                {"terminal_outcome", "exhausted_complete"},
                {"truncated", false}
            };
            if (explain && !plan_json.is_null()) {
              j["plan"] = plan_json;
            }
            if (stream && ChunkedResponseWriter::shouldUseChunkedTransfer(req,res.second.size())) {
                std::vector<nlohmann::json> key_items = {};

                key_items.reserve(res.second.size());
                for (const auto& k : res.second) {
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    key_items.push_back(k);
                }
                ChunkedWriterConfig cfg = {};
                return ChunkedResponseWriter::fromJsonVector(req, http::status::ok, key_items, cfg);
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            return makeResponse(http::status::ok, j.dump(), req);
        } else {
            std::pair<QueryExecStatus, std::vector<themis::BaseEntity>> res;
            if (allow_full_scan) {
                exec_mode = "full_scan_fallback";
                query::StopReason stop_reason = query::StopReason::None;
                auto result = engine.executeAndEntitiesWithFallback(
                    q, optimize, query_context, &stop_reason);
                if (stop_reason != query::StopReason::None) {
                    if (!isTimedOut()) {
                        timeout_source = stop_reason == query::StopReason::Cancelled ||
                                (request_context.hasDeadline() &&
                                 request_context.isDeadlineExceeded())
                            ? TimeoutSource::Server
                            : TimeoutSource::Body;
                    }
                    return stoppedResponse(stop_reason);
                }
                if (isTimedOut()) {
                    return timeoutResponse();
                }
                if (!result) {
                    res = {make_error_status(result.error()), std::vector<themis::BaseEntity>{}};
                } else {
                    res = {make_ok_status(), std::move(*result)};
                }
            } else {
                if (optimize) {
                    themis::query::QueryOptimizer opt(*secondary_index_);
                    auto plan = opt.chooseOrderForAndQuery(q);
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto result = opt.executeOptimizedEntities(
                        engine, q, plan, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    if (!result) {
                        res = {make_error_status(result.error()), std::vector<themis::BaseEntity>{}};
                    } else {
                        res = {make_ok_status(), std::move(*result)};
                    }
                    exec_mode = "index_optimized";
                    if (explain) {
                        plan_json["mode"] = exec_mode;
                        plan_json["order"] = nlohmann::json::array();
                        for (const auto& p : plan.orderedPredicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                        plan_json["estimates"] = nlohmann::json::array();
                        for (const auto& d : plan.details) {
                            plan_json["estimates"].push_back({
                                {"column", d.pred.column}, {"value", d.pred.value},
                                {"estimatedCount", d.estimatedCount}, {"capped", d.capped}
                            });
                        }
                    }
                } else {
                    exec_mode = "index_parallel";
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    query::StopReason stop_reason = query::StopReason::None;
                    auto result = engine.executeAndEntities(q, query_context, &stop_reason);
                    if (stop_reason != query::StopReason::None) {
                        return stoppedResponse(stop_reason);
                    }
                    if (!result) {
                        res = {make_error_status(result.error()), std::vector<themis::BaseEntity>{}};
                    } else {
                        res = {make_ok_status(), std::move(*result)};
                    }
                    if (explain) {
                        plan_json = {
                            {"mode", exec_mode},
                            {"order", nlohmann::json::array()}
                        };
                        for (const auto& p : q.predicates) {
                            plan_json["order"].push_back({{"column", p.column}, {"value", p.value}});
                        }
                    }
                }
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            if (!res.first.ok) {
                span.setStatus(false, res.first.message);
                const Error error(res.first.code, res.first.message);
                const auto status = queryErrorStatus(error.code());
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            
            span.setAttribute("query.exec_mode", exec_mode);
            span.setAttribute("query.result_count", static_cast<int64_t>(res.second.size()));
            span.setStatus(true);
            
            // Serialize entities; optional Entschluesselung basierend auf Schema
            json entities = json::array();
            if (!decrypt) {
                for (const auto& e : res.second) {
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    // Kompatible Rueckgabe: JSON-String je Entity
                    entities.push_back(e.toJson());
                }
            } else {
                // Lade Schema einmal
                nlohmann::json schema;
                try {
                    if (auto schema_bytes = checkedQueryApiRead(
                            *storage_, "config:encryption_schema")) {
                        std::string schema_json(schema_bytes->begin(), schema_bytes->end());
                        schema = nlohmann::json::parse(schema_json);
                    }
                } catch (...) {}
                bool enabled = false;
                std::vector<std::string> fields;
                std::string context_type = "user";
                nlohmann::json coll_encryption = nlohmann::json::object();
                if (!schema.is_null() && schema.contains("collections") && schema["collections"].contains(table)) {
                    auto coll = schema["collections"][table];
                    enabled = coll.contains("encryption") && coll["encryption"].value("enabled", false);
                    if (coll.contains("encryption") &&
                        coll["encryption"].is_object()) {
                        coll_encryption = coll["encryption"];
                    }
                    if (enabled && coll["encryption"].contains("fields")) {
                        const auto& fields_array = coll["encryption"]["fields"];
                        fields.reserve(fields_array.size());
                        for (auto& f : fields_array) {
                          if (f.is_string()) fields.push_back(f.get<std::string>());
                        }
                        context_type = coll["encryption"].value("context_type", "user");
                    }
                }
                const auto& auth_ctx = query_auth_context;
                std::string user_ctx =
                    auth_ctx.user_id.empty() ? "anonymous" : auth_ctx.user_id;
                auto pki = std::dynamic_pointer_cast<themis::security::PKIKeyProvider>(key_provider_);

                std::vector<nlohmann::json> decoded_results;
                std::vector<std::string> unparsed_results;
                std::vector<bool> parsed_results;
                decoded_results.reserve(res.second.size());
                unparsed_results.reserve(res.second.size());
                parsed_results.reserve(res.second.size());
                for (const auto& entity : res.second) {
                    const auto serialized = entity.toJson();
                    try {
                        decoded_results.push_back(
                            nlohmann::json::parse(serialized));
                        unparsed_results.emplace_back();
                        parsed_results.push_back(true);
                    } catch (...) {
                        decoded_results.emplace_back();
                        unparsed_results.push_back(serialized);
                        parsed_results.push_back(false);
                    }
                }

                std::vector<std::unordered_map<std::string, std::string>>
                    result_field_groups(decoded_results.size());
                if (enabled && context_type == "group") {
                    if (!pki) {
                        return makeErrorResponse(
                            http::status::service_unavailable,
                            "Group field decryption is unavailable",
                            req);
                    }
                    for (size_t result_index = 0;
                         result_index < decoded_results.size();
                         ++result_index) {
                        if (!parsed_results[result_index]) {
                            return makeErrorResponse(
                                http::status::not_found,
                                "Group-protected query result is unavailable",
                                req);
                        }
                        const auto& obj = decoded_results[result_index];
                        for (const auto& field : fields) {
                            if (!obj.contains(field + "_enc") ||
                                !obj[field + "_enc"].is_boolean() ||
                                !obj[field + "_enc"].get<bool>()) {
                                continue;
                            }
                            const auto preflight =
                                detail::preflightGroupDecryption(
                                    coll_encryption, field, obj,
                                    auth_ctx.groups);
                            if (preflight.failure ==
                                detail::GroupDecryptionPreflightFailure::NotFound) {
                                return makeErrorResponse(
                                    http::status::not_found,
                                    "Group field context is unavailable",
                                    req);
                            }
                            if (preflight.failure ==
                                detail::GroupDecryptionPreflightFailure::Forbidden) {
                                return makeErrorResponse(
                                    http::status::forbidden,
                                    "Verified group access is required",
                                    req);
                            }
                            result_field_groups[result_index].emplace(
                                field, preflight.group);
                        }
                    }
                }

                std::unordered_map<std::string, std::vector<uint8_t>> group_deks;
                for (const auto& field_groups : result_field_groups) {
                    for (const auto& [field, group] : field_groups) {
                        (void)field;
                        if (group_deks.contains(group)) {
                            continue;
                        }
                        try {
                            auto existing_gdek =
                                pki->getExistingGroupDEK(group);
                            if (!existing_gdek) {
                                return makeErrorResponse(
                                    http::status::not_found,
                                    "Group field-encryption key was not found",
                                    req);
                            }
                            group_deks.emplace(
                                group, std::move(*existing_gdek));
                        } catch (const std::exception& e) {
                            THEMIS_WARN("Group DEK lookup failed: {}", e.what());
                            return makeErrorResponse(
                                http::status::service_unavailable,
                                "Group field-encryption key is unavailable",
                                req);
                        }
                    }
                }

                for (size_t result_index = 0;
                     result_index < res.second.size();
                     ++result_index) {
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    if (!parsed_results[result_index]) {
                        entities.push_back(unparsed_results[result_index]);
                        continue;
                    }
                    nlohmann::json& obj = decoded_results[result_index];
                    if (enabled) {
                        for (const auto& f : fields) {
                            if (isTimedOut()) {
                                return timeoutResponse();
                            }
                            if (!obj.contains(f + "_enc") || !obj.contains(f + "_encrypted")) {
                              continue;
                            }
                            bool encFlag = false; try { encFlag = obj[f + "_enc"].get<bool>(); } catch (...) { encFlag = false; }
                            if (!encFlag) {
                              continue;
                            }
                            try {
                                auto enc_meta_str = obj[f + "_encrypted"].get<std::string>();
                                auto enc_meta = nlohmann::json::parse(enc_meta_str);
                                auto blob = themis::EncryptedBlob::fromJson(enc_meta);
                                std::vector<uint8_t> raw_key = {};

                                if (context_type == "group") {
                                    const auto group_it =
                                        result_field_groups[result_index].find(f);
                                    const auto dek_it =
                                        group_it ==
                                                result_field_groups[result_index].end()
                                            ? group_deks.end()
                                            : group_deks.find(group_it->second);
                                    if (dek_it == group_deks.end()) {
                                        throw std::runtime_error(
                                            "Group field context was not preflighted");
                                    }
                                    std::vector<uint8_t> salt;
                                    const std::string info = "field:" + f;
                                    raw_key =
                                        themis::utils::HKDFHelper::derive(
                                            dek_it->second, salt, info, 32);
                                } else {
                                    auto dek = key_provider_->getKey("dek");
                                    std::vector<uint8_t> salt(user_ctx.begin(), user_ctx.end());
                                    std::string info = "field:" + f;
                                    raw_key = themis::utils::HKDFHelper::derive(dek, salt, info, 32);
                                }
                                auto plain_bytes = field_encryption_->decryptWithKey(blob, raw_key);
                                
                                // Deserialisierung basierend auf Datenformat
                                std::string plain_str(plain_bytes.begin(), plain_bytes.end());
                                
                                // Heuristik: JSON-Strukturen erkennen und parsen
                                if (!plain_str.empty()) {
                                    const char first_char = plain_str.front();
                                    if (first_char == '[' || first_char == '{') {
                                        try {
                                            auto parsed = nlohmann::json::parse(plain_str);
                                            obj[f] = parsed;
                                        } catch (...) {
                                            THEMIS_DEBUG("query_api_handler: unhandled exception caught");
                                            obj[f] = plain_str;
                                        }
                                    } else {
                                        obj[f] = plain_str;
                                    }
                                } else {
                                    obj[f] = plain_str;
                                }
                            } catch (const std::exception& ex) {
                                THEMIS_WARN("Query decrypt field {} failed: {}", f, ex.what());
                            }
                        }
                    }
                    entities.push_back(obj);
                }
            }
            json j = {
                {"table", table}, {"count",res.second.size()},
                {"entities", applyMasking(entities, req)}, {"decrypted", decrypt},
                {"terminal_outcome", "exhausted_complete"},
                {"truncated", false}
            };
            if (explain && !plan_json.is_null()) {
              j["plan"] = plan_json;
            }
            if (stream && ChunkedResponseWriter::shouldUseChunkedTransfer(req,entities.size())) {
                std::vector<nlohmann::json> entity_items = {};

                entity_items.reserve(entities.size());
                for (const auto& e : entities) {
                    if (isTimedOut()) {
                        return timeoutResponse();
                    }
                    entity_items.push_back(e);
                }
                ChunkedWriterConfig cfg = {};
                return ChunkedResponseWriter::fromJsonVector(req, http::status::ok, entity_items, cfg);
            }
            if (isTimedOut()) {
                return timeoutResponse();
            }
            return makeResponse(http::status::ok, j.dump(), req);
        }

    } catch (const json::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    }
}


/**
 * @brief Implementation extracted from http_server.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details cpp (lines 6223-8688) Calls: Tracer::startSpan(), setStatus(), makeErrorResponse(), json::parse(), body(), contains(), setAttribute(), themis::utils::Cursor::normalizePageSize().
 */
http::response<http::string_body> QueryApiHandler::handleQueryAql(
    const http::request<http::string_body>& req
) {
    return handleQueryAql(req, query::RequestContext{});
}

http::response<http::string_body> QueryApiHandler::handleQueryAql(
    const http::request<http::string_body>& req,
    const query::RequestContext& incoming_context
) {
    const auto request_context = incoming_context.withFullScanEntryLimit(full_scan_entry_limit_);
    auto span = Tracer::startSpan("POST /query/aql");
    if (!storage_ || !secondary_index_) {
        span.setStatus(false, "query_dependencies_unavailable");
        const Error error(
            !storage_ ? errors::ErrorCode::ERR_STORAGE_NOT_OPEN
                      : errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
            "Query service dependencies are not available");
        const auto status = http::status::service_unavailable;
        return makeResponse(status, queryErrorBody(error, status), req);
    }
    
    try {
        auto body = json::parse(req.body());
        
        // Validate request
        if (!body.contains("query")) {
            span.setStatus(false, "Missing query field");
            return makeErrorResponse(http::status::bad_request, "Missing 'query' field", req);
        }

        std::string aql_query = body["query"].get<std::string>();
        span.setAttribute("aql.query", aql_query);
        bool explain = body.contains("explain") ? body["explain"].get<bool>() : false;
        span.setAttribute("aql.explain", explain);
        bool optimize = body.contains("optimize") ? body["optimize"].get<bool>() : true;
        span.setAttribute("aql.optimize", optimize);
        bool allow_full_scan = body.contains("allow_full_scan") ? body["allow_full_scan"].get<bool>() : false;
        span.setAttribute("aql.allow_full_scan", allow_full_scan);
        
    // Cursor-based pagination parameters
        std::string cursor_token = body.contains("cursor") ? body["cursor"].get<std::string>() : "";
        bool use_cursor = body.contains("use_cursor") ? body["use_cursor"].get<bool>() : false;
        
        // Page size configuration with validation
        themis::utils::PaginationConfig pagination_config;
        size_t page_size = body.contains("page_size") ? body["page_size"].get<size_t>() : pagination_config.default_page_size;
        page_size = themis::utils::Cursor::normalizePageSize(page_size, pagination_config);
        
        // Cursor expiration check
        if (use_cursor && !cursor_token.empty()) {
            if (!themis::utils::Cursor::isValid(cursor_token, pagination_config.cursor_ttl_seconds)) {
                // Log expired cursor attempt for monitoring/debugging
                auto cursorSpan = Tracer::startSpan("cursor.expired");
                cursorSpan.setAttribute("cursor_length", static_cast<int64_t>(cursor_token.length()));
                cursorSpan.recordError("Cursor has expired");
                cursorSpan.setStatus(false);
                
                return makeErrorResponse(http::status::bad_request, 
                    "Cursor has expired. Please start a new query.", req);
            }
        }
        
    auto page_fetch_start = std::chrono::steady_clock::now();
        
    // Cursor-Pagination: Wir verlagern Cursor-Handling in die Engine (Anker-basiert)
        
        // Optional: Frontier-Limits für Traversal (Soft-Limit)
        // GAP-021 fixed: cap max_frontier_size and max_results with server-side defaults
        // to prevent OOM from adversarial large traversal requests.
        static constexpr size_t kMaxFrontierSizeCap = 500'000;
        static constexpr size_t kDefaultFrontierSize = 100'000;
        static constexpr size_t kMaxResultsCap       = 50'000;
        static constexpr size_t kDefaultMaxResults   = 10'000;
        size_t max_frontier_size = body.contains("max_frontier_size")
            ? std::min(body["max_frontier_size"].get<size_t>(), kMaxFrontierSizeCap)
            : kDefaultFrontierSize;
        size_t max_results = body.contains("max_results")
            ? std::min(body["max_results"].get<size_t>(), kMaxResultsCap)
            : kDefaultMaxResults;

        // Per-query resource limits (max rows, max memory, timeout)
        query::QueryResourceLimits resource_limits;
        static constexpr size_t kDefaultMaxMemoryBytes = 256 * 1024 * 1024; // 256 MiB
        size_t requested_rows = body.contains("max_rows") ? body["max_rows"].get<size_t>() : 0;
        resource_limits.max_rows = (max_rows_ == 0)
            ? requested_rows
            : ((requested_rows == 0) ? max_rows_ : std::min(requested_rows, max_rows_));
        {
            size_t user_mem = body.contains("max_memory_bytes") ? body["max_memory_bytes"].get<size_t>() : 0;
            size_t effective_user_mem = (user_mem > 0) ? user_mem : kDefaultMaxMemoryBytes;
            resource_limits.max_memory_bytes = (max_memory_bytes_ == 0)
                ? effective_user_mem
                : std::min(effective_user_mem, max_memory_bytes_);
        }
        resource_limits.timeout_ms       = body.contains("timeout_ms")       ? body["timeout_ms"].get<uint32_t>()     : 0;
        auto resource_limit_start = std::chrono::steady_clock::now();
        const auto timeout_deadline = (resource_limits.timeout_ms > 0)
            ? std::optional<std::chrono::steady_clock::time_point>{
                resource_limit_start + std::chrono::milliseconds(resource_limits.timeout_ms)}
            : std::nullopt;
        const auto query_request = resource_limits.timeout_ms > 0
            ? request_context.child(std::chrono::milliseconds(resource_limits.timeout_ms))
            : request_context;
        const auto timedOut = [&]() {
            return request_context.shouldStop() ||
                   (timeout_deadline.has_value() &&
                    std::chrono::steady_clock::now() >= *timeout_deadline);
        };
        const auto timeoutResponse = [&](query::StopReason observed =
                                             query::StopReason::None) {
            if (observed == query::StopReason::Cancelled ||
                request_context.stopReason() == query::StopReason::Cancelled) {
                span.setStatus(false, "AQL request cancelled");
                const Error error(errors::ErrorCode::ERR_QUERY_CANCELLED,
                                  "AQL request cancelled");
                const auto status = static_cast<http::status>(499);
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            const auto parent_deadline = request_context.deadline();
            const bool external_deadline =
                observed == query::StopReason::DeadlineExceeded &&
                parent_deadline &&
                (!timeout_deadline || *parent_deadline <= *timeout_deadline);
            if (external_deadline ||
                (observed == query::StopReason::None &&
                 request_context.isDeadlineExceeded())) {
                span.setStatus(false, "AQL request deadline observed");
                const Error error(errors::ErrorCode::ERR_QUERY_TIMEOUT,
                                  "AQL request deadline exceeded");
                const auto status = http::status::gateway_timeout;
                return makeResponse(status, queryErrorBody(error, status), req);
            }
            span.setStatus(false, "query timeout");
            const Error error(
                errors::ErrorCode::ERR_QUERY_TIMEOUT,
                "query exceeded timeout of " +
                    std::to_string(resource_limits.timeout_ms) + " ms");
            const auto status = http::status::request_timeout;
            return makeResponse(status, queryErrorBody(error, status), req);
        };
        // Preserve the observed stop cause at JOIN checkpoints because
        // cancellation probes are not required to remain true while responding.
        const auto joinStop = [&]() -> std::optional<query::StopReason> {
            if (request_context.isCancelled()) {
                return query::StopReason::Cancelled;
            }
            if (request_context.isDeadlineExceeded()) {
                return query::StopReason::DeadlineExceeded;
            }
            if (timeout_deadline && std::chrono::steady_clock::now() >= *timeout_deadline) {
                return query::StopReason::DeadlineExceeded;
            }
            return std::nullopt;
        };
        const auto joinStopResponse = [&](query::StopReason reason) {
            return timeoutResponse(reason);
        };
        const auto joinEngineStopResponse = [&](query::StopReason reason) {
            return timeoutResponse(reason);
        };
        
        // Parse AQL query
        auto parseSpan = Tracer::startSpan("aql.parse");
        parseSpan.setAttribute("aql.query_length", static_cast<int64_t>(aql_query.size()));
        themis::query::AQLParser parser;
        auto parse_result = parser.parse(aql_query);
        
        if (!parse_result.has_value()) {
            std::string error_msg = fmt::format("AQL parse error: {}", parse_result.error().message());
            
            parseSpan.setStatus(false, error_msg);
            span.setStatus(false, "Parse error");
            return makeErrorResponse(http::status::bad_request, error_msg, req);
        }
        parseSpan.setStatus(true);
        if (const auto stop = joinStop()) {
            return joinStopResponse(*stop);
        }

        AuthContext aql_auth_context;
        if (*parse_result) {
            std::unordered_set<std::string> authorized_collections;
            for (const auto& for_node : (*parse_result)->for_nodes) {
                if (!for_node.collection.empty() &&
                    authorized_collections.insert(for_node.collection).second) {
                    if (auto denied = requireTenantAndCollectionAccess(
                            req, "read", for_node.collection, aql_auth_context)) {
                        span.setStatus(false, "AQL collection authorization denied");
                        return *denied;
                    }
                }
            }
        }

        themis::query::QueryEngine::AutoMLPredictor automl_predictor;
        const auto automl_usage = *parse_result
            ? inspectAutoMLQuery(**parse_result)
            : AutoMLQueryUsage{};
        if (automl_usage.found) {
            if (!automl_usage.valid) {
                span.setStatus(false, "AUTOML_PREDICT placement or arguments are unsupported");
                return makeErrorResponse(http::status::bad_request,
                    "AUTOML_PREDICT is supported only in LET expressions with literal "
                    "model_id and immutable_version values, and all calls must pin the "
                    "same artifact; LET object literals must not have duplicate keys", req);
            }
            if ((*parse_result)->for_nodes.size() != 1) {
                span.setStatus(false, "AQL AutoML inference requires one FOR collection");
                return makeErrorResponse(http::status::bad_request,
                    "AUTOML_PREDICT currently requires a single-FOR AQL query", req);
            }
            if (!auth_ || !auth_->isEnabled()) {
                span.setStatus(false, "AQL AutoML inference requires authentication");
                return makeErrorResponse(http::status::service_unavailable,
                    "AQL AutoML inference requires configured authentication", req);
            }
            if (full_scan_entry_limit_ == 0) {
                span.setStatus(false, "AQL AutoML inference requires a configured scan limit");
                return makeErrorResponse(http::status::service_unavailable,
                    "AQL AutoML inference requires server.aql_full_scan_entry_limit > 0", req);
            }

            const auto auth_header = req[http::field::authorization];
            const auto token = auth_header.empty()
                ? std::optional<std::string>{}
                : themis::AuthMiddleware::extractBearerToken(
                    std::string_view(auth_header.data(), auth_header.size()));
            if (!token) {
                span.setStatus(false, "AQL AutoML inference authentication missing");
                return makeErrorResponse(http::status::unauthorized,
                    "Authentication required for AQL AutoML inference", req);
            }

            const auto artifact_authorization =
                auth_->authorize(*token, kAutoMLArtifactReadScope);
            if (!artifact_authorization.authorized) {
                span.setStatus(false, "AQL AutoML artifact read scope denied");
                return makeErrorResponse(
                    static_cast<http::status>(artifact_authorization.httpStatus()),
                    "AQL AutoML inference requires analytics:artifacts:read", req);
            }
            if (tenant_id_.empty() || artifact_authorization.tenant_id.empty() ||
                artifact_authorization.tenant_id != tenant_id_ ||
                artifact_authorization.tenant_id != aql_auth_context.tenant_id) {
                span.setStatus(false, "AQL AutoML inference tenant authorization mismatch");
                return makeErrorResponse(http::status::forbidden,
                    "AQL AutoML inference requires the authenticated database tenant", req);
            }

            const themisdb::analytics::ModelArtifactIdentity identity{
                artifact_authorization.tenant_id, "automl",
                automl_usage.model_id, automl_usage.immutable_version};
            auto artifact_store =
                std::make_shared<themisdb::analytics::ModelArtifactStore>(
                    storage_, kMaxAqlAutoMLArtifactBytes, 1);
            const int64_t lease_ttl_ms =
                std::max<int64_t>(
                    600'000,
                    static_cast<int64_t>(resource_limits.timeout_ms) + 60'000);
            auto serving_lease = std::make_shared<ModelArtifactServingLease>(
                artifact_store, identity, lease_ttl_ms);
            const auto lease_status = serving_lease->status();
            if (lease_status !=
                    themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::Acquired &&
                lease_status !=
                    themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::Renewed) {
                auto status = http::status::internal_server_error;
                if (lease_status ==
                        themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::NotFound) {
                    status = http::status::not_found;
                } else if (lease_status ==
                        themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::Tombstoned) {
                    status = http::status::gone;
                } else if (lease_status ==
                        themisdb::analytics::ModelArtifactStore::ServingLeaseStatus::InvalidInput) {
                    status = http::status::bad_request;
                }
                span.setStatus(false, "Pinned AutoML artifact lease acquisition failed");
                return makeErrorResponse(
                    status, "Pinned AutoML artifact version is unavailable or invalid", req);
            }
            const auto read =
                artifact_store->get(identity, kMaxAqlAutoMLArtifactBytes);
            if (read.status !=
                    themisdb::analytics::ModelArtifactStore::ReadStatus::Found ||
                !read.artifact) {
                auto status = http::status::internal_server_error;
                switch (read.status) {
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::NotFound:
                        status = http::status::not_found;
                        break;
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::Tombstoned:
                        status = http::status::gone;
                        break;
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::TooLarge:
                        status = http::status::payload_too_large;
                        break;
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::InvalidInput:
                        status = http::status::bad_request;
                        break;
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::Corrupt:
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::StorageError:
                        status = http::status::internal_server_error;
                        break;
                    case themisdb::analytics::ModelArtifactStore::ReadStatus::Found:
                        break;
                }
                span.setStatus(false, "Pinned AutoML artifact read failed");
                return makeErrorResponse(status,
                    "Pinned AutoML artifact version is unavailable or invalid", req);
            }

            std::shared_ptr<const themisdb::analytics::AutoMLModel> inference_model;
            try {
                const std::string serialized_model(
                    read.artifact->payload.begin(), read.artifact->payload.end());
                auto decoded_model =
                    themisdb::analytics::AutoMLModel::deserialize(serialized_model);
                if (!decoded_model.isTrained()) {
                    return makeErrorResponse(http::status::unprocessable_entity,
                        "Pinned AutoML artifact is not inference-ready", req);
                }
                inference_model =
                    std::make_shared<themisdb::analytics::AutoMLModel>(
                        std::move(decoded_model));
            } catch (const std::exception&) {
                span.setStatus(false, "Pinned AutoML artifact deserialization failed");
                return makeErrorResponse(http::status::internal_server_error,
                    "Pinned AutoML artifact is invalid", req);
            }

            automl_predictor =
                [expected_model_id = automl_usage.model_id,
                 expected_version = automl_usage.immutable_version,
                 inference_model = std::move(inference_model),
                 serving_lease = std::move(serving_lease)](
                    const std::string& model_id,
                    const std::string& immutable_version,
                    const nlohmann::json& features) -> nlohmann::json {
                    if (model_id != expected_model_id ||
                        immutable_version != expected_version) {
                        throw std::runtime_error(
                            "AUTOML_PREDICT identity differs from the request-pinned artifact");
                    }
                    if (!features.is_object()) {
                        throw std::runtime_error(
                            "AUTOML_PREDICT features must be a numeric object");
                    }

                    themisdb::analytics::DataPoint point;
                    for (const auto& [name, value] : features.items()) {
                        if (value.is_number_unsigned()) {
                            const auto number = value.get<uint64_t>();
                            if (number > static_cast<uint64_t>(
                                    std::numeric_limits<int64_t>::max())) {
                                throw std::runtime_error(
                                    "AUTOML_PREDICT integer feature is out of range");
                            }
                            point.set(name, static_cast<int64_t>(number));
                        } else if (value.is_number_integer()) {
                            point.set(name, value.get<int64_t>());
                        } else if (value.is_number_float()) {
                            const double number = value.get<double>();
                            if (!std::isfinite(number)) {
                                throw std::runtime_error(
                                    "AUTOML_PREDICT features must be finite numbers");
                            }
                            point.set(name, number);
                        } else {
                            throw std::runtime_error(
                                "AUTOML_PREDICT features must contain only numbers");
                        }
                    }
                    return inference_model->predictOneStrict(point);
                };
        }

        {
        themis::query::QueryEngine engine(*storage_, *secondary_index_);
        auto* stats_collector = stats_collector_.load(std::memory_order_acquire);
        if (stats_collector) {
            engine.setStatisticsCollector(stats_collector);
        }
        themis::query::QueryEngine::AqlDispatchOptions dispatch;
        dispatch.optimize = optimize;
        dispatch.allow_full_scan = allow_full_scan;
        dispatch.ignore_aql_limit = use_cursor;
        dispatch.limits.max_rows = use_cursor ? 0 : resource_limits.max_rows;
        dispatch.limits.max_memory_bytes = 0;
        dispatch.automl_predictor = std::move(automl_predictor);
        engine.setAqlDispatchOptions(std::move(dispatch));

        query::StopReason aql_stop_reason = query::StopReason::None;
        auto aql_result = themis::executeAql(
            aql_query, engine, query_request, &aql_stop_reason);
        if (!aql_result) {
            const auto& error = aql_result.error();
            auto status = queryErrorStatus(error.code());
            if (aql_stop_reason == query::StopReason::DeadlineExceeded &&
                request_context.isDeadlineExceeded()) {
                status = http::status::gateway_timeout;
            }
            span.setStatus(false, error.context());
            return makeResponse(status, queryErrorBody(error, status), req);
        }

        nlohmann::json response_body = std::move(*aql_result);
        size_t count = 0;
        if (response_body.contains("results") &&
            response_body["results"].is_array()) {
            const auto masked = applyMasking(response_body["results"], req);
            nlohmann::json canonical = nlohmann::json::array();
            for (const auto& row : masked) {
                canonical.push_back(canonicalizeAqlProjectionValue(row));
            }
            response_body["results"] = canonical;
            count = response_body["results"].size();
            if (use_cursor) {
                nlohmann::json items =
                    std::move(response_body["results"]);
                size_t cursor_page_size = page_size;
                if ((*parse_result)->limit) {
                    cursor_page_size = themis::utils::Cursor::normalizePageSize(
                        static_cast<size_t>(std::max<int64_t>(
                            1, (*parse_result)->limit->count)),
                        pagination_config);
                }
                const auto cursor_anchor = [](const nlohmann::json& row) {
                    if (row.is_object()) {
                        for (const char* field : {"_key", "id", "pk"}) {
                            if (row.contains(field) &&
                                row[field].is_string()) {
                                return row[field].get<std::string>();
                            }
                        }
                    }
                    return row.dump();
                };
                if (!cursor_token.empty()) {
                    const auto decoded =
                        themis::utils::Cursor::decodeDetailed(cursor_token);
                    if (decoded) {
                        auto it = std::find_if(
                            items.begin(), items.end(),
                            [&](const nlohmann::json& row) {
                                return cursor_anchor(row) == decoded->pk;
                            });
                        if (it != items.end()) {
                            items.erase(items.begin(), std::next(it));
                        } else {
                            items.clear();
                        }
                    }
                }
                const bool has_more = items.size() > cursor_page_size;
                if (has_more) {
                    items.erase(
                        items.begin() +
                            static_cast<std::ptrdiff_t>(cursor_page_size),
                        items.end());
                }
                themis::utils::PaginatedResponse paged;
                paged.items = std::move(items);
                paged.batch_size = paged.items.size();
                paged.has_more = has_more;
                paged.method = themis::utils::PaginationMethod::CURSOR;
                paged.page_info.page_size = paged.items.size();
                paged.page_info.has_next_page = has_more;
                paged.page_info.has_prev_page = !cursor_token.empty();
                paged.next_cursor =
                    has_more && !paged.items.empty()
                        ? themis::utils::Cursor::encode(
                              cursor_anchor(paged.items.back()),
                              (*parse_result)->for_nodes.empty()
                                  ? ""
                                  : (*parse_result)->for_nodes.front().collection)
                        : "";
                response_body = paged.toJSON();
                response_body["terminal_outcome"] =
                    has_more ? "row_limit" : "exhausted_complete";
                response_body["truncated"] = has_more;
                count = response_body["items"].size();
            }
        } else if (response_body.contains("paths") &&
                   response_body["paths"].is_array()) {
            const auto masked = applyMasking(response_body["paths"], req);
            nlohmann::json canonical = nlohmann::json::array();
            for (const auto& row : masked) {
                canonical.push_back(canonicalizeAqlProjectionValue(row));
            }
            response_body["paths"] = canonical;
            count = response_body["paths"].size();
        }
        response_body["count"] = count;
        if (!response_body.contains("terminal_outcome")) {
            response_body["terminal_outcome"] = "exhausted_complete";
        }
        if (!response_body.contains("truncated")) {
            response_body["truncated"] = false;
        }
        if (explain) {
            response_body["query"] = aql_query;
            response_body["ast"] = (*parse_result)->toJSON();
        }

        span.setAttribute("aql.result_count", static_cast<int64_t>(count));
        span.setStatus(true);
        const auto limits_result =
            query::QueryEngine::validateAqlResultLimits(
                response_body, resource_limits);
        if (!limits_result) {
            const auto& error = limits_result.error();
            const auto status = http::status::payload_too_large;
            return makeResponse(status, queryErrorBody(error, status), req);
        }
        return makeResponse(http::status::ok, response_body.dump(), req);
        }

    } catch (const json::exception& e) {
        span.recordError("JSON parse error: " + std::string(e.what()));
    span.setStatus(false);
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    }
}

/**
 * @brief Implementation extracted from http_server.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details cpp (lines 12042-12167) Calls: makeErrorResponse(), Tracer::startSpan(), setAttribute(), json::parse(), body(), contains(), dump(), prepare_payload().
 */
http::response<http::string_body> QueryApiHandler::handleQueryEnhanced(
    const http::request<http::string_body>& req
) {
    if (!feature_llm_query_enhancement_) {
        return makeErrorResponse(http::status::not_found, 
            "Enterprise feature 'llm_query_enhancement' disabled", req);
    }
    
    if (!feature_llm_store_) {
        return makeErrorResponse(http::status::not_found, 
            "Feature 'llm_store' must be enabled for enhanced queries", req);
    }
    if (!llm_store_) {
        return makeErrorResponse(http::status::service_unavailable,
            "LLM interaction store is not available", req);
    }
    auto& llm_store = *llm_store_;
    
    auto span = Tracer::startSpan("handleQueryEnhanced");
    span.setAttribute("http.path", "/query/enhanced");
    span.setAttribute("enterprise.feature", true);
    
    try {
        auto body = json::parse(req.body());
        
        // Execute standard query first
        json query_response;
        
        // Check if this is an AQL query or standard query
        if (body.contains("aql")) {
            // Use AQL query path
            json aql_req_body;
            aql_req_body["query"] = body["aql"];
            if (body.contains("parameters")) {
                aql_req_body["parameters"] = body["parameters"];
            }
            
            // Create temporary request for AQL handler
            http::request<http::string_body> aql_req{req};
            aql_req.body() = aql_req_body.dump();
            aql_req.prepare_payload();
            
            auto aql_response = handleQueryAql(aql_req);
            
            if (aql_response.result() != http::status::ok) {
                // Return the error response directly
                return aql_response;
            }
            
            query_response = json::parse(aql_response.body());
            
        } else if (body.contains("table")) {
            // Use standard query path
            http::request<http::string_body> std_req{req};
            std_req.body() = body.dump();
            std_req.prepare_payload();
            
            auto std_response = handleQuery(std_req);
            
            if (std_response.result() != http::status::ok) {
                return std_response;
            }
            
            query_response = json::parse(std_response.body());
        } else {
            span.setStatus(false, "missing_query");
            return makeErrorResponse(http::status::bad_request, 
                "Request must contain either 'aql' or 'table' field", req);
        }
        
        // Get LLM context options from request
        json llm_options = {};
        if (body.contains("llm_context")) {
            llm_options = body["llm_context"];
        }
        
        // Fetch relevant LLM interactions
        LLMInteractionStore::ListOptions list_opts;
        list_opts.limit = llm_options.value("limit", 10);
        
        if (llm_options.contains("model")) {
            list_opts.filter_model = llm_options["model"].get<std::string>();
        }
        
        if (llm_options.contains("since_timestamp_ms")) {
            list_opts.since_timestamp_ms = llm_options["since_timestamp_ms"].get<int64_t>();
        }
        
        auto llm_interactions = llm_store.listInteractions(list_opts);
        
        // Build enhanced response
        json enhanced_response;
        enhanced_response["query_results"] = query_response;
        enhanced_response["llm_context"] = json::array();
        
        for (const auto& interaction : llm_interactions) {
            json llm_entry;
            llm_entry["id"] = interaction.id;
            llm_entry["prompt"] = interaction.prompt;
            llm_entry["response"] = interaction.response;
            llm_entry["model_version"] = interaction.model_version;
            llm_entry["timestamp_ms"] = interaction.timestamp_ms;
            
            // Include metadata (which may contain feedback from enterprise addons)
            if (!interaction.metadata.empty()) {
                llm_entry["metadata"] = interaction.metadata;
            }
            
            enhanced_response["llm_context"].push_back(llm_entry);
        }
        
        enhanced_response["llm_context_count"] = llm_interactions.size();
        
        span.setAttribute("query.result_count", static_cast<int64_t>(query_response.value("count", 0)));
        span.setAttribute("llm.context_count", static_cast<int64_t>(llm_interactions.size()));
        span.setStatus(true);
        
        return makeResponse(http::status::ok, enhanced_response.dump(), req);
        
    } catch (const json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "json_parse_error");
        return makeErrorResponse(http::status::bad_request, 
            std::string("JSON error: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, 
            std::string("Error: ") + e.what(), req);
    }
}

// Helper method implementations
/**
 * @brief Require Access.
 * @param[in] req Input parameter.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Calls: isEnabled(), empty(), version(), set(), keep_alive(), body(), prepare_payload(), themis::AuthMiddleware::extractBearerToken().
 */
std::optional<http::response<http::string_body>> QueryApiHandler::requireAccess(
    const http::request<http::string_body>& req,
    const std::string& /*permission*/,
    const std::string& /*resource_type*/,
    const std::string& /*resource_id*/
) {
    // If auth is disabled, allow
    if (!auth_ || !auth_->isEnabled()) {
        return std::nullopt;
    }

    // Extract and validate token
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        http::response<http::string_body> res{http::status::unauthorized, req.version()};
        res.set(http::field::www_authenticate, "Bearer realm=\"themis\"");
        res.set(http::field::content_type, "application/json");
        res.keep_alive(req.keep_alive());
        res.body() = R"({"error":"missing_authorization","message":"Missing Authorization header"})";
        res.prepare_payload();
        return res;
    }
    
    auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    if (!token) {
        return makeErrorResponse(http::status::unauthorized, "Invalid Authorization header format", req);
    }
    
    auto ar = auth_->validateToken(*token);
    if (!ar.authorized) {
        return makeErrorResponse(http::status::forbidden, "Access denied", req);
    }

    // NOTE: AuthMiddleware::AuthResult does not expose scopes; token validation is sufficient here.
    return std::nullopt;
}

std::optional<http::response<http::string_body>>
QueryApiHandler::requireTenantAndCollectionAccess(
    const http::request<http::string_body>& req,
    std::string_view action,
    const std::string& collection,
    QueryApiHandler::AuthContext& context) {
    context = {};
    if (collection.empty()) {
        return makeErrorResponse(
            http::status::bad_request,
            "Query collection is missing",
            req);
    }

    if (!auth_ || !auth_->isEnabled()) {
        if (trusted_single_tenant_mode_) {
            return std::nullopt;
        }
        return makeErrorResponse(
            http::status::forbidden,
            "Query access requires authentication or explicit trusted single-tenant mode",
            req);
    }

    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return makeErrorResponse(
            http::status::unauthorized,
            "Missing Authorization header",
            req);
    }

    auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(), auth_header.size()));
    if (!token) {
        return makeErrorResponse(
            http::status::unauthorized,
            "Invalid Authorization header format",
            req);
    }

    auto authorization = auth_->authorize(*token, "data:read");
    if (!authorization.authorized) {
        return makeErrorResponse(
            http::status::forbidden,
            "Required query data scope is missing",
            req);
    }

    if (tenant_id_.empty() || authorization.tenant_id.empty() ||
        authorization.tenant_id != tenant_id_) {
        return makeErrorResponse(
            http::status::forbidden,
            "Verified tenant does not match the database tenant",
            req);
    }

    context.user_id = authorization.user_id;
    context.tenant_id = authorization.tenant_id;
    context.groups = authorization.groups;

    if (!policy_engine_) {
        return makeErrorResponse(
            http::status::forbidden,
            "An explicit collection policy is required",
            req);
    }

    const auto decision = policy_engine_->authorizeWithEmptyPolicyDefault(
        context.user_id,
        std::string(action),
        "collection:" + collection,
        std::nullopt,
        std::nullopt,
        false,
        true);
    if (!decision.allowed) {
        return makeErrorResponse(
            http::status::forbidden,
            "Collection query policy denied",
            req);
    }

    return std::nullopt;
}

/**
 * @brief Extract Auth Context.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: isEnabled(), empty(), themis::AuthMiddleware::extractBearerToken(), std::string_view(), data(), size(), validateToken().
 */
QueryApiHandler::AuthContext QueryApiHandler::extractAuthContext(const http::request<http::string_body>& req) {
    AuthContext ctx;
    
    // If auth is disabled, return empty context
    if (!auth_ || !auth_->isEnabled()) {
        return ctx;
    }
    
    // Extract Authorization header
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return ctx; // No token -> empty context
    }
    
    // Extract Bearer token
    auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    if (!token) {
        return ctx; // Invalid token format -> empty context
    }
    
    // Validate token and extract user_id + groups
    auto ar = auth_->validateToken(*token);
    if (ar.authorized) {
        ctx.user_id = ar.user_id;
        ctx.tenant_id = ar.tenant_id;
        ctx.groups = ar.groups;
    }
    
    return ctx;
}

/**
 * @brief Handle Query Stream Sse.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: isEnabled(), std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), size().
 */
http::response<http::string_body> QueryApiHandler::handleQueryStreamSse(
    const http::request<http::string_body>& req
) {
    if (auth_ && auth_->isEnabled()) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(req, "data:read", "query", path_only)) {
          return *resp;
        }
    }

    auto span = Tracer::startSpan("GET /v2/query/stream");

    // Parse query parameters from URL
    std::string aql_query = {};
    int max_seconds   = 30;
    int heartbeat_ms  = 15000;
    int retry_ms      = 3000;

    std::string target = std::string(req.target());
    auto qpos = target.find('?');
    if (qpos != std::string::npos) {
        std::string qs = target.substr(qpos + 1);
        // Parse 'q' parameter (URL-encoded AQL query)
        auto extract = [&](const std::string& key) -> std::string {
            std::string prefix = key + "=";
            auto pos = qs.find(prefix);
            if (pos == std::string::npos) return {};
            auto end = qs.find('&', pos);
            std::string raw = qs.substr(pos + prefix.size() ,
                end == std::string::npos ? std::string::npos : end - pos - prefix.size() );
            // Basic URL-decode: replace '+' with ' ' and %XX with char
            std::string decoded = {};
            decoded.reserve(raw.size());
            for (auto it = raw.begin(); it != raw.end(); ) {
                if (*it == '+') {
                    decoded += ' ';
                    ++it;
                } else if (*it == '%' && std::distance(it, raw.end()) >= 3) {
                    char hex[3] = {*(it + 1), *(it + 2), '\0'};
                    decoded += static_cast<char>(std::strtol(hex, nullptr, 16));
                    it += 3;
                } else {
                    decoded += *it;
                    ++it;
                }
            }
            return decoded;
        };

        aql_query = extract("q");

        auto extractInt = [&](const std::string& key, int def, int lo, int hi) -> int {
            std::string v = extract(key);
            if (v.empty()) {
              return def;
            }
            try {
                int n = std::stoi(v);
                if (n < lo) {
                  n = lo;
                }
                if (n > hi) {
                  n = hi;
                }
                return n;
            } catch (...) { return def; }
        };
        max_seconds  = extractInt("max_seconds",  30,    1,    60);
        heartbeat_ms = extractInt("heartbeat_ms", 15000, 100, 60000);
        retry_ms     = extractInt("retry_ms",     3000,  100, 120000);
    }

    if (aql_query.empty()) {
        span.setStatus(false, "missing_query");
        return makeErrorResponse(http::status::bad_request,
            "Missing 'q' query parameter (AQL query string)", req);
    }

    span.setAttribute("aql.query", aql_query);

    try {
        // Execute the AQL query via the existing handler by building a synthetic request
        http::request<http::string_body> aql_req{http::verb::post, "/query/aql", req.version()};
        aql_req.set(http::field::content_type, "application/json");
        // Forward Authorization header so auth is properly propagated
        const auto auth_fwd = req[http::field::authorization];
        if (!auth_fwd.empty()) {
            aql_req.set(http::field::authorization, auth_fwd);
        }
        json aql_body = {{"query", aql_query}};
        aql_req.body() = aql_body.dump();
        aql_req.prepare_payload();

        http::response<http::string_body> aql_resp = handleQueryAql(aql_req);

        // Parse the query result
        json result;
        try {
            result = json::parse(aql_resp.body());
        } catch (...) {
            THEMIS_DEBUG("query_api_handler: unhandled exception caught");
            result = json::object();
        }

        // Build SSE response
        http::response<http::string_body> res{http::status::ok, req.version()};
        res.set(http::field::server, "THEMIS/0.1.0");
        res.set(http::field::content_type, "text/event-stream");
        res.set(http::field::cache_control, "no-cache, no-transform");
        res.set(http::field::connection, "keep-alive");
        // GAP-012 fixed: no hardcoded CORS wildcard; CORS is applied by the central
        // HttpServer dispatch layer via THEMIS_CORS_* env vars.
        res.keep_alive(true);

        std::ostringstream body = {};
        body << "retry: " << retry_ms << "\n\n";

        // Check for query-level error
        if (aql_resp.result_int() >= 400) {
            std::string err_msg = result.value("message", aql_resp.body());
            json err_event = {{"error", true}, {"message", err_msg},
                              {"status_code", aql_resp.result_int()}};
            body << "event: error\n";
            body << "data: " << err_event.dump() << "\n\n";

            json done_event = {
                {"rows_streamed", 0},
                {"total", 0},
                {"error", true}
            };
            body << "event: done\n";
            body << "data: " << done_event.dump() << "\n\n";

            span.setStatus(false, "query_error");
            res.body() = body.str();
            res.prepare_payload();
            return res;
        }

        // Extract rows/entities array from the result
        json rows = json::array();
        if (result.contains("entities") && result["entities"].is_array()) {
            rows = result["entities"];
        } else if (result.contains("rows") && result["rows"].is_array()) {
            rows = result["rows"];
        } else if (result.is_array()) {
            rows = result;
        }

        // Stream rows as individual SSE events with sequence IDs
        auto stream_start = std::chrono::steady_clock::now();
        const auto max_duration = std::chrono::seconds(max_seconds);
        size_t seq = 0;
        auto last_hb = stream_start;

        for (const auto& row : rows) {
            // Respect time budget
            if (std::chrono::steady_clock::now() - stream_start >= max_duration) {
                break;
            }

            body << "id: " << seq << "\n";
            body << "data: " << row.dump() << "\n\n";
            ++seq;
        }

        // Emit a heartbeat if no rows were produced or after streaming
        auto elapsed_hb = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - last_hb
        ).count();
        if (seq == 0 || elapsed_hb >= heartbeat_ms) {
            body << ": heartbeat\n\n";
        }

        // Emit a terminal "done" event with metadata
        json done_event = {
            {"rows_streamed", seq},
            {"total",         result.value("count", rows.size())}
        };
        body << "event: done\n";
        body << "data: " << done_event.dump() << "\n\n";

        span.setAttribute("sse.rows_streamed", static_cast<int64_t>(seq));
        span.setStatus(true);

        res.body() = body.str();
        res.prepare_payload();
        return res;

    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error,
            std::string("Error: ") + e.what(), req);
    }
}

} // namespace server
} // namespace themis
