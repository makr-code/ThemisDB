/**
 * @file index_list_read_operation.cpp
 * @brief Authorized index-list read owned by the index module.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/index_list_read_operation.h"

#include "index/secondary_index.h"
#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_manager.h"
#include "storage/rocksdb_wrapper.h"

#include <utility>

namespace themis::index {
namespace {

class HostIndexListReadSource final : public IndexListReadSource {
public:
  HostIndexListReadSource(
      std::shared_ptr<RocksDBWrapper> database,
      std::shared_ptr<SchemaManager> schema_manager,
      std::shared_ptr<SecondaryIndexManager> secondary_index_manager)
      : database_(std::move(database)),
        schema_manager_(std::move(schema_manager)),
        secondary_index_manager_(std::move(secondary_index_manager)) {}

  [[nodiscard]] IndexListReadOutcome
  read(const IndexListReadContext &) override {
    if (!database_ || !database_->isOpen()) {
      return IndexListReadOutcome::failure(IndexListReadErrorCode::unavailable,
                                           "Database not attached or not open");
    }
    if (!schema_manager_ || !secondary_index_manager_) {
      return IndexListReadOutcome::failure(IndexListReadErrorCode::unavailable,
                                           "Index manager not initialized");
    }
    try {
      nlohmann::json indexes = nlohmann::json::array();
      for (const auto &table : schema_manager_->getAllTables()) {
        for (const auto &stat :
             secondary_index_manager_->getAllIndexStats(table.name)) {
          indexes.push_back(
              {{"table", stat.table},
               {"column", stat.column},
               {"type", stat.type},
               {"unique", stat.unique},
               {"estimated_size_bytes", stat.estimated_size_bytes},
               {"entry_count", stat.entry_count},
               {"additional_info", stat.additional_info}});
        }
      }
      return IndexListReadOutcome::success({std::move(indexes)});
    } catch (const std::exception &exception) {
      return IndexListReadOutcome::failure(
          IndexListReadErrorCode::backend_failure, exception.what());
    }
  }

private:
  std::shared_ptr<RocksDBWrapper> database_;
  std::shared_ptr<SchemaManager> schema_manager_;
  std::shared_ptr<SecondaryIndexManager> secondary_index_manager_;
};

} // namespace

IndexListReadOutcome IndexListReadOutcome::success(IndexListReadResult value) {
  return {std::move(value), std::nullopt};
}

IndexListReadOutcome IndexListReadOutcome::failure(IndexListReadErrorCode code,
                                                   std::string message) {
  return {std::nullopt, IndexListReadError{code, std::move(message)}};
}

bool IndexListReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

IndexListReadOperation::IndexListReadOperation(
    std::shared_ptr<IndexListReadSource> source,
    std::shared_ptr<const metadata::IMetadataSecurityProvider> security)
    : source_(std::move(source)), security_(std::move(security)) {}

IndexListReadOutcome
IndexListReadOperation::read(const IndexListReadContext &context) const {
  if (context.principal.empty() || context.tenant_id.empty()) {
    return IndexListReadOutcome::failure(
        IndexListReadErrorCode::invalid_request,
        "Trusted index read context is incomplete");
  }
  if (context.cancellation.stop_requested()) {
    return IndexListReadOutcome::failure(IndexListReadErrorCode::cancelled,
                                         "Index read was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return IndexListReadOutcome::failure(
        IndexListReadErrorCode::deadline_exceeded,
        "Index read deadline exceeded");
  }
  if (!source_ || !security_) {
    return IndexListReadOutcome::failure(IndexListReadErrorCode::unavailable,
                                         "Index read provider is unavailable");
  }
  try {
    security_->assertPermission(context.principal,
                                metadata::MetadataOperation::READ_SCHEMA, "*");
  } catch (const metadata::MetadataAccessDeniedException &) {
    return IndexListReadOutcome::failure(IndexListReadErrorCode::forbidden,
                                         "Metadata access denied");
  } catch (const std::exception &) {
    return IndexListReadOutcome::failure(
        IndexListReadErrorCode::backend_failure,
        "Metadata authorization provider failed");
  }

  auto outcome = source_->read(context);
  if (context.cancellation.stop_requested()) {
    return IndexListReadOutcome::failure(IndexListReadErrorCode::cancelled,
                                         "Index read was cancelled");
  }
  if (context.deadline &&
      std::chrono::steady_clock::now() >= *context.deadline) {
    return IndexListReadOutcome::failure(
        IndexListReadErrorCode::deadline_exceeded,
        "Index read deadline exceeded");
  }
  return outcome;
}

std::shared_ptr<IndexListReadOperation> makeIndexListReadOperation(
    std::shared_ptr<RocksDBWrapper> database,
    std::shared_ptr<SchemaManager> schema_manager,
    std::shared_ptr<SecondaryIndexManager> secondary_index_manager,
    std::shared_ptr<const metadata::IMetadataSecurityProvider> security) {
  return std::make_shared<IndexListReadOperation>(
      std::make_shared<HostIndexListReadSource>(
          std::move(database), std::move(schema_manager),
          std::move(secondary_index_manager)),
      std::move(security));
}

} // namespace themis::index
