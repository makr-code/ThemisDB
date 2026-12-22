/**
 * @file postgres_session.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include <boost/asio.hpp>
#include <memory>
#include <string>
#include <vector>
#include <map>
#include <deque>
#include <array>
#include <atomic>
#include <mutex>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace asio = boost::asio;

// Forward declarations for ThemisDB components
namespace themis {
    namespace query {
        class RelationalSqlExecutor;
        struct RelationalSqlParameter;
    }
}

class PostgresSession : public std::enable_shared_from_this<PostgresSession> {
public:
    /// @brief Maximum accepted PostgreSQL startup packet size.
    static constexpr std::uint32_t kMaxStartupMessageBytes = 64 * 1024;
    /// @brief Maximum accepted regular frame length, including its length field.
    static constexpr std::uint32_t kMaxFrontendMessageLength =
        16 * 1024 * 1024;

    struct FieldDescription {
        std::string name;
        int32_t tableOid;
        int16_t columnAttrNumber;
        int32_t dataTypeOid;
        int16_t dataTypeSize;
        int32_t typeModifier;
        int16_t formatCode; // 0=text, 1=binary
    };

    /**
     * @brief Construct a production-composed PostgreSQL session.
     * @param socket Accepted TCP socket; ownership moves to the session.
     * @param sql_executor Shared host-owned persistent relational provider. Null
     *        is rejected.
     * @param on_close Optional listener cleanup callback; it is invoked once
     *        after the socket is closed.
     * @throws std::invalid_argument when @p sql_executor is null.
     * @note No protocol-only construction path exists.
     */
    explicit PostgresSession(asio::ip::tcp::socket socket, 
                             std::shared_ptr<themis::query::RelationalSqlExecutor> sql_executor,
                             std::function<void()> on_close = {});
    ~PostgresSession();

    /**
     * @brief Start.
     */
    void start();
    /**
     * @brief Stop.
     */
    void stop();

    // PostgreSQL protocol message handlers
    void handleStartupMessage(int32_t protocolVersion, const std::map<std::string, std::string>& params);
    /**
     * @brief Handle Query.
     * @param[in] query Input parameter.
     */
    void handleQuery(const std::string& query);
    /**
     * @brief Handle Parse.
     * @param[in] stmt Input parameter.
     * @param[in] query Input parameter.
     * @param[in] paramTypes Input parameter.
     */
    void handleParse(const std::string& stmt, const std::string& query, const std::vector<int32_t>& paramTypes);
    /**
     * @brief Handle Bind.
     * @param[in] portal Input parameter.
     * @param[in] stmt Input parameter.
     * @param[in] params Input parameter.
     */
    void handleBind(
        const std::string& portal,
        const std::string& stmt,
        const std::vector<themis::query::RelationalSqlParameter>& params,
        const std::vector<std::int16_t>& result_formats = {});
    /**
     * @brief Handle Execute.
     * @param[in] portal Input parameter.
     * @param[in] maxRows Input parameter.
     */
    void handleExecute(const std::string& portal, int32_t maxRows);
    /**
     * @brief Handle Describe.
     * @param[in] type Input parameter.
     * @param[in] name Input parameter.
     */
    void handleDescribe(char type, const std::string& name); // 'S' for statement, 'P' for portal
    /**
     * @brief Handle Close.
     * @param[in] type Input parameter.
     * @param[in] name Input parameter.
     */
    void handleClose(char type, const std::string& name);
    /**
     * @brief Handle Sync.
     */
    void handleSync();
    /**
     * @brief Handle Terminate.
     */
    void handleTerminate();
    /**
     * @brief Handle Copy Data.
     * @param[in] data Input parameter.
     */
    void handleCopyData(const std::vector<uint8_t>& data);
    /**
     * @brief Handle Copy Done.
     */
    void handleCopyDone();
    /**
     * @brief Handle Copy Fail.
     * @param[in] message Input parameter.
     */
    void handleCopyFail(const std::string& message);

    /**
     * @brief Send Authentication Ok.
     */
    void sendAuthenticationOk();
    /**
     * @brief Send Authentication Cleartext Password.
     */
    void sendAuthenticationCleartextPassword();
    void sendAuthenticationMD5Password(const std::array<uint8_t, 4>& salt);
    /**
     * @brief Send Parameter Status.
     * @param[in] name Input parameter.
     * @param[in] value Input parameter.
     */
    void sendParameterStatus(const std::string& name, const std::string& value);
    /**
     * @brief Send Backend Key Data.
     * @param[in] processId Input parameter.
     * @param[in] secretKey Input parameter.
     */
    void sendBackendKeyData(int32_t processId, int32_t secretKey);
    /**
     * @brief Send Ready For Query.
     * @param[in] transactionStatus Input parameter.
     */
    void sendReadyForQuery(char transactionStatus); // 'I' idle, 'T' in transaction, 'E' error
    /**
     * @brief Send Row Description.
     * @param[in] fields Input parameter.
     */
    void sendRowDescription(const std::vector<FieldDescription>& fields);
    /**
     * @brief Send Data Row.
     * @param[in] values Input parameter.
     */
    void sendDataRow(const std::vector<std::string>& values);
    void sendDataRow(
        const std::vector<std::optional<std::string>>& values);
    void sendDataRow(
        const std::vector<std::optional<std::string>>& values,
        const std::vector<FieldDescription>& fields);
    void sendDataRowBinary(const std::vector<std::pair<std::vector<uint8_t>, int32_t>>& values);
    /**
     * @brief Send Portal Suspended.
     */
    void sendPortalSuspended();
    /**
     * @brief Send Command Complete.
     * @param[in] commandTag Input parameter.
     */
    void sendCommandComplete(const std::string& commandTag);
    /**
     * @brief Send Parse Complete.
     */
    void sendParseComplete();
    /**
     * @brief Send Bind Complete.
     */
    void sendBindComplete();
    /**
     * @brief Send Parameter Description.
     * @param[in] paramTypes Input parameter.
     */
    void sendParameterDescription(const std::vector<int32_t>& paramTypes);
    /**
     * @brief Send No Data.
     */
    void sendNoData();
    /**
     * @brief Send Close Complete.
     */
    void sendCloseComplete();
    /**
     * @brief Send Copy In Response.
     * @param[in] formatCodes Input parameter.
     */
    void sendCopyInResponse(const std::vector<int16_t>& formatCodes);
    /**
     * @brief Send Copy Out Response.
     * @param[in] formatCodes Input parameter.
     */
    void sendCopyOutResponse(const std::vector<int16_t>& formatCodes);
    /**
     * @brief Send Copy Both Response.
     * @param[in] formatCodes Input parameter.
     */
    void sendCopyBothResponse(const std::vector<int16_t>& formatCodes);
    /**
     * @brief Send Copy Data.
     * @param[in] data Input parameter.
     */
    void sendCopyData(const std::vector<uint8_t>& data);
    /**
     * @brief Send Copy Done.
     */
    void sendCopyDone();
    /**
     * @brief Send Error Response.
     * @param[in] severity Input parameter.
     * @param[in] code Input parameter.
     * @param[in] message Input parameter.
     */
    void sendErrorResponse(const std::string& severity, const std::string& code, const std::string& message);

