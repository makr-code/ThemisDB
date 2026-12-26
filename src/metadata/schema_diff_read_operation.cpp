/**
 * @file schema_diff_read_operation.cpp
 * @brief Canonical authorized persisted schema-version diff operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_diff_read_operation.h"

#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_version_manager.h"
#include "server/auth_middleware.h"

#include <charconv>
#include <limits>
#include <utility>

namespace themis::metadata {
namespace {

[[nodiscard]] std::optional<std::uint64_t>
parsePositiveVersion(std::string_view value) {
  if (value.empty()) {
    return std::nullopt;
  }

  std::uint64_t version = 0;
  const auto parsed =
      std::from_chars(value.data(), value.data() + value.size(), version);
  if (parsed.ec != std::errc{} ||
      parsed.ptr != value.data() + value.size() || version == 0) {
    return std::nullopt;
  }
  return version;
}

[[nodiscard]] bool stopped(const SchemaReadContext &context) {
  return context.cancellation.stop_requested() ||
      (context.deadline &&
       std::chrono::steady_clock::now() >= *context.deadline);
}

[[nodiscard]] SchemaDiffReadOutcome
stoppedOutcome(const SchemaReadContext &context) {
  if (context.cancellation.stop_requested()) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::cancelled,
        "Schema diff was cancelled");
  }
  return SchemaDiffReadOutcome::failure(
      SchemaDiffReadErrorCode::deadline_exceeded,
      "Schema diff deadline exceeded");
}

[[nodiscard]] SchemaDiffReadErrorCode
mapManagerError(VersionErrorCode code, bool resolving_current) {
  switch (code) {
  case VersionErrorCode::TABLE_NOT_FOUND:
    return resolving_current
        ? SchemaDiffReadErrorCode::no_history
        : SchemaDiffReadErrorCode::version_not_found;
  case VersionErrorCode::VERSION_NOT_FOUND:
    return SchemaDiffReadErrorCode::version_not_found;
  case VersionErrorCode::INVALID_VERSION:
    return SchemaDiffReadErrorCode::invalid_input;
  case VersionErrorCode::STORAGE_ERROR:
  case VersionErrorCode::SERIALIZATION_ERROR:
  case VersionErrorCode::OK:
    return SchemaDiffReadErrorCode::backend_failure;
  }
  return SchemaDiffReadErrorCode::backend_failure;
}

} // namespace

SchemaDiffReadOutcome
SchemaDiffReadOutcome::success(SchemaDiffReadResult value) {
  return {std::move(value), std::nullopt};
}

SchemaDiffReadOutcome
SchemaDiffReadOutcome::failure(SchemaDiffReadErrorCode code,
                               std::string message) {
  return {std::nullopt, SchemaDiffReadError{code, std::move(message)}};
}

bool SchemaDiffReadOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

SchemaDiffReadOperation::SchemaDiffReadOperation(
    std::shared_ptr<SchemaVersionManager> version_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security,
    std::shared_ptr<AuthMiddleware> auth)
    : version_manager_(std::move(version_manager)),
      security_(std::move(security)),
      auth_(std::move(auth)) {}

SchemaDiffReadOutcome
SchemaDiffReadOperation::read(const SchemaDiffReadRequest &request) const {
  if (request.context.principal.empty() ||
      request.context.tenant_id.empty() ||
      request.context.credential_revision_handle.empty() ||
      request.collection.empty()) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::invalid_input,
        "Trusted collection and credential context are required");
  }
  if (stopped(request.context)) {
    return stoppedOutcome(request.context);
  }
  if (!version_manager_ || !security_ || !auth_) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::unavailable,
        "Schema diff provider is unavailable");
  }

  std::optional<std::uint64_t> version_a;
  std::optional<std::uint64_t> version_b;
  if (request.version_a) {
    version_a = parsePositiveVersion(*request.version_a);
    if (!version_a) {
      return SchemaDiffReadOutcome::failure(
          SchemaDiffReadErrorCode::invalid_input,
          "version_a must be a positive integer string");
    }
  }
  if (request.version_b) {
    version_b = parsePositiveVersion(*request.version_b);
    if (!version_b) {
      return SchemaDiffReadOutcome::failure(
          SchemaDiffReadErrorCode::invalid_input,
          "version_b must be a positive integer string");
    }
  }

  try {
    security_->assertPermission(
        request.context.principal,
        MetadataOperation::READ_SCHEMA,
        request.collection);
  } catch (const MetadataAccessDeniedException &) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::forbidden,
        "Metadata schema access denied");
  } catch (const std::exception &) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::backend_failure,
        "Metadata authorization provider failed");
  }

  std::optional<AuthMiddleware::CredentialCommitFence> credential_fence;
  try {
    credential_fence = auth_->acquireCredentialCommitFence(
        {{request.context.credential_revision_handle,
          request.context.principal,
          request.context.tenant_id,
          "admin"}});
  } catch (const std::exception &) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::backend_failure,
        "Credential currentness provider failed");
  }
  if (!credential_fence) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::stale_credential,
        "Credential is invalid, stale or lacks MCP administrative access");
  }

  if (stopped(request.context)) {
    return stoppedOutcome(request.context);
  }

  try {
    if (!version_a || !version_b) {
      const auto current =
          version_manager_->getCurrentVersion(request.collection);
      if (!current.ok) {
        return SchemaDiffReadOutcome::failure(
            mapManagerError(current.error, true),
            current.error_message);
      }
      if (!version_a) {
        version_a = current.value;
      }
      if (!version_b) {
        version_b = current.value;
      }
    }

    if (stopped(request.context)) {
      return stoppedOutcome(request.context);
    }

    const auto diff = version_manager_->diffVersions(
        request.collection, *version_a, *version_b);
    if (!diff.ok) {
      return SchemaDiffReadOutcome::failure(
          mapManagerError(diff.error, false),
          diff.error_message);
    }

    if (stopped(request.context)) {
      return stoppedOutcome(request.context);
    }

    nlohmann::json value = diff.value;
    value["collection"] = request.collection;
    value["diff_available"] = true;
    return SchemaDiffReadOutcome::success(
        {std::move(value), *version_a, *version_b});
  } catch (const std::exception &) {
    return SchemaDiffReadOutcome::failure(
        SchemaDiffReadErrorCode::backend_failure,
        "Schema version provider failed");
  }
}

std::shared_ptr<SchemaDiffReadOperation> makeSchemaDiffReadOperation(
    std::shared_ptr<SchemaVersionManager> version_manager,
    std::shared_ptr<const IMetadataSecurityProvider> security,
    std::shared_ptr<AuthMiddleware> auth) {
  return std::make_shared<SchemaDiffReadOperation>(
      std::move(version_manager), std::move(security), std::move(auth));
}

} // namespace themis::metadata
