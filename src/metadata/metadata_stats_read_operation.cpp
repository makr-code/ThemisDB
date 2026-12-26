/**
 * @file metadata_stats_read_operation.cpp
 * @brief Authorized database statistics read owned by metadata.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/metadata_stats_read_operation.h"

#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_manager.h"
#include "storage/rocksdb_wrapper.h"

#include <utility>

namespace themis::metadata {
namespace {

class SchemaManagerStatsReadSource final : public IMetadataStatsReadSource {
public:
  SchemaManagerStatsReadSource(std::shared_ptr<RocksDBWrapper> database,
                               std::shared_ptr<SchemaManager> schema_manager)
      : database_(std::move(database)),
        schema_manager_(std::move(schema_manager)) {}

  [[nodiscard]] MetadataStatsReadOutcome
  read(const MetadataStatsReadContext &) override {
    if (!database_ || !database_->isOpen()) {
      return MetadataStatsReadOutcome::failure(
          MetadataStatsReadErrorCode::unavailable,
          "Database not attached or not open");
    }
    if (!schema_manager_) {
      return MetadataStatsReadOutcome::failure(
          MetadataStatsReadErrorCode::unavailable,
          "Database statistics provider is unavailable");
    }
    try {
      return MetadataStatsReadOutcome::success(
          {schema_manager_->getDatabaseMetadata().toJSON()});
    } catch (const std::exception &exception) {
      return MetadataStatsReadOutcome::failure(
          MetadataStatsReadErrorCode::backend_failure, exception.what());
    }
  }

private:
  std::shared_ptr<RocksDBWrapper> database_;
  std::shared_ptr<SchemaManager> schema_manager_;
};

} // namespace

MetadataStatsReadOutcome
MetadataStatsReadOutcome::success(MetadataStatsReadResult value) {
  return {std::move(value), std::nullopt};
}

MetadataStatsReadOutcome
MetadataStatsReadOutcome::failure(MetadataStatsReadErrorCode code,
                                  std::string message) {
  return {std::nullopt, MetadataStatsReadError{code, std::move(message)}};
}

bool MetadataStatsReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

MetadataStatsReadOperation::MetadataStatsReadOperation(
    std::shared_ptr<IMetadataStatsReadSource> source,
    std::shared_ptr<const IMetadataSecurityProvider> security)
    : source_(std::move(source)), security_(std::move(security)) {}

MetadataStatsReadOutcome MetadataStatsReadOperation::read(
    const MetadataStatsReadContext &context) const {
  if (context.principal.empty() || context.tenant_id.empty()) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::invalid_request,
        "Trusted statistics read context is incomplete");
  }
  if (context.cancellation.stop_requested()) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::cancelled, "Statistics read was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::deadline_exceeded,
        "Statistics read deadline exceeded");
  }
  if (!source_ || !security_) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::unavailable,
        "Statistics read provider is unavailable");
  }
  try {
    security_->assertPermission(context.principal,
                                MetadataOperation::READ_STATISTICS, "*");
  } catch (const MetadataAccessDeniedException &) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::forbidden, "Metadata access denied");
  } catch (const std::exception &) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::backend_failure,
        "Metadata authorization provider failed");
  }

  auto outcome = source_->read(context);
  if (context.cancellation.stop_requested()) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::cancelled, "Statistics read was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return MetadataStatsReadOutcome::failure(
        MetadataStatsReadErrorCode::deadline_exceeded,
        "Statistics read deadline exceeded");
  }
  return outcome;
}

std::shared_ptr<MetadataStatsReadOperation> makeMetadataStatsReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security) {
  return std::make_shared<MetadataStatsReadOperation>(
      std::make_shared<SchemaManagerStatsReadSource>(std::move(database),
                                                     std::move(schema_manager)),
      std::move(security));
}

} // namespace themis::metadata
