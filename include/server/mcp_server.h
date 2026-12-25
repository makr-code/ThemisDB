/**
 * @file mcp_server.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "api/mcp_endpoint_registration.h"

#ifdef THEMIS_ENABLE_MCP

#include <chrono>
#include <string>
#include <memory>
#include <functional>
#include <optional>
#include <unordered_map>
#include <queue>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <vector>
#include <nlohmann/json.hpp>
#include <boost/asio.hpp>

// Forward-declare AIOrchestrator for the MCP ↔ Orchestrator integration bridge.
// Declared at global scope before the server namespace block to avoid the
// namespace being re-opened inside an already-open namespace.
#ifdef THEMIS_ENABLE_LLM
namespace themis::llm { class AIOrchestrator; }
#endif

// Forward-declare AiOperationGuard for the AI Safety Layer (Schichten 1 & 2).
// AI Safety Layer docs: docs/de/security/ai_safety/AI_SAFETY_OPERATION_GUARD.md
namespace themis::security {
class AiOperationGuard;
struct GuardDecision;
}

// Forward-declare AuditLogger for the AI Session Audit Trail (ASL-12).
// Docs: docs/de/security/ai_safety/AI_SAFETY_AUDIT_TRAIL.md
// NOTE: Do NOT include audit_logger.h here; mcp_server.cpp includes it.
namespace themis::utils {
class AuditLogger;
enum class SecurityEventType : int;
}

namespace themis {
class RocksDBWrapper;
class SecondaryIndexManager;
class GraphIndexManager;
class SchemaManager;
class PolicyEngine;
class AuthMiddleware;
namespace query { class QueryEngine; }
namespace prompt_engineering { class PromptManager; }
namespace metadata {
class IMetadataSecurityProvider;
enum class MetadataOperation;
}

namespace server {

using json = nlohmann::json;
namespace asio = boost::asio;

// Forward declarations
class McpTransport;
class HttpServer;
class WebSocketSession;
class TenantEntityOperationService;
using RocksDBWrapper = ::themis::RocksDBWrapper;
using SecondaryIndexManager = ::themis::SecondaryIndexManager;
using SchemaManager = ::themis::SchemaManager;
using QueryEngine = ::themis::query::QueryEngine;

/**
 * @brief MCP request dispatcher and transport owner.
 * @note When constructed with stdio enabled, stdout sinks on the active
 *       default spdlog logger are redirected to stderr and non-console sinks
 *       are preserved. Direct stdout writes and previously retained custom
 *       logger instances are not redirected.
 */
class McpServer : public std::enable_shared_from_this<McpServer> {
public:
    friend class HttpServer;
    friend class WebSocketSession;
    friend struct McpServerTestAccess;

    static constexpr const char* kProtocolVersion = "2026-07-28";

    using ToolHandler = std::function<json(const json& args)>;

    using ResourceHandler = std::function<json(const std::string& uri)>;

    using PromptHandler = std::function<json(const std::string& name, const json& args)>;

    struct Config {
        std::string server_name = "ThemisDB";
        std::string server_version = "1.0.0";
        bool enable_stdio = true;    // stdio transport for Claude Desktop
        bool enable_sse = true;       // SSE transport for HTTP clients
        bool enable_websocket = true; // WebSocket transport for bidirectional
        int stdio_buffer_size = 4096;
        int sse_keepalive_ms = 30000;
        int websocket_ping_interval_ms = 30000;
    };

    /**
     * @brief Trusted identity snapshot supplied by an authenticated MCP transport.
     * @note Never construct this value from tool arguments.
     */
    struct TrustedContext {
        std::string principal;
        std::string tenant_id;
        std::string credential_revision_handle;
        std::string trace_context;
    };

    /**
     * @brief Mcp Server.
     * @param[in,out] io_context Input/output parameter.
     * @return Return value.
     */
    explicit McpServer(asio::io_context& io_context);
    /**
     * @brief Mcp Server.
     * @param[in,out] io_context Input/output parameter.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit McpServer(asio::io_context& io_context, const Config& config);
    ~McpServer();

    /**
     * @brief Register one explicit, collision-checked MCP tool contribution.
     * @param registration Complete module-owned tool metadata and callback.
     * @throws std::invalid_argument for incomplete or duplicate names.
     * @throws std::logic_error when the server is already running.
     */
    void registerMcpToolEndpoint(
        themis::api::McpToolEndpointRegistration registration);

