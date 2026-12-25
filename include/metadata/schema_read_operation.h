/**
 * @file schema_read_operation.h
 * @brief Canonical authorized read operation for schema metadata.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace themis {

class SchemaManager;

namespace metadata {

class IMetadataSecurityProvider;

/**
 * @brief Trusted transport context propagated into a schema read.
 */
struct SchemaReadContext {
  /** @brief Authenticated principal; must be non-empty at operation entry. */
  std::string principal;
  /** @brief Authenticated tenant; must be non-empty at operation entry. */
  std::string tenant_id;
  /** @brief Opaque credential revision supplied by the transport. */
  std::string credential_revision_handle;
  /** @brief Transport trace/correlation context; never used as authority. */
  std::string trace_context;
  /** @brief Optional publication deadline; the source itself is synchronous. */
  std::optional<std::chrono::steady_clock::time_point> deadline;
  /** @brief Cooperative cancellation token polled before and after source work.
   */
  std::stop_token cancellation{};
};

/**
 * @brief Identifies the read shape requested from the canonical operation.
 */
enum class SchemaReadTarget {
  full_database, ///< Return the complete schema-manager JSON snapshot.
  table          ///< Return one table schema selected by @c collection.
};

/**
 * @brief Typed input for an authorized schema metadata read.
 */
struct SchemaReadRequest {
  /** @brief Trusted identity, deadline and cancellation state. */
  SchemaReadContext context;
  /** @brief Requested schema result shape. */
  SchemaReadTarget target{SchemaReadTarget::full_database};
  /** @brief Exact collection for table reads; empty for full-database reads. */
  std::string collection;
  /** @brief Exact metadata permission resource (`*` for full schema). */
  std::string resource{"*"};
};

/**
 * @brief Classification of an unsuccessful schema read.
 */
enum class SchemaReadErrorCode {
  invalid_request,
  unauthorized,
  forbidden,
  unavailable,
  not_found,
  deadline_exceeded,
  cancelled,
  backend_failure
};

/**
 * @brief Typed error returned without a success payload.
 * @param code Stable machine-readable error category.
 * @param message Human-readable diagnostic without credential material.
 */
struct SchemaReadError {
  /** @brief Stable category used by transport adapters. */
  SchemaReadErrorCode code;
  /** @brief Safe human-readable diagnostic. */
  std::string message;
};

/**
 * @brief Successful result from a canonical schema read.
 *
 * The JSON is a value-owned compatibility representation of the selected
 * schema snapshot. It is not a retained reference to SchemaManager state.
 */
struct SchemaReadResult {
  /** @brief Shape of the returned value. */
  SchemaReadTarget target;
  /** @brief Authorized exact metadata resource. */
  std::string resource;
  /** @brief Value-owned compatibility JSON snapshot. */
  nlohmann::json value;
};

/**
 * @brief Either a successful schema read or one explicit typed error.
 *
 * @invariant Exactly one of @c result and @c error is present.
 */
struct SchemaReadOutcome {
  /** @brief Present only on success. */
  std::optional<SchemaReadResult> result;
  /** @brief Present only on failure. */
  std::optional<SchemaReadError> error;

  /**
   * @brief Construct a successful outcome.
   * @param value Successful schema read result.
   */
  [[nodiscard]] static SchemaReadOutcome success(SchemaReadResult value);

  /**
   * @brief Construct an unsuccessful outcome.
   * @param code Error category.
   * @param message Safe diagnostic text.
   */
  [[nodiscard]] static SchemaReadOutcome failure(SchemaReadErrorCode code,
                                                 std::string message);

  /**
   * @brief Report whether this outcome contains a result.
   * @return true only for a valid success outcome.
   */
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Backend boundary used by the canonical schema read operation.
 *
 * Production ownership is retained by the composition root. Implementations
 * must provide a synchronized, value-owned read result and must not authorize
 * transport identities themselves.
 */
class ISchemaReadSource {
public:
  virtual ~ISchemaReadSource() = default;

  /**
   * @brief Read the requested schema snapshot.
   * @param request Fully validated read request.
   * @return A success-shaped snapshot or a source-specific typed error.
   */
  [[nodiscard]] virtual SchemaReadOutcome
  read(const SchemaReadRequest &request) = 0;
};

/**
 * @brief Metadata-owned canonical authorized schema read operation.
 *
 * The operation verifies the exact `READ_SCHEMA` grant before invoking the
 * source. Missing security/source providers are explicit unavailable outcomes.
 * Deadlines and cancellation are checked at the operation boundary; the
 * synchronous SchemaManager source cannot be interrupted after dispatch.
 */
class SchemaReadOperation {
public:
  /**
   * @brief Construct the canonical operation.
   * @param source Non-owning-observable source retained by shared ownership.
   * @param security Metadata permission provider retained for this operation.
   */
  SchemaReadOperation(
      std::shared_ptr<ISchemaReadSource> source,
      std::shared_ptr<const IMetadataSecurityProvider> security);

  /**
   * @brief Execute one schema read using trusted transport identity.
   * @param request Typed trusted identity, resource and optional stop/deadline.
   * @return Schema data on success or an explicit non-success outcome.
   * @note No provider call is made when identity, cancellation, deadline,
   *       provider availability, or exact permission checks fail.
   */
  [[nodiscard]] SchemaReadOutcome read(const SchemaReadRequest &request) const;

private:
  std::shared_ptr<ISchemaReadSource> source_;
  std::shared_ptr<const IMetadataSecurityProvider> security_;
};

/**
 * @brief Create a schema source backed by the host-owned SchemaManager.
 * @param manager Host-owned manager. Null produces an unavailable source.
 * @return Source adapter borrowing no raw ownership.
 */
[[nodiscard]] std::shared_ptr<ISchemaReadSource>
makeSchemaManagerReadSource(std::shared_ptr<SchemaManager> manager);

/**
 * @brief Create the one canonical schema read operation for a host.
 * @param manager The single host-owned SchemaManager identity.
 * @param security Exact metadata grant provider; null is fail-closed.
 * @return Host-owned canonical operation identity.
 */
[[nodiscard]] std::shared_ptr<SchemaReadOperation> makeSchemaReadOperation(
    std::shared_ptr<SchemaManager> manager,
    std::shared_ptr<const IMetadataSecurityProvider> security);

} // namespace metadata
} // namespace themis
