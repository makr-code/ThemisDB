// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file test_rpc_grpc_integration_focused.cpp
 * @brief gRPC plugin integration tests: server start, loopback call, graceful shutdown.
 *
 * Test IDs: GRPC-INT-01 through GRPC-INT-09
 *
 * These tests exercise the GRPCServer and GRPCPlugin lifecycle without
 * requiring a real network connection.  When gRPC is available, a loopback
 * server is started on an OS-assigned port; calls go through the gRPC runtime
 * on 127.0.0.1.  All tests are deterministic and require no external state.
 *
 * Compile-time guard: if THEMIS_ENABLE_GRPC is not defined, the tests fall
 * back to interface-only lifecycle assertions that compile without the gRPC
 * runtime.
 *
 * @see src/rpc_grpc/grpc_plugin.cpp — implementation under test
 * @see plugins/rpc/ROADMAP.md — Phase 1 integration-test gate
 */

#include "gtest/gtest.h"
#include "rpc_grpc/grpc_plugin.h"
#include "plugins/rpc_plugin_interface.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <stdlib.h>
#endif

namespace themis {
namespace plugins {
namespace rpc {
namespace grpc_plugin {
namespace test {

namespace {

#ifdef _WIN32
int setTestEnv(const char* name, const char* value) {
    return _putenv_s(name, value ? value : "");
}
#else
int setTestEnv(const char* name, const char* value) {
    return value ? setenv(name, value, 1) : unsetenv(name);
}
#endif

class ScopedEnv {
public:
    ScopedEnv(std::string name, const char* value) : name_(std::move(name)) {
        if (const char* previous = std::getenv(name_.c_str())) {
            previous_ = previous;
        }
        setTestEnv(name_.c_str(), value);
    }

