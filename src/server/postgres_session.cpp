/**
 * @file postgres_session.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include "server/postgres_session.h"
#include <stdexcept>
#include "query/relational_sql_executor.h"
#include "version.h"
#include <boost/beast/core.hpp>
#include <algorithm>
#include <iostream>
#include <cctype>
#include <cstring>
#include <limits>
#include <string_view>
#include "utils/logger.h"

namespace {
    [[nodiscard]] std::uint16_t readU16(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size() || bytes.size() - offset < 2) {
            throw std::runtime_error("truncated 16-bit integer");
        }
        const auto value = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(bytes[offset]) << 8) |
            static_cast<std::uint16_t>(bytes[offset + 1]));
        offset += 2;
        return value;
    }

    [[nodiscard]] std::uint32_t readU32(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size() || bytes.size() - offset < 4) {
            throw std::runtime_error("truncated 32-bit integer");
        }
        const auto value =
            (static_cast<std::uint32_t>(bytes[offset]) << 24) |
            (static_cast<std::uint32_t>(bytes[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(bytes[offset + 2]) << 8) |
            static_cast<std::uint32_t>(bytes[offset + 3]);
        offset += 4;
        return value;
    }

    [[nodiscard]] std::string readCString(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size()) {
            throw std::runtime_error("invalid C string offset");
        }
        const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
        const auto terminator = std::find(begin, bytes.end(), uint8_t{0});
        if (terminator == bytes.end()) {
            throw std::runtime_error("unterminated C string");
        }
        std::string value(
            reinterpret_cast<const char*>(bytes.data() + offset),
            static_cast<std::size_t>(terminator - begin));
        offset += value.size() + 1;
        return value;
    }

    /**
     * @brief Log Current Exception.
     * @param[in] context Input parameter.
     * @details Calls: what().
     */
    void logCurrentException(const char* context) {
        try {
            throw;
        } catch (const std::exception& e) {
            std::cerr << "[PostgresSession] " << context << ": " << e.what() << "\n";
        } catch (...) {
            std::cerr << "[PostgresSession] " << context << ": unknown exception\n";
        }
    }

    [[nodiscard]] std::string normalizedSqlCommand(std::string_view sql) {
        std::string result;
        result.reserve(sql.size());
        bool pending_space = false;
        for (const auto raw : sql) {
            const auto ch = static_cast<unsigned char>(raw);
            if (std::isspace(ch)) {
                pending_space = !result.empty();
                continue;
            }
            if (pending_space) {
                result.push_back(' ');
                pending_space = false;
            }
            result.push_back(
                static_cast<char>(std::toupper(ch)));
        }
        return result;
    }

    [[nodiscard]] bool isSerializableBegin(const std::string& command) {
        if (command == "BEGIN" ||
            command == "BEGIN TRANSACTION" ||
            command == "START TRANSACTION") {
            return true;
        }
        return command ==
                   "BEGIN ISOLATION LEVEL SERIALIZABLE" ||
               command ==
                   "BEGIN TRANSACTION ISOLATION LEVEL SERIALIZABLE" ||
               command ==
                   "START TRANSACTION ISOLATION LEVEL SERIALIZABLE";
    }

    [[nodiscard]] std::string executionSqlState(const themis::Error& error) {
        return error.code() ==
                       themis::errors::ErrorCode::ERR_CONCURRENCY_CONFLICT
                   ? "40001"
                   : "42000";
    }
}

PostgresSession::PostgresSession(
    asio::ip::tcp::socket socket,
    std::shared_ptr<themis::query::RelationalSqlExecutor> sqlExecutor,
    std::function<void()> onClose)
    : socket_(std::move(socket))
    , readTimeoutTimer_(socket_.get_executor())
    , writeTimeoutTimer_(socket_.get_executor())
    , sqlExecutor_(std::move(sqlExecutor))
    , onClose_(std::move(onClose)) {
    if (!sqlExecutor_) {
        throw std::invalid_argument(
            "PostgresSession requires the host relational SQL provider");
    }
    receiveBuffer_.reserve(8192);
}

PostgresSession::~PostgresSession() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: store(), doRead().
 */
void PostgresSession::start() {
    bool expected = true;
    if (!stopped_.compare_exchange_strong(
            expected, false, std::memory_order_acq_rel)) {
        return;
    }
    doRead();
}

/**
 * @brief Stop.
 * @details Calls: exchange(), weak_from_this(), closeSocket(), lock(), asio::dispatch(), get_executor(), close_fn().
 */
void PostgresSession::stop() {
    if (stopped_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    auto weak_self = weak_from_this();
    if (auto self = weak_self.lock()) {
        asio::dispatch(socket_.get_executor(), [self]() {
            self->closeSocket();
        });
        return;
    }
    closeSocket();
}

/**
 * @brief Close Socket.
 * @details Calls: cancel(), lock(), clear(), shutdown(), close().
 */
void PostgresSession::closeSocket() {
    rollbackActiveTransaction("session close");
    boost::beast::error_code ec;
    readTimeoutTimer_.cancel();
    writeTimeoutTimer_.cancel();
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        writeQueue_.clear();
        writeInProgress_ = false;
    }
    socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    if (!closeNotified_.exchange(true, std::memory_order_acq_rel) && onClose_) {
        auto callback = std::move(onClose_);
        try {
            callback();
        } catch (...) {
            THEMIS_WARN(
                "postgres_session: close callback raised an exception");
        }
    }
}

/**
 * @brief Arm Read Timeout.
 * @details Calls: shared_from_this(), expires_after(), async_wait(), load(), sendErrorResponse(), stop(), THEMIS_WARN(), logCurrentException().
 */
void PostgresSession::armReadTimeout() {
    auto self = shared_from_this();
    readTimeoutTimer_.expires_after(kReadTimeout);
    readTimeoutTimer_.async_wait([this, self](const boost::beast::error_code& ec) {
        if (ec || stopped_.load(std::memory_order_acquire)) {
            return;
        }
        try {
            sendErrorResponse("FAILURE", "57014", "Connection timed out while waiting for client message");
            stop();
        } catch (...) {
            THEMIS_WARN("postgres_session: unhandled exception caught");
            logCurrentException("Read-timeout handler error");
            stop();
        }
    });
}

/**
 * @brief Cancel Read Timeout.
 * @details Calls: cancel().
 */
