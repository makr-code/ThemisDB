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

#include "utils/expected.h"

namespace themis {
class RocksDBWrapper;
class SecondaryIndexManager;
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
 * @brief Executes the BenchBase-relevant relational SQL subset.
 *
 * The provider persists table schemas and indexes in the host RocksDB
 * instance, stores rows as canonical BaseEntity values through
 * SecondaryIndexManager, and serializes each admitted operation with its own
 * mutex. The borrowed providers are retained as shared ownership for the
 * lifetime of this object. Unsupported syntax fails closed.
 *
 * @thread_safety All public operations are serialized by one internal mutex.
 * @note Durable multi-statement BEGIN/COMMIT/ROLLBACK is deliberately not part
 *       of this contract. Each DML statement is one atomic RocksDB transaction.
 */
class RelationalSqlExecutor {
public:
    /**
     * @brief Construct a persistent executor over host-owned providers.
     * @param storage Open RocksDB provider retained for this executor's lifetime.
     * @param secondary_index Host secondary-index provider.
     * @throws std::invalid_argument if either provider is null.
     */
    RelationalSqlExecutor(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<SecondaryIndexManager> secondary_index);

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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace themis::query

