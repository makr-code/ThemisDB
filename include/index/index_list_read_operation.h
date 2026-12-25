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
  std::string principal;
  std::string tenant_id;
  std::string credential_revision_handle;
  std::string trace_context;
  std::optional<std::chrono::steady_clock::time_point> deadline;
  std::stop_token cancellation{};
};

struct IndexListReadResult {
  nlohmann::json indexes;
};

enum class IndexListReadErrorCode {
  invalid_request,
  forbidden,
  unavailable,
  deadline_exceeded,
  cancelled,
  backend_failure
};

struct IndexListReadError {
  IndexListReadErrorCode code;
  std::string message;
};

struct IndexListReadOutcome {
  std::optional<IndexListReadResult> result;
  std::optional<IndexListReadError> error;

  [[nodiscard]] static IndexListReadOutcome
  success(IndexListReadResult value);
  [[nodiscard]] static IndexListReadOutcome
  failure(IndexListReadErrorCode code, std::string message);
  [[nodiscard]] bool succeeded() const noexcept;
};

class IndexListReadSource {
public:
  virtual ~IndexListReadSource() = default;
  [[nodiscard]] virtual IndexListReadOutcome
  read(const IndexListReadContext &context) = 0;
};

class IndexListReadOperation {
public:
  IndexListReadOperation(
      std::shared_ptr<IndexListReadSource> source,
      std::shared_ptr<const metadata::IMetadataSecurityProvider> security);

  [[nodiscard]] IndexListReadOutcome
  read(const IndexListReadContext &context) const;

private:
  std::shared_ptr<IndexListReadSource> source_;
  std::shared_ptr<const metadata::IMetadataSecurityProvider> security_;
};

[[nodiscard]] std::shared_ptr<IndexListReadOperation>
makeIndexListReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<SecondaryIndexManager> secondary_index_manager,
    std::shared_ptr<const metadata::IMetadataSecurityProvider> security);

} // namespace index
} // namespace themis
