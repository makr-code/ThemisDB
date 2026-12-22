/**
 * @file sql_parser.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.16
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <variant>
#include <vector>
#include <optional>
#include <nlohmann/json.hpp>
#include "utils/expected.h"

namespace themis {
namespace query {

// ============================================================================
// SQL Statement Types
// ============================================================================

enum class SQLStatementType {
    Select,
    Insert,
    Update,
    Delete,
    CreateTable,
    CreateIndex
};

struct SQLParameter {
    std::size_t index = 0;
};

// ============================================================================
// SQL Value – a literal value in a SQL statement
// ============================================================================

using SQLValue = std::variant<
    std::nullptr_t,  // NULL
    bool,            // TRUE / FALSE
    int64_t,         // integer
    double,          // float
    std::string,     // string / identifier
    SQLParameter     // JDBC-style positional parameter ($n)
>;

// ============================================================================
// SQL Expression nodes (WHERE conditions, SET values)
// ============================================================================

enum class SQLExprType {
    Literal,         // constant value
    Column,          // col or table.col reference
    BinaryOp,        // =, !=, <, <=, >, >=, AND, OR, IN, LIKE
    UnaryOp,         // NOT, IS NULL, IS NOT NULL
    List             // (val1, val2, ...) for IN predicate
};

struct SQLExpr {
    /**
     * @brief SQLExpr.
     * @return Return value.
     */
    virtual ~SQLExpr() = default;
    [[nodiscard]] virtual SQLExprType type() const = 0;
    [[nodiscard]] virtual std::string toAQL(const std::string& var) const = 0;
};

struct SQLLiteralExpr : SQLExpr {
    SQLValue value;
    explicit SQLLiteralExpr(SQLValue v) : value(std::move(v)) {}
    SQLExprType type() const override { return SQLExprType::Literal; }
    std::string toAQL(const std::string& var) const override;
};

struct SQLColumnExpr : SQLExpr {
    std::string table;   // optional table alias prefix
    std::string column = {};
    SQLColumnExpr(std::string t, std::string c) : table(std::move(t)), column(std::move(c)) {}
    explicit SQLColumnExpr(std::string c) : column(std::move(c)) {}
    SQLExprType type() const override { return SQLExprType::Column; }
    std::string toAQL(const std::string& var) const override;
};

struct SQLBinaryOpExpr : SQLExpr {
    std::string op;  // "==", "!=", "<", "<=", ">", ">=", "AND", "OR", "IN", "LIKE"
    std::shared_ptr<SQLExpr> left;
    std::shared_ptr<SQLExpr> right;
    SQLBinaryOpExpr(std::string o, std::shared_ptr<SQLExpr> l, std::shared_ptr<SQLExpr> r)
        : op(std::move(o)), left(std::move(l)), right(std::move(r)) {}
    SQLExprType type() const override { return SQLExprType::BinaryOp; }
    std::string toAQL(const std::string& var) const override;
};

struct SQLUnaryOpExpr : SQLExpr {
    std::string op;  // "NOT", "IS_NULL", "IS_NOT_NULL"
    std::shared_ptr<SQLExpr> operand;
    SQLUnaryOpExpr(std::string o, std::shared_ptr<SQLExpr> e) : op(std::move(o)), operand(std::move(e)) {}
    SQLExprType type() const override { return SQLExprType::UnaryOp; }
    std::string toAQL(const std::string& var) const override;
};

struct SQLListExpr : SQLExpr {
    std::vector<std::shared_ptr<SQLExpr>> elements;
    explicit SQLListExpr(std::vector<std::shared_ptr<SQLExpr>> elems) : elements(std::move(elems)) {}
    SQLExprType type() const override { return SQLExprType::List; }
    std::string toAQL(const std::string& var) const override;
};

// ============================================================================
// SQL Statement AST nodes
// ============================================================================

struct SQLSortSpec {
    std::string column;
    std::string table;
    bool ascending = true;
};

struct SQLSelectItem {
    std::string table;
    std::string column;
    std::string aggregate;
    std::string alias;
    bool star = false;
};

struct SQLJoin {
    std::string table;
    std::string alias;
    std::shared_ptr<SQLExpr> condition;
};

struct SQLSelectStatement {
    bool star = false;  // SELECT *
    bool distinct = false;
    std::vector<std::string> columns;
    std::vector<SQLSelectItem> items;
    std::string table;
    std::string table_alias;
    std::vector<SQLJoin> joins;
    std::optional<std::shared_ptr<SQLExpr>> where;
    std::vector<std::string> group_by;
    std::vector<SQLSortSpec> order_by;
    std::optional<int64_t> limit;
    std::optional<int64_t> offset;
};

