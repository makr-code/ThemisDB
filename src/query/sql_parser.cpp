/**
 * @file sql_parser.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.16
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SQL dialect compatibility layer – SELECT/INSERT/UPDATE/DELETE passthrough.
// Implements a standalone SQL tokenizer + recursive-descent parser and an
// AQL transpiler.  The generated AQL can be fed directly into executeAql().
//
// Thread-safety note: SQLParser instances are NOT thread-safe.
// Create one instance per thread or protect with a mutex.

#include "query/sql_parser.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#include "utils/error_registry.h"
#include "utils/logger.h"

namespace themis {
namespace query {

// ============================================================================
// Helpers – value serialisation shared by parser and transpiler
// ============================================================================

namespace {

/**
 * @brief Sql Value To AQL.
 * @param[in] val Input parameter.
 * @return Return value.
 * @details Calls: std::visit(), constexpr(), std::to_string(), str(), reserve(), size().
 */
std::string sqlValueToAQL(const SQLValue& val) {
    return std::visit([](auto&& v) -> std::string {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::nullptr_t>) {
            return "null";
        } else if constexpr (std::is_same_v<T, bool>) {
            return v ? "true" : "false";
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return std::to_string(v);
        } else if constexpr (std::is_same_v<T, double>) {
            std::ostringstream oss = {};
            oss << v;
            return oss.str();
        } else if constexpr (std::is_same_v<T, SQLParameter>) {
            return "$" + std::to_string(v.index);
        } else {
            // std::string – emit as a quoted AQL string literal
            std::string out = {};
            out.reserve(v.size() + 2);
            out += '"';
            for (char c : v) {
                if (c == '"') {
                  out += "\\\"";
                }
                else if (c == '\\') out += "\\\\";
                else if (c == '\n') out += "\\n";
                else if (c == '\r') out += "\\r";
                else if (c == '\t') out += "\\t";
                else out += c;
            }
            out += '"';
            return out;
        }
    }, val);
}

} // anonymous namespace

// ============================================================================
// SQLExpr toAQL implementations
// ============================================================================

std::string SQLLiteralExpr::toAQL(const std::string& /*var*/) const {
    return sqlValueToAQL(value);
}

std::string SQLColumnExpr::toAQL(const std::string& var) const {
    if (column == "*") {
      return var;
    }
    return var + "." + column;
}

std::string SQLBinaryOpExpr::toAQL(const std::string& var) const {
    if (op == "LIKE") {
        // AQL LIKE function: LIKE(doc.col, "pattern")
        return "LIKE(" + left->toAQL(var) + ", " + right->toAQL(var) + ")";
    }
    if (op == "IN") {
        return left->toAQL(var) + " IN " + right->toAQL(var);
    }
    return left->toAQL(var) + " " + op + " " + right->toAQL(var);
}

std::string SQLUnaryOpExpr::toAQL(const std::string& var) const {
    if (op == "NOT") {
        return "NOT " + operand->toAQL(var);
    }
    if (op == "IS_NULL") {
        return operand->toAQL(var) + " == null";
    }
    if (op == "IS_NOT_NULL") {
        return operand->toAQL(var) + " != null";
    }
    return operand->toAQL(var);
}

std::string SQLListExpr::toAQL(const std::string& var) const {
    std::ostringstream oss = {};
    oss << "[";
    for (size_t i = 0; i < elements.size(); ++i) {
        if (i > 0) {
          oss << ", ";
        }
        oss << elements[i]->toAQL(var);
    }
    oss << "]";
    return oss.str();
}

// ============================================================================
// Lexer / Tokenizer
// ============================================================================

namespace {

enum class SQLTokenType {
    // Keywords
    SELECT, FROM, WHERE, ORDER, BY, ASC, DESC, LIMIT, OFFSET,
    INSERT, INTO, VALUES,
    UPDATE, SET,
    DELETE,
    CREATE, TABLE, INDEX, JOIN, INNER, LEFT, RIGHT, FULL, CROSS, OUTER,
    ON, GROUP,
    PRIMARY, KEY, UNIQUE, FOREIGN, REFERENCES, CONSTRAINT, IF, EXISTS,
    AND, OR, NOT, IN, LIKE,
    IS, NUL, // NULL keyword (NUL to avoid conflict with NULL macro)
    TRUE_KW, FALSE_KW,
    AS, DISTINCT,
    // Operators
    EQ,     // =
    NEQ,    // != or <>
    LT,     // <
    LTE,    // <=
    GT,     // >
    GTE,    // >=
    // Punctuation
    PLUS, MINUS,
    COMMA, LPAREN, RPAREN, DOT, STAR, SEMICOLON,
    // Literals
    IDENT, STRING_LIT, INT_LIT, FLOAT_LIT, PARAMETER,
    // Special
    END_OF_INPUT, INVALID
};

struct SQLToken {
    SQLTokenType type;
    std::string  value;
    size_t       pos = 0;
};

static const std::unordered_map<std::string, SQLTokenType> kKeywords = {
    {"SELECT",   SQLTokenType::SELECT},
    {"FROM",     SQLTokenType::FROM},
    {"WHERE",    SQLTokenType::WHERE},
    {"ORDER",    SQLTokenType::ORDER},
    {"BY",       SQLTokenType::BY},
    {"ASC",      SQLTokenType::ASC},
    {"DESC",     SQLTokenType::DESC},
    {"LIMIT",    SQLTokenType::LIMIT},
    {"OFFSET",   SQLTokenType::OFFSET},
    {"INSERT",   SQLTokenType::INSERT},
    {"INTO",     SQLTokenType::INTO},
    {"VALUES",   SQLTokenType::VALUES},
    {"UPDATE",   SQLTokenType::UPDATE},
    {"SET",      SQLTokenType::SET},
    {"DELETE",   SQLTokenType::DELETE},
    {"CREATE",   SQLTokenType::CREATE},
    {"TABLE",    SQLTokenType::TABLE},
    {"INDEX",    SQLTokenType::INDEX},
    {"JOIN",     SQLTokenType::JOIN},
    {"INNER",    SQLTokenType::INNER},
    {"LEFT",     SQLTokenType::LEFT},
    {"RIGHT",    SQLTokenType::RIGHT},
    {"FULL",     SQLTokenType::FULL},
    {"CROSS",    SQLTokenType::CROSS},
    {"OUTER",    SQLTokenType::OUTER},
    {"ON",       SQLTokenType::ON},
    {"GROUP",    SQLTokenType::GROUP},
    {"PRIMARY",  SQLTokenType::PRIMARY},
    {"KEY",      SQLTokenType::KEY},
    {"UNIQUE",   SQLTokenType::UNIQUE},
    {"FOREIGN",  SQLTokenType::FOREIGN},
    {"REFERENCES", SQLTokenType::REFERENCES},
    {"CONSTRAINT", SQLTokenType::CONSTRAINT},
    {"IF",       SQLTokenType::IF},
    {"EXISTS",   SQLTokenType::EXISTS},
    {"AND",      SQLTokenType::AND},
    {"OR",       SQLTokenType::OR},
    {"NOT",      SQLTokenType::NOT},
    {"IN",       SQLTokenType::IN},
    {"LIKE",     SQLTokenType::LIKE},
    {"IS",       SQLTokenType::IS},
    {"NULL",     SQLTokenType::NUL},
    {"TRUE",     SQLTokenType::TRUE_KW},
    {"FALSE",    SQLTokenType::FALSE_KW},
    {"AS",       SQLTokenType::AS},
    {"DISTINCT", SQLTokenType::DISTINCT},
};

class SQLLexer {
public:
    explicit SQLLexer(const std::string& input) : input_(input), pos_(0) {}