    /**
     * @brief Register one explicit, collision-checked MCP resource contribution.
     * @param registration Complete module-owned resource metadata and callback.
     * @throws std::invalid_argument for incomplete or duplicate URIs.
     * @throws std::logic_error when the server is already running.
     */
    void registerMcpResourceEndpoint(
        themis::api::McpResourceEndpointRegistration registration);

    /**
     * @brief Return the authenticated transport identity for the active dispatch.
     * @return Trusted context, or nullopt outside an authenticated network dispatch.
     * @warning The returned value is valid only as a copied request snapshot.
     */
    [[nodiscard]] std::optional<TrustedContext>
    currentMcpTrustedContext() const;

    /**
     * @brief Register built-in handlers and start the configured transports.
     * @throws std::logic_error if any transport is enabled and this server is
     *         not owned by a std::shared_ptr. No transport is started in that case.
     * @note Transport dispatch retains the server for the duration of a request.
     *       The io_context must outlive the server and its transports. Callers
     *       must serialize lifecycle and dependency changes.
     */
    void start();
    /**
     * @brief Stop the configured transports without joining in-flight handlers.
     * @note Windows stdio writes use a bounded queue. If this transport owns
     *       the active write, stop attempts cancellation and waits at most
     *       250 ms; an active write makes process stdout terminal to prevent
     *       appending frames after a possibly partial response.
     */
    void stop();
    bool isRunning() const { return is_running_.load(std::memory_order_acquire); }

    /**
     * @brief Register Tool.
     * @param[in] name Input parameter.
     * @param[in] description Input parameter.
     * @param[in] input_schema Input parameter.
     * @param[in] handler Returns the tool result. An object with status "error"
     *        or "blocked", or a non-null, non-empty error field, is reported
     *        as a tool error. Exceptions are reported as tool errors as well.
     * @note Registration and removal are synchronized with tool lookup. A call
     *       already dispatched retains its handler even if the name is replaced.
     *       Registration does not grant network access. Network listing and
     *       execution of handlers are disabled pending resource authorization.
     *       Direct and stdio dispatch are unaffected.
     */
    void registerTool(const std::string& name, const std::string& description,
                      const json& input_schema, ToolHandler handler);
    /**
     * @brief Unregister Tool.
     * @param[in] name Input parameter.
     */
    void unregisterTool(const std::string& name);

    /**
     * @brief Register Resource.
     * @param[in] uri Input parameter.
     * @param[in] description Input parameter.
     * @param[in] mime_type Input parameter.
     * @param[in] handler Input parameter.
     * @note Registration and removal are synchronized with lookup. In-flight
     *       reads retain the selected handler and MIME type. Network listing
     *       and reads are disabled pending resource authorization.
     */
    void registerResource(const std::string& uri, const std::string& description,
                          const std::string& mime_type, ResourceHandler handler);
    /**
     * @brief Unregister Resource.
     * @param[in] uri Input parameter.
     */
    void unregisterResource(const std::string& uri);

    /**
     * @brief Register Prompt.
     * @param[in] name Input parameter.
     * @param[in] description Input parameter.
     * @param[in] arguments_schema Input parameter.
     * @param[in] handler Input parameter.
     * @note Registration and removal are synchronized with lookup. In-flight
     *       requests retain the selected handler. Network listing and execution
     *       are disabled pending resource authorization.
     */
    void registerPrompt(const std::string& name, const std::string& description,
                        const json& arguments_schema, PromptHandler handler);
    /**
     * @brief Unregister Prompt.
     * @param[in] name Input parameter.
     */
    void unregisterPrompt(const std::string& name);

    /**
     * @brief Attach Http Server.
     * @param[in] http_server Input parameter.
     */
    void attachHttpServer(std::shared_ptr<HttpServer> http_server);
    /**
     * @brief Attach a database using legacy graph storage.
     * @param[in] db Shared database; null or a closed database leaves managers unavailable.
     */
    void attachDatabase(std::shared_ptr<RocksDBWrapper> db);