    ~ScopedEnv() {
        if (previous_) {
            setTestEnv(name_.c_str(), previous_->c_str());
        } else {
            setTestEnv(name_.c_str(), nullptr);
        }
    }

private:
    std::string name_;
    std::optional<std::string> previous_;
};

/// Build a minimal insecure server config bound to a loopback OS-assigned port.
RPCServerConfig makeLoopbackConfig() {
    RPCServerConfig cfg;
    cfg.host             = "127.0.0.1";
    cfg.port             = 0;        // 0 = OS-assigned ephemeral port
    cfg.tls_enabled      = false;
    cfg.auth_required    = false;
    cfg.max_connections  = 16;
    cfg.thread_pool_size = 2;
    cfg.connection_timeout_ms = 5000;
    cfg.request_timeout_ms    = 5000;
    return cfg;
}

std::string loadText(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

std::filesystem::path certificateDirectory() {
    return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
           "tests" / "data" / "certificates";
}

std::shared_ptr<grpc::Channel> makeTlsChannel(
    const std::string& address,
    bool with_client_certificate,
    const std::string& server_name = "test.themisdb.com") {
    const auto certificate_dir = certificateDirectory();
    grpc::SslCredentialsOptions options;
    options.pem_root_certs = loadText(certificate_dir / "ca_cert.pem");
    if (with_client_certificate) {
        options.pem_cert_chain = loadText(certificate_dir / "test_cert.pem");
        options.pem_private_key = loadText(certificate_dir / "test_key_2048.pem");
    }
    grpc::ChannelArguments arguments;
    arguments.SetString(GRPC_SSL_TARGET_NAME_OVERRIDE_ARG, server_name);
    return grpc::CreateCustomChannel(
        address, grpc::SslCredentials(options), arguments);
}

bool waitUntilReady(const std::shared_ptr<grpc::Channel>& channel) {
    return channel->WaitForConnected(
        std::chrono::system_clock::now() + std::chrono::seconds(2));
}

} // anonymous namespace

// ============================================================================
// GRPC-INT-01 — GRPCPlugin factory creates a non-null server
// ============================================================================

TEST(GrpcPluginIntegration, INT01_PluginCreatesServer) {
    GRPCPlugin plugin;
    auto server = plugin.createServer();
    ASSERT_NE(server, nullptr);
    EXPECT_EQ(server->getProtocol(), RPCProtocol::GRPC);
}

// ============================================================================
// GRPC-INT-02 — Plugin metadata is non-empty and consistent
// ============================================================================

TEST(GrpcPluginIntegration, INT02_PluginMetadata) {
    GRPCPlugin plugin;
    EXPECT_STRNE(plugin.getName(), "");
    EXPECT_STRNE(plugin.getVersion(), "");
    EXPECT_EQ(plugin.getProtocol(), RPCProtocol::GRPC);
    EXPECT_GT(plugin.getDefaultPort(), 0u);
    EXPECT_STRNE(plugin.getProtocolDescription(), "");
}

// ============================================================================
// GRPC-INT-03 — GRPCPlugin initialize / shutdown lifecycle
// ============================================================================

TEST(GrpcPluginIntegration, INT03_PluginInitializeShutdown) {
    GRPCPlugin plugin;
    EXPECT_TRUE(plugin.initialize(nullptr));
    plugin.shutdown();
    // Re-initialize after shutdown must succeed.
    EXPECT_TRUE(plugin.initialize(nullptr));
    plugin.shutdown();
}

// ============================================================================
// GRPC-INT-04 — GRPCServer initial state: not running, empty address
// ============================================================================

TEST(GrpcPluginIntegration, INT04_ServerInitialState) {
    GRPCServer server;
    EXPECT_FALSE(server.isRunning());
    EXPECT_EQ(server.getAddress(), "");
}

// ============================================================================
// GRPC-INT-05 — initialize() returns true for a valid insecure config
// ============================================================================

TEST(GrpcPluginIntegration, INT05_ServerInitializeInsecure) {
    GRPCServer server;
    const auto cfg = makeLoopbackConfig();
    EXPECT_TRUE(server.initialize(cfg));
    // After initialize the server must still not be running.
    EXPECT_FALSE(server.isRunning());
}

// ============================================================================
// GRPC-INT-06 — initialize() rejects TLS config with missing cert files (fail-closed)
// ============================================================================

TEST(GrpcPluginIntegration, INT06_InitializeFailClosedMissingCerts) {
    GRPCServer server;
    RPCServerConfig cfg = makeLoopbackConfig();
    cfg.tls_enabled     = true;
    cfg.tls_cert_path   = "/nonexistent/server.crt";
    cfg.tls_key_path    = "/nonexistent/server.key";
    cfg.tls_ca_cert_path= "/nonexistent/ca.crt";

    // initialize() must return false when cert files cannot be read.
    EXPECT_FALSE(server.initialize(cfg));
    EXPECT_FALSE(server.isRunning());
}

TEST(GrpcPluginIntegration, INT10_DevelopmentPlaintextAdminRequiresLoopback) {
    ScopedEnv production_mode("THEMIS_PRODUCTION_MODE", "0");
    ScopedEnv environment("THEMIS_ENVIRONMENT", "development");

    GRPCServer external_server;
    RPCServerConfig external_config = makeLoopbackConfig();
    external_config.host = "0.0.0.0";
    external_config.extra_config["admin_port"] = "52350";
    ASSERT_TRUE(external_server.initialize(external_config));
    EXPECT_FALSE(external_server.start());
    EXPECT_FALSE(external_server.isRunning());
    EXPECT_TRUE(external_server.getAdminAddress().empty());

    GRPCServer loopback_server;
    RPCServerConfig loopback_config = makeLoopbackConfig();
    loopback_config.extra_config["admin_port"] = "52351";
    ASSERT_TRUE(loopback_server.initialize(loopback_config));
    ASSERT_TRUE(loopback_server.start());
    EXPECT_EQ("127.0.0.1:52351", loopback_server.getAdminAddress());
    EXPECT_TRUE(waitUntilReady(
        grpc::CreateChannel(loopback_server.getAdminAddress(),
                            grpc::InsecureChannelCredentials())));
    loopback_server.stop();
}

TEST(GrpcPluginIntegration, INT11_ProductionRejectsPlaintextAdminListener) {
    ScopedEnv production_mode("THEMIS_PRODUCTION_MODE", "1");
    ScopedEnv environment("THEMIS_ENVIRONMENT", "production");

    for (const auto& host : {"127.0.0.1", "0.0.0.0"}) {
        GRPCServer server;
        RPCServerConfig config = makeLoopbackConfig();
        config.host = host;
        config.extra_config["admin_port"] = "52352";
        ASSERT_TRUE(server.initialize(config));
        EXPECT_FALSE(server.start());
        EXPECT_FALSE(server.isRunning());
        EXPECT_TRUE(server.getAdminAddress().empty());
    }
}

TEST(GrpcPluginIntegration, INT12_AdminListenerUsesServerTlsCredentials) {
    ScopedEnv production_mode("THEMIS_PRODUCTION_MODE", "1");
    ScopedEnv environment("THEMIS_ENVIRONMENT", "production");
    const auto certificate_dir = certificateDirectory();

    GRPCServer server;
    RPCServerConfig config = makeLoopbackConfig();
    config.host = "0.0.0.0";
    config.tls_enabled = true;
    config.auth_required = false;
    config.tls_cert_path = (certificate_dir / "test_cert.pem").string();
    config.tls_key_path = (certificate_dir / "test_key_2048.pem").string();
    config.tls_ca_cert_path = (certificate_dir / "ca_cert.pem").string();
    config.extra_config["admin_port"] = "52353";

    ASSERT_TRUE(server.initialize(config));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(waitUntilReady(
        makeTlsChannel("127.0.0.1:52353", false)));
    EXPECT_FALSE(grpc::CreateChannel(
        "127.0.0.1:52353",
        grpc::InsecureChannelCredentials())->WaitForConnected(
            std::chrono::system_clock::now() + std::chrono::milliseconds(250)));
    server.stop();
}

TEST(GrpcPluginIntegration, INT13_AdminListenerUsesMtlsClientPolicy) {
    ScopedEnv production_mode("THEMIS_PRODUCTION_MODE", "1");
    ScopedEnv environment("THEMIS_ENVIRONMENT", "production");
    const auto certificate_dir = certificateDirectory();

    GRPCServer server;
    RPCServerConfig config = makeLoopbackConfig();
    config.tls_enabled = true;
    config.auth_required = true;
    config.tls_cert_path = (certificate_dir / "test_cert.pem").string();
    config.tls_key_path = (certificate_dir / "test_key_2048.pem").string();
    config.tls_ca_cert_path = (certificate_dir / "ca_cert.pem").string();
    config.extra_config["admin_port"] = "52354";

    ASSERT_TRUE(server.initialize(config));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(waitUntilReady(
        makeTlsChannel("127.0.0.1:52354", true)));
    EXPECT_FALSE(makeTlsChannel("127.0.0.1:52354", false)->WaitForConnected(
        std::chrono::system_clock::now() + std::chrono::milliseconds(250)));
    server.stop();
}

TEST(GrpcPluginIntegration, INT14_InvalidTlsFilesDoNotStartAdminListener) {
    const auto test_dir =
        std::filesystem::temp_directory_path() / "themis_rpc_grpc_invalid_admin_tls";
    std::filesystem::remove_all(test_dir);
    std::filesystem::create_directories(test_dir);
    const auto cert_path = test_dir / "server.pem";
    const auto key_path = test_dir / "server-key.pem";
    const auto ca_path = test_dir / "ca.pem";
    for (const auto& path : {cert_path, key_path, ca_path}) {
        std::ofstream(path) << "not a PEM credential";
    }

    GRPCServer server;
    RPCServerConfig config = makeLoopbackConfig();
    config.tls_enabled = true;
    config.auth_required = true;
    config.tls_cert_path = cert_path.string();
    config.tls_key_path = key_path.string();
    config.tls_ca_cert_path = ca_path.string();
    config.extra_config["admin_port"] = "52355";
    ASSERT_TRUE(server.initialize(config));
    EXPECT_FALSE(server.start());
    EXPECT_FALSE(server.isRunning());
    EXPECT_TRUE(server.getAdminAddress().empty());
    std::filesystem::remove_all(test_dir);
}

// ============================================================================
// GRPC-INT-07 — start() / stop() cycle; isRunning() tracks state correctly
// ============================================================================

TEST(GrpcPluginIntegration, INT07_StartStopCycle) {
    GRPCServer server;
    const auto cfg = makeLoopbackConfig();
    ASSERT_TRUE(server.initialize(cfg));

#if defined(THEMIS_ENABLE_GRPC)
    // With the gRPC runtime available, start a real in-process server.
    EXPECT_TRUE(server.start());
    EXPECT_TRUE(server.isRunning());

    // A non-empty address is returned once the server is bound.
    EXPECT_NE(server.getAddress(), "");

    // Brief settling time to let the gRPC completion queue thread start.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    server.stop();
    EXPECT_FALSE(server.isRunning());
#else
    // Without gRPC runtime, verify that the state stays consistent.
    // start() may fail gracefully if the gRPC library is unavailable at link
    // time; what matters is that it does not throw and isRunning() is accurate.
    const bool started = server.start();
    if (started) {
        EXPECT_TRUE(server.isRunning());
        server.stop();
        EXPECT_FALSE(server.isRunning());
    } else {
        EXPECT_FALSE(server.isRunning());
    }
#endif
}

// ============================================================================
// GRPC-INT-09 — TLS reload restarts the listener with validated credentials
// ============================================================================

TEST(GrpcPluginIntegration, INT09_TlsReloadRestartsListener) {
#if defined(THEMIS_ENABLE_GRPC)
    const auto repository_root =
        std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    const auto certificate_dir = repository_root / "tests" / "data" / "certificates";

    RPCServerConfig config = makeLoopbackConfig();
    config.tls_enabled = true;
    config.auth_required = false;
    config.tls_cert_path = (certificate_dir / "test_cert.pem").string();
    config.tls_key_path = (certificate_dir / "test_key_2048.pem").string();
    config.tls_ca_cert_path = (certificate_dir / "ca_cert.pem").string();
    config.extra_config["admin_port"] = "52356";

    GRPCServer server;
    ASSERT_TRUE(server.initialize(config));
    ASSERT_TRUE(server.start());

    EXPECT_TRUE(server.reloadTls(
        (certificate_dir / "test_cert_3072.pem").string(),
        (certificate_dir / "test_key_3072.pem").string(),
        (certificate_dir / "ca_cert.pem").string()));
    EXPECT_TRUE(server.isRunning());
    EXPECT_TRUE(waitUntilReady(
        makeTlsChannel("127.0.0.1:52356", false, "test-3072.themisdb.com")));

    EXPECT_FALSE(server.reloadTls(
        (certificate_dir / "missing_cert.pem").string(),
        (certificate_dir / "missing_key.pem").string(),
        (certificate_dir / "missing_ca.pem").string()));
    EXPECT_TRUE(server.isRunning());
    server.stop();
#else
    GTEST_SKIP() << "TLS reload requires the gRPC runtime";
#endif
}

// ============================================================================
// GRPC-INT-08 — Double stop() is a no-op (idempotent shutdown)
// ============================================================================

TEST(GrpcPluginIntegration, INT08_DoubleStopIsIdempotent) {
    GRPCServer server;
    const auto cfg = makeLoopbackConfig();
    ASSERT_TRUE(server.initialize(cfg));

#if defined(THEMIS_ENABLE_GRPC)
    ASSERT_TRUE(server.start());
    ASSERT_TRUE(server.isRunning());

    server.stop();
    EXPECT_FALSE(server.isRunning());

    // Second stop() must not throw or crash.
    EXPECT_NO_THROW(server.stop());
    EXPECT_FALSE(server.isRunning());
#else
    const bool started = server.start();
    if (started) {
        server.stop();
        EXPECT_NO_THROW(server.stop());
    }
    EXPECT_FALSE(server.isRunning());
#endif
}

} // namespace test
} // namespace grpc_plugin
} // namespace rpc
} // namespace plugins
} // namespace themis
