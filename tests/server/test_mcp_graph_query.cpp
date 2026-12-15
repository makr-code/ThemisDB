#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "metadata/schema_manager.h"
#include "server/mcp_server.h"
#include "mcp_test_access.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/audit_logger.h"
#ifdef THEMIS_ENABLE_LLM
#include "llm/ai_orchestrator.h"
#endif

#include <boost/asio.hpp>
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include "server/mcp_windows_stdout_cancel.h"
#endif

namespace themis::server {
struct StdioTransportTestAccess {
    static void handleLine(StdioTransport& transport, const std::string& line) {
        transport.handleInputLine(line);
    }
    static json responseForLine(StdioTransport& transport, const std::string& line) {
        return transport.inputLineResponse(line);
    }
#ifdef _WIN32
    static std::weak_ptr<void> stdinState(StdioTransport& transport) {
        std::lock_guard lock(transport.stdin_mutex_);
        return transport.stdin_state_;
    }
    static std::uint64_t outputGeneration(const StdioTransport& transport) {
        return transport.output_generation_.load(std::memory_order_acquire);
    }
    static void sendFrame(StdioTransport& transport, std::uint64_t generation,
                          const std::string& frame) {
        transport.writeStdout(frame, generation);
    }
#endif
};
}

namespace {

using json = nlohmann::json;

struct TestResources {
    std::filesystem::path database_path;
    std::shared_ptr<themis::RocksDBWrapper> database;
    std::shared_ptr<themis::server::McpServer> server;

    ~TestResources() {
        if (server) {
            server->stop();
        }
        if (database) {
            database->close();
        }
        std::error_code error;
        std::filesystem::remove_all(database_path, error);
    }
};

json invokeTool(themis::server::McpServer& server, const std::string& name, const json& args) {
    const auto response = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", args}}}
    });
    if (!response.contains("result")) {
        ADD_FAILURE() << response.dump();
        return json::object();
    }
    return json::parse(response["result"]["content"][0]["text"].get<std::string>());
}

TEST(McpStdioLoggingTest, RoutesDefaultStdoutSinkWithoutDroppingFileSinks) {
    struct DefaultLoggerRestore {
        std::shared_ptr<spdlog::logger> logger = spdlog::default_logger();
        ~DefaultLoggerRestore() {
            spdlog::set_default_logger(std::move(logger));
            spdlog::drop("mcp-stdio-stdout-test");
        }
    };

    std::shared_ptr<spdlog::logger> routed_logger;
    spdlog::sink_ptr expected_file_sink;
    std::filesystem::path log_path;
    {
        DefaultLoggerRestore restore;
        log_path = std::filesystem::temp_directory_path() /
                   ("mcp-stdio-routing-" +
                    std::to_string(std::chrono::steady_clock::now()
                                       .time_since_epoch().count()) +
                    ".log");
        expected_file_sink =
            std::make_shared<spdlog::sinks::basic_file_sink_mt>(log_path.string(), true);
        std::vector<spdlog::sink_ptr> original_sinks{
            std::make_shared<spdlog::sinks::stdout_color_sink_mt>(),
            expected_file_sink
        };
        auto stdout_logger = std::make_shared<spdlog::logger>(
            "mcp-stdio-stdout-test", original_sinks.begin(), original_sinks.end());
        spdlog::set_default_logger(stdout_logger);

        boost::asio::io_context io_context;
        themis::server::McpServer::Config config;
        config.enable_stdio = true;
        config.enable_sse = false;
        config.enable_websocket = false;
        auto server = std::make_shared<themis::server::McpServer>(io_context, config);
        routed_logger = spdlog::default_logger();
    }

    ASSERT_NE(routed_logger, nullptr);
    const auto& sinks = routed_logger->sinks();
    EXPECT_TRUE(std::any_of(sinks.begin(), sinks.end(), [](const auto& sink) {
        return static_cast<bool>(
            std::dynamic_pointer_cast<spdlog::sinks::stderr_color_sink_mt>(sink));
    }));
    EXPECT_FALSE(std::any_of(sinks.begin(), sinks.end(), [](const auto& sink) {
        return static_cast<bool>(
            std::dynamic_pointer_cast<spdlog::sinks::stdout_color_sink_mt>(sink));
    }));
    EXPECT_TRUE(std::any_of(sinks.begin(), sinks.end(), [&expected_file_sink](const auto& sink) {
        return sink == expected_file_sink;
    }));

    routed_logger.reset();
    expected_file_sink.reset();
    std::error_code error;
    std::filesystem::remove(log_path, error);
    EXPECT_FALSE(error);
}

TEST(McpRequestDispatchTest, UnavailableSchemaAndQueryAreNotReportedAsSuccess) {
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    themis::server::McpServer server(io_context, config);
    server.start();
    const auto validation = invokeTool(server, "schema_validate", {
        {"collection", "users"}, {"document", json::object()}
    });
    EXPECT_EQ(validation["error_code"], "SCHEMA_UNAVAILABLE");
    EXPECT_FALSE(validation.contains("valid"));
#ifdef THEMIS_ENABLE_LLM
    const auto query = invokeTool(server, "database_query_with_llm", {
        {"query", "MATCH (n) RETURN n"}, {"analysis_prompt", "Summarize"}
    });
    EXPECT_EQ(query["status"], "error");
    EXPECT_EQ(query["message"], "Database not attached or not open");
    EXPECT_FALSE(query.contains("analysis"));
#endif
}

TEST(McpRequestDispatchTest, MetadataDoesNotAdvertiseUnregisteredEntityTools) {
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    themis::server::McpServer server(io_context, config);
    server.start();

    const auto readMetadata = [&]() {
        const auto response = server.handleRequest({
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "resources/read"},
            {"params", {{"uri", "metadata://database"}}}
        });
        return json::parse(response.at("result").at("contents").at(0).at("text").get<std::string>());
    };
    const auto hasOperation = [](const json& metadata, const std::string& name) {
        const auto& operations = metadata.at("supported_operations");
        return std::find(operations.begin(), operations.end(), json(name)) != operations.end();
    };

    for (const auto* name : {"put_entity", "get_entity", "delete_entity", "create_index"}) {
        EXPECT_TRUE(hasOperation(readMetadata(), name)) << name;
        server.unregisterTool(name);
        EXPECT_FALSE(hasOperation(readMetadata(), name)) << name;
    }
    server.registerTool("get_entity", "test", json::object(),
                        [](const json&) { return json::object(); });
    EXPECT_TRUE(hasOperation(readMetadata(), "get_entity"));
}

TEST(McpRequestDispatchTest, SearchAndBoundQueriesDoNotReportUnavailableBackendsAsEmptyResults) {
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    themis::server::McpServer server(io_context, config);
    server.start();

    for (const auto* name : {"semantic_search", "hybrid_search", "rag_retrieve"}) {
        const auto result = invokeTool(server, name, {{"query", "example"}});
        EXPECT_EQ(result["status"], "error") << name;
        EXPECT_EQ(result["message"], "Database not attached or not open") << name;
        EXPECT_FALSE(result.contains("results")) << name;
        EXPECT_FALSE(result.contains("context_chunks")) << name;
    }
    for (const auto* name : {"list_indexes", "vector_index_list"}) {
        const auto indexes = invokeTool(server, name, json::object());
        EXPECT_EQ(indexes["status"], "error") << name;
        EXPECT_EQ(indexes["message"], "Database not attached or not open") << name;
    }

    for (const auto& bindings : {json{{"value", 1}}, json::array({1})}) {
        const auto result = invokeTool(server, "query", {
            {"query", "RETURN @value"}, {"bind_vars", bindings}
        });
        EXPECT_EQ(result["error_code"], "BIND_VARIABLES_UNSUPPORTED");
    }
    const auto empty_bindings = invokeTool(server, "query", {
        {"query", "RETURN 1"}, {"bind_vars", json::object()}
    });
    EXPECT_EQ(empty_bindings["message"], "Database not attached or not open");
}

TEST(McpRequestDispatchTest, PreservesRequestIdsAndReportsErrors) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);

    const auto ping = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", "ping-1"}, {"method", "ping"}
    });
    EXPECT_EQ(ping["id"], "ping-1");
    EXPECT_EQ(ping["result"], json::object());

    const auto unknown = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 42}, {"method", "unknown"}
    });
    EXPECT_EQ(unknown["id"], 42);
    EXPECT_EQ(unknown["error"]["code"], -32601);

    const auto invalid_params = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 7}, {"method", "ping"}, {"params", json::array()}
    });
    EXPECT_EQ(invalid_params["id"], 7);
    EXPECT_EQ(invalid_params["error"]["code"], -32602);

    const auto invalid_id = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", nullptr}, {"method", "ping"}
    });
    EXPECT_TRUE(invalid_id["id"].is_null());
    EXPECT_EQ(invalid_id["error"]["code"], -32600);
}

TEST(McpRequestDispatchTest, NotificationsProduceNoResponseOrToolExecution) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    bool called = false;
    server.registerTool("test", "test", json::object(),
                        [&called](const json&) { called = true; return json::object(); });

    EXPECT_TRUE(server.handleRequest({
        {"jsonrpc", "2.0"}, {"method", "notifications/initialized"}
    }).is_null());
    EXPECT_TRUE(server.handleRequest({
        {"jsonrpc", "2.0"}, {"method", "tools/call"},
        {"params", {{"name", "test"}, {"arguments", json::object()}}}
    }).is_null());
    EXPECT_FALSE(called);
}

TEST(McpRequestDispatchTest, InitializeDoesNotReusePreviousClientInformation) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    const auto request = [](int id, json params) {
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "initialize"},
                    {"params", std::move(params)}};
    };
    ASSERT_TRUE(server.handleRequest(request(1, {{"clientInfo", {{"name", "first"}}}}))
                    .contains("result"));
    EXPECT_EQ(themis::server::McpServerTestAccess::clientInfo(server), R"({"name":"first"})");
    ASSERT_TRUE(server.handleRequest(request(2, json::object())).contains("result"));
    EXPECT_TRUE(themis::server::McpServerTestAccess::clientInfo(server).empty());

    std::vector<std::future<json>> requests;
    for (int id = 0; id < 16; ++id) {
        requests.push_back(std::async(std::launch::async, [&server, &request, id] {
            return server.handleRequest(request(id, {{"clientInfo", {{"name", std::to_string(id)}}}}));
        }));
    }
    for (int id = 0; id < 16; ++id) {
        const auto response = requests[id].get();
        EXPECT_EQ(response["id"], id);
        EXPECT_TRUE(response.contains("result"));
    }
}

TEST(McpProtocolDispatchTest, DiscoveryAndInitializeVersionSelectionAreExplicit) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion",
         themis::server::McpServer::kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const auto request = [](std::string method, json params) {
        return json{{"jsonrpc", "2.0"}, {"id", "protocol-probe"},
                    {"method", std::move(method)}, {"params", std::move(params)}};
    };

    const auto discovery = server.handleProtocolRequest(
        request("server/discover", {{"_meta", metadata}}));
    ASSERT_TRUE(discovery.contains("result")) << discovery.dump();
    ASSERT_EQ(discovery["result"]["supportedVersions"].size(), 1);
    EXPECT_EQ(discovery["result"]["supportedVersions"][0],
              themis::server::McpServer::kProtocolVersion);

    auto unsupported_metadata = metadata;
    unsupported_metadata["io.modelcontextprotocol/protocolVersion"] = "2025-11-25";
    const auto unsupported = server.handleProtocolRequest(
        request("ping", {{"_meta", unsupported_metadata}}));
    ASSERT_TRUE(unsupported.contains("error")) << unsupported.dump();
    EXPECT_EQ(unsupported["error"]["code"], -32022);
    EXPECT_EQ(unsupported["error"]["data"]["supported"],
              json::array({themis::server::McpServer::kProtocolVersion}));
    EXPECT_EQ(unsupported["error"]["data"]["requested"], "2025-11-25");

    const auto initialize = server.handleProtocolRequest(
        request("initialize", {{"clientInfo", {{"name", "legacy-client"}}}}));
    ASSERT_TRUE(initialize.contains("error")) << initialize.dump();
    EXPECT_EQ(initialize["error"]["code"], -32601);
    EXPECT_EQ(initialize["error"]["data"]["supported"],
              json::array({themis::server::McpServer::kProtocolVersion}));
}