    /**
     * @brief Attach a database and select graph storage for dependent managers.
     * @param[in] db Shared database; null or a closed database leaves managers unavailable.
     * @param[in] fresh_v2_graph_storage Select v2-only graph keys. The database
     *        must be empty on first activation or already carry its v2 marker.
     * @throws std::logic_error if an approval is already claimed.
     * @throws std::runtime_error if fresh-v2 selection cannot establish or
     *         validate exclusive graph-key ownership.
     * @note Every attachment invalidates unclaimed approvals, including when
     *       reattaching the same database. Callers must serialize this operation
     *       with request dispatch, approval execution and lifecycle changes.
     */
    void attachDatabase(std::shared_ptr<RocksDBWrapper> db,
                        bool fresh_v2_graph_storage);

    /**
     * @brief Attach the host-owned schema manager for legacy MCP reads outside
     *        the migrated canonical `get_schema` tool.
     * @param manager Single host-owned identity; null makes those reads unavailable.
     * @note Must be called before starting transports. This method does not
     *       construct a manager and is not used by `get_schema`.
     */
    void attachSchemaManager(std::shared_ptr<SchemaManager> manager);

    /**
     * @brief Attach the single host-owned SecondaryIndexManager.
     * @param manager Canonical host identity. Null keeps index-backed MCP
     *        query access explicitly unavailable.
     * @throws std::logic_error when called after transports start.
     * @throws std::invalid_argument when the manager is bound to another DB.
     */
    void attachSecondaryIndexManager(
        std::shared_ptr<SecondaryIndexManager> manager);

    /**
     * @brief Attaches the shared tenant-aware entity mutation service.
     * @param service Shared service whose dependencies must outlive this server.
     * @note Call before starting transports. Attachment does not enable network
     *       handler exposure; the network gate and REST approval gate remain
     *       independently fail-closed.
     */
    void attachTenantEntityOperationService(
        std::shared_ptr<TenantEntityOperationService> service);

    /**
     * @brief Install the host-owned authorization providers used by MCP reads.
     * @param auth_middleware Host credential-currentness provider. A null
     *        provider makes reviewed network schema/query dispatch unavailable.
     * @param metadata_provider Exact metadata permission provider. Null fails
     *        schema tool/resource requests closed.
     * @param policy_engine Borrowed tenant/collection policy engine. The host
     *        must retain it for this server's lifetime.
     * @param database_tenant_id The trusted tenant owning this database, when
     *        the host configures a single-tenant namespace.
     * @note Attach before starting transports or admitting requests. No caller
     *       identity may be supplied through MCP arguments.
     */
    void setAuthorizationProviders(
        std::shared_ptr<AuthMiddleware> auth_middleware,
        std::shared_ptr<const metadata::IMetadataSecurityProvider> metadata_provider,
        PolicyEngine* policy_engine,
        std::string database_tenant_id);

    /**
     * @brief Set Audit Logger.
     * @param[in] logger Input parameter.
     */
    void setAuditLogger(std::shared_ptr<themis::utils::AuditLogger> logger);

    #ifdef THEMIS_ENABLE_LLM
    /**
     * @brief Attach Orchestrator.
     * @param[in] orchestrator Input parameter.
     */
    void attachOrchestrator(std::shared_ptr<themis::llm::AIOrchestrator> orchestrator);
    #endif
    std::shared_ptr<McpTransport> getStdioTransport() const { return stdio_transport_; }
    std::shared_ptr<McpTransport> getSseTransport() const { return sse_transport_; }
    std::shared_ptr<McpTransport> getWebSocketTransport() const { return ws_transport_; }

    /**
     * @brief Dispatch one JSON-RPC request or ignore a notification.
     * @param[in] request Parsed JSON-RPC message; request IDs must be strings or integers.
     * @return A response containing the request ID, an invalid-request error with
     *         null ID, or JSON null for a notification (which must not be sent).
     * @note Callers must serialize access to server registration and lifecycle.
     */
    json handleRequest(const json& request);

