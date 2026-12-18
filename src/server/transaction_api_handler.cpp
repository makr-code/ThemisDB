/**
 * @file transaction_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/transaction_api_handler.h"
#include <stdexcept>
#include <vector>
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "transaction/transaction_manager.h"
#include "server/auth_middleware.h"
#include "utils/input_validator.h"
#include "utils/logger.h"
#include "utils/tracing.h"

namespace themis {
namespace server {

using json = nlohmann::json;

// ── Internal helpers ─────────────────────────────────────────────────────────

static constexpr const char* INVALID_ISOLATION_MSG =
    "Invalid isolation level. Use 'read_committed', 'snapshot', or 'serializable'";

static constexpr size_t MAX_TRANSACTION_BODY_SIZE = 1'000'000;

/**
 * @brief Validate Body Size.
 * @param[in] body Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateStringLength(), std::string().
 */
static bool validateBodySize(std::string_view body) {
    themis::utils::InputValidator validator;
    return validator.validateStringLength(std::string(body), MAX_TRANSACTION_BODY_SIZE);
}

/**
 * @brief Validate Txn Field.
 * @param[in] value Input parameter.
 * @param[in] max_len Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateStringLength(), std::string().
 */
static bool validateTxnField(std::string_view value, size_t max_len) {
    themis::utils::InputValidator validator;
    return validator.validateStringLength(std::string(value), max_len);
}

/**
 * @brief Validate Txn Table Name.
 * @param[in] table Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateTxnField(), validatePathSegment(), std::string().
 */
static bool validateTxnTableName(std::string_view table) {
    themis::utils::InputValidator validator;
    return validateTxnField(table, 128) && validator.validatePathSegment(std::string(table));
}

/**
 * @brief Parse Isolation Level.
 * @param[in] body Input parameter.
 * @param[in,out] valid Input/output parameter.
 * @param[in,out] error_msg Input/output parameter.
 * @return Return value.
 * @details Calls: contains().
 */
static IsolationLevel parseIsolationLevel(const json& body, bool* valid,
                                           std::string* error_msg) {
    *valid = true;
    if (!body.contains("isolation")) {
      return IsolationLevel::ReadCommitted;
    }
    const std::string iso_str = body["isolation"].get<std::string>();
    if (iso_str == "read_committed") {
      return IsolationLevel::ReadCommitted;
    }
    if (iso_str == "snapshot") {
      return IsolationLevel::Snapshot;
    }
    if (iso_str == "serializable") {
      return IsolationLevel::SERIALIZABLE;
    }
    *valid = false;
    *error_msg = INVALID_ISOLATION_MSG;
    return IsolationLevel::ReadCommitted;
}

static const char* isolationLevelToString(IsolationLevel iso) noexcept {
    switch (iso) {
        case IsolationLevel::SERIALIZABLE: return "serializable";
        case IsolationLevel::Snapshot:     return "snapshot";
        default:                           return "read_committed";
    }
}

static const char* rollbackOutcomeToString(
    TransactionManager::RollbackOutcome outcome) noexcept {
    switch (outcome) {
        case TransactionManager::RollbackOutcome::RolledBack: return "rolled_back";
        case TransactionManager::RollbackOutcome::RolledBackCompensationPending:
            return "rolled_back_compensation_pending";
        case TransactionManager::RollbackOutcome::NotFound: return "not_found";
        case TransactionManager::RollbackOutcome::AlreadyCompleted: return "already_completed";
        case TransactionManager::RollbackOutcome::CompetingDecision: return "competing_decision";
        case TransactionManager::RollbackOutcome::CleanupFailedOrUnknown:
            return "cleanup_failed_or_unknown";
        case TransactionManager::RollbackOutcome::CommitOutcomeUnknown:
            return "commit_outcome_unknown";
        case TransactionManager::RollbackOutcome::RecoveryRecordPending:
            return "recovery_record_pending";
        case TransactionManager::RollbackOutcome::RecoveryRecordUnknown:
            return "recovery_record_unknown";
    }
    return "cleanup_failed_or_unknown";
}

static const char* finalizationOutcomeToString(
    TransactionManager::FinalizationOutcome outcome) noexcept {
    switch (outcome) {
        case TransactionManager::FinalizationOutcome::NotAttempted:
            return "not_attempted";
        case TransactionManager::FinalizationOutcome::Committed:
            return "committed";
        case TransactionManager::FinalizationOutcome::RolledBack:
            return "rolled_back";
        case TransactionManager::FinalizationOutcome::RolledBackCompensationPending:
            return "rolled_back_compensation_pending";
        case TransactionManager::FinalizationOutcome::CommitFailedRolledBack:
            return "commit_failed_rolled_back";
        case TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown:
            return "cleanup_failed_or_unknown";
        case TransactionManager::FinalizationOutcome::RecoveryRecordPending:
            return "recovery_record_pending";
        case TransactionManager::FinalizationOutcome::RecoveryRecordUnknown:
            return "recovery_record_unknown";
        case TransactionManager::FinalizationOutcome::LostDecision:
            return "lost_decision";
    }
    return "cleanup_failed_or_unknown";
}

