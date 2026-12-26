/**
 * @file query_operation_input.h
 * @brief Shared strict language preparation for canonical MCP query operations.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

namespace themis::query::detail {

/// @brief Stable preparation failure categories shared by query operations.
enum class QueryOperationInputErrorCode {
  invalid_language,
  invalid_query,
  read_only_violation,
  bounded_execution_unsupported
};

/// @brief Canonical normalized query and exact explicit collection set.
struct QueryOperationInput {
  std::string query;
  std::string language;
  std::string effective_aql;
  std::optional<std::string> transpiled_aql;
  std::set<std::string> collections;
};

/// @brief Exact prepared query data or one typed preparation failure.
struct QueryOperationInputOutcome {
  std::optional<QueryOperationInput> value;
  std::optional<QueryOperationInputErrorCode> error_code;
  std::string error_message;

  /// @return True only for a valid prepared query.
  [[nodiscard]] bool succeeded() const noexcept {
    return value.has_value() && !error_code.has_value();
  }
};

/**
 * @brief Apply the canonical MCP AQL/SQL/Cypher preparation contract.
 * @param arguments Validated object containing a non-empty string `query`.
 * @param require_bounded_execution_shape True to reject traversal and
 *        disjunctive/vector/content-geo shapes before read execution.
 * @return Normalized input and every explicit collection, or a typed failure.
 * @note This helper performs parsing, safety validation and transpilation only.
 *       It never executes or plans a query and has no provider lookup.
 */
[[nodiscard]] QueryOperationInputOutcome
prepareQueryOperationInput(const nlohmann::json &arguments,
                           bool require_bounded_execution_shape);

} // namespace themis::query::detail