    /**
     * @brief Tokenize.
     * @return Return value.
     * @details Calls: size(), skipWhitespace(), push_back(), readString(), std::isdigit(), readNumber(), std::isalpha(), readIdent().
     */
    std::vector<SQLToken> tokenize() {
        std::vector<SQLToken> tokens = {};

        while (pos_ < input_.size()) {
            skipWhitespace();
            if (pos_ >= input_.size()) {
              break;
            }

            size_t start = pos_;
            char c = input_[pos_];

            // Single-line comment (-- ...)
            if (c == '-' && pos_ + 1 < input_.size() && input_[pos_ + 1] == '-') {
                while (pos_ < input_.size() && input_[pos_] != '\n') {
                  ++pos_;
                }
                continue;
            }

            // String literals
            if (c == '\'' || c == '"') {
                tokens.push_back(readString(c, start));
                continue;
            }

            // Numbers
            if ((std::isdigit(c) || (c == '-' && pos_ + 1 < input_.size() && std::isdigit(input_[pos_ + 1])))) {
                tokens.push_back(readNumber(start));
                continue;
            }

            if (c == '$' && pos_ + 1 < input_.size() &&
                std::isdigit(static_cast<unsigned char>(input_[pos_ + 1]))) {
                ++pos_;
                std::string parameter;
                while (pos_ < input_.size() &&
                       std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
                    parameter.push_back(input_[pos_++]);
                }
                tokens.push_back(
                    {SQLTokenType::PARAMETER, parameter, start});
                continue;
            }

            // Identifiers / keywords
            if (std::isalpha(c) || c == '_') {
                tokens.push_back(readIdent(start));
                continue;
            }

            // Operators
            switch (c) {
                case '=': tokens.push_back({SQLTokenType::EQ, "=", start}); ++pos_; break;
                case '<':
                    if (pos_ + 1 < input_.size() && input_[pos_ + 1] == '=') {
                        tokens.push_back({SQLTokenType::LTE, "<=", start}); pos_ += 2;
                    } else if (pos_ + 1 < input_.size() && input_[pos_ + 1] == '>') {
                        tokens.push_back({SQLTokenType::NEQ, "<>", start}); pos_ += 2;
                    } else {
                        tokens.push_back({SQLTokenType::LT, "<", start}); ++pos_;
                    }
                    break;
                case '>':
                    if (pos_ + 1 < input_.size() && input_[pos_ + 1] == '=') {
                        tokens.push_back({SQLTokenType::GTE, ">=", start}); pos_ += 2;
                    } else {
                        tokens.push_back({SQLTokenType::GT, ">", start}); ++pos_;
                    }
                    break;
                case '!':
                    if (pos_ + 1 < input_.size() && input_[pos_ + 1] == '=') {
                        tokens.push_back({SQLTokenType::NEQ, "!=", start}); pos_ += 2;
                    } else {
                        tokens.push_back({SQLTokenType::INVALID, "!", start}); ++pos_;
                    }
                    break;
                case '+': tokens.push_back({SQLTokenType::PLUS, "+", start}); ++pos_; break;
                case '-': tokens.push_back({SQLTokenType::MINUS, "-", start}); ++pos_; break;
                case ',': tokens.push_back({SQLTokenType::COMMA, ",", start}); ++pos_; break;
                case '(': tokens.push_back({SQLTokenType::LPAREN, "(", start}); ++pos_; break;
                case ')': tokens.push_back({SQLTokenType::RPAREN, ")", start}); ++pos_; break;
                case '.': tokens.push_back({SQLTokenType::DOT, ".", start}); ++pos_; break;
                case '*': tokens.push_back({SQLTokenType::STAR, "*", start}); ++pos_; break;
                case ';': tokens.push_back({SQLTokenType::SEMICOLON, ";", start}); ++pos_; break;
                default:  tokens.push_back({SQLTokenType::INVALID, std::string(1, c), start}); ++pos_; break;
            }
        }
        tokens.push_back({SQLTokenType::END_OF_INPUT, "", input_.size()});
        return tokens;
    }

private:
    const std::string& input_;
    size_t pos_ = {};

    /**
     * @brief Skip Whitespace.
     * @details Calls: size(), std::isspace().
     */
    void skipWhitespace() {
        while (pos_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[pos_]))) {
          ++pos_;
        }
    }

    /**
     * @brief Read String.
     * @param[in] delim Input parameter.
     * @param[in] start Input parameter.
     * @return Return value.
     * @details Calls: size().
     */
    SQLToken readString(char delim, size_t start) {
        ++pos_; // skip opening delimiter
        std::string val = {};
        while (pos_ < input_.size()) {
            char ch = input_[pos_];
            // SQL doubled-delimiter escape: '' or "" within a string
            if (ch == delim) {
                if (pos_ + 1 < input_.size() && input_[pos_ + 1] == delim) {
                    val += delim;
                    pos_ += 2;
                    continue;
                }
                break; // closing delimiter
            }
            if (ch == '\\' && pos_ + 1 < input_.size()) {
                ++pos_;
                switch (input_[pos_]) {
                    case 'n': val += '\n'; break;
                    case 'r': val += '\r'; break;
                    case 't': val += '\t'; break;
                    default:  val += input_[pos_]; break;
                }
            } else {
                val += ch;
            }
            ++pos_;
        }
        if (input_.size() > pos_) ++pos_; // skip closing delimiter
        return {SQLTokenType::STRING_LIT, val, start};
    }

    SQLToken readNumber([[maybe_unused]] size_t start) {
        std::string val = {};
        if (input_[pos_] == '-') { val += '-'; ++pos_; }
        bool is_float = false;
        while ((pos_ < input_.size() && (std::isdigit(input_[pos_]) || input_[pos_] == '.'))) {
            if (input_[pos_] == '.') {
              is_float = true;
            }
            val += input_[pos_++];
        }
        return {is_float ? SQLTokenType::FLOAT_LIT : SQLTokenType::INT_LIT, val, start};
    }

    SQLToken readIdent([[maybe_unused]] size_t start) {
        std::string val = {};
        while ((pos_ < input_.size() && (std::isalnum(input_[pos_]) || input_[pos_] == '_'))) {
            val += input_[pos_++];
        }
        // Uppercase for keyword lookup
        std::string upper = val;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c){ return std::toupper(c); });
        auto it = kKeywords.find(upper);
        if (it != kKeywords.end()) {
            return {it->second, upper, start};
        }
        return {SQLTokenType::IDENT, val, start};
    }
};

// ============================================================================
// Recursive-descent parser
// ============================================================================

class SQLParserImpl {
public:
    /**
     * @brief SQLParser Impl.
     * @param[in] tokens Input parameter.
     * @return Return value.
     */
    explicit SQLParserImpl(std::vector<SQLToken> tokens)
        : tokens_(std::move(tokens)), pos_(0) {}