private:
    /**
     * @brief Do Read.
     */
    void doRead();
    bool processReceiveBuffer();
    bool processStartupFrame(std::span<const uint8_t> frame);
    bool processFrontendFrame(
        char type,
        std::span<const uint8_t> payload);
    [[noreturn]] void throwProtocolError(const std::string& message) const;
    void rejectProtocolError(const std::string& message);
    /**
     * @brief Do Write.
     */
    void doWrite();
    /**
     * @brief Write Message.
     * @param[in] type Input parameter.
     * @param[in] payload Input parameter.
     */
    void writeMessage(char type, const std::vector<uint8_t>& payload);
    /**
     * @brief Enqueue Write.
     * @param[in] message Input parameter.
     */
    void enqueueWrite(std::vector<uint8_t> message);
    void enqueueRawWrite(std::vector<uint8_t> bytes);
    /**
     * @brief Close Socket.
     */
    void closeSocket();
    /**
     * @brief Arm Read Timeout.
     */
    void armReadTimeout();
    /**
     * @brief Cancel Read Timeout.
     */
    void cancelReadTimeout();
    /**
     * @brief Arm Write Timeout.
     */
    void armWriteTimeout();
    /**
     * @brief Cancel Write Timeout.
     */
    void cancelWriteTimeout();
    /**
     * @brief Current Transaction Status.
     * @return PostgreSQL ReadyForQuery status: I, T, or E.
     */
    char currentTransactionStatus() const;
    /**
     * @brief Roll back a live explicit transaction during terminal cleanup.
     * @param context Diagnostic lifetime event such as disconnect or stop.
     * @note Cleanup failures are logged and never converted into commit.
     */
    void rollbackActiveTransaction(const char* context) noexcept;
    
    /**
     * @brief Is Schema Query.
     * @param[in] query Input parameter.
     * @return True when the operation succeeds.
     */
    bool isSchemaQuery(const std::string& query);
    /**
     * @brief Handle Schema Query.
     * @param[in] query Input parameter.
     */
    void handleSchemaQuery(const std::string& query);
    
    asio::ip::tcp::socket socket_;
    asio::steady_timer readTimeoutTimer_;
    asio::steady_timer writeTimeoutTimer_;
    std::array<char, 8192> buffer_;
    std::vector<uint8_t> receiveBuffer_;
    std::string databaseName_;
    std::string userName_;
    std::atomic<bool> isAuthenticated_{false};
    std::atomic<bool> inStartup_{true};
    std::atomic<bool> stopped_{true};
    std::atomic<bool> closeAfterWrite_{false};
    std::atomic<bool> closeNotified_{false};
    bool processingExtendedMessage_ = false;
    bool extendedProtocolFailed_ = false;
    std::deque<std::vector<uint8_t>> writeQueue_;
    mutable std::mutex writeMutex_;
    bool writeInProgress_ = false;
    static constexpr std::chrono::seconds kReadTimeout{30};
    static constexpr std::chrono::seconds kWriteTimeout{30};
    
    // Prepared statements and portals
    struct PreparedStatement {
        std::string query = {};
        std::vector<int32_t> paramTypes;
        bool rowDescriptionSent = false;
    };
    
    struct Portal {
        std::string statementName;
        std::vector<themis::query::RelationalSqlParameter> params;
        std::vector<std::int16_t> resultFormatCodes;
        size_t currentRow = 0;  // For result streaming
        std::vector<std::vector<std::optional<std::string>>> cachedResults;
        std::vector<FieldDescription> fields;
        std::string commandTag;
        bool resultsComplete = false;  // Whether all results have been fetched
        bool rowDescriptionSent = false;
    };
    
    std::map<std::string, PreparedStatement> preparedStatements_;
    std::map<std::string, Portal> portals_;
    mutable std::mutex preparedStatementsMutex_;
    mutable std::mutex portalsMutex_;
    
    // Optional: Query engine for database integration
    std::shared_ptr<themis::query::RelationalSqlExecutor> sqlExecutor_;
    mutable std::recursive_mutex transactionMutex_;
    std::optional<std::uint64_t> transactionId_;
    bool transactionFailed_ = false;
    std::function<void()> onClose_;
};

#endif // THEMIS_ENABLE_POSTGRES_WIRE
