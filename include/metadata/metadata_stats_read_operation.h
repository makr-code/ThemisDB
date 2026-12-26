/**
 * @file metadata_stats_read_operation.h
 * @brief Authorized database statistics read owned by metadata.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

#include <nlohmann/json.hpp>

namespace themis {

class RocksDBWrapper;
class SchemaManager;

namespace metadata {

class IMetadataSecurityProvider;

/**
 * @brief Trusted transport context for one database statistics read.
 * @note Principal and tenant must originate from verified transport state.
 *       Client-supplied JSON must never populate these fields.
 */
struct MetadataStatsReadContext {
  /** @brief Verified non-empty principal. */
  std::string principal;
  /** @brief Verified non-empty tenant owning the configured database. */
  std::string tenant_id;
  /** @brief Opaque credential revision used for transport revalidation. */
  std::string credential_revision_handle;
  /** @brief Correlation/trace context; never an authorization source. */
  std::string trace_context;
  /** @brief Optional publication deadline; the provider call itself is
   * synchronous. */
  std::optional<std::chrono::steady_clock::time_point> deadline;
  /** @brief Cooperative cancellation token checked before and after source
   * work. */
  std::stop_token cancellation{};
};

/// @brief Value-owned statistics response from the canonical provider.
struct MetadataStatsReadResult {
  /// @brief SchemaManager database metadata JSON.
  nlohmann::json value;
};

/// @brief Stable failure categories for statistics publication.
enum class MetadataStatsReadErrorCode {
  invalid_request,
  forbidden,
  unavailable,
  deadline_exceeded,
  cancelled,
  backend_failure
};

/// @brief Explicit non-success result; no successful value is included.
struct MetadataStatsReadError {
  /// @brief Stable machine-readable category.
  MetadataStatsReadErrorCode code;
  /// @brief Sanitized diagnostic without credential/provider secrets.
  std::string message;
};

/**
 * @brief One successful statistics value or one explicit typed error.
 * @invariant Exactly one of result and error is present.
 */
struct MetadataStatsReadOutcome {
  /// @brief Present only on success.
  std::optional<MetadataStatsReadResult> result;
  /// @brief Present only on failure.
  std::optional<MetadataStatsReadError> error;

  /// @brief Construct a successful outcome by transferring the result.
  [[nodiscard]] static MetadataStatsReadOutcome
  success(MetadataStatsReadResult value);
  /// @brief Construct an unsuccessful outcome with a safe diagnostic.
  [[nodiscard]] static MetadataStatsReadOutcome
  failure(MetadataStatsReadErrorCode code, std::string message);
  /// @brief Return true only when the outcome contains a result and no error.
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Host-owned source boundary for canonical statistics reads.
 * @note Implementations are responsible for synchronized value-owned reads
 *       and must not authenticate transport identities.
 */
class IMetadataStatsReadSource {
public:
  virtual ~IMetadataStatsReadSource() = default;
  /**
   * @brief Read one validated statistics snapshot.
   * @param context Trusted, already-validated operation context.
   * @return Statistics result or an explicit unavailable/backend error.
   * @note The source is synchronous and may not be preemptible.
   */
  [[nodiscard]] virtual MetadataStatsReadOutcome
  read(const MetadataStatsReadContext &context) = 0;
};

/**
 * @brief Authorizes and publishes one metadata statistics read.
 * @note The composition root owns the source/security lifetime. Cancellation
 *       and deadline checks are publication fences around synchronous work.
 */
class MetadataStatsReadOperation {
public:
  /**
   * @brief Construct the canonical operation.
   * @param source Host-owned database/schema source; retained by shared
   * ownership.
   * @param security Exact READ_STATISTICS provider; null fails closed.
   */
  MetadataStatsReadOperation(
      std::shared_ptr<IMetadataStatsReadSource> source,
      std::shared_ptr<const IMetadataSecurityProvider> security);

  /**
   * @brief Execute a trusted statistics read.
   * @param context Verified identity plus optional deadline/cancellation.
   * @return Explicit success or unavailable/forbidden/cancelled/error outcome.
   * @note Denied or incomplete contexts do not invoke the source.
   */
  [[nodiscard]] MetadataStatsReadOutcome
  read(const MetadataStatsReadContext &context) const;

private:
  std::shared_ptr<IMetadataStatsReadSource> source_;
  std::shared_ptr<const IMetadataSecurityProvider> security_;
};

/**
 * @brief Compose the single host-owned statistics operation.
 * @param database Host database used only for explicit open-state checks.
 * @param schema_manager Shared canonical SchemaManager identity.
 * @param security Exact metadata security provider.
 * @return Retained canonical operation; source/provider lifetime is shared.
 */
[[nodiscard]] std::shared_ptr<MetadataStatsReadOperation>
makeMetadataStatsReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security);

} // namespace metadata
} // namespace themis