TEST(McpRequestDispatchTest, ValidatesToolArgumentsBeforeInvokingHandler) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    bool called = false;
    server.registerTool("test", "test", json::object(),
                        [&called](const json&) { called = true; return json::object(); });

    const auto invalid = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", "test"}, {"arguments", json::array({1})}}}
    });
    EXPECT_EQ(invalid["id"], 1);
    EXPECT_EQ(invalid["error"]["code"], -32602);
    EXPECT_FALSE(called);

    const auto valid = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
        {"params", {{"name", "test"}, {"arguments", json::object()}}}
    });
    EXPECT_EQ(valid["id"], 2);
    EXPECT_TRUE(valid.contains("result"));
    EXPECT_TRUE(called);
}

TEST(McpRequestDispatchTest, ResourceAndPromptHandlersCanUnregisterThemselves) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    server.registerResource("test://resource", "test", "application/json",
        [&server](const std::string& uri) -> json {
            server.unregisterResource(uri);
            return {{"value", 42}};
        });
    server.registerPrompt("test", "test", json::array(),
        [&server](const std::string& name, const json&) -> json {
            server.unregisterPrompt(name);
            return json::array({{{"role", "user"}, {"content", "hello"}}});
        });

    const auto resource = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "resources/read"},
        {"params", {{"uri", "test://resource"}}}
    });
    ASSERT_TRUE(resource.contains("result")) << resource.dump();
    EXPECT_EQ(resource["result"]["contents"][0]["mimeType"], "application/json");
    const auto prompt = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "prompts/get"},
        {"params", {{"name", "test"}, {"arguments", json::object()}}}
    });
    ASSERT_TRUE(prompt.contains("result")) << prompt.dump();
    EXPECT_EQ(prompt["result"]["messages"][0]["role"], "user");
    EXPECT_EQ(server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 3}, {"method", "resources/read"},
        {"params", {{"uri", "test://resource"}}}
    })["error"]["code"], -32602);
    EXPECT_EQ(server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 4}, {"method", "prompts/get"},
        {"params", {{"name", "test"}}}
    })["error"]["code"], -32602);
}

TEST(McpRequestDispatchTest, RejectsInvalidResourceAndPromptParameters) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    server.registerPrompt("test", "test", json::array(),
        [](const std::string&, const json&) { return json::array(); });
    for (const auto& request : {
             json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "resources/read"},
                  {"params", {{"uri", 42}}}},
             json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "prompts/get"},
                  {"params", {{"name", 42}}}},
             json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "prompts/get"},
                  {"params", {{"name", "test"}, {"arguments", json::array()}}}}}) {
        EXPECT_EQ(server.handleRequest(request)["error"]["code"], -32602);
    }
}

TEST(McpRequestDispatchTest, ToolFailuresAreMarkedInTheMcpResult) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    server.registerTool("test", "test", json::object(), [](const json& args) -> json {
        if (args["kind"] == "exception") {
            throw std::runtime_error("failure");
        }
        if (args["kind"] == "status") {
            return {{"status", "error"}, {"message", "failure"}};
        }
        if (args["kind"] == "field") {
            return {{"error", "failure"}};
        }
        return {{"status", "requires_approval"}, {"error", nullptr}};
    });

    for (const auto* kind : {"exception", "status", "field", "approval"}) {
        const auto response = server.handleRequest({
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"name", "test"}, {"arguments", {{"kind", kind}}}}}
        });
        ASSERT_TRUE(response.contains("result")) << response.dump();
        EXPECT_EQ(response["result"]["isError"], std::string(kind) != "approval") << kind;
        EXPECT_FALSE(response["result"]["content"].empty());
    }
}

TEST(McpRequestDispatchTest, HandlerExceptionsDoNotExposeInternalDetails) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    server.registerTool("failure", "test", json::object(),
        [](const json&) -> json { throw std::runtime_error("private exception detail"); });
    server.registerResource("test://failure", "test", "application/json",
        [](const std::string&) -> json { throw std::runtime_error("private exception detail"); });
    server.registerPrompt("failure", "test", json::array(),
        [](const std::string&, const json&) -> json { throw std::runtime_error("private exception detail"); });

    const auto tool = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", "failure"}}}
    });
    EXPECT_EQ(tool["id"], 1);
    EXPECT_TRUE(tool["result"]["isError"]);
    EXPECT_EQ(tool["result"]["content"][0]["text"], "Tool execution failed");
    const auto resource = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "resources/read"},
        {"params", {{"uri", "test://failure"}}}
    });
    EXPECT_EQ(resource["id"], 2);
    EXPECT_EQ(resource["error"]["code"], -32000);
    EXPECT_EQ(resource["error"]["message"], "Resource read failed");
    const auto prompt = server.handleRequest({
        {"jsonrpc", "2.0"}, {"id", 3}, {"method", "prompts/get"},
        {"params", {{"name", "failure"}}}
    });
    EXPECT_EQ(prompt["id"], 3);
    EXPECT_EQ(prompt["error"]["code"], -32000);
    EXPECT_EQ(prompt["error"]["message"], "Prompt execution failed");
}

TEST(McpRequestDispatchTest, WebSocketDoesNotQueueNotificationResponses) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    auto transport = std::make_shared<themis::server::WebSocketTransport>(io_context);
    transport->setMessageHandler([&server](const json& message) {
        return server.handleRequest(message);
    });
    transport->start();
    transport->addSession("test");
    transport->handleMessage("test", R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
    EXPECT_TRUE(transport->getPendingMessages("test").empty());
    transport->handleMessage("test", R"({"jsonrpc":"2.0","id":9,"method":"ping"})");
    const auto messages = transport->getPendingMessages("test");
    ASSERT_EQ(messages.size(), 1);
    EXPECT_EQ(json::parse(messages[0])["id"], 9);
    transport->stop();
}

TEST(McpRequestDispatchTest, TransportStartRequiresSharedServerOwnership) {
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = true;
    themis::server::McpServer server(io_context, config);
    EXPECT_THROW(server.start(), std::logic_error);
    EXPECT_FALSE(server.isRunning());
    EXPECT_EQ(server.getWebSocketTransport(), nullptr);
}

TEST(McpRequestDispatchTest, OwnedWebSocketDoesNotInvokeRegisteredHandlers) {
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = true;
    auto server = std::make_shared<themis::server::McpServer>(io_context, config);
    server->start();
    int calls = 0;
    server->registerTool("slow", "test", json::object(),
        [&calls](const json&) -> json {
            ++calls;
            return {{"status", "success"}};
        });
    auto transport = std::static_pointer_cast<themis::server::WebSocketTransport>(
        server->getWebSocketTransport());
    transport->addSession("test");
    transport->handleMessage("test",
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"slow"}})");
    const auto messages = transport->getPendingMessages("test");
    ASSERT_EQ(messages.size(), 1);
    EXPECT_EQ(json::parse(messages[0])["error"]["code"], -32602);
    EXPECT_EQ(calls, 0);
}

TEST(McpRequestDispatchTest, OwnedStdioStillInvokesRegisteredHandlers) {
    struct LoggerRestore {
        std::shared_ptr<spdlog::logger> logger = spdlog::default_logger();
        ~LoggerRestore() { spdlog::set_default_logger(std::move(logger)); }
    } restore;
    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = true;
    config.enable_sse = false;
    config.enable_websocket = false;
    auto server = std::make_shared<themis::server::McpServer>(io_context, config);
    server->start();
    int calls = 0;
    server->registerTool("stdio-probe", "test", json::object(),
        [&calls](const json&) -> json {
            ++calls;
            return {{"status", "success"}};
        });
    auto transport = std::static_pointer_cast<themis::server::StdioTransport>(
        server->getStdioTransport());
    ASSERT_NE(transport, nullptr);
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion",
         themis::server::McpServer::kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const auto discovery = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, json{
            {"jsonrpc", "2.0"}, {"id", "stdio-discovery"},
            {"method", "server/discover"}, {"params", {{"_meta", metadata}}}
        }.dump());
    ASSERT_TRUE(discovery.contains("result")) << discovery.dump();
    EXPECT_EQ(discovery["result"]["supportedVersions"],
              json::array({themis::server::McpServer::kProtocolVersion}));

    const auto initialize = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","id":"stdio-initialize","method":"initialize"})");
    ASSERT_TRUE(initialize.contains("error")) << initialize.dump();
    EXPECT_EQ(initialize["error"]["code"], -32601);
    EXPECT_EQ(initialize["error"]["data"]["supported"],
              json::array({themis::server::McpServer::kProtocolVersion}));

    auto unsupported_metadata = metadata;
    unsupported_metadata["io.modelcontextprotocol/protocolVersion"] = "2025-11-25";
    const auto unsupported = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, json{
            {"jsonrpc", "2.0"}, {"id", "stdio-version"},
            {"method", "ping"}, {"params", {{"_meta", unsupported_metadata}}}
        }.dump());
    ASSERT_TRUE(unsupported.contains("error")) << unsupported.dump();
    EXPECT_EQ(unsupported["error"]["code"], -32022);
    EXPECT_EQ(unsupported["error"]["data"]["supported"],
              json::array({themis::server::McpServer::kProtocolVersion}));
    EXPECT_EQ(unsupported["error"]["data"]["requested"], "2025-11-25");

    const auto response = themis::server::StdioTransportTestAccess::responseForLine(
        *transport,
        json{
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", "stdio-probe"}}}
        }.dump());
    EXPECT_EQ(response["result"]["isError"], false) << response.dump();
    EXPECT_EQ(calls, 1);
    server->stop();
}

