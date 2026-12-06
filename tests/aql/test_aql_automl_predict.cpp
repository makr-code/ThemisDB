#include <gtest/gtest.h>

#include "query/aql_parser.h"
#include "query/functions/function_registry.h"
#include "query/let_evaluator.h"

using themis::query::AQLParser;
using themis::query::LetEvaluator;
using themis::query::functions::FunctionContext;
using themis::query::functions::FunctionRegistry;

TEST(AQLAutoMLPredictFunction, RequiresRequestScopedProvider) {
    themis::query::functions::registerBuiltinFunctions();
    const auto& signature =
        FunctionRegistry::instance().getFunction("AUTOML_PREDICT").signature();
    ASSERT_EQ(signature.arguments.size(), 3U);
    EXPECT_EQ(signature.arguments[0].name, "model_id");
    EXPECT_EQ(signature.arguments[1].name, "immutable_version");
    EXPECT_EQ(signature.arguments[2].name, "numeric_features");

    FunctionContext context;
    EXPECT_THROW(
        FunctionRegistry::instance().call(
            "AUTOML_PREDICT", {"risk", "v4", nlohmann::json{{"x", 2.0}}}, context),
        std::runtime_error);
}

TEST(AQLAutoMLPredictEvaluator, ForwardsPinnedIdentityAndNumericFeatures) {
    themis::query::functions::registerBuiltinFunctions();
    AQLParser parser;
    auto expression = parser.parseExpression(
        "AUTOML_PREDICT(\"risk\", \"immutable-v4\", {x: 2.5, count: 3})");
    ASSERT_NE(expression, nullptr);

    LetEvaluator evaluator;
    bool called = false;
    evaluator.setAutoMLPredictor(
        [&called](const std::string& model_id,
                  const std::string& version,
                  const nlohmann::json& features) {
            called = true;
            EXPECT_EQ(model_id, "risk");
            EXPECT_EQ(version, "immutable-v4");
            EXPECT_EQ(features, nlohmann::json({{"x", 2.5}, {"count", 3}}));
            return nlohmann::json("0.75");
        });

    themis::query::LetNode let{"prediction", std::move(expression)};
    ASSERT_TRUE(evaluator.evaluateLet(let, nlohmann::json::object()));
    ASSERT_TRUE(called);
    const auto prediction = evaluator.resolveVariable("prediction");
    ASSERT_TRUE(prediction.has_value());
    EXPECT_EQ(*prediction, "0.75");
}

TEST(AQLAutoMLPredictFunction, RejectsInvalidArgumentShapes) {
    themis::query::functions::registerBuiltinFunctions();
    FunctionContext context;
    context.setAutoMLPredictor(
        [](const std::string&, const std::string&, const nlohmann::json&) {
            return nlohmann::json("prediction");
        });

    EXPECT_THROW(
        FunctionRegistry::instance().call("AUTOML_PREDICT",
            {"risk", "v1", nlohmann::json::array({1, 2})}, context),
        std::runtime_error);
}

TEST(AQLAutoMLPredictParser, DuplicateObjectKeysPreserveOverwrittenAstForInspection) {
    AQLParser parser;
    const auto expr = parser.parseExpression(
        "{x: AUTOML_PREDICT(\"risk\", \"v1\", {x: 2}), x: 3}");
    ASSERT_NE(expr, nullptr);
    const auto ast = expr->toJSON();
    ASSERT_TRUE(ast.at("duplicate_keys").get<bool>());
    ASSERT_EQ(ast.at("duplicate_values").size(), 1U);
    EXPECT_EQ(ast.at("duplicate_values").at(0).at("name"), "AUTOML_PREDICT");
}
