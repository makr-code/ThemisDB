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
    std::function<nlohmann::json(const nlohmann::json& arguments)>;

/**
 * @brief One immutable MCP tool contribution.
 */
struct McpToolEndpointRegistration {
    std::string owner_module;
    std::string capability;
    std::string version;
    std::string name;
    std::string description;
    nlohmann::json input_schema;
    std::string required_scope;
    std::string resource_rule;
    bool network_authorized{false};
    McpToolHandler handler;
};

} // namespace themis::api