    /**
     * @brief Parse Statement.
     * @return Return value.
     * @details Calls: current(), parseSelect(), error(), code(), context(), std::move(), value(), Ok().
     */
    Result<SQLASTNode> parseStatement() {
        if (current().type == SQLTokenType::SELECT) {
            auto res = parseSelect();
            if (!res) {
              return Err<SQLASTNode>(res.error().code(), res.error().context());
            }
            SQLASTNode node;
            node.statement_type = SQLStatementType::Select;
            node.select = std::move(res.value());
            return finish(std::move(node));
        }
        if (current().type == SQLTokenType::INSERT) {
            auto res = parseInsert();
            if (!res) {
              return Err<SQLASTNode>(res.error().code(), res.error().context());
            }
            SQLASTNode node;
            node.statement_type = SQLStatementType::Insert;
            node.insert = std::move(res.value());
            return finish(std::move(node));
        }
        if (current().type == SQLTokenType::UPDATE) {
            auto res = parseUpdate();
            if (!res) {
              return Err<SQLASTNode>(res.error().code(), res.error().context());
            }
            SQLASTNode node;
            node.statement_type = SQLStatementType::Update;
            node.update = std::move(res.value());
            return finish(std::move(node));
        }
        if (current().type == SQLTokenType::DELETE) {
            auto res = parseDelete();
            if (!res) {
              return Err<SQLASTNode>(res.error().code(), res.error().context());
            }
            SQLASTNode node;
            node.statement_type = SQLStatementType::Delete;
            node.del = std::move(res.value());
            return finish(std::move(node));
        }
        if (current().type == SQLTokenType::CREATE) {
            if (tokens_.size() > pos_ + 1 &&
                tokens_[pos_ + 1].type == SQLTokenType::UNIQUE) {
                auto result = parseCreateIndex();
                if (!result) {
                    return Err<SQLASTNode>(
                        result.error().code(), result.error().context());
                }
                SQLASTNode node;
                node.statement_type = SQLStatementType::CreateIndex;
                node.create_index = std::move(result.value());
                node.create_index->unique = true;
                return finish(std::move(node));
            }
            if (tokens_.size() > pos_ + 1 &&
                tokens_[pos_ + 1].type == SQLTokenType::TABLE) {
                auto result = parseCreateTable();
                if (!result) {
                    return Err<SQLASTNode>(
                        result.error().code(), result.error().context());
                }
                SQLASTNode node;
                node.statement_type = SQLStatementType::CreateTable;
                node.create_table = std::move(result.value());
                return finish(std::move(node));
            }
            if (tokens_.size() > pos_ + 1 &&
                tokens_[pos_ + 1].type == SQLTokenType::INDEX) {
                auto result = parseCreateIndex();
                if (!result) {
                    return Err<SQLASTNode>(
                        result.error().code(), result.error().context());
                }
                SQLASTNode node;
                node.statement_type = SQLStatementType::CreateIndex;
                node.create_index = std::move(result.value());
                return finish(std::move(node));
            }
        }

        return parseError(
            "Expected SELECT, INSERT, UPDATE, DELETE, CREATE TABLE, or CREATE INDEX");
    }

private:
    std::vector<SQLToken> tokens_;
    size_t pos_ = {};

    const SQLToken& current() const { return tokens_[pos_]; }

    /**
     * @brief Advance an iterator within the validated range.
     * @details Calls: size().
     */
    void advance() {
        if (pos_ + 1 < tokens_.size()) {
          ++pos_;
        }
    }

    bool check(SQLTokenType t) const { return current().type == t; }

    /**
     * @brief Match.
     * @param[in] t Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: check(), advance().
     */
    bool match(SQLTokenType t) {
        if (check(t)) { advance(); return true; }
        return false;
    }

    Result<SQLASTNode> finish(SQLASTNode node) {
        if (!check(SQLTokenType::END_OF_INPUT)) {
            return parseError("Unexpected trailing SQL tokens");
        }
        return Ok(std::move(node));
    }

    Result<SQLASTNode> parseError(const std::string& msg) const {
        return Err<SQLASTNode>(
            errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
            msg + " (at position " + std::to_string(current().pos) + ", token '" + current().value + "')"
        );
    }

    template<typename T>
    /**
     * @brief Forward Error.
     * @param[in] src Input parameter.
     * @return Return value.
     * @details Calls: error(), code(), context().
     */
    static Result<T> forwardError(const Result<SQLASTNode>& src) {
        return Err<T>(src.error().code(), src.error().context());
    }

    Result<SQLSelectItem> parseSelectItem() {
        SQLSelectItem item;
        if (match(SQLTokenType::STAR)) {
            item.star = true;
            return Ok(std::move(item));
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected select item");
            return Err<SQLSelectItem>(
                err.error().code(), err.error().context());
        }

        std::string first = current().value;
        advance();
        std::string upper = first;
        std::transform(
            upper.begin(), upper.end(), upper.begin(),
            [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });

        if ((upper == "COUNT" || upper == "SUM" || upper == "AVG" ||
             upper == "MIN" || upper == "MAX") &&
            match(SQLTokenType::LPAREN)) {
            item.aggregate = upper;
            if (match(SQLTokenType::STAR)) {
                item.star = true;
            } else {
                if (!check(SQLTokenType::IDENT)) {
                    auto err = parseError("Expected aggregate argument");
                    return Err<SQLSelectItem>(
                        err.error().code(), err.error().context());
                }
                item.column = current().value;
                advance();
                if (match(SQLTokenType::DOT)) {
                    item.table = std::move(item.column);
                    if (!check(SQLTokenType::IDENT)) {
                        auto err = parseError(
                            "Expected column after aggregate table qualifier");
                        return Err<SQLSelectItem>(
                            err.error().code(), err.error().context());
                    }
                    item.column = current().value;
                    advance();
                }
            }
            if (!match(SQLTokenType::RPAREN)) {
                auto err = parseError("Expected ')' after aggregate");
                return Err<SQLSelectItem>(
                    err.error().code(), err.error().context());
            }
        } else {
            item.column = std::move(first);
            if (match(SQLTokenType::DOT)) {
                item.table = std::move(item.column);
                if (check(SQLTokenType::STAR)) {
                    item.star = true;
                    advance();
                } else if (check(SQLTokenType::IDENT)) {
                    item.column = current().value;
                    advance();
                } else {
                    auto err = parseError(
                        "Expected column after table qualifier");
                    return Err<SQLSelectItem>(
                        err.error().code(), err.error().context());
                }
            }
        }

        if (match(SQLTokenType::AS)) {
            if (!check(SQLTokenType::IDENT)) {
                auto err = parseError("Expected alias after AS");
                return Err<SQLSelectItem>(
                    err.error().code(), err.error().context());
            }
            item.alias = current().value;
            advance();
        } else if (check(SQLTokenType::IDENT) &&
                   !isKeyword(current().type)) {
            item.alias = current().value;
            advance();
        }
        return Ok(std::move(item));
    }


