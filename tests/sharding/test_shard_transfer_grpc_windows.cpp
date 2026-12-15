// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "sharding/shard_rpc_client.h"
#include "sharding/shard_rpc_server.h"
#include "../test_crypto_material_utils.h"

#include <openssl/evp.h>
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;
using themis::sharding::ShardRPCClient;
using themis::sharding::ShardRPCServer;

class FixtureDirectory {
public:
    FixtureDirectory() {
        for (int attempt = 0; attempt < 100; ++attempt) {
            path =
                fs::temp_directory_path() /
                (".themis-shard-grpc-" +
                 std::to_string(::GetCurrentProcessId()) +
                 "-" + std::to_string(attempt));
            std::error_code error;
            if (fs::create_directory(path, error)) {
                return;
            }
            if (error && error != std::errc::file_exists) {
                throw std::system_error(
                    error, "create shard gRPC test directory");
            }
        }
        throw std::runtime_error("could not allocate shard gRPC test directory");
    }

    ~FixtureDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    fs::path path;
};

void writePem(const fs::path& path, const std::string& pem) {
    std::ofstream output(path, std::ios::binary);
    output << pem;
    if (!output) {
        throw std::runtime_error("failed to write test PEM");
    }
}

void writeCertificates(
    const fs::path& root, const std::vector<std::string>& members) {
    std::string trusted_clients;
    std::size_t serial = 1;
    for (const auto& member : members) {
        const auto identity = member + ".test";
        const auto material =
            themis::tests::generateSelfSignedPemMaterial(
                std::to_string(serial++), identity, {identity});
        writePem(root / (member + "-cert.pem"), material.certificate_pem);
        writePem(root / (member + "-key.pem"), material.private_key_pem);
        trusted_clients += material.certificate_pem;
    }
    writePem(root / "trusted-clients.pem", trusted_clients);
}

class WinsockSession {
public:
    WinsockSession() {
        WSADATA data{};
        if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            throw std::system_error(
                ::WSAGetLastError(), std::system_category(),
                "WSAStartup");
        }
        started_ = true;
    }

    ~WinsockSession() {
        if (started_) {
            ::WSACleanup();
        }
    }

private:
    bool started_ = false;
};

int loopbackPort() {
    static const WinsockSession winsock;
    const SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket == INVALID_SOCKET) {
        throw std::system_error(
            ::WSAGetLastError(), std::system_category(), "socket");
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    int length = sizeof(address);
    if (::bind(
            socket,
            reinterpret_cast<sockaddr*>(&address),
            length) != 0 ||
        ::getsockname(
            socket,
            reinterpret_cast<sockaddr*>(&address),
            &length) != 0) {
        const auto error = ::WSAGetLastError();
        ::closesocket(socket);
        throw std::system_error(
            error, std::system_category(), "assign loopback port");
    }
    const auto port = ntohs(address.sin_port);
    ::closesocket(socket);
    return port;
}

std::string sha256(std::string_view payload) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int size = 0;
    if (EVP_Digest(
            payload.data(), payload.size(),
            digest.data(), &size, EVP_sha256(), nullptr) != 1 ||
        size != 32U) {
        throw std::runtime_error("SHA-256 failed");
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int index = 0; index < size; ++index) {
        result.push_back(hex[digest[index] >> 4]);
        result.push_back(hex[digest[index] & 0x0f]);
    }
    return result;
}

ShardRPCClient::Config clientConfig(
    const fs::path& root,
    const std::string& endpoint,
    const std::string& local_node,
    const std::string& peer_node) {
    ShardRPCClient::Config config;
    config.endpoint = endpoint;
    config.timeout_ms = 3000;
    config.tls_cert_path =
        (root / (local_node + "-cert.pem")).string();
    config.tls_key_path =
        (root / (local_node + "-key.pem")).string();
    config.tls_ca_cert_path =
        (root / (peer_node + "-cert.pem")).string();
    config.local_node_id = local_node;
    config.expected_peer_node_id = peer_node;
    config.expected_peer_identity_property =
        "x509_subject_alternative_name";
    config.expected_peer_identity_value = peer_node + ".test";
    return config;
}

ShardRPCServer::Config serverConfig(
    const fs::path& root, const std::string& address) {
    ShardRPCServer::Config config;
    config.listen_address = address;
    config.tls_cert_path = (root / "node2-cert.pem").string();
    config.tls_key_path = (root / "node2-key.pem").string();
    config.tls_ca_cert_path =
        (root / "trusted-clients.pem").string();
    config.enable_mtls = true;
    config.tls_require_client_cert = true;
    return config;
}