struct SQLInsertStatement {
    std::string table;
    std::vector<std::string> columns;
    std::vector<SQLValue> values;
};

struct SQLAssignment {
    std::string column;
    SQLValue value;
    std::shared_ptr<SQLExpr> expression;
};

struct SQLUpdateStatement {
    std::string table;
    std::vector<SQLAssignment> assignments;
    std::optional<std::shared_ptr<SQLExpr>> where;
};

struct SQLDeleteStatement {
    std::string table;
    std::optional<std::shared_ptr<SQLExpr>> where;
};

struct SQLColumnDefinition {
    std::string name;
    std::string type_name;
    bool nullable = true;
    bool primary_key = false;
    bool unique = false;
    std::string referenced_table;
    std::string referenced_column;
};

struct SQLTableConstraint {
    enum class Kind {
        PrimaryKey,
        Unique,
        ForeignKey
    };

    Kind kind = Kind::Unique;
    std::vector<std::string> columns;
    std::string referenced_table;
    std::vector<std::string> referenced_columns;
};

struct SQLCreateTableStatement {
    std::string table;
    bool if_not_exists = false;
    std::vector<SQLColumnDefinition> columns;
    std::vector<SQLTableConstraint> constraints;
};

struct SQLCreateIndexStatement {
    std::string name;
    std::string table;
    bool unique = false;
    bool if_not_exists = false;
    std::vector<std::string> columns;
};

// ============================================================================
// SQL AST – top-level node wrapping the concrete statement
// ============================================================================

struct SQLASTNode {
    SQLStatementType statement_type;

    // Exactly one of the following is set, matching statement_type
    std::optional<SQLSelectStatement> select;
    std::optional<SQLInsertStatement> insert;
    std::optional<SQLUpdateStatement> update;
    std::optional<SQLDeleteStatement> del;
    std::optional<SQLCreateTableStatement> create_table;
    std::optional<SQLCreateIndexStatement> create_index;
};

// ============================================================================
// SQL Parse Error
// ============================================================================

struct SQLParseError {
    std::string message = {};
    size_t position = 0;  // character offset into the query string

    std::string toString() const {
        return "SQL parse error at position " + std::to_string(position) + ": " + message;
    }
};

// ============================================================================
// SQLParser
// Parses a bounded SQL query string into an SQLASTNode.
// Thread-safety: NOT thread-safe; create one instance per thread or protect
// with a mutex (same constraint as AQLParser).
// ============================================================================

class SQLParser {
public:
    SQLParser() = default;

    /**
     * @brief Parse.
     * @param[in] sql_query Input parameter.
     * @return Return value.
     */
    Result<SQLASTNode> parse(const std::string& sql_query);

private:
    // Internal tokenizer / parser state
    struct Token;
    struct Lexer;
    struct Parser;
};

// ============================================================================
// SQLToAQLTranspiler
// Translates an SQLASTNode into an AQL query string suitable for execution
// through the existing AQL pipeline (executeAql / AQLParser / AQLTranslator).
// ============================================================================

class SQLToAQLTranspiler {
public:
    SQLToAQLTranspiler() = default;

    /**
     * @brief Transpile.
     * @param[in] ast Input parameter.
     * @return Return value.
     */
    Result<std::string> transpile(const SQLASTNode& ast);

private:
    /**
     * @brief Transpile Select.
     * @param[in] stmt Input parameter.
     * @return Return value.
     */
    static std::string transpileSelect(const SQLSelectStatement& stmt);
    /**
     * @brief Transpile Insert.
     * @param[in] stmt Input parameter.
     * @return Return value.
     */
    static std::string transpileInsert(const SQLInsertStatement& stmt);
    /**
     * @brief Transpile Update.
     * @param[in] stmt Input parameter.
     * @return Return value.
     */
    static std::string transpileUpdate(const SQLUpdateStatement& stmt);
    /**
     * @brief Transpile Delete.
     * @param[in] stmt Input parameter.
     * @return Return value.
     */
    static std::string transpileDelete(const SQLDeleteStatement& stmt);
    /**
     * @brief Value To AQL.
     * @param[in] val Input parameter.
     * @return Return value.
     */
    static std::string valueToAQL(const SQLValue& val);
};

}  // namespace query
}  // namespace themis
