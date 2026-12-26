/**
 * @file index_list_read_operation.h
 * @brief Authorized index-list read owned by the index module.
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
class SecondaryIndexManager;

namespace metadata {
class IMetadataSecurityProvider;
}

namespace index {

struct IndexListReadContext {
  /// @brief Verified non-empty principal.
  std::string principal;
  /// @brief Verified non-empty tenant.
  std::string tenant_id;
  /// @brief Opaque credential revision used by the transport.
  std::string credential_revision_handle;
  /// @brief Correlation/trace context; never authorization authority.
  std::string trace_context;
  /// @brief Optional publication deadline around synchronous source calls.
  std::optional<std::chrono::steady_clock::time_point> deadline;
  /// @brief Cooperative cancellation checked before and after source work.
  std::stop_token cancellation{};
};

/// @brief Value-owned MCP-compatible index list.
struct IndexListReadResult {
  /// @brief Array containing table, column, type and index statistics.
  nlohmann::json indexes;
};

/// @brief Stable index-list failure categories.
enum class IndexListReadErrorCode {
  invalid_request,
  forbidden,
  unavailable,
  deadline_exceeded,
  cancelled,
  backend_failure
};

/// @brief Explicit non-success index-list result.
struct IndexListReadError {
  /// @brief Stable category.
  IndexListReadErrorCode code;
  /// @brief Sanitized diagnostic.
  std::string message;
};

/// @brief One result or one typed error, never both.
struct IndexListReadOutcome {
  /// @brief Present only on success.
  std::optional<IndexListReadResult> result;
  /// @brief Present only on failure.
  std::optional<IndexListReadError> error;

  /// @brief Construct a success outcome.
  [[nodiscard]] static IndexListReadOutcome success(IndexListReadResult value);
  /// @brief Construct an error outcome.
  [[nodiscard]] static IndexListReadOutcome failure(IndexListReadErrorCode code,
                                                    std::string message);
  /// @brief Return true only for a valid result.
  [[nodiscard]] bool succeeded() const noexcept;
};

/**
 * @brief Synchronous source boundary for canonical index-list reads.
 * @note Implementations must not authenticate callers and must own no global
 *       provider discovery.
 */
class IndexListReadSource {
public:
  virtual ~IndexListReadSource() = default;
  /**
   * @brief Read index statistics through the host-owned managers.
   * @param context Trusted, validated operation context.
   * @return Value-owned index array or an explicit source failure.
   */
  [[nodiscard]] virtual IndexListReadOutcome
  read(const IndexListReadContext &context) = 0;
};

/// @brief Authorizes and publishes one canonical index-list read.
class IndexListReadOperation {
public:
  /**
   * @brief Construct the canonical operation.
   * @param source Shared host-owned source.
   * @param security Exact READ_SCHEMA provider; null fails closed.
   */
  IndexListReadOperation(
      std::shared_ptr<IndexListReadSource> source,
      std::shared_ptr<const metadata::IMetadataSecurityProvider> security);

  /**
   * @brief Execute one list operation.
   * @param context Verified identity and optional stop/deadline.
   * @return Explicit success or unavailable/forbidden/cancelled/error outcome.
   * @note A denied or incomplete request does not invoke the source.
   */
  [[nodiscard]] IndexListReadOutcome
  read(const IndexListReadContext &context) const;

private:
  std::shared_ptr<IndexListReadSource> source_;
  std::shared_ptr<const metadata::IMetadataSecurityProvider> security_;
};

/**
 * @brief Compose the canonical index-list operation from host-owned providers.
 * @param database Shared database identity.
 * @param schema_manager Shared canonical schema manager.
 * @param secondary_index_manager Shared canonical secondary-index manager.
 * @param security Exact metadata security provider.
 * @return Host-owned operation retaining provider identity.
 */
[[nodiscard]] std::shared_ptr<IndexListReadOperation>
makeIndexListReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<SecondaryIndexManager> secondary_index_manager,
    std::shared_ptr<const metadata::IMetadataSecurityProvider> security);

} // namespace index
} // namespace themis
