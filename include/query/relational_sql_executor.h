/**
 * @file relational_sql_executor.h
 * @brief Provider-backed bounded relational SQL execution contract.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "transaction/isolation_level.h"
#include "utils/expected.h"

namespace themis {
class RocksDBWrapper;
class SecondaryIndexManager;
class TransactionManager;
}

namespace themis::query {

/**
 * @brief One bound PostgreSQL parameter in text protocol form.
 * @details A disengaged value is SQL NULL. The declared OID is validated by
 *          RelationalSqlExecutor before a value reaches storage.
 */
struct RelationalSqlParameter {
    std::int32_t type_oid = 0;
    std::optional<std::string> text;
};

/// @brief PostgreSQL result-column description produced by the SQL provider.
struct RelationalSqlColumn {
    std::string name;
    std::int32_t type_oid = 25;
    std::int16_t type_size = -1;
    std::int32_t type_modifier = -1;
};

/**
 * @brief Complete result of one bounded relational SQL statement.
 * @details Rows use optional values so SQL NULL maps to PostgreSQL's -1 length.
 */
struct RelationalSqlResult {
    std::string command_tag;
    std::vector<RelationalSqlColumn> columns;
    std::vector<std::vector<std::optional<std::string>>> rows;
};

/**
 * @brief Executes the bounded SQL subset exposed by ThemisDB's opt-in
 *        PostgreSQL compatibility adapter.
 *
 * PostgreSQL is a compatibility transport, not ThemisDB's canonical language.
 * AQL and RocksDB remain the canonical query/storage providers. This adapter
 * persists table schemas and rows in the host RocksDB instance through
 * SecondaryIndexManager and delegates explicit transaction lifecycle to the
 * host TransactionManager. Unsupported syntax fails closed.
 *
 * @thread_safety All public operations are serialized by one internal mutex.
 * @note DDL is intentionally admitted only outside an explicit transaction.
 *       DML-only explicit transactions are provider-backed and may be read by
 *       the transaction's own statements before commit. Because the canonical
 *       predicate mechanism is not complete SSI, this adapter admits at most
 *       one explicit SERIALIZABLE transaction at a time and fails a second
 *       BEGIN and no-transaction INSERT/UPDATE/DELETE until the first
 *       transaction finalizes. Autocommit reads remain available; explicit
 *       DML under the transaction ID is unchanged.
 */
class RelationalSqlExecutor {
public:
    using TransactionId = std::uint64_t;

    /**
     * @brief Construct a persistent executor over host-owned providers.
     * @param storage Open RocksDB provider retained for this executor's lifetime.
     * @param secondary_index Host secondary-index provider.
     * @param transaction_manager Canonical host transaction provider.
     * @throws std::invalid_argument if any provider is null.
     */
    RelationalSqlExecutor(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<SecondaryIndexManager> secondary_index,
        std::shared_ptr<TransactionManager> transaction_manager);

    ~RelationalSqlExecutor();

    RelationalSqlExecutor(const RelationalSqlExecutor&) = delete;
    RelationalSqlExecutor& operator=(const RelationalSqlExecutor&) = delete;

    /**
     * @brief Parse and validate one statement for the PostgreSQL Parse message.
     * @param sql One SQL statement without multiple statements.
     * @param parameter_types PostgreSQL parameter OIDs in positional order.
     * @return Success or a typed SQL validation error.
     */
    [[nodiscard]] Result<void> prepare(
        const std::string& sql,
        const std::vector<std::int32_t>& parameter_types) const;

    /**
     * @brief Infer unspecified parameter OIDs and validate raw text bindings.
     * @param sql One bounded SQL statement containing the positional parameters.
     * @param parameter_types Declared PostgreSQL OIDs; zero requests inference.
     * @param values Raw optional PostgreSQL text-format values, in order.
     * @return Fully typed parameters, or a validation error before execution.
     */
    [[nodiscard]] Result<std::vector<RelationalSqlParameter>> bind(
        const std::string& sql,
        const std::vector<std::int32_t>& parameter_types,
        const std::vector<std::optional<std::string>>& values) const;

    /**
     * @brief Describe inferred PostgreSQL parameter types without values.
     * @param sql One bounded SQL statement containing positional parameters.
     * @param parameter_types Optional declared OIDs; omitted/zero types are inferred.
     * @return PostgreSQL OIDs in positional order.
     */
    [[nodiscard]] Result<std::vector<std::int32_t>> describeParameterTypes(
        const std::string& sql,
        const std::vector<std::int32_t>& parameter_types = {}) const;

    /**
     * @brief Describe a prepared statement without executing it.
     * @param sql Valid prepared SQL.
     * @param parameters Typed bind values used for parameter validation.
     * @return Column descriptions for SELECT, or an empty description for DML/DDL.
     */
    [[nodiscard]] Result<std::vector<RelationalSqlColumn>> describe(
        const std::string& sql,
        const std::vector<RelationalSqlParameter>& parameters) const;

    /**
     * @brief Execute exactly one bounded SQL statement.
     * @param sql Valid SQL parsed through the canonical SQLParser.
     * @param parameters Positional typed parameter values.
     * @return Complete command, metadata and rows, or a fail-closed typed error.
     */
    [[nodiscard]] Result<RelationalSqlResult> execute(
        const std::string& sql,
        const std::vector<RelationalSqlParameter>& parameters);

    /**
     * @brief Execute one statement in a manager-owned explicit transaction.
     * @param sql One bounded SQL statement.
     * @param parameters Positional typed parameter values.
     * @param transaction_id Active ID returned by beginTransaction().
     * @return Result visible at the transaction's isolation level.
     * @note DDL fails closed. A failed statement does not auto-commit; the
     *       transport must place the session in failed state until rollback.
     */
    [[nodiscard]] Result<RelationalSqlResult> execute(
        const std::string& sql,
        const std::vector<RelationalSqlParameter>& parameters,
        TransactionId transaction_id);

    /**
     * @brief Begin a manager-owned transaction for the compatibility adapter.
     * @param isolation Existing ThemisDB isolation level. SERIALIZABLE is the
     *        supported explicit PostgreSQL session level and requires canonical
     *        predicate locking. READ_COMMITTED is admitted for internal
     *        statement-level autocommit.
     * @return Active transaction ID, or an error when lifecycle creation or
     *         the required isolation provider is unavailable.
     */
    [[nodiscard]] Result<TransactionId> beginTransaction(
        IsolationLevel isolation);

    /**
     * @brief Commit and retire an explicit transaction.
     * @param transaction_id Active manager-owned ID.
     * @return Success only for a confirmed commit; conflicts and cleanup errors
     *         remain explicit.
     */
    [[nodiscard]] Result<void> commitTransaction(
        TransactionId transaction_id);

    /**
     * @brief Roll back and retire an explicit transaction.
     * @param transaction_id Active manager-owned ID.
     * @return Success only for confirmed rollback or a previously completed
     *         rollback after the current transaction failed at the provider.
     */
    [[nodiscard]] Result<void> rollbackTransaction(
        TransactionId transaction_id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace themis::query