TEST(McpRequestDispatchTest, StdioNodePropertiesUsesCanonicalGraphLookup) {
    struct LoggerRestore {
        std::shared_ptr<spdlog::logger> logger = spdlog::default_logger();
        ~LoggerRestore() { spdlog::set_default_logger(std::move(logger)); }
    } restore;

    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = true;
    config.enable_sse = false;
    config.enable_websocket = false;
    auto server = std::make_shared<themis::server::McpServer>(io_context, config);
    auto database_path = std::filesystem::temp_directory_path() /
        ("themis_mcp_stdio_kg_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = database_path.string();
    auto database = std::make_shared<themis::RocksDBWrapper>(db_config);
    struct Cleanup {
        std::shared_ptr<themis::server::McpServer>& server;
        std::shared_ptr<themis::RocksDBWrapper>& database;
        std::filesystem::path& path;
        ~Cleanup() {
            if (server) server->stop();
            if (database) database->close();
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{server, database, database_path};

    ASSERT_TRUE(database->open());
    const auto node = themis::BaseEntity::fromFields(
        "stdio/vertex", {{"label", std::string("stdio graph vertex")}});
    ASSERT_TRUE(database->put(
        themis::KeySchema::makeGraphNodeKey("stdio/vertex"), node.serialize()));
    server->start();
    server->attachDatabase(database);

    auto transport = std::static_pointer_cast<themis::server::StdioTransport>(
        server->getStdioTransport());
    ASSERT_NE(transport, nullptr);
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion",
         themis::server::McpServer::kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const auto response = themis::server::StdioTransportTestAccess::responseForLine(
        *transport,
        json{
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", "kg_node_properties"},
                        {"arguments", {{"node_id", "stdio/vertex"}}}}}
        }.dump());
    ASSERT_TRUE(response.contains("result")) << response.dump();
    const auto properties = json::parse(
        response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(properties["status"], "success");
    EXPECT_EQ(properties["properties"]["label"], "stdio graph vertex");

    const auto unsupported_collection =
        themis::server::StdioTransportTestAccess::responseForLine(
            *transport,
            json{
                {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
                {"params", {{"_meta", metadata}, {"name", "kg_node_properties"},
                            {"arguments", {
                                {"node_id", "stdio/vertex"},
                                {"collection", "users"}}}}}
            }.dump());
    ASSERT_TRUE(unsupported_collection.contains("result"))
        << unsupported_collection.dump();
    const auto collection_error = json::parse(
        unsupported_collection["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(collection_error["error_code"], "COLLECTION_SCOPE_UNSUPPORTED");
}

TEST(McpRequestDispatchTest, WebSocketDistinguishesParseAndHandlerErrors) {
    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::WebSocketTransport>(io_context);
    transport->setMessageHandler([](const json&) -> json {
        throw std::runtime_error("private handler detail");
    });
    transport->start();
    transport->addSession("test");
    transport->handleMessage("test", "{invalid");
    transport->handleMessage("test", R"({"jsonrpc":"2.0","id":"request-1","method":"ping"})");
    transport->handleMessage("test", R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
    transport->handleMessage("test", R"({"jsonrpc":"2.0","id":[],"method":"ping"})");

    const auto messages = transport->getPendingMessages("test");
    ASSERT_EQ(messages.size(), 3);
    const auto parse_error = json::parse(messages[0]);
    EXPECT_EQ(parse_error["error"]["code"], -32700);
    EXPECT_TRUE(parse_error["id"].is_null());
    const auto handler_error = json::parse(messages[1]);
    EXPECT_EQ(handler_error["error"]["code"], -32603);
    EXPECT_EQ(handler_error["id"], "request-1");
    EXPECT_EQ(handler_error["error"]["message"], "Internal error");
    const auto invalid_id_error = json::parse(messages[2]);
    EXPECT_EQ(invalid_id_error["error"]["code"], -32603);
    EXPECT_TRUE(invalid_id_error["id"].is_null());
    transport->stop();
}

TEST(McpRequestDispatchTest, StdioParseErrorDoesNotPoisonNextLine) {
    boost::asio::io_context io_context;
    themis::server::McpServer server(io_context);
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    transport->setMessageHandler([&server](const json& message) {
        return server.handleRequest(message);
    });

    const auto error = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, "{invalid");
    EXPECT_EQ(error["error"]["code"], -32700);
    EXPECT_TRUE(error["id"].is_null());
    EXPECT_TRUE(themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","method":"notifications/initialized"})").is_null());
    const auto ping = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","id":9,"method":"ping"})");
    EXPECT_EQ(ping["id"], 9);
    EXPECT_EQ(ping["result"], json::object());
}

TEST(McpRequestDispatchTest, StdioRecoversFromParseAndHandlerExceptions) {
    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    transport->setMessageHandler([](const json& request) -> json {
        if (request.value("method", "") == "fail") {
            throw std::runtime_error("private handler detail");
        }
        return {{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", json::object()}};
    });

    const auto parse_error = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"id":1e9999})");
    EXPECT_EQ(parse_error["error"]["code"], -32700);
    EXPECT_TRUE(parse_error["id"].is_null());
    const auto handler_error = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","id":"request-1","method":"fail"})");
    EXPECT_EQ(handler_error["error"]["code"], -32603);
    EXPECT_EQ(handler_error["id"], "request-1");
    EXPECT_EQ(handler_error["error"]["message"], "Internal error");
    EXPECT_TRUE(themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","method":"fail"})").is_null());
    const auto ping = themis::server::StdioTransportTestAccess::responseForLine(
        *transport, R"({"jsonrpc":"2.0","id":9,"method":"ping"})");
    EXPECT_EQ(ping["id"], 9);
    EXPECT_EQ(ping["result"], json::object());
}

TEST(McpRequestDispatchTest, ConcurrentStdioResponsesRemainCompleteLines) {
#ifdef _WIN32
    GTEST_SKIP() << "Windows stdio output is covered by the real-pipe subprocess test";
#endif
    boost::asio::io_context io_context;
    auto first = std::make_shared<themis::server::StdioTransport>(io_context);
    auto second = std::make_shared<themis::server::StdioTransport>(io_context);
    first->start();
    second->start();
    ASSERT_TRUE(first->isRunning());
    ASSERT_TRUE(second->isRunning());

    constexpr int thread_count = 8;
    constexpr int messages_per_thread = 40;
    const std::string payload(4096, 'x');
    std::ostringstream output;
    {
        struct RestoreOutput {
            std::streambuf* previous;
            ~RestoreOutput() { std::cout.rdbuf(previous); }
        } restore{std::cout.rdbuf(output.rdbuf())};
        std::barrier start(thread_count);
        std::vector<std::future<void>> writers;
        for (int thread = 0; thread < thread_count; ++thread) {
            writers.push_back(std::async(std::launch::async, [&, thread] {
                start.arrive_and_wait();
                auto& transport = thread % 2 == 0 ? first : second;
                for (int message = 0; message < messages_per_thread; ++message) {
                    transport->send({{"id", thread * messages_per_thread + message},
                                     {"payload", payload}});
                }
            }));
        }
        for (auto& writer : writers) {
            writer.get();
        }
    }

    std::istringstream input(output.str());
    std::vector<bool> seen(thread_count * messages_per_thread, false);
    std::string line;
    int count = 0;
    while (std::getline(input, line)) {
        json response;
        ASSERT_NO_THROW(response = json::parse(line));
        ASSERT_TRUE(response.contains("id"));
        ASSERT_TRUE(response["id"].is_number_integer());
        const auto id = response["id"].get<int>();
        ASSERT_GE(id, 0);
        ASSERT_LT(id, static_cast<int>(seen.size()));
        EXPECT_FALSE(seen[id]);
        seen[id] = true;
        EXPECT_EQ(response["payload"], payload);
        ++count;
    }
    EXPECT_EQ(count, thread_count * messages_per_thread);
    first->stop();
    second->stop();
}

#ifdef _WIN32
// Subprocess-only: stdout and stdin are real pipes, including stdin EOF.
TEST(McpStdioBackpressureProbe, DISABLED_NormalFramesAndEof) {
    char name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", name, sizeof(name)), 0u);
    const HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, name);
    ASSERT_NE(event, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->setMessageHandler([](const json& request) -> json {
        return {{"id", request["id"]}, {"result", "ok"}};
    });
    transport->start();
    ASSERT_TRUE(transport->isRunning());
    notify("READY\n");
    io.run();
    EXPECT_FALSE(transport->isRunning());
    notify("EOF\n");
    const auto signaled = WaitForSingleObject(event, 15000);
    CloseHandle(event);
    EXPECT_EQ(signaled, WAIT_OBJECT_0);
}

TEST(McpStdioBackpressureProbe, DISABLED_UnsupportedStdoutHandleFailsStart) {
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    const HANDLE original_output = GetStdHandle(STD_OUTPUT_HANDLE);
    ASSERT_NE(original_output, nullptr);
    ASSERT_NE(original_output, INVALID_HANDLE_VALUE);
    const HANDLE unsupported_output = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(unsupported_output, nullptr);
    struct OutputRestore {
        HANDLE original;
        HANDLE unsupported;
        ~OutputRestore() {
            SetStdHandle(STD_OUTPUT_HANDLE, original);
            if (unsupported) CloseHandle(unsupported);
        }
    } restore{original_output, unsupported_output};

    notify("READY\n");
    ASSERT_TRUE(SetStdHandle(STD_OUTPUT_HANDLE, unsupported_output));
    boost::asio::io_context io;
    auto invalid_transport = std::make_shared<themis::server::StdioTransport>(io);
    EXPECT_THROW(invalid_transport->start(), std::ios_base::failure);
    EXPECT_FALSE(invalid_transport->isRunning());

    ASSERT_TRUE(SetStdHandle(STD_OUTPUT_HANDLE, original_output));
    auto valid_transport = std::make_shared<themis::server::StdioTransport>(io);
    EXPECT_NO_THROW(valid_transport->start());
    EXPECT_TRUE(valid_transport->isRunning());
    valid_transport->stop();
    notify("UNSUPPORTED_REJECTED\n");
}

TEST(McpStdioBackpressureProbe, DISABLED_ConsoleStdoutHandleStarts) {
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    const HANDLE original_output = GetStdHandle(STD_OUTPUT_HANDLE);
    ASSERT_NE(original_output, nullptr);
    ASSERT_NE(original_output, INVALID_HANDLE_VALUE);
    notify("READY\n");

    const HANDLE console_output = CreateFileW(
        L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (console_output == INVALID_HANDLE_VALUE) {
        notify("CONSOLE_UNAVAILABLE\n");
        GTEST_SKIP() << "CONOUT$ is unavailable in this process";
    }
    struct OutputRestore {
        HANDLE original;
        HANDLE replacement;
        ~OutputRestore() {
            SetStdHandle(STD_OUTPUT_HANDLE, original);
            if (replacement != INVALID_HANDLE_VALUE) CloseHandle(replacement);
        }
    } restore{original_output, console_output};

    ASSERT_EQ(GetFileType(console_output), FILE_TYPE_CHAR);
    ASSERT_TRUE(SetStdHandle(STD_OUTPUT_HANDLE, console_output));
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    EXPECT_NO_THROW(transport->start());
    EXPECT_TRUE(transport->isRunning());
    transport->stop();
    EXPECT_FALSE(transport->isRunning());
    notify("CONSOLE_ACCEPTED\n");
}

TEST(McpStdioBackpressureProbe, DISABLED_DiskStdoutHandleStarts) {
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    const HANDLE original_output = GetStdHandle(STD_OUTPUT_HANDLE);
    ASSERT_NE(original_output, nullptr);
    ASSERT_NE(original_output, INVALID_HANDLE_VALUE);
    wchar_t temporary_directory[MAX_PATH] = {};
    const DWORD directory_length = GetTempPathW(MAX_PATH, temporary_directory);
    ASSERT_GT(directory_length, 0u);
    ASSERT_LT(directory_length, static_cast<DWORD>(MAX_PATH));
    wchar_t temporary_file[MAX_PATH] = {};
    ASSERT_NE(GetTempFileNameW(temporary_directory, L"mcp", 0, temporary_file), 0u);
    struct OutputRestore {
        HANDLE original;
        HANDLE replacement = INVALID_HANDLE_VALUE;
        const wchar_t* temporary_file;
        ~OutputRestore() {
            SetStdHandle(STD_OUTPUT_HANDLE, original);
            if (replacement != INVALID_HANDLE_VALUE) CloseHandle(replacement);
            if (temporary_file && temporary_file[0] != L'\0') DeleteFileW(temporary_file);
        }
    } restore{original_output, INVALID_HANDLE_VALUE, temporary_file};
    notify("READY\n");

    restore.replacement = CreateFileW(
        temporary_file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(restore.replacement, INVALID_HANDLE_VALUE);
    ASSERT_EQ(GetFileType(restore.replacement), FILE_TYPE_DISK);
    ASSERT_TRUE(SetStdHandle(STD_OUTPUT_HANDLE, restore.replacement));
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    EXPECT_NO_THROW(transport->start());
    EXPECT_TRUE(transport->isRunning());
    transport->stop();
    EXPECT_FALSE(transport->isRunning());
    notify("DISK_ACCEPTED\n");
}

// Subprocess-only: the parent closes a real, partially written stdout pipe.
TEST(McpStdioBackpressureProbe, DISABLED_FailedFramePoisonsOutput) {
    char name[256] = {};
    char stop_name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", name, sizeof(name)), 0u);
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_STOP_EVENT", stop_name, sizeof(stop_name)), 0u);
    const HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, name);
    const HANDLE stop_event = OpenEventA(SYNCHRONIZE, FALSE, stop_name);
    ASSERT_NE(event, nullptr);
    ASSERT_NE(stop_event, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    boost::asio::io_context io;
    auto first = std::make_shared<themis::server::StdioTransport>(io);
    auto second = std::make_shared<themis::server::StdioTransport>(io);
    first->start();
    ASSERT_TRUE(first->isRunning());
    notify("READY\n");
    const auto signaled = WaitForSingleObject(event, 15000);
    CloseHandle(event);
    ASSERT_EQ(signaled, WAIT_OBJECT_0);
    EXPECT_NO_THROW(first->send({{"id", 1}, {"payload", std::string(8 * 1024 * 1024, 'x')}}));
    notify("WRITE_QUEUED\n");
    const auto stop_signaled = WaitForSingleObject(stop_event, 15000);
    first->stop();
    ASSERT_EQ(stop_signaled, WAIT_OBJECT_0);
    notify("WRITE_FAILED\n");
    EXPECT_THROW(second->start(), std::ios_base::failure);
    EXPECT_FALSE(second->isRunning());
    second->stop();
    notify("POISON_CHECKED\n");
    CloseHandle(stop_event);
}

TEST(McpStdioBackpressureProbe, DISABLED_ConcurrentFrames) {
    char name[256] = {};
    char stop_name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", name, sizeof(name)), 0u);
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_STOP_EVENT", stop_name, sizeof(stop_name)), 0u);
    const HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, name);
    const HANDLE stop_event = OpenEventA(SYNCHRONIZE, FALSE, stop_name);
    ASSERT_NE(event, nullptr);
    ASSERT_NE(stop_event, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };

    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->start();
    ASSERT_TRUE(transport->isRunning());
    notify("READY\n");
    const auto write_signaled = WaitForSingleObject(event, 15000);
    ASSERT_EQ(write_signaled, WAIT_OBJECT_0);
    constexpr int thread_count = 8;
    constexpr int messages_per_thread = 40;
    std::vector<std::thread> writers;
    writers.reserve(thread_count);
    for (int thread = 0; thread < thread_count; ++thread) {
        writers.emplace_back([transport, thread] {
            for (int message = 0; message < messages_per_thread; ++message) {
                transport->send({{"id", thread * messages_per_thread + message},
                                 {"payload", std::string(4096, 'x')}});
            }
        });
    }
    for (auto& writer : writers) writer.join();
    notify("FRAMES_QUEUED\n");
    const auto stop_signaled = WaitForSingleObject(stop_event, 15000);
    CloseHandle(event);
    CloseHandle(stop_event);
    transport->stop();
    EXPECT_EQ(stop_signaled, WAIT_OBJECT_0);
}

// Subprocess-only: submit an old generation after a nonterminal restart.
TEST(McpStdioBackpressureProbe, DISABLED_StaleGenerationIsDiscarded) {
    char name[256] = {};
    char stop_name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", name, sizeof(name)), 0u);
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_STOP_EVENT", stop_name, sizeof(stop_name)), 0u);
    const HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, name);
    const HANDLE stop_event = OpenEventA(SYNCHRONIZE, FALSE, stop_name);
    ASSERT_NE(event, nullptr);
    ASSERT_NE(stop_event, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->start();
    const auto old_generation = themis::server::StdioTransportTestAccess::outputGeneration(*transport);
    ASSERT_NE(old_generation, 0u);
    transport->stop();
    transport->start();
    ASSERT_TRUE(transport->isRunning());
    ASSERT_NE(old_generation, themis::server::StdioTransportTestAccess::outputGeneration(*transport));
    notify("READY\n");
    ASSERT_EQ(WaitForSingleObject(event, 15000), WAIT_OBJECT_0);
    themis::server::StdioTransportTestAccess::sendFrame(
        *transport, old_generation, "{\"id\":1}\n");
    transport->send({{"id", 2}});
    notify("GENERATION_QUEUED\n");
    EXPECT_EQ(WaitForSingleObject(stop_event, 15000), WAIT_OBJECT_0);
    transport->stop();
    CloseHandle(event);
    CloseHandle(stop_event);
}

TEST(McpStdioBackpressureProbe, DISABLED_QueueOverflowPoisonsOutput) {
    char name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", name, sizeof(name)), 0u);
    const HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, name);
    ASSERT_NE(event, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };

    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->start();
    ASSERT_TRUE(transport->isRunning());
    notify("READY\n");
    const auto signaled = WaitForSingleObject(event, 15000);
    CloseHandle(event);
    ASSERT_EQ(signaled, WAIT_OBJECT_0);

    const std::string payload(8 * 1024 * 1024, 'x');
    bool overflow_rejected = false;
    for (int i = 0; i < 16 && !overflow_rejected; ++i) {
        try {
            transport->send({{"id", i}, {"payload", payload}});
        } catch (const std::overflow_error&) {
            overflow_rejected = true;
        }
    }
    EXPECT_TRUE(overflow_rejected);
    EXPECT_THROW(transport->send({{"id", 100}}), std::ios_base::failure);
    notify("QUEUE_OVERFLOW_REJECTED\n");
    notify("POISON_CHECKED\n");
}

// Child half of test_mcp_stdio_backpressure.py. Disabled in normal GTest runs:
// the parent intentionally fills stdout, controls the events and enforces a
// process timeout before releasing its own pipe.
TEST(McpStdioBackpressureProbe, DISABLED_BlockedStdout) {
    char write_event_name[256] = {};
    char stop_event_name[256] = {};
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_WRITE_EVENT", write_event_name,
                                      sizeof(write_event_name)), 0u);
    ASSERT_GT(GetEnvironmentVariableA("THEMIS_MCP_STOP_EVENT", stop_event_name,
                                      sizeof(stop_event_name)), 0u);
    struct Event {
        HANDLE handle;
        ~Event() { if (handle) CloseHandle(handle); }
    } write_event{OpenEventA(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, write_event_name)},
      stop_event{OpenEventA(SYNCHRONIZE, FALSE, stop_event_name)};
    ASSERT_NE(write_event.handle, nullptr);
    ASSERT_NE(stop_event.handle, nullptr);
    const auto notify = [](const char* text) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(std::strlen(text)),
                  &written, nullptr);
    };

    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->setMessageHandler([&](const json&) -> json {
        notify("HANDLER_ENTERED\n");
        if (WaitForSingleObject(write_event.handle, 15000) != WAIT_OBJECT_0) {
            notify("WRITE_EVENT_TIMEOUT\n");
            return nullptr;
        }
        return {{"id", 1}, {"payload", std::string(8 * 1024 * 1024, 'x')}};
    });
    transport->start();
    ASSERT_TRUE(transport->isRunning());
    std::thread reader([&] {
        try {
            io.run();
        } catch (const std::ios_base::failure&) {
            notify("IO_FAILURE\n");
        }
    });
    const auto stop_signal = WaitForSingleObject(stop_event.handle, 15000);
    std::thread starter;
    if (stop_signal == WAIT_OBJECT_0) {
        notify("START_BEGIN\n");
        starter = std::thread([&] {
            try {
                transport->start();
                notify("START_RETURN\n");
            } catch (const std::ios_base::failure&) {
                notify("START_REJECTED\n");
            }
        });
        notify("STOP_BEGIN\n");
    } else {
        notify("STOP_EVENT_TIMEOUT\n");
    }
    const auto stop_started = std::chrono::steady_clock::now();
    transport->stop();
    const auto stop_duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - stop_started);
    EXPECT_LE(stop_duration.count(), 500);
    notify("STOP_RETURN\n");
    if (starter.joinable()) starter.join();
    auto later = std::make_shared<themis::server::StdioTransport>(io);
    EXPECT_THROW(later->start(), std::ios_base::failure);
    EXPECT_FALSE(later->isRunning());
    EXPECT_THROW(themis::server::StdioTransportTestAccess::sendFrame(
                     *later, 0, "{\"id\":2}\n"), std::ios_base::failure);
    ASSERT_TRUE(ResetEvent(write_event.handle));
    notify("DRAIN_READY\n");
    EXPECT_EQ(WaitForSingleObject(write_event.handle, 15000), WAIT_OBJECT_0);
    transport->stop();
    EXPECT_FALSE(transport->isRunning());
    reader.join();
    EXPECT_EQ(stop_signal, WAIT_OBJECT_0);
}