    /**
     * @brief Parse Select.
     * @return Return value.
     * @throws std::runtime_error if an error occurs.
     * @details Calls: advance(), match(), check(), parseError(), error(), code(), context(), current().
     */
    Result<SQLSelectStatement> parseSelect() {
        advance(); // consume SELECT
        SQLSelectStatement stmt;

        stmt.distinct = match(SQLTokenType::DISTINCT);

        while (true) {
            auto item = parseSelectItem();
            if (!item) {
                return Err<SQLSelectStatement>(
                    item.error().code(), item.error().context());
            }
            stmt.items.push_back(std::move(item.value()));
            const auto& parsed = stmt.items.back();
            if (parsed.star && parsed.aggregate.empty()) {
                if (parsed.table.empty()) {
                    stmt.star = true;
                }
            }
            if (!parsed.aggregate.empty() || !parsed.star) {
                stmt.columns.push_back(parsed.column);
            }
            if (!match(SQLTokenType::COMMA)) {
                break;
            }
        }

        // FROM
        if (!match(SQLTokenType::FROM)) {
            auto err = parseError("Expected FROM");
            return Err<SQLSelectStatement>(err.error().code(), err.error().context());
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected table name after FROM");
            return Err<SQLSelectStatement>(err.error().code(), err.error().context());
        }
        stmt.table = current().value;
        advance();
        if (check(SQLTokenType::AS)) {
            advance();
            if (!check(SQLTokenType::IDENT)) {
                auto err = parseError("Expected table alias after AS");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            stmt.table_alias = current().value;
            advance();
        } else if (check(SQLTokenType::IDENT) && !isKeyword(current().type)) {
            stmt.table_alias = current().value;
            advance();
        }

        while (check(SQLTokenType::INNER) || check(SQLTokenType::JOIN)) {
            match(SQLTokenType::INNER);
            if (!match(SQLTokenType::JOIN)) {
                auto err = parseError("Expected JOIN");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            SQLJoin join;
            if (!check(SQLTokenType::IDENT)) {
                auto err = parseError("Expected table name after JOIN");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            join.table = current().value;
            advance();
            if (match(SQLTokenType::AS)) {
                if (!check(SQLTokenType::IDENT)) {
                    auto err = parseError("Expected table alias after AS");
                    return Err<SQLSelectStatement>(
                        err.error().code(), err.error().context());
                }
                join.alias = current().value;
                advance();
            } else if (check(SQLTokenType::IDENT) &&
                       !isKeyword(current().type)) {
                join.alias = current().value;
                advance();
            }
            if (!match(SQLTokenType::ON)) {
                auto err = parseError("Expected ON after JOIN table");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            auto condition = parseExpr();
            if (!condition) {
                return Err<SQLSelectStatement>(
                    condition.error().code(), condition.error().context());
            }
            join.condition = std::move(condition.value());
            stmt.joins.push_back(std::move(join));
        }

        // Optional WHERE
        if (match(SQLTokenType::WHERE)) {
            auto expr = parseExpr();
            if (!expr) {
              return Err<SQLSelectStatement>(expr.error().code(), expr.error().context());
            }
            stmt.where = std::move(expr.value());
        }

        if (match(SQLTokenType::GROUP)) {
            if (!match(SQLTokenType::BY)) {
                auto err = parseError("Expected BY after GROUP");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            while (check(SQLTokenType::IDENT)) {
                std::string column = current().value;
                advance();
                if (check(SQLTokenType::DOT)) {
                    advance();
                    if (!check(SQLTokenType::IDENT)) {
                        auto err = parseError(
                            "Expected column after '.' in GROUP BY");
                        return Err<SQLSelectStatement>(
                            err.error().code(), err.error().context());
                    }
                    column = current().value;
                    advance();
                }
                stmt.group_by.push_back(std::move(column));
                if (!match(SQLTokenType::COMMA)) {
                    break;
                }
            }
        }

        // Optional ORDER BY
        if (check(SQLTokenType::ORDER)) {
            advance();
            if (!match(SQLTokenType::BY)) {
                auto err = parseError("Expected BY after ORDER");
                return Err<SQLSelectStatement>(err.error().code(), err.error().context());
            }
            while (check(SQLTokenType::IDENT)) {
                SQLSortSpec spec;
                spec.column = current().value;
                advance();
                if (check(SQLTokenType::DOT)) {
                    advance();
                    if (!check(SQLTokenType::IDENT)) {
                        auto err = parseError(
                            "Expected column after '.' in ORDER BY");
                        return Err<SQLSelectStatement>(
                            err.error().code(), err.error().context());
                    }
                    spec.table = std::move(spec.column);
                    spec.column = current().value;
                    advance();
                }
                if (match(SQLTokenType::DESC)) {
                    spec.ascending = false;
                } else {
                    match(SQLTokenType::ASC);
                    spec.ascending = true;
                }
                stmt.order_by.push_back(spec);
                if (!match(SQLTokenType::COMMA)) {
                  break;
                }
            }
        }

        // Optional LIMIT
        if (match(SQLTokenType::LIMIT)) {
            if (!check(SQLTokenType::INT_LIT)) {
                auto err = parseError("Expected integer after LIMIT");
                return Err<SQLSelectStatement>(err.error().code(), err.error().context());
            }
            stmt.limit = [&]() -> int64_t {
                try { return std::stoll(current().value); }
                catch (...) {
                    THEMIS_WARN("sql_parser: unhandled exception caught");
                    throw std::runtime_error("SQL LIMIT value '" + current().value + "' is out of integer range");
                }
            }();
            advance();
            // Optional OFFSET
            if (match(SQLTokenType::OFFSET)) {
                if (!check(SQLTokenType::INT_LIT)) {
                    auto err = parseError("Expected integer after OFFSET");
                    return Err<SQLSelectStatement>(err.error().code(), err.error().context());
                }
                stmt.offset = [&]() -> int64_t {
                    try { return std::stoll(current().value); }
                    catch (...) {
                        THEMIS_WARN("sql_parser: unhandled exception caught");
                        throw std::runtime_error("SQL OFFSET value '" + current().value + "' is out of integer range");
                    }
                }();
                advance();
            }
        }
        if (match(SQLTokenType::OFFSET)) {
            if (!check(SQLTokenType::INT_LIT)) {
                auto err = parseError("Expected integer after OFFSET");
                return Err<SQLSelectStatement>(
                    err.error().code(), err.error().context());
            }
            stmt.offset = [&]() -> int64_t {
                try {
                    return std::stoll(current().value);
                } catch (...) {
                    throw std::runtime_error(
                        "SQL OFFSET value '" + current().value +
                        "' is out of integer range");
                }
            }();
            advance();
        }

        // Optional trailing semicolon
        match(SQLTokenType::SEMICOLON);

        return Ok(std::move(stmt));
    }


    /**
     * @brief Parse Insert.
     * @return Return value.
     * @details Calls: advance(), match(), parseError(), error(), code(), context(), check(), current().
     */
    Result<SQLInsertStatement> parseInsert() {
        advance(); // consume INSERT
        if (!match(SQLTokenType::INTO)) {
            auto err = parseError("Expected INTO after INSERT");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected table name after INSERT INTO");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }
        SQLInsertStatement stmt;
        stmt.table = current().value;
        advance();

        // Column list
        if (!match(SQLTokenType::LPAREN)) {
            auto err = parseError("Expected '(' after table name in INSERT");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }
        while (check(SQLTokenType::IDENT)) {
            stmt.columns.push_back(current().value);
            advance();
            if (!match(SQLTokenType::COMMA)) {
              break;
            }
        }
        if (!match(SQLTokenType::RPAREN)) {
            auto err = parseError("Expected ')' after column list in INSERT");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }

        // VALUES
        if (!match(SQLTokenType::VALUES)) {
            auto err = parseError("Expected VALUES in INSERT statement");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }
        if (!match(SQLTokenType::LPAREN)) {
            auto err = parseError("Expected '(' after VALUES");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }
        while (!check(SQLTokenType::RPAREN) && !check(SQLTokenType::END_OF_INPUT)) {
            auto val = parseLiteralValue();
            if (!val) {
              return Err<SQLInsertStatement>(val.error().code(), val.error().context());
            }
            stmt.values.push_back(std::move(val.value()));
            if (!match(SQLTokenType::COMMA)) {
              break;
            }
        }
        if (!match(SQLTokenType::RPAREN)) {
            auto err = parseError("Expected ')' after VALUES list");
            return Err<SQLInsertStatement>(err.error().code(), err.error().context());
        }

        if (stmt.columns.size() != stmt.values.size()) {
            return Err<SQLInsertStatement>(
                errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                "Column count does not match value count in INSERT"
            );
        }

        match(SQLTokenType::SEMICOLON);
        return Ok(std::move(stmt));
    }


    /**
     * @brief Parse Update.
     * @return Return value.
     * @details Calls: advance(), check(), parseError(), error(), code(), context(), current(), match().
     */
    Result<SQLUpdateStatement> parseUpdate() {
        advance(); // consume UPDATE
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected table name after UPDATE");
            return Err<SQLUpdateStatement>(err.error().code(), err.error().context());
        }
        SQLUpdateStatement stmt;
        stmt.table = current().value;
        advance();

        if (!match(SQLTokenType::SET)) {
            auto err = parseError("Expected SET after table name in UPDATE");
            return Err<SQLUpdateStatement>(err.error().code(), err.error().context());
        }

        // assignment list: col = val [, col = val ...]
        while (check(SQLTokenType::IDENT)) {
            std::string col = current().value;
            advance();
            if (!match(SQLTokenType::EQ)) {
                auto err = parseError("Expected '=' in SET assignment");
                return Err<SQLUpdateStatement>(err.error().code(), err.error().context());
            }
            auto expression = parseAdditive();
            if (!expression) {
                return Err<SQLUpdateStatement>(
                    expression.error().code(),
                    expression.error().context());
            }
            SQLAssignment assignment;
            assignment.column = std::move(col);
            assignment.expression = std::move(expression.value());
            if (const auto literal = std::dynamic_pointer_cast<SQLLiteralExpr>(
                    assignment.expression)) {
                assignment.value = literal->value;
            }
            stmt.assignments.push_back(std::move(assignment));
            if (!match(SQLTokenType::COMMA)) {
              break;
            }
        }

        if (stmt.assignments.empty()) {
            return Err<SQLUpdateStatement>(
                errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                "UPDATE statement requires at least one SET assignment"
            );
        }

        // Optional WHERE
        if (match(SQLTokenType::WHERE)) {
            auto expr = parseExpr();
            if (!expr) {
              return Err<SQLUpdateStatement>(expr.error().code(), expr.error().context());
            }
            stmt.where = std::move(expr.value());
        }

        match(SQLTokenType::SEMICOLON);
        return Ok(std::move(stmt));
    }


    /**
     * @brief Parse Delete.
     * @return Return value.
     * @details Calls: advance(), match(), parseError(), error(), code(), context(), check(), current().
     */
    Result<SQLDeleteStatement> parseDelete() {
        advance(); // consume DELETE
        if (!match(SQLTokenType::FROM)) {
            auto err = parseError("Expected FROM after DELETE");
            return Err<SQLDeleteStatement>(err.error().code(), err.error().context());
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected table name after DELETE FROM");
            return Err<SQLDeleteStatement>(err.error().code(), err.error().context());
        }
        SQLDeleteStatement stmt;
        stmt.table = current().value;
        advance();

        // Optional WHERE
        if (match(SQLTokenType::WHERE)) {
            auto expr = parseExpr();
            if (!expr) {
              return Err<SQLDeleteStatement>(expr.error().code(), expr.error().context());
            }
            stmt.where = std::move(expr.value());
        }

        match(SQLTokenType::SEMICOLON);
        return Ok(std::move(stmt));
    }

    Result<SQLCreateTableStatement> parseCreateTable() {
        advance(); // CREATE
        advance(); // TABLE
        SQLCreateTableStatement statement;
        if (match(SQLTokenType::IF)) {
            if (!match(SQLTokenType::NOT) || !match(SQLTokenType::EXISTS)) {
                auto err = parseError("Expected NOT EXISTS after IF");
                return Err<SQLCreateTableStatement>(
                    err.error().code(), err.error().context());
            }
            statement.if_not_exists = true;
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected table name after CREATE TABLE");
            return Err<SQLCreateTableStatement>(
                err.error().code(), err.error().context());
        }
        statement.table = current().value;
        advance();
        if (!match(SQLTokenType::LPAREN)) {
            auto err = parseError("Expected '(' after table name");
            return Err<SQLCreateTableStatement>(
                err.error().code(), err.error().context());
        }

        while (!check(SQLTokenType::RPAREN) &&
               !check(SQLTokenType::END_OF_INPUT)) {
            if (match(SQLTokenType::CONSTRAINT)) {
                if (check(SQLTokenType::IDENT)) {
                    advance();
                }
            }
            if (check(SQLTokenType::PRIMARY) ||
                check(SQLTokenType::UNIQUE) ||
                check(SQLTokenType::FOREIGN)) {
                auto constraint = parseTableConstraint();
                if (!constraint) {
                    return Err<SQLCreateTableStatement>(
                        constraint.error().code(),
                        constraint.error().context());
                }
                statement.constraints.push_back(
                    std::move(constraint.value()));
            } else {
                auto column = parseColumnDefinition();
                if (!column) {
                    return Err<SQLCreateTableStatement>(
                        column.error().code(), column.error().context());
                }
                statement.columns.push_back(std::move(column.value()));
            }
            if (!match(SQLTokenType::COMMA)) {
                break;
            }
        }
        if (!match(SQLTokenType::RPAREN)) {
            auto err = parseError("Expected ')' after table definition");
            return Err<SQLCreateTableStatement>(
                err.error().code(), err.error().context());
        }
        match(SQLTokenType::SEMICOLON);
        return Ok(std::move(statement));
    }

    Result<SQLColumnDefinition> parseColumnDefinition() {
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected column name");
            return Err<SQLColumnDefinition>(
                err.error().code(), err.error().context());
        }
        SQLColumnDefinition column;
        column.name = current().value;
        advance();
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected SQL type for column " + column.name);
            return Err<SQLColumnDefinition>(
                err.error().code(), err.error().context());
        }
        column.type_name = current().value;
        advance();
        while (check(SQLTokenType::IDENT) &&
               !isColumnModifier(current().value)) {
            column.type_name += " " + current().value;
            advance();
        }
        if (match(SQLTokenType::LPAREN)) {
            std::size_t depth = 1;
            column.type_name.push_back('(');
            while (depth > 0 && !check(SQLTokenType::END_OF_INPUT)) {
                if (check(SQLTokenType::LPAREN)) {
                    ++depth;
                    column.type_name.push_back('(');
                } else if (check(SQLTokenType::RPAREN)) {
                    --depth;
                    if (depth == 0) {
                        column.type_name.push_back(')');
                        advance();
                        break;
                    }
                    column.type_name.push_back(')');
                } else {
                    column.type_name += current().value;
                }
                advance();
            }
            if (depth != 0) {
                auto err = parseError("Unterminated SQL type modifier");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
        }
        if (match(SQLTokenType::NOT)) {
            if (!match(SQLTokenType::NUL)) {
                auto err = parseError("Expected NULL after NOT");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
            column.nullable = false;
        } else {
            match(SQLTokenType::NUL);
        }
        if (match(SQLTokenType::PRIMARY)) {
            if (!match(SQLTokenType::KEY)) {
                auto err = parseError("Expected KEY after PRIMARY");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
            column.primary_key = true;
            column.nullable = false;
        }
        if (match(SQLTokenType::UNIQUE)) {
            column.unique = true;
        }
        if (match(SQLTokenType::REFERENCES)) {
            if (!check(SQLTokenType::IDENT)) {
                auto err = parseError("Expected referenced table");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
            column.referenced_table = current().value;
            advance();
            if (!match(SQLTokenType::LPAREN) ||
                !check(SQLTokenType::IDENT)) {
                auto err = parseError(
                    "Expected referenced column in parentheses");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
            column.referenced_column = current().value;
            advance();
            if (!match(SQLTokenType::RPAREN)) {
                auto err = parseError("Expected ')' after referenced column");
                return Err<SQLColumnDefinition>(
                    err.error().code(), err.error().context());
            }
        }
        // Bounded DDL accepts but does not preserve default clauses. Reject them
        // rather than silently changing insert semantics.
        if (current().type == SQLTokenType::IDENT) {
            return Err<SQLColumnDefinition>(
                errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                "Unsupported column modifier '" + current().value + "'");
        }
        return Ok(std::move(column));
    }

    Result<SQLTableConstraint> parseTableConstraint() {
        SQLTableConstraint constraint;
        if (match(SQLTokenType::PRIMARY)) {
            if (!match(SQLTokenType::KEY)) {
                auto err = parseError("Expected KEY after PRIMARY");
                return Err<SQLTableConstraint>(
                    err.error().code(), err.error().context());
            }
            constraint.kind = SQLTableConstraint::Kind::PrimaryKey;
            auto columns = parseIdentifierList();
            if (!columns) {
                return Err<SQLTableConstraint>(
                    columns.error().code(), columns.error().context());
            }
            constraint.columns = std::move(columns.value());
            return Ok(std::move(constraint));
        }
        if (match(SQLTokenType::UNIQUE)) {
            constraint.kind = SQLTableConstraint::Kind::Unique;
            auto columns = parseIdentifierList();
            if (!columns) {
                return Err<SQLTableConstraint>(
                    columns.error().code(), columns.error().context());
            }
            constraint.columns = std::move(columns.value());
            return Ok(std::move(constraint));
        }
        if (match(SQLTokenType::FOREIGN)) {
            if (!match(SQLTokenType::KEY)) {
                auto err = parseError("Expected KEY after FOREIGN");
                return Err<SQLTableConstraint>(
                    err.error().code(), err.error().context());
            }
            constraint.kind = SQLTableConstraint::Kind::ForeignKey;
            auto columns = parseIdentifierList();
            if (!columns) {
                return Err<SQLTableConstraint>(
                    columns.error().code(), columns.error().context());
            }
            constraint.columns = std::move(columns.value());
            if (!match(SQLTokenType::REFERENCES) ||
                !check(SQLTokenType::IDENT)) {
                auto err = parseError(
                    "Expected REFERENCES table after FOREIGN KEY");
                return Err<SQLTableConstraint>(
                    err.error().code(), err.error().context());
            }
            constraint.referenced_table = current().value;
            advance();
            auto referenced = parseIdentifierList();
            if (!referenced) {
                return Err<SQLTableConstraint>(
                    referenced.error().code(), referenced.error().context());
            }
            constraint.referenced_columns =
                std::move(referenced.value());
            if (constraint.columns.size() !=
                constraint.referenced_columns.size()) {
                auto err = parseError(
                    "Foreign-key column count does not match references");
                return Err<SQLTableConstraint>(
                    err.error().code(), err.error().context());
            }
            return Ok(std::move(constraint));
        }
        auto err = parseError("Unsupported table constraint");
        return Err<SQLTableConstraint>(
            err.error().code(), err.error().context());
    }

    Result<SQLCreateIndexStatement> parseCreateIndex() {
        advance(); // CREATE
        SQLCreateIndexStatement statement;
        if (match(SQLTokenType::UNIQUE)) {
            statement.unique = true;
        }
        if (!match(SQLTokenType::INDEX)) {
            auto err = parseError("Expected INDEX after CREATE");
            return Err<SQLCreateIndexStatement>(
                err.error().code(), err.error().context());
        }
        if (!check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected index name");
            return Err<SQLCreateIndexStatement>(
                err.error().code(), err.error().context());
        }
        statement.name = current().value;
        advance();
        if (!match(SQLTokenType::ON) || !check(SQLTokenType::IDENT)) {
            auto err = parseError("Expected ON table after index name");
            return Err<SQLCreateIndexStatement>(
                err.error().code(), err.error().context());
        }
        statement.table = current().value;
        advance();
        auto columns = parseIdentifierList();
        if (!columns) {
            return Err<SQLCreateIndexStatement>(
                columns.error().code(), columns.error().context());
        }
        statement.columns = std::move(columns.value());
        match(SQLTokenType::SEMICOLON);
        return Ok(std::move(statement));
    }

    Result<std::vector<std::string>> parseIdentifierList() {
        if (!match(SQLTokenType::LPAREN)) {
            auto err = parseError("Expected '(' before identifier list");
            return Err<std::vector<std::string>>(
                err.error().code(), err.error().context());
        }
        std::vector<std::string> values;
        while (check(SQLTokenType::IDENT)) {
            values.push_back(current().value);
            advance();
            if (!match(SQLTokenType::COMMA)) {
                break;
            }
        }
        if (values.empty() || !match(SQLTokenType::RPAREN)) {
            auto err = parseError("Expected nonempty identifier list and ')'");
            return Err<std::vector<std::string>>(
                err.error().code(), err.error().context());
        }
        return Ok(std::move(values));
    }

    static bool isColumnModifier(const std::string& value) {
        std::string upper = value;
        std::transform(
            upper.begin(), upper.end(), upper.begin(),
            [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
        return upper == "NOT" || upper == "NULL" ||
               upper == "PRIMARY" || upper == "UNIQUE" ||
               upper == "REFERENCES";
    }


    /**
     * @brief Parse Expr.
     * @return Return value.
     * @details Calls: parseOr().
     */
    Result<std::shared_ptr<SQLExpr>> parseExpr() {
        return parseOr();
    }

    /**
     * @brief Parse Or.
     * @return Return value.
     * @details Calls: parseAnd(), check(), advance(), Ok(), std::move(), value().
     */
    Result<std::shared_ptr<SQLExpr>> parseOr() {
        auto left = parseAnd();
        if (!left) {
          return left;
        }
        while (check(SQLTokenType::OR)) {
            advance();
            auto right = parseAnd();
            if (!right) {
              return right;
            }
            left = Ok(std::static_pointer_cast<SQLExpr>(std::make_shared<SQLBinaryOpExpr>("OR", std::move(left.value()), std::move(right.value()))));
        }
        return left;
    }

    /**
     * @brief Parse And.
     * @return Return value.
     * @details Calls: parseNot(), check(), advance(), Ok(), std::move(), value().
     */
    Result<std::shared_ptr<SQLExpr>> parseAnd() {
        auto left = parseNot();
        if (!left) {
          return left;
        }
        while (check(SQLTokenType::AND)) {
            advance();
            auto right = parseNot();
            if (!right) {
              return right;
            }
            left = Ok(std::static_pointer_cast<SQLExpr>(std::make_shared<SQLBinaryOpExpr>("AND", std::move(left.value()), std::move(right.value()))));
        }
        return left;
    }

    /**
     * @brief Parse Not.
     * @return Return value.
     * @details Calls: match(), parseComparison(), std::move(), value().
     */
    Result<std::shared_ptr<SQLExpr>> parseNot() {
        if (match(SQLTokenType::NOT)) {
            auto operand = parseComparison();
            if (!operand) {
              return operand;
            }
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLUnaryOpExpr>("NOT", std::move(operand.value()))
            );
        }
        return parseComparison();
    }

    /**
     * @brief Parse Comparison.
     * @return Return value.
     * @details Calls: parsePrimary(), check(), advance(), match(), parseError(), error(), code(), context().
     */
    Result<std::shared_ptr<SQLExpr>> parseComparison() {
        auto left = parseAdditive();
        if (!left) {
          return left;
        }

        // IS [NOT] NULL
        if (check(SQLTokenType::IS)) {
            advance();
            bool is_not = match(SQLTokenType::NOT);
            if (!match(SQLTokenType::NUL)) {
                auto err = parseError("Expected NULL after IS [NOT]");
                return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
            }
            std::string op = is_not ? "IS_NOT_NULL" : "IS_NULL";
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLUnaryOpExpr>(op, std::move(left.value()))
            );
        }

        // [NOT] IN (list)
        bool negated = false;
        if (check(SQLTokenType::NOT)) {
            advance();
            negated = true;
        }
        if (check(SQLTokenType::IN)) {
            advance();
            if (!match(SQLTokenType::LPAREN)) {
                auto err = parseError("Expected '(' after IN");
                return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
            }
            std::vector<std::shared_ptr<SQLExpr>> elems;
            while (!check(SQLTokenType::RPAREN) && !check(SQLTokenType::END_OF_INPUT)) {
                auto elem = parsePrimary();
                if (!elem) {
                  return elem;
                }
                elems.push_back(std::move(elem.value()));
                if (!match(SQLTokenType::COMMA)) {
                  break;
                }
            }
            if (!match(SQLTokenType::RPAREN)) {
                auto err = parseError("Expected ')' after IN list");
                return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
            }
            auto list = std::make_shared<SQLListExpr>(std::move(elems));
            std::shared_ptr<SQLExpr> in_expr = std::make_shared<SQLBinaryOpExpr>("IN", std::move(left.value()), std::move(list));
            if (negated) {
                in_expr = std::make_shared<SQLUnaryOpExpr>("NOT", std::move(in_expr));
            }
            return Ok(std::move(in_expr));
        }
        if (negated) {
            // "NOT" was consumed but no IN followed – putting it back is tricky;
            // treat as parse error for unsupported syntax
            auto err = parseError("NOT without IN is not supported in this context");
            return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
        }

        // LIKE
        if (check(SQLTokenType::LIKE)) {
            advance();
            auto right = parseAdditive();
            if (!right) {
              return right;
            }
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLBinaryOpExpr>("LIKE", std::move(left.value()), std::move(right.value()))
            );
        }

        // Comparison operators: =, !=, <>, <, <=, >, >=
        std::string op = {};
        switch (current().type) {
            case SQLTokenType::EQ:  op = "=="; advance(); break;
            case SQLTokenType::NEQ: op = "!="; advance(); break;
            case SQLTokenType::LT:  op = "<";  advance(); break;
            case SQLTokenType::LTE: op = "<="; advance(); break;
            case SQLTokenType::GT:  op = ">";  advance(); break;
            case SQLTokenType::GTE: op = ">="; advance(); break;
            default: return left; // no operator – just return the primary
        }

        auto right = parseAdditive();
        if (!right) {
          return right;
        }
        return Ok<std::shared_ptr<SQLExpr>>(
            std::make_shared<SQLBinaryOpExpr>(op, std::move(left.value()), std::move(right.value()))
        );
    }

    Result<std::shared_ptr<SQLExpr>> parseAdditive() {
        auto left = parsePrimary();
        if (!left) {
            return left;
        }
        while (check(SQLTokenType::PLUS) ||
               check(SQLTokenType::MINUS)) {
            std::string operation =
                check(SQLTokenType::PLUS) ? "+" : "-";
            advance();
            auto right = parsePrimary();
            if (!right) {
                return right;
            }
            left = Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLBinaryOpExpr>(
                    std::move(operation),
                    std::move(left.value()),
                    std::move(right.value())));
        }
        return left;
    }

    /**
     * @brief Parse Primary.
     * @return Return value.
     * @throws std::runtime_error if an error occurs.
     * @details Calls: match(), parseExpr(), parseError(), error(), code(), context(), check(), current().
     */
    Result<std::shared_ptr<SQLExpr>> parsePrimary() {
        // Parenthesised sub-expression
        if (match(SQLTokenType::LPAREN)) {
            auto inner = parseExpr();
            if (!inner) {
              return inner;
            }
            if (!match(SQLTokenType::RPAREN)) {
                auto err = parseError("Expected ')' after expression");
                return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
            }
            return inner;
        }

        // NULL keyword
        if (match(SQLTokenType::NUL)) {
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{std::nullptr_t{}})
            );
        }
        if (check(SQLTokenType::PARAMETER)) {
            std::size_t index = 0;
            const auto parameter = current().value;
            const auto conversion = std::from_chars(
                parameter.data(),
                parameter.data() + parameter.size(),
                index);
            if (conversion.ec != std::errc{} ||
                conversion.ptr != parameter.data() + parameter.size() ||
                index == 0) {
                return Err<std::shared_ptr<SQLExpr>>(
                    errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                    "Invalid positional parameter $" + parameter);
            }
            advance();
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(
                    SQLValue{SQLParameter{index}}));
        }
        // TRUE / FALSE
        if (match(SQLTokenType::TRUE_KW)) {
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{true})
            );
        }
        if (match(SQLTokenType::FALSE_KW)) {
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{false})
            );
        }