    /**
     * @brief Dispatch a stateless request using the current MCP protocol contract.
     * @param[in] request JSON-RPC request with request metadata in params._meta.
     *        The metadata must declare kProtocolVersion and an object-valued
     *        io.modelcontextprotocol/clientCapabilities field.
     * @return JSON-RPC response with resultType on successful results, an
     *         error response for invalid or unsupported requests (with null ID
     *         when no valid ID is available), or JSON null for a JSON-RPC
     *         notification, including one rejected for invalid
     *         or unsupported MCP metadata. Notifications are not dispatched.
     * @note This method does not retain client identity or capabilities between
     *       calls. The legacy initialize handshake remains available only via
     *       handleRequest and is not accepted by this method.
     */
    [[nodiscard]] json handleProtocolRequest(const json& request);

private:
    // Called only after HttpServer has authorized the network request. Identity
    // fields and the credential revision are transport-supplied and are never
    // read from MCP arguments.
    [[nodiscard]] json handleProtocolRequest(
        const json& request, const std::string& authenticated_principal);
    [[nodiscard]] json handleProtocolRequest(
        const json& request, const std::string& authenticated_principal,
        const std::string& authenticated_tenant,
        const std::vector<std::string>& authenticated_groups,
        const std::string& credential_revision_handle = {});
    [[nodiscard]] json handleProtocolRequestImpl(
        const json& request, const std::string& authenticated_principal,
        const std::string& authenticated_tenant,
        const std::vector<std::string>& authenticated_groups,
        const std::string& credential_revision_handle, bool network_request);

    // Request handlers
    /**
     * @brief Handle Initialize.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handleInitialize(const json& params);
    /**
     * @brief Handle Tools List.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handleToolsList(const json& params);
    /**
     * @brief Handle Tools Call.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handleToolsCall(const json& params);
    /**
     * @brief Handle Resources List.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handleResourcesList(const json& params);
    /**
     * @brief Handle Resources Read.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handleResourcesRead(const json& params);
    /**
     * @brief Handle Prompts List.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handlePromptsList(const json& params);
    /**
     * @brief Handle Prompts Get.
     * @param[in] params Input parameter.
     * @return Return value.
     */
    json handlePromptsGet(const json& params);

    // Default tool handlers
    /**
     * @brief Register Default Tools.
     */
    void registerDefaultTools();
    void registerApprovalBoundTool(
        const std::string& name,
        const std::string& description,
        const json& input_schema,
        ToolHandler handler);
    /**
     * @brief Tool Query.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolQuery(const json& args);
    /**
     * @brief Tool Put Entity.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolPutEntity(const json& args);
    /**
     * @brief Tool Get Entity.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolGetEntity(const json& args);
    /**
     * @brief Tool Delete Entity.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolDeleteEntity(const json& args);
    /**
     * @brief Tool Create Index.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolCreateIndex(const json& args);
    /**
     * @brief Tool Drop Index.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolDropIndex(const json& args);
    /**
     * @brief Tool Get Error Info.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolGetErrorInfo(const json& args);
    /**
     * @brief Tool Search Errors.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolSearchErrors(const json& args);
    /**
     * @brief Tool Introspect Database.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolIntrospectDatabase(const json& args);
    /**
     * @brief Generate Error Answer.
     * @param[in] question Input parameter.
     * @return Return value.
     */
    std::string generateErrorAnswer(const std::string& question);

    // LLM Tool handlers (NEW)
    #ifdef THEMIS_ENABLE_LLM
    /**
     * @brief Tool LLMComplete.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolLLMComplete(const json& args);
    /**
     * @brief Tool LLMEmbed.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolLLMEmbed(const json& args);
    /**
     * @brief Tool LLMChat.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolLLMChat(const json& args);
    /**
     * @brief Tool Database Query With LLM.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolDatabaseQueryWithLLM(const json& args);

    /**
     * @brief Tool LLMOrchestrate.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolLLMOrchestrate(const json& args);
    /**
     * @brief Tool LLMList Modes.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolLLMListModes(const json& args);
    #endif

    /**
     * @brief Tool Kg Neighbours.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolKgNeighbours(const json& args);
    /**
     * @brief Tool Kg Shortest Path.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolKgShortestPath(const json& args);
    /**
     * @brief Tool Kg Node Properties.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolKgNodeProperties(const json& args);

    /**
     * @brief Tool Semantic Search.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolSemanticSearch(const json& args);
    /**
     * @brief Tool Hybrid Search.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolHybridSearch(const json& args);
    /**
     * @brief Tool Rag Retrieve.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolRagRetrieve(const json& args);
    /**
     * @brief Tool Vector Index List.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolVectorIndexList(const json& args);

    /**
     * @brief Tool Schema Diff.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolSchemaDiff(const json& args);
    /**
     * @brief Tool Schema Validate.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolSchemaValidate(const json& args);
    /**
     * @brief Tool Explain Query.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolExplainQuery(const json& args);

    // Default resource handlers
    /**
     * @brief Register Default Resources.
     */
    void registerDefaultResources();
    /**
     * @brief Resource Metadata.
     * @param[in] uri Input parameter.
     * @return Return value.
     */
    json resourceMetadata(const std::string& uri);
    /**
     * @brief Resource Examples.
     * @param[in] uri Input parameter.
     * @return Return value.
     */
    json resourceExamples(const std::string& uri);