void PostgresSession::cancelReadTimeout() {
    readTimeoutTimer_.cancel();
}

/**
 * @brief Arm Write Timeout.
 * @details Calls: shared_from_this(), expires_after(), async_wait(), load(), sendErrorResponse(), stop(), THEMIS_WARN(), logCurrentException().
 */
void PostgresSession::armWriteTimeout() {
    auto self = shared_from_this();
    writeTimeoutTimer_.expires_after(kWriteTimeout);
    writeTimeoutTimer_.async_wait([this, self](const boost::beast::error_code& ec) {
        if (ec || stopped_.load(std::memory_order_acquire)) {
            return;
        }
        try {
            sendErrorResponse("FAILURE", "57014", "Connection timed out while sending response");
            stop();
        } catch (...) {
            THEMIS_WARN("postgres_session: unhandled exception caught");
            logCurrentException("Write-timeout handler error");
            stop();
        }
    });
}

/**
 * @brief Cancel Write Timeout.
 * @details Calls: cancel().
 */
void PostgresSession::cancelWriteTimeout() {
    writeTimeoutTimer_.cancel();
}

char PostgresSession::currentTransactionStatus() const {
    std::lock_guard<std::recursive_mutex> lock(transactionMutex_);
    if (!transactionId_) {
        return 'I';
    }
    return transactionFailed_ ? 'E' : 'T';
}

void PostgresSession::rollbackActiveTransaction(
    const char* context) noexcept {
    std::lock_guard<std::recursive_mutex> lock(transactionMutex_);
    if (!transactionId_) {
        return;
    }
    const auto transaction_id = *transactionId_;
    try {
        const auto rollback =
            sqlExecutor_->rollbackTransaction(transaction_id);
        if (!rollback) {
            THEMIS_ERROR(
                "postgres_session: {} rollback failed for transaction {}: {}",
                context, transaction_id, rollback.error().context());
        }
    } catch (...) {
        THEMIS_ERROR(
            "postgres_session: {} rollback threw for transaction {}",
            context, transaction_id);
    }
    transactionId_.reset();
    transactionFailed_ = false;
}

void PostgresSession::handleStartupMessage(int32_t protocolVersion, 
                                          const std::map<std::string, std::string>& params) {
    // PostgreSQL startup message handler
    // Validate protocol version (3.0 = 196608)
    const int32_t POSTGRES_PROTOCOL_V3 = 196608; // (3 << 16) | 0
    
    if (protocolVersion != POSTGRES_PROTOCOL_V3) {
        // Send error for unsupported protocol version
        sendErrorResponse("FATAL", "08P01", 
            "Unsupported protocol version: " + std::to_string(protocolVersion) + 
            ". Expected " + std::to_string(POSTGRES_PROTOCOL_V3));
        stop();
        return;
    }
    
    // Extract database, user, and options
    auto dbIt = params.find("database");
    auto userIt = params.find("user");
    
    if (dbIt != params.end()) {
      databaseName_ = dbIt->second;
    }
    if (userIt != params.end()) {
      userName_ = userIt->second;
    }
    
    // Validate that user and database are provided
    if (userName_.empty()) {
        sendErrorResponse("FATAL", "28P01", "No user specified in connection");
        stop();
        return;
    }
    
    if (databaseName_.empty()) {
        databaseName_ = userName_; // Default database name to username
    }
    
    inStartup_.store(false, std::memory_order_release);
    
    // Implement authentication
    // For ThemisDB, we accept connections but mark them as authenticated
    // In a full implementation, this would validate against user database
    // For now, we implement trust authentication (no password required)
    // Production systems should implement MD5 or SCRAM-SHA-256
    sendAuthenticationOk();
    
    // Send server parameters
    sendParameterStatus("server_version", "14.0 (ThemisDB compatibility)");
    sendParameterStatus("server_encoding", "UTF8");
    sendParameterStatus("client_encoding", "UTF8");
    sendParameterStatus("DateStyle", "ISO, MDY");
    sendParameterStatus("TimeZone", "UTC");
    sendParameterStatus("integer_datetimes", "on");
    sendParameterStatus("standard_conforming_strings", "on");
    
    sendBackendKeyData(12345, 67890);
    sendReadyForQuery('I');
    
    isAuthenticated_.store(true, std::memory_order_release);
}

/**
 * @brief Handle Query.
 * @param[in] query Input parameter.
 * @details Calls: find_first_not_of(), sendErrorResponse(), sendReadyForQuery(), currentTransactionStatus(), substr(), find_last_not_of(), reserve(), size().
 */