        // String literal
        if (check(SQLTokenType::STRING_LIT)) {
            std::string val = current().value;
            advance();
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{val})
            );
        }
        // Integer literal
        if (check(SQLTokenType::INT_LIT)) {
            int64_t val;
            try { val = std::stoll(current().value); }
            catch (...) {
                THEMIS_WARN("sql_parser::parsePrimary: unhandled exception caught");
                throw std::runtime_error("Integer literal '" + current().value + "' is out of range");
            }
            advance();
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{val})
            );
        }
        // Float literal
        if (check(SQLTokenType::FLOAT_LIT)) {
            double val = 0;
            try { val = std::stod(current().value); }
            catch (...) {
                THEMIS_WARN("sql_parser::parsePrimary: unhandled exception caught");
                throw std::runtime_error("Float literal '" + current().value + "' is out of range");
            }
            advance();
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLLiteralExpr>(SQLValue{val})
            );
        }

        // Identifier (column reference, possibly table.col)
        if (check(SQLTokenType::IDENT)) {
            std::string name = current().value;
            advance();
            if (check(SQLTokenType::DOT)) {
                advance(); // consume '.'
                if (!check(SQLTokenType::IDENT) && !check(SQLTokenType::STAR)) {
                    auto err = parseError("Expected column name after '.'");
                    return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
                }
                std::string col = current().value;
                advance();
                return Ok<std::shared_ptr<SQLExpr>>(
                    std::make_shared<SQLColumnExpr>(name, col)
                );
            }
            return Ok<std::shared_ptr<SQLExpr>>(
                std::make_shared<SQLColumnExpr>(name)
            );
        }

        auto err = parseError("Unexpected token in expression");
        return Err<std::shared_ptr<SQLExpr>>(err.error().code(), err.error().context());
    }

    /**
     * @brief Parse Literal Value.
     * @return Return value.
     * @throws std::runtime_error if an error occurs.
     * @details Calls: match(), Ok(), check(), current(), advance(), std::stoll(), THEMIS_WARN(), std::stod().
     */
    Result<SQLValue> parseLiteralValue() {
        if (match(SQLTokenType::NUL)) return Ok(SQLValue{std::nullptr_t{}});
        if (match(SQLTokenType::TRUE_KW))  return Ok(SQLValue{true});
        if (match(SQLTokenType::FALSE_KW)) return Ok(SQLValue{false});
        if (check(SQLTokenType::STRING_LIT)) {
            std::string v = current().value; advance();
            return Ok(SQLValue{v});
        }
        if (check(SQLTokenType::INT_LIT)) {
            int64_t v;
            try { v = std::stoll(current().value); } catch (...) {
                THEMIS_WARN("sql_parser::parseLiteralValue: unhandled exception caught");
                throw std::runtime_error("Integer literal '" + current().value + "' is out of range");
            }
            advance();
            return Ok(SQLValue{v});
        }
        if (check(SQLTokenType::FLOAT_LIT)) {
            double v = 0;
            try { v = std::stod(current().value); } catch (...) {
                THEMIS_WARN("sql_parser::parseLiteralValue: unhandled exception caught");
                throw std::runtime_error("Float literal '" + current().value + "' is out of range");
            }
            advance();
            return Ok(SQLValue{v});
        }
        if (check(SQLTokenType::PARAMETER)) {
            std::size_t index = 0;
            const auto conversion = std::from_chars(
                current().value.data(),
                current().value.data() + current().value.size(),
                index);
            if (conversion.ec != std::errc{} ||
                conversion.ptr !=
                    current().value.data() + current().value.size() ||
                index == 0) {
                return Err<SQLValue>(
                    errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                    "Invalid positional parameter $" + current().value);
            }
            advance();
            return Ok(SQLValue{SQLParameter{index}});
        }
        // Allow bare identifiers as string values in some contexts
        if (check(SQLTokenType::IDENT)) {
            std::string v = current().value; advance();
            return Ok(SQLValue{v});
        }
        auto err = parseError("Expected a literal value (string, number, NULL, TRUE, FALSE)");
        return Err<SQLValue>(err.error().code(), err.error().context());
    }

    /**
     * @brief Is Keyword.
     * @param[in] t Input parameter.
     * @return True when the operation succeeds.
     * @details Implements isKeyword without additional internal calls.
     */
    static bool isKeyword(SQLTokenType t) {
        switch (t) {
            case SQLTokenType::SELECT: case SQLTokenType::FROM:   case SQLTokenType::WHERE:
            case SQLTokenType::ORDER:  case SQLTokenType::BY:     case SQLTokenType::ASC:
            case SQLTokenType::DESC:   case SQLTokenType::LIMIT:  case SQLTokenType::OFFSET:
            case SQLTokenType::INSERT: case SQLTokenType::INTO:   case SQLTokenType::VALUES:
            case SQLTokenType::UPDATE: case SQLTokenType::SET:    case SQLTokenType::DELETE:
            case SQLTokenType::CREATE: case SQLTokenType::TABLE:  case SQLTokenType::INDEX:
            case SQLTokenType::JOIN:   case SQLTokenType::INNER:  case SQLTokenType::ON:
            case SQLTokenType::LEFT:   case SQLTokenType::RIGHT:
            case SQLTokenType::FULL:   case SQLTokenType::CROSS:
            case SQLTokenType::OUTER:
            case SQLTokenType::GROUP:  case SQLTokenType::PRIMARY:case SQLTokenType::KEY:
            case SQLTokenType::UNIQUE: case SQLTokenType::FOREIGN:case SQLTokenType::REFERENCES:
            case SQLTokenType::CONSTRAINT: case SQLTokenType::IF: case SQLTokenType::EXISTS:
            case SQLTokenType::AND:    case SQLTokenType::OR:     case SQLTokenType::NOT:
            case SQLTokenType::IN:     case SQLTokenType::LIKE:   case SQLTokenType::IS:
            case SQLTokenType::NUL:    case SQLTokenType::TRUE_KW: case SQLTokenType::FALSE_KW:
            case SQLTokenType::AS:     case SQLTokenType::DISTINCT:
                return true;
            default: return false;
        }
    }
};

} // anonymous namespace