TEST(McpRequestDispatchTest, WindowsStdoutCancellationWaitTimesOut) {
    // Keep cancellation syscalls off this test thread; only the bounded
    // completion wait is exercised here.
    const HANDLE completion = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(completion, nullptr);
    const auto started = std::chrono::steady_clock::now();
    const DWORD result =
        themis::server::detail::waitForStdoutCompletion(completion, 250);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    CloseHandle(completion);
    EXPECT_EQ(result, WAIT_TIMEOUT);
    EXPECT_GE(elapsed.count(), 200);
    EXPECT_LE(elapsed.count(), 500);
}

TEST(McpRequestDispatchTest, WindowsStdoutCompletionWaitReturnsWhenSignaled) {
    const HANDLE completion = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(completion, nullptr);
    std::atomic<bool> signal_succeeded{false};
    std::thread signaler([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        signal_succeeded.store(SetEvent(completion) != FALSE, std::memory_order_release);
    });

    const DWORD result =
        themis::server::detail::waitForStdoutCompletion(completion, 250);
    signaler.join();
    CloseHandle(completion);

    EXPECT_EQ(result, WAIT_OBJECT_0);
    EXPECT_TRUE(signal_succeeded.load(std::memory_order_acquire));
}

struct WindowsStdinPipe {
    HANDLE original = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    bool open() {
        return CreatePipe(&reader, &writer, nullptr, 0) &&
               SetStdHandle(STD_INPUT_HANDLE, reader);
    }
    bool write(const std::string& text) {
        DWORD written = 0;
        return WriteFile(writer, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
               written == text.size();
    }
    void closeWriter() {
        if (writer) { CloseHandle(writer); writer = nullptr; }
    }
    ~WindowsStdinPipe() {
        SetStdHandle(STD_INPUT_HANDLE, original);
        if (reader) CloseHandle(reader);
        closeWriter();
    }
};

TEST(McpRequestDispatchTest, WindowsPipeIdleDoesNotOccupyIoThread) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    boost::asio::io_context io;
    auto work = boost::asio::make_work_guard(io);
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    transport->start();
    std::promise<void> marker;
    auto reached = marker.get_future();
    boost::asio::post(io, [&] { marker.set_value(); });
    std::thread runner([&] { io.run(); });
    const auto status = reached.wait_for(std::chrono::seconds(2));
    transport->stop();
    work.reset();
    runner.join();
    EXPECT_EQ(status, std::future_status::ready);
}

TEST(McpRequestDispatchTest, WindowsPipeRestartDiscardsPendingTimerGeneration) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    std::vector<int> ids;
    transport->setMessageHandler([&](const json& request) -> json {
        ids.push_back(request["id"].get<int>());
        return nullptr;
    });
    transport->start();
    auto old = themis::server::StdioTransportTestAccess::stdinState(*transport);
    ASSERT_EQ(io.run_one(), 1); // Empty pipe: the old generation now has a waiting timer.
    transport->stop();
    EXPECT_TRUE(old.expired());
    transport->start();
    auto current = themis::server::StdioTransportTestAccess::stdinState(*transport);
    ASSERT_TRUE(pipe.write("{\"id\":7}\n"));
    pipe.closeWriter();
    io.run();
    EXPECT_EQ(ids, std::vector<int>{7});
    EXPECT_FALSE(transport->isRunning());
    EXPECT_TRUE(current.expired());
}

TEST(McpRequestDispatchTest, WindowsPipeQueuedOldStartCannotAffectRestart) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    int calls = 0;
    transport->setMessageHandler([&](const json&) -> json { ++calls; return nullptr; });
    transport->start();
    auto old = themis::server::StdioTransportTestAccess::stdinState(*transport);
    transport->stop();
    EXPECT_TRUE(old.expired());
    transport->start();
    ASSERT_EQ(io.poll_one(), 1); // Run the stale posted callback first.
    EXPECT_TRUE(transport->isRunning());
    ASSERT_TRUE(pipe.write("{\"id\":1}\n"));
    pipe.closeWriter();
    io.restart();
    io.run();
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(transport->isRunning());
}

TEST(McpRequestDispatchTest, WindowsPipeRestartWaitsForRunningHandler) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    ASSERT_TRUE(pipe.write("{\"id\":1}\n{\"id\":2}\n"));
    boost::asio::io_context io;
    auto work = boost::asio::make_work_guard(io);
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    std::promise<void> entered, release, unrelated, second;
    auto entered_future = entered.get_future();
    auto release_future = release.get_future().share();
    auto unrelated_future = unrelated.get_future();
    auto second_future = second.get_future();
    std::atomic<int> calls{0};
    std::atomic<int> second_id{0};
    transport->setMessageHandler([&](const json& request) -> json {
        const int n = ++calls;
        if (n == 1) {
            entered.set_value();
            release_future.wait();
        } else if (n == 2) {
            second_id = request["id"].get<int>();
            second.set_value();
        }
        return nullptr;
    });
    transport->start();
    std::thread first([&] { io.run(); });
    std::thread other([&] { io.run(); });
    const auto entered_status = entered_future.wait_for(std::chrono::seconds(2));
    if (entered_status == std::future_status::ready) {
        transport->stop();
        transport->start();
        EXPECT_TRUE(pipe.write("{\"id\":3}\n"));
        boost::asio::post(io, [&] { unrelated.set_value(); });
    }
    const auto unrelated_status = unrelated_future.wait_for(std::chrono::seconds(2));
    EXPECT_EQ(calls.load(), entered_status == std::future_status::ready ? 1 : 0);
    release.set_value();
    const auto second_status = second_future.wait_for(std::chrono::seconds(2));
    transport->stop();
    work.reset();
    first.join();
    other.join();
    EXPECT_EQ(entered_status, std::future_status::ready);
    EXPECT_EQ(unrelated_status, std::future_status::ready);
    EXPECT_EQ(second_status, std::future_status::ready);
    EXPECT_EQ(calls.load(), 2);
    EXPECT_EQ(second_id.load(), 3);
}

