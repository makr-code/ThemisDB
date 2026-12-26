/**
 * @file schema_diff_read_operation.h
 * @brief Canonical authorized read operation for persisted schema-version diffs.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "metadata/schema_read_operation.h"

namespace themis {

class AuthMiddleware;
class SchemaVersionManager;

namespace metadata {

class IMetadataSecurityProvider;

/**
 * @brief Trusted request for one collection's persisted schema-version diff.
 */
struct SchemaDiffReadRequest {
  /** @brief Authenticated MCP identity, cancellation and publication deadline. */
  SchemaReadContext context;
  /** @brief Exact collection resource authorized with READ_SCHEMA. */
  std::string collection;
  /** @brief Optional positive decimal base version; omitted means current. */
  std::optional<std::string> version_a;
  /** @brief Optional positive decimal target version; omitted means current. */
  std::optional<std::string> version_b;
};

/** @brief Stable explicit failure categories for schema-diff publication. */
enum class SchemaDiffReadErrorCode {
  invalid_input,
  forbidden,
  unavailable,
  no_history,
  version_not_found,
  stale_credential,
  cancelled,
  deadline_exceeded,
  backend_failure
};

/** @brief Explicit schema-diff failure with a sanitized client diagnostic. */
struct SchemaDiffReadError {
  SchemaDiffReadErrorCode code; ///< Stable machine-readable category.
  std::string message; ///< Credential-free diagnostic for transport mapping.
};

/** @brief Successful value-owned output from the real version manager. */
struct SchemaDiffReadResult {
  nlohmann::json value; ///< Manager diff plus collection and diff_available.
  std::uint64_t version_a; ///< Resolved base version.
  std::uint64_t version_b; ///< Resolved target version.
};

/** @brief Exactly one successful diff result or one typed error. */
struct SchemaDiffReadOutcome {
  std::optional<SchemaDiffReadResult> result; ///< Present only on success.
  std::optional<SchemaDiffReadError> error; ///< Present only on failure.

  /**
   * @brief Construct a completed schema-version diff.
   * @param value Resolved, value-owned manager diff.
   * @return Outcome containing only the result.
   */
  [[nodiscard]] static SchemaDiffReadOutcome success(SchemaDiffReadResult value);

  /**
   * @brief Construct an explicit failed diff.
   * @param code Stable failure category.
   * @param message Sanitized diagnostic.
   * @return Outcome containing only the error.
   */
  [[nodiscard]] static SchemaDiffReadOutcome
  failure(SchemaDiffReadErrorCode code, std::string message);

  /**
   * @brief Report whether the operation completed successfully.
   * @return true exactly when one result and no error are present.
   */
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Metadata-owned canonical read of one persisted schema-version diff.
 *
 * The operation retains the exact host-owned `SchemaVersionManager`, metadata
 * security provider and credential provider. It asserts exact `READ_SCHEMA`
 * permission for `collection` before any version-history or snapshot call, then
 * acquires and retains an MCP administrative credential fence through the
 * synchronous manager calls. Missing versions resolve to the persisted current
 * version. Equal resolved versions are a normal empty manager diff.
 */
class SchemaDiffReadOperation {
public:
  /**
   * @brief Construct a canonical schema-diff operation.
   * @param version_manager Exact host-owned version manager. Null is an
   *        explicit unavailable provider, never an alternate version store.
   * @param security Exact host metadata authorization provider. Null fails
   *        closed before manager access.
   * @param auth Exact host credential-currentness provider. Null fails closed.
   * @note Shared dependencies remain host-owned and are retained by the
   *       operation. The manager is internally synchronized for HTTP/MCP use.
   */
  SchemaDiffReadOperation(
      std::shared_ptr<SchemaVersionManager> version_manager,
      std::shared_ptr<const IMetadataSecurityProvider> security,
      std::shared_ptr<AuthMiddleware> auth);

  /**
   * @brief Resolve and publish one authorized persisted schema diff.
   * @param request Trusted identity, exact collection and optional positive
   *        decimal version strings.
   * @return The real manager diff on success, or one typed input, permission,
   *         provider, history, version, stale, cancellation, deadline or
   *         backend failure.
   * @note No manager call occurs before exact READ_SCHEMA authorization and a
   *       current administrative credential fence. Deadline and cancellation
   *       are cooperative around synchronous manager calls and cannot interrupt
   *       an already-running RocksDB operation.
   */
  [[nodiscard]] SchemaDiffReadOutcome
  read(const SchemaDiffReadRequest &request) const;

private:
  std::shared_ptr<SchemaVersionManager> version_manager_;
  std::shared_ptr<const IMetadataSecurityProvider> security_;
  std::shared_ptr<AuthMiddleware> auth_;
};

/**
 * @brief Compose schema diff over the exact host providers.
 * @param version_manager Shared host-owned version manager.
 * @param security Shared host metadata authorization provider.
 * @param auth Shared host credential-currentness provider.
 * @return Canonical operation retaining all supplied identities.
 */
[[nodiscard]] std::shared_ptr<SchemaDiffReadOperation>
makeSchemaDiffReadOperation(
    std::shared_ptr<SchemaVersionManager> version_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security,
    std::shared_ptr<AuthMiddleware> auth);

} // namespace metadata
} // namespace themis