/**
 * @brief Parse.
 * @param[in] sql_query Input parameter.
 * @return Return value.
 * @details Calls: lexer(), tokenize(), impl(), std::move(), parseStatement(), std::string(), what().
 */
Result<SQLASTNode> SQLParser::parse(const std::string& sql_query) {
    try {
        SQLLexer lexer(sql_query);
        auto tokens = lexer.tokenize();
        SQLParserImpl impl(std::move(tokens));
        return impl.parseStatement();
    } catch (const std::exception& e) {
        return Err<SQLASTNode>(errors::ErrorCode::ERR_QUERY_PARSE_FAILED,
                               std::string(e.what()));
    }
}


/**
 * @brief Transpile.
 * @param[in] ast Input parameter.
 * @return Return value.
 * @details Calls: Ok(), transpileSelect(), transpileInsert(), transpileUpdate(), transpileDelete().
 */
Result<std::string> SQLToAQLTranspiler::transpile(const SQLASTNode& ast) {
    switch (ast.statement_type) {
        case SQLStatementType::Select:
            if (!ast.select) {
                return Err<std::string>(errors::ErrorCode::ERR_QUERY_INVALID, "Missing SELECT node");
            }
            return Ok(transpileSelect(*ast.select));

        case SQLStatementType::Insert:
            if (!ast.insert) {
                return Err<std::string>(errors::ErrorCode::ERR_QUERY_INVALID, "Missing INSERT node");
            }
            return Ok(transpileInsert(*ast.insert));

        case SQLStatementType::Update:
            if (!ast.update) {
                return Err<std::string>(errors::ErrorCode::ERR_QUERY_INVALID, "Missing UPDATE node");
            }
            return Ok(transpileUpdate(*ast.update));

        case SQLStatementType::Delete:
            if (!ast.del) {
                return Err<std::string>(errors::ErrorCode::ERR_QUERY_INVALID, "Missing DELETE node");
            }
            return Ok(transpileDelete(*ast.del));

        case SQLStatementType::CreateTable:
        case SQLStatementType::CreateIndex:
            return Err<std::string>(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "DDL AST is executed by a relational schema provider, not AQL transpilation");
    }
    return Err<std::string>(errors::ErrorCode::ERR_QUERY_INVALID, "Unknown SQL statement type");
}