TEST(McpRequestDispatchTest, WindowsPipeTimerDoesNotRetainTransportOrState) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    std::weak_ptr<themis::server::StdioTransport> weak = transport;
    transport->start();
    auto state = themis::server::StdioTransportTestAccess::stdinState(*transport);
    ASSERT_EQ(io.run_one(), 1);
    transport.reset();
    EXPECT_TRUE(weak.expired());
    EXPECT_TRUE(state.expired());
    io.run();
}

TEST(McpRequestDispatchTest, WindowsPipeRejectsSecondTransportUntilStop) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    boost::asio::io_context io;
    auto first = std::make_shared<themis::server::StdioTransport>(io);
    auto second = std::make_shared<themis::server::StdioTransport>(io);
    int calls = 0;
    second->setMessageHandler([&](const json&) -> json { ++calls; return nullptr; });
    first->start();
    second->start();
    EXPECT_TRUE(first->isRunning());
    EXPECT_FALSE(second->isRunning());
    first->stop();
    second->start();
    EXPECT_TRUE(second->isRunning());
    ASSERT_TRUE(pipe.write("{\"id\":1}\n"));
    pipe.closeWriter();
    io.run();
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(second->isRunning());
}

TEST(McpRequestDispatchTest, WindowsPipeHandlerCanStopAndRestartOnNewGeneration) {
    WindowsStdinPipe pipe;
    ASSERT_TRUE(pipe.open());
    ASSERT_TRUE(pipe.write("{\"id\":1}\n{\"id\":2}\n"));
    boost::asio::io_context io;
    auto transport = std::make_shared<themis::server::StdioTransport>(io);
    std::vector<int> ids;
    bool wrote = false;
    transport->setMessageHandler([&](const json& request) -> json {
        const int id = request["id"].get<int>();
        ids.push_back(id);
        if (id == 1) {
            transport->stop();
            transport->start();
            wrote = pipe.write("{\"id\":3}\n");
            pipe.closeWriter();
        }
        // This test checks generation changes; subprocess tests cover stdout delivery.
        return nullptr;
    });
    transport->start();
    io.run();
    EXPECT_TRUE(wrote);
    EXPECT_EQ(ids, (std::vector<int>{1, 3}));
}

TEST(McpRequestDispatchTest, WindowsPipeStopsDispatchingBufferedLinesAfterStop) {
    HANDLE read_handle = nullptr;
    HANDLE write_handle = nullptr;
    ASSERT_TRUE(CreatePipe(&read_handle, &write_handle, nullptr, 0));
    struct PipeCleanup {
        HANDLE original;
        HANDLE reader;
        HANDLE writer;
        ~PipeCleanup() {
            SetStdHandle(STD_INPUT_HANDLE, original);
            if (reader) CloseHandle(reader);
            if (writer) CloseHandle(writer);
        }
    } cleanup{GetStdHandle(STD_INPUT_HANDLE), read_handle, write_handle};
    ASSERT_TRUE(SetStdHandle(STD_INPUT_HANDLE, read_handle));
    const std::string input = "{\"id\":1}\n{\"id\":2}\n";
    DWORD written = 0;
    ASSERT_TRUE(WriteFile(write_handle, input.data(), static_cast<DWORD>(input.size()), &written, nullptr));
    ASSERT_EQ(written, input.size());

    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    int calls = 0;
    transport->setMessageHandler([&](const json&) -> json {
        ++calls;
        transport->stop();
        return nullptr;
    });
    transport->start();
    io_context.run();
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(transport->isRunning());
}

TEST(McpRequestDispatchTest, ClosedWindowsStdinPipeStopsTransport) {
    HANDLE read_handle = nullptr;
    HANDLE write_handle = nullptr;
    ASSERT_TRUE(CreatePipe(&read_handle, &write_handle, nullptr, 0));
    struct PipeCleanup {
        HANDLE original;
        HANDLE reader;
        HANDLE writer;
        ~PipeCleanup() {
            SetStdHandle(STD_INPUT_HANDLE, original);
            if (reader) CloseHandle(reader);
            if (writer) CloseHandle(writer);
        }
    } cleanup{GetStdHandle(STD_INPUT_HANDLE), read_handle, write_handle};
    ASSERT_TRUE(SetStdHandle(STD_INPUT_HANDLE, read_handle));
    ASSERT_TRUE(CloseHandle(write_handle));
    cleanup.writer = nullptr;

    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    transport->start();
    auto reader = std::async(std::launch::async, [&] { io_context.run(); });
    const auto status = reader.wait_for(std::chrono::seconds(3));
    const bool running_after_eof = transport->isRunning();
    transport->stop();
    reader.get();
    EXPECT_EQ(status, std::future_status::ready);
    EXPECT_FALSE(running_after_eof);
}

TEST(McpRequestDispatchTest, MissingWindowsStdinStopsTransport) {
    struct RestoreInput {
        HANDLE original;
        ~RestoreInput() { SetStdHandle(STD_INPUT_HANDLE, original); }
    } restore{GetStdHandle(STD_INPUT_HANDLE)};
    ASSERT_TRUE(SetStdHandle(STD_INPUT_HANDLE, nullptr));
    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    transport->start();
    io_context.run();
    EXPECT_FALSE(transport->isRunning());
}