    // Default prompt handlers
    /**
     * @brief Register Default Prompts.
     */
    void registerDefaultPrompts();
    /**
     * @brief Prompt Simple Query.
     * @param[in] name Input parameter.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json promptSimpleQuery(const std::string& name, const json& args);
    /**
     * @brief Prompt Complex Query.
     * @param[in] name Input parameter.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json promptComplexQuery(const std::string& name, const json& args);
    /**
     * @brief Prompt Entity Operation.
     * @param[in] name Input parameter.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json promptEntityOperation(const std::string& name, const json& args);

    [[nodiscard]] std::optional<json> authorizeMetadataRead(
        metadata::MetadataOperation operation) const;
    [[nodiscard]] std::optional<json> authorizeQueryExecution(
        const json& args) const;
    [[nodiscard]] std::optional<json> revalidateNetworkCredential() const;

    // Error handling
    /**
     * @brief Create Error.
     * @param[in] code Input parameter.
     * @param[in] message Input parameter.
     * @return Return value.
     */
    json createError(int code, const std::string& message);
    /**
     * @brief Create Success Response.
     * @param[in] result Input parameter.
     * @return Return value.
     */
    json createSuccessResponse(const json& result);

private:
    asio::io_context& io_context_;
    Config config_;
    std::atomic<bool> is_running_{false};

    // Tool registry
    struct ToolInfo {
        std::string description;
        json input_schema;
        ToolHandler handler;
        std::uint64_t handler_identity = 0;
        bool approval_bound = false;
        bool network_authorized = false;
    };
    mutable std::mutex registry_mutex_;
    std::atomic<uint64_t> tools_revision_{0};
    std::atomic<uint64_t> resources_revision_{0};
    std::atomic<uint64_t> prompts_revision_{0};
    std::unordered_map<std::string, ToolInfo> tools_;
    std::unordered_map<std::string, std::uint64_t> approval_handler_identities_;

    // Resource registry
    struct ResourceInfo {
        std::string description;
        std::string mime_type;
        ResourceHandler handler;
        bool network_authorized = false;
    };
    std::unordered_map<std::string, ResourceInfo> resources_;

    // Prompt registry
    struct PromptInfo {
        std::string description;
        json arguments_schema;
        PromptHandler handler;
    };
    std::unordered_map<std::string, PromptInfo> prompts_;

    // Transports
    std::shared_ptr<McpTransport> stdio_transport_;
    std::shared_ptr<McpTransport> sse_transport_;
    std::shared_ptr<McpTransport> ws_transport_;

    // HTTP server reference (for SSE and WebSocket)
    std::weak_ptr<HttpServer> http_server_;

    // Database reference
    std::shared_ptr<RocksDBWrapper> db_;
    std::shared_ptr<TenantEntityOperationService> tenant_entity_service_;
    std::shared_ptr<const metadata::IMetadataSecurityProvider>
        metadata_security_provider_;
    std::shared_ptr<AuthMiddleware> auth_middleware_;
    PolicyEngine* policy_engine_ = nullptr;
    std::string database_tenant_id_;
    
    // Schema management
    std::shared_ptr<SecondaryIndexManager> index_mgr_;
    std::shared_ptr<SchemaManager> schema_mgr_;

    // QueryEngine stores a borrowed GraphIndexManager reference; retain it
    // until after query_engine_ is destroyed.
    std::shared_ptr<GraphIndexManager> graph_mgr_;

    // Query engine for AQL execution
    std::unique_ptr<QueryEngine> query_engine_;
    
    // Prompt management for natural language queries
    std::unique_ptr<themis::prompt_engineering::PromptManager> prompt_mgr_;

    // Session state
    std::atomic<bool> initialized_{false};
    std::string client_info_;  // Protected by registry_mutex_; not per-session state.

    // AI Orchestrator reference (optional – set via attachOrchestrator())
    #ifdef THEMIS_ENABLE_LLM
    std::shared_ptr<themis::llm::AIOrchestrator> orchestrator_;
    #endif