TEST(ShardGrpcWindowsProduction, StreamsOnlyTenantAuthorizedBlob) {
    FixtureDirectory fixture;
    writeCertificates(fixture.path, {"node1", "node2", "node3"});
    const std::string payload =
        "adalora-serving-and-portable-artifact-bytes";
    const auto digest = sha256(payload);

    auto config = serverConfig(
        fixture.path,
        "127.0.0.1:" + std::to_string(loopbackPort()));
    config.tensor_fragment_shard_id = "shard-a";
    config.max_tensor_fragment_bytes = 4096;
    config.tensor_fragment_chunk_bytes = 11;
    config.tensor_fragment_identity_bindings = {
        {"x509_subject_alternative_name",
         "node1.test", "principal-a", "tenant-a"},
        {"x509_subject_alternative_name",
         "node3.test", "principal-b", "tenant-b"},
    };
    config.tensor_fragment_stream_reader =
        [payload, digest](
            const std::string& principal,
            const std::string& tenant,
            const std::string& shard,
            const std::string& artifact,
            std::uint64_t max_bytes)
            -> std::optional<
                themis::sharding::TensorFragmentStreamSource> {
            if (principal != "principal-a" ||
                tenant != "tenant-a" ||
                shard != "shard-a" ||
                artifact != "artifact-a" ||
                max_bytes < payload.size()) {
                return std::nullopt;
            }
            return themis::sharding::TensorFragmentStreamSource{
                payload.size(),
                digest,
                [payload](
                    const themis::sharding::
                        TensorFragmentStreamControl&,
                    const themis::sharding::TensorFragmentSink& sink) {
                    for (std::size_t offset = 0;
                         offset < payload.size();
                         offset += 7) {
                        const auto count =
                            std::min<std::size_t>(
                                7, payload.size() - offset);
                        sink(std::span<const char>(
                            payload.data() + offset, count));
                    }
                }};
        };

    ShardRPCServer server(config);
    ASSERT_TRUE(server.start());
    ShardRPCClient client(clientConfig(
        fixture.path, config.listen_address, "node1", "node2"));
    std::string received;
    const auto metadata = client.fetchTensorFragmentToSink(
        "node2", "shard-a", "artifact-a",
        payload.size(), 3000, "windows-stream",
        [&](std::span<const char> bytes) {
            received.append(bytes.data(), bytes.size());
        });
    EXPECT_EQ(received, payload);
    EXPECT_EQ(metadata.sha256, digest);
    EXPECT_EQ(metadata.size_bytes, payload.size());

    ShardRPCClient other_tenant(clientConfig(
        fixture.path, config.listen_address, "node3", "node2"));
    EXPECT_THROW(
        (void)other_tenant.fetchTensorFragmentToSink(
            "node2", "shard-a", "artifact-a",
            payload.size(), 3000, "windows-other",
            [](std::span<const char>) {}),
        std::runtime_error);
    server.stop();
}

TEST(ShardGrpcWindowsProduction, PublishesOnlyBoundOwnerIdentity) {
    FixtureDirectory fixture;
    writeCertificates(fixture.path, {"node1", "node2", "node3"});
    const std::string base_sha(64, 'a');
    auto config = serverConfig(
        fixture.path,
        "127.0.0.1:" + std::to_string(loopbackPort()));
    config.lora_manifest_publish_identity_bindings = {{
        "x509_subject_alternative_name",
        "node1.test",
        "owner-a",
        "trainer-a",
        "tenant-a",
        "node1",
        base_sha,
    }};
    config.lora_manifest_owner_publish_handler =
        [](const std::string& shard_id,
           const nlohmann::json& payload,
           std::chrono::milliseconds timeout) {
            return ShardRPCServer::LoRAManifestPublishResult{
                true,
                42,
                7,
                nlohmann::json{
                    {"schema",
                     "themisdb.lora.manifest-projection.v1"},
                    {"shard_id", shard_id},
                    {"cursor", {{"index", 42}, {"term", 7}}},
                    {"aliases", {
                        {"alias", {
                            {"tenant_id", payload.value(
                                "tenant_id", std::string{})},
                            {"versions", {
                                {"1", {{"manifest", payload}}}}}}}}}},
                std::string{}};
        };

    ShardRPCServer server(config);
    ASSERT_TRUE(server.start());
    const nlohmann::json manifest = {
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "publish"},
        {"request_id", "123e4567-e89b-42d3-a456-426614174000"},
        {"tenant_id", "tenant-a"},
        {"shard_id", "owner-a"},
        {"adapter_id", "adapter-a"},
        {"proposer_node_id", "node1"},
        {"base_model", {{"gguf_sha256", base_sha}}},
    };
    ShardRPCClient client(clientConfig(
        fixture.path, config.listen_address, "node1", "node2"));
    const auto published =
        client.publishLoRAManifest(
            "node2", "owner-a", manifest, 3000);
    EXPECT_TRUE(published.applied);
    EXPECT_EQ(published.raft_index, 42U);
    EXPECT_EQ(published.raft_term, 7U);

    ShardRPCClient unauthorized(clientConfig(
        fixture.path, config.listen_address, "node3", "node2"));
    EXPECT_THROW(
        (void)unauthorized.publishLoRAManifest(
            "node2", "owner-a", manifest, 3000),
        std::runtime_error);
    server.stop();
}

}  // namespace
