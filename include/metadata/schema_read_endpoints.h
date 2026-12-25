/**
 * @file schema_read_endpoints.h
 * @brief Metadata-owned HTTP and MCP schema-read endpoint contributions.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <chrono>
#include <memory>
#include <string>

namespace themis {

class AuthMiddleware;

namespace server {
class HttpServer;
class McpServer;
} // namespace server

namespace metadata {

class SchemaReadOperation;

/**
 * @brief Register the exact `GET /api/v1/schema` endpoint.
 * @param server Host transport registry receiving the contribution.
 * @param operation Canonical host-owned schema read operation; null registers
 * an explicit unavailable endpoint.
 * @param auth Authenticator that creates trusted principal/tenant context.
 * @param database_tenant_id Optional trusted tenant owning this database.
 * @param timeout Maximum synchronous operation duration. The underlying
 *        SchemaManager call is not preemptible; expiry suppresses publication.
 * @throws std::invalid_argument on duplicate or incomplete registration.
 * @note Registration is explicit; it neither discovers providers nor publishes
 *       the endpoint automatically.
 */
void registerSchemaReadHttpEndpoint(
    server::HttpServer &server, std::shared_ptr<SchemaReadOperation> operation,
    std::shared_ptr<AuthMiddleware> auth, std::string database_tenant_id,
    std::chrono::milliseconds timeout);

/**
 * @brief Register the exact `get_schema` tool and `schema://database` resource.
 * @param server Host MCP registry receiving the contribution.
 * @param operation Canonical host-owned schema read operation; null registers
 * an explicit unavailable tool.
 * @throws std::invalid_argument on duplicate or incomplete registration.
 * @note The callback accepts only MCP arguments. Principal, tenant, credential
 *       revision and network-admission state come from the transport's trusted
 *       invocation context, never from JSON arguments.
 */
void registerSchemaReadMcpEndpoint(
    server::McpServer &server, std::shared_ptr<SchemaReadOperation> operation);

} // namespace metadata
} // namespace themis
