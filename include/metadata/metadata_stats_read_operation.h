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

struct MetadataStatsReadContext {
  std::string principal;
  std::string tenant_id;
  std::string credential_revision_handle;
  std::string trace_context;
  std::optional<std::chrono::steady_clock::time_point> deadline;
  std::stop_token cancellation{};
};

struct MetadataStatsReadResult {
  nlohmann::json value;
};

enum class MetadataStatsReadErrorCode {
  invalid_request,
  forbidden,
  unavailable,
  deadline_exceeded,
  cancelled,
  backend_failure
};

struct MetadataStatsReadError {
  MetadataStatsReadErrorCode code;
  std::string message;
};

struct MetadataStatsReadOutcome {
  std::optional<MetadataStatsReadResult> result;
  std::optional<MetadataStatsReadError> error;

  [[nodiscard]] static MetadataStatsReadOutcome
  success(MetadataStatsReadResult value);
  [[nodiscard]] static MetadataStatsReadOutcome
  failure(MetadataStatsReadErrorCode code, std::string message);
  [[nodiscard]] bool succeeded() const noexcept;
};

class IMetadataStatsReadSource {
public:
  virtual ~IMetadataStatsReadSource() = default;
  [[nodiscard]] virtual MetadataStatsReadOutcome
  read(const MetadataStatsReadContext &context) = 0;
};

class MetadataStatsReadOperation {
public:
  MetadataStatsReadOperation(
      std::shared_ptr<IMetadataStatsReadSource> source,
      std::shared_ptr<const IMetadataSecurityProvider> security);

  [[nodiscard]] MetadataStatsReadOutcome
  read(const MetadataStatsReadContext &context) const;

private:
  std::shared_ptr<IMetadataStatsReadSource> source_;
  std::shared_ptr<const IMetadataSecurityProvider> security_;
};

[[nodiscard]] std::shared_ptr<MetadataStatsReadOperation>
makeMetadataStatsReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security);

} // namespace metadata
} // namespace themis