    // ── AI Safety Layer — Schichten 1 & 2: DOG + HILG (ASL-4..6) ──────────
    // Docs: docs/de/security/ai_safety/AI_SAFETY_OPERATION_GUARD.md
    // Roadmap: src/security/ROADMAP.md § Phase 2

    struct PendingApproval {
        std::string operation_id;       ///< UUID (matches GuardDecision::operation_id)
        std::string ai_session_id;      ///< AI session that triggered the operation
        std::string requester_id;       ///< Verified network principal, if available
        // Request-time claims only; approval execution must revalidate them
        // before any tenant-scoped operation is enabled.
        std::string requester_tenant_id;
        std::vector<std::string> requester_groups;
        std::string requester_credential_revision_handle;
        std::string operation;          ///< Canonical entity operation: write or delete.
        std::string resource;           ///< Exact tenant/collection resource at request time.
        std::uint64_t handler_identity = 0; ///< Immutable registered handler binding.
        bool approval_bound_handler = false;
        bool        network_request = false;
        std::string tool_name;          ///< MCP tool name
        json        operation_args;     ///< Original, unmodified args
        ToolHandler handler;            ///< Handler bound when approval is requested
        std::string classification;     ///< "DESTRUCTIVE" or "CRITICAL"
        json        approval_response;  ///< Pre-built requires_approval JSON
        std::chrono::system_clock::time_point created_at;
        std::chrono::system_clock::time_point expires_at;
    };

    struct PendingApprovalState {
        // Request-time binding is immutable; only the one-shot claim state mutates.
        std::shared_ptr<const PendingApproval> binding;
        bool claimed = false;
    };

    static constexpr std::size_t kMaxPendingApprovals = 1024;
    static constexpr std::size_t kMaxApprovalArgumentsBytes = 65536;
    std::unordered_map<std::string, PendingApprovalState> pending_approvals_;
    mutable std::mutex pending_approvals_mutex_;

    struct ApprovalIdentity {
        std::string principal;
        std::string tenant_id;
        std::string credential_revision_handle;
    };

    std::unique_ptr<themis::security::AiOperationGuard> operation_guard_;

    std::shared_ptr<themis::utils::AuditLogger> audit_logger_;

    // ── HILG handler methods ───────────────────────────────────────────────

    std::optional<json> checkOperationGuard(
        const std::string& tool_name,
        const json&        args,
        const std::string& ai_session_id = "",
        const std::string& caller_role   = ""
    );

    /**
     * @brief Handle Ai Approve.
     * @param[in] operation_id Identifier of the operation.
     * @param[in] approved_by Non-empty identity from the caller's verified authorization.
     * @return Return value.
     */
    json handleAiApprove(const std::string& operation_id, const std::string& approved_by);
    /**
     * @brief Executes a tenant-bound approval using a trusted approver identity.
     * @param operation_id Existing pending approval identifier.
     * @param approver Middleware-issued principal, tenant, and credential revision.
     * @return Execution result; invalid, stale, cross-tenant, or replayed approvals
     *         fail closed and never invoke the entity service.
     * @note This internal path does not enable REST or network MCP execution.
     */
    json handleAiApprove(
        const std::string& operation_id,
        const ApprovalIdentity& approver);

    json handleAiApproveImpl(
        const std::string& operation_id,
        const std::string& approved_by,
        const ApprovalIdentity* approver);

    /**
     * @brief Handle Ai Deny.
     * @param[in] operation_id Identifier of the operation.
     * @param[in] denied_by Non-empty identity from the caller's verified authorization.
     * @return Return value.
     */
    json handleAiDeny(const std::string& operation_id, const std::string& denied_by);

    /**
     * @brief Handle Ai Pending Approvals.
     * @return Return value.
     */
    json handleAiPendingApprovals();

    /**
     * @brief Handle Ai Rollback.
     * @param[in] snapshot_id Identifier of the snapshot.
     * @return Return value.
     */
    json handleAiRollback(const std::string& snapshot_id, const std::string& operator_id);

    /**
     * @brief Tool Ai Cleanup Snapshots.
     * @param[in] args Input parameter.
     * @return Return value.
     */
    json toolAiCleanupSnapshots(const json& args);

    struct ExpiredApproval {
        std::string operation_id;
        std::string tool_name;
        std::string ai_session_id;
        std::string requester_id;
    };