TEST(McpRequestDispatchTest, WindowsPipeHandlesPartialAndOversizedLines) {
    HANDLE read_handle = nullptr;
    HANDLE write_handle = nullptr;
    ASSERT_TRUE(CreatePipe(&read_handle, &write_handle, nullptr, 64 * 1024));
    struct PipeCleanup {
        HANDLE original;
        HANDLE reader;
        HANDLE writer;
        ~PipeCleanup() {
            SetStdHandle(STD_INPUT_HANDLE, original);
            if (reader) CloseHandle(reader);
            if (writer) CloseHandle(writer);
        }
    } cleanup{GetStdHandle(STD_INPUT_HANDLE), read_handle, write_handle};
    ASSERT_TRUE(SetStdHandle(STD_INPUT_HANDLE, read_handle));

    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    std::atomic<int> calls{0};
    transport->setMessageHandler([&](const json& request) {
        ++calls;
        return json{{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", json::object()}};
    });
    transport->start();
    bool writes_ok = true;
    bool no_partial_dispatch = false;
    bool writer_timed_out = false;
    std::future_status status;
    {
        auto reader = std::async(std::launch::async, [&] { io_context.run(); });
        std::atomic<bool> cancel_writer{false};
        const auto writeAll = [&](const std::string& data) {
            std::size_t offset = 0;
            while (offset < data.size()) {
                if (cancel_writer.load()) return false;
                DWORD written = 0;
                const auto n = static_cast<DWORD>(std::min<std::size_t>(4096, data.size() - offset));
                if (!WriteFile(write_handle, data.data() + offset, n, &written, nullptr) || written == 0) {
                    return false;
                }
                offset += written;
            }
            return true;
        };
        std::promise<void> writer_done;
        auto writer_done_future = writer_done.get_future();
        std::thread writer([&] {
            writes_ok = writeAll(R"({"id":1)");
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            no_partial_dispatch = calls.load() == 0;
            writes_ok = writeAll("}\n{\"id\":2}\n") && writes_ok;
            const std::string prefix = "{\"id\":4,\"padding\":\"";
            const std::string suffix = "\"}";
            writes_ok = writeAll(prefix + std::string(1024 * 1024 - prefix.size() - suffix.size(), 'x')
                                 + suffix + "\n") && writes_ok;
            writes_ok = writeAll(std::string(1024 * 1024 + 1, 'x') + "\n{\"id\":3}\n") && writes_ok;
            writer_done.set_value();
        });
        writer_timed_out = writer_done_future.wait_for(std::chrono::seconds(15)) !=
                           std::future_status::ready;
        if (writer_timed_out) {
            cancel_writer.store(true);
            transport->stop();
            CancelSynchronousIo(writer.native_handle());
            CloseHandle(read_handle);
            cleanup.reader = nullptr;
        }
        writer.join();
        CloseHandle(write_handle);
        cleanup.writer = nullptr;
        status = reader.wait_for(std::chrono::seconds(5));
        if (status != std::future_status::ready) {
            transport->stop();
        }
        reader.get();
    }

    EXPECT_FALSE(writer_timed_out);
    EXPECT_TRUE(writes_ok);
    EXPECT_TRUE(no_partial_dispatch);
    EXPECT_EQ(status, std::future_status::ready);
    EXPECT_EQ(calls.load(), 4);
}

TEST(McpRequestDispatchTest, WindowsPipePartialLineDoesNotPreventStop) {
    HANDLE read_handle = nullptr;
    HANDLE write_handle = nullptr;
    ASSERT_TRUE(CreatePipe(&read_handle, &write_handle, nullptr, 0));
    struct PipeCleanup {
        HANDLE original;
        HANDLE reader;
        HANDLE writer;
        ~PipeCleanup() {
            SetStdHandle(STD_INPUT_HANDLE, original);
            if (reader) CloseHandle(reader);
            if (writer) CloseHandle(writer);
        }
    } cleanup{GetStdHandle(STD_INPUT_HANDLE), read_handle, write_handle};
    ASSERT_TRUE(SetStdHandle(STD_INPUT_HANDLE, read_handle));
    DWORD written = 0;
    ASSERT_TRUE(WriteFile(write_handle, "{", 1, &written, nullptr));
    ASSERT_EQ(written, 1);
    boost::asio::io_context io_context;
    auto transport = std::make_shared<themis::server::StdioTransport>(io_context);
    transport->start();
    auto reader = std::async(std::launch::async, [&] { io_context.run(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    transport->stop();
    const auto status = reader.wait_for(std::chrono::seconds(3));
    if (status != std::future_status::ready) {
        CloseHandle(write_handle);
        cleanup.writer = nullptr;
    }
    reader.get();
    EXPECT_EQ(status, std::future_status::ready);
}
#endif

TEST(McpGraphQueryTest, AttachedQueryEngineRetainsGraphBackend) {
    TestResources resources;
    resources.database_path = std::filesystem::temp_directory_path() /
        ("themis_mcp_graph_query_test_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    themis::RocksDBWrapper::Config database_config;
    database_config.db_path = resources.database_path.string();
    resources.database = std::make_shared<themis::RocksDBWrapper>(database_config);
    ASSERT_TRUE(resources.database->open());

    boost::asio::io_context io_context;
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    resources.server = std::make_shared<themis::server::McpServer>(io_context, config);
    resources.server->attachDatabase(resources.database);
    resources.server->start();

    {
        themis::GraphIndexManager graph_writer(*resources.database);
        themis::BaseEntity edge("edge1");
        edge.setField("id", std::string{"edge1"});
        edge.setField("_from", std::string{"user1"});
        edge.setField("_to", std::string{"user2"});
        ASSERT_TRUE(graph_writer.addEdge(edge).ok);
        themis::BaseEntity escaped_edge("edge-escaped");
        escaped_edge.setField("id", std::string{"edge-escaped"});
        escaped_edge.setField("_from", std::string{"node\"quoted\\value"});
        escaped_edge.setField("_to", std::string{"user2"});
        ASSERT_TRUE(graph_writer.addEdge(escaped_edge).ok);
    }

    resources.server->attachDatabase(resources.database);

    const auto response = resources.server->handleRequest({
        {"jsonrpc", "2.0"},
        {"method", "tools/call"},
        {"params", {
            {"name", "query"},
            {"arguments", {
                {"query", "FOR v IN 1..1 OUTBOUND 'user1' GRAPH 'social' RETURN v"},
                {"language", "aql"}
            }}
        }},
        {"id", 1}
    });

    ASSERT_TRUE(response.contains("result"));
    ASSERT_TRUE(response["result"].contains("content"));
    const auto result_text = response["result"]["content"][0]["text"].get<std::string>();
    const auto parsed = json::parse(result_text);
    ASSERT_EQ(parsed["status"], "success") << parsed.dump();
    ASSERT_EQ(parsed["results"]["type"], "traversal");
    const auto& rows = parsed["results"]["results"];
    ASSERT_TRUE(rows.is_array());
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(rows[0]["vertex"], "user2");

    const auto zero_hop = invokeTool(*resources.server, "kg_shortest_path", {
        {"from_node", "nonexistent"}, {"to_node", "nonexistent"}
    });
    EXPECT_EQ(zero_hop["status"], "error");
    EXPECT_FALSE(zero_hop.contains("found"));
    const auto bound_query = invokeTool(*resources.server, "query", {
        {"query", "FOR v IN 1..1 OUTBOUND @node GRAPH 'social' RETURN v"},
        {"bind_vars", {{"node", "user1"}}}
    });
    EXPECT_EQ(bound_query["error_code"], "BIND_VARIABLES_UNSUPPORTED");

    const auto quoted_node = invokeTool(*resources.server, "kg_neighbours", {
        {"node_id", "node\"quoted\\value"}
    });
    EXPECT_EQ(quoted_node["message"], "Invalid graph query result") << quoted_node.dump();
    const auto control_node = invokeTool(*resources.server, "kg_neighbours", {
        {"node_id", "node\nid"}
    });
    EXPECT_EQ(control_node["error_code"], "INVALID_GRAPH_IDENTIFIER");
    const auto control_collection = invokeTool(*resources.server, "kg_shortest_path", {
        {"from_node", "user1"}, {"to_node", "user2"}, {"collection", "bad\nname"}
    });
    EXPECT_EQ(control_collection["error_code"], "INVALID_GRAPH_IDENTIFIER");
    const auto invalid_hops = invokeTool(*resources.server, "kg_shortest_path", {
        {"from_node", "user1"}, {"to_node", "user2"}, {"max_hops", -1}
    });
    EXPECT_EQ(invalid_hops["status"], "error");
    EXPECT_EQ(invalid_hops["message"], "max_hops must be non-negative");
}

class McpApprovalTest : public ::testing::Test {
protected:
    boost::asio::io_context io_context;
    TestResources resources;

    void SetUp() override {
        resources.database_path = std::filesystem::temp_directory_path() /
            ("themis_mcp_approval_test_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config database_config;
        database_config.db_path = resources.database_path.string();
        resources.database = std::make_shared<themis::RocksDBWrapper>(database_config);
        ASSERT_TRUE(resources.database->open());

        themis::server::McpServer::Config config;
        config.enable_stdio = false;
        config.enable_sse = false;
        config.enable_websocket = false;
        resources.server = std::make_shared<themis::server::McpServer>(io_context, config);
        resources.server->attachDatabase(resources.database);
        resources.server->start();
        setGuard(false);
    }

    void setGuard(bool snapshot) {
        themis::security::AiOperationGuard::Config config;
        config.approval_threshold = themis::security::OperationClass::DESTRUCTIVE;
        config.auto_snapshot = snapshot;
        config.snapshot_dir = (resources.database_path / "CURRENT").string();
        themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    }

    json queueDelete(bool dry_run = false) {
        const auto response = resources.server->handleRequest({
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"name", "delete_entity"},
                        {"arguments", {{"key", "approval-key"}, {"dry_run", dry_run},
                                       {"collection", "protected"}, {"approved", true}}}}}
        });
        if (!response.contains("result")) {
            ADD_FAILURE() << response.dump();
            return json::object();
        }
        return json::parse(response["result"]["content"][0]["text"].get<std::string>());
    }

    json callQuery(const std::string& query, const std::string& language, bool read_only) {
        const auto response = resources.server->handleRequest({
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"name", "query"}, {"arguments", {
                {"query", query}, {"language", language}, {"enforce_read_only", read_only}
            }}}}
        });
        if (!response.contains("result")) {
            ADD_FAILURE() << response.dump();
            return json::object();
        }
        return json::parse(response["result"]["content"][0]["text"].get<std::string>());
    }
};

#ifdef THEMIS_ENABLE_LLM
TEST_F(McpApprovalTest, BridgedPendingOperationIsNotReportedAsExecuted) {
    ASSERT_TRUE(resources.database->put("approval-key", std::vector<uint8_t>{'v'}));
    themis::llm::ToolRegistry registry;
    themis::llm::McpToolBridge::bridgeTool(*resources.server, "delete_entity", registry);
    themis::llm::ModeSpec mode;
    mode.id = "ask";
    mode.tools_allowed = {"delete_entity"};
    const auto result = registry.invokeTool("delete_entity", {{"key", "approval-key"}}, mode);
    ASSERT_TRUE(result.contains("error_code")) << result.dump();
    ASSERT_EQ(result["error_code"], "APPROVAL_REQUIRED") << result.dump();
    ASSERT_TRUE(result["error"].is_string());
    const auto pending = json::parse(result["mcp_result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(pending["status"], "requires_approval");
    EXPECT_TRUE(pending["operation_id"].is_string());
    EXPECT_TRUE(resources.database->get("approval-key").has_value());
    const auto approved = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>(), "admin");
    EXPECT_EQ(approved["error_code"], "EXECUTION_FAILED") << approved.dump();
    EXPECT_TRUE(resources.database->get("approval-key").has_value());
}
#endif

class RecordingAuditLogger : public themis::utils::AuditLogger {
public:
    void logEvent(const json& event) override {
        std::lock_guard lock(mutex_);
        events_.push_back(event);
    }

    std::vector<json> events() const {
        std::lock_guard lock(mutex_);
        return events_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<json> events_;
};

TEST(McpAuditTest, AiSecurityEventsHaveDistinctTypes) {
    RecordingAuditLogger audit;
    using Event = themis::utils::SecurityEventType;
    for (const auto& [type, name] : {
             std::pair{Event::AI_TOOL_CALL, "AI_TOOL_CALL"},
             std::pair{Event::AI_APPROVAL_REQUIRED, "AI_APPROVAL_REQUIRED"},
             std::pair{Event::AI_OPERATION_EXECUTED, "AI_OPERATION_EXECUTED"},
             std::pair{Event::AI_SNAPSHOT_CREATED, "AI_SNAPSHOT_CREATED"},
             std::pair{Event::AI_OPERATION_DENIED, "AI_OPERATION_DENIED"},
             std::pair{Event::AI_OPERATION_EXPIRED, "AI_OPERATION_EXPIRED"},
             std::pair{Event::AI_ROLLBACK_EXECUTED, "AI_ROLLBACK_EXECUTED"},
             std::pair{Event::AI_CLEANUP_EXECUTED, "AI_CLEANUP_EXECUTED"}}) {
        audit.logSecurityEvent(type, "operator", "mcp://test");
        EXPECT_EQ(audit.events().back()["event_type"], name);
    }
}

TEST_F(McpApprovalTest, AuditRecordsRejectedAndDryRunDecisions) {
    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);
    auto expectAudit = [&](const char* resource, const char* outcome,
                           const std::string& id, const char* principal) {
        const auto events = audit->events();
        const auto found = std::find_if(events.begin(), events.end(),
            [&](const json& event) {
                return event.value("resource", "") == resource &&
                       event["details"].value("outcome", "") == outcome &&
                       event["details"].value("operation_id", "") == id &&
                       event["details"].value("operator_id", "") == principal;
            });
        ASSERT_NE(found, events.end());
        EXPECT_FALSE(found->at("details").contains("args"));
        EXPECT_FALSE(found->at("details").contains("result"));
    };

    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, "missing", "")["error_code"], "IDENTITY_REQUIRED");
    expectAudit("mcp://ai_approve", "IDENTITY_REQUIRED", "missing", "");
    EXPECT_EQ(themis::server::McpServerTestAccess::deny(
                  *resources.server, "missing", "operator-1")["error_code"], "OPERATION_NOT_FOUND");
    expectAudit("mcp://ai_deny", "OPERATION_NOT_FOUND", "missing", "operator-1");

    auto pending = queueDelete(true);
    ASSERT_EQ(pending["status"], "requires_approval");
    auto id = pending["operation_id"].get<std::string>();
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, id, "operator-2")["status"], "dry_run");
    expectAudit("mcp://ai_approve", "dry_run", id, "operator-2");

    setGuard(true);
    pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    id = pending["operation_id"].get<std::string>();
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, id, "operator-3")["error_code"], "SNAPSHOT_FAILED");
    expectAudit("mcp://ai_approve", "SNAPSHOT_FAILED", id, "operator-3");

    setGuard(false);
    pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    id = pending["operation_id"].get<std::string>();
    themis::security::AiOperationGuard::Config blocked;
    blocked.auto_snapshot = false;
    blocked.denied_collections = {"protected"};
    themis::server::McpServerTestAccess::setGuard(*resources.server, blocked);
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, id, "operator-4")["error_code"], "EXECUTION_FAILED");
    expectAudit("mcp://ai_approve", "EXECUTION_FAILED", id, "operator-4");
}

TEST_F(McpApprovalTest, ExpiredOperationCannotBeApprovedOrDenied) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.approval_timeout_s = 0;
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);

    for (const bool deny : {true, false}) {
        const auto pending = queueDelete();
        ASSERT_EQ(pending["status"], "requires_approval");
        const auto id = pending["operation_id"].get<std::string>();
        const auto result = deny
            ? themis::server::McpServerTestAccess::deny(*resources.server, id)
            : themis::server::McpServerTestAccess::approve(*resources.server, id);
        EXPECT_EQ(result["error_code"], "OPERATION_NOT_FOUND");
        const auto events = audit->events();
        EXPECT_NE(std::find_if(events.begin(), events.end(), [&](const json& event) {
            return event.value("event_type", "") == "AI_OPERATION_EXPIRED" &&
                   event["details"].value("operation_id", "") == id;
        }), events.end());
    }
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, SnapshotCleanupFailsClosedWithoutDeletingSnapshots) {
    const auto snapshot_dir = resources.database_path / "snapshots";
    const auto old_snapshot = snapshot_dir / "op-old_pre_op";
    ASSERT_TRUE(std::filesystem::create_directories(old_snapshot));
    std::filesystem::last_write_time(old_snapshot,
        std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 30));
    themis::security::AiOperationGuard::Config config;
    config.snapshot_dir = snapshot_dir.string();
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);

    const auto response = resources.server->handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", "ai_cleanup_snapshots"}, {"arguments", json::object()}}}
    });
    ASSERT_TRUE(response.contains("result")) << response.dump();
    EXPECT_EQ(response["result"]["isError"], true);
    const auto result = json::parse(response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(result["error_code"], "CLEANUP_UNAVAILABLE");
    EXPECT_TRUE(std::filesystem::is_directory(old_snapshot));
    const auto events = audit->events();
    EXPECT_NE(std::find_if(events.begin(), events.end(), [](const json& event) {
        return event.value("event_type", "") == "AI_TOOL_CALL" &&
               event.value("resource", "") == "mcp://ai_cleanup_snapshots" &&
               event["details"].value("outcome", "") == "unavailable";
    }), events.end());
    EXPECT_EQ(std::count_if(events.begin(), events.end(), [](const json& event) {
        return event.value("event_type", "") == "AI_CLEANUP_EXECUTED";
    }), 0);
}

TEST_F(McpApprovalTest, ExpirationAuditRunsOutsideApprovalLock) {
    class LockProbe final : public themis::utils::AuditLogger {
    public:
        explicit LockProbe(themis::server::McpServer& server) : server_(server) {}
        void logEvent(const json& event) override {
            if (event.value("event_type", "") != "AI_OPERATION_EXPIRED") {
                return;
            }
            auto probe = std::async(std::launch::async, [this] {
                return themis::server::McpServerTestAccess::approvalMutexAvailable(server_);
            });
            unlocked.push_back(probe.get());
        }
        std::vector<bool> unlocked;
    private:
        themis::server::McpServer& server_;
    };

    auto audit = std::make_shared<LockProbe>(*resources.server);
    resources.server->setAuditLogger(audit);
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.approval_timeout_s = 0;
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    for (int action = 0; action < 4; ++action) {
        const auto pending = queueDelete();
        ASSERT_EQ(pending["status"], "requires_approval");
        const auto id = pending["operation_id"].get<std::string>();
        audit->unlocked.clear();
        if (action == 0) {
            (void)themis::server::McpServerTestAccess::approve(*resources.server, id);
        } else if (action == 1) {
            (void)themis::server::McpServerTestAccess::deny(*resources.server, id);
        } else if (action == 2) {
            (void)themis::server::McpServerTestAccess::pending(*resources.server);
        } else {
            (void)queueDelete();
        }
        ASSERT_FALSE(audit->unlocked.empty()) << "action=" << action;
        EXPECT_TRUE(std::all_of(audit->unlocked.begin(), audit->unlocked.end(),
                                [](bool unlocked) { return unlocked; })) << "action=" << action;
    }
}

TEST_F(McpApprovalTest, ReadOnlyValidationCoversTranspiledSqlMutations) {
    for (const auto& query : {
             "INSERT INTO users (name) VALUES ('Alice')",
             "UPDATE users SET name = 'Bob' WHERE name = 'Alice'",
             "DELETE FROM users WHERE name = 'Alice'"}) {
        const auto result = callQuery(query, "sql", true);
        EXPECT_EQ(result["error_code"], "AQL_READ_ONLY_VIOLATION") << result.dump();
    }
}

