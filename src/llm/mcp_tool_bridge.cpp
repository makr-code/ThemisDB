/**
 * @file mcp_tool_bridge.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#if defined(THEMIS_ENABLE_MCP) && defined(THEMIS_ENABLE_LLM)

#include "llm/ai_orchestrator.h"
#include "server/mcp_server.h"
#include <spdlog/spdlog.h>

namespace themis::llm {

// ============================================================================
// McpToolBridge helpers
// ============================================================================

namespace {

/**
 * @brief Build Mcp Tool Call Request.
 * @param[in] tool_name Name of the tool.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Implements buildMcpToolCallRequest without additional internal calls.
 */
json buildMcpToolCallRequest(const std::string& tool_name, const json& args) {
    return {
        {"jsonrpc", "2.0"},
        {"id",      1},
        {"method",  "tools/call"},
        {"params",  {{"name", tool_name}, {"arguments", args}}}
    };
}

/**
 * @brief Extract Mcp Result.
 * @param[in] mcp_response Input parameter.
 * @return Return value.
 * @details Calls: contains().
 */
json extractMcpResult(const json& mcp_response) {
    if (mcp_response.contains("error")) {
        const auto& error = mcp_response["error"];
        return {{"error", error.is_object() && error.contains("message") && error["message"].is_string()
                              ? error["message"].get<std::string>()
                              : "MCP request failed"},
                {"mcp_error", error}};
    }
    if (mcp_response.contains("result")) {
        const auto& result = mcp_response["result"];
        if (result.is_object() && result.value("isError", false)) {
            return {{"error", "MCP tool execution failed"}, {"mcp_result", result}};
        }
        if (result.is_object() && result.contains("content") &&
            result["content"].is_array() && result["content"].size() == 1) {
            const auto& content = result["content"][0];
            if (content.is_object() && content.contains("type") &&
                content["type"].is_string() && content["type"] == "text" &&
                content.contains("text") && content["text"].is_string()) {
                const auto payload = json::parse(content["text"].get<std::string>(), nullptr, false);
                if (payload.is_object() && payload.contains("status") &&
                    payload["status"].is_string() && payload["status"] == "requires_approval") {
                    return {{"error", "MCP operation requires approval and has not been executed"},
                            {"error_code", "APPROVAL_REQUIRED"},
                            {"mcp_result", result}};
                }
            }
        }
        return result;
    }
    return {{"error", "MCP response has neither result nor error"}, {"mcp_response", mcp_response}};
}

} // namespace

/**
 * @brief ============================================================================ McpToolBridge::bridgeTools ============================================================================
 * @param[in,out] mcp Input/output parameter.
 * @param[in,out] registry Input/output parameter.
 * @param[in] prefix Input parameter.
 * @details Calls: json::object(), handleRequest(), contains(), spdlog::warn(), value(), empty(), registerTool(), buildMcpToolCallRequest().
 */

void McpToolBridge::bridgeTools(::themis::server::McpServer& mcp,
                                ToolRegistry&                 registry,
                                const std::string&            prefix) {
    // LIFETIME CONTRACT: The lambdas registered in `registry` capture `mcp` by
    // reference.  The caller MUST ensure that `mcp` outlives every ToolRegistry
    // that holds bridged handlers.  In practice, both McpServer and the
    // AIOrchestrator ToolRegistry are long-lived server objects that are
    // constructed together and destroyed together, so this is safe.
    // Retrieve the tool list from the MCP server by issuing a tools/list call.
    json list_req = {
        {"jsonrpc", "2.0"},
        {"id",      0},
        {"method",  "tools/list"},
        {"params",  json::object()}
    };

    json list_resp = mcp.handleRequest(list_req);

    json tools_array = {};
    if (list_resp.contains("result") && list_resp["result"].contains("tools")) {
        tools_array = list_resp["result"]["tools"];
    } else {
        spdlog::warn("[McpToolBridge] tools/list returned unexpected structure – no tools bridged");
        return;
    }

    int bridged = 0;
    for (const auto& t : tools_array) {
        const std::string name = t.value("name", "");
        if (name.empty()) {
          continue;
        }

        const std::string alias       = prefix + name;
        const std::string description = t.value("description", "");
        const json        schema      = t.value("inputSchema", json::object());

        ToolSpec spec;
        spec.name        = alias;
        spec.description = description;
        spec.args_schema = schema;
        spec.timeout_ms  = 10000;  // generous default for MCP round-trips

        // Capture by value to avoid dangling references in the lambda
        const std::string captured_name = name;
        registry.registerTool(spec,
            [&mcp, captured_name](const json& args, const ModeSpec&) -> json {
                const json req  = buildMcpToolCallRequest(captured_name, args);
                const json resp = mcp.handleRequest(req);
                return extractMcpResult(resp);
            });

        spdlog::debug("[McpToolBridge] Bridged MCP tool '{}' as '{}'", name, alias);
        ++bridged;
    }

    spdlog::info("[McpToolBridge] Bridged {} MCP tool(s) into ToolRegistry (prefix='{}')",
                 bridged, prefix);
}

/**
 * @brief ============================================================================ McpToolBridge::bridgeTool ============================================================================
 * @param[in,out] mcp Input/output parameter.
 * @param[in] tool_name Name of the tool.
 * @param[in,out] registry Input/output parameter.
 * @param[in] alias Input parameter.
 * @details Calls: empty(), registerTool(), buildMcpToolCallRequest(), handleRequest(), extractMcpResult(), spdlog::debug().
 */

void McpToolBridge::bridgeTool(::themis::server::McpServer& mcp,
                               const std::string&            tool_name,
                               ToolRegistry&                 registry,
                               const std::string&            alias) {
    // LIFETIME CONTRACT: see bridgeTools() – mcp must outlive the registry entry.
    const std::string effective_alias = alias.empty() ? tool_name : alias;

    ToolSpec spec;
    spec.name        = effective_alias;
    spec.description = "MCP tool '" + tool_name + "' (bridged from McpServer)";
    spec.timeout_ms  = 10000;

    const std::string captured_name = tool_name;
    registry.registerTool(spec,
        [&mcp, captured_name](const json& args, const ModeSpec&) -> json {
            const json req  = buildMcpToolCallRequest(captured_name, args);
            const json resp = mcp.handleRequest(req);
            return extractMcpResult(resp);
        });

    spdlog::debug("[McpToolBridge] Bridged single MCP tool '{}' as '{}'",
                  tool_name, effective_alias);
}

} // namespace themis::llm

#endif // THEMIS_ENABLE_MCP && THEMIS_ENABLE_LLM