static const char* finalizationFailureCleanupStatus(
    TransactionManager::FinalizationOutcome outcome) noexcept {
    switch (outcome) {
        case TransactionManager::FinalizationOutcome::Committed:
        case TransactionManager::FinalizationOutcome::RecoveryRecordPending:
        case TransactionManager::FinalizationOutcome::RecoveryRecordUnknown:
            return "storage_finalization_confirmed";
        case TransactionManager::FinalizationOutcome::RolledBack:
        case TransactionManager::FinalizationOutcome::RolledBackCompensationPending:
        case TransactionManager::FinalizationOutcome::CommitFailedRolledBack:
            return "rollback_confirmed";
        case TransactionManager::FinalizationOutcome::NotAttempted:
            return "not_attempted";
        case TransactionManager::FinalizationOutcome::LostDecision:
            return "decision_not_owned";
        case TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown:
            return "failed_or_unknown";
    }
    return "failed_or_unknown";
}

static http::status finalizationFailureHttpStatus(
    TransactionManager::FinalizationOutcome outcome) noexcept {
    switch (outcome) {
        case TransactionManager::FinalizationOutcome::NotAttempted:
            return http::status::not_found;
        case TransactionManager::FinalizationOutcome::LostDecision:
            return http::status::conflict;
        default:
            return http::status::internal_server_error;
    }
}

static const char* stagedBeginFailureStatus(
    TransactionManager::RollbackOutcome outcome) noexcept {
    switch (outcome) {
        case TransactionManager::RollbackOutcome::RolledBack: return "staging_failed";
        case TransactionManager::RollbackOutcome::RolledBackCompensationPending:
            return "compensation_pending";
        case TransactionManager::RollbackOutcome::NotFound: return "not_found";
        case TransactionManager::RollbackOutcome::AlreadyCompleted: return "already_completed";
        case TransactionManager::RollbackOutcome::CompetingDecision: return "competing_decision";
        case TransactionManager::RollbackOutcome::CleanupFailedOrUnknown:
            return "rollback_unknown";
        case TransactionManager::RollbackOutcome::CommitOutcomeUnknown:
            return "commit_outcome_unknown";
        case TransactionManager::RollbackOutcome::RecoveryRecordPending:
        case TransactionManager::RollbackOutcome::RecoveryRecordUnknown:
            return "rollback_unknown";
    }
    return "rollback_unknown";
}

static http::status stagedBeginFailureHttpStatus(
    TransactionManager::RollbackOutcome outcome) noexcept {
    return outcome == TransactionManager::RollbackOutcome::AlreadyCompleted ||
                   outcome == TransactionManager::RollbackOutcome::CompetingDecision
        ? http::status::conflict
        : http::status::internal_server_error;
}

TransactionApiHandler::TransactionApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<TransactionManager> tx_manager,
    std::shared_ptr<AuthMiddleware> auth
)
    : storage_(std::move(storage))
    , tx_manager_(std::move(tx_manager))
    , auth_(std::move(auth))
{
}

/**
 * @brief Handle Transaction.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), body(), empty(), setStatus(), makeErrorResponse(), validateBodySize(), json::parse(), parseIsolationLevel().
 */