TEST_F(McpApprovalTest, SchemaValidationReportsUnavailableAndRequiredFields) {
    const auto missing_schema = invokeTool(*resources.server, "schema_validate", {
        {"collection", "orders"}, {"document", json::object()}
    });
    EXPECT_EQ(missing_schema["error_code"], "SCHEMA_NOT_FOUND");
    EXPECT_FALSE(missing_schema.contains("valid"));

    themis::SchemaManager manager(*resources.database);
    themis::SchemaManager::TableSchema schema;
    schema.name = "orders";
    schema.type = "document";
    themis::SchemaManager::PropertyInfo property;
    property.name = "name";
    property.type = "string";
    property.nullable = false;
    schema.properties.push_back(property);
    ASSERT_TRUE(manager.setTableSchema("orders", schema));
    resources.server->attachDatabase(resources.database);

    for (const auto& document : {json::object(), json{{"name", nullptr}}}) {
        const auto result = invokeTool(*resources.server, "schema_validate", {
            {"collection", "orders"}, {"document", document}
        });
        EXPECT_EQ(result["valid"], false) << result.dump();
        EXPECT_EQ(result["errors"].size(), 1);
        EXPECT_EQ(result["validation_scope"], "required_fields");
    }
    const auto valid = invokeTool(*resources.server, "schema_validate", {
        {"collection", "orders"}, {"document", {{"name", "example"}}}
    });
    EXPECT_EQ(valid["valid"], true);
    EXPECT_EQ(valid["validation_scope"], "required_fields");
}

TEST_F(McpApprovalTest, SqlDeleteIsGuardedAfterTranspilation) {
    const auto result = callQuery("DELETE FROM users WHERE name = 'Alice'", "sql", false);
    EXPECT_EQ(result["status"], "requires_approval") << result.dump();
    EXPECT_EQ(result["classification"], "DESTRUCTIVE");
}

TEST_F(McpApprovalTest, AqlGuardRecognizesMutationKeywordsAcrossWhitespace) {
    for (const auto* query : {
             "FOR x IN users REMOVE\nx IN users",
             "FOR x IN users REMOVE\tx IN users",
             "FOR x IN users FILTER x._key == 'a' REMOVE\r\nx IN users"}) {
        const auto result = callQuery(query, "aql", false);
        EXPECT_EQ(result["status"], "requires_approval") << result.dump();
        const auto read_only = callQuery(query, "aql", true);
        EXPECT_EQ(read_only["error_code"], "AQL_READ_ONLY_VIOLATION") << read_only.dump();
        EXPECT_EQ(read_only["violation_position"], std::string_view(query).find("REMOVE"))
            << read_only.dump();
    }
}

TEST_F(McpApprovalTest, EntityToolsNeverFallBackToRawKeys) {
    themis::security::AiOperationGuard::Config config;
    config.approval_threshold = themis::security::OperationClass::WRITE_SAFE;
    config.auto_snapshot = false;
    config.denied_collections = {"protected"};
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);

    const auto blocked_put = invokeTool(*resources.server, "put_entity", {
        {"collection", "protected"}, {"key", "record"},
        {"value", {{"name", "blocked"}}}
    });
    EXPECT_EQ(blocked_put["status"], "blocked") << blocked_put.dump();
    auto protected_read = resources.database->getString("protected:record");
    ASSERT_TRUE(protected_read.has_value()) << protected_read.error().message();
    EXPECT_FALSE(protected_read.value().has_value());
    const auto blocked_index = invokeTool(*resources.server, "create_index", {
        {"table", "protected"}, {"column", "name"}
    });
    EXPECT_EQ(blocked_index["status"], "blocked") << blocked_index.dump();

    const auto pending_put = invokeTool(*resources.server, "put_entity", {
        {"collection", "users"}, {"key", "record"},
        {"value", {{"name", "approved"}}}
    });
    ASSERT_EQ(pending_put["status"], "requires_approval") << pending_put.dump();
    auto users_read = resources.database->getString("users:record");
    ASSERT_TRUE(users_read.has_value()) << users_read.error().message();
    EXPECT_FALSE(users_read.value().has_value());
    const auto approved_put = themis::server::McpServerTestAccess::approve(
        *resources.server, pending_put["operation_id"].get<std::string>());
    EXPECT_EQ(approved_put["error_code"], "EXECUTION_FAILED") << approved_put.dump();
    users_read = resources.database->getString("users:record");
    ASSERT_TRUE(users_read.has_value()) << users_read.error().message();
    EXPECT_FALSE(users_read.value().has_value());

    ASSERT_TRUE(resources.database->put("users:record", R"({"name":"raw"})"));
    const auto raw_read = invokeTool(*resources.server, "get_entity", {
        {"collection", "users"}, {"key", "record"}
    });
    EXPECT_EQ(raw_read["status"], "error") << raw_read.dump();
    users_read = resources.database->getString("users:record");
    ASSERT_TRUE(users_read.has_value()) << users_read.error().message();
    ASSERT_TRUE(users_read.value().has_value());
    EXPECT_EQ(users_read.value().value(), R"({"name":"raw"})");
    EXPECT_TRUE(resources.database->del("users:record"));

    const auto pending_index = invokeTool(*resources.server, "create_index", {
        {"table", "users"}, {"column", "name"}
    });
    ASSERT_EQ(pending_index["status"], "requires_approval") << pending_index.dump();
    const auto denied_index = themis::server::McpServerTestAccess::deny(
        *resources.server, pending_index["operation_id"].get<std::string>());
    EXPECT_EQ(denied_index["status"], "denied");
}

TEST_F(McpApprovalTest, MissingGuardPreventsWrites) {
    themis::server::McpServerTestAccess::clearGuard(*resources.server);
    const auto result = invokeTool(*resources.server, "put_entity", {
        {"collection", "users"}, {"key", "record"},
        {"value", {{"name", "blocked"}}}
    });
    EXPECT_EQ(result["error_code"], "OPERATION_GUARD_UNAVAILABLE");
    const auto read = resources.database->getString("users:record");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_FALSE(read.value().has_value());
}

TEST_F(McpApprovalTest, RollbackIsUnavailableWithoutSafeRestore) {
    ASSERT_TRUE(resources.database->put("keep-key", "keep-value"));
    const auto snapshot_dir = resources.database_path / "snapshots";
    ASSERT_TRUE(std::filesystem::create_directories(snapshot_dir / "snapshot"));
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.snapshot_dir = snapshot_dir.string();
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    const auto result = themis::server::McpServerTestAccess::handleAiRollback(
        *resources.server, "snapshot");
    EXPECT_EQ(result["error_code"], "ROLLBACK_UNAVAILABLE");
    ASSERT_TRUE(resources.database->isOpen());
    const auto read = resources.database->getString("keep-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    ASSERT_TRUE(read.value().has_value());
    EXPECT_EQ(read.value().value(), "keep-value");
}

TEST_F(McpApprovalTest, ApprovalQueueRejectsOversizeAndFullRequests) {
    const auto oversized = invokeTool(*resources.server, "delete_entity", {
        {"key", std::string(65537, 'x')}
    });
    EXPECT_EQ(oversized["error_code"], "APPROVAL_ARGUMENTS_TOO_LARGE");

    std::string first_id;
    for (std::size_t i = 0; i < themis::server::McpServerTestAccess::maxPendingApprovals(); ++i) {
        const auto pending = queueDelete();
        ASSERT_EQ(pending["status"], "requires_approval") << pending.dump();
        if (i == 0) {
            first_id = pending["operation_id"].get<std::string>();
        }
    }
    EXPECT_EQ(queueDelete()["error_code"], "APPROVAL_QUEUE_FULL");
    EXPECT_EQ(themis::server::McpServerTestAccess::deny(
                  *resources.server, first_id)["status"], "denied");
    EXPECT_EQ(queueDelete()["status"], "requires_approval");
}

TEST_F(McpApprovalTest, CypherUsesGuardForTranspiledCollection) {
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.denied_collections = {"user"};
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    const auto result = callQuery("MATCH (n:User) RETURN n", "cypher", true);
    EXPECT_EQ(result["status"], "blocked") << result.dump();
}

TEST_F(McpApprovalTest, ConcurrentApprovalConsumesUnconfiguredEntityOperationOnce) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto operation_id = pending["operation_id"].get<std::string>();
    std::barrier start(3);
    auto approve = [&] {
        start.arrive_and_wait();
        return themis::server::McpServerTestAccess::approve(*resources.server, operation_id);
    };
    auto first = std::async(std::launch::async, approve);
    auto second = std::async(std::launch::async, approve);
    start.arrive_and_wait();
    const auto a = first.get();
    const auto b = second.get();
    EXPECT_EQ((a["error_code"] == "ALREADY_EXECUTED") +
                  (b["error_code"] == "ALREADY_EXECUTED"),
              1);
    EXPECT_EQ((a["error_code"] == "EXECUTION_FAILED") +
                  (b["error_code"] == "EXECUTION_FAILED"),
              1);
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, PartialAuthorizationContextCannotExecuteApproval) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const json request = {
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion",
                 themis::server::McpServer::kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "delete_entity"},
            {"arguments", {{"key", "approval-key"}, {"collection", "protected"}}}
        }}
    };

    for (const bool groups_only : {true, false}) {
        SCOPED_TRACE(groups_only ? "groups only" : "credential revision only");
        const auto response = themis::server::McpServerTestAccess::dispatchAuthenticated(
            *resources.server, request, "", "",
            groups_only ? std::vector<std::string>{"group-a"} : std::vector<std::string>{},
            groups_only ? "" : "opaque-revision");
        EXPECT_EQ(response["error"]["code"], -32602) << response.dump();
        EXPECT_EQ(themis::server::McpServerTestAccess::pending(
                      *resources.server)["count"], 0);
        const auto read = resources.database->getString("approval-key");
        ASSERT_TRUE(read.has_value()) << read.error().message();
        EXPECT_TRUE(read.value().has_value());
    }
}

TEST_F(McpApprovalTest, ApprovalPreservesDryRun) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const auto pending = queueDelete(true);
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(result["status"], "dry_run");
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, ApprovedHandlerExceptionIsAuditedWithoutExposingDetails) {
    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);
    resources.server->registerTool("delete_entity", "test", json::object(),
        [this](const json& args) -> json {
            if (const auto decision = themis::server::McpServerTestAccess::guard(
                    *resources.server, "delete_entity", args)) {
                return *decision;
            }
            throw std::runtime_error("private approval exception");
        });
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto id = pending["operation_id"].get<std::string>();
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, id, "operator-42");
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED");
    EXPECT_EQ(result["result"]["message"], "Execution failed");
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, id, "operator-42")["error_code"], "OPERATION_NOT_FOUND");
    const auto events = audit->events();
    EXPECT_NE(std::find_if(events.begin(), events.end(), [&](const json& event) {
        return event.value("resource", "") == "mcp://ai_approve" &&
               event["details"].value("operation_id", "") == id &&
               event["details"].value("operator_id", "") == "operator-42" &&
               event["details"].value("outcome", "") == "EXECUTION_FAILED";
    }), events.end());
}

TEST_F(McpApprovalTest, ApprovalAndDenialRequireAnOperatorIdentity) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto operation_id = pending["operation_id"].get<std::string>();
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, operation_id, "")["error_code"], "IDENTITY_REQUIRED");
    EXPECT_EQ(themis::server::McpServerTestAccess::deny(
                  *resources.server, operation_id, "")["error_code"], "IDENTITY_REQUIRED");
    auto approval_read = resources.database->getString("approval-key");
    ASSERT_TRUE(approval_read.has_value()) << approval_read.error().message();
    EXPECT_TRUE(approval_read.value().has_value());
    const auto approved = themis::server::McpServerTestAccess::approve(
        *resources.server, operation_id, "operator-42");
    EXPECT_EQ(approved["error_code"], "EXECUTION_FAILED");
    approval_read = resources.database->getString("approval-key");
    ASSERT_TRUE(approval_read.has_value()) << approval_read.error().message();
    EXPECT_TRUE(approval_read.value().has_value());
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(
                  *resources.server, operation_id, "operator-42")["error_code"],
              "OPERATION_NOT_FOUND");

    const auto next = queueDelete();
    ASSERT_EQ(next["status"], "requires_approval");
    const auto denied = themis::server::McpServerTestAccess::deny(
        *resources.server, next["operation_id"].get<std::string>(), "operator-7");
    EXPECT_EQ(denied["status"], "denied");
    EXPECT_EQ(denied["denied_by"], "operator-7");
    EXPECT_EQ(themis::server::McpServerTestAccess::handleAiRollback(
                  *resources.server, "snapshot", "")["error_code"], "IDENTITY_REQUIRED");
}