void PostgresSession::handleQuery(const std::string& query) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    std::string_view trimmed = query;
    const size_t start = query.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) {
        sendErrorResponse("FAILURE", "42601", "Syntax error: empty query");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    trimmed = trimmed.substr(start);
    const size_t end = query.find_last_not_of(" \t\n\r;");
    if (end != std::string::npos && end >= start) {
        trimmed = trimmed.substr(0, end - start + 1);
    }

    const auto upperQuery = normalizedSqlCommand(trimmed);
    const auto commit =
        upperQuery == "COMMIT" || upperQuery == "END";
    const auto rollback =
        upperQuery == "ROLLBACK" || upperQuery == "ABORT";

    if (transactionId_ && transactionFailed_ && !rollback) {
        sendErrorResponse(
            "ERROR",
            "25P02",
            "current transaction is aborted; commands ignored until end of transaction block");
        sendReadyForQuery('E');
        return;
    }

    if (isSerializableBegin(upperQuery)) {
        if (transactionId_) {
            sendErrorResponse(
                "ERROR", "25001",
                "Transaction is already active");
            sendReadyForQuery(currentTransactionStatus());
            return;
        }
        const auto begun = sqlExecutor_->beginTransaction(
            themis::IsolationLevel::SERIALIZABLE);
        if (!begun) {
            sendErrorResponse(
                "ERROR", "0A000", begun.error().context());
            sendReadyForQuery('I');
            return;
        }
        if (stopped_.load(std::memory_order_acquire)) {
            static_cast<void>(
                sqlExecutor_->rollbackTransaction(*begun));
            return;
        }
        transactionId_ = *begun;
        transactionFailed_ = false;
        sendCommandComplete("BEGIN");
        sendReadyForQuery('T');
        return;
    }

    if (upperQuery.rfind("BEGIN", 0) == 0 ||
        upperQuery.rfind("START TRANSACTION", 0) == 0) {
        sendErrorResponse(
            "ERROR", "0A000",
            "Only SERIALIZABLE isolation is supported for explicit "
            "PostgreSQL compatibility transactions");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    const bool set_session_serializable =
        upperQuery ==
        "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL "
        "SERIALIZABLE";
    const bool set_transaction_serializable =
        upperQuery ==
        "SET TRANSACTION ISOLATION LEVEL SERIALIZABLE";
    if (set_session_serializable ||
        set_transaction_serializable) {
        if (set_transaction_serializable && !transactionId_) {
            sendErrorResponse(
                "ERROR", "25001",
                "SET TRANSACTION requires an active transaction");
            sendReadyForQuery('I');
            return;
        }
        sendCommandComplete("SET");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (upperQuery.find("ISOLATION LEVEL") != std::string::npos) {
        sendErrorResponse(
            "ERROR", "0A000",
            "Only SERIALIZABLE isolation is supported by this compatibility adapter");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (upperQuery == "SHOW TRANSACTION ISOLATION LEVEL" ||
        upperQuery == "SHOW DEFAULT_TRANSACTION_ISOLATION") {
        sendRowDescription({
            {"transaction_isolation", 0, 0, 25, -1, -1, 0}});
        sendDataRow(std::vector<std::string>{"serializable"});
        sendCommandComplete("SHOW");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (commit) {
        if (!transactionId_) {
            sendErrorResponse(
                "WARNING", "25P01", "there is no transaction in progress");
            sendCommandComplete("COMMIT");
            sendReadyForQuery('I');
            return;
        }
        const auto transaction_id = *transactionId_;
        const auto committed =
            sqlExecutor_->commitTransaction(transaction_id);
        if (!committed) {
            sendErrorResponse(
                "ERROR", "40001", committed.error().context());
            sendReadyForQuery('E');
            return;
        }
        transactionId_.reset();
        transactionFailed_ = false;
        sendCommandComplete("COMMIT");
        sendReadyForQuery('I');
        return;
    }

    if (rollback) {
        if (!transactionId_) {
            sendCommandComplete("ROLLBACK");
            sendReadyForQuery('I');
            return;
        }
        const auto transaction_id = *transactionId_;
        const auto rolled_back =
            sqlExecutor_->rollbackTransaction(transaction_id);
        if (!rolled_back) {
            sendErrorResponse(
                "ERROR", "40001", rolled_back.error().context());
            sendReadyForQuery('E');
            return;
        }
        transactionId_.reset();
        transactionFailed_ = false;
        sendCommandComplete("ROLLBACK");
        sendReadyForQuery('I');
        return;
    }

    if (isSchemaQuery(std::string(trimmed))) {
        sendErrorResponse(
            "ERROR",
            "0A000",
            "PostgreSQL catalog SQL is not supported by this bounded provider");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (upperQuery == "SELECT VERSION()") {
        std::vector<FieldDescription> fields = {
            {"version", 0, 0, 25, -1, -1, 0}
        };
        sendRowDescription(fields);
        sendDataRow(std::vector<std::string>{
            "PostgreSQL 14.0 (ThemisDB " THEMIS_VERSION_STRING
            " bounded relational provider)"});
        sendCommandComplete("SELECT 1");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (upperQuery == "SELECT CURRENT_DATABASE()") {
        std::vector<FieldDescription> fields = {
            {"current_database", 0, 0, 19, -1, -1, 0}
        };
        sendRowDescription(fields);
        sendDataRow(std::vector<std::string>{
            databaseName_.empty() ? "themisdb" : databaseName_});
        sendCommandComplete("SELECT 1");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (upperQuery.find("COPY") == 0) {
        sendErrorResponse(
            "ERROR", "0A000", "COPY is not supported by this bounded provider");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    const auto result = transactionId_
        ? sqlExecutor_->execute(
              std::string(trimmed), {}, *transactionId_)
        : sqlExecutor_->execute(std::string(trimmed), {});
    if (!result) {
        sendErrorResponse(
            "ERROR",
            executionSqlState(result.error()),
            result.error().context());
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (!result->columns.empty()) {
        std::vector<FieldDescription> fields;
        fields.reserve(result->columns.size());
        for (const auto& column : result->columns) {
            fields.push_back({
                column.name,
                0,
                0,
                column.type_oid,
                column.type_size,
                column.type_modifier,
                0});
        }
        sendRowDescription(std::move(fields));
    }
    for (const auto& row : result->rows) {
        sendDataRow(row);
    }
    sendCommandComplete(result->command_tag);
    sendReadyForQuery(currentTransactionStatus());
}

/**
 * @brief Handle Parse.
 * @param[in] stmt Input parameter.
 * @param[in] query Input parameter.
 * @param[in] paramTypes Input parameter.
 * @details Calls: erase(), find_first_not_of(), find_last_not_of(), empty(), sendErrorResponse(), lock(), sendParseComplete(), std::string().
 */
void PostgresSession::handleParse(const std::string& stmt, const std::string& query, 
                                 const std::vector<int32_t>& paramTypes) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    std::string trimmedQuery = query;
    const auto first = trimmedQuery.find_first_not_of(" \t\n\r");
    if (first == std::string::npos) {
        sendErrorResponse("ERROR", "42601", "Empty query string");
        return;
    }
    trimmedQuery.erase(0, first);
    const auto last = trimmedQuery.find_last_not_of(" \t\n\r;");
    if (last == std::string::npos) {
        sendErrorResponse("ERROR", "42601", "Empty query string");
        return;
    }
    trimmedQuery.erase(last + 1);

    const auto validation =
        sqlExecutor_->prepare(trimmedQuery, paramTypes);
    if (!validation) {
        sendErrorResponse("ERROR", "42601", validation.error().context());
        return;
    }
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        preparedStatements_[stmt] = {trimmedQuery, paramTypes};
    }
    sendParseComplete();
}

/**
 * @brief Handle Bind.
 * @param[in] portal Input parameter.
 * @param[in] stmt Input parameter.
 * @param[in] params Input parameter.
 * @details Calls: lock(), find(), end(), sendErrorResponse(), empty(), size(), std::to_string(), sendBindComplete().
 */
void PostgresSession::handleBind(const std::string& portal, const std::string& stmt, 
                                const std::vector<themis::query::RelationalSqlParameter>& params) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    PreparedStatement preparedStmt;
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        auto stmtIt = preparedStatements_.find(stmt);
        if (stmtIt == preparedStatements_.end()) {
            sendErrorResponse("ERROR", "26000", "Prepared statement not found: " + stmt);
            return;
        }
        preparedStmt = stmtIt->second;
    }
    std::vector<std::optional<std::string>> values;
    values.reserve(params.size());
    for (const auto& parameter : params) {
        values.push_back(parameter.text);
    }
    const auto binding = sqlExecutor_->bind(
        preparedStmt.query, preparedStmt.paramTypes, std::move(values));
    if (!binding) {
        sendErrorResponse(
            "ERROR", "22P02", binding.error().context());
        return;
    }
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        portals_[portal] = {stmt, *binding};
    }
    sendBindComplete();
}

/**
 * @brief Handle Execute.
 * @param[in] portal Input parameter.
 * @param[in] maxRows Input parameter.
 * @details Calls: lock(), find(), end(), sendErrorResponse(), reserve(), size(), std::to_string(), emplace_back().
 */
void PostgresSession::handleExecute(const std::string& portal, int32_t maxRows) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    Portal portalData;
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        auto portalIt = portals_.find(portal);
        if (portalIt == portals_.end()) {
            sendErrorResponse("ERROR", "34000", "Portal not found: " + portal);
            return;
        }
        portalData = portalIt->second;
    }

    PreparedStatement preparedStmt;
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        auto stmtIt = preparedStatements_.find(portalData.statementName);
        if (stmtIt == preparedStatements_.end()) {
            sendErrorResponse("ERROR", "26000", "Prepared statement not found");
            return;
        }
        preparedStmt = stmtIt->second;
    }
    
    if (portalData.currentRow == 0 &&
        portalData.cachedResults.empty() &&
        !portalData.resultsComplete) {
        const auto execution = transactionId_
            ? sqlExecutor_->execute(
                  preparedStmt.query,
                  portalData.params,
                  *transactionId_)
            : sqlExecutor_->execute(
                  preparedStmt.query,
                  portalData.params);
        if (!execution) {
            sendErrorResponse(
                "ERROR",
                executionSqlState(execution.error()),
                execution.error().context());
            return;
        }
        portalData.commandTag = execution->command_tag;
        portalData.cachedResults = execution->rows;
    }

    const auto remaining =
        portalData.cachedResults.size() - portalData.currentRow;
    const auto rows_to_send =
        maxRows == 0
            ? remaining
            : std::min<std::size_t>(
                  remaining, static_cast<std::size_t>(maxRows));
    for (std::size_t index = 0; index < rows_to_send; ++index) {
        sendDataRow(
            portalData.cachedResults[portalData.currentRow + index]);
    }
    portalData.currentRow += rows_to_send;
    if (portalData.currentRow >= portalData.cachedResults.size()) {
        sendCommandComplete(portalData.commandTag);
        portalData.resultsComplete = true;
    } else {
        sendPortalSuspended();
    }
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        auto portalIt = portals_.find(portal);
        if (portalIt != portals_.end()) {
            portalIt->second = std::move(portalData);
        }
    }
}