    // Caller holds pending_approvals_mutex_; returned events are logged after unlocking.
    std::vector<ExpiredApproval> purgeExpiredApprovals();
    void logExpiredApprovals(const std::vector<ExpiredApproval>& expired);

    void logAiEvent(
        themis::utils::SecurityEventType type,
        const std::string&               tool_name,
        const std::string&               ai_session_id,
        const nlohmann::json&            details = {}
    );

private:
    int snapshot_retention_days_ = 7;   ///< ASL-9/11: from security.yaml
    int snapshot_max_total_gb_   = 100; ///< ASL-9/11: from security.yaml
};

class McpTransport {
public:
    /**
     * @brief Mcp Transport.
     * @return Return value.
     */
    virtual ~McpTransport() = default;

    /**
     * @brief Start.
     */
    virtual void start() = 0;
    /**
     * @brief Stop.
     */
    virtual void stop() = 0;
    /**
     * @brief Send.
     * @param[in] message Input parameter.
     */
    virtual void send(const json& message) = 0;
    
    void setMessageHandler(std::function<json(const json&)> handler) {
        message_handler_ = std::move(handler);
    }

protected:
    std::function<json(const json&)> message_handler_;
};

class StdioTransport : public McpTransport, public std::enable_shared_from_this<StdioTransport> {
    friend struct StdioTransportTestAccess;
public:
    explicit StdioTransport(asio::io_context& io_context, int buffer_size = 4096);
    ~StdioTransport() override;

    /**
     * @brief Start stdin processing. On Windows the transport must be shared-owned.
     * @note Windows pipe input is borrowed and must remain valid, synchronous,
     * byte-stream readable and exclusive to this transport until stop or EOF. Only one
     * StdioTransport can claim a Windows stdin pipe per process. Configure the
     * message handler before starting and keep the io_context alive longer
     * than the transport. Console/file and POSIX behavior is separate.
     * @throws std::logic_error On Windows, if the transport is not shared-owned.
     * @throws std::ios_base::failure On Windows, if stdout is unsupported or terminal.
     */
    void start() override;
    /**
     * @brief Stop input; on Windows invalidate the current pipe and output generation.
     * @note A line already selected for dispatch may invoke or finish its handler
     * after stop returns. Stop from that handler is allowed. A restarted pipe
     * poll runs after the old callback on the strand; its response and any
     * remaining bytes already read by the old callback are discarded.
     * On Windows, response frames are written by a bounded process-wide broker.
     * stop invalidates queued frames and waits up to 250 ms for cancellation;
     * this does not bound the duration of a Windows cancellation syscall.
     * A terminal write failure permanently closes this output.
     */
    void stop() override;
    /**
     * @brief Queue one JSON-RPC response for stdio output.
     * @param[in] message JSON-RPC response to serialize and enqueue.
     * @throws std::invalid_argument if its serialized frame exceeds 16 MiB.
     * @throws std::overflow_error if the process-wide output queue exceeds 64 MiB.
     * @throws std::ios_base::failure if process stdout is terminal.
     * @note On Windows, return confirms bounded-queue acceptance, not delivery.
     *       Frame or queue overflow permanently closes broker output. A later
     *       write failure is reported through diagnostics and makes subsequent
     *       sends fail. Stopping during an active write permanently closes
     *       broker output to prevent appending to a partial frame. Other stdout
     *       writers are not isolated. A concurrent stop/restart discards a
     *       send that captured the previous output generation.
     */
    void send(const json& message) override;
    [[nodiscard]] bool isRunning() const noexcept { return is_running_.load(std::memory_order_acquire); }