http::response<http::string_body> TransactionApiHandler::handleTransaction(
    const http::request<http::string_body>& req
) {
    // POST /transaction – execute a list of operations atomically.
    //
    // Expected request body:
    // {
    //   "isolation": "read_committed" | "snapshot" | "serializable",  // optional, default read_committed
    //   "operations": [
    //     { "type": "put",    "table": "...", "key": "...", "data": { ... } },
    //     { "type": "delete", "table": "...", "key": "..." },
    //     ...
    //   ]
    // }
    //
    // Response body:
    // {
    //   "transaction_id": 42,
    //   "status": "committed",
    //   "applied": 2,
    //   "errors": []
    // }
    auto span = Tracer::startSpan("POST /transaction");
    std::optional<TransactionManager::TransactionId> active_txn_id;
    try {
        if (req.body().empty()) {
            span.setStatus(false, "Request body is required");
            return makeErrorResponse(http::status::bad_request,
                "Request body is required", req);
        }
        if (!validateBodySize(req.body())) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }
        json body = json::parse(req.body());

        // --- Parse isolation level ---
        bool iso_valid = true;
        std::string iso_error = {};
        IsolationLevel isolation = parseIsolationLevel(body, &iso_valid, &iso_error);
        if (!iso_valid) {
            span.setStatus(false, iso_error);
            return makeErrorResponse(http::status::bad_request, iso_error, req);
        }

        // --- Validate operations array ---
        if (!body.contains("operations") || !body["operations"].is_array()) {
            return makeErrorResponse(http::status::bad_request,
                "Missing or invalid 'operations' array", req);
        }
        const json& ops = body["operations"];
        if (ops.empty()) {
            return makeErrorResponse(http::status::bad_request,
                "'operations' array must not be empty", req);
        }

        // --- Begin transaction ---
        auto txn_id = tx_manager_->beginTransaction(isolation);
        active_txn_id = txn_id;
        auto txn = tx_manager_->getTransaction(txn_id);
        if (!txn) {
            return makeErrorResponse(http::status::internal_server_error,
                "Failed to create transaction", req);
        }

        // --- Apply operations ---
        int applied = 0;
        json errors_array = json::array();
        TransactionManager::FinalizationOutcome operation_finalization =
            TransactionManager::FinalizationOutcome::NotAttempted;

        for (size_t i = 0; i < ops.size(); ++i) {
            const json& op = ops[i];

            if (!op.contains("type") || !op["type"].is_string()) {
                errors_array.push_back({{"index", i}, {"error", "Missing 'type' field"}});
                continue;
            }
            if (!op.contains("table") || !op["table"].is_string()) {
                errors_array.push_back({{"index", i}, {"error", "Missing 'table' field"}});
                continue;
            }
            if (!op.contains("key") || !op["key"].is_string()) {
                errors_array.push_back({{"index", i}, {"error", "Missing 'key' field"}});
                continue;
            }

            const std::string op_type = op["type"].get<std::string>();
            const std::string table   = op["table"].get<std::string>();
            const std::string key     = op["key"].get<std::string>();

            if (!validateTxnField(op_type, 64)) {
                errors_array.push_back({{"index", i}, {"error", "Field 'type' exceeds maximum allowed length"}});
                continue;
            }
            if (!validateTxnTableName(table)) {
                errors_array.push_back({{"index", i}, {"error", "Field 'table' contains invalid characters or length"}});
                continue;
            }
            if (!validateTxnField(key, 512)) {
                errors_array.push_back({{"index", i}, {"error", "Field 'key' exceeds maximum allowed length"}});
                continue;
            }

            TransactionManager::Status status;
            if (op_type == "put") {
                // Build entity from provided data field
                const json& data = op.value("data", json::object());
                BaseEntity entity = BaseEntity::fromJson(key, data.dump());
                status = txn->putEntity(table, entity);
            } else if (op_type == "delete") {
                status = txn->eraseEntity(table, key);
            } else if (op_type == "optimistic_put") {
                // OCC: write entity only if version matches expected_version
                if (!op.contains("expected_version") || !op["expected_version"].is_number_unsigned()) {
                    errors_array.push_back({{"index", i},
                        {"error", "optimistic_put requires 'expected_version' (unsigned int)"}});
                    continue;
                }
                const uint64_t expected_version = op["expected_version"].get<uint64_t>();
                const json& data = op.value("data", json::object());
                BaseEntity entity = BaseEntity::fromJson(key, data.dump());
                status = txn->optimisticPut(table, entity, expected_version);
            } else if (op_type == "optimistic_erase") {
                // OCC: delete entity only if version matches expected_version
                if (!op.contains("expected_version") || !op["expected_version"].is_number_unsigned()) {
                    errors_array.push_back({{"index", i},
                        {"error", "optimistic_erase requires 'expected_version' (unsigned int)"}});
                    continue;
                }
                const uint64_t expected_version = op["expected_version"].get<uint64_t>();
                status = txn->optimisticErase(table, key, expected_version);
            } else {
                errors_array.push_back({{"index", i},
                    {"error", "Unknown op type '" + op_type + "'. Use 'put', 'delete', 'optimistic_put', or 'optimistic_erase'"}});
                continue;
            }

            if (status.ok) {
                ++applied;
            } else {
                errors_array.push_back({{"index", i}, {"error", status.message}});
                if (status.finalization_outcome !=
                    TransactionManager::FinalizationOutcome::NotAttempted) {
                    operation_finalization = status.finalization_outcome;
                }
            }
        }

        // --- Commit or rollback depending on errors ---
        if (!errors_array.empty()) {
            if (operation_finalization ==
                TransactionManager::FinalizationOutcome::RolledBack) {
                active_txn_id.reset();
                json resp = {
                    {"transaction_id", txn_id},
                    {"status", "rolled_back"},
                    {"applied", 0},
                    {"errors", errors_array},
                    {"rollback_outcome", "rolled_back"}
                };
                return makeResponse(http::status::conflict, resp.dump(2), req);
            }
            if (operation_finalization ==
                TransactionManager::FinalizationOutcome::
                    RolledBackCompensationPending) {
                active_txn_id.reset();
                json resp = {
                    {"transaction_id", txn_id},
                    {"status", "compensation_pending"},
                    {"applied", 0},
                    {"errors", errors_array},
                    {"rollback_outcome", "rolled_back_compensation_pending"}
                };
                return makeResponse(
                    http::status::internal_server_error, resp.dump(2), req);
            }
            if (operation_finalization ==
                TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown) {
                active_txn_id.reset();
                json resp = {
                    {"transaction_id", txn_id},
                    {"status", "rollback_unknown"},
                    {"applied", 0},
                    {"errors", errors_array},
                    {"rollback_outcome", "cleanup_failed_or_unknown"}
                };
                return makeResponse(
                    http::status::internal_server_error, resp.dump(2), req);
            }
            const auto rollback_outcome =
                tx_manager_->rollbackTransactionOutcome(txn_id);
            active_txn_id.reset();
            if (rollback_outcome != TransactionManager::RollbackOutcome::RolledBack) {
                const bool cleanup_error =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::CleanupFailedOrUnknown;
                const bool commit_outcome_unknown =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::CommitOutcomeUnknown;
                const bool not_found =
                    rollback_outcome == TransactionManager::RollbackOutcome::NotFound;
                const bool already_completed =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::AlreadyCompleted;
                const bool recovery_record_pending =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::RecoveryRecordPending;
                const bool recovery_record_unknown =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::RecoveryRecordUnknown;
                const bool compensation_pending =
                    rollback_outcome ==
                    TransactionManager::RollbackOutcome::
                        RolledBackCompensationPending;
                std::string status_text = "competing_decision";
                std::string outcome_text = "competing_decision";
                if (cleanup_error) {
                    status_text = "rollback_unknown";
                    outcome_text = "cleanup_failed_or_unknown";
                } else if (commit_outcome_unknown) {
                    status_text = "commit_outcome_unknown";
                    outcome_text = "commit_outcome_unknown";
                } else if (not_found) {
                    status_text = "rollback_not_found";
                    outcome_text = "not_found";
                } else if (already_completed) {
                    status_text = "finalization_conflict";
                    outcome_text = "already_completed";
                } else if (recovery_record_pending) {
                    status_text = "recovery_record_pending";
                    outcome_text = "recovery_record_pending";
                } else if (recovery_record_unknown) {
                    status_text = "recovery_record_unknown";
                    outcome_text = "recovery_record_unknown";
                } else if (compensation_pending) {
                    status_text = "compensation_pending";
                    outcome_text = "rolled_back_compensation_pending";
                }
                json resp = {
                    {"transaction_id", txn_id},
                    {"status", status_text},
                    {"applied", 0},
                    {"errors", errors_array},
                    {"rollback_outcome", outcome_text}
                };
                return makeResponse(cleanup_error || commit_outcome_unknown || not_found ||
                                    recovery_record_pending || recovery_record_unknown ||
                                    compensation_pending
                    ? http::status::internal_server_error
                    : http::status::conflict, resp.dump(2), req);
            }
            json resp = {
                {"transaction_id", txn_id},
                {"status", "rolled_back"},
                {"applied", 0},
                {"errors", errors_array},
                {"rollback_outcome", "rolled_back"}
            };
            return makeResponse(http::status::conflict, resp.dump(2), req);
        }

        auto commit_status = tx_manager_->commitTransaction(txn_id);
        active_txn_id.reset();
        if (!commit_status.ok) {
            const auto outcome = commit_status.finalization_outcome;
            const bool record_publication_unconfirmed =
                outcome == TransactionManager::FinalizationOutcome::RecoveryRecordPending ||
                outcome == TransactionManager::FinalizationOutcome::RecoveryRecordUnknown;
            const bool rollback_confirmed =
                outcome == TransactionManager::FinalizationOutcome::RolledBack ||
                outcome == TransactionManager::FinalizationOutcome::
                    RolledBackCompensationPending ||
                outcome == TransactionManager::FinalizationOutcome::CommitFailedRolledBack;
            json resp = {
                {"transaction_id", txn_id},
                {"status", "failed"},
                {"applied", applied},
                {"error", commit_status.message},
                {"finalization_outcome", finalizationOutcomeToString(outcome)},
                {"cleanup_status",
                    record_publication_unconfirmed
                        ? "storage_finalization_confirmed"
                        : rollback_confirmed
                            ? "rollback_confirmed"
                            : "failed_or_unknown"}
            };
            return makeResponse(http::status::internal_server_error, resp.dump(2), req);
        }

        THEMIS_INFO("Transaction {} committed: {} operation(s) applied", txn_id, applied);
        json resp = {
            {"transaction_id", txn_id},
            {"status", "committed"},
            {"applied", applied},
            {"errors", errors_array}
        };
        return makeResponse(http::status::ok, resp.dump(2), req);

    } catch (const json::exception& e) {
        if (active_txn_id) {
            const auto rollback = tx_manager_->rollbackTransactionOutcome(*active_txn_id);
            const auto rollback_detail =
                rollback == TransactionManager::RollbackOutcome::RolledBack
                    ? "; rollback confirmed"
                    : rollback == TransactionManager::RollbackOutcome::
                                      RolledBackCompensationPending
                        ? "; rollback confirmed; compensation remains retryable"
                    : rollback == TransactionManager::RollbackOutcome::CommitOutcomeUnknown
                        ? "; commit outcome remains unknown despite confirmed cleanup"
                        : "; rollback cleanup failed, unknown, or superseded";
            return makeErrorResponse(http::status::bad_request,
                "Invalid JSON: " + std::string(e.what()) +
                rollback_detail, req);
        }
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        if (active_txn_id) {
            const auto rollback = tx_manager_->rollbackTransactionOutcome(*active_txn_id);
            const auto rollback_detail =
                rollback == TransactionManager::RollbackOutcome::RolledBack
                    ? "; rollback confirmed"
                    : rollback == TransactionManager::RollbackOutcome::
                                      RolledBackCompensationPending
                        ? "; rollback confirmed; compensation remains retryable"
                    : rollback == TransactionManager::RollbackOutcome::CommitOutcomeUnknown
                        ? "; commit outcome remains unknown despite confirmed cleanup"
                        : "; rollback cleanup failed, unknown, or superseded";
            return makeErrorResponse(http::status::internal_server_error,
                "Error: " + std::string(e.what()) +
                rollback_detail, req);
        }
        return makeErrorResponse(http::status::internal_server_error,
            "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Begin.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), body(), empty(), validateBodySize(), setStatus(), makeErrorResponse(), json::parse(), parseIsolationLevel().
 */
http::response<http::string_body> TransactionApiHandler::handleBegin(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("POST /transaction/begin");
    std::optional<TransactionManager::TransactionId> active_txn_id;
    // Implementation moved from http_server.cpp handleTransactionBegin()
    try {
        json body = json::object();
        IsolationLevel isolation = IsolationLevel::ReadCommitted;

        if (!req.body().empty()) {
            if (!validateBodySize(req.body())) {
                span.setStatus(false, "Request body exceeds maximum allowed size");
                return makeErrorResponse(http::status::bad_request,
                    "Request body exceeds maximum allowed size", req);
            }
            body = json::parse(req.body());
            if (!body.is_object()) {
                span.setStatus(false, "Request body must be an object");
                return makeErrorResponse(http::status::bad_request,
                    "Request body must be an object", req);
            }
            bool iso_valid = true;
            std::string iso_error = {};
            isolation = parseIsolationLevel(body, &iso_valid, &iso_error);
            if (!iso_valid) {
                span.setStatus(false, iso_error);
                return makeErrorResponse(http::status::bad_request, iso_error, req);
            }
        }

        struct InitialOperation {
            std::string type;
            std::string table;
            std::optional<BaseEntity> entity;
            std::string key;
        };
        std::vector<InitialOperation> operations;
        if (body.contains("operations")) {
            if (!body["operations"].is_array()) {
                return makeErrorResponse(http::status::bad_request,
                    "'operations' must be an array", req);
            }
            operations.reserve(body["operations"].size());
            for (const auto& operation : body["operations"]) {
                if (!operation.is_object() ||
                    !operation.contains("type") || !operation["type"].is_string() ||
                    !operation.contains("table") || !operation["table"].is_string() ||
                    !operation.contains("key") || !operation["key"].is_string()) {
                    return makeErrorResponse(http::status::bad_request,
                        "Each operation requires string 'type', 'table', and 'key' fields", req);
                }

                InitialOperation parsed;
                parsed.type = operation["type"].get<std::string>();
                parsed.table = operation["table"].get<std::string>();
                parsed.key = operation["key"].get<std::string>();
                if (parsed.type != "put" && parsed.type != "delete") {
                    return makeErrorResponse(http::status::bad_request,
                        "Initial operations support only 'put' and 'delete'", req);
                }
                if (!validateTxnTableName(parsed.table)) {
                    return makeErrorResponse(http::status::bad_request,
                        "Field 'table' contains invalid characters or length", req);
                }
                if (!validateTxnField(parsed.key, 512)) {
                    return makeErrorResponse(http::status::bad_request,
                        "Field 'key' exceeds maximum allowed length", req);
                }
                if (parsed.type == "put") {
                    const auto data = operation.value("data", json::object());
                    if (!data.is_object()) {
                        return makeErrorResponse(http::status::bad_request,
                            "Field 'data' must be an object for put operations", req);
                    }
                    parsed.entity.emplace(BaseEntity::fromJson(parsed.key, data.dump()));
                }
                operations.push_back(std::move(parsed));
            }
        }

        auto txn_id = tx_manager_->beginTransaction(isolation);
        active_txn_id = txn_id;
        span.setAttribute("transaction.id", static_cast<int64_t>(txn_id));
        span.setAttribute("transaction.isolation", isolationLevelToString(isolation));

        if (!operations.empty()) {
            auto transaction = tx_manager_->getTransaction(txn_id);
            if (!transaction) {
                const auto rollback = tx_manager_->rollbackTransactionOutcome(txn_id);
                active_txn_id.reset();
                json response = {
                    {"transaction_id", txn_id},
                    {"status", stagedBeginFailureStatus(rollback)},
                    {"error", "Transaction became unavailable while staging initial operations"},
                    {"rollback_outcome", rollbackOutcomeToString(rollback)}
                };
                return makeResponse(stagedBeginFailureHttpStatus(rollback),
                                    response.dump(2), req);
            }

            for (const auto& operation : operations) {
                const auto status = operation.type == "put"
                    ? transaction->putEntity(operation.table, *operation.entity)
                    : transaction->eraseEntity(operation.table, operation.key);
                if (!status.ok) {
                    auto rollback = TransactionManager::RollbackOutcome::NotFound;
                    if (status.finalization_outcome ==
                        TransactionManager::FinalizationOutcome::RolledBack) {
                        rollback = TransactionManager::RollbackOutcome::RolledBack;
                    } else if (status.finalization_outcome ==
                               TransactionManager::FinalizationOutcome::
                                   RolledBackCompensationPending) {
                        rollback =
                            TransactionManager::RollbackOutcome::
                                RolledBackCompensationPending;
                    } else if (status.finalization_outcome ==
                               TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown) {
                        rollback = TransactionManager::RollbackOutcome::CleanupFailedOrUnknown;
                    } else {
                        rollback = tx_manager_->rollbackTransactionOutcome(txn_id);
                    }
                    active_txn_id.reset();
                    json response = {
                        {"transaction_id", txn_id},
                        {"status", stagedBeginFailureStatus(rollback)},
                        {"error", status.message},
                        {"rollback_outcome", rollbackOutcomeToString(rollback)}
                    };
                    return makeResponse(stagedBeginFailureHttpStatus(rollback),
                                        response.dump(2), req);
                }
            }
        }

        json response = {
            {"transaction_id", txn_id},
            {"isolation", isolationLevelToString(isolation)},
            {"status", "active"}
        };
        if (body.contains("operations")) {
            response["staged"] = operations.size();
        }

        span.setStatus(true);
        active_txn_id.reset();
        return makeResponse(http::status::ok, response.dump(2), req);
    } catch (const json::exception& e) {
        std::string rollback_detail;
        if (active_txn_id) {
            const auto rollback = tx_manager_->rollbackTransactionOutcome(*active_txn_id);
            active_txn_id.reset();
            rollback_detail = rollback == TransactionManager::RollbackOutcome::RolledBack
                ? "; rollback confirmed"
                : "; rollback outcome is " + std::string(rollbackOutcomeToString(rollback));
        }
        span.recordError(e.what());
        span.setStatus(false, "Invalid JSON");
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()) + rollback_detail, req);
    } catch (const std::exception& e) {
        std::string rollback_detail;
        if (active_txn_id) {
            const auto rollback = tx_manager_->rollbackTransactionOutcome(*active_txn_id);
            active_txn_id.reset();
            rollback_detail = rollback == TransactionManager::RollbackOutcome::RolledBack
                ? "; rollback confirmed"
                : "; rollback outcome is " + std::string(rollbackOutcomeToString(rollback));
        }
        span.recordError(e.what());
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::internal_server_error,
            "Error: " + std::string(e.what()) + rollback_detail, req);
    }
}

