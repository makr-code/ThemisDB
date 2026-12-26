/**
 * @file vector_index_inventory_operation.cpp
 * @brief Explicitly authorized global vector-index inventory operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "index/vector_index_inventory_operation.h"

#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/scoped_vector_writer_registry.h"
#include "utils/audit_logger.h"

#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <limits>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace themis::index {
namespace {

[[nodiscard]] const char*
completenessName(VectorIndexInventoryCompleteness completeness) noexcept {
  switch (completeness) {
  case VectorIndexInventoryCompleteness::complete:
    return "complete";
  case VectorIndexInventoryCompleteness::partial:
    return "partial";
  case VectorIndexInventoryCompleteness::failed:
    return "failed";
  }
  return "failed";
}

[[nodiscard]] std::optional<const char*>
metricName(VectorIndexManager::Metric metric) noexcept {
  switch (metric) {
  case VectorIndexManager::Metric::L2:
    return "l2";
  case VectorIndexManager::Metric::COSINE:
    return "cosine";
  case VectorIndexManager::Metric::DOT:
    return "dot";
  }
  return std::nullopt;
}

[[nodiscard]] std::optional<std::string> makeCursorToken() {
  std::array<unsigned char, 24> bytes{};
  if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
    return std::nullopt;
  }
  static constexpr char hex[] = "0123456789abcdef";
  std::string token;
  token.resize(bytes.size() * 2);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    token[i * 2] = hex[bytes[i] >> 4];
    token[i * 2 + 1] = hex[bytes[i] & 0x0f];
  }
  return token;
}

[[nodiscard]] nlohmann::json inventoryIssue(
    const server::ScopedVectorWriterBinding& binding,
    const char* issue) {
  return {{"tenant_id", binding.tenant_id},
          {"collection", binding.collection},
          {"logical_index_name", binding.logical_index_name},
          {"issue", issue}};
}

[[nodiscard]] bool isStopped(const VectorIndexInventoryContext& context) {
  return context.cancellation.stop_requested() ||
      (context.deadline &&
       std::chrono::steady_clock::now() >= *context.deadline);
}

} // namespace

struct VectorIndexInventoryOperation::State {
  struct Cursor {
    std::string principal;
    std::string tenant_id;
    std::string credential_revision_handle;
    std::uint64_t source_generation = 0;
    VectorIndexInventoryCompleteness completeness{
        VectorIndexInventoryCompleteness::failed};
    std::vector<nlohmann::json> entries;
    nlohmann::json issues = nlohmann::json::array();
    std::size_t next_index = 0;
    std::size_t limit = 0;
    std::chrono::steady_clock::time_point expires_at{};
  };

  std::mutex mutex;
  std::unordered_map<std::string, Cursor> cursors;
};

VectorIndexInventoryOutcome
VectorIndexInventoryOutcome::success(VectorIndexInventoryResult value) {
  return {std::move(value), std::nullopt};
}

VectorIndexInventoryOutcome VectorIndexInventoryOutcome::failure(
    VectorIndexInventoryErrorCode code,
    std::string message,
    std::optional<std::uint64_t> source_generation) {
  return {std::nullopt,
          VectorIndexInventoryError{code, std::move(message),
                                    source_generation}};
}

bool VectorIndexInventoryOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

VectorIndexInventoryOperation::VectorIndexInventoryOperation(
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<AuthMiddleware> auth,
    std::shared_ptr<utils::AuditLogger> audit_logger,
    std::size_t maximum_page_size,
    std::chrono::seconds cursor_ttl)
    : registry_(std::move(registry)),
      auth_(std::move(auth)),
      audit_logger_(std::move(audit_logger)),
      maximum_page_size_(std::max<std::size_t>(1, maximum_page_size)),
      cursor_ttl_(std::max<std::chrono::seconds>(
          std::chrono::seconds{1}, cursor_ttl)),
      state_(std::make_shared<State>()) {}

void VectorIndexInventoryOperation::audit(
    const VectorIndexInventoryContext& context,
    std::optional<std::uint64_t> source_generation,
    VectorIndexInventoryCompleteness completeness,
    std::size_t entry_count,
    std::size_t issue_count,
    bool continuation) const noexcept {
  if (!audit_logger_) {
    return;
  }
  try {
    nlohmann::json details{
        {"scope", std::string(kVectorIndexInventoryScope)},
        {"tenant_id", context.tenant_id},
        {"completeness", completenessName(completeness)},
        {"entry_count", entry_count},
        {"issue_count", issue_count},
        {"continuation", continuation}};
    if (source_generation) {
      details["source_generation"] = *source_generation;
    }
    audit_logger_->logSecurityEvent(
        utils::SecurityEventType::DATA_READ,
        context.principal,
        "mcp://vector_index_inventory",
        std::move(details));
  } catch (...) {
  }
}

VectorIndexInventoryOutcome
VectorIndexInventoryOperation::fail(
    const VectorIndexInventoryContext& context,
    VectorIndexInventoryErrorCode code,
    std::string message,
    std::optional<std::uint64_t> source_generation,
    bool continuation) const noexcept {
  audit(context, source_generation,
        VectorIndexInventoryCompleteness::failed, 0, 0, continuation);
  return VectorIndexInventoryOutcome::failure(
      code, std::move(message), source_generation);
}

VectorIndexInventoryOutcome VectorIndexInventoryOperation::read(
    const VectorIndexInventoryContext& context,
    const nlohmann::json& arguments) const {
  if (!arguments.is_object()) {
    return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                "Vector index inventory arguments must be an object");
  }
  for (auto it = arguments.begin(); it != arguments.end(); ++it) {
    if (it.key() != "limit" && it.key() != "cursor") {
      return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                  "Vector index inventory accepts only limit and cursor");
    }
  }
  if (context.principal.empty() || context.tenant_id.empty() ||
      context.credential_revision_handle.empty()) {
    return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                "Trusted MCP principal, tenant and credential revision are required");
  }
  if (isStopped(context)) {
    const bool cancelled = context.cancellation.stop_requested();
    return fail(
        context,
        cancelled ? VectorIndexInventoryErrorCode::cancelled
                  : VectorIndexInventoryErrorCode::deadline_exceeded,
        cancelled ? "Vector index inventory was cancelled"
                  : "Vector index inventory deadline exceeded");
  }
  if (!registry_ || !auth_ || !state_) {
    return fail(context, VectorIndexInventoryErrorCode::provider_unavailable,
                "Global vector inventory registry or credential provider is unavailable");
  }

  // The capability fence is acquired before cursor or registry access and is
  // retained through page construction/publication.
  if (!auth_->validateCredentialRevision(
          context.credential_revision_handle, {})) {
    return fail(context, VectorIndexInventoryErrorCode::credential_stale,
                "Inventory credential is invalid or no longer current");
  }
  if (!auth_->validateCredentialRevision(
          context.credential_revision_handle,
          kVectorIndexInventoryScope)) {
    return fail(context, VectorIndexInventoryErrorCode::forbidden,
                "Credential lacks vector:index:inventory");
  }
  const auto credential_fence = auth_->acquireCredentialCommitFence(
      {{context.credential_revision_handle,
        context.principal,
        context.tenant_id,
        std::string(kVectorIndexInventoryScope)}});
  if (!credential_fence) {
    return fail(context, VectorIndexInventoryErrorCode::credential_stale,
                "Inventory credential, principal or tenant became stale");
  }

  const bool continuation = arguments.contains("cursor");
  std::string cursor_token;
  std::optional<std::size_t> supplied_limit;
  if (continuation) {
    if (!arguments["cursor"].is_string() ||
        arguments["cursor"].get_ref<const std::string&>().empty() ||
        arguments["cursor"].get_ref<const std::string&>().size() > 128) {
      return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                  "Inventory cursor must be a non-empty string",
                  std::nullopt, true);
    }
    if (arguments.contains("limit")) {
      return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                  "Continuation cursor owns a single fixed page limit",
                  std::nullopt, true);
    }
    cursor_token = arguments["cursor"].get<std::string>();
  } else if (arguments.contains("limit")) {
    if (!arguments["limit"].is_number_integer() ||
        arguments["limit"].get<std::int64_t>() <= 0) {
      return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                  "Inventory limit must be a positive integer");
    }
    const auto value = arguments["limit"].get<std::int64_t>();
    if (static_cast<std::uint64_t>(value) > maximum_page_size_) {
      return fail(context, VectorIndexInventoryErrorCode::invalid_request,
                  "Inventory limit exceeds the server-owned page bound");
    }
    supplied_limit = static_cast<std::size_t>(value);
  }

  if (continuation) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    const auto now = std::chrono::steady_clock::now();
    const auto found = state_->cursors.find(cursor_token);
    if (found == state_->cursors.end()) {
      return fail(context, VectorIndexInventoryErrorCode::cursor_unknown,
                  "Inventory cursor is unknown",
                  std::nullopt, true);
    }
    if (now >= found->second.expires_at) {
      state_->cursors.erase(found);
      return fail(context, VectorIndexInventoryErrorCode::cursor_expired,
                  "Inventory cursor has expired",
                  std::nullopt, true);
    }
    const auto& cursor = found->second;
    if (cursor.principal != context.principal ||
        cursor.tenant_id != context.tenant_id ||
        cursor.credential_revision_handle !=
            context.credential_revision_handle) {
      state_->cursors.erase(found);
      return fail(context, VectorIndexInventoryErrorCode::cursor_binding_stale,
                  "Inventory cursor is not bound to the current credential identity",
                  cursor.source_generation, true);
    }
    const auto current_generation = registry_->inventoryGeneration();
    if (current_generation != cursor.source_generation) {
      state_->cursors.erase(found);
      return fail(
          context,
          VectorIndexInventoryErrorCode::source_generation_mismatch,
          "Inventory source generation changed while cursor was active",
          cursor.source_generation, true);
    }

    nlohmann::json page = nlohmann::json::array();
    const auto cursor_end =
        std::min(cursor.next_index + cursor.limit, cursor.entries.size());
    for (std::size_t i = cursor.next_index; i < cursor_end; ++i) {
      page.push_back(cursor.entries[i]);
    }
    const bool more = cursor_end < cursor.entries.size();
    const auto completeness = cursor.completeness;
    const auto generation = cursor.source_generation;
    const auto issues = cursor.issues;
    std::string next_cursor;
    if (more) {
      const auto token = makeCursorToken();
      if (!token) {
        state_->cursors.erase(found);
        return fail(context, VectorIndexInventoryErrorCode::backend_failure,
                    "Inventory continuation cursor creation failed",
                    cursor.source_generation, true);
      }
      auto next = found->second;
      next.expires_at = now + cursor_ttl_;
      next.next_index = cursor_end;
      next_cursor = *token;
      state_->cursors.erase(found);
      state_->cursors.emplace(next_cursor, std::move(next));
    } else {
      state_->cursors.erase(found);
    }
    audit(context, generation, completeness, page.size(), issues.size(), true);
    return VectorIndexInventoryOutcome::success(
        {completeness, generation, std::move(page), issues,
         std::move(next_cursor)});
  }

  server::ScopedVectorWriterInventorySnapshot snapshot =
      registry_->inventorySnapshot();
  if (snapshot.completeness() ==
      server::ScopedVectorWriterInventoryCompleteness::failed) {
    return fail(context, VectorIndexInventoryErrorCode::source_failed,
                "Global vector inventory snapshot is unavailable");
  }

  nlohmann::json entries = nlohmann::json::array();
  nlohmann::json issues = nlohmann::json::array();
  std::set<std::string> identities;
  if (snapshot.expectedBindingCount() != snapshot.bindings().size()) {
    issues.push_back(
        {{"issue", "inconsistent_snapshot_binding_count"},
         {"expected", snapshot.expectedBindingCount()},
         {"observed", snapshot.bindings().size()}});
  }
  for (const auto& binding : snapshot.bindings()) {
    if (binding.tenant_id.empty() || binding.collection.empty() ||
        binding.logical_index_name.empty() || !binding.manager) {
      issues.push_back(
          inventoryIssue(binding, "missing_or_inconsistent_binding"));
      continue;
    }
    const std::string identity =
        binding.tenant_id + '\0' + binding.collection + '\0' +
        binding.logical_index_name;
    if (!identities.insert(identity).second) {
      issues.push_back(inventoryIssue(binding, "duplicate_binding"));
      continue;
    }
    try {
      const auto scope = binding.manager->getNamespaceIdentity();
      const auto object_name = binding.manager->getObjectName();
      const auto dimension = binding.manager->getDimension();
      const auto metric_name = metricName(binding.manager->getMetric());
      if (!scope || scope->tenant_id != binding.tenant_id ||
          scope->collection != binding.collection ||
          object_name != binding.logical_index_name ||
          dimension <= 0 || !metric_name) {
        issues.push_back(
            inventoryIssue(binding, "manager_identity_inconsistent"));
        continue;
      }
      entries.push_back(
          {{"tenant_id", binding.tenant_id},
           {"collection", binding.collection},
           {"logical_index_name", binding.logical_index_name},
           {"manager",
            {{"object_name", object_name},
             {"namespace",
              {{"tenant_id", scope->tenant_id},
               {"collection", scope->collection}}},
             {"dimension", dimension},
             {"metric", *metric_name},
             {"vector_count", binding.manager->getVectorCount()}}}});
    } catch (const std::runtime_error&) {
      issues.push_back(
          inventoryIssue(binding, "manager_cache_inconsistent"));
    } catch (...) {
      issues.push_back(
          inventoryIssue(binding, "manager_metadata_failed"));
    }
  }
  if (snapshot.completeness() ==
          server::ScopedVectorWriterInventoryCompleteness::partial &&
      snapshot.issueCount() > 0 && issues.empty()) {
    issues.push_back(
        {{"issue", "registry_snapshot_partial"},
         {"source_issue_count", snapshot.issueCount()}});
  }
  if (snapshot.issueCount() > issues.size()) {
    issues.push_back(
        {{"issue", "registry_snapshot_partial"},
         {"source_issue_count", snapshot.issueCount()}});
  }

  if (isStopped(context)) {
    const bool cancelled = context.cancellation.stop_requested();
    return fail(
        context,
        cancelled ? VectorIndexInventoryErrorCode::cancelled
                  : VectorIndexInventoryErrorCode::deadline_exceeded,
        cancelled ? "Vector index inventory was cancelled"
                  : "Vector index inventory deadline exceeded",
        snapshot.generation());
  }
  const auto current_generation = registry_->inventoryGeneration();
  if (current_generation != snapshot.generation()) {
    return fail(
        context,
        VectorIndexInventoryErrorCode::source_generation_mismatch,
        "Global vector inventory source changed during publication",
        snapshot.generation());
  }

  const auto completeness =
      issues.empty() &&
              snapshot.completeness() ==
                  server::ScopedVectorWriterInventoryCompleteness::complete
          ? VectorIndexInventoryCompleteness::complete
          : VectorIndexInventoryCompleteness::partial;
  const std::size_t limit =
      supplied_limit.value_or(maximum_page_size_);
  std::vector<nlohmann::json> all_entries;
  all_entries.reserve(entries.size());
  for (const auto& entry : entries) {
    all_entries.push_back(entry);
  }
  const auto page_end = std::min(limit, all_entries.size());
  nlohmann::json page = nlohmann::json::array();
  for (std::size_t i = 0; i < page_end; ++i) {
    page.push_back(all_entries[i]);
  }

  std::string next_cursor;
  if (page_end < all_entries.size()) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = state_->cursors.begin(); it != state_->cursors.end();) {
      if (now >= it->second.expires_at) {
        it = state_->cursors.erase(it);
      } else {
        ++it;
      }
    }
    if (!state_->cursors.empty()) {
      return fail(context, VectorIndexInventoryErrorCode::cursor_limit_exceeded,
                  "One inventory continuation cursor is already active",
                  snapshot.generation());
    }
    const auto token = makeCursorToken();
    if (!token) {
      return fail(context, VectorIndexInventoryErrorCode::backend_failure,
                  "Inventory continuation cursor creation failed",
                  snapshot.generation());
    }
    next_cursor = *token;
    state_->cursors.emplace(
        next_cursor,
        State::Cursor{
            context.principal,
            context.tenant_id,
            context.credential_revision_handle,
            snapshot.generation(),
            completeness,
            std::move(all_entries),
            issues,
            page_end,
            limit,
            now + cursor_ttl_});
  }

  audit(context, snapshot.generation(), completeness, page.size(),
        issues.size(), false);
  return VectorIndexInventoryOutcome::success(
      {completeness, snapshot.generation(), std::move(page),
       std::move(issues), std::move(next_cursor)});
}

std::shared_ptr<VectorIndexInventoryOperation>
makeVectorIndexInventoryOperation(
    std::shared_ptr<server::ScopedVectorWriterRegistry> registry,
    std::shared_ptr<AuthMiddleware> auth,
    std::shared_ptr<utils::AuditLogger> audit_logger,
    std::size_t maximum_page_size,
    std::chrono::seconds cursor_ttl) {
  return std::make_shared<VectorIndexInventoryOperation>(
      std::move(registry), std::move(auth), std::move(audit_logger),
      maximum_page_size, cursor_ttl);
}

} // namespace themis::index