    // Bridge callback for exotic/embedded platforms that lack _WIN32, __unix__,
    // and __APPLE__ (STUB #65). When set, the injected function is called from
    // start() instead of the warn-only stub path, allowing platform-specific
    // async stdin reading to be wired in without changing preprocessor guards.
    // Passing nullptr reverts to the default warn-only behaviour.
    using StdioReadFn = std::function<void()>;
    /**
     * @brief Set Stdio Read Fn.
     * @param[in] fn Input parameter.
     */
    static void setStdioReadFn(StdioReadFn fn);

private:
    /**
     * @brief Read Stdin.
     */
    void readStdin();
    void handleInputLine(const std::string& line);
    json inputLineResponse(const std::string& line);
#ifdef _WIN32
    struct WindowsStdinState;
    void pollWindowsPipe(const std::shared_ptr<WindowsStdinState>& state);
    bool isCurrentWindowsStdin(const std::shared_ptr<WindowsStdinState>& state);
    void finishWindowsStdin(const std::shared_ptr<WindowsStdinState>& state);
#endif
    /**
     * @brief Write one response without interleaving other StdioTransport writes.
     * @param[in] data Serialized response and its newline.
     * @param[in] generation Output generation captured before serialization.
     * @note Other stdout writers are not synchronized by this transport.
     */
    void writeStdout(const std::string& data, std::uint64_t generation);

private:
    static constexpr std::size_t kMaxPipeLineBytes = 1024 * 1024;
    asio::io_context& io_context_;
    int buffer_size_;
    std::vector<char> read_buffer_;
    std::atomic<bool> is_running_{false};
#ifdef _WIN32
    std::uint64_t output_owner_id_{0};
    std::atomic<std::uint64_t> output_generation_{0};
    std::mutex stdin_mutex_;
    std::shared_ptr<WindowsStdinState> stdin_state_;
    asio::strand<asio::io_context::executor_type> stdin_strand_;
#endif
};

class SseTransport : public McpTransport, public std::enable_shared_from_this<SseTransport> {
public:
    explicit SseTransport(asio::io_context& io_context, int keepalive_ms = 30000);
    ~SseTransport() override;

    void start() override;
    void stop() override;
    void send(const json& message) override;

    /**
     * @brief Add Client.
     * @param[in] client_id Identifier of the client.
     */
    void addClient(const std::string& client_id);
    /**
     * @brief Remove Client.
     * @param[in] client_id Identifier of the client.
     */
    void removeClient(const std::string& client_id);
    /**
     * @brief Get Client Data.
     * @param[in] client_id Identifier of the client.
     * @return Return value.
     */
    std::string getClientData(const std::string& client_id);

private:
    /**
     * @brief Send Keepalive.
     */
    void sendKeepalive();
    /**
     * @brief Schedule Keepalive.
     */
    void scheduleKeepalive();

private:
    asio::io_context& io_context_;
    int keepalive_ms_;
    std::unordered_map<std::string, std::string> clients_; // client_id -> pending_data
    std::mutex clients_mutex_;
    asio::steady_timer keepalive_timer_;
    std::atomic<bool> is_running_{false};
};

class WebSocketTransport : public McpTransport, public std::enable_shared_from_this<WebSocketTransport> {
public:
    explicit WebSocketTransport(asio::io_context& io_context, int ping_interval_ms = 30000);
    ~WebSocketTransport() override;

    void start() override;
    void stop() override;
    void send(const json& message) override;
    
    /**
     * @brief Send To Session.
     * @param[in] session_id Identifier of the session.
     * @param[in] message Input parameter.
     */
    void sendToSession(const std::string& session_id, const json& message);

    /**
     * @brief Add Session.
     * @param[in] session_id Identifier of the session.
     */
    void addSession(const std::string& session_id);
    /**
     * @brief Remove Session.
     * @param[in] session_id Identifier of the session.
     */
    void removeSession(const std::string& session_id);
    /**
     * @brief Parse and dispatch one session message.
     * @param[in] session_id Target session; responses are queued only while active.
     * @param[in] message JSON-RPC message text.
     * @note Malformed JSON produces a parse error; handler exceptions produce
     *       an internal error with the valid request ID, except for notifications.
     *       Error details are logged, not returned to the client.
     */
    void handleMessage(const std::string& session_id, const std::string& message);
    /**
     * @brief Get Pending Messages.
     * @param[in] session_id Identifier of the session.
     * @return Return value.
     */
    std::vector<std::string> getPendingMessages(const std::string& session_id);

private:
    /**
     * @brief Send Ping.
     */
    void sendPing();
    /**
     * @brief Schedule Ping.
     */
    void schedulePing();
    
    struct SessionData {
        bool is_active = 0;
        std::queue<std::string> pending_messages;
    };

private:
    asio::io_context& io_context_;
    int ping_interval_ms_;
    std::unordered_map<std::string, SessionData> sessions_; // session_id -> session_data
    std::mutex sessions_mutex_;
    asio::steady_timer ping_timer_;
    std::atomic<bool> is_running_{false};
};

} // namespace server
} // namespace themis

#endif // THEMIS_ENABLE_MCP