/**
 * @brief Handle Commit.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), validateBodySize(), body(), setStatus(), makeErrorResponse(), json::parse(), contains(), setAttribute().
 */
http::response<http::string_body> TransactionApiHandler::handleCommit(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("POST /transaction/commit");
    // Implementation moved from http_server.cpp handleTransactionCommit()
    try {
        if (!validateBodySize(req.body())) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }
        json body = json::parse(req.body());
        
        if (!body.contains("transaction_id")) {
            span.setStatus(false, "Missing transaction_id");
            return makeErrorResponse(http::status::bad_request, "Missing 'transaction_id'", req);
        }
        
        TransactionManager::TransactionId txn_id = body["transaction_id"];
        span.setAttribute("transaction.id", static_cast<int64_t>(txn_id));
        
        auto status = tx_manager_->commitTransaction(txn_id);
        const auto outcome = status.finalization_outcome;
        const bool committed =
            status.ok &&
            outcome == TransactionManager::FinalizationOutcome::Committed;

        if (committed) {
            span.setStatus(true);
            json response = {
                {"transaction_id", txn_id},
                {"status", "committed"},
                {"message", "Transaction committed successfully"}
            };
            return makeResponse(http::status::ok, response.dump(2), req);
        } else {
            const std::string error = status.message.empty()
                ? "Commit did not confirm finalization"
                : status.message;
            span.setStatus(false, error);
            json response = {
                {"transaction_id", txn_id},
                {"status", "failed"},
                {"error", error},
                {"finalization_outcome", finalizationOutcomeToString(outcome)},
                {"cleanup_status", finalizationFailureCleanupStatus(outcome)}
            };
            return makeResponse(
                finalizationFailureHttpStatus(outcome), response.dump(2), req);
        }
    } catch (const json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "Invalid JSON");
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Rollback.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), validateBodySize(), body(), setStatus(), makeErrorResponse(), json::parse(), contains(), setAttribute().
 */
