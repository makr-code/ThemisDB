/**
 * @file let_evaluator.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <unordered_map>
#include <memory>
#include <optional>
#include <functional>
#include <utility>
#include <nlohmann/json.hpp>
#include "query/aql_parser.h"

namespace themis {
    class SecondaryIndexManager;
    class ProcessMining;
}

namespace themis {
namespace query {

class LetEvaluator {
public:
    LetEvaluator() = default;
    /**
     * @brief Callback used to predict with a request-authorized immutable model version.
     * @param model_id Opaque artifact ID.
     * @param immutable_version Exact immutable version; aliases are not resolved.
     * @param numeric_features Finite numeric features to evaluate.
     * @return The prediction as JSON.
     */
    using AutoMLPredictor = std::function<nlohmann::json(
        const std::string& model_id,
        const std::string& immutable_version,
        const nlohmann::json& numeric_features)>;

    /**
     * @brief Set Secondary Index Manager.
     * @param[in,out] mgr Input/output parameter.
     * @details Implements setSecondaryIndexManager without additional internal calls.
     */
    void setSecondaryIndexManager(themis::SecondaryIndexManager* mgr) {
        secondary_idx_mgr_ = mgr;
    }

    /**
     * @brief Provide the process-mining engine used by Process Mining AQL functions.
     * @param engine Borrowed engine pointer; it must outlive evaluations using this evaluator.
     *        A null pointer leaves engine-dependent functions unavailable.
     */
    void setProcessMining(themis::ProcessMining* engine) noexcept {
        process_mining_ = engine;
    }

    using CollectionAccessChecker = std::function<bool(const std::string&)>;

    /**
     * @brief Configure collection authorization for functions evaluated by this instance.
     * @param checker Callback that returns true only when the requested collection is readable.
     *        An empty callback means no additional collection check is installed.
     */
    void setCollectionAccessChecker(CollectionAccessChecker checker) {
        collection_access_checker_ = std::move(checker);
    }

    /**
     * @brief Configure model inference for the lifetime of this evaluator.
     * @param predictor Authorized request-scoped callback; empty disables inference.
     * @note The evaluator does not resolve artifact identity or perform authorization.
     */
    void setAutoMLPredictor(AutoMLPredictor predictor) {
        automl_predictor_ = std::move(predictor);
    }

    /**
     * @brief Evaluate Let.
     * @param[in] node Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return True when the operation succeeds.
     */
    bool evaluateLet(const LetNode& node, const nlohmann::json& currentDoc);

    /**
     * @brief Resolve Variable.
     * @param[in] varName Input parameter.
     * @return Return value.
     */
    std::optional<nlohmann::json> resolveVariable(const std::string& varName) const;

    /**
     * @brief Has Variable.
     * @param[in] varName Input parameter.
     * @return True when the operation succeeds.
     */
    bool hasVariable(const std::string& varName) const;

    /**
     * @brief Clear.
     */
    void clear();

    /**
     * @brief Evaluate Expression.
     * @param[in] expr Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return Return value.
     */
    nlohmann::json evaluateExpression(
        const std::shared_ptr<Expression>& expr,
        const nlohmann::json& currentDoc
    ) const;

    const std::unordered_map<std::string, nlohmann::json>& getBindings() const {
        return bindings_;
    }

private:
    // Variable bindings: Variable Name → JSON Value
    std::unordered_map<std::string, nlohmann::json> bindings_;

    // Optional secondary index manager for FULLTEXT/PHRASE/FUZZY AQL functions
    themis::SecondaryIndexManager* secondary_idx_mgr_ = nullptr;
    themis::ProcessMining* process_mining_ = nullptr;
    CollectionAccessChecker collection_access_checker_;
    AutoMLPredictor automl_predictor_;

    /**
     * @brief Helper: Evaluiert Field Access (z.
     * @param[in] fieldAccess Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return Return value.
     * @details B. doc.age, doc.address.city)
     */
    nlohmann::json evaluateFieldAccess(
        const FieldAccessExpr* fieldAccess,
        const nlohmann::json& currentDoc
    ) const;

    /**
     * @brief Helper: Evaluiert Binary Operations (+, -, *, /, %, ==, !
     * @param[in] binOp Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return Return value.
     * @details =, <, >, etc.)
     */
    nlohmann::json evaluateBinaryOp(
        const BinaryOpExpr* binOp,
        const nlohmann::json& currentDoc
    ) const;

    /**
     * @brief Helper: Evaluiert Unary Operations (-, NOT)
     * @param[in] unaryOp Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return Return value.
     */
    nlohmann::json evaluateUnaryOp(
        const UnaryOpExpr* unaryOp,
        const nlohmann::json& currentDoc
    ) const;

    /**
     * @brief Helper: Evaluiert Function Calls (LENGTH, CONCAT, SUBSTRING, etc.
     * @param[in] funcCall Input parameter.
     * @param[in] currentDoc Input parameter.
     * @return Return value.
     * @details )
     */
    nlohmann::json evaluateFunctionCall(
        const FunctionCallExpr* funcCall,
        const nlohmann::json& currentDoc
    ) const;

    /**
     * @brief Helper: Evaluiert Array/Object Literal
     * @param[in] lit Input parameter.
     * @return Return value.
     */
    nlohmann::json evaluateLiteral(const LiteralExpr* lit) const;

    /**
     * @brief Helper: Holt Wert aus nested JSON object (z.
     * @param[in] obj Input parameter.
     * @param[in] path Input parameter.
     * @return Return value.
     * @details B. ["address", "city"])
     */
    nlohmann::json getNestedValue(
        const nlohmann::json& obj,
        const std::vector<std::string>& path
    ) const;

    /**
     * @brief Helper: Arithmetische Operation auf zwei JSON-Werten
     * @param[in] op Input parameter.
     * @param[in] left Input parameter.
     * @param[in] right Input parameter.
     * @return Return value.
     */
    nlohmann::json applyArithmeticOp(
        const std::string& op,
        const nlohmann::json& left,
        const nlohmann::json& right
    ) const;

    /**
     * @brief Helper: Vergleichsoperation auf zwei JSON-Werten
     * @param[in] op Input parameter.
     * @param[in] left Input parameter.
     * @param[in] right Input parameter.
     * @return Return value.
     */
    nlohmann::json applyComparisonOp(
        const std::string& op,
        const nlohmann::json& left,
        const nlohmann::json& right
    ) const;

    /**
     * @brief Helper: Logische Operation (AND, OR)
     * @param[in] op Input parameter.
     * @param[in] left Input parameter.
     * @param[in] right Input parameter.
     * @return Return value.
     */
    nlohmann::json applyLogicalOp(
        const std::string& op,
        const nlohmann::json& left,
        const nlohmann::json& right
    ) const;

    /**
     * @brief Helper: Konvertiert JSON zu bool für Conditions
     * @param[in] value Input parameter.
     * @return True when the operation succeeds.
     */
    bool toBool(const nlohmann::json& value) const;

    /**
     * @brief Helper: Konvertiert JSON zu number für Arithmetik
     * @param[in] value Input parameter.
     * @return Return value.
     */
    double toNumber(const nlohmann::json& value) const;
};

} // namespace query
} // namespace themis