// ============================================================================
// SQLToAQLTranspiler – private helpers
// ============================================================================

// Internal loop variable used for all generated FOR loops
static constexpr const char* kDocVar = "_doc";

/**
 * @brief Value To AQL.
 * @param[in] val Input parameter.
 * @return Return value.
 * @details Calls: sqlValueToAQL().
 */
std::string SQLToAQLTranspiler::valueToAQL(const SQLValue& val) {
    return sqlValueToAQL(val);
}

/**
 * @brief Transpile Select.
 * @param[in] stmt Input parameter.
 * @return Return value.
 * @details Calls: has_value(), toAQL(), empty(), size(), str().
 */
std::string SQLToAQLTranspiler::transpileSelect(const SQLSelectStatement& stmt) {
    std::ostringstream aql = {};
    const std::string var = kDocVar;

    aql << "FOR " << var << " IN " << stmt.table;

    // FILTER clause from WHERE
    if (stmt.where.has_value() && *stmt.where) {
        aql << " FILTER " << (*stmt.where)->toAQL(var);
    }

    // SORT clause
    if (!stmt.order_by.empty()) {
        aql << " SORT ";
        for (size_t i = 0; i <stmt.order_by.size(); ++i) {
            if (i > 0) {
              aql << ", ";
            }
            aql << var << "." << stmt.order_by[i].column;
            aql << (stmt.order_by[i].ascending ? " ASC" : " DESC");
        }
    }

    // LIMIT clause (AQL: LIMIT offset, count  or  LIMIT count)
    if (stmt.limit.has_value()) {
        aql << " LIMIT ";
        if (stmt.offset.has_value() && *stmt.offset > 0) {
            aql << *stmt.offset << ", ";
        }
        aql << *stmt.limit;
    }

    // RETURN clause
    aql << " RETURN ";
    if (stmt.star || stmt.columns.empty()) {
        aql << var;
    } else if (stmt.columns.size() == 1) {
        aql << var << "." << stmt.columns[0];
    } else {
        aql << "{";
        for (size_t i = 0; i <stmt.columns.size(); ++i) {
            if (i > 0) {
              aql << ", ";
            }
            aql << stmt.columns[i] << ": " << var << "." << stmt.columns[i];
        }
        aql << "}";
    }

    return aql.str();
}

