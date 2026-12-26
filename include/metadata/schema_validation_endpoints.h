/**
 * @file schema_validation_endpoints.h
 * @brief Metadata-owned MCP schema-validation endpoint contribution.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <memory>

namespace themis {

namespace server {
class McpServer;
}

namespace metadata {

class SchemaValidationOperation;

/**
 * @brief Register the preserved `schema_validate` MCP tool.
 * @param server MCP registry receiving the explicit contribution.
 * @param operation Host-owned canonical validation operation. Null registers an
 *        explicit unavailable endpoint rather than a fallback.
 * @throws std::invalid_argument for an incomplete or duplicate registration.
 * @note Network publication is explicit. The callback accepts only collection
 *       and document arguments; principal, tenant and credential revision are
 *       copied exclusively from authenticated MCP invocation context.
 */
void registerSchemaValidationMcpEndpoint(
    server::McpServer &server,
    std::shared_ptr<SchemaValidationOperation> operation);

} // namespace metadata
} // namespace themis