/**
 * @brief Handle Describe.
 * @param[in] type Input parameter.
 * @param[in] name Input parameter.
 * @details Uses the relational provider for schema and result metadata.
 */
void PostgresSession::handleDescribe(char type, const std::string& name) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    PreparedStatement statement;
    std::vector<themis::query::RelationalSqlParameter> parameters;
    if (type == 'S') {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        const auto it = preparedStatements_.find(name);
        if (it == preparedStatements_.end()) {
            sendErrorResponse(
                "ERROR", "26000",
                "Prepared statement not found: " + name);
            return;
        }
        statement = it->second;
        const auto parameter_types =
            sqlExecutor_->describeParameterTypes(
                statement.query, statement.paramTypes);
        if (!parameter_types) {
            sendErrorResponse(
                "ERROR", "42000", parameter_types.error().context());
            return;
        }
        parameters.reserve(parameter_types->size());
        for (const auto oid : *parameter_types) {
            parameters.push_back({oid, std::nullopt});
        }
        sendParameterDescription(*parameter_types);
    } else {
        Portal portal;
        {
            std::lock_guard<std::mutex> lock(portalsMutex_);
            const auto it = portals_.find(name);
            if (it == portals_.end()) {
                sendErrorResponse(
                    "ERROR", "34000", "Portal not found: " + name);
                return;
            }
            portal = it->second;
        }
        {
            std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
            const auto it =
                preparedStatements_.find(portal.statementName);
            if (it == preparedStatements_.end()) {
                sendErrorResponse(
                    "ERROR", "26000", "Prepared statement not found");
                return;
            }
            statement = it->second;
        }
        parameters = std::move(portal.params);
    }

    const auto description =
        sqlExecutor_->describe(statement.query, parameters);
    if (!description) {
        sendErrorResponse("ERROR", "42000", description.error().context());
        return;
    }
    if (description->empty()) {
        sendNoData();
        return;
    }
    std::vector<FieldDescription> fields;
    fields.reserve(description->size());
    for (const auto& column : *description) {
        fields.push_back({
            column.name,
            0,
            0,
            column.type_oid,
            column.type_size,
            column.type_modifier,
            0});
    }
    sendRowDescription(std::move(fields));
}

/**
 * @brief Handle Close.
 * @param[in] type Input parameter.
 * @param[in] name Input parameter.
 * @details Calls: lock(), find(), end(), erase(), sendCloseComplete().
 */
void PostgresSession::handleClose(char type, const std::string& name) {
    // PostgreSQL Close message handler
    // Closes and deallocates a prepared statement or portal
    
    if (type == 'S') {
        // Close statement
        {
            std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
            auto it = preparedStatements_.find(name);
            if (it != preparedStatements_.end()) {
                preparedStatements_.erase(it);
            }
        }
        sendCloseComplete();
    } else if (type == 'P') {
        // Close portal
        {
            std::lock_guard<std::mutex> lock(portalsMutex_);
            auto it = portals_.find(name);
            if (it != portals_.end()) {
                portals_.erase(it);
            }
        }
        sendCloseComplete();
    }
}

/**
 * @brief Handle Sync.
 * @details Calls: sendReadyForQuery(), currentTransactionStatus().
 */
