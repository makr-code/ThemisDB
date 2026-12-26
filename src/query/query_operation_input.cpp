/**
 * @file query_operation_input.cpp
 * @brief Shared strict language preparation for canonical MCP query operations.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "query_operation_input.h"

#include "query/aql_parser.h"
#include "query/aql_safety_validator.h"
#include "query/aql_translator.h"
#include "query/cypher_parser.h"
#include "query/sql_parser.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

namespace themis::query::detail {
namespace {

[[nodiscard]] std::string trimLower(std::string value) {
  const auto is_space = [](unsigned char ch) {
    return std::isspace(ch) != 0;
  };
  const auto first = std::find_if_not(value.begin(), value.end(), is_space);
  const auto last =
      std::find_if_not(value.rbegin(), value.rend(), is_space).base();
  if (first >= last) {
    return {};
  }
  value.assign(first, last);
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  return value;
}

[[nodiscard]] std::string upper(std::string_view value) {
  std::string result(value);
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::toupper(ch));
                 });
  return result;
}

[[nodiscard]] std::string normalizedLanguage(std::string language,
                                             const std::string &query) {
  language = trimLower(std::move(language));
  if (language != "auto") {
    return language;
  }
  const auto upper_query = upper(query);
  if (upper_query.find("FOR ") != std::string::npos &&
      upper_query.find("RETURN") != std::string::npos) {
    return "aql";
  }
  if (upper_query.find("SELECT") != std::string::npos) {
    return "sql";
  }
  if (upper_query.find("MATCH") != std::string::npos) {
    return "cypher";
  }
  return "aql";
}

void collectCollections(const nlohmann::json &value,
                        std::set<std::string> &collections) {
  if (value.is_object()) {
    if (value.contains("type") && value["type"].is_string() &&
        value["type"] == "for") {
      if (value.contains("collection") && value["collection"].is_string()) {
        const auto collection = value["collection"].get<std::string>();
        if (!collection.empty()) {
          collections.insert(collection);
        }
      }
    }
    for (const auto &child : value) {
      collectCollections(child, collections);
    }
    return;
  }
  if (value.is_array()) {
    for (const auto &child : value) {
      collectCollections(child, collections);
    }
  }
}

[[nodiscard]] QueryOperationInputOutcome
failure(QueryOperationInputErrorCode code, std::string message) {
  return {std::nullopt, code, std::move(message)};
}

} // namespace

QueryOperationInputOutcome
prepareQueryOperationInput(const nlohmann::json &arguments,
                           bool require_bounded_execution_shape) {
  const auto &raw_query =
      arguments["query"].get_ref<const std::string &>();
  const auto requested_language =
      arguments.contains("language") && arguments["language"].is_string()
          ? arguments["language"].get<std::string>()
          : std::string{"aql"};
  const auto language = normalizedLanguage(requested_language, raw_query);
  if (language != "aql" && language != "sql" && language != "cypher") {
    return failure(
        QueryOperationInputErrorCode::invalid_language,
        "Unsupported query language: " + language);
  }
  if (arguments.contains("language") &&
      !arguments["language"].is_string()) {
    return failure(
        QueryOperationInputErrorCode::invalid_language,
        "Query language must be a string");
  }

  std::string effective_aql = raw_query;
  if (language == "sql") {
    SQLParser parser;
    const auto parsed = parser.parse(raw_query);
    if (!parsed) {
      return failure(
          QueryOperationInputErrorCode::invalid_query,
          "SQL query cannot be parsed: " + parsed.error().message());
    }
    SQLToAQLTranspiler transpiler;
    const auto transpiled = transpiler.transpile(*parsed);
    if (!transpiled) {
      return failure(
          QueryOperationInputErrorCode::invalid_query,
          "SQL query cannot be translated to AQL: " +
              transpiled.error().message());
    }
    effective_aql = *transpiled;
  } else if (language == "cypher") {
    CypherParser parser;
    const auto parsed = parser.parse(raw_query);
    if (!parsed) {
      return failure(
          QueryOperationInputErrorCode::invalid_query,
          "Cypher query cannot be parsed: " + parsed.error().message());
    }
    CypherToAQLTranspiler transpiler;
    const auto transpiled = transpiler.transpile(*parsed);
    if (!transpiled) {
      return failure(
          QueryOperationInputErrorCode::invalid_query,
          "Cypher query cannot be translated to AQL: " +
              transpiled.error().message());
    }
    effective_aql = *transpiled;
  }

  const AqlSafetyValidator validator;
  if (const auto violation = validator.validate(effective_aql)) {
    return failure(QueryOperationInputErrorCode::read_only_violation,
                   violation->message);
  }

  AQLParser parser;
  const auto parsed_aql = parser.parse(effective_aql);
  if (!parsed_aql || !*parsed_aql) {
    return failure(
        QueryOperationInputErrorCode::invalid_query,
        parsed_aql ? "AQL query cannot be parsed"
                   : "AQL query cannot be parsed: " +
                         parsed_aql.error().message());
  }
  const auto translation = AQLTranslator::translate(*parsed_aql);
  if (!translation.success) {
    return failure(
        QueryOperationInputErrorCode::invalid_query,
        "AQL query cannot be translated: " + translation.error_message);
  }
  if (require_bounded_execution_shape &&
      (translation.traversal || translation.vector_geo ||
       translation.content_geo || translation.disjunctive)) {
    return failure(
        QueryOperationInputErrorCode::bounded_execution_unsupported,
        "The requested AQL execution shape does not expose complete "
        "cooperative cancellation and bounded-work behavior");
  }

  std::set<std::string> collections;
  collectCollections((*parsed_aql)->toJSON(), collections);
  if (collections.empty()) {
    return failure(
        QueryOperationInputErrorCode::invalid_query,
        "Query must address at least one explicit collection");
  }

  return {
      QueryOperationInput{
          raw_query, language, effective_aql,
          language == "aql"
              ? std::optional<std::string>{}
              : std::optional<std::string>{effective_aql},
          std::move(collections)},
      std::nullopt,
      {}};
}

} // namespace themis::query::detail