http::response<http::string_body> TransactionApiHandler::handleRollback(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("POST /transaction/rollback");
    // Implementation moved from http_server.cpp handleTransactionRollback()
    try {
        if (!validateBodySize(req.body())) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }
        json body = json::parse(req.body());
        
        if (!body.contains("transaction_id")) {
            span.setStatus(false, "Missing transaction_id");
            return makeErrorResponse(http::status::bad_request, "Missing 'transaction_id'", req);
        }
        
        TransactionManager::TransactionId txn_id = body["transaction_id"];
        span.setAttribute("transaction.id", static_cast<int64_t>(txn_id));
        
        const auto outcome = tx_manager_->rollbackTransactionOutcome(txn_id);
        http::status http_status = http::status::ok;
        std::string status_text;
        std::string message;
        switch (outcome) {
            case TransactionManager::RollbackOutcome::RolledBack:
                span.setStatus(true);
                status_text = "rolled_back";
                message = "Transaction rolled back successfully";
                break;
            case TransactionManager::RollbackOutcome::RolledBackCompensationPending:
                http_status = http::status::internal_server_error;
                status_text = "compensation_pending";
                message =
                    "Transaction storage rollback is confirmed; compensation is retryable";
                break;
            case TransactionManager::RollbackOutcome::NotFound:
                http_status = http::status::not_found;
                status_text = "not_found";
                message = "Transaction ID is unknown";
                break;
            case TransactionManager::RollbackOutcome::AlreadyCompleted:
                http_status = http::status::conflict;
                status_text = "already_completed";
                message = "Transaction is no longer active";
                break;
            case TransactionManager::RollbackOutcome::CompetingDecision:
                http_status = http::status::conflict;
                status_text = "competing_decision";
                message = "Another terminal decision owns this transaction";
                break;
            case TransactionManager::RollbackOutcome::CleanupFailedOrUnknown:
                http_status = http::status::internal_server_error;
                status_text = "rollback_unknown";
                message = "RocksDB did not confirm rollback cleanup";
                break;
            case TransactionManager::RollbackOutcome::CommitOutcomeUnknown:
                http_status = http::status::internal_server_error;
                status_text = "commit_outcome_unknown";
                message =
                    "Commit outcome remains unknown after storage cleanup was confirmed";
                break;
            case TransactionManager::RollbackOutcome::RecoveryRecordPending:
                http_status = http::status::internal_server_error;
                status_text = "recovery_record_pending";
                message =
                    "Rollback is confirmed but its recovery record is not yet published";
                break;
            case TransactionManager::RollbackOutcome::RecoveryRecordUnknown:
                http_status = http::status::internal_server_error;
                status_text = "recovery_record_unknown";
                message =
                    "Rollback is confirmed but recovery record publication is ambiguous";
                break;
        }
        if (http_status != http::status::ok) {
            span.setStatus(false, message);
        }
        json response = {
            {"transaction_id", txn_id},
            {"status", status_text},
            {"message", message},
            {"rollback_outcome",
                outcome == TransactionManager::RollbackOutcome::RolledBack
                    ? "rolled_back"
                    : outcome == TransactionManager::RollbackOutcome::
                                      RolledBackCompensationPending
                        ? "rolled_back_compensation_pending"
                    : outcome == TransactionManager::RollbackOutcome::NotFound
                        ? "not_found"
                        : outcome == TransactionManager::RollbackOutcome::AlreadyCompleted
                            ? "already_completed"
                            : outcome == TransactionManager::RollbackOutcome::CompetingDecision
                                ? "competing_decision"
                                : outcome == TransactionManager::RollbackOutcome::CommitOutcomeUnknown
                                    ? "commit_outcome_unknown"
                                    : outcome == TransactionManager::RollbackOutcome::RecoveryRecordPending
                                        ? "recovery_record_pending"
                                        : outcome == TransactionManager::RollbackOutcome::RecoveryRecordUnknown
                                            ? "recovery_record_unknown"
                                    : "cleanup_failed_or_unknown"}
        };
        return makeResponse(http_status, response.dump(2), req);
    } catch (const json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "Invalid JSON");
        return makeErrorResponse(http::status::bad_request, "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Stats.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), getStats(), makeResponse(), dump(), makeErrorResponse(), std::string(), what().
 */
http::response<http::string_body> TransactionApiHandler::handleStats(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("GET /transaction/stats");
    // Implementation moved from http_server.cpp handleTransactionStats()
    try {
        auto stats = tx_manager_->getStats();
        
        json response = {
            {"total_begun", stats.total_begun},
            {"total_committed", stats.total_committed},
            {"total_aborted", stats.total_aborted},
            {"active_count", stats.active_count},
            {"avg_duration_ms", stats.avg_duration_ms},
            {"max_duration_ms", stats.max_duration_ms},
            {"success_rate", stats.total_begun > 0 
                ? static_cast<double>(stats.total_committed) / stats.total_begun 
                : 0.0}
        };
        
        return makeResponse(http::status::ok, response.dump(2), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error, "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Get Version.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), body(), empty(), setStatus(), makeErrorResponse(), validateBodySize(), json::parse(), contains().
 */
http::response<http::string_body> TransactionApiHandler::handleGetVersion(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("GET /transaction/version");
    // GET /transaction/version
    //
    // Request body:
    // {
    //   "transaction_id": 42,
    //   "table": "users",
    //   "key": "u1"
    // }
    //
    // Response body:
    // { "transaction_id": 42, "table": "users", "key": "u1", "version": 3 }
    //
    // Returns version 0 when the entity does not exist.
    try {
        if (req.body().empty()) {
            span.setStatus(false, "Request body is required");
            return makeErrorResponse(http::status::bad_request,
                "Request body is required", req);
        }
        if (!validateBodySize(req.body())) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }
        json body = json::parse(req.body());

        if (!body.contains("transaction_id")) {
            span.setStatus(false, "Missing transaction_id");
            return makeErrorResponse(http::status::bad_request, "Missing 'transaction_id'", req);
        }
        if (!body.contains("table") || !body["table"].is_string()) {
            span.setStatus(false, "Missing table");
            return makeErrorResponse(http::status::bad_request, "Missing 'table'", req);
        }
        if (!body.contains("key") || !body["key"].is_string()) {
            span.setStatus(false, "Missing key");
            return makeErrorResponse(http::status::bad_request, "Missing 'key'", req);
        }

        TransactionManager::TransactionId txn_id = body["transaction_id"];
        const std::string table = body["table"].get<std::string>();
        const std::string key   = body["key"].get<std::string>();
        if (!validateTxnTableName(table)) {
            span.setStatus(false, "Invalid table");
            return makeErrorResponse(http::status::bad_request,
                "Field 'table' contains invalid characters or length", req);
        }
        if (!validateTxnField(key, 512)) {
            span.setStatus(false, "Invalid key length");
            return makeErrorResponse(http::status::bad_request,
                "Field 'key' exceeds maximum allowed length", req);
        }
        span.setAttribute("transaction.id", static_cast<int64_t>(txn_id));
        span.setAttribute("transaction.table", table);
        span.setAttribute("transaction.key", key);

        auto txn = tx_manager_->getTransaction(txn_id);
        if (!txn) {
            span.setStatus(false, "Transaction not found");
            return makeErrorResponse(http::status::not_found,
                "Transaction " + std::to_string(txn_id) + " not found or already completed", req);
        }

        auto version_result = txn->getEntityVersion(table, key);
        if (!version_result) {
            return makeErrorResponse(http::status::internal_server_error,
                version_result.error().message(), req);
        }
        const auto& version = version_result.value();
        if (!version.has_value()) {
            return makeErrorResponse(http::status::internal_server_error,
                "Entity version marker could not be read or decoded", req);
        }

        json response = {
            {"transaction_id", txn_id},
            {"table", table},
            {"key", key},
            {"version", *version}
        };
        return makeResponse(http::status::ok, response.dump(2), req);

    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error,
            "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Handle Explain.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), std::string(), target(), find(), substr(), size(), setStatus(), makeErrorResponse().
 */
http::response<http::string_body> TransactionApiHandler::handleExplain(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("GET /transaction/:id/explain");
    // GET /transaction/{id}/explain
    // Extract the transaction ID from the URL path: /transaction/<id>/explain
    try {
        std::string target = std::string(req.target());
        auto qpos = target.find('?');
        if (qpos != std::string::npos) {
            target = target.substr(0, qpos);
        }

        const std::string prefix = "/transaction/";
        const std::string suffix = "/explain";
        if (target.size() < prefix.size() + suffix.size() ) {
            span.setStatus(false, "Invalid path");
            return makeErrorResponse(http::status::bad_request,
                "Invalid path: expected /transaction/{id}/explain", req);
        }

        const auto id_start = prefix.size();
        const auto id_end = target.find(suffix, id_start);
        if (id_end == std::string::npos) {
            span.setStatus(false, "Invalid path");
            return makeErrorResponse(http::status::bad_request,
                "Invalid path: expected /transaction/{id}/explain", req);
        }

        const std::string id_str = target.substr(id_start, id_end - id_start);
        uint64_t txn_id = 0;
        try {
            txn_id = std::stoull(id_str);
        } catch (...) {
            THEMIS_WARN("transaction_api_handler: unhandled exception caught");
            span.setStatus(false, "Invalid transaction ID");
            return makeErrorResponse(http::status::bad_request,
                "Invalid transaction ID: '" + id_str + "'", req);
        }

        span.setAttribute("transaction.id", static_cast<int64_t>(txn_id));
        auto result = tx_manager_->explainTransaction(txn_id);
        if (!result) {
            span.setStatus(false, "Transaction not found");
            return makeErrorResponse(http::status::not_found,
                "Transaction " + id_str + " not found", req);
        }

        json locks_json = json::array();
        for (const auto& lock : result->locks_held) {
            locks_json.push_back({{"key", lock.key}, {"lock_type", lock.lock_type}});
        }

        json write_set_json = json::array();
        for (const auto& entry : result->write_set) {
            write_set_json.push_back({{"key", entry.key}, {"operation", entry.operation}});
        }

        json response = {
            {"transaction_id",  result->txn_id},
            {"isolation_level", result->isolation_level},
            {"duration_ms",     result->duration_ms},
            {"is_finished",     result->is_finished},
            {"locks_held",      locks_json},
            {"write_set",       write_set_json}
        };

        return makeResponse(http::status::ok, response.dump(2), req);
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::internal_server_error,
            "Error: " + std::string(e.what()), req);
    }
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> TransactionApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    // Helper implementation following http_server.cpp pattern
    json error_body = {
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
http::response<http::string_body> TransactionApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    // Helper implementation following http_server.cpp pattern
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    res.prepare_payload();
    return res;
}

} // namespace server
} // namespace themis