void PostgresSession::handleSync() {
    // PostgreSQL Sync message handler
    // Ends extended query protocol flow and reports transaction status
    extendedProtocolFailed_ = false;
    sendReadyForQuery(currentTransactionStatus());
}

/**
 * @brief Handle Terminate.
 * @details Calls: stop().
 */
void PostgresSession::handleTerminate() {
    // PostgreSQL Terminate message handler
    stop();
}

/**
 * @brief Handle Copy Data.
 * @param[in] data Input parameter.
 * @details Calls: load(), sendErrorResponse(), dataStr(), begin(), end(), stream(), std::getline(), empty().
 */
void PostgresSession::handleCopyData(const std::vector<uint8_t>& data) {
    static_cast<void>(data);
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

/**
 * @brief Handle Copy Done.
 * @details Calls: load(), sendErrorResponse(), lock(), size(), substr(), find_first_not_of(), find_last_not_of(), clear().
 */
void PostgresSession::handleCopyDone() {
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

/**
 * @brief Handle Copy Fail.
 * @param[in] message Input parameter.
 * @details Calls: store(), lock(), clear(), sendErrorResponse().
 */
void PostgresSession::handleCopyFail(const std::string& message) {
    static_cast<void>(message);
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

// Send methods

/**
 * @brief Send Authentication Ok.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendAuthenticationOk() {
    std::vector<uint8_t> payload = {0, 0, 0, 0}; // Authentication OK
    writeMessage('R', payload);
}

/**
 * @brief Send Parameter Status.
 * @param[in] name Input parameter.
 * @param[in] value Input parameter.
 * @details Calls: reserve(), size(), insert(), end(), begin(), push_back(), writeMessage().
 */
void PostgresSession::sendParameterStatus(const std::string& name, const std::string& value) {
    std::vector<uint8_t> payload = {};

    payload.reserve(name.size() + value.size() + 2);  // name + null + value + null
    payload.insert(payload.end(), name.begin(), name.end());
    payload.push_back(0);
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
    writeMessage('S', payload);
}

/**
 * @brief Send Backend Key Data.
 * @param[in] processId Input parameter.
 * @param[in] secretKey Input parameter.
 * @details Calls: payload(), writeMessage().
 */
void PostgresSession::sendBackendKeyData(int32_t processId, int32_t secretKey) {
    std::vector<uint8_t> payload(8);
    // Big-endian encoding
    payload[0] = (processId >> 24) & 0xFF;
    payload[1] = (processId >> 16) & 0xFF;
    payload[2] = (processId >> 8) & 0xFF;
    payload[3] = processId & 0xFF;
    payload[4] = (secretKey >> 24) & 0xFF;
    payload[5] = (secretKey >> 16) & 0xFF;
    payload[6] = (secretKey >> 8) & 0xFF;
    payload[7] = secretKey & 0xFF;
    writeMessage('K', payload);
}

/**
 * @brief Send Ready For Query.
 * @param[in] transactionStatus Input parameter.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendReadyForQuery(char transactionStatus) {
    std::vector<uint8_t> payload = {static_cast<uint8_t>(transactionStatus)};
    writeMessage('Z', payload);
}

/**
 * @brief Send Row Description.
 * @param[in] fields Input parameter.
 * @details Calls: reserve(), size(), push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendRowDescription(const std::vector<FieldDescription>& fields) {
    std::vector<uint8_t> payload;
    
    // Estimate size: 2 bytes for count + (avg_field_name_size + 19 bytes) per field
    // Average field name is ~15 chars, so ~34 bytes per field + 2 for header
    payload.reserve(2 + fields.size() * 34);
    
    // Field count
    uint16_t fieldCount = fields.size();
    payload.push_back((fieldCount >> 8) & 0xFF);
    payload.push_back(fieldCount & 0xFF);
    
    for (const auto& field : fields) {
        // Field name (null-terminated)
        payload.insert(payload.end(), field.name.begin(), field.name.end());
        payload.push_back(0);
        
        // Table OID (4 bytes)
        payload.push_back((field.tableOid >> 24) & 0xFF);
        payload.push_back((field.tableOid >> 16) & 0xFF);
        payload.push_back((field.tableOid >> 8) & 0xFF);
        payload.push_back(field.tableOid & 0xFF);
        
        // Column attribute number (2 bytes)
        payload.push_back((field.columnAttrNumber >> 8) & 0xFF);
        payload.push_back(field.columnAttrNumber & 0xFF);
        
        // Data type OID (4 bytes)
        payload.push_back((field.dataTypeOid >> 24) & 0xFF);
        payload.push_back((field.dataTypeOid >> 16) & 0xFF);
        payload.push_back((field.dataTypeOid >> 8) & 0xFF);
        payload.push_back(field.dataTypeOid & 0xFF);
        
        // Data type size (2 bytes, signed)
        payload.push_back((field.dataTypeSize >> 8) & 0xFF);
        payload.push_back(field.dataTypeSize & 0xFF);
        
        // Type modifier (4 bytes, signed)
        payload.push_back((field.typeModifier >> 24) & 0xFF);
        payload.push_back((field.typeModifier >> 16) & 0xFF);
        payload.push_back((field.typeModifier >> 8) & 0xFF);
        payload.push_back(field.typeModifier & 0xFF);
        
        // Format code (2 bytes) - 0=text, 1=binary
        payload.push_back((field.formatCode >> 8) & 0xFF);
        payload.push_back(field.formatCode & 0xFF);
    }
    
    writeMessage('T', payload);
}

/**
 * @brief Send Data Row.
 * @param[in] values Input parameter.
 * @details Calls: size(), push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendDataRow(const std::vector<std::string>& values) {
    std::vector<std::optional<std::string>> nullable;
    nullable.reserve(values.size());
    for (const auto& value : values) {
        nullable.emplace_back(value);
    }
    sendDataRow(nullable);
}

void PostgresSession::sendDataRow(
    const std::vector<std::optional<std::string>>& values) {
    std::vector<uint8_t> payload;
    
    // Column count
    uint16_t colCount = values.size();
    payload.push_back((colCount >> 8) & 0xFF);
    payload.push_back(colCount & 0xFF);
    
    for (const auto& value : values) {
        if (!value) {
            for (int index = 0; index < 4; ++index) {
                payload.push_back(0xFF);
            }
            continue;
        }
        const int32_t len = static_cast<int32_t>(value->size());
        payload.push_back((len >> 24) & 0xFF);
        payload.push_back((len >> 16) & 0xFF);
        payload.push_back((len >> 8) & 0xFF);
        payload.push_back(len & 0xFF);
        
        // Column value
        payload.insert(payload.end(), value->begin(), value->end());
    }
    
    writeMessage('D', payload);
}

void PostgresSession::sendDataRowBinary(const std::vector<std::pair<std::vector<uint8_t>, int32_t>>& values) {
    // Send DataRow in binary format
    // Each value is a pair of (binary_data, type_oid)
    std::vector<uint8_t> payload;
    
    // Column count
    uint16_t colCount = values.size();
    payload.push_back((colCount >> 8) & 0xFF);
    payload.push_back(colCount & 0xFF);
    
    for (const auto& [data, typeOid] : values) {
        // Column length
        int32_t len = data.size();
        payload.push_back((len >> 24) & 0xFF);
        payload.push_back((len >> 16) & 0xFF);
        payload.push_back((len >> 8) & 0xFF);
        payload.push_back(len & 0xFF);
        
        // Binary column value
        payload.insert(payload.end(), data.begin(), data.end());
    }
    
    writeMessage('D', payload);
}

/**
 * @brief Send Portal Suspended.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendPortalSuspended() {
    // Send PortalSuspended message ('s')
    // Indicates that execution was suspended due to maxRows limit
    writeMessage('s', {});
}

/**
 * @brief Send Command Complete.
 * @param[in] commandTag Input parameter.
 * @details Calls: insert(), end(), begin(), push_back(), writeMessage().
 */
void PostgresSession::sendCommandComplete(const std::string& commandTag) {
    std::vector<uint8_t> payload;
    payload.insert(payload.end(), commandTag.begin(), commandTag.end());
    payload.push_back(0);
    writeMessage('C', payload);
}

/**
 * @brief Send Parse Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendParseComplete() {
    writeMessage('1', {});
}

/**
 * @brief Send Bind Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendBindComplete() {
    writeMessage('2', {});
}

/**
 * @brief Send Parameter Description.
 * @param[in] paramTypes Input parameter.
 * @details Calls: size(), push_back(), writeMessage().
 */
void PostgresSession::sendParameterDescription(const std::vector<int32_t>& paramTypes) {
    std::vector<uint8_t> payload;
    
    // Number of parameters
    uint16_t paramCount = paramTypes.size();
    payload.push_back((paramCount >> 8) & 0xFF);
    payload.push_back(paramCount & 0xFF);
    
    // Parameter type OIDs
    for (int32_t typeOid : paramTypes) {
        payload.push_back((typeOid >> 24) & 0xFF);
        payload.push_back((typeOid >> 16) & 0xFF);
        payload.push_back((typeOid >> 8) & 0xFF);
        payload.push_back(typeOid & 0xFF);
    }
    
    writeMessage('t', payload);
}

/**
 * @brief Send No Data.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendNoData() {
    writeMessage('n', {});
}

/**
 * @brief Send Close Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCloseComplete() {
    writeMessage('3', {});
}

/**
 * @brief Send Copy In Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyInResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyInResponse message ('G')
    // Format: overall_format(1) + num_columns(2) + format_codes(2 * N)
    
    std::vector<uint8_t> payload;
    
    // Overall format: 0 = text, 1 = binary
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    // Number of columns
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    // Format code for each column (0 = text, 1 = binary)
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('G', payload);
}

/**
 * @brief Send Copy Out Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyOutResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyOutResponse message ('H')
    // Same format as CopyInResponse
    
    std::vector<uint8_t> payload;
    
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('H', payload);
}

/**
 * @brief Send Copy Both Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyBothResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyBothResponse message ('W')
    // Used for replication
    
    std::vector<uint8_t> payload;
    
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('W', payload);
}

/**
 * @brief Send Copy Data.
 * @param[in] data Input parameter.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCopyData(const std::vector<uint8_t>& data) {
    // Send CopyData message ('d')
    // Just the raw data bytes
    writeMessage('d', data);
}

/**
 * @brief Send Copy Done.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCopyDone() {
    // Send CopyDone message ('c')
    // No payload
    writeMessage('c', {});
}

/**
 * @brief Send Error Response.
 * @param[in] severity Input parameter.
 * @param[in] code Input parameter.
 * @param[in] message Input parameter.
 * @details Calls: push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendErrorResponse(const std::string& severity, const std::string& code, 
                                       const std::string& message) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && severity != "FATAL") {
        transactionFailed_ = true;
    }
    if (processingExtendedMessage_) {
        extendedProtocolFailed_ = true;
    }
    std::vector<uint8_t> payload;
    
    // Severity
    payload.push_back('S');
    payload.insert(payload.end(), severity.begin(), severity.end());
    payload.push_back(0);
    
    // Code
    payload.push_back('C');
    payload.insert(payload.end(), code.begin(), code.end());
    payload.push_back(0);
    
    // Message
    payload.push_back('M');
    payload.insert(payload.end(), message.begin(), message.end());
    payload.push_back(0);
    
    // Terminator
    payload.push_back(0);
    
    writeMessage('E', payload);
}

/**
 * @brief Do Read.
 * @details Calls: shared_from_this(), armReadTimeout(), async_read_some(), asio::buffer(), cancelReadTimeout(), load(), stop(), key().
 */
void PostgresSession::doRead() {
    auto self = shared_from_this();
    armReadTimeout();
    
    socket_.async_read_some(asio::buffer(buffer_),
        [this, self](boost::beast::error_code ec, std::size_t bytes_transferred) {
            cancelReadTimeout();
            if (ec || stopped_.load(std::memory_order_acquire)) {
                stop();
                return;
            }

            receiveBuffer_.insert(
                receiveBuffer_.end(),
                reinterpret_cast<const uint8_t*>(buffer_.data()),
                reinterpret_cast<const uint8_t*>(buffer_.data()) +
                    bytes_transferred);
            if (processReceiveBuffer()) {
                doRead();
            }
        });
}

bool PostgresSession::processReceiveBuffer() {
    try {
        while (!stopped_.load(std::memory_order_acquire)) {
            if (inStartup_.load(std::memory_order_acquire)) {
                if (receiveBuffer_.size() < 4) {
                    return true;
                }
                std::size_t offset = 0;
                const auto length = readU32(receiveBuffer_, offset);
                if (length < 8) {
                    throwProtocolError("startup message length is smaller than the header");
                }
                if (length > kMaxStartupMessageBytes) {
                    throwProtocolError("startup message exceeds the configured frame limit");
                }
                if (receiveBuffer_.size() < length) {
                    return true;
                }

                const std::span<const uint8_t> frame(
                    receiveBuffer_.data(), length);
                const bool continue_reading = processStartupFrame(frame);
                receiveBuffer_.erase(
                    receiveBuffer_.begin(),
                    receiveBuffer_.begin() +
                        static_cast<std::ptrdiff_t>(length));
                if (!continue_reading ||
                    stopped_.load(std::memory_order_acquire)) {
                    return false;
                }
                continue;
            }

            if (receiveBuffer_.size() < 5) {
                return true;
            }
            const char type = static_cast<char>(receiveBuffer_[0]);
            std::size_t offset = 1;
            const auto length = readU32(receiveBuffer_, offset);
            if (length < 4) {
                throwProtocolError("frontend message length is smaller than the length field");
            }
            if (length > kMaxFrontendMessageLength) {
                throwProtocolError("frontend message exceeds the configured frame limit");
            }
            const std::size_t total_length =
                static_cast<std::size_t>(length) + 1;
            if (receiveBuffer_.size() < total_length) {
                return true;
            }

            const std::span<const uint8_t> payload(
                receiveBuffer_.data() + 5,
                static_cast<std::size_t>(length) - 4);
            const bool continue_reading = processFrontendFrame(type, payload);
            receiveBuffer_.erase(
                receiveBuffer_.begin(),
                receiveBuffer_.begin() +
                    static_cast<std::ptrdiff_t>(total_length));
            if (!continue_reading ||
                stopped_.load(std::memory_order_acquire)) {
                return false;
            }
        }
        return false;
    } catch (const std::exception& exception) {
        rejectProtocolError(exception.what());
        return false;
    } catch (...) {
        rejectProtocolError("unknown frontend framing error");
        return false;
    }
}

bool PostgresSession::processStartupFrame(
    std::span<const uint8_t> frame) {
    std::size_t offset = 4;
    const auto protocol = readU32(frame, offset);
    if (protocol == 80877103U) {
        if (frame.size() != 8) {
            throwProtocolError("malformed SSLRequest");
        }
        enqueueRawWrite({'N'});
        return true;
    }
    if (protocol != 196608U) {
        throwProtocolError(
            "unsupported PostgreSQL protocol version " +
            std::to_string(protocol));
    }

    std::map<std::string, std::string> params;
    while (offset < frame.size() && frame[offset] != 0) {
        auto key = readCString(frame, offset);
        auto value = readCString(frame, offset);
        params[std::move(key)] = std::move(value);
    }
    if (offset >= frame.size() || frame[offset] != 0) {
        throwProtocolError("startup parameters are missing their terminator");
    }
    ++offset;
    if (offset != frame.size()) {
        throwProtocolError("startup message contains trailing bytes");
    }

    handleStartupMessage(
        static_cast<std::int32_t>(protocol),
        params);
    return !stopped_.load(std::memory_order_acquire);
}

bool PostgresSession::processFrontendFrame(
    char type,
    std::span<const uint8_t> payload) {
    std::size_t offset = 0;
    const auto require_consumed = [&]() {
        if (offset != payload.size()) {
            throwProtocolError("frontend message contains trailing or truncated fields");
        }
    };

    if (extendedProtocolFailed_ && type != 'S' && type != 'X') {
        return true;
    }

    switch (type) {
        case 'Q': {
            const auto query = readCString(payload, offset);
            require_consumed();
            handleQuery(query);
            return true;
        }
        case 'P': {
            const auto statement = readCString(payload, offset);
            const auto query = readCString(payload, offset);
            const auto count = readU16(payload, offset);
            std::vector<std::int32_t> parameter_types;
            parameter_types.reserve(count);
            for (std::uint16_t index = 0; index < count; ++index) {
                parameter_types.push_back(
                    static_cast<std::int32_t>(readU32(payload, offset)));
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleParse(statement, query, parameter_types);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'B': {
            const auto portal = readCString(payload, offset);
            const auto statement = readCString(payload, offset);
            const auto parameter_format_count = readU16(payload, offset);
            for (std::uint16_t index = 0;
                 index < parameter_format_count; ++index) {
                if (readU16(payload, offset) != 0) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR", "0A000",
                        "Binary parameter formats are not supported");
                    processingExtendedMessage_ = false;
                    return true;
                }
            }

            const auto parameter_count = readU16(payload, offset);
            if (parameter_format_count != 0 &&
                parameter_format_count != 1 &&
                parameter_format_count != parameter_count) {
                throwProtocolError("Bind parameter format count does not match values");
            }
            std::vector<themis::query::RelationalSqlParameter> parameters;
            parameters.reserve(parameter_count);
            for (std::uint16_t index = 0; index < parameter_count; ++index) {
                const auto encoded_length = readU32(payload, offset);
                const auto length = static_cast<std::int32_t>(encoded_length);
                if (length == -1) {
                    parameters.push_back({0, std::nullopt});
                    continue;
                }
                if (length < 0 ||
                    static_cast<std::size_t>(length) >
                        payload.size() - offset) {
                    throwProtocolError("Bind parameter length is invalid");
                }
                parameters.push_back({
                    0,
                    std::string(
                        reinterpret_cast<const char*>(
                            payload.data() + offset),
                        static_cast<std::size_t>(length))});
                offset += static_cast<std::size_t>(length);
            }

            const auto result_format_count = readU16(payload, offset);
            for (std::uint16_t index = 0;
                 index < result_format_count; ++index) {
                if (readU16(payload, offset) != 0) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR", "0A000",
                        "Binary result formats are not supported");
                    processingExtendedMessage_ = false;
                    return true;
                }
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleBind(portal, statement, parameters);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'E': {
            const auto portal = readCString(payload, offset);
            const auto maximum_rows =
                static_cast<std::int32_t>(readU32(payload, offset));
            if (maximum_rows < 0) {
                throwProtocolError("Execute maxRows is negative");
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleExecute(portal, maximum_rows);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'D':
        case 'C': {
            if (payload.empty()) {
                throwProtocolError("Describe/Close message is missing its target type");
            }
            const char target_type =
                static_cast<char>(payload[offset++]);
            if (target_type != 'S' && target_type != 'P') {
                throwProtocolError("Describe/Close target type must be S or P");
            }
            const auto name = readCString(payload, offset);
            require_consumed();
            processingExtendedMessage_ = true;
            if (type == 'D') {
                handleDescribe(target_type, name);
            } else {
                handleClose(target_type, name);
            }
            processingExtendedMessage_ = false;
            return true;
        }
        case 'S':
            require_consumed();
            handleSync();
            return true;
        case 'X':
            require_consumed();
            handleTerminate();
            return false;
        case 'd':
            handleCopyData(
                std::vector<uint8_t>(payload.begin(), payload.end()));
            return true;
        case 'c':
            require_consumed();
            handleCopyDone();
            return true;
        case 'f': {
            const auto message = readCString(payload, offset);
            require_consumed();
            handleCopyFail(message);
            return true;
        }
        default:
            throwProtocolError(
                std::string("unsupported frontend message type '") +
                type + "'");
    }
}

[[noreturn]] void PostgresSession::throwProtocolError(
    const std::string& message) const {
    throw std::runtime_error(message);
}

void PostgresSession::rejectProtocolError(const std::string& message) {
    THEMIS_WARN("PostgreSQL frontend framing rejected: {}", message);
    cancelReadTimeout();
    sendErrorResponse(
        inStartup_.load(std::memory_order_acquire) ? "FATAL" : "ERROR",
        "08P01",
        "Protocol violation: " + message);
    closeAfterWrite_.store(true, std::memory_order_release);
}

/**
 * @brief Do Write.
 * @details Calls: lock(), empty(), front(), shared_from_this(), armWriteTimeout(), asio::async_write(), asio::buffer(), cancelWriteTimeout().
 */
void PostgresSession::doWrite() {
    std::shared_ptr<std::vector<uint8_t>> message;
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        if (writeQueue_.empty()) {
            writeInProgress_ = false;
            return;
        }
        message = std::make_shared<std::vector<uint8_t>>(writeQueue_.front());
    }

    auto self = shared_from_this();
    armWriteTimeout();
    asio::async_write(socket_, asio::buffer(*message),
        [this, self, message](boost::beast::error_code ec, std::size_t /*bytes_transferred*/) {
            try {
                cancelWriteTimeout();
                if (ec || stopped_.load(std::memory_order_acquire)) {
                    stop();
                    return;
                }

                bool shouldContinue = false;
                {
                    std::lock_guard<std::mutex> lock(writeMutex_);
                    if (!writeQueue_.empty()) {
                        writeQueue_.pop_front();
                    }
                    shouldContinue = !writeQueue_.empty();
                    if (!shouldContinue) {
                        writeInProgress_ = false;
                    }
                }
                if (shouldContinue) {
                    doWrite();
                } else if (closeAfterWrite_.load(
                               std::memory_order_acquire)) {
                    stop();
                }
            } catch (const std::exception& e) {
                std::cerr << "[PostgresSession] Write completion handler error: " << e.what() << "\n";
                stop();
            } catch (...) {
                THEMIS_WARN("postgres_session: unhandled exception caught");
                logCurrentException("Write completion handler error");
                stop();
            }
        });
}

/**
 * @brief Write Message.
 * @param[in] type Input parameter.
 * @param[in] payload Input parameter.
 * @details Calls: push_back(), size(), insert(), end(), begin(), weak_from_this(), lock(), asio::dispatch().
 */
void PostgresSession::writeMessage(char type, const std::vector<uint8_t>& payload) {
    // Format PostgreSQL wire protocol message
    // Format: [Type(1 byte), Length(4 bytes, big-endian), Payload]
    // Length includes the 4 bytes of the length field itself
    
    std::vector<uint8_t> message;
    message.push_back(type);
    
    int32_t length = payload.size() + 4;
    message.push_back((length >> 24) & 0xFF);
    message.push_back((length >> 16) & 0xFF);
    message.push_back((length >> 8) & 0xFF);
    message.push_back(length & 0xFF);
    
    message.insert(message.end(), payload.begin(), payload.end());

    auto weak_self = weak_from_this();
    if (auto self = weak_self.lock()) {
        asio::dispatch(socket_.get_executor(), [self, message = std::move(message)]() mutable {
            self->enqueueWrite(std::move(message));
        });
        return;
    }

    enqueueWrite(std::move(message));
}

/**
 * @brief Enqueue Write.
 * @param[in] message Input parameter.
 * @details Calls: load(), lock(), empty(), push_back(), std::move(), doWrite().
 */
void PostgresSession::enqueueWrite(std::vector<uint8_t> message) {
    if (stopped_.load(std::memory_order_acquire)) {
        return;
    }

    bool shouldStartWrite = false;
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        shouldStartWrite = !writeInProgress_ && writeQueue_.empty();
        writeQueue_.push_back(std::move(message));
        if (shouldStartWrite) {
            writeInProgress_ = true;
        }
    }

    if (shouldStartWrite) {
        doWrite();
    }
}

void PostgresSession::enqueueRawWrite(std::vector<uint8_t> bytes) {
    enqueueWrite(std::move(bytes));
}

/**
 * @brief Is Schema Query.
 * @param[in] query Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::transform(), begin(), end(), find().
 */
bool PostgresSession::isSchemaQuery(const std::string& query) {
    std::string lowerQuery = query;
    std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::tolower);
    
    return lowerQuery.find("pg_catalog") != std::string::npos ||
           lowerQuery.find("information_schema") != std::string::npos ||
           lowerQuery.find("pg_type") != std::string::npos ||
           lowerQuery.find("pg_class") != std::string::npos ||
           lowerQuery.find("pg_namespace") != std::string::npos ||
           lowerQuery.find("pg_attribute") != std::string::npos ||
           lowerQuery.find("pg_database") != std::string::npos;
}

/**
 * @brief Handle Schema Query.
 * @param[in] query Input parameter.
 * @details Calls: std::transform(), begin(), end(), find(), sendRowDescription(), sendDataRow(), sendCommandComplete(), listCollections().
 */
void PostgresSession::handleSchemaQuery(const std::string& query) {
    static_cast<void>(query);
    sendErrorResponse(
        "ERROR",
        "0A000",
        "PostgreSQL catalog SQL is not supported by this bounded provider");
}

#endif // THEMIS_ENABLE_POSTGRES_WIRE
