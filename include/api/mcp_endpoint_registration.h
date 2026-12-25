/**
 * @file mcp_endpoint_registration.h
 * @brief Explicit narrow registration contract for MCP tools.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace themis::api {

using McpToolHandler =
    std::function<nlohmann::json(const nlohmann::json &arguments)>;

/**
 * @brief One immutable MCP tool contribution.
 */
struct McpToolEndpointRegistration {
  /** @brief Module owning the canonical operation. */
  std::string owner_module;
  /** @brief Stable capability/feature-gate identity. */
  std::string capability;
  /** @brief Public contract version. */
  std::string version;
  /** @brief Exact externally discoverable MCP tool name. */
  std::string name;
  /** @brief Discovery description. */
  std::string description;
  /** @brief JSON-schema-compatible input contract. */
  nlohmann::json input_schema;
  /** @brief Required exact scope, enforced outside the provider lookup. */
  std::string required_scope;
  /** @brief Exact resource or deterministic selection rule. */
  std::string resource_rule;
  /** @brief Explicit network publication decision. */
  bool network_authorized{false};
  /** @brief Tool adapter callback. Trusted identity comes from transport state.
   */
  McpToolHandler handler;
};

using McpResourceHandler =
    std::function<nlohmann::json(const std::string &uri)>;

/**
 * @brief One immutable MCP resource contribution.
 */
struct McpResourceEndpointRegistration {
  /** @brief Module owning the canonical operation. */
  std::string owner_module;
  /** @brief Stable capability/feature-gate identity. */
  std::string capability;
  /** @brief Public contract version. */
  std::string version;
  /** @brief Exact externally discoverable resource URI. */
  std::string uri;
  /** @brief Discovery description. */
  std::string description;
  /** @brief Stable MIME type. */
  std::string mime_type;
  /** @brief Required exact scope. */
  std::string required_scope;
  /** @brief Exact authorization resource rule. */
  std::string resource_rule;
  /** @brief Explicit network publication decision. */
  bool network_authorized{false};
  /** @brief Resource adapter callback using transport-trusted identity. */
  McpResourceHandler handler;
};

} // namespace themis::api