TEST_F(McpApprovalTest, ApprovalUsesHandlerBoundAtRequestTime) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    bool replacement_called = false;
    resources.server->registerTool("delete_entity", "replacement", json::object(),
        [&replacement_called](const json&) {
            replacement_called = true;
            return json{{"status", "success"}};
        });
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED");
    EXPECT_FALSE(replacement_called);
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, DatabaseReattachmentInvalidatesPendingApprovals) {
    TestResources replacement;
    replacement.database_path = resources.database_path.string() + "_replacement";
    themis::RocksDBWrapper::Config config;
    config.db_path = replacement.database_path.string();
    replacement.database = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(replacement.database->open());
    ASSERT_TRUE(resources.database->put("approval-key", "original"));
    ASSERT_TRUE(replacement.database->put("approval-key", "replacement"));

    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto id = pending["operation_id"].get<std::string>();
    resources.server->attachDatabase(replacement.database);
    const auto result = themis::server::McpServerTestAccess::approve(*resources.server, id);
    EXPECT_EQ(result.value("error_code", ""), "OPERATION_NOT_FOUND") << result.dump();
    const auto events = audit->events();
    EXPECT_NE(std::find_if(events.begin(), events.end(), [&](const json& event) {
        return event.value("resource", "") == "mcp://delete_entity" &&
               event["details"].value("operation_id", "") == id &&
               event["details"].value("outcome", "") == "DATABASE_REATTACHED";
    }), events.end());
    const auto original_read = resources.database->getString("approval-key");
    ASSERT_TRUE(original_read.has_value()) << original_read.error().message();
    ASSERT_TRUE(original_read.value().has_value());
    EXPECT_EQ(original_read.value().value(), "original");
    auto replacement_read = replacement.database->getString("approval-key");
    ASSERT_TRUE(replacement_read.has_value()) << replacement_read.error().message();
    ASSERT_TRUE(replacement_read.value().has_value());
    EXPECT_EQ(replacement_read.value().value(), "replacement");

    const auto second = queueDelete();
    ASSERT_EQ(second["status"], "requires_approval");
    resources.server->attachDatabase(replacement.database);
    const auto same_db_result = themis::server::McpServerTestAccess::approve(
        *resources.server, second["operation_id"].get<std::string>());
    EXPECT_EQ(same_db_result.value("error_code", ""), "OPERATION_NOT_FOUND")
        << same_db_result.dump();
    replacement_read = replacement.database->getString("approval-key");
    ASSERT_TRUE(replacement_read.has_value()) << replacement_read.error().message();
    EXPECT_TRUE(replacement_read.value().has_value());
}

TEST_F(McpApprovalTest, DatabaseReattachmentRejectsClaimedApproval) {
    std::promise<void> entered;
    std::promise<void> resume;
    const auto continuation = resume.get_future().share();
    resources.server->registerTool("delete_entity", "blocking handler", json::object(),
        [this, &entered, continuation](const json& args) {
            if (const auto blocked = themis::server::McpServerTestAccess::guard(
                    *resources.server, "delete_entity", args)) {
                return *blocked;
            }
            entered.set_value();
            continuation.wait();
            return json{{"status", "success"}};
        });
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto id = pending["operation_id"].get<std::string>();
    auto approval = std::async(std::launch::async, [&] {
        return themis::server::McpServerTestAccess::approve(*resources.server, id);
    });
    if (entered.get_future().wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
        resume.set_value();
        const auto result = approval.get();
        FAIL() << "Approved handler did not start: " << result.dump();
    }
    EXPECT_THROW(resources.server->attachDatabase(resources.database), std::logic_error);
    resume.set_value();
    EXPECT_EQ(approval.get()["status"], "executed");
}

TEST_F(McpApprovalTest, ConcurrentReplacementCannotChangeDispatchedApprovalHandler) {
    std::promise<void> entered;
    std::promise<void> proceed;
    const auto proceed_future = proceed.get_future().share();
    std::atomic<bool> first_call{true};
    std::atomic<int> executions{0};
    resources.server->registerTool("delete_entity", "original", json::object(),
        [&](const json& args) -> json {
            if (first_call.exchange(false)) {
                entered.set_value();
                proceed_future.wait();
            }
            if (const auto decision = themis::server::McpServerTestAccess::guard(
                    *resources.server, "delete_entity", args)) {
                return *decision;
            }
            ++executions;
            return {{"status", "success"}};
        });

    auto call = std::async(std::launch::async, [&] {
        return invokeTool(*resources.server, "delete_entity", {{"key", "users:record"}});
    });
    entered.get_future().wait();
    std::atomic<bool> replacement_called{false};
    resources.server->registerTool("delete_entity", "replacement", json::object(),
        [&](const json&) -> json {
            replacement_called = true;
            return {{"status", "success"}};
        });
    proceed.set_value();
    const auto pending = call.get();
    ASSERT_EQ(pending["status"], "requires_approval") << pending.dump();
    const auto approved = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(approved["status"], "executed") << approved.dump();
    EXPECT_EQ(executions.load(), 1);
    EXPECT_FALSE(replacement_called.load());
}

TEST_F(McpApprovalTest, NestedQueryApprovalBindsTheActualQueryHandler) {
    std::atomic<bool> replacement_called{false};
    resources.server->registerTool("query", "replacement", json::object(),
        [&](const json&) -> json {
            replacement_called = true;
            return {{"status", "success"}};
        });
    resources.server->registerTool("outer", "nested query", json::object(),
        [&](const json&) {
            return themis::server::McpServerTestAccess::query(*resources.server, {
                {"query", "FOR x IN users REMOVE x IN users"}, {"language", "aql"}
            });
        });
    const auto pending = invokeTool(*resources.server, "outer", json::object());
    ASSERT_EQ(pending["status"], "requires_approval") << pending.dump();
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_NE(result["status"], "requires_approval") << result.dump();
    EXPECT_FALSE(replacement_called.load());
}

TEST_F(McpApprovalTest, RequiredSnapshotFailurePreventsExecution) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    setGuard(true);
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto operation_id = pending["operation_id"].get<std::string>();
    const auto result = themis::server::McpServerTestAccess::approve(*resources.server, operation_id);
    EXPECT_EQ(result["error_code"], "SNAPSHOT_FAILED");
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(*resources.server, operation_id)["status"],
              "error");
}

TEST_F(McpApprovalTest, RequiredSnapshotDoesNotEnableRawEntityMutation) {
#ifdef _WIN32
    ASSERT_LT(resources.database_path.native().size() + 80,
              static_cast<std::size_t>(MAX_PATH))
        << "Checkpoint tests need room for RocksDB checkpoint file names";
#endif
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = true;
    config.snapshot_dir = resources.database_path.string();
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED") << result.dump();
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, ApprovalDoesNotBypassNewHardBlock) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.denied_collections = {"protected"};
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED");
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, GuardRecheckPrecedesBoundCustomHandler) {
    std::atomic<int> calls{0};
    resources.server->registerTool("delete_entity", "custom", json::object(),
        [&](const json& args) -> json {
            if (++calls == 1) {
                if (const auto decision = themis::server::McpServerTestAccess::guard(
                        *resources.server, "delete_entity", args)) {
                    return *decision;
                }
            }
            return {{"status", "success"}};
        });
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto id = pending["operation_id"].get<std::string>();
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = false;
    config.denied_collections = {"protected"};
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    const auto result = themis::server::McpServerTestAccess::approve(*resources.server, id);
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED") << result.dump();
    EXPECT_EQ(calls.load(), 1);
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(*resources.server, id)["error_code"],
              "OPERATION_NOT_FOUND");
}

TEST_F(McpApprovalTest, MissingGuardDoesNotInvokeBoundHandler) {
    std::atomic<int> calls{0};
    resources.server->registerTool("delete_entity", "custom", json::object(),
        [&](const json& args) -> json {
            ++calls;
            if (const auto decision = themis::server::McpServerTestAccess::guard(
                    *resources.server, "delete_entity", args)) {
                return *decision;
            }
            return {{"status", "success"}};
        });
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    themis::server::McpServerTestAccess::clearGuard(*resources.server);
    const auto result = themis::server::McpServerTestAccess::approve(
        *resources.server, pending["operation_id"].get<std::string>());
    EXPECT_EQ(result["error_code"], "OPERATION_GUARD_UNAVAILABLE") << result.dump();
    EXPECT_EQ(calls.load(), 1);
}

TEST_F(McpApprovalTest, ExpiryDuringSnapshotAuditPreventsExecution) {
#ifdef _WIN32
    ASSERT_LT(resources.database_path.native().size() + 80,
              static_cast<std::size_t>(MAX_PATH))
        << "Checkpoint tests need room for RocksDB checkpoint file names";
#endif
    class BlockingSnapshotAudit final : public themis::utils::AuditLogger {
    public:
        std::promise<void> entered;
        std::shared_future<void> resume;
        void logEvent(const json& event) override {
            if (event.value("event_type", "") == "AI_SNAPSHOT_CREATED") {
                entered.set_value();
                resume.wait();
            }
        }
    };
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    themis::security::AiOperationGuard::Config config;
    config.auto_snapshot = true;
    config.snapshot_dir = resources.database_path.string();
    config.approval_timeout_s = 5;
    themis::server::McpServerTestAccess::setGuard(*resources.server, config);
    auto audit = std::make_shared<BlockingSnapshotAudit>();
    std::promise<void> resume;
    audit->resume = resume.get_future().share();
    auto entered = audit->entered.get_future();
    resources.server->setAuditLogger(audit);
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto id = pending["operation_id"].get<std::string>();
    auto approved = std::async(std::launch::async, [&] {
        return themis::server::McpServerTestAccess::approve(*resources.server, id);
    });
    if (entered.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
        resume.set_value();
        const auto result = approved.get();
        FAIL() << "Snapshot audit did not start: " << result.dump();
    }
    std::this_thread::sleep_for(std::chrono::seconds(6));
    resume.set_value();
    const auto result = approved.get();
    EXPECT_EQ(result["error_code"], "OPERATION_EXPIRED") << result.dump();
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(*resources.server, id)["error_code"],
              "OPERATION_NOT_FOUND");
    const auto read = resources.database->getString("approval-key");
    ASSERT_TRUE(read.has_value()) << read.error().message();
    EXPECT_TRUE(read.value().has_value());
}

TEST_F(McpApprovalTest, ClaimedOperationCannotBeDenied) {
    ASSERT_TRUE(resources.database->put("approval-key", "{}"));
    auto audit = std::make_shared<RecordingAuditLogger>();
    resources.server->setAuditLogger(audit);
    std::promise<void> entered;
    std::promise<void> resume;
    auto continuation = resume.get_future().share();
    resources.server->registerTool("delete_entity", "test", json::object(),
        [this, &entered, continuation](const json& args) {
            if (const auto blocked = themis::server::McpServerTestAccess::guard(
                    *resources.server, "delete_entity", args)) {
                return *blocked;
            }
            entered.set_value();
            continuation.wait();
            return json{{"status", "success"}};
        });
    const auto pending = queueDelete();
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto operation_id = pending["operation_id"].get<std::string>();
    auto approval = std::async(std::launch::async, [&] {
        return themis::server::McpServerTestAccess::approve(*resources.server, operation_id);
    });
    entered.get_future().wait();
    const auto denied = themis::server::McpServerTestAccess::deny(*resources.server, operation_id);
    resume.set_value();
    EXPECT_EQ(denied["status"], "error");
    EXPECT_EQ(denied["error_code"], "ALREADY_EXECUTED");
    EXPECT_EQ(approval.get()["status"], "executed");
    const auto events = audit->events();
    EXPECT_NE(std::find_if(events.begin(), events.end(), [&](const json& event) {
        return event.value("resource", "") == "mcp://ai_deny" &&
               event["details"].value("operation_id", "") == operation_id &&
               event["details"].value("operator_id", "") == "test-operator" &&
               event["details"].value("outcome", "") == "ALREADY_EXECUTED";
    }), events.end());
}

} // namespace