/**
 * @brief Transpile Insert.
 * @param[in] stmt Input parameter.
 * @return Return value.
 * @details Calls: size(), valueToAQL(), str().
 */
std::string SQLToAQLTranspiler::transpileInsert(const SQLInsertStatement& stmt) {
    std::ostringstream aql = {};
    aql << "INSERT {";
    for (size_t i = 0; i <stmt.columns.size(); ++i) {
        if (i > 0) {
          aql << ", ";
        }
        aql << stmt.columns[i] << ": " << valueToAQL(stmt.values[i]);
    }
    aql << "} INTO " << stmt.table;
    return aql.str();
}

/**
 * @brief Transpile Update.
 * @param[in] stmt Input parameter.
 * @return Return value.
 * @details Calls: has_value(), toAQL(), size(), valueToAQL(), str().
 */
std::string SQLToAQLTranspiler::transpileUpdate(const SQLUpdateStatement& stmt) {
    std::ostringstream aql = {};
    const std::string var = kDocVar;

    aql << "FOR " << var << " IN " << stmt.table;

    if (stmt.where.has_value() && *stmt.where) {
        aql << " FILTER " << (*stmt.where)->toAQL(var);
    }

    aql << " UPDATE " << var << " WITH {";
    for (size_t i = 0; i <stmt.assignments.size(); ++i) {
        if (i > 0) {
          aql << ", ";
        }
        aql << stmt.assignments[i].column << ": ";
        if (stmt.assignments[i].expression) {
            aql << stmt.assignments[i].expression->toAQL(var);
        } else {
            aql << valueToAQL(stmt.assignments[i].value);
        }
    }
    aql << "} IN " << stmt.table;

    return aql.str();
}

/**
 * @brief Transpile Delete.
 * @param[in] stmt Input parameter.
 * @return Return value.
 * @details Calls: has_value(), toAQL(), str().
 */
std::string SQLToAQLTranspiler::transpileDelete(const SQLDeleteStatement& stmt) {
    std::ostringstream aql = {};
    const std::string var = kDocVar;

    aql << "FOR " << var << " IN " << stmt.table;

    if (stmt.where.has_value() && *stmt.where) {
        aql << " FILTER " << (*stmt.where)->toAQL(var);
    }

    aql << " REMOVE " << var << " IN " << stmt.table;

    return aql.str();
}

}  // namespace query
}  // namespace themis

