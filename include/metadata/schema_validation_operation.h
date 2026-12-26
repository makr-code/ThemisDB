/**
 * @file schema_validation_operation.h
 * @brief Canonical authorized document validation against active schema metadata.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "metadata/schema_read_operation.h"

namespace themis::metadata {

class SchemaReadOperation;

/**
 * @brief Typed request for validating one document against an active table schema.
 */
struct SchemaValidationRequest {
  /** @brief Trusted transport identity and optional operation deadline/cancel state. */
  SchemaReadContext context;
  /** @brief Exact collection whose active schema is selected. */
  std::string collection;
  /** @brief JSON document to validate; must be an object. */
  nlohmann::json document;
};

/**
 * @brief One field-level validation error in an otherwise completed validation.
 */
struct SchemaValidationFieldError {
  /** @brief Exact field named by the active schema. */
  std::string field;
  /** @brief Human-readable, credential-free validation diagnostic. */
  std::string message;
};

/**
 * @brief Successful completion of required/nullability and declared-type checks.
 *
 * An invalid document is still a successful operation result: the caller
 * receives `valid=false` and a non-empty error list. Unsupported schema types,
 * missing providers/tables and authorization failures are operation errors.
 */
struct SchemaValidationResult {
  /** @brief Exact validated collection. */
  std::string collection;
  /** @brief True only when every declared constraint check passed. */
  bool valid{false};
  /** @brief Ordered field-level validation errors; empty when valid. */
  std::vector<SchemaValidationFieldError> errors;
  /** @brief Compatibility label for the documented validation envelope. */
  std::string validation_scope{"required_fields"};
};

/**
 * @brief Stable failure categories for schema validation publication.
 */
enum class SchemaValidationErrorCode {
  invalid_request, ///< Invalid collection, document, or trusted context.
  forbidden,       ///< Exact collection READ_SCHEMA permission was denied.
  unavailable,     ///< Canonical schema read provider is unavailable.
  not_found,       ///< Active schema for the collection does not exist.
  unsupported_type, ///< A declared active-schema property type is unsupported.
  deadline_exceeded, ///< The enclosing operation deadline expired.
  cancelled,       ///< The cooperative operation token was cancelled.
  backend_failure  ///< Schema read or interpretation failed unexpectedly.
};

/**
 * @brief Explicit non-success result without a normal validation payload.
 */
struct SchemaValidationError {
  /** @brief Stable machine-readable category. */
  SchemaValidationErrorCode code;
  /** @brief Sanitized diagnostic without credential/provider secrets. */
  std::string message;
};

/**
 * @brief Either one completed schema validation or one explicit typed error.
 * @invariant Exactly one of result and error is present.
 */
struct SchemaValidationOutcome {
  /** @brief Present only for completed validation, including invalid documents. */
  std::optional<SchemaValidationResult> result;
  /** @brief Present only when validation could not be completed. */
  std::optional<SchemaValidationError> error;

  /**
   * @brief Construct a completed validation outcome.
   * @param value Validation result transferred by value.
   */
  [[nodiscard]] static SchemaValidationOutcome
  success(SchemaValidationResult value);

  /**
   * @brief Construct an explicit failure outcome.
   * @param code Stable failure category.
   * @param message Safe human-readable diagnostic.
   */
  [[nodiscard]] static SchemaValidationOutcome
  failure(SchemaValidationErrorCode code, std::string message);

  /**
   * @brief Report whether this outcome contains a completed validation.
   * @return true only for a completed result and no error.
   */
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Metadata-owned canonical operation for active-schema validation.
 *
 * The operation reuses one host-owned `SchemaReadOperation`, so its
 * `SchemaManager` and `IMetadataSecurityProvider` identities are not
 * reconstructed, discovered, or cached. Table retrieval asserts exact
 * `READ_SCHEMA` on the requested collection before the schema source is read.
 */
class SchemaValidationOperation {
public:
  /**
   * @brief Construct the canonical validation operation.
   * @param schema_read Host-owned canonical schema-read operation. Null is an
   *        explicit unavailable provider and fails closed.
   * @note Shared ownership is retained for the operation lifetime.
   */
  explicit SchemaValidationOperation(
      std::shared_ptr<SchemaReadOperation> schema_read);

  /**
   * @brief Validate one object against the exact active table schema.
   * @param request Trusted identity, exact collection and JSON object.
   * @return Completed validation (valid or invalid), or one typed failure.
   * @note No schema source is invoked for invalid identity/input, cancellation
   *       or an expired deadline. Supported declared types are string, integer,
   *       double, boolean, vector, binary and null. Any other declared type is
   *       an explicit unsupported-type error, never an empty successful check.
   */
  [[nodiscard]] SchemaValidationOutcome
  validate(const SchemaValidationRequest &request) const;

private:
  std::shared_ptr<SchemaReadOperation> schema_read_;
};

/**
 * @brief Compose validation over the host-owned canonical schema read.
 * @param schema_read Single host-owned authorized schema-read identity.
 * @return Shared validation operation; null input produces explicit
 *         unavailable outcomes at execution time.
 */
[[nodiscard]] std::shared_ptr<SchemaValidationOperation>
makeSchemaValidationOperation(
    std::shared_ptr<SchemaReadOperation> schema_read);

} // namespace themis::metadata
