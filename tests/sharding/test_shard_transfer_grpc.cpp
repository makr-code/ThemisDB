// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#if defined(__linux__)

#include "sharding/shard_rpc_client.h"
#include "sharding/shard_rpc_server.h"
#include "sharding/shard_range_snapshot.h"
#include "sharding/shard_transfer_executor.h"
#include "sharding/shard_transfer_store.h"
#include "sharding/raft_consensus.h"
#include "sharding/raft_db_state_machine.h"
#include "sharding/raft_log.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "sharding/static_federation_config.h"
#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "llm/lora_framework/domain_follower.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/hlc.h"
#include "storage/key_schema.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/zstd_codec.h"
#include "shard_rpc.grpc.pb.h"

#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER)
#include "distributed_tensor/shard_rpc_fragment_fetcher.h"
#include "distributed_tensor/graph_summary_projection.h"
#include "distributed_tensor/local_projection_publisher.h"
#include "sharding/shard_artifact_fragment_store.h"
#include "tensor/adapter_repository.h"
#include "../../src/distributed_tensor/startup_projection.h"
#endif

#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_GRAPH)
#include "rag/graph_truth_validator.h"
#endif

#include "../test_crypto_material_utils.h"

#include <grpcpp/grpcpp.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <atomic>
#include <arpa/inet.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

extern char** environ;

namespace {

namespace fs = std::filesystem;
namespace rpc = themis::sharding::proto;
using themis::sharding::ShardRPCServer;
using themis::sharding::ShardRPCClient;
using themis::sharding::AutoRebalancer;
using themis::sharding::ShardTransferManifest;
using themis::sharding::ShardTransferStore;
using namespace std::chrono_literals;

[[nodiscard]] themisdb::sharding::RaftShardManager::Config raftManagerConfig(
    const fs::path& root, const std::vector<std::string>& members,
    const std::map<std::string, std::string>& addresses,
    const std::string& local_node_id = "node1");

constexpr char kReceiverMode[] = "--shard-transfer-receiver";
constexpr char kRaftReceiverMode[] = "--raft-peer-receiver";
constexpr char kRaftManualRestartReceiverMode[] = "--raft-manual-restart-peer-receiver";
constexpr char kRaftDbReceiverMode[] = "--raft-db-peer-receiver";
constexpr char kRaftDbCrashReceiverMode[] = "--raft-db-crash-peer-receiver";
constexpr char kRaftLeaderMode[] = "--raft-leader-process";
constexpr char kSource[] = "source-shard";
constexpr char kTarget[] = "target-shard";
constexpr char kSourceIdentity[] = "source.test";
constexpr char kRaftGroup[] = "payments";
constexpr std::uint64_t kEpoch = 17;
const std::string kValue(ShardTransferStore::kMaxChunkBytes - 9, 'v');
// Two canonical records, with the first record ending exactly at the chunk boundary.
const std::string kFirstPayload = std::string("\0\0\0\1\0\x0f\xff\xf7" "a", 9) + kValue;
constexpr std::string_view kSecondPayload("\0\0\0\1\0\0\0\3" "zb\0c", 12);

[[nodiscard]] std::string sha256(std::string_view payload) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (EVP_Digest(payload.data(), payload.size(), digest, &length, EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("could not digest test payload");
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (unsigned int i = 0; i < length; ++i) {
        result.push_back(hex[digest[i] >> 4]);
        result.push_back(hex[digest[i] & 15]);
    }
    return result;
}

[[nodiscard]] std::vector<std::pair<std::string, std::string>> decodeRecords(std::string_view bytes) {
    std::vector<std::pair<std::string, std::string>> records;
    while (!bytes.empty()) {
        if (bytes.size() < 8) {
            throw std::runtime_error("truncated canonical record header");
        }
        const auto read_size = [&](std::size_t offset) {
            std::uint32_t size = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                size = (size << 8) | static_cast<unsigned char>(bytes[offset + i]);
            }
            return size;
        };
        const auto key_size = read_size(0);
        const auto value_size = read_size(4);
        bytes.remove_prefix(8);
        const auto record_size = static_cast<std::uint64_t>(key_size) + value_size;
        if (record_size > bytes.size()) {
            throw std::runtime_error("truncated canonical record");
        }
        records.emplace_back(bytes.substr(0, key_size), bytes.substr(key_size, value_size));
        bytes.remove_prefix(static_cast<std::size_t>(record_size));
    }
    return records;
}

[[nodiscard]] auto snapshotFor(const std::string& id) {
    ShardTransferManifest manifest;
    manifest.id = id;
    manifest.source = kSource;
    manifest.target = kTarget;
    manifest.range_start = 100;
    manifest.range_end = 200;
    manifest.epoch = kEpoch;
    manifest.watermark = "42";
    return themis::sharding::materializeShardRangeSnapshot(std::move(manifest), [](const auto& visit) {
        visit(100, "a", kValue);
        visit(199, "z", std::string_view("b\0c", 3));
    });
}

[[nodiscard]] ShardTransferManifest assignment(const std::string& id) {
    return snapshotFor(id).manifest;
}

[[nodiscard]] rpc::ShardTransferManifest prepareRequest(const ShardTransferManifest& manifest) {
    rpc::ShardTransferManifest request;
    request.set_migration_id(manifest.id);
    request.set_source_shard(manifest.source);
    request.set_target_shard(manifest.target);
    request.set_range_start(manifest.range_start);
    request.set_range_end(manifest.range_end);
    request.set_topology_epoch(manifest.epoch);
    request.set_snapshot_watermark(manifest.watermark);
    request.set_chunks(manifest.chunks);
    request.set_bytes(manifest.bytes);
    request.set_sha256(manifest.sha256);
    return request;
}

[[nodiscard]] rpc::ShardTransferChunk chunk(
    const std::string& id, std::uint64_t index, std::string_view payload) {
    rpc::ShardTransferChunk request;
    request.set_migration_id(id);
    request.set_index(index);
    request.set_payload(payload.data(), payload.size());
    request.set_sha256(sha256(payload));
    return request;
}

class FixtureDirectory {
public:
    explicit FixtureDirectory(const fs::path& directory = ".") {
        for (int attempt = 0; attempt < 100; ++attempt) {
            path = directory / (".shard-transfer-grpc-" + std::to_string(::getpid()) +
                                "-" + std::to_string(attempt));
            if (::mkdir(path.c_str(), 0700) == 0) {
                return;
            }
            if (errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(), "mkdir test directory");
            }
        }
        throw std::runtime_error("could not allocate shard transfer test directory");
    }
    FixtureDirectory(const FixtureDirectory&) = delete;
    FixtureDirectory& operator=(const FixtureDirectory&) = delete;
    ~FixtureDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    fs::path path;
};

void writePem(const fs::path& path, const std::string& pem) {
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(path);
    out << pem;
    out.close();
}

[[nodiscard]] int loopbackPort() {
    // ShardRPCServer has no selected-port accessor. Hold an ephemeral port
    // just long enough for the OS to choose it, then hand it to the receiver.
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category(), "socket");
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(addr);
    const int rc = ::bind(fd, reinterpret_cast<const sockaddr*>(&addr), len) == 0
        ? ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len)
        : -1;
    const int error = errno;
    ::close(fd);
    if (rc != 0) {
        throw std::system_error(error, std::generic_category(), "assign loopback port");
    }
    return ntohs(addr.sin_port);
}

class ReceiverProcess {
public:
    ReceiverProcess() = default;
    ReceiverProcess(const ReceiverProcess&) = delete;
    ReceiverProcess& operator=(const ReceiverProcess&) = delete;
    ~ReceiverProcess() {
        if (pid_ > 0) {
            (void)crash();
        }
    }

    [[nodiscard]] std::string start(const fs::path& root, bool seed, bool advance_epoch = false) {
        const auto port = std::to_string(loopbackPort());
        const auto parent = std::to_string(::getpid());
        const std::string path = root.string();
        // Exec instead of forking a live gRPC runtime on receiver restart.
        char* const argv[] = {
            const_cast<char*>("/proc/self/exe"),
            const_cast<char*>(kReceiverMode),
            const_cast<char*>(path.c_str()),
            const_cast<char*>(port.c_str()),
            const_cast<char*>(seed ? "seed" : (advance_epoch ? "advance-epoch" : "restart")),
            const_cast<char*>(parent.c_str()),
            nullptr,
        };
        const int error = ::posix_spawn(&pid_, argv[0], nullptr, nullptr, argv, environ);
        if (error != 0) {
            pid_ = -1;
            throw std::system_error(error, std::generic_category(), "spawn shard receiver");
        }
        return "localhost:" + port;
    }

    [[nodiscard]] bool crash() {
        const int killed = ::kill(pid_, SIGKILL);
        int status = 0;
        pid_t finished;
        do {
            finished = ::waitpid(pid_, &status, 0);
        } while (finished < 0 && errno == EINTR);
        pid_ = -1;
        return killed == 0 && finished > 0 && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
    }

private:
    pid_t pid_ = -1;
};

[[nodiscard]] int runReceiver(const fs::path& root, const std::string& port,
                              std::string_view mode, pid_t parent) {
    // Do not leave a receiver behind if CTest times out and kills the sender.
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
        return EXIT_FAILURE;
    }
    const auto epoch = kEpoch + (mode == "advance-epoch" ? 1u : 0u);
    auto store = std::make_shared<ShardTransferStore>(
        (root / "stage").string(), kTarget, [epoch](const ShardTransferManifest& manifest) {
            return manifest.source == kSource && manifest.target == kTarget &&
                   manifest.epoch == epoch && manifest.range_start == 100 &&
                   manifest.range_end == 200;
        });
    if (mode == "seed") {
        for (const char* id : {"resume", "abort", "bad-digest", "assigned-transfer-id"}) {
            store->assign(assignment(id), kSource);
        }
    }
    ShardRPCServer::Config config;
    config.listen_address = "127.0.0.1:" + port;
    config.tls_cert_path = (root / "receiver-cert.pem").string();
    config.tls_key_path = (root / "receiver-key.pem").string();
    config.tls_ca_cert_path = (root / "trusted-clients.pem").string();
    config.transfer_identity_bindings = {
        {"x509_subject_alternative_name", kSourceIdentity, kSource},
    };
    config.transfer_store = std::move(store);
    ShardRPCServer server(config);
    if (!server.start()) {
        std::cerr << "shard transfer receiver failed to start\n";
        return EXIT_FAILURE;
    }
    server.wait();
    return EXIT_SUCCESS;
}

class RaftPeerProcess {
public:
    enum class ElectionMode { Normal, ManualRestart };

    RaftPeerProcess() = default;
    RaftPeerProcess(const RaftPeerProcess&) = delete;
    RaftPeerProcess& operator=(const RaftPeerProcess&) = delete;
    ~RaftPeerProcess() {
        if (pid_ > 0) {
            (void)crash();
        }
    }

    [[nodiscard]] std::string start(
        const fs::path& root, const std::string& node_id,
        const std::vector<std::string>& members,
        const std::map<std::string, std::string>& peer_addresses = {},
        std::optional<std::string> forced_port = std::nullopt,
        bool db_apply = false,
        ElectionMode election_mode = ElectionMode::Normal,
        bool pause_before_db_apply = false) {
        if (pause_before_db_apply && !db_apply) {
            throw std::invalid_argument(
                "the DB-apply crash gate requires a DB-backed Raft peer");
        }
        if (election_mode == ElectionMode::ManualRestart &&
            (db_apply || !peer_addresses.empty())) {
            throw std::invalid_argument("manual restart mode requires a standalone Raft peer");
        }
        const auto port = forced_port.has_value()
                              ? *forced_port
                              : std::to_string(loopbackPort());
        const auto parent = std::to_string(::getpid());
        const auto path = root.string();
        std::string member_list;
        std::string address_list;
        for (const auto& member : members) {
            if (!member_list.empty()) {
                member_list.push_back(',');
            }
            member_list += member;

            const auto address = peer_addresses.find(member);
            if (address != peer_addresses.end()) {
                if (!address_list.empty()) {
                    address_list.push_back(';');
                }
                address_list += member + "=" + address->second;
            }
        }

        // Exec instead of forking a live gRPC runtime on restart.
        const char* receiver_mode =
            pause_before_db_apply ? kRaftDbCrashReceiverMode
            : db_apply ? kRaftDbReceiverMode
            : election_mode == ElectionMode::ManualRestart
                ? kRaftManualRestartReceiverMode
                : kRaftReceiverMode;
        char* const argv[] = {
            const_cast<char*>("/proc/self/exe"),
            const_cast<char*>(receiver_mode),
            const_cast<char*>(path.c_str()),
            const_cast<char*>(port.c_str()),
            const_cast<char*>(node_id.c_str()),
            const_cast<char*>(member_list.c_str()),
            const_cast<char*>(address_list.c_str()),
            const_cast<char*>(parent.c_str()),
            nullptr,
        };
        const int error = ::posix_spawn(&pid_, argv[0], nullptr, nullptr, argv, environ);
        if (error != 0) {
            pid_ = -1;
            throw std::system_error(error, std::generic_category(), "spawn Raft peer");
        }
        return "localhost:" + port;
    }

    [[nodiscard]] bool crash() {
        if (pid_ <= 0) {
            return false;
        }
        const int killed = ::kill(pid_, SIGKILL);
        int status = 0;
        pid_t finished;
        do {
            finished = ::waitpid(pid_, &status, 0);
        } while (finished < 0 && errno == EINTR);
        pid_ = -1;
        return killed == 0 && finished > 0 && WIFSIGNALED(status) &&
               WTERMSIG(status) == SIGKILL;
    }

    // Reap unexpected exits so that a dead child cannot masquerade as an
    // idle follower until the watermark deadline.
    [[nodiscard]] std::optional<std::string> unexpectedExit() {
        if (pid_ <= 0) {
            return "process is not running";
        }
        int status = 0;
        pid_t finished;
        do {
            finished = ::waitpid(pid_, &status, WNOHANG);
        } while (finished < 0 && errno == EINTR);
        if (finished == 0) {
            return std::nullopt;
        }
        if (finished < 0) {
            return "waitpid failed: " + std::string(std::strerror(errno));
        }
        pid_ = -1;
        if (WIFEXITED(status)) {
            return "exited with status " + std::to_string(WEXITSTATUS(status));
        }
        if (WIFSIGNALED(status)) {
            return "terminated by signal " + std::to_string(WTERMSIG(status));
        }
        return "unexpected process state";
    }

private:
    pid_t pid_ = -1;
};

class RaftLeaderProcess {
public:
    RaftLeaderProcess() = default;
    RaftLeaderProcess(const RaftLeaderProcess&) = delete;
    RaftLeaderProcess& operator=(const RaftLeaderProcess&) = delete;
    ~RaftLeaderProcess() {
        if (pid_ > 0) {
            (void)crash();
        }
    }

    [[nodiscard]] std::string start(
        const fs::path& root, const std::string& leader_port,
        const std::vector<std::string>& members,
        const std::map<std::string, std::string>& peer_addresses,
        bool commit_on_start = true) {
        const auto parent = std::to_string(::getpid());
        const auto path = root.string();
        const auto startup_mode = commit_on_start ? "commit" : "recover";
        std::string member_list;
        std::string address_list;
        for (const auto& member : members) {
            if (!member_list.empty()) {
                member_list.push_back(',');
            }
            member_list += member;

            const auto address = peer_addresses.find(member);
            if (address != peer_addresses.end()) {
                if (!address_list.empty()) {
                    address_list.push_back(';');
                }
                address_list += member + "=" + address->second;
            }
        }

        char* const argv[] = {
            const_cast<char*>("/proc/self/exe"),
            const_cast<char*>(kRaftLeaderMode),
            const_cast<char*>(path.c_str()),
            const_cast<char*>(leader_port.c_str()),
            const_cast<char*>(member_list.c_str()),
            const_cast<char*>(address_list.c_str()),
            const_cast<char*>(parent.c_str()),
            const_cast<char*>(startup_mode),
            nullptr,
        };
        const int error = ::posix_spawn(&pid_, argv[0], nullptr, nullptr, argv, environ);
        if (error != 0) {
            pid_ = -1;
            throw std::system_error(error, std::generic_category(), "spawn Raft leader");
        }
        return "localhost:" + leader_port;
    }

    [[nodiscard]] bool crash() {
        if (pid_ <= 0) {
            return false;
        }
        const int killed = ::kill(pid_, SIGKILL);
        int status = 0;
        pid_t finished;
        do {
            finished = ::waitpid(pid_, &status, 0);
        } while (finished < 0 && errno == EINTR);
        pid_ = -1;
        return killed == 0 && finished > 0 && WIFSIGNALED(status) &&
               WTERMSIG(status) == SIGKILL;
    }

private:
    pid_t pid_ = -1;
};

[[nodiscard]] int runRaftReceiver(
    const fs::path& root, const std::string& port, const std::string& node_id,
    const std::vector<std::string>& members, const std::string& address_list,
    pid_t parent, bool manual_restart) {
    // Do not leave a peer behind if the test runner kills the parent.
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
        return EXIT_FAILURE;
    }

    std::map<std::string, std::string> peer_addresses;
    std::size_t start = 0;
    while (start < address_list.size()) {
        const auto separator = address_list.find(';', start);
        const auto item = address_list.substr(
            start, separator == std::string::npos
                       ? std::string::npos
                       : separator - start);
        const auto equals = item.find('=');
        if (equals == std::string::npos) {
            return EXIT_FAILURE;
        }
        peer_addresses.emplace(item.substr(0, equals), item.substr(equals + 1));
        if (separator == std::string::npos) {
            break;
        }
        start = separator + 1;
    }

    if (peer_addresses.empty()) {
        themisdb::sharding::RaftConsensus::Config raft_config;
        raft_config.raft_config.node_id = node_id;
        raft_config.raft_config.cluster_members = members;
        raft_config.raft_config.persistence_path =
            (root / (node_id + ".journal")).string();
        // The manual restart test sends same-term RPCs after stopping peers.
        // Keep follower elections beyond its 90-second CTest timeout.
        raft_config.raft_config.election_timeout_min_ms = manual_restart ? 180000 : 1000;
        raft_config.raft_config.election_timeout_max_ms = manual_restart ? 190000 : 1200;
        auto raft =
            std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);

        ShardRPCServer::Config server_config;
        server_config.listen_address = "127.0.0.1:" + port;
        server_config.tls_cert_path = (root / (node_id + "-cert.pem")).string();
        server_config.tls_key_path = (root / (node_id + "-key.pem")).string();
        server_config.tls_ca_cert_path = (root / "trusted-clients.pem").string();
        for (const auto& member : members) {
            server_config.raft_identity_bindings.push_back(
                {"x509_subject_alternative_name", member + ".test", member});
        }
        server_config.raft_group_resolver =
            [raft](const std::string& group_id)
                -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
                if (group_id == kRaftGroup) {
                    return raft;
                }
                return {};
            };
        ShardRPCServer server(server_config);
        if (!server.start()) {
            std::cerr << "Raft peer failed to start\n";
            return EXIT_FAILURE;
        }
        raft->start();
        server.wait();
        return EXIT_SUCCESS;
    }

    themisdb::sharding::RaftShardManager::Config manager_config =
        raftManagerConfig(root, members, peer_addresses, node_id);
    manager_config.raft_config.raft_config.election_timeout_min_ms = 3000;
    manager_config.raft_config.raft_config.election_timeout_max_ms = 3500;
    themisdb::sharding::RaftShardManager manager(manager_config);
    if (!manager.initializeShard(kRaftGroup, members)) {
        return EXIT_FAILURE;
    }
    const auto raft = manager.getRaftInstance(kRaftGroup);
    if (!raft) {
        return EXIT_FAILURE;
    }

    ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + port;
    server_config.tls_cert_path = (root / (node_id + "-cert.pem")).string();
    server_config.tls_key_path = (root / (node_id + "-key.pem")).string();
    server_config.tls_ca_cert_path = (root / "trusted-clients.pem").string();
    for (const auto& member : members) {
        server_config.raft_identity_bindings.push_back(
            {"x509_subject_alternative_name", member + ".test", member});
    }
    server_config.raft_group_resolver =
        [raft](const std::string& group_id)
            -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
            if (group_id == kRaftGroup) {
                return raft;
            }
            return {};
        };

    ShardRPCServer server(server_config);
    if (!server.start()) {
        std::cerr << "Raft peer failed to start\n";
        return EXIT_FAILURE;
    }
    if (!manager.startShard(kRaftGroup)) {
        std::cerr << "Raft peer failed to start its consensus group\n";
        return EXIT_FAILURE;
    }
    const auto ready = root / (node_id + ".ready");
    const auto state_path = root / (node_id + ".state");
    while (true) {
        std::ofstream state_marker(state_path);
        if (!state_marker) {
            std::cerr << "Raft peer failed to write its state marker\n";
            return EXIT_FAILURE;
        }
        state_marker << raft->getCurrentTerm() << '\n'
                     << raft->getRaftState().getLog().getCommitIndex() << '\n';
        state_marker.close();
        if (!state_marker) {
            std::cerr << "Raft peer failed to persist its state marker\n";
            return EXIT_FAILURE;
        }

        if (raft->isLeader()) {
            std::ofstream marker(ready);
            marker << raft->getCurrentTerm() << '\n'
                   << raft->getRaftState().getLog().getCommitIndex() << '\n';
            marker.close();
        }
        std::this_thread::sleep_for(20ms);
    }
}

constexpr char kDbGeneration[] = "grpc-db-test-generation";

class LocalRaftDb {
public:
    LocalRaftDb(const fs::path& path, bool genesis) {
        themis::RocksDBWrapper::Config config;
        config.db_path = path.string();
        config.memtable_size_mb = 16;
        config.block_cache_size_mb = 16;
        storage = std::make_shared<themis::RocksDBWrapper>(config);
        if (!storage->open()) {
            throw std::runtime_error("could not open test replica DB: " + path.string());
        }
        index = std::make_shared<themis::SecondaryIndexManager>(*storage);
        machine = std::make_shared<themisdb::sharding::RaftDbStateMachine>(
            storage, index,
            themisdb::sharding::RaftDbStateMachine::Config{kRaftGroup, kDbGeneration});
        if (genesis) {
            const auto result = machine->initializeEmptyDatabase();
            if (!result.successful()) {
                throw std::runtime_error("could not initialize replica DB: " + result.error);
            }
        }
    }

    LocalRaftDb(const LocalRaftDb&) = delete;
    LocalRaftDb& operator=(const LocalRaftDb&) = delete;
    ~LocalRaftDb() {
        machine.reset();
        index.reset();
        if (storage) {
            storage->close();
        }
    }

    std::shared_ptr<themis::RocksDBWrapper> storage;
    std::shared_ptr<themis::SecondaryIndexManager> index;
    std::shared_ptr<themisdb::sharding::RaftDbStateMachine> machine;
};

// The parent waits for a matching observation before the next proposal. The
// reads and marker are test-only IPC, not a transactional read API or a
// linearizability assertion.
[[nodiscard]] nlohmann::json raftDbObservation(LocalRaftDb& db) {
    const auto watermark = db.machine->getAppliedWatermark();
    if (!watermark.successful() || !watermark.watermark) {
        throw std::runtime_error("cannot read DB watermark: " + watermark.error);
    }
    nlohmann::json observation{
        {"generation", watermark.watermark->database_generation},
        {"index", watermark.watermark->index},
        {"term", watermark.watermark->term},
        {"alice", nullptr},
        {"bob", nullptr},
        {"emails", nlohmann::json::object()}};
    for (const auto* key : {"alice", "bob"}) {
        const auto value = db.storage->get(
            themis::KeySchema::makeRelationalKey("users", key));
        if (value) {
            observation[key] = *value;
        }
    }
    for (const auto* email : {"first@example.test", "updated@example.test",
                              "recreated@example.test",
                              "committed@example.test"}) {
        const auto matches = db.index->scanKeysEqual("users", "email", email);
        if (!matches.first.ok) {
            throw std::runtime_error("cannot scan test index: " + matches.first.message);
        }
        observation["emails"][email] = matches.second;
    }
    return observation;
}

[[nodiscard]] int runRaftDbReceiver(
    const fs::path& root, const std::string& port, const std::string& node_id,
    const std::vector<std::string>& members, pid_t parent,
    bool pause_before_db_apply) {
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
        return EXIT_FAILURE;
    }
    LocalRaftDb db(root / (node_id + ".db"), false);
    auto config = raftManagerConfig(root, members, {}, node_id);
    // The test drives AppendEntries over mTLS from node1. Followers must not
    // independently elect while their peers are deliberately stopped.
    config.raft_peer_config_resolver = {};
    config.raft_config.raft_config.election_timeout_min_ms = 180000;
    config.raft_config.raft_config.election_timeout_max_ms = 190000;
    config.raft_db_state_machine_resolver =
        [machine = db.machine](const std::string& group) {
            return group == kRaftGroup ? machine : nullptr;
        };
    themisdb::sharding::RaftShardManager manager(config);
    // Startup replay completes here, before the mTLS server can become ready.
    if (!manager.initializeShard(kRaftGroup, members)) {
        return EXIT_FAILURE;
    }
    const auto raft = manager.getRaftInstance(kRaftGroup);
    if (!raft) {
        return EXIT_FAILURE;
    }
    if (pause_before_db_apply) {
        const auto gate_path = root / (node_id + ".before-db-apply");
        const auto machine = db.machine;
        raft->setCommittedEntriesCallback(
            [machine, gate_path](const themisdb::sharding::RaftLog& log,
                                 std::string& error) {
                const auto watermark = machine->getAppliedWatermark();
                if (!watermark.successful() || !watermark.watermark) {
                    error = "cannot read DB watermark before committed apply: " +
                            watermark.error;
                    return false;
                }

                if (log.getCommitIndex() > watermark.watermark->index) {
                    const auto next_entry =
                        log.getEntry(watermark.watermark->index + 1);
                    if (!next_entry) {
                        error = "committed apply gate cannot read the next log entry";
                        return false;
                    }
                    if (next_entry->command.starts_with(
                            "themisdb.db.2pc-batch.v1:")) {
                        auto temporary_path = gate_path;
                        temporary_path += ".tmp";
                        std::ofstream gate(temporary_path, std::ios::trunc);
                        gate << log.getCommitIndex() << ' ' << next_entry->term << ' '
                             << watermark.watermark->index << '\n';
                        gate.close();
                        if (!gate) {
                            error = "cannot publish committed apply crash gate";
                            return false;
                        }
                        std::error_code rename_error;
                        fs::rename(temporary_path, gate_path, rename_error);
                        if (rename_error) {
                            error = "cannot publish committed apply crash gate: " +
                                    rename_error.message();
                            return false;
                        }

                        // The parent SIGKILLs this process after observing the
                        // durable Raft commit index and the still-old DB watermark.
                        while (true) {
                            std::this_thread::sleep_for(10ms);
                        }
                    }
                }

                const auto applied = machine->applyCommittedEntries(log);
                if (!applied.successful()) {
                    error = applied.error;
                    return false;
                }
                return true;
            });
    }
    ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + port;
    server_config.tls_cert_path = (root / (node_id + "-cert.pem")).string();
    server_config.tls_key_path = (root / (node_id + "-key.pem")).string();
    server_config.tls_ca_cert_path = (root / "trusted-clients.pem").string();
    for (const auto& member : members) {
        server_config.raft_identity_bindings.push_back(
            {"x509_subject_alternative_name", member + ".test", member});
    }
    server_config.raft_group_resolver =
        [raft](const std::string& group)
            -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
            return group == kRaftGroup ? raft : nullptr;
        };
    ShardRPCServer server(server_config);
    if (!server.start() || !manager.startShard(kRaftGroup)) {
        return EXIT_FAILURE;
    }
    // Test-only IPC: publish live DB observations, not the Raft commit index.
    // Atomic rename prevents the parent from seeing a partially written marker.
    const auto marker = root / (node_id + ".db-watermark");
    const auto temporary = root / (node_id + ".db-watermark.tmp");
    while (true) {
        const auto observation = raftDbObservation(db);
        std::ofstream out(temporary);
        out << observation.dump() << '\n';
        out.close();
        if (!out) {
            std::cerr << node_id << " cannot publish DB watermark\n";
            return EXIT_FAILURE;
        }
        fs::rename(temporary, marker);
        std::this_thread::sleep_for(20ms);
    }
}

[[nodiscard]] int runRaftLeader(
    const fs::path& root, const std::string& port,
    const std::vector<std::string>& members,
    const std::string& address_list, pid_t parent, bool commit_on_start) {
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
        return EXIT_FAILURE;
    }

    std::map<std::string, std::string> peer_addresses;
    std::size_t start = 0;
    while (start < address_list.size()) {
        const auto separator = address_list.find(';', start);
        const auto item = address_list.substr(
            start, separator == std::string::npos
                       ? std::string::npos
                       : separator - start);
        const auto equals = item.find('=');
        if (equals == std::string::npos) {
            return EXIT_FAILURE;
        }
        peer_addresses.emplace(item.substr(0, equals), item.substr(equals + 1));
        if (separator == std::string::npos) {
            break;
        }
        start = separator + 1;
    }

    ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + port;
    server_config.tls_cert_path = (root / "node1-cert.pem").string();
    server_config.tls_key_path = (root / "node1-key.pem").string();
    server_config.tls_ca_cert_path = (root / "trusted-clients.pem").string();
    for (const auto& member : members) {
        server_config.raft_identity_bindings.push_back(
            {"x509_subject_alternative_name", member + ".test", member});
    }

    themisdb::sharding::RaftShardManager::Config manager_config =
        raftManagerConfig(root, members, peer_addresses);
    themisdb::sharding::RaftShardManager manager(manager_config);
    auto raft_group_resolver =
        [&manager](const std::string& group_id)
            -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
            if (group_id == kRaftGroup) {
                return manager.getRaftInstance(kRaftGroup);
            }
            return {};
        };
    server_config.raft_group_resolver = std::move(raft_group_resolver);

    ShardRPCServer server(server_config);
    if (!server.start()) {
        return EXIT_FAILURE;
    }
    if (!manager.initializeShard(kRaftGroup, members)) {
        return EXIT_FAILURE;
    }

    const auto leader = manager.getRaftInstance(kRaftGroup);
    if (!leader) {
        return EXIT_FAILURE;
    }
    if (!manager.startShard(kRaftGroup)) {
        return EXIT_FAILURE;
    }

    const auto ready = root / "node1.ready";
    std::error_code error;
    fs::remove(ready, error);
    if (commit_on_start) {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (!leader->isLeader() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        if (!leader->isLeader() ||
            !manager.proposeWrite(kRaftGroup, "leader-process-durable-entry").get()) {
            return EXIT_FAILURE;
        }
    }
    std::ofstream marker(ready);
    marker << leader->getCurrentTerm() << '\n'
           << leader->getRaftState().getLog().getCommitIndex() << '\n';
    marker.close();
    if (!marker) {
        return EXIT_FAILURE;
    }

    server.wait();
    return EXIT_SUCCESS;
}

[[nodiscard]] std::shared_ptr<grpc::Channel> connect(
    const std::string& address, const std::string& server_cert,
    const themis::tests::PemMaterial& client) {
    grpc::SslCredentialsOptions tls;
    tls.pem_root_certs = server_cert;
    tls.pem_cert_chain = client.certificate_pem;
    tls.pem_private_key = client.private_key_pem;
    grpc::ChannelArguments args;
    args.SetInt("grpc.enable_http_proxy", 0);
    // The address and server SAN are both localhost; no TLS name override.
    return grpc::CreateCustomChannel(address, grpc::SslCredentials(tls), args);
}

[[nodiscard]] std::shared_ptr<grpc::Channel> connectRaftPeer(
    const std::string& address, const themis::tests::PemMaterial& server,
    const themis::tests::PemMaterial& client, const std::string& peer_node_id) {
    grpc::SslCredentialsOptions tls;
    tls.pem_root_certs = server.certificate_pem;
    tls.pem_cert_chain = client.certificate_pem;
    tls.pem_private_key = client.private_key_pem;
    grpc::ChannelArguments args;
    args.SetInt("grpc.enable_http_proxy", 0);
    args.SetSslTargetNameOverride(peer_node_id + ".test");
    return grpc::CreateCustomChannel(address, grpc::SslCredentials(tls), args);
}

[[nodiscard]] auto deadline() {
    return std::chrono::system_clock::now() + 5s;
}

using RaftCertificates = std::map<std::string, themis::tests::PemMaterial>;

[[nodiscard]] RaftCertificates writeRaftCertificates(
    const fs::path& root, const std::vector<std::string>& members) {
    RaftCertificates certificates;
    std::string trusted_clients;
    std::size_t serial = 1;
    for (const auto& member : members) {
        const auto identity = member + ".test";
        auto material = themis::tests::generateSelfSignedPemMaterial(
            std::to_string(serial++), identity, {identity});
        writePem(root / (member + "-cert.pem"), material.certificate_pem);
        writePem(root / (member + "-key.pem"), material.private_key_pem);
        trusted_clients += material.certificate_pem;
        certificates.emplace(member, std::move(material));
    }
    writePem(root / "trusted-clients.pem", trusted_clients);
    return certificates;
}

[[nodiscard]] bool waitForFile(const fs::path& path, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::error_code error;
    while (std::chrono::steady_clock::now() < deadline) {
        if (fs::exists(path, error) && !error) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

[[nodiscard]] std::optional<std::pair<std::uint64_t, std::uint64_t>>
readRaftReadyMarker(const fs::path& path) {
    std::ifstream marker(path);
    std::uint64_t term = 0;
    std::uint64_t commit_index = 0;
    if (!(marker >> term >> commit_index)) {
        return std::nullopt;
    }
    return std::pair<std::uint64_t, std::uint64_t>{term, commit_index};
}

[[nodiscard]] std::optional<std::pair<std::uint64_t, std::uint64_t>>
waitForRaftReadyMarker(const fs::path& path, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (const auto marker = readRaftReadyMarker(path)) {
            return marker;
        }
        std::this_thread::sleep_for(10ms);
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<std::pair<std::uint64_t, std::uint64_t>>
waitForAnyRaftReadyMarker(const std::vector<fs::path>& paths,
                          std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        for (const auto& path : paths) {
            if (const auto marker = readRaftReadyMarker(path)) {
                return marker;
            }
        }
        std::this_thread::sleep_for(10ms);
    }
    return std::nullopt;
}

TEST(RaftPeerGrpc, ObservesEitherLeaderMarkerThroughoutSharedDeadline) {
    const FixtureDirectory root;
    const auto first = root.path / "first.ready";
    const auto second = root.path / "second.ready";
    std::thread publisher([&] {
        std::this_thread::sleep_for(150ms);
        std::ofstream marker(first);
        marker << 5 << '\n' << 1 << '\n';
    });
    const auto observed = waitForAnyRaftReadyMarker({first, second}, 1s);
    publisher.join();
    ASSERT_TRUE(observed.has_value());
    EXPECT_EQ(observed->first, 5u);
    EXPECT_EQ(observed->second, 1u);
}

TEST(RaftPeerGrpc, LeaderMarkerPollingHandlesSecondMarkerAndTimeout) {
    const FixtureDirectory root;
    const auto first = root.path / "first.ready";
    const auto second = root.path / "second.ready";
    {
        std::ofstream marker(first);
        marker << "5\n";
    }
    EXPECT_FALSE(waitForAnyRaftReadyMarker({first, second}, 30ms).has_value());
    {
        std::ofstream marker(second);
        marker << "6\n2\n";
    }
    const auto observed = waitForAnyRaftReadyMarker({first, second}, 1s);
    ASSERT_TRUE(observed.has_value());
    EXPECT_EQ(observed->first, 6u);
    EXPECT_EQ(observed->second, 2u);
}

[[nodiscard]] bool waitForRaftCommitIndex(
    const std::vector<fs::path>& paths, std::uint64_t expected_commit_index,
    std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        for (const auto& path : paths) {
            if (const auto marker = readRaftReadyMarker(path);
                marker && marker->second >= expected_commit_index) {
                return true;
            }
        }
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

[[nodiscard]] ShardRPCClient::Config raftClientConfig(
    const fs::path& root, const std::string& endpoint,
    const std::string& local_node_id, const std::string& peer_node_id) {
    ShardRPCClient::Config config;
    config.endpoint = endpoint;
    config.timeout_ms = 1000;
    config.tls_cert_path = (root / (local_node_id + "-cert.pem")).string();
    config.tls_key_path = (root / (local_node_id + "-key.pem")).string();
    config.tls_ca_cert_path = (root / (peer_node_id + "-cert.pem")).string();
    config.local_node_id = local_node_id;
    config.expected_peer_node_id = peer_node_id;
    config.expected_peer_identity_property = "x509_subject_alternative_name";
    config.expected_peer_identity_value = peer_node_id + ".test";
    return config;
}

[[nodiscard]] bool waitForRaftPeer(
    const std::string& address, const RaftCertificates& certificates,
    const std::string& local_node_id, const std::string& peer_node_id) {
    auto channel = connectRaftPeer(address, certificates.at(peer_node_id),
                                   certificates.at(local_node_id), peer_node_id);
    return channel->WaitForConnected(deadline());
}

[[nodiscard]] themisdb::sharding::RaftShardManager::Config raftManagerConfig(
    const fs::path& root, const std::vector<std::string>& members,
    const std::map<std::string, std::string>& addresses,
    const std::string& local_node_id) {
    themisdb::sharding::RaftShardManager::Config config;
    config.raft_config.raft_config.node_id = local_node_id;
    config.raft_config.raft_config.persistence_path =
        (root / (local_node_id + ".journal")).string();
    config.enable_auto_start = false;
    config.raft_config.raft_config.election_timeout_min_ms = 100;
    config.raft_config.raft_config.election_timeout_max_ms = 150;
    config.raft_config.raft_config.heartbeat_interval_ms = 50;
    config.replication_factor = members.size();
    config.raft_peer_config_resolver =
        [root, addresses, local_node_id](const std::string& peer_node_id)
            -> std::optional<ShardRPCClient::Config> {
            const auto address = addresses.find(peer_node_id);
            if (address == addresses.end()) {
                return std::nullopt;
            }
            return raftClientConfig(root, address->second, local_node_id, peer_node_id);
        };
    return config;
}

[[nodiscard]] grpc::Status prepare(
    rpc::ShardService::Stub& stub, const rpc::ShardTransferManifest& request,
    rpc::ShardTransferCheckpoint& checkpoint) {
    grpc::ClientContext context;
    context.set_deadline(deadline());
    return stub.PrepareShardTransfer(&context, request, &checkpoint);
}

TEST(ShardFragmentGrpc, FetchesBoundedManifestVerifiedPayloadOverMtls) {
    const FixtureDirectory root;
    const std::vector<std::string> members{"node1", "node2", "node3"};
    writeRaftCertificates(root.path, members);
    const std::string payload("tensor\0fragment", 15);
    const auto digest = sha256(payload);
    const std::string fragmented_payload(4097, 'x');
    const auto fragmented_digest = sha256(fragmented_payload);

    ShardRPCServer::Config server_config;
    server_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    server_config.tls_cert_path = (root.path / "node2-cert.pem").string();
    server_config.tls_key_path = (root.path / "node2-key.pem").string();
    server_config.tls_ca_cert_path =
        (root.path / "trusted-clients.pem").string();
    server_config.tensor_fragment_shard_id = "shard-a";
    server_config.max_tensor_fragment_bytes = fragmented_payload.size();
    server_config.tensor_fragment_chunk_bytes = 5U;
    server_config.tensor_fragment_identity_bindings.push_back(
        {"x509_subject_alternative_name", "node1.test", "principal-a", "tenant-a"});
    server_config.tensor_fragment_stream_reader =
        [payload, digest, fragmented_payload, fragmented_digest](
                         const std::string& principal,
                         const std::string& shard_id,
                         const std::string& artifact_id,
                         uint64_t max_bytes)
            -> std::optional<themis::sharding::TensorFragmentStreamSource> {
        if (principal != "principal-a" || shard_id != "shard-a" ||
            (artifact_id != "artifact-a" &&
             artifact_id != "fragmented-artifact" &&
             artifact_id != "short-artifact" &&
             artifact_id != "long-artifact" &&
             artifact_id != "corrupt-artifact")) {
            return std::nullopt;
        }
        const bool fragmented = artifact_id == "fragmented-artifact";
        const auto& selected = fragmented ? fragmented_payload : payload;
        if (selected.size() > max_bytes) {
            return std::nullopt;
        }
        auto stored_bytes = selected;
        if (artifact_id == "corrupt-artifact") {
            stored_bytes[0] = 'X';
        } else if (artifact_id == "short-artifact") {
            stored_bytes.pop_back();
        } else if (artifact_id == "long-artifact") {
            stored_bytes.push_back('X');
        }
        return themis::sharding::TensorFragmentStreamSource{
            .size_bytes = selected.size(),
            .sha256 = fragmented ? fragmented_digest : digest,
            .stream = [stored_bytes = std::move(stored_bytes),
                       fragmented](
                         const themis::sharding::TensorFragmentSink& sink) {
                if (fragmented) {
                    for (const auto& byte : stored_bytes) {
                        sink(std::span<const char>(&byte, 1));
                    }
                    return;
                }
                sink(std::span<const char>(
                    stored_bytes.data(), stored_bytes.size()));
            }};
    };

    auto missing_tenant_config = server_config;
    missing_tenant_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    missing_tenant_config.tensor_fragment_identity_bindings.front().tenant_id.clear();
    ShardRPCServer missing_tenant_server(missing_tenant_config);
    EXPECT_FALSE(missing_tenant_server.start());

    auto conflicting_tenant_config = server_config;
    conflicting_tenant_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    conflicting_tenant_config.tensor_fragment_identity_bindings.push_back(
        {"x509_subject_alternative_name", "node3.test", "principal-a", "tenant-b"});
    ShardRPCServer conflicting_tenant_server(conflicting_tenant_config);
    EXPECT_FALSE(conflicting_tenant_server.start());

    ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());
    const auto endpoint = server_config.listen_address;

    auto client_config = raftClientConfig(root.path, endpoint, "node1", "node2");
    ShardRPCClient client(client_config);
    const auto fetched = client.fetchTensorFragment(
        "node2", "shard-a", "artifact-a", payload.size(), 1000, "corr-a");
    EXPECT_EQ(std::string(fetched.bytes.begin(), fetched.bytes.end()), payload);
    EXPECT_EQ(fetched.sha256, digest);

    std::string streamed_payload;
    std::size_t streamed_chunks = 0;
    const auto streamed = client.fetchTensorFragmentToSink(
        "node2", "shard-a", "artifact-a", payload.size(), 1000, "corr-stream",
        [&streamed_payload, &streamed_chunks](
            const std::span<const char> chunk) {
            ++streamed_chunks;
            streamed_payload.append(chunk.data(), chunk.size());
        });
    EXPECT_EQ(streamed_payload, payload);
    EXPECT_EQ(streamed_chunks, 3U);
    EXPECT_EQ(streamed.size_bytes, payload.size());
    EXPECT_EQ(streamed.sha256, digest);
    streamed_payload.clear();
    streamed_chunks = 0;
    const auto fragmented = client.fetchTensorFragmentToSink(
        "node2", "shard-a", "fragmented-artifact",
        fragmented_payload.size(), 5000,
        "corr-fragmented",
        [&streamed_payload, &streamed_chunks](const std::span<const char> chunk) {
            ++streamed_chunks;
            streamed_payload.append(chunk.data(), chunk.size());
        });
    EXPECT_EQ(streamed_payload, fragmented_payload);
    EXPECT_EQ(streamed_chunks, 820U);
    EXPECT_EQ(fragmented.size_bytes, fragmented_payload.size());
    EXPECT_EQ(fragmented.sha256, fragmented_digest);
    for (const auto* artifact : {"short-artifact", "long-artifact"}) {
        EXPECT_THROW(
            client.fetchTensorFragmentToSink(
                "node2", "shard-a", artifact, payload.size(), 1000,
                "corr-invalid-size", [](const std::span<const char>) {}),
            std::runtime_error);
    }
    EXPECT_THROW(
        client.fetchTensorFragmentToSink(
            "node2", "shard-a", "artifact-a", payload.size(), 1000,
            "corr-sink-error",
            [](const std::span<const char>) {
                throw std::runtime_error("sink rejected frame");
            }),
        std::runtime_error);

    auto undersized = ShardRPCClient(client_config);
    EXPECT_THROW(undersized.fetchTensorFragment(
                     "node2", "shard-a", "artifact-a", payload.size() - 1,
                     1000, "corr-a"),
                 std::runtime_error);

    auto unauthorized_config =
        raftClientConfig(root.path, endpoint, "node3", "node2");
    ShardRPCClient unauthorized_client(unauthorized_config);
    EXPECT_THROW(unauthorized_client.fetchTensorFragment(
                     "node2", "shard-a", "artifact-a", payload.size(), 1000,
                     "corr-a"),
                 std::runtime_error);

#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER)
    auto adapter_client = std::make_shared<ShardRPCClient>(client_config);
    themis::distributed_tensor::ShardRPCFragmentFetcher fetcher(
        {{"node2", adapter_client}});
    themis::distributed_tensor::FragmentLoadRequest request;
    request.target_node_id = "node2";
    request.shard_id = "shard-a";
    request.artifact_id = "artifact-a";
    request.expected_content_hash = digest;
    request.max_response_bytes = payload.size();
    request.timeout_ms = 1000;
    const auto result = fetcher.fetchFragment(request, "corr-a");
    ASSERT_TRUE(result.success) << result.error_reason;
    EXPECT_EQ(std::string(result.fragment_data.begin(), result.fragment_data.end()),
              payload);

    request.artifact_id = "corrupt-artifact";
    const auto altered_bytes = fetcher.fetchFragment(request, "corr-a");
    EXPECT_FALSE(altered_bytes.success);
    EXPECT_TRUE(altered_bytes.fragment_data.empty());

    request.artifact_id = "artifact-a";
    request.expected_content_hash = sha256("wrong");
    const auto corrupt = fetcher.fetchFragment(request, "corr-a");
    EXPECT_FALSE(corrupt.success);
    EXPECT_TRUE(corrupt.fragment_data.empty());

    themis::distributed_tensor::ArtifactManifest manifest(
        "artifact-a", themis::distributed_tensor::ArtifactClass::PRIMARY);
    manifest.set_version("v1");
    manifest.set_content_hash(digest);
    themis::distributed_tensor::ShardPlacement placement;
    placement.shard_id = "shard-a";
    placement.node_id = "node2";
    placement.shard_content_hash = digest;
    placement.shard_size_bytes = payload.size();
    manifest.add_shard_placement(std::move(placement));
    themis::distributed_tensor::DistributedTensorPlanner planner;
    themis::tensor::ShardSummary summary;
    summary.shard_id = "shard-a";
    summary.shard_relevance = 0.95f;
    auto plan = planner.buildRetrievalPlan(
        std::vector<themis::tensor::ShardSummary>{summary}, manifest,
        "query", "corr-a");
    ASSERT_EQ(plan.fragment_requests.size(), 1u);
    EXPECT_EQ(plan.fragment_requests.front().target_node_id, "node2");
    EXPECT_EQ(plan.fragment_requests.front().expected_content_hash, digest);
    plan.fragment_results.push_back(corrupt);
    auto planner_config = planner.config();
    planner_config.strict_graph_validation = false;
    planner.setConfig(planner_config);
    EXPECT_FALSE(planner.isValidFinalPlan(plan));
    plan.fragment_results.front() = result;
    EXPECT_TRUE(planner.isValidFinalPlan(plan));
#endif
}

#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER)
TEST(ShardFragmentGrpc, StartupProjectionUsesAtomicTenantSnapshotDuringMutations) {
    namespace dt = themis::distributed_tensor;
    namespace tensor = themis::tensor;
    constexpr std::size_t kPeers = 32;
    constexpr std::size_t kStableAdapters = 512;
    constexpr std::size_t kCandidates = kPeers + kStableAdapters;
    constexpr std::size_t kRuns = 16;
    constexpr auto kMaxBytes =
        themis::sharding::ShardArtifactFragmentStore::kDefaultMaxFragmentBytes;
    const std::string tenant = "tenant-a";
    const std::string query = "__adapters__:tenant-a:alpha:query";
    const FixtureDirectory root;
    themis::RocksDBWrapper::Config config;
    config.db_path = (root.path / "startup-snapshot-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());

    const auto train = [](float first, float second) {
        themis::storage::TTTrain result;
        themis::storage::TTCore core;
        core.r_left = 1;
        core.n = 2;
        core.r_right = 1;
        core.data = {first, second};
        result.cores.push_back(std::move(core));
        result.mode_sizes = {2};
        return result;
    };
    const auto query_old = train(1, 0);
    const auto query_new = train(0, 1);
    const auto peer_old = train(1, 0);
    const auto peer_new = train(-1, 1);
    std::vector<std::string> keys{query};
    for (std::size_t i = 0; i < kPeers; ++i) {
        keys.push_back("__adapters__:tenant-a:alpha:peer-" + std::to_string(i));
    }

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    tensor::AdapterRepository foreign(backend, "tenant-b");
    ASSERT_TRUE(foreign.store("alpha", "foreign", peer_old));
    const auto write_generation = [&](bool next) {
        auto transaction = db->beginTransaction();
        if (!transaction || !transaction->isActive()) {
            throw std::runtime_error("could not start source mutation");
        }
        const auto query_bytes = (next ? query_new : query_old).serialize();
        const auto peer_bytes = (next ? peer_new : peer_old).serialize();
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (!transaction->put(keys[i], i == 0 ? query_bytes : peer_bytes)) {
                throw std::runtime_error("could not stage source mutation");
            }
        }
        if (!transaction->commit()) {
            throw std::runtime_error("could not commit source mutation");
        }
    };
    write_generation(false);
    auto seed_stable = db->beginTransaction();
    ASSERT_TRUE(seed_stable && seed_stable->isActive());
    const auto stable_bytes = peer_old.serialize();
    for (std::size_t i = 0; i < kStableAdapters; ++i) {
        ASSERT_TRUE(seed_stable->put(
            "__adapters__:tenant-a:alpha:stable-" + std::to_string(i),
            stable_bytes));
    }
    ASSERT_TRUE(seed_stable->commit());

    const auto expected = [&](const auto& query_train, const auto& peer_train) {
        tensor::TensorFingerprintGraph graph;
        if (!graph.addAdapter(query, query_train, "alpha", "query", tenant)) {
            throw std::runtime_error("invalid reference query");
        }
        for (std::size_t i = 0; i < kPeers; ++i) {
            if (!graph.addAdapter(keys[i + 1], peer_train, "alpha",
                                  "peer-" + std::to_string(i), tenant)) {
                throw std::runtime_error("invalid reference peer");
            }
        }
        for (std::size_t i = 0; i < kStableAdapters; ++i) {
            const auto model = "stable-" + std::to_string(i);
            if (!graph.addAdapter("__adapters__:tenant-a:alpha:" + model,
                                  peer_old, "alpha", model, tenant)) {
                throw std::runtime_error("invalid stable reference adapter");
            }
        }
        auto candidates = graph.snapshotSimilarForTenant(query, tenant, kCandidates);
        if (!candidates || candidates->candidates.size() != kCandidates) {
            throw std::runtime_error("incomplete reference projection");
        }
        tensor::TensorLayerSummary summary;
        summary.scope_key = query;
        summary.layer_kind = tensor::TensorLayerKind::FingerprintSummary;
        summary.similar_adapters = std::move(candidates->candidates);
        summary.candidate_count = summary.similar_adapters.size();
        return dt::GraphSummaryProjectionCodec::encode(summary);
    };
    const auto old_payload = expected(query_old, peer_old);
    const auto new_payload = expected(query_new, peer_new);
    const auto mixed_query_old = expected(query_old, peer_new);
    const auto mixed_query_new = expected(query_new, peer_old);
    ASSERT_NE(old_payload, new_payload);
    ASSERT_NE(mixed_query_old, old_payload);
    ASSERT_NE(mixed_query_old, new_payload);
    ASSERT_NE(mixed_query_new, old_payload);
    ASSERT_NE(mixed_query_new, new_payload);

    std::atomic<std::size_t> commits{0};
    std::atomic<bool> writer_ready{false};
    std::exception_ptr writer_error;
    std::jthread writer([&](std::stop_token stop) {
        try {
            bool next = true;
            while (!stop.stop_requested()) {
                write_generation(next);
                next = !next;
                commits.fetch_add(1, std::memory_order_release);
                writer_ready.store(true, std::memory_order_release);
            }
        } catch (...) {
            writer_error = std::current_exception();
            writer_ready.store(true, std::memory_order_release);
        }
    });
    while (!writer_ready.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    ASSERT_GT(commits.load(std::memory_order_acquire), 0u);

    themis::sharding::ShardArtifactFragmentStore store(db);
    std::size_t overlapping_reads = 0;
    for (std::size_t run = 0; run < kRuns; ++run) {
        const auto before = commits.load(std::memory_order_acquire);
        const auto adapters = dt::detail::loadStartupAdaptersSnapshot(db, tenant);
        const auto after = commits.load(std::memory_order_acquire);
        // Two counter advances exclude a pre-call commit whose counter update
        // happened after the initial read.
        overlapping_reads += after - before >= 2;
        ASSERT_EQ(adapters.size(), kCandidates + 1);
        const auto query_adapter = std::find_if(
            adapters.begin(), adapters.end(), [&](const auto& adapter) {
                return adapter.adapter_key == query;
            });
        ASSERT_NE(query_adapter, adapters.end());
        const auto query_data = query_adapter->train.cores.at(0).data;
        const bool old_generation = query_data == query_old.cores[0].data;
        ASSERT_TRUE(old_generation || query_data == query_new.cores[0].data);
        for (const auto& adapter : adapters) {
            ASSERT_TRUE(adapter.valid);
            ASSERT_EQ(adapter.tenant_id, tenant);
            ASSERT_EQ(adapter.train.cores.size(), 1u);
            if (adapter.adapter_key.rfind("__adapters__:tenant-a:alpha:peer-", 0) == 0) {
                EXPECT_EQ(adapter.train.cores[0].data,
                          (old_generation ? peer_old : peer_new).cores[0].data);
            } else if (adapter.adapter_key != query) {
                EXPECT_EQ(adapter.adapter_key.rfind(
                              "__adapters__:tenant-a:alpha:stable-", 0), 0u);
                EXPECT_EQ(adapter.train.cores[0].data, peer_old.cores[0].data);
            }
        }
        const auto manifest = dt::detail::publishStartupProjection(
            db, "shard-a", "node2", kMaxBytes, "principal-a", tenant,
            "source-" + std::to_string(run), "alpha", "query", kCandidates, adapters);
        const auto refreshed = dt::detail::refreshStartupProjection(
            db, "shard-a", "node2", kMaxBytes, "principal-a", tenant,
            "refresh-source-" + std::to_string(run), "alpha", "query", kCandidates);
        const auto refreshed_fragment = store.read(
            "principal-a", "shard-a", refreshed.artifact_id(), kMaxBytes);
        ASSERT_TRUE(refreshed_fragment);
        EXPECT_EQ(refreshed_fragment->bytes,
                  old_generation ? old_payload : new_payload)
            << "periodic refresh did not preserve the returned snapshot generation";
        const auto fragment = store.read(
            "principal-a", "shard-a", manifest.artifact_id(), kMaxBytes);
        ASSERT_TRUE(fragment);
        EXPECT_EQ(fragment->bytes, old_generation ? old_payload : new_payload)
            << "publication differs from the returned source snapshot";
        const auto decoded = dt::GraphSummaryProjectionCodec::decode(fragment->bytes);
        ASSERT_TRUE(decoded.ok());
        EXPECT_EQ(decoded.summary->scope_key, query);
        EXPECT_EQ(decoded.summary->similar_adapters.size(), kCandidates);
        for (const auto& candidate : decoded.summary->similar_adapters) {
            EXPECT_EQ(candidate.adapter_key.rfind("__adapters__:tenant-a:alpha:", 0), 0u);
        }
    }
    writer.request_stop();
    writer.join();
    if (writer_error) {
        std::rethrow_exception(writer_error);
    }
    EXPECT_GT(overlapping_reads, 0u) << "no source commit completed during snapshot loading";

    const auto last_good_manifest = dt::detail::refreshStartupProjection(
        db, "shard-a", "node2", kMaxBytes, "principal-a", tenant,
        "failure-retention-source", "alpha", "query", kCandidates);
    const auto last_good_fragment = store.read(
        "principal-a", "shard-a", last_good_manifest.artifact_id(), kMaxBytes);
    ASSERT_TRUE(last_good_fragment);

    const auto now_unix_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const auto catalog_before = store.listTensorArtifacts(
        "principal-a", tenant, "shard-a", now_unix_ms,
        themis::sharding::kMaxTensorArtifactCatalogAgeMs,
        themis::sharding::kMaxTensorArtifactCatalogPageSize, {});
    ASSERT_TRUE(catalog_before.next_after_artifact_id.empty());
    ASSERT_TRUE(std::any_of(
        catalog_before.entries.begin(), catalog_before.entries.end(),
        [&](const auto& entry) {
            return entry.artifact_id == last_good_manifest.artifact_id();
        }));
    ASSERT_TRUE(db->put("__adapters__:tenant-a:alpha:corrupt", "not-a-train"));
    EXPECT_THROW(
        (void)dt::detail::refreshStartupProjection(
            db, "shard-a", "node2", kMaxBytes, "principal-a", tenant,
            "failure-retention-source", "alpha", "query", kCandidates),
        std::runtime_error);

    const auto retained_fragment = store.read(
        "principal-a", "shard-a", last_good_manifest.artifact_id(), kMaxBytes);
    ASSERT_TRUE(retained_fragment);
    EXPECT_EQ(retained_fragment->bytes, last_good_fragment->bytes);
    EXPECT_EQ(retained_fragment->sha256, last_good_fragment->sha256);
    const auto catalog_after = store.listTensorArtifacts(
        "principal-a", tenant, "shard-a", now_unix_ms,
        themis::sharding::kMaxTensorArtifactCatalogAgeMs,
        themis::sharding::kMaxTensorArtifactCatalogPageSize, {});
    ASSERT_TRUE(catalog_after.next_after_artifact_id.empty());
    ASSERT_EQ(catalog_after.entries.size(), catalog_before.entries.size());
    for (std::size_t i = 0; i < catalog_before.entries.size(); ++i) {
        EXPECT_EQ(catalog_after.entries[i].artifact_id,
                  catalog_before.entries[i].artifact_id);
        EXPECT_EQ(catalog_after.entries[i].tenant_id,
                  catalog_before.entries[i].tenant_id);
        EXPECT_EQ(catalog_after.entries[i].published_at_unix_ms,
                  catalog_before.entries[i].published_at_unix_ms);
    }

    ASSERT_TRUE(db->del("__adapters__:tenant-a:alpha:corrupt"));
    const auto recovered_manifest = dt::detail::refreshStartupProjection(
        db, "shard-a", "node2", kMaxBytes, "principal-a", tenant,
        "failure-retention-source", "alpha", "query", kCandidates);
    EXPECT_EQ(recovered_manifest.artifact_id(), last_good_manifest.artifact_id());
    const auto recovered_fragment = store.read(
        "principal-a", "shard-a", recovered_manifest.artifact_id(), kMaxBytes);
    ASSERT_TRUE(recovered_fragment);
    EXPECT_EQ(recovered_fragment->bytes, last_good_fragment->bytes);
}

TEST(ShardFragmentGrpc, StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner) {
    namespace dt = themis::distributed_tensor;
    namespace tensor = themis::tensor;
    const FixtureDirectory root;
    (void)writeRaftCertificates(root.path, {"node1", "node2", "node3"});

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path / "fragment-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());
    auto store = std::make_shared<themis::sharding::ShardArtifactFragmentStore>(db);

    themis::storage::TTTrain train;
    themis::storage::TTCore core;
    core.r_left = 1;
    core.n = 2;
    core.r_right = 1;
    core.data = {1.0f, 2.0f};
    train.cores.push_back(core);
    train.mode_sizes = {2};

    const std::string query_key = "__adapters__:tenant-a:Alpha:Alpha";
    {
        auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
        tensor::AdapterRepository repository(backend, "tenant-a");
        ASSERT_TRUE(repository.store("Alpha", "Alpha", train));
        ASSERT_TRUE(repository.store("alpha", "model-a", train));
    }

    store.reset();
    db->close();
    ASSERT_TRUE(db->open());
    store = std::make_shared<themis::sharding::ShardArtifactFragmentStore>(db);

    tensor::TensorFingerprintGraph graph_source;
    {
        auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
        tensor::AdapterRepository repository(backend, "tenant-a");
        const auto adapters = repository.listAdapters();
        ASSERT_EQ(adapters.size(), 2u);
        for (const auto& [domain, base_model_id] : adapters) {
            const auto adapter = repository.loadAdapter(domain, base_model_id);
            ASSERT_TRUE(adapter.valid);
            ASSERT_EQ(adapter.tenant_id, "tenant-a");
            ASSERT_TRUE(graph_source.addAdapter(
                adapter.adapter_key, adapter.train, adapter.domain,
                adapter.base_model_id, adapter.tenant_id));
        }
    }
    const auto source_snapshot = graph_source.snapshotSimilarForTenant(query_key, "tenant-a", 1);
    ASSERT_TRUE(source_snapshot);
    ASSERT_EQ(source_snapshot->candidates.size(), 1u);
    tensor::TensorLayerSummary summary;
    summary.scope_key = query_key;
    summary.layer_kind = tensor::TensorLayerKind::FingerprintSummary;
    summary.similar_adapters = source_snapshot->candidates;
    summary.candidate_count = summary.similar_adapters.size();
    const auto payload = dt::GraphSummaryProjectionCodec::encode(summary);
    const auto digest = sha256(std::string_view(
        reinterpret_cast<const char*>(payload.data()), payload.size()));
    auto publisher = std::make_unique<dt::LocalProjectionPublisher>(
        db, "shard-a", "node2",
        themis::sharding::ShardArtifactFragmentStore::kDefaultMaxFragmentBytes);
    auto manifest = publisher->publishFromGraph(
        graph_source, "principal-a", "tenant-a", "source-a", "Alpha", "Alpha", 1);
    EXPECT_THROW((void)publisher->publishFromGraph(
        graph_source, "principal-a", "tenant-b", "source-a", "Alpha", "Alpha", 1),
        std::runtime_error);
    EXPECT_THROW((void)publisher->publishFromGraph(
        graph_source, "principal-a", "tenant-a", "source-a", "Alpha", "missing", 1),
        std::runtime_error);
    EXPECT_THROW((void)publisher->publishFromGraph(
        graph_source, "principal-a", "tenant-a", "source-a", "Alpha", "Alpha", 0),
        std::invalid_argument);
    tensor::TensorFingerprintGraph invalid_query;
    ASSERT_TRUE(invalid_query.addAdapter(query_key, train, "other", "model-a", "tenant-a"));
    EXPECT_THROW((void)publisher->publishFromGraph(
        invalid_query, "principal-a", "tenant-a", "source-a", "Alpha", "Alpha", 1),
        std::runtime_error);
    ASSERT_TRUE(graph_source.addAdapter("__adapters__:tenant-b:foreign:model", train,
                                        "foreign", "model", "tenant-a"));
    EXPECT_THROW((void)publisher->publishFromGraph(
        graph_source, "principal-a", "tenant-a", "source-a", "Alpha", "Alpha", 2),
        std::invalid_argument);
    ASSERT_TRUE(graph_source.removeAdapter("__adapters__:tenant-b:foreign:model"));
    EXPECT_EQ(publisher->publish("principal-a", "tenant-a", "source-a", summary).artifact_id(),
              manifest.artifact_id());
    EXPECT_NE(publisher->publish("principal-a", "tenant-a", "source-b", summary).artifact_id(),
              manifest.artifact_id());
    EXPECT_THROW((void)publisher->publish("principal-a", "tenant-b", "source-a", summary),
                 std::invalid_argument);
    auto foreign_summary = summary;
    foreign_summary.similar_adapters.front().adapter_key =
        "__adapters__:tenant-b:alpha:peer";
    EXPECT_THROW((void)publisher->publish(
        "principal-a", "tenant-a", "source-a", foreign_summary), std::invalid_argument);
    auto inconsistent_summary = summary;
    inconsistent_summary.similar_adapters.front().domain = "Other";
    EXPECT_THROW((void)publisher->publish(
        "principal-a", "tenant-a", "source-a", inconsistent_summary), std::invalid_argument);
    publisher.reset();
    store.reset();
    db->close();
    ASSERT_TRUE(db->open());
    store = std::make_shared<themis::sharding::ShardArtifactFragmentStore>(db);
    publisher = std::make_unique<dt::LocalProjectionPublisher>(
        db, "shard-a", "node2",
        themis::sharding::ShardArtifactFragmentStore::kDefaultMaxFragmentBytes);
    auto restored_manifest = publisher->load("principal-a", manifest.artifact_id());
    ASSERT_TRUE(restored_manifest);
    EXPECT_EQ(restored_manifest->artifact_id(), manifest.artifact_id());
    EXPECT_FALSE(publisher->load("principal-b", manifest.artifact_id()));
    dt::LocalProjectionPublisher smaller_limit(db, "shard-a", "node2", 1);
    EXPECT_THROW((void)smaller_limit.load("principal-a", manifest.artifact_id()),
                 std::runtime_error);
    manifest = std::move(*restored_manifest);

    struct SocketGuard {
        int fd;
        ~SocketGuard() {
            if (fd >= 0) {
                ::close(fd);
            }
        }
    };
    const int occupied_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT_GE(occupied_fd, 0);
    SocketGuard occupied_socket{occupied_fd};
    sockaddr_in occupied_addr{};
    occupied_addr.sin_family = AF_INET;
    occupied_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    occupied_addr.sin_port = 0;
    ASSERT_EQ(::bind(occupied_fd,
                     reinterpret_cast<const sockaddr*>(&occupied_addr),
                     sizeof(occupied_addr)),
              0);
    socklen_t occupied_addr_size = sizeof(occupied_addr);
    ASSERT_EQ(::getsockname(occupied_fd,
                            reinterpret_cast<sockaddr*>(&occupied_addr),
                            &occupied_addr_size),
              0);
    ASSERT_EQ(::listen(occupied_fd, 1), 0);

    ShardRPCServer::Config config;
    config.listen_address = "127.0.0.1:" +
        std::to_string(ntohs(occupied_addr.sin_port));
    config.tls_cert_path = (root.path / "node2-cert.pem").string();
    config.tls_key_path = (root.path / "node2-key.pem").string();
    config.tls_ca_cert_path = (root.path / "trusted-clients.pem").string();
    config.tensor_fragment_shard_id = "shard-a";
    config.tensor_fragment_identity_bindings.push_back(
        {"x509_subject_alternative_name", "node1.test", "principal-a", "tenant-a"});
    config.tensor_fragment_reader =
        [store](const std::string& principal, const std::string& shard,
                const std::string& artifact, uint64_t max_bytes) {
            return store->read(principal, shard, artifact, max_bytes);
        };
    config.tensor_artifact_catalog_reader =
        [store](const std::string& principal, const std::string& tenant,
                const std::string& shard, uint64_t now_unix_ms,
                uint64_t max_age_ms, uint32_t page_size,
                const std::string& after_artifact_id) {
            return store->listTensorArtifacts(
                principal, tenant, shard, now_unix_ms, max_age_ms,
                page_size, after_artifact_id);
        };
    {
        ShardRPCServer bind_failure_server(config);
        EXPECT_FALSE(bind_failure_server.start());
    }
    EXPECT_EQ(::close(occupied_socket.fd), 0);
    occupied_socket.fd = -1;
    config.tensor_fragment_reader = {};
    config.tensor_artifact_catalog_reader = {};
    publisher.reset();
    store.reset();
    db->close();
    ASSERT_TRUE(db->open());
    store = std::make_shared<themis::sharding::ShardArtifactFragmentStore>(db);
    publisher = std::make_unique<dt::LocalProjectionPublisher>(
        db, "shard-a", "node2",
        themis::sharding::ShardArtifactFragmentStore::kDefaultMaxFragmentBytes);
    const auto retained_manifest =
        publisher->load("principal-a", manifest.artifact_id());
    ASSERT_TRUE(retained_manifest);
    EXPECT_EQ(retained_manifest->artifact_id(), manifest.artifact_id());
    const auto retained_payload = store->read(
        "principal-a", "shard-a", manifest.artifact_id(),
        themis::sharding::ShardArtifactFragmentStore::kDefaultMaxFragmentBytes);
    ASSERT_TRUE(retained_payload);
    EXPECT_EQ(retained_payload->bytes, payload);
    EXPECT_EQ(retained_payload->sha256, digest);
    config.tensor_fragment_reader =
        [store](const std::string& principal, const std::string& shard,
                const std::string& artifact, uint64_t max_bytes) {
            return store->read(principal, shard, artifact, max_bytes);
        };
    config.tensor_artifact_catalog_reader =
        [store](const std::string& principal, const std::string& tenant,
                const std::string& shard, uint64_t now_unix_ms,
                uint64_t max_age_ms, uint32_t page_size,
                const std::string& after_artifact_id) {
            return store->listTensorArtifacts(
                principal, tenant, shard, now_unix_ms, max_age_ms,
                page_size, after_artifact_id);
        };
    ShardRPCServer server(config);
    ASSERT_TRUE(server.start());
    const auto client_config =
        raftClientConfig(root.path, config.listen_address, "node1", "node2");
    auto rpc_client = std::make_shared<ShardRPCClient>(client_config);
    const auto catalog = rpc_client->listTensorArtifacts(
        "node2", "shard-a", "tenant-a", 60000,
        themis::sharding::kMaxTensorArtifactCatalogPageSize, {}, 1000, "catalog-a");
    EXPECT_TRUE(std::any_of(
        catalog.entries.begin(), catalog.entries.end(),
        [&manifest](const auto& entry) {
            return entry.artifact_id == manifest.artifact_id() &&
                   entry.tenant_id == "tenant-a" &&
                   entry.published_at_unix_ms != 0;
        }));
    EXPECT_TRUE(std::none_of(
        catalog.entries.begin(), catalog.entries.end(),
        [](const auto& entry) { return entry.artifact_id == "unknown-artifact"; }));
    EXPECT_THROW((void)rpc_client->listTensorArtifacts(
                     "node2", "shard-a", "tenant-b", 60000,
                     themis::sharding::kMaxTensorArtifactCatalogPageSize, {},
                     1000, "catalog-b"),
                 std::runtime_error);
    auto remote_manifest = dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
        manifest.artifact_id(), payload.size(), 1000, "manifest-a");
    EXPECT_EQ(remote_manifest.artifact_id(), manifest.artifact_id());
    std::this_thread::sleep_for(10ms);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
                     *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
                     manifest.artifact_id(), payload.size(), 1000, "manifest-stale", 1),
                 std::runtime_error);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-a", "tenant-b", "shard-a", "node2",
        manifest.artifact_id(), payload.size(), 1000, "manifest-b"),
        std::runtime_error);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-b", "tenant-a", "shard-a", "node2",
        manifest.artifact_id(), payload.size(), 1000, "manifest-c"),
        std::runtime_error);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
        manifest.artifact_id(), 1, 1000, "manifest-d"),
        std::runtime_error);
    const std::string invalid_id = "tspj1-" + std::string(64, '0');
    ASSERT_EQ(store->put("principal-a", "shard-a", "tspjm1-" + invalid_id,
                         std::vector<uint8_t>{'{', '}'}),
              themis::sharding::ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
        invalid_id, payload.size(), 1000, "manifest-invalid"),
        std::runtime_error);
    const auto foreign_payload = dt::GraphSummaryProjectionCodec::encode(foreign_summary);
    const auto foreign_digest = sha256(std::string_view(
        reinterpret_cast<const char*>(foreign_payload.data()), foreign_payload.size()));
    std::string id_input = "themis.tensor.local-projection/v1";
    for (const auto& field : {std::string("principal-a"), std::string("tenant-a"),
                              std::string("source-foreign"), std::string("shard-a"),
                              std::string("node2"), foreign_summary.scope_key,
                              foreign_digest}) {
        id_input += std::to_string(field.size()) + ":" + field;
    }
    const auto foreign_id = "tspj1-" + sha256(id_input);
    const nlohmann::json foreign_record = {
        {"format", 1}, {"principal", "principal-a"}, {"tenant", "tenant-a"},
        {"source", "source-foreign"}, {"source_kind", "operator_snapshot_label"},
        {"source_revision", "none"}, {"shard", "shard-a"}, {"node", "node2"},
        {"scope", foreign_summary.scope_key}, {"digest", foreign_digest},
        {"size", foreign_payload.size()}, {"artifact", foreign_id}};
    const auto foreign_record_text = foreign_record.dump();
    ASSERT_EQ(store->put("principal-a", "shard-a", foreign_id, foreign_payload),
              themis::sharding::ShardArtifactFragmentStore::PutResult::Stored);
    ASSERT_EQ(store->put("principal-a", "shard-a", "tspjm1-" + foreign_id,
                         std::vector<uint8_t>(foreign_record_text.begin(),
                                              foreign_record_text.end())),
              themis::sharding::ShardArtifactFragmentStore::PutResult::Stored);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
        foreign_id, foreign_payload.size(), 1000, "manifest-foreign"),
        std::runtime_error);
    manifest = std::move(remote_manifest);
    auto fetcher = std::make_shared<dt::ShardRPCFragmentFetcher>(
        std::unordered_map<std::string, std::shared_ptr<ShardRPCClient>>{
            {"node2", rpc_client}});

    ASSERT_EQ(manifest.shard_placements().size(), 1u);
    auto placement = manifest.shard_placements().front();
    ASSERT_EQ(placement.shard_content_hash, digest);

#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_GRAPH)
    namespace kg = themis::rag::kg;
    kg::KnowledgeGraph graph;
    kg::KGNode node;
    node.id = "alpha-node";
    node.canonical_name = "Alpha";
    node.type = kg::EntityType::CONCEPT;
    graph.addNode(std::move(node));
    auto validator = std::make_shared<themis::rag::GraphTruthValidator>();
    validator->setKnowledgeGraphRetriever(
        std::make_shared<kg::KnowledgeGraphRetriever>(graph));
#endif
    dt::DistributedTensorPlanner planner;
    planner.setFragmentFetcher(fetcher);
#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_GRAPH)
    planner.setGraphValidator(validator);
#endif
    tensor::ShardSummary routing;
    routing.shard_id = "shard-a";
    routing.shard_relevance = 0.9f;

    auto plan = planner.buildRetrievalPlan({routing}, manifest, "Alpha", "corr-a");
    ASSERT_EQ(plan.fragment_requests.size(), 1u);
    plan.fragment_results = planner.executeFragmentLoads(plan.fragment_requests, "corr-a");
    ASSERT_EQ(plan.fragment_results.size(), 1u);
    ASSERT_TRUE(plan.fragment_results[0].success) << plan.fragment_results[0].error_reason;
    EXPECT_EQ(plan.fragment_results[0].fragment_data, payload);
    const auto decoded = dt::GraphSummaryProjectionCodec::decode(
        plan.fragment_results[0].fragment_data);
    ASSERT_TRUE(decoded.ok());
    EXPECT_EQ(decoded.summary->scope_key, summary.scope_key);
#if defined(THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_GRAPH)
    const auto validation = planner.validateAgainstGraphTruth(plan, "Alpha");
    ASSERT_FALSE(validation.evidences.empty());
    EXPECT_TRUE(plan.passed_graph_validation);
    EXPECT_TRUE(planner.isValidFinalPlan(plan));
#endif

    placement.shard_content_hash = sha256("wrong");
    manifest.add_shard_placement(placement);
    auto corrupt_plan =
        planner.buildRetrievalPlan({routing}, manifest, "Alpha", "corr-b");
    ASSERT_EQ(corrupt_plan.fragment_requests.size(), 1u);
    corrupt_plan.fragment_results =
        planner.executeFragmentLoads(corrupt_plan.fragment_requests, "corr-b");
    ASSERT_EQ(corrupt_plan.fragment_results.size(), 1u);
    EXPECT_FALSE(corrupt_plan.fragment_results[0].success);
    EXPECT_TRUE(corrupt_plan.fragment_results[0].fragment_data.empty());
    EXPECT_FALSE(planner.isValidFinalPlan(corrupt_plan));

    const auto unauthorized_config =
        raftClientConfig(root.path, config.listen_address, "node3", "node2");
    ShardRPCClient unauthorized(unauthorized_config);
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
        unauthorized, "principal-a", "tenant-a", "shard-a", "node2",
        manifest.artifact_id(), payload.size(), 1000, "manifest-e"),
        std::runtime_error);
    EXPECT_THROW(unauthorized.fetchTensorFragment(
        "node2", "shard-a", manifest.artifact_id(), payload.size(), 1000, "corr-c"),
        std::runtime_error);
    ASSERT_TRUE(publisher->revoke("principal-a", manifest.artifact_id()));
    EXPECT_FALSE(publisher->load("principal-a", manifest.artifact_id()));
    const auto after_revoke = rpc_client->listTensorArtifacts(
        "node2", "shard-a", "tenant-a", 60000,
        themis::sharding::kMaxTensorArtifactCatalogPageSize, {}, 1000,
        "catalog-revoke");
    EXPECT_TRUE(std::none_of(
        after_revoke.entries.begin(), after_revoke.entries.end(),
        [&manifest](const auto& entry) {
            return entry.artifact_id == manifest.artifact_id();
        }));
    EXPECT_THROW((void)dt::LocalProjectionPublisher::loadRemote(
                     *rpc_client, "principal-a", "tenant-a", "shard-a", "node2",
                     manifest.artifact_id(), payload.size(), 1000, "manifest-revoke"),
                 std::runtime_error);

    constexpr char digits[] = "0123456789abcdef";
    std::string artifact_hex;
    for (const unsigned char byte : manifest.artifact_id()) {
        artifact_hex.push_back(digits[byte >> 4]);
        artifact_hex.push_back(digits[byte & 15]);
    }
    const auto manifest_key =
        "themis/tensor-projection-manifest/v1/7072696e636970616c2d61/" + artifact_hex;
    ASSERT_TRUE(db->put(manifest_key, std::string_view{"invalid"}));
    EXPECT_THROW((void)publisher->load("principal-a", manifest.artifact_id()),
                 std::runtime_error);
    EXPECT_THROW((void)publisher->publish("principal-a", "tenant-a", "source-a", summary),
                 std::runtime_error);
}
#endif

void sendChunk(rpc::ShardService::Stub& stub, const rpc::ShardTransferChunk& request,
               grpc::StatusCode expected_status, std::uint64_t expected_checkpoint = 0) {
    grpc::ClientContext context;
    context.set_deadline(deadline());
    auto stream = stub.StreamShardTransfer(&context);
    const bool wrote = stream->Write(request);
    stream->WritesDone();
    rpc::ShardTransferCheckpoint checkpoint;
    const bool acknowledged = stream->Read(&checkpoint);
    if (acknowledged) {
        rpc::ShardTransferCheckpoint extra;
        EXPECT_FALSE(stream->Read(&extra));
    }
    const auto status = stream->Finish();
    ASSERT_EQ(status.error_code(), expected_status) << status.error_message();
    if (expected_status == grpc::StatusCode::OK) {
        EXPECT_TRUE(wrote);
        ASSERT_TRUE(acknowledged);
        EXPECT_EQ(checkpoint.next_chunk(), expected_checkpoint);
    } else {
        EXPECT_FALSE(acknowledged);
    }
}

TEST(ShardTransferGrpc, ResumesAfterReceiverCrashAndRejectsInvalidTransfers) {
    const FixtureDirectory root;
    const auto receiver_tls = themis::tests::generateSelfSignedPemMaterial("1", "localhost", {"localhost"});
    const auto sender_tls = themis::tests::generateSelfSignedPemMaterial("2", kSourceIdentity, {kSourceIdentity});
    const auto unbound_tls = themis::tests::generateSelfSignedPemMaterial("3", "unbound.test", {"unbound.test"});
    writePem(root.path / "receiver-cert.pem", receiver_tls.certificate_pem);
    writePem(root.path / "receiver-key.pem", receiver_tls.private_key_pem);
    writePem(root.path / "sender-cert.pem", sender_tls.certificate_pem);
    writePem(root.path / "sender-key.pem", sender_tls.private_key_pem);
    writePem(root.path / "trusted-clients.pem",
             sender_tls.certificate_pem + unbound_tls.certificate_pem);

    ReceiverProcess receiver;
    const auto first_address = receiver.start(root.path, true);
    auto channel = connect(first_address, receiver_tls.certificate_pem, sender_tls);
    ASSERT_TRUE(channel->WaitForConnected(deadline())) << "initial mTLS handshake failed";
    auto stub = rpc::ShardService::NewStub(channel);
    const auto snapshot = snapshotFor("resume");
    const auto& manifest = snapshot.manifest;
    const auto resume = prepareRequest(manifest);
    rpc::ShardTransferCheckpoint checkpoint;
    auto status = prepare(*stub, resume, checkpoint);
    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_EQ(checkpoint.next_chunk(), 0u);

    const auto first = chunk(resume.migration_id(), 0, kFirstPayload);
    ASSERT_NO_FATAL_FAILURE(sendChunk(*stub, first, grpc::StatusCode::OK, 1));
    ASSERT_TRUE(receiver.crash());
    stub.reset();
    channel.reset();

    const auto second_address = receiver.start(root.path, false);
    channel = connect(second_address, receiver_tls.certificate_pem, sender_tls);
    ASSERT_TRUE(channel->WaitForConnected(deadline())) << "mTLS handshake after restart failed";
    stub = rpc::ShardService::NewStub(channel);
    checkpoint.Clear();
    status = prepare(*stub, resume, checkpoint);
    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_EQ(checkpoint.next_chunk(), 1u);

    // Identical replay must acknowledge the persisted checkpoint, not append bytes again.
    ASSERT_NO_FATAL_FAILURE(sendChunk(*stub, first, grpc::StatusCode::OK, 1));
    ShardRPCClient::Config client_config;
    client_config.endpoint = second_address;
    client_config.shard_id = kSource;
    client_config.tls_cert_path = (root.path / "sender-cert.pem").string();
    client_config.tls_key_path = (root.path / "sender-key.pem").string();
    client_config.tls_ca_cert_path = (root.path / "receiver-cert.pem").string();
    ShardRPCClient client(client_config);
    bool admitted = false;
    unsigned reads = 0;
    ASSERT_TRUE(client.transferShard(
        manifest,
        [&](std::uint64_t index) {
            EXPECT_TRUE(admitted);
            EXPECT_EQ(index, 1u);
            ++reads;
            return snapshot.read_chunk(index);
        },
        [&] {
            EXPECT_FALSE(admitted);
            admitted = true;
        }));
    EXPECT_TRUE(admitted);
    EXPECT_EQ(reads, 1u);
    rpc::ShardTransferId id;
    id.set_migration_id(resume.migration_id());
    grpc::ClientContext verify_context;
    verify_context.set_deadline(deadline());
    rpc::ShardTransferVerified verified;
    status = stub->VerifyShardTransfer(&verify_context, id, &verified);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(verified.verified());

    const auto separately_assigned = snapshotFor("assigned-transfer-id");
    auto executor = themis::sharding::makeShardTransferExecutor(
        [&](const AutoRebalancer::MigrationRequest& approved) {
            EXPECT_EQ(approved.operation_id, "approved-operation-id");
            EXPECT_EQ(approved.operator_signature, "signed");
            return themis::sharding::ShardRangeExport{
                separately_assigned.manifest,
                std::make_shared<ShardRPCClient>(client_config),
                separately_assigned.read_chunk};
        });
    AutoRebalancer::MigrationRequest approved_request;
    approved_request.operation_id = "approved-operation-id";
    approved_request.operator_signature = "signed";
    approved_request.operation.source_shard_id = kSource;
    approved_request.operation.target_shard_id = kTarget;
    approved_request.operation.token_range_start = 100;
    approved_request.operation.token_range_end = 200;
    const auto executor_result = executor(approved_request);
    EXPECT_EQ(executor_result.outcome, AutoRebalancer::MigrationOutcome::TRANSFER_VERIFIED);

    auto unbound_channel = connect(second_address, receiver_tls.certificate_pem, unbound_tls);
    ASSERT_TRUE(unbound_channel->WaitForConnected(deadline()))
        << "unbound certificate must be trusted by TLS before testing principal rejection";
    auto unbound = rpc::ShardService::NewStub(unbound_channel);
    status = prepare(*unbound, resume, checkpoint);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::PERMISSION_DENIED) << status.error_message();

    const auto abort = prepareRequest(assignment("abort"));
    status = prepare(*stub, abort, checkpoint);
    ASSERT_TRUE(status.ok()) << status.error_message();
    ASSERT_NO_FATAL_FAILURE(sendChunk(
        *stub, chunk(abort.migration_id(), 0, kFirstPayload), grpc::StatusCode::OK, 1));
    id.set_migration_id(abort.migration_id());
    grpc::ClientContext abort_context;
    abort_context.set_deadline(deadline());
    rpc::ShardTransferAborted aborted;
    status = stub->AbortShardTransfer(&abort_context, id, &aborted);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_TRUE(aborted.aborted());
    status = prepare(*stub, abort, checkpoint);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION) << status.error_message();

    const auto bad_digest = prepareRequest(assignment("bad-digest"));
    status = prepare(*stub, bad_digest, checkpoint);
    ASSERT_TRUE(status.ok()) << status.error_message();
    auto corrupt = chunk(bad_digest.migration_id(), 0, kFirstPayload);
    corrupt.set_sha256(sha256("different payload"));
    ASSERT_NO_FATAL_FAILURE(sendChunk(*stub, corrupt, grpc::StatusCode::INVALID_ARGUMENT));
    status = prepare(*stub, bad_digest, checkpoint);
    ASSERT_TRUE(status.ok()) << status.error_message();
    EXPECT_EQ(checkpoint.next_chunk(), 0u);

    ASSERT_TRUE(receiver.crash());
    {
        ShardTransferStore reopened((root.path / "stage").string(), kTarget,
            [&](const ShardTransferManifest& candidate) { return candidate == manifest; });
        std::string persisted;
        reopened.readVerified(manifest, [&](std::string_view chunk) { persisted.append(chunk); });
        const auto records = decodeRecords(persisted);
        ASSERT_EQ(records.size(), 2u);
        EXPECT_EQ(records[0].first, "a");
        EXPECT_EQ(records[0].second, kValue);
        EXPECT_EQ(records[1].first, "z");
        EXPECT_EQ(records[1].second, std::string("b\0c", 3));
    }

    auto stale_channel = connect(receiver.start(root.path, false, true),
                                 receiver_tls.certificate_pem, sender_tls);
    ASSERT_TRUE(stale_channel->WaitForConnected(deadline()));
    auto stale = rpc::ShardService::NewStub(stale_channel);
    status = prepare(*stale, resume, checkpoint);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION) << status.error_message();
    id.set_migration_id(resume.migration_id());
    grpc::ClientContext stale_verify_context;
    stale_verify_context.set_deadline(deadline());
    status = stale->VerifyShardTransfer(&stale_verify_context, id, &verified);
    EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION) << status.error_message();
}

TEST(RaftPeerGrpc, AuthenticatedVoteAndDurableAppendEntries) {
    const FixtureDirectory root;
    const auto server_tls =
        themis::tests::generateSelfSignedPemMaterial("101", "localhost", {"localhost"});
    const auto client_tls =
        themis::tests::generateSelfSignedPemMaterial("102", "node1.test", {"node1.test"});
    const auto unbound_tls =
        themis::tests::generateSelfSignedPemMaterial("103", "intruder.test", {"intruder.test"});
    writePem(root.path / "server-cert.pem", server_tls.certificate_pem);
    writePem(root.path / "server-key.pem", server_tls.private_key_pem);
    writePem(root.path / "client-cert.pem", client_tls.certificate_pem);
    writePem(root.path / "client-key.pem", client_tls.private_key_pem);
    writePem(root.path / "trusted-clients.pem",
             client_tls.certificate_pem + unbound_tls.certificate_pem);

    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "node2";
    raft_config.raft_config.cluster_members = {"node1", "node2"};
    raft_config.raft_config.persistence_path = (root.path / "raft.journal").string();
    auto raft = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);

    ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + std::to_string(loopbackPort());
    server_config.tls_cert_path = (root.path / "server-cert.pem").string();
    server_config.tls_key_path = (root.path / "server-key.pem").string();
    server_config.tls_ca_cert_path = (root.path / "trusted-clients.pem").string();
    server_config.raft_identity_bindings = {
        {"x509_subject_alternative_name", "node1.test", "node1"},
    };
    server_config.raft_group_resolver =
        [raft](const std::string& group_id)
            -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
            if (group_id == "payments") {
                return raft;
            }
            return {};
        };
    themisdb::sharding::RaftSnapshotManager::Config receiver_snapshot_config;
    receiver_snapshot_config.snapshot_directory =
        (root.path / "receiver-snapshots").string();
    auto receiver_snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            receiver_snapshot_config);
    auto receiver_decisions =
        std::make_shared<themis::sharding::RaftTwoPhaseCommitDecisionStore>(
            raft, "payments");
    auto restored_application_state =
        std::make_shared<std::vector<uint8_t>>();
    server_config.raft_snapshot_manager_resolver =
        [receiver_snapshots](const std::string& group_id) {
            return group_id == "payments" ? receiver_snapshots : nullptr;
        };
    server_config.raft_snapshot_install_handler =
        [receiver_decisions, restored_application_state](
            themisdb::sharding::RaftConsensus& receiver,
            themisdb::sharding::RaftSnapshotManager&,
            const std::string& leader_id,
            uint64_t leader_term,
            const themisdb::sharding::RaftSnapshot& snapshot) {
            const auto extension = snapshot.extensions.find(std::string(
                themis::sharding::RaftTwoPhaseCommitDecisionStore::
                    kSnapshotExtensionName));
            if (extension == snapshot.extensions.end()) {
                return false;
            }
            auto application_state =
                themis::utils::zstd_decompress(snapshot.data);
            if (!receiver.getRaftState().installSnapshotFromLeader(
                    leader_id, leader_term, snapshot.snapshot_index,
                    snapshot.snapshot_term)) {
                return false;
            }
            receiver_decisions->restoreSnapshotState(
                snapshot.snapshot_index, snapshot.snapshot_term,
                extension->second);
            *restored_application_state = std::move(application_state);
            return true;
        };
    ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());

    ShardRPCClient::Config client_config;
    client_config.endpoint = server_config.listen_address;
    client_config.tls_cert_path = (root.path / "client-cert.pem").string();
    client_config.tls_key_path = (root.path / "client-key.pem").string();
    client_config.tls_ca_cert_path = (root.path / "server-cert.pem").string();
    client_config.local_node_id = "node1";
    client_config.expected_peer_node_id = "node2";
    client_config.expected_peer_identity_property = "x509_subject_alternative_name";
    client_config.expected_peer_identity_value = "localhost";
    client_config.timeout_ms = 1000;
    themisdb::sharding::RaftShardManager::Config manager_config;
    manager_config.raft_config.raft_config.node_id = "node1";
    manager_config.raft_config.raft_config.persistence_path =
        (root.path / "leader.journal").string();
    manager_config.raft_config.raft_config.election_timeout_min_ms = 100;
    manager_config.raft_config.raft_config.election_timeout_max_ms = 150;
    manager_config.raft_config.raft_config.heartbeat_interval_ms = 50;
    manager_config.replication_factor = 2;
    manager_config.enable_auto_start = false;
    manager_config.raft_peer_config_resolver =
        [client_config](const std::string& peer_node_id) mutable
            -> std::optional<ShardRPCClient::Config> {
            if (peer_node_id != "node2") {
                return std::nullopt;
            }
            return client_config;
        };
    themisdb::sharding::RaftShardManager manager(manager_config);
    ASSERT_TRUE(manager.initializeShard("payments", {"node1", "node2"}));
    ASSERT_TRUE(manager.startShard("payments"));
    const auto leader = manager.getRaftInstance("payments");
    ASSERT_NE(leader, nullptr);
    const auto election_deadline = std::chrono::steady_clock::now() + 5s;
    while (!leader->isLeader() && std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_TRUE(leader->isLeader()) << "mTLS VoteRequest did not establish a leader";
    ASSERT_TRUE(manager.proposeWrite("payments", "durable-decision").get())
        << "mTLS AppendEntries did not reach quorum";
    EXPECT_EQ(leader->getRaftState().getLog().getCommitIndex(), 1u);
    ASSERT_TRUE(raft->getRaftState().getLog().getEntry(1).has_value());
    EXPECT_EQ(raft->getRaftState().getLog().getEntry(1)->command, "durable-decision");

    themisdb::sharding::RaftSnapshotManager::Config source_snapshot_config;
    source_snapshot_config.snapshot_directory =
        (root.path / "leader-snapshots").string();
    themisdb::sharding::RaftSnapshotManager source_snapshots(
        source_snapshot_config);
    const std::vector<uint8_t> application_state{
        'd', 'u', 'r', 'a', 'b', 'l', 'e', '-', 's', 't', 'a', 't', 'e'};
    auto source_decisions = manager.createTwoPhaseCommitDecisionStore(
        "payments", source_snapshots);
    EXPECT_THROW((void)source_decisions->writer()(
        "grpc-snapshot-coordinator", "grpc-snapshot-transaction",
        {true, std::optional<int64_t>{123}}), std::runtime_error);
    EXPECT_THROW((void)source_decisions->lookup()(
        "grpc-snapshot-coordinator", "grpc-snapshot-transaction"), std::runtime_error);

    // Prepare an existing decision snapshot using an independent single-voter
    // authority, then replicate its real log command over mTLS. This exercises
    // snapshot transfer and follower restoration without bypassing the
    // multi-voter authority's fail-closed contract.
    themisdb::sharding::RaftConsensus::Config seed_config;
    seed_config.raft_config.node_id = "snapshot-seed";
    seed_config.raft_config.cluster_members = {"snapshot-seed"};
    seed_config.raft_config.persistence_path = (root.path / "seed.journal").string();
    auto seed = std::make_shared<themisdb::sharding::RaftConsensus>(seed_config);
    ASSERT_GT(leader->getCurrentTerm(), 0u);
    seed->getRaftState().becomeFollower(leader->getCurrentTerm() - 1);
    seed->getRaftState().startElection();
    ASSERT_TRUE(seed->isLeader());
    ASSERT_TRUE(seed->proposeWithIndex("durable-decision").has_value());
    themis::sharding::RaftTwoPhaseCommitDecisionStore seed_decisions(seed, "payments");
    ASSERT_TRUE(seed_decisions.writer()(
        "grpc-snapshot-coordinator", "grpc-snapshot-transaction",
        {true, std::optional<int64_t>{123}}));
    const auto decision_entry = seed->getRaftState().getLog().getEntry(2);
    ASSERT_TRUE(decision_entry.has_value());
    ASSERT_TRUE(manager.proposeWrite("payments", decision_entry->command).get());
    const auto snapshot_index =
        leader->getRaftState().getLog().getCommitIndex();
    const auto snapshot_entry =
        leader->getRaftState().getLog().getEntry(snapshot_index);
    ASSERT_TRUE(snapshot_entry.has_value());
    ASSERT_EQ(snapshot_index, 2u);
    ASSERT_EQ(snapshot_entry->term, decision_entry->term);
    EXPECT_THROW((void)source_decisions->captureSnapshotState(
        snapshot_index, snapshot_entry->term), std::runtime_error);
    EXPECT_THROW((void)source_decisions->createAndInstallSnapshot(
        source_snapshots, snapshot_index, snapshot_entry->term, application_state),
        std::runtime_error);
    EXPECT_EQ(leader->getRaftState().getSnapshotIndex(), 0u);
    themisdb::sharding::RaftSnapshotExtensions seed_extensions;
    seed_extensions.emplace(
        std::string(themis::sharding::RaftTwoPhaseCommitDecisionStore::
                        kSnapshotExtensionName),
        seed_decisions.captureSnapshotState(snapshot_index, snapshot_entry->term));
    ASSERT_TRUE(source_snapshots.createAndInstall(
        leader->getRaftState(), snapshot_index, snapshot_entry->term,
        application_state, seed_extensions));
    ShardRPCClient client(client_config);
    const auto follower_term_before_rejected_snapshot = raft->getCurrentTerm();
    EXPECT_THROW((void)client.installRaftSnapshot(
        "payments", "node2", source_snapshots, snapshot_entry->term + 1,
        snapshot_index, snapshot_entry->term + 1, 5000), std::runtime_error);
    EXPECT_EQ(raft->getRaftState().getSnapshotIndex(), 0u);
    EXPECT_EQ(raft->getCurrentTerm(), follower_term_before_rejected_snapshot);
    EXPECT_FALSE(receiver_snapshots->loadSnapshot(snapshot_index).has_value());
    const auto snapshot_result = client.installRaftSnapshot(
        "payments", "node2", source_snapshots, leader->getCurrentTerm(),
        snapshot_index, snapshot_entry->term, 5000);
    ASSERT_TRUE(snapshot_result.installed);
    EXPECT_EQ(snapshot_result.snapshot_index, snapshot_index);
    EXPECT_EQ(snapshot_result.snapshot_term, snapshot_entry->term);
    EXPECT_EQ(raft->getRaftState().getSnapshotIndex(), snapshot_index);
    EXPECT_EQ(raft->getRaftState().getSnapshotTerm(), snapshot_entry->term);
    EXPECT_EQ(*restored_application_state, application_state);
    const auto source_snapshot = source_snapshots.loadSnapshot(snapshot_index);
    const auto receiver_snapshot = receiver_snapshots->loadSnapshot(snapshot_index);
    ASSERT_TRUE(source_snapshot.has_value());
    ASSERT_TRUE(receiver_snapshot.has_value());
    const auto extension_name = std::string(
        themis::sharding::RaftTwoPhaseCommitDecisionStore::
            kSnapshotExtensionName);
    ASSERT_TRUE(source_snapshot->extensions.contains(extension_name));
    ASSERT_TRUE(receiver_snapshot->extensions.contains(extension_name));
    EXPECT_EQ(receiver_snapshot->extensions.at(extension_name),
              source_snapshot->extensions.at(extension_name));

    grpc::SslCredentialsOptions unbound_credentials;
    unbound_credentials.pem_root_certs = server_tls.certificate_pem;
    unbound_credentials.pem_cert_chain = unbound_tls.certificate_pem;
    unbound_credentials.pem_private_key = unbound_tls.private_key_pem;
    grpc::ChannelArguments channel_args;
    channel_args.SetInt("grpc.enable_http_proxy", 0);
    channel_args.SetSslTargetNameOverride("localhost");
    auto unbound_channel = grpc::CreateCustomChannel(
        server_config.listen_address, grpc::SslCredentials(unbound_credentials), channel_args);
    auto unbound_stub = rpc::ShardService::NewStub(unbound_channel);
    rpc::RaftVoteRequestProto forged_vote;
    forged_vote.set_raft_group_id("payments");
    forged_vote.set_candidate_id("intruder");
    forged_vote.set_term(2);
    rpc::RaftVoteResponseProto forged_response;
    grpc::ClientContext forged_context;
    forged_context.set_deadline(std::chrono::system_clock::now() + 2s);
    const auto forged_status =
        unbound_stub->RequestVote(&forged_context, forged_vote, &forged_response);
    EXPECT_EQ(forged_status.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(raft->getCurrentTerm(), 1u);
}

TEST(RaftPeerGrpc, LaggingFollowerInstallsBoundedSnapshotAndResumesAppendEntries) {
    const FixtureDirectory root;
    (void)writeRaftCertificates(root.path, {"node1", "node2"});

    const auto endpoint = "127.0.0.1:" + std::to_string(loopbackPort());
    const auto follower_journal = root.path / "node2.journal";
    themisdb::sharding::RaftConsensus::Config follower_config;
    follower_config.raft_config.node_id = "node2";
    follower_config.raft_config.cluster_members = {"node1", "node2"};
    follower_config.raft_config.persistence_path = follower_journal.string();
    auto follower = std::make_shared<themisdb::sharding::RaftConsensus>(follower_config);

    themisdb::sharding::RaftSnapshotManager::Config receiver_snapshot_config;
    receiver_snapshot_config.snapshot_directory =
        (root.path / "receiver-snapshots").string();
    auto receiver_snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            receiver_snapshot_config);
    std::atomic<int> installs{0};
    std::promise<void> install_started;
    auto started = install_started.get_future();
    std::promise<void> release_install;
    auto may_install = release_install.get_future();

    auto make_server = [&]() {
        ShardRPCServer::Config server_config;
        server_config.listen_address = endpoint;
        server_config.tls_cert_path = (root.path / "node2-cert.pem").string();
        server_config.tls_key_path = (root.path / "node2-key.pem").string();
        server_config.tls_ca_cert_path = (root.path / "trusted-clients.pem").string();
        server_config.raft_identity_bindings = {
            {"x509_subject_alternative_name", "node1.test", "node1"},
            {"x509_subject_alternative_name", "node2.test", "node2"},
        };
        server_config.raft_group_resolver =
            [&](const std::string& group_id)
                -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
                return group_id == kRaftGroup ? follower : nullptr;
            };
        server_config.raft_snapshot_manager_resolver =
            [&](const std::string& group_id)
                -> std::shared_ptr<themisdb::sharding::RaftSnapshotManager> {
                return group_id == kRaftGroup ? receiver_snapshots : nullptr;
            };
        server_config.raft_snapshot_install_handler =
            [&](
                themisdb::sharding::RaftConsensus& raft,
                themisdb::sharding::RaftSnapshotManager&,
                const std::string& leader_id,
                uint64_t leader_term,
                const themisdb::sharding::RaftSnapshot& snapshot) {
                if (++installs == 1) {
                    install_started.set_value();
                    if (may_install.wait_for(5s) != std::future_status::ready) {
                        return false;
                    }
                }
                return raft.getRaftState().installSnapshotFromLeader(
                    leader_id, leader_term,
                    snapshot.snapshot_index, snapshot.snapshot_term);
            };
        server_config.max_raft_snapshot_bytes = 16ULL * 1024ULL * 1024ULL;
        return std::make_unique<themis::sharding::ShardRPCServer>(server_config);
    };

    auto server = make_server();
    ASSERT_TRUE(server->start());
    auto client_config = raftClientConfig(root.path, endpoint, "node1", "node2");
    client_config.max_raft_snapshot_bytes = 16ULL * 1024ULL * 1024ULL;

    themisdb::sharding::RaftSnapshotManager::Config source_snapshot_config;
    source_snapshot_config.snapshot_directory =
        (root.path / "leader-snapshots").string();
    auto source_snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            source_snapshot_config);

    themisdb::sharding::RaftShardManager::Config manager_config;
    manager_config.raft_config.raft_config.node_id = "node1";
    manager_config.raft_config.raft_config.cluster_members = {"node1", "node2"};
    manager_config.raft_config.raft_config.persistence_path =
        (root.path / "node1.journal").string();
    manager_config.raft_config.raft_config.election_timeout_min_ms = 100;
    manager_config.raft_config.raft_config.election_timeout_max_ms = 150;
    manager_config.raft_config.raft_config.heartbeat_interval_ms = 25;
    // Exercise durable proposal quorum while the snapshot is in flight,
    // independently of the periodic partition-based admission policy.
    manager_config.raft_config.read_only_on_partition = false;
    manager_config.replication_factor = 2;
    manager_config.enable_auto_start = false;
    manager_config.raft_peer_config_resolver =
        [client_config](const std::string& peer_node_id) mutable
            -> std::optional<ShardRPCClient::Config> {
            if (peer_node_id != "node2") {
                return std::nullopt;
            }
            return client_config;
        };
    manager_config.raft_snapshot_manager_resolver =
        [source_snapshots](const std::string& group_id) {
            return group_id == kRaftGroup ? source_snapshots : nullptr;
        };
    manager_config.raft_snapshot_timeout_ms = 5000;

    themisdb::sharding::RaftShardManager manager(manager_config);
    ASSERT_TRUE(manager.initializeShard(kRaftGroup, {"node1", "node2"}));
    ASSERT_TRUE(manager.startShard(kRaftGroup));
    const auto leader = manager.getRaftInstance(kRaftGroup);
    ASSERT_NE(leader, nullptr);
    const auto election_deadline = std::chrono::steady_clock::now() + 5s;
    while (!leader->isLeader() && std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_TRUE(leader->isLeader());

    ASSERT_TRUE(manager.proposeWrite(kRaftGroup, "before-snapshot").get());
    const auto first_entry = leader->getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(first_entry.has_value());
    constexpr std::string_view application_state = "bounded";
    ASSERT_TRUE(source_snapshots->createAndInstall(
        leader->getRaftState(), first_entry->index, first_entry->term,
        std::vector<uint8_t>(application_state.begin(), application_state.end())));
    ASSERT_EQ(leader->getReplicaStates().size(), 1u);
    const auto peer_progress = [&] { return leader->getReplicaStates().front(); };
    ASSERT_EQ(peer_progress().match_index, 1u);
    ASSERT_EQ(peer_progress().next_index, 2u);

    server.reset();
    const auto outage_deadline = std::chrono::steady_clock::now() + 5s;
    while (peer_progress().consecutive_failures == 0 &&
           std::chrono::steady_clock::now() < outage_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_GT(peer_progress().consecutive_failures, 0u);
    EXPECT_EQ(peer_progress().next_index, 2u) << "transport failure is not a log rejection";
    EXPECT_EQ(peer_progress().match_index, 1u);

    follower.reset();
    receiver_snapshots.reset();
    std::error_code error;
    ASSERT_TRUE(std::filesystem::remove(follower_journal, error)) << error.message();
    ASSERT_FALSE(error);
    follower = std::make_shared<themisdb::sharding::RaftConsensus>(follower_config);
    ASSERT_EQ(follower->getRaftState().getLog().getLastLogIndex(), 0u);
    themisdb::sharding::RaftSnapshotManager::Config fresh_receiver_snapshot_config;
    fresh_receiver_snapshot_config.snapshot_directory =
        (root.path / "receiver-snapshots-fresh").string();
    receiver_snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            fresh_receiver_snapshot_config);
    server = make_server();
    ASSERT_TRUE(server->start());

    // A fresh mTLS channel cannot prove that the manager's existing channel has
    // reconnected. Wait for its heartbeat to start an actual snapshot install.
    ASSERT_EQ(started.wait_for(5s), std::future_status::ready)
        << "manager heartbeat did not reach the follower snapshot installer";
    ASSERT_TRUE(leader->isLeader());
    ASSERT_FALSE(leader->isReadOnly());
    EXPECT_EQ(peer_progress().next_index, 1u);
    EXPECT_EQ(follower->getRaftState().getSnapshotIndex(), 0u);

    auto proposal = std::async(std::launch::async, [&] {
        return manager.proposeWrite(kRaftGroup, "requires-snapshot").get();
    });
    const auto proposal_deadline = std::chrono::steady_clock::now() + 2s;
    while (leader->getRaftState().getLog().getLastLogIndex() < 2 &&
           std::chrono::steady_clock::now() < proposal_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_EQ(leader->getRaftState().getLog().getLastLogIndex(), 2u);
    EXPECT_EQ(proposal.wait_for(250ms), std::future_status::timeout)
        << "proposal must wait for the in-flight snapshot, not open a second stream";
    EXPECT_EQ(leader->getRaftState().getLog().getCommitIndex(), 1u);
    release_install.set_value();
    ASSERT_TRUE(proposal.get()) << "snapshot catch-up proposal was rejected";

    ASSERT_EQ(installs.load(), 1);
    ASSERT_EQ(follower->getRaftState().getSnapshotIndex(), first_entry->index);
    ASSERT_EQ(follower->getRaftState().getSnapshotTerm(), first_entry->term);
    EXPECT_EQ(follower->getCurrentTerm(), leader->getCurrentTerm());
    const auto received = receiver_snapshots->loadSnapshot(first_entry->index);
    ASSERT_TRUE(received.has_value());
    EXPECT_EQ(received->snapshot_term, first_entry->term);
    EXPECT_EQ(received->checksum, sha256(application_state));
    const auto recovered_entry = follower->getRaftState().getLog().getEntry(2);
    ASSERT_TRUE(recovered_entry.has_value());
    EXPECT_EQ(recovered_entry->command, "requires-snapshot");
    EXPECT_EQ(leader->getRaftState().getLog().getCommitIndex(), 2u);
    EXPECT_EQ(peer_progress().match_index, 2u);
    EXPECT_EQ(peer_progress().next_index, 3u);

    ASSERT_TRUE(manager.proposeWrite(kRaftGroup, "after-snapshot").get());

    EXPECT_EQ(installs.load(), 1);
    EXPECT_EQ(follower->getRaftState().getSnapshotIndex(), first_entry->index);
    EXPECT_EQ(follower->getRaftState().getSnapshotTerm(), first_entry->term);
    const auto committed = leader->getRaftState().getLog().getCommitIndex();
    ASSERT_EQ(committed, 3u);
    const auto follower_entry = follower->getRaftState().getLog().getEntry(committed);
    ASSERT_TRUE(follower_entry.has_value());
    EXPECT_EQ(follower_entry->command, "after-snapshot");
}

TEST(RaftPeerGrpc, VolatileFollowerCannotGrantVoteOrAppendAck) {
    const FixtureDirectory root;
    const auto server_tls =
        themis::tests::generateSelfSignedPemMaterial("201", "localhost", {"localhost"});
    const auto client_tls =
        themis::tests::generateSelfSignedPemMaterial("202", "node1.test", {"node1.test"});
    writePem(root.path / "volatile-server-cert.pem", server_tls.certificate_pem);
    writePem(root.path / "volatile-server-key.pem", server_tls.private_key_pem);
    writePem(root.path / "volatile-client-cert.pem", client_tls.certificate_pem);
    writePem(root.path / "volatile-client-key.pem", client_tls.private_key_pem);
    writePem(root.path / "volatile-trusted-clients.pem", client_tls.certificate_pem);

    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "node2";
    raft_config.raft_config.cluster_members = {"node1", "node2"};
    raft_config.raft_config.persistence_path.clear();
    auto volatile_raft =
        std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);

    ShardRPCServer::Config server_config;
    server_config.listen_address = "127.0.0.1:" + std::to_string(loopbackPort());
    server_config.tls_cert_path = (root.path / "volatile-server-cert.pem").string();
    server_config.tls_key_path = (root.path / "volatile-server-key.pem").string();
    server_config.tls_ca_cert_path = (root.path / "volatile-trusted-clients.pem").string();
    server_config.raft_identity_bindings = {
        {"x509_subject_alternative_name", "node1.test", "node1"},
    };
    server_config.raft_group_resolver =
        [volatile_raft](const std::string& group_id)
            -> std::shared_ptr<themisdb::sharding::RaftConsensus> {
            if (group_id == "payments") {
                return volatile_raft;
            }
            return {};
        };
    ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());

    ShardRPCClient::Config client_config;
    client_config.endpoint = server_config.listen_address;
    client_config.tls_cert_path = (root.path / "volatile-client-cert.pem").string();
    client_config.tls_key_path = (root.path / "volatile-client-key.pem").string();
    client_config.tls_ca_cert_path = (root.path / "volatile-server-cert.pem").string();
    client_config.local_node_id = "node1";
    client_config.expected_peer_node_id = "node2";
    client_config.expected_peer_identity_property =
        "x509_subject_alternative_name";
    client_config.expected_peer_identity_value = "localhost";
    ShardRPCClient client(client_config);

    themisdb::sharding::AppendEntriesRequest append_request;
    append_request.term = 0;
    append_request.leader_id = "node1";
    append_request.prev_log_index = 0;
    append_request.prev_log_term = 0;
    append_request.leader_commit = 0;
    append_request.entries.push_back(
        themisdb::sharding::LogEntry(0, 1, "must-not-be-acked", 0));
    const auto append =
        client.appendRaftEntries("payments", "node2", append_request);
    EXPECT_FALSE(append.success);
    EXPECT_EQ(append.match_index, 0u);

    themisdb::sharding::VoteRequest vote_request;
    vote_request.candidate_id = "node1";
    vote_request.term = 1;
    vote_request.last_log_index = 0;
    vote_request.last_log_term = 0;
    EXPECT_THROW(
        client.requestRaftVote("payments", "node2", vote_request),
        std::runtime_error);
    EXPECT_FALSE(volatile_raft->getRaftState().getLog().getEntry(1).has_value());
}

TEST(RaftPeerGrpc, TwoProcessRestartRetainsCommittedLogAndRejectsConflicts) {
    const FixtureDirectory root;
    const std::vector<std::string> members{"node1", "node2"};
    const auto certificates = writeRaftCertificates(root.path, members);
    constexpr auto election_mode = RaftPeerProcess::ElectionMode::ManualRestart;

    RaftPeerProcess follower;
    auto follower_address = follower.start(root.path, "node2", members, {}, {}, false, election_mode);
    ASSERT_TRUE(waitForRaftPeer(follower_address, certificates, "node1", "node2"))
        << "initial follower mTLS handshake failed";

    const std::map<std::string, std::string> addresses{{"node2", follower_address}};
    themisdb::sharding::RaftShardManager manager(raftManagerConfig(root.path, members, addresses));
    ASSERT_TRUE(manager.initializeShard(kRaftGroup, members));
    ASSERT_TRUE(manager.startShard(kRaftGroup));
    const auto leader = manager.getRaftInstance(kRaftGroup);
    ASSERT_NE(leader, nullptr);
    const auto election_deadline = std::chrono::steady_clock::now() + 5s;
    while (!leader->isLeader() && std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_TRUE(leader->isLeader()) << "remote follower vote did not elect the leader";
    ASSERT_TRUE(manager.proposeWrite(kRaftGroup, "durable-two-process-entry").get())
        << "remote follower did not durably acknowledge the proposal";

    const auto entry = leader->getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(entry.has_value());
    themisdb::sharding::AppendEntriesRequest append_request;
    append_request.term = leader->getCurrentTerm();
    ASSERT_GT(append_request.term, 0u);
    ASSERT_EQ(entry->term, append_request.term);
    append_request.leader_id = "node1";
    append_request.entries.push_back(*entry);
    append_request.leader_commit = entry->index;
    const auto append_to_follower = [&](const std::string& address,
                                        const themisdb::sharding::AppendEntriesRequest& request) {
        ShardRPCClient client(raftClientConfig(root.path, address, "node1", "node2"));
        return client.appendRaftEntries(kRaftGroup, "node2", request);
    };
    const auto durable_ack = append_to_follower(follower_address, append_request);
    ASSERT_EQ(durable_ack.term, append_request.term);
    ASSERT_TRUE(durable_ack.success);
    ASSERT_EQ(durable_ack.match_index, entry->index);

    ASSERT_TRUE(follower.crash()) << "follower process did not exit after SIGKILL";
    {
        themisdb::sharding::RaftLog journal((root.path / "node2.journal").string());
        const auto [term, voted_for] = journal.getHardState();
        ASSERT_EQ(term, append_request.term);
        ASSERT_EQ(voted_for, "node1");
        ASSERT_EQ(journal.getCommitIndex(), entry->index);
    }
    follower_address = follower.start(root.path, "node2", members, {}, {}, false, election_mode);
    ASSERT_TRUE(waitForRaftPeer(follower_address, certificates, "node1", "node2"))
        << "follower mTLS handshake failed after journal recovery";

    auto conflicting_request = append_request;
    conflicting_request.entries.front().command = "conflicting-payload";
    const auto conflict = append_to_follower(follower_address, conflicting_request);
    ASSERT_EQ(conflict.term, append_request.term);
    EXPECT_FALSE(conflict.success)
        << "restarted follower accepted a different payload at the persisted index and term";

    themisdb::sharding::AppendEntriesRequest recovered_prefix;
    recovered_prefix.term = append_request.term;
    recovered_prefix.leader_id = append_request.leader_id;
    recovered_prefix.prev_log_index = entry->index;
    recovered_prefix.prev_log_term = entry->term;
    recovered_prefix.leader_commit = entry->index;
    const auto recovered = append_to_follower(follower_address, recovered_prefix);
    ASSERT_EQ(recovered.term, append_request.term);
    EXPECT_TRUE(recovered.success)
        << "restarted follower did not recover the committed log prefix";
    EXPECT_EQ(recovered.match_index, entry->index);

    if (append_request.term > 0) {
        auto stale_request = recovered_prefix;
        stale_request.term = append_request.term - 1;
        const auto stale = append_to_follower(follower_address, stale_request);
        EXPECT_FALSE(stale.success);
        EXPECT_GE(stale.term, append_request.term);
    }

    themisdb::sharding::AppendEntriesRequest partial_prefix = recovered_prefix;
    partial_prefix.prev_log_index = entry->index + 100;
    partial_prefix.prev_log_term = entry->term;
    const auto partial = append_to_follower(follower_address, partial_prefix);
    EXPECT_FALSE(partial.success);
    EXPECT_LT(partial.match_index, partial_prefix.prev_log_index);

    ShardRPCClient::Config timeout_config =
        raftClientConfig(root.path, "127.0.0.1:" + std::to_string(loopbackPort()),
                         "node1", "node2");
    timeout_config.timeout_ms = 100;
    ShardRPCClient timeout_client(timeout_config);
    EXPECT_THROW(
        timeout_client.appendRaftEntries(kRaftGroup, "node2", recovered_prefix),
        std::runtime_error);
    ASSERT_TRUE(follower.crash());
    {
        themisdb::sharding::RaftLog journal((root.path / "node2.journal").string());
        const auto [term, voted_for] = journal.getHardState();
        EXPECT_EQ(term, append_request.term);
        EXPECT_EQ(voted_for, "node1");
        EXPECT_EQ(journal.getCommitIndex(), entry->index);
        const auto saved = journal.getEntry(entry->index);
        ASSERT_TRUE(saved.has_value());
        EXPECT_EQ(saved->term, entry->term);
        EXPECT_EQ(saved->command, entry->command);
    }
}

TEST(RaftPeerGrpc, ThreeProcessQuorumLossAndFollowerRestartPreserveDurablePrefix) {
    const FixtureDirectory root;
    const std::vector<std::string> members{"node1", "node2", "node3"};
    const auto certificates = writeRaftCertificates(root.path, members);
    constexpr auto election_mode = RaftPeerProcess::ElectionMode::ManualRestart;

    RaftPeerProcess follower2;
    RaftPeerProcess follower3;
    auto address2 = follower2.start(root.path, "node2", members, {}, {}, false, election_mode);
    auto address3 = follower3.start(root.path, "node3", members, {}, {}, false, election_mode);
    ASSERT_TRUE(waitForRaftPeer(address2, certificates, "node1", "node2"))
        << "node2 mTLS handshake failed";
    ASSERT_TRUE(waitForRaftPeer(address3, certificates, "node1", "node3"))
        << "node3 mTLS handshake failed";

    const std::map<std::string, std::string> addresses{
        {"node2", address2}, {"node3", address3}};
    themisdb::sharding::RaftShardManager manager(raftManagerConfig(root.path, members, addresses));
    ASSERT_TRUE(manager.initializeShard(kRaftGroup, members));
    ASSERT_TRUE(manager.startShard(kRaftGroup));
    const auto leader = manager.getRaftInstance(kRaftGroup);
    ASSERT_NE(leader, nullptr);
    const auto election_deadline = std::chrono::steady_clock::now() + 5s;
    while (!leader->isLeader() && std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    ASSERT_TRUE(leader->isLeader()) << "remote follower votes did not elect the leader";
    ASSERT_TRUE(manager.proposeWrite(kRaftGroup, "durable-three-process-entry").get())
        << "three-process Raft proposal did not reach quorum";

    const auto entry = leader->getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(entry.has_value());
    themisdb::sharding::AppendEntriesRequest append_request;
    append_request.term = leader->getCurrentTerm();
    ASSERT_GT(append_request.term, 0u);
    ASSERT_EQ(entry->term, append_request.term);
    append_request.leader_id = "node1";
    append_request.entries.push_back(*entry);
    append_request.leader_commit = entry->index;
    const auto append_to_follower = [&](const std::string& peer_node_id,
                                        const std::string& address,
                                        const themisdb::sharding::AppendEntriesRequest& request) {
        ShardRPCClient client(
            raftClientConfig(root.path, address, "node1", peer_node_id));
        return client.appendRaftEntries(kRaftGroup, peer_node_id, request);
    };
    for (const auto& [node_id, address] : addresses) {
        const auto response = append_to_follower(node_id, address, append_request);
        ASSERT_EQ(response.term, append_request.term) << node_id;
        ASSERT_TRUE(response.success) << node_id << " rejected the durable log entry";
        ASSERT_EQ(response.match_index, entry->index);
    }

    // The quorum election need not have used node2's vote. Establish it
    // explicitly so the restart check verifies the intended durable vote.
    {
        ShardRPCClient leader_client(
            raftClientConfig(root.path, address2, "node1", "node2"));
        themisdb::sharding::VoteRequest vote_request;
        vote_request.candidate_id = "node1";
        vote_request.term = append_request.term;
        vote_request.last_log_index = entry->index;
        vote_request.last_log_term = entry->term;
        const auto vote = leader_client.requestRaftVote(kRaftGroup, "node2", vote_request);
        ASSERT_EQ(vote.term, append_request.term);
        ASSERT_TRUE(vote.vote_granted);
    }

    ASSERT_TRUE(follower2.crash());
    ASSERT_TRUE(follower3.crash());
    {
        themisdb::sharding::RaftLog journal((root.path / "node2.journal").string());
        const auto [term, voted_for] = journal.getHardState();
        ASSERT_EQ(term, append_request.term);
        ASSERT_EQ(voted_for, "node1");
    }
    EXPECT_FALSE(manager.proposeWrite(kRaftGroup, "must-not-commit-without-quorum").get())
        << "leader reported a committed write after both remote processes were killed";
    EXPECT_EQ(leader->getRaftState().getLog().getCommitIndex(), entry->index);

    address2 = follower2.start(root.path, "node2", members, {}, {}, false, election_mode);
    ASSERT_TRUE(waitForRaftPeer(address2, certificates, "node1", "node2"))
        << "node2 mTLS handshake failed after crash/restart";
    {
        ShardRPCClient candidate_client(
            raftClientConfig(root.path, address2, "node3", "node2"));
        themisdb::sharding::VoteRequest competing_vote;
        competing_vote.candidate_id = "node3";
        competing_vote.term = append_request.term;
        competing_vote.last_log_index = entry->index;
        competing_vote.last_log_term = entry->term;
        const auto vote = candidate_client.requestRaftVote(
            kRaftGroup, "node2", competing_vote);
        ASSERT_EQ(vote.term, append_request.term);
        EXPECT_FALSE(vote.vote_granted)
            << "restarted node2 forgot its durable vote for the current term";
    }

    auto conflicting_request = append_request;
    conflicting_request.entries.front().command = "conflicting-payload";
    const auto conflict = append_to_follower("node2", address2, conflicting_request);
    ASSERT_EQ(conflict.term, append_request.term);
    EXPECT_FALSE(conflict.success)
        << "restarted node2 accepted a different payload at the persisted index and term";

    themisdb::sharding::AppendEntriesRequest recovered_prefix;
    recovered_prefix.term = append_request.term;
    recovered_prefix.leader_id = append_request.leader_id;
    recovered_prefix.prev_log_index = entry->index;
    recovered_prefix.prev_log_term = entry->term;
    recovered_prefix.leader_commit = entry->index;
    const auto recovered = append_to_follower("node2", address2, recovered_prefix);
    ASSERT_EQ(recovered.term, append_request.term);
    EXPECT_TRUE(recovered.success)
        << "restarted node2 did not recover the committed log prefix";
    EXPECT_EQ(recovered.match_index, entry->index);

    ASSERT_TRUE(follower2.crash());
    {
        themisdb::sharding::RaftLog journal((root.path / "node2.journal").string());
        const auto [term, voted_for] = journal.getHardState();
        EXPECT_EQ(term, append_request.term);
        EXPECT_EQ(voted_for, "node1");
    }
}

void checkRaftDb(
    LocalRaftDb& db, std::uint64_t expected_index, std::uint64_t expected_term,
    const std::optional<std::vector<std::uint8_t>>& expected_entity,
    const std::optional<std::string>& expected_email = std::nullopt) {
    const auto watermark = db.machine->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful()) << watermark.error;
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->database_generation, kDbGeneration);
    EXPECT_EQ(watermark.watermark->index, expected_index);
    EXPECT_EQ(watermark.watermark->term, expected_term);
    const auto value = db.storage->get(
        themis::KeySchema::makeRelationalKey("users", "alice"));
    ASSERT_EQ(value.has_value(), expected_entity.has_value());
    if (expected_entity) {
        EXPECT_EQ(*value, *expected_entity);
        const auto entity = themis::BaseEntity::deserialize("alice", *value);
        const auto json = nlohmann::json::parse(entity.toJson());
        ASSERT_TRUE(expected_email.has_value());
        EXPECT_EQ(json, (nlohmann::json{{"name", "Alice"}, {"email", *expected_email}}));
    }
    EXPECT_EQ(expected_entity.has_value(), expected_email.has_value());
    EXPECT_FALSE(db.storage->get(
        themis::KeySchema::makeRelationalKey("users", "bob")).has_value());
    for (const auto* email : {"first@example.test", "updated@example.test",
                              "recreated@example.test",
                              "committed@example.test"}) {
        const auto matches = db.index->scanKeysEqual("users", "email", email);
        ASSERT_TRUE(matches.first.ok) << matches.first.message;
        const std::vector<std::string> expected =
            expected_email && *expected_email == email
                ? std::vector<std::string>{"alice"} : std::vector<std::string>{};
        EXPECT_EQ(matches.second, expected) << email;
    }
}

void checkCommitted2pcVersion(
    LocalRaftDb& db,
    std::int64_t commit_timestamp_ns,
    const std::string& coordinator_id,
    const std::string& transaction_id,
    const std::string& expected_json) {
    auto transaction = db.storage->beginTransaction();
    ASSERT_TRUE(transaction);
    themis::MVCCStore mvcc_store(db.storage);
    const themis::MVCCStore::VersionIdentity identity{
        coordinator_id, transaction_id};
    const std::vector<std::uint8_t> expected(
        expected_json.begin(), expected_json.end());
    EXPECT_EQ(
        mvcc_store.getVersionInTxn(
            *transaction, themis::KeySchema::makeRelationalKey("users", "alice"),
            themis::HLCTimestamp::fromUnixNanoseconds(commit_timestamp_ns),
            identity),
        std::optional<std::vector<std::uint8_t>>(expected));
    transaction->rollback();
}

[[nodiscard]] ::testing::AssertionResult waitForDbWatermarks(
    const fs::path& root, RaftPeerProcess& follower2, RaftPeerProcess& follower3,
    const nlohmann::json& expected,
    std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::string observations;
    do {
        std::ostringstream details;
        bool converged = true;
        for (const auto& peer : {std::pair{"node2", &follower2},
                                 std::pair{"node3", &follower3}}) {
            if (const auto failure = peer.second->unexpectedExit()) {
                return ::testing::AssertionFailure() << peer.first << ' ' << *failure;
            }
            std::ifstream in(root / (std::string(peer.first) + ".db-watermark"));
            const auto observed = nlohmann::json::parse(in, nullptr, false);
            if (observed.is_discarded()) {
                details << peer.first << "=unavailable ";
                converged = false;
            } else {
                details << peer.first << '=' << observed.dump() << ' ';
                converged = converged && observed == expected;
            }
        }
        observations = details.str();
        if (converged) {
            return ::testing::AssertionSuccess();
        }
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return ::testing::AssertionFailure()
        << "timed out waiting for both live DB observations " << expected.dump()
        << "; last observed: " << observations;
}

// Test-only composition: production startup, durable DB ownership/generation,
// membership and coordinated crash-atomic DB/Raft/2PC recovery remain open.
TEST(RaftDbPeerGrpc, ThreeProcessDbApplyQuorumLossAndStartupReplay) {
    const FixtureDirectory root(fs::temp_directory_path());
    const std::vector<std::string> members{"node1", "node2", "node3"};
    const auto certificates = writeRaftCertificates(root.path, members);
    nlohmann::json genesis;
    for (const auto& member : members) {
        LocalRaftDb db(root.path / (member + ".db"), true);
        ASSERT_TRUE(db.index->createIndex("users", "email", true).ok);
        ASSERT_NO_FATAL_FAILURE(checkRaftDb(db, 0, 0, std::nullopt));
        genesis = raftDbObservation(db);
    }
    // Closed genesis backup deliberately produces a lagging DB for the
    // replay subtest; it is not a crash-atomic production restore protocol.
    fs::copy(root.path / "node2.db", root.path / "node2-genesis-backup",
             fs::copy_options::recursive);

    RaftPeerProcess follower2;
    RaftPeerProcess follower3;
    const auto address2 = follower2.start(root.path, "node2", members, {}, {}, true);
    const auto address3 = follower3.start(root.path, "node3", members, {}, {}, true);
    ASSERT_TRUE(waitForRaftPeer(address2, certificates, "node1", "node2"))
        << "node2 endpoint " << address2 << ": "
        << follower2.unexpectedExit().value_or("process running")
        << "; node3 endpoint " << address3 << ": "
        << follower3.unexpectedExit().value_or("process running");
    ASSERT_TRUE(waitForRaftPeer(address3, certificates, "node1", "node3"))
        << "node3 endpoint " << address3 << ": "
        << follower3.unexpectedExit().value_or("process running")
        << "; node2 endpoint " << address2 << ": "
        << follower2.unexpectedExit().value_or("process running");
    ASSERT_TRUE(waitForDbWatermarks(root.path, follower2, follower3, genesis, 5s));

    std::uint64_t committed_index = 0;
    std::uint64_t committed_term = 0;
    using BatchOperation =
        themisdb::sharding::RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    constexpr std::int64_t batch_commit_timestamp_ns =
        1'700'000'000'123'456'789LL;
    const std::string batch_entity_json =
        R"({"email":"committed@example.test","name":"Alice"})";
    const std::vector<std::string> commands{
        themisdb::sharding::RaftDbStateMachine::encodeEntityPutCommand(
            "users", "alice", R"({"name":"Alice","email":"first@example.test"})"),
        themisdb::sharding::RaftDbStateMachine::encodeEntityPutCommand(
            "users", "alice", R"({"name":"Alice","email":"updated@example.test"})"),
        themisdb::sharding::RaftDbStateMachine::encodeEntityDeleteCommand("users", "alice"),
        themisdb::sharding::RaftDbStateMachine::encodeEntityPutCommand(
            "users", "alice", R"({"name":"Alice","email":"recreated@example.test"})"),
        themisdb::sharding::RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-multiprocess",
            batch_commit_timestamp_ns,
            {{BatchOperation::Type::PUT, "users", "alice", batch_entity_json}})};
    const std::vector<std::optional<std::string>> emails{
        "first@example.test", "updated@example.test", std::nullopt,
        "recreated@example.test", "committed@example.test"};
    std::optional<std::vector<std::uint8_t>> committed_entity;
    {
        LocalRaftDb db(root.path / "node1.db", false);
        const std::map<std::string, std::string> addresses{
            {"node2", address2}, {"node3", address3}};
        auto config = raftManagerConfig(root.path, members, addresses);
        config.raft_db_state_machine_resolver =
            [machine = db.machine](const std::string& group) {
                return group == kRaftGroup ? machine : nullptr;
            };
        themisdb::sharding::RaftShardManager manager(config);
        ASSERT_TRUE(manager.initializeShard(kRaftGroup, members));
        ASSERT_TRUE(manager.startShard(kRaftGroup));
        const auto leader = manager.getRaftInstance(kRaftGroup);
        ASSERT_NE(leader, nullptr);
        const auto election_deadline = std::chrono::steady_clock::now() + 5s;
        while (!leader->isLeader() && std::chrono::steady_clock::now() < election_deadline) {
            std::this_thread::sleep_for(10ms);
        }
        ASSERT_TRUE(leader->isLeader());
        for (std::size_t i = 0; i < commands.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_TRUE(manager.proposeWrite(kRaftGroup, commands[i]).get());
            committed_index = leader->getRaftState().getLog().getCommitIndex();
            ASSERT_EQ(committed_index, i + 1);
            const auto entry = leader->getRaftState().getLog().getEntry(committed_index);
            ASSERT_TRUE(entry.has_value());
            if (i == 0) {
                committed_term = entry->term;
                ASSERT_GT(committed_term, 0u);
            }
            ASSERT_EQ(entry->term, committed_term);
            ASSERT_EQ(entry->command, commands[i]);
            committed_entity = db.storage->get(
                themis::KeySchema::makeRelationalKey("users", "alice"));
            ASSERT_EQ(committed_entity.has_value(), emails[i].has_value());
            ASSERT_NO_FATAL_FAILURE(
                checkRaftDb(db, committed_index, committed_term, committed_entity, emails[i]));
            if (i + 1 == commands.size()) {
                ASSERT_NO_FATAL_FAILURE(checkCommitted2pcVersion(
                    db, batch_commit_timestamp_ns, "coordinator-a",
                    "transaction-multiprocess", batch_entity_json));
            }

            // No test-issued commit RPC or next proposal: the normal heartbeat
            // must propagate this committed index and DB state to both peers.
            ASSERT_TRUE(waitForDbWatermarks(root.path, follower2, follower3,
                                            raftDbObservation(db), 8s));
            ASSERT_TRUE(leader->isLeader()) << "leader lost leadership during convergence";
            ASSERT_EQ(leader->getCurrentTerm(), committed_term);
        }
        ASSERT_TRUE(follower2.crash());
        ASSERT_TRUE(follower3.crash());
        ASSERT_TRUE(leader->isLeader());
        const auto uncommitted =
            themisdb::sharding::RaftDbStateMachine::encodeEntityPutCommand(
                "users", "bob", R"({"name":"Bob"})");
        // Rejection says nothing about whether a retained proposal could
        // commit later; only the prefix at this point is asserted.
        EXPECT_FALSE(manager.proposeWrite(kRaftGroup, uncommitted).get());
        EXPECT_EQ(leader->getRaftState().getLog().getCommitIndex(), committed_index);
        ASSERT_NO_FATAL_FAILURE(
            checkRaftDb(db, committed_index, committed_term, committed_entity, emails.back()));
    }

    // The processes are gone, so independently reopen their DBs and journals.
    for (const auto& node : {"node1", "node2", "node3"}) {
        LocalRaftDb db(root.path / (std::string(node) + ".db"), false);
        ASSERT_NO_FATAL_FAILURE(
            checkRaftDb(db, committed_index, committed_term, committed_entity, emails.back()));
        ASSERT_NO_FATAL_FAILURE(checkCommitted2pcVersion(
            db, batch_commit_timestamp_ns, "coordinator-a",
            "transaction-multiprocess", batch_entity_json));
        themisdb::sharding::RaftLog journal(
            (root.path / (std::string(node) + ".journal")).string());
        EXPECT_EQ(journal.getCommitIndex(), committed_index) << node;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto entry = journal.getEntry(i + 1);
            ASSERT_TRUE(entry.has_value()) << node << " index " << i + 1;
            EXPECT_EQ(entry->term, committed_term) << node;
            EXPECT_EQ(entry->command, commands[i]) << node;
        }
    }
    // Retain node2's committed journal but roll back only its closed DB to
    // genesis. Reopen and prove it is behind before starting the process.
    fs::remove_all(root.path / "node2.db");
    fs::copy(root.path / "node2-genesis-backup", root.path / "node2.db",
             fs::copy_options::recursive);
    {
        LocalRaftDb db(root.path / "node2.db", false);
        ASSERT_NO_FATAL_FAILURE(checkRaftDb(db, 0, 0, std::nullopt));
    }
    const auto restarted = follower2.start(root.path, "node2", members, {}, {}, true);
    // The receiver opens its server only after initializeShard has replayed.
    ASSERT_TRUE(waitForRaftPeer(restarted, certificates, "node1", "node2"));
    ASSERT_TRUE(follower2.crash());
    {
        LocalRaftDb db(root.path / "node2.db", false);
        ASSERT_NO_FATAL_FAILURE(
            checkRaftDb(db, committed_index, committed_term, committed_entity, emails.back()));
        ASSERT_NO_FATAL_FAILURE(checkCommitted2pcVersion(
            db, batch_commit_timestamp_ns, "coordinator-a",
            "transaction-multiprocess", batch_entity_json));
    }
}

TEST(RaftDbPeerGrpc, FollowerCrashBeforeDbApplyReplaysCommittedBatch) {
    const FixtureDirectory root(fs::temp_directory_path());
    const std::vector<std::string> members{"node1", "node2", "node3"};
    const auto certificates = writeRaftCertificates(root.path, members);
    for (const auto& member : members) {
        LocalRaftDb db(root.path / (member + ".db"), true);
        ASSERT_TRUE(db.index->createIndex("users", "email", true).ok);
        ASSERT_NO_FATAL_FAILURE(checkRaftDb(db, 0, 0, std::nullopt));
    }

    RaftPeerProcess follower2;
    RaftPeerProcess follower3;
    const auto address2 = follower2.start(
        root.path, "node2", members, {}, {}, true,
        RaftPeerProcess::ElectionMode::Normal, true);
    const auto address3 =
        follower3.start(root.path, "node3", members, {}, {}, true);
    ASSERT_TRUE(waitForRaftPeer(address2, certificates, "node1", "node2"));
    ASSERT_TRUE(waitForRaftPeer(address3, certificates, "node1", "node3"));

    constexpr std::int64_t commit_timestamp_ns = 1'700'000'000'234'567'890LL;
    const std::string coordinator_id = "coordinator-crash-window";
    const std::string transaction_id = "transaction-before-db-apply";
    const std::string entity_json =
        R"({"email":"crash-replay@example.test","name":"Alice"})";
    const auto command =
        themisdb::sharding::RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            coordinator_id, transaction_id, commit_timestamp_ns,
            {{themisdb::sharding::RaftDbStateMachine::TwoPhaseCommitBatchOperation::Type::PUT,
              "users", "alice", entity_json}});

    std::uint64_t committed_index = 0;
    std::uint64_t committed_term = 0;
    std::optional<std::vector<std::uint8_t>> committed_entity;
    {
        LocalRaftDb db(root.path / "node1.db", false);
        const std::map<std::string, std::string> addresses{
            {"node2", address2}, {"node3", address3}};
        auto config = raftManagerConfig(root.path, members, addresses);
        config.raft_db_state_machine_resolver =
            [machine = db.machine](const std::string& group) {
                return group == kRaftGroup ? machine : nullptr;
            };
        themisdb::sharding::RaftShardManager manager(config);
        ASSERT_TRUE(manager.initializeShard(kRaftGroup, members));
        ASSERT_TRUE(manager.startShard(kRaftGroup));
        const auto leader = manager.getRaftInstance(kRaftGroup);
        ASSERT_NE(leader, nullptr);
        const auto election_deadline = std::chrono::steady_clock::now() + 5s;
        while (!leader->isLeader() &&
               std::chrono::steady_clock::now() < election_deadline) {
            std::this_thread::sleep_for(10ms);
        }
        ASSERT_TRUE(leader->isLeader());

        ASSERT_TRUE(manager.proposeWrite(kRaftGroup, command).get());
        committed_index = leader->getRaftState().getLog().getCommitIndex();
        ASSERT_GT(committed_index, 0u);
        const auto entry = leader->getRaftState().getLog().getEntry(committed_index);
        ASSERT_TRUE(entry.has_value());
        committed_term = entry->term;
        ASSERT_GT(committed_term, 0u);
        committed_entity = db.storage->get(
            themis::KeySchema::makeRelationalKey("users", "alice"));
        ASSERT_TRUE(committed_entity.has_value());
        ASSERT_NO_FATAL_FAILURE(checkRaftDb(
            db, committed_index, committed_term, committed_entity,
            "crash-replay@example.test"));
        ASSERT_NO_FATAL_FAILURE(checkCommitted2pcVersion(
            db, commit_timestamp_ns, coordinator_id, transaction_id, entity_json));

        const auto gate_path = root.path / "node2.before-db-apply";
        ASSERT_TRUE(waitForFile(gate_path, 10s))
            << "follower did not expose the committed-before-apply gate; "
            << follower2.unexpectedExit().value_or("process running");
        std::ifstream gate(gate_path);
        std::uint64_t follower_commit_index = 0;
        std::uint64_t follower_commit_term = 0;
        std::uint64_t follower_db_index = 0;
        ASSERT_TRUE(static_cast<bool>(
            gate >> follower_commit_index >> follower_commit_term >> follower_db_index));
        EXPECT_EQ(follower_commit_index, committed_index);
        EXPECT_EQ(follower_commit_term, committed_term);
        EXPECT_EQ(follower_db_index, 0u);
        ASSERT_TRUE(follower2.crash())
            << "follower did not exit after SIGKILL inside committed apply";

        {
            themisdb::sharding::RaftLog follower_journal(
                (root.path / "node2.journal").string());
            EXPECT_EQ(follower_journal.getCommitIndex(), committed_index);
            const auto durable_entry = follower_journal.getEntry(committed_index);
            ASSERT_TRUE(durable_entry.has_value());
            EXPECT_EQ(durable_entry->term, committed_term);
            EXPECT_EQ(durable_entry->command, command);
        }

        {
            LocalRaftDb follower_db(root.path / "node2.db", false);
            ASSERT_NO_FATAL_FAILURE(
                checkRaftDb(follower_db, 0, 0, std::nullopt));
            auto transaction = follower_db.storage->beginTransaction();
            ASSERT_TRUE(transaction);
            themis::MVCCStore mvcc_store(follower_db.storage);
            EXPECT_FALSE(mvcc_store.getVersionInTxn(
                *transaction,
                themis::KeySchema::makeRelationalKey("users", "alice"),
                themis::HLCTimestamp::fromUnixNanoseconds(commit_timestamp_ns),
                {coordinator_id, transaction_id}).has_value());
            transaction->rollback();
            const auto receipt = follower_db.machine->getTwoPhaseCommitReceipt(
                coordinator_id, transaction_id);
            EXPECT_EQ(receipt.status,
                      themisdb::sharding::RaftDbStateMachine::Status::REJECTED);
            EXPECT_FALSE(receipt.receipt.has_value());
        }

        const auto restarted_address =
            follower2.start(root.path, "node2", members, {}, {}, true);
        ASSERT_TRUE(waitForRaftPeer(
            restarted_address, certificates, "node1", "node2"));
        ASSERT_TRUE(waitForDbWatermarks(
            root.path, follower2, follower3, raftDbObservation(db), 10s));
        ASSERT_TRUE(follower2.crash());
        ASSERT_TRUE(follower3.crash());
    }

    {
        LocalRaftDb recovered(root.path / "node2.db", false);
        ASSERT_NO_FATAL_FAILURE(checkRaftDb(
            recovered, committed_index, committed_term, committed_entity,
            "crash-replay@example.test"));
        const auto receipt = recovered.machine->getTwoPhaseCommitReceipt(
            coordinator_id, transaction_id);
        ASSERT_EQ(receipt.status,
                  themisdb::sharding::RaftDbStateMachine::Status::READY)
            << receipt.error;
        ASSERT_TRUE(receipt.receipt.has_value());
        EXPECT_EQ(receipt.receipt->first_index, committed_index);
        EXPECT_EQ(receipt.receipt->first_term, committed_term);
        ASSERT_NO_FATAL_FAILURE(checkCommitted2pcVersion(
            recovered, commit_timestamp_ns, coordinator_id, transaction_id,
            entity_json));
    }
}

TEST(RaftPeerGrpc, LeaderProcessCrashAndRestartPreservesJournalCommit) {
    const FixtureDirectory root;
    const std::vector<std::string> members{"node1", "node2", "node3"};
    const auto certificates = writeRaftCertificates(root.path, members);

    const auto leader_port = std::to_string(loopbackPort());
    const auto node2_port = std::to_string(loopbackPort());
    const auto node3_port = std::to_string(loopbackPort());
    const std::map<std::string, std::string> peer_addresses{
        {"node1", "localhost:" + leader_port},
        {"node2", "localhost:" + node2_port},
        {"node3", "localhost:" + node3_port}};

    RaftPeerProcess follower2;
    RaftPeerProcess follower3;
    follower2.start(root.path, "node2", members, peer_addresses, node2_port);
    follower3.start(root.path, "node3", members, peer_addresses, node3_port);
    const auto address2 = peer_addresses.at("node2");
    const auto address3 = peer_addresses.at("node3");
    ASSERT_TRUE(waitForRaftPeer(address2, certificates, "node1", "node2"));
    ASSERT_TRUE(waitForRaftPeer(address3, certificates, "node1", "node3"));

    RaftLeaderProcess leader;
    const auto ready = root.path / "node1.ready";
    std::error_code error;
    fs::remove(ready, error);
    auto leader_address = leader.start(root.path, leader_port, members, peer_addresses);
    const auto initial_leader_marker =
        waitForRaftReadyMarker(ready, 10s);
    ASSERT_TRUE(initial_leader_marker.has_value())
        << "separate leader process did not elect and commit";
    ASSERT_GE(initial_leader_marker->second, 1u);
    ASSERT_TRUE(waitForRaftPeer(leader_address, certificates, "node2", "node1"))
        << "leader mTLS server did not accept peers";

    ASSERT_TRUE(waitForRaftCommitIndex(
        {root.path / "node2.state", root.path / "node3.state"},
        initial_leader_marker->second, 5s))
        << "no follower applied the leader commit through normal heartbeats";

    ASSERT_TRUE(leader.crash()) << "leader process did not exit after SIGKILL";
    fs::remove(ready, error);
    const auto node2_ready = root.path / "node2.ready";
    const auto node3_ready = root.path / "node3.ready";
    fs::remove(node2_ready, error);
    fs::remove(node3_ready, error);

    const auto elected_marker =
        waitForAnyRaftReadyMarker({node2_ready, node3_ready}, 20s);
    ASSERT_TRUE(elected_marker.has_value())
        << "a follower did not elect after leader SIGKILL";
    EXPECT_GT(elected_marker->first, initial_leader_marker->first)
        << "new follower leader did not advance beyond the crashed leader term";
    EXPECT_GE(elected_marker->second, initial_leader_marker->second)
        << "new follower leader lost the committed log prefix";

    leader_address = leader.start(root.path, leader_port, members, peer_addresses, false);
    const auto restarted_leader_marker =
        waitForRaftReadyMarker(ready, 10s);
    ASSERT_TRUE(restarted_leader_marker.has_value())
        << "restarted node did not report its recovered durable Raft state";
    EXPECT_GE(restarted_leader_marker->first, initial_leader_marker->first)
        << "restarted node forgot its durable Raft term";
    EXPECT_GE(restarted_leader_marker->second, initial_leader_marker->second)
        << "restarted node forgot its durable committed log prefix";
    ASSERT_TRUE(waitForRaftPeer(leader_address, certificates, "node2", "node1"))
        << "leader mTLS server did not recover after restart";

    std::ifstream marker(ready);
    std::uint64_t term = 0;
    std::uint64_t commit_index = 0;
    ASSERT_TRUE(static_cast<bool>(marker >> term >> commit_index));
    EXPECT_EQ(term, restarted_leader_marker->first);
    EXPECT_EQ(commit_index, restarted_leader_marker->second);
    EXPECT_GE(commit_index, 1u);
}

[[nodiscard]] std::shared_ptr<const themis::sharding::StaticFederationConfig>
manifestRpcFederation() {
    constexpr char base_digest[] =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const std::vector<themis::sharding::BaseModelCatalogEntry> models{
        {"base", base_digest}};
    const auto catalog_digest =
        themis::sharding::StaticFederationConfig::computeCatalogDigest(models);
    const nlohmann::json config{
        {"schema_version", 2},
        {"cluster_id", "manifest-rpc-cluster"},
        {"authority_shard_id", "group-a"},
        {"shards", nlohmann::json::array({
            {{"shard_id", "group-a"},
             {"voters", nlohmann::json::array({"node2"})}},
        })},
        {"base_model_catalog", {
            {"digest", catalog_digest},
            {"models", {{{"model_id", "base"}, {"sha256", base_digest}}}},
        }},
        {"domains", nlohmann::json::array({{
            {"tenant_id", "tenant-a"},
            {"domain", "domain-a"},
            {"base_model_digest", base_digest},
            {"catalog_digest", catalog_digest},
            {"owner_shard", "group-a"},
            {"consumer_shards", nlohmann::json::array()},
        }})},
    };
    return std::make_shared<const themis::sharding::StaticFederationConfig>(
        themis::sharding::StaticFederationConfig::fromJson(config.dump()));
}

[[nodiscard]] std::shared_ptr<themis::sharding::StaticFederationConfig>
domainFollowerFederation(const bool consumer_allowed = true) {
    constexpr char base_digest[] =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const std::vector<themis::sharding::BaseModelCatalogEntry> models{
        {"base", base_digest}};
    const auto catalog_digest =
        themis::sharding::StaticFederationConfig::computeCatalogDigest(models);
    const auto consumers = consumer_allowed
        ? nlohmann::json::array({"group-b"})
        : nlohmann::json::array();
    const nlohmann::json config{
        {"schema_version", 2},
        {"cluster_id", "domain-follower-cluster"},
        {"authority_shard_id", "group-a"},
        {"shards", nlohmann::json::array({
            {{"shard_id", "group-a"},
             {"voters", nlohmann::json::array({"node2"})}},
            {{"shard_id", "group-b"},
             {"voters", nlohmann::json::array({"node1"})}},
        })},
        {"base_model_catalog", {
            {"digest", catalog_digest},
            {"models", {{{"model_id", "base"}, {"sha256", base_digest}}}},
        }},
        {"domains", nlohmann::json::array({{
            {"tenant_id", "tenant-a"},
            {"domain", "domain-a"},
            {"base_model_digest", base_digest},
            {"catalog_digest", catalog_digest},
            {"owner_shard", "group-a"},
            {"consumer_shards", consumers},
        }})},
    };
    return std::make_shared<themis::sharding::StaticFederationConfig>(
        themis::sharding::StaticFederationConfig::fromJson(config.dump()));
}

class ManifestStateResponseService final : public rpc::ShardService::Service {
public:
    enum class ResponseMode {
        InvalidShape,
        InvalidDigest,
        LargeValidProjection,
        ValidActiveProjection,
        PublishInvalidDigest,
        WaitForDeadline
    };

    explicit ManifestStateResponseService(ResponseMode mode) : mode_(mode) {}

    grpc::Status GetLoRAManifestState(
        grpc::ServerContext* context,
        const rpc::GetLoRAManifestStateRequest*,
        rpc::GetLoRAManifestStateResponse* response) override {
        if (mode_ == ResponseMode::WaitForDeadline) {
            while (!context->IsCancelled()) {
                std::this_thread::sleep_for(1ms);
            }
            return {grpc::StatusCode::CANCELLED, "client deadline expired"};
        }

        response->set_shard_id("group-a");
        response->set_cursor_index(0);
        response->set_cursor_term(0);
        std::string projection;
        if (mode_ == ResponseMode::InvalidShape) {
            projection = R"({"not_shard_id":"group-a"})";
        } else if (mode_ == ResponseMode::LargeValidProjection) {
            nlohmann::json state{
                {"schema", "themisdb.lora.manifest-projection.v1"},
                {"shard_id", "group-a"},
                {"bootstrap_config_sha256", std::string(64, 'a')},
                {"cursor", {{"index", 0}, {"term", 0}, {"command_sha256", ""}}},
                {"aliases", nlohmann::json::object()},
                {"dedup", nlohmann::json::object()},
                {"outcomes", nlohmann::json::array()},
                {"padding", std::string(5U * 1024U * 1024U, 'x')},
            };
            projection = state.dump();
        } else if (mode_ == ResponseMode::ValidActiveProjection) {
            const std::string base_digest(64, 'a');
            const nlohmann::json manifest{
                {"adapter_id", "adapter-a"},
                {"shard_id", "group-a"},
                {"tenant_id", "tenant-a"},
                {"domain", {{"name", "domain-a"}}},
                {"base_model", {
                    {"name", "base"},
                    {"gguf_sha256", base_digest},
                }},
                {"artifacts", nlohmann::json::array({
                    {{"role", "serving"},
                     {"format", "gguf"},
                     {"sha256", std::string(64, 'b')},
                     {"size", 4}},
                })},
            };
            const nlohmann::json state{
                {"schema", "themisdb.lora.manifest-projection.v1"},
                {"shard_id", "group-a"},
                {"bootstrap_config_sha256", std::string(64, 'a')},
                {"cursor", {{"index", 0}, {"term", 0}, {"command_sha256", ""}}},
                {"aliases", {{
                    "alias-a", {
                        {"tenant_id", "tenant-a"},
                        {"domain", {{"name", "domain-a"}}},
                        {"base_model", {{"gguf_sha256", base_digest}}},
                        {"active_version", 1},
                        {"versions", {{
                            "1", {
                                {"state", "ACTIVE"},
                                {"manifest", manifest},
                            },
                        }}},
                    },
                }}},
                {"dedup", nlohmann::json::object()},
                {"outcomes", nlohmann::json::array()},
            };
            projection = state.dump();
        } else {
            projection = R"({"cursor":{"index":0,"term":0},"shard_id":"group-a"})";
        }
        response->set_canonical_projection(projection);
        response->set_projection_sha256(
            mode_ == ResponseMode::InvalidDigest ? std::string(64, '0')
                                                  : sha256(projection));
        return grpc::Status::OK;
    }

    grpc::Status PublishLoRAManifest(
        grpc::ServerContext*,
        const rpc::PublishLoRAManifestRequest* request,
        rpc::PublishLoRAManifestResponse* response) override {
        response->set_shard_id(request->shard_id());
        response->set_request_id(request->request_id());
        response->set_applied(true);
        response->set_raft_index(7);
        response->set_raft_term(3);
        response->set_correlation_id(request->correlation_id());
        const std::string projection =
            R"({"cursor":{"index":7,"term":3},"shard_id":"group-a"})";
        response->set_canonical_projection(projection);
        response->set_projection_sha256(
            mode_ == ResponseMode::PublishInvalidDigest
                ? std::string(64, '0')
                : sha256(projection));
        return grpc::Status::OK;
    }

private:
    ResponseMode mode_;
};

[[nodiscard]] std::string readTestFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("could not read TLS fixture: " + path.string());
    }
    return {std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
}

[[nodiscard]] std::unique_ptr<grpc::Server> startManifestResponseServer(
    const fs::path& root, ManifestStateResponseService& service,
    const std::string& address) {
    grpc::SslServerCredentialsOptions tls;
    tls.pem_root_certs = readTestFile(root / "trusted-clients.pem");
    tls.pem_key_cert_pairs.push_back({
        readTestFile(root / "node2-key.pem"),
        readTestFile(root / "node2-cert.pem")});
    tls.client_certificate_request =
        GRPC_SSL_REQUEST_AND_REQUIRE_CLIENT_CERTIFICATE_AND_VERIFY;
    grpc::ServerBuilder builder;
    builder.SetMaxSendMessageSize(17 * 1024 * 1024);
    builder.AddListeningPort(address, grpc::SslServerCredentials(tls));
    builder.RegisterService(&service);
    auto server = builder.BuildAndStart();
    if (!server) {
        throw std::runtime_error("could not start manifest response fixture");
    }
    return server;
}

TEST(LoRAManifestStateGrpc, BlobRetentionFailurePreventsConsumerFollowProposal) {
    const FixtureDirectory root;
    writeRaftCertificates(root.path, {"node1", "node2"});

    ManifestStateResponseService service(
        ManifestStateResponseService::ResponseMode::ValidActiveProjection);
    const auto address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    auto server = startManifestResponseServer(root.path, service, address);
    ShardRPCClient owner_client(
        raftClientConfig(root.path, address, "node1", "node2"));

    auto manager = std::make_shared<themisdb::sharding::RaftShardManager>(
        themisdb::sharding::RaftShardManager::Config{});
    themis::llm::lora::DomainFollower::Config config;
    config.owner_shard_id = "group-a";
    config.consumer_shard_id = "group-b";
    config.consumer_node_id = "node1";
    config.tenant_id = "tenant-a";
    config.domain = "domain-a";
    config.base_model_sha256 = std::string(64, 'a');
    int retention_calls = 0;
    int activation_calls = 0;
    config.blob_retention_handler =
        [&retention_calls](const std::string&,
                           const nlohmann::json&,
                           const std::string&,
                           uint64_t,
                           ShardRPCClient&) {
            ++retention_calls;
            return false;
        };
    config.runtime_activation_handler =
        [&activation_calls](const std::string&,
                            const nlohmann::json&,
                            const std::string&,
                            uint64_t) {
            ++activation_calls;
            return true;
        };

    themis::llm::lora::DomainFollower follower(
        std::move(config), manager, domainFollowerFederation());
    const auto result = follower.reconcile(owner_client);

    EXPECT_FALSE(result.reconciled);
    EXPECT_EQ(result.error, "consumer blob-retention handler failed");
    EXPECT_EQ(result.owner_version, 1U);
    EXPECT_FALSE(result.request_id.empty());
    EXPECT_EQ(result.consumer_raft_index, 0U);
    EXPECT_EQ(retention_calls, 1);
    EXPECT_EQ(activation_calls, 0);

    server->Shutdown();
    server->Wait();
}

TEST(LoRAManifestStateGrpc, PinnedFederationMustAuthorizeConsumerDomain) {
    const FixtureDirectory root;
    writeRaftCertificates(root.path, {"node1", "node2"});
    auto manager = std::make_shared<themisdb::sharding::RaftShardManager>(
        themisdb::sharding::RaftShardManager::Config{});
    themis::llm::lora::DomainFollower::Config config;
    config.owner_shard_id = "group-a";
    config.consumer_shard_id = "group-b";
    config.consumer_node_id = "node1";
    config.tenant_id = "tenant-a";
    config.domain = "domain-a";
    config.base_model_sha256 = std::string(64, 'a');
    config.read_timeout_ms = 50;
    int retention_calls = 0;
    int activation_calls = 0;
    config.blob_retention_handler =
        [&retention_calls](const std::string&,
                           const nlohmann::json&,
                           const std::string&,
                           uint64_t,
                           ShardRPCClient&) {
            ++retention_calls;
            return true;
        };
    config.runtime_activation_handler =
        [&activation_calls](const std::string&,
                            const nlohmann::json&,
                            const std::string&,
                            uint64_t) {
            ++activation_calls;
            return true;
        };
    themis::llm::lora::DomainFollower follower(
        std::move(config), manager, domainFollowerFederation(false));
    ShardRPCClient owner_client(
        raftClientConfig(
            root.path, "127.0.0.1:1", "node1", "node2"));

    const auto result = follower.reconcile(owner_client);

    EXPECT_FALSE(result.reconciled);
    EXPECT_EQ(
        result.error,
        "consumer domain is not authorized by pinned federation");
    EXPECT_EQ(result.consumer_raft_index, 0U);
    EXPECT_EQ(retention_calls, 0);
    EXPECT_EQ(activation_calls, 0);
}

TEST(LoRAManifestStateGrpc, ReadsFreshProjectionAndRejectsUnauthorizedOrStaleRequests) {
    const FixtureDirectory root;
    const std::vector<std::string> members{"node1", "node2", "node3"};
    writeRaftCertificates(root.path, members);

    themis::RocksDBWrapper::Config storage_config;
    storage_config.db_path = (root.path / "manifest-db").string();
    storage_config.memtable_size_mb = 16;
    storage_config.block_cache_size_mb = 16;
    auto storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
    ASSERT_TRUE(storage->open());

    auto state_machine =
        std::make_shared<themis::llm::lora::AdapterManifestStateMachine>(
            themis::llm::lora::AdapterManifestStateMachine::Config{
                "group-a", storage, manifestRpcFederation()});
    const std::vector<std::string> raft_members{"node1", "node2"};
    auto manager_config =
        raftManagerConfig(root.path, raft_members, {}, "node2");
    manager_config.raft_peer_config_resolver = {};
    themisdb::sharding::RaftShardManager manager(manager_config);
    ASSERT_TRUE(manager.initializeShard("group-a", raft_members));
    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);

    ShardRPCServer::Config server_config;
    server_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    server_config.tls_cert_path = (root.path / "node2-cert.pem").string();
    server_config.tls_key_path = (root.path / "node2-key.pem").string();
    server_config.tls_ca_cert_path =
        (root.path / "trusted-clients.pem").string();
    for (const auto& member : members) {
        server_config.raft_identity_bindings.push_back(
            {"x509_subject_alternative_name", member + ".test", member});
    }
    server_config.raft_group_resolver =
        [raft](const std::string& group) {
            return group == "group-a" ? raft : nullptr;
        };
    server_config.lora_manifest_state_machine_resolver =
        [state_machine](const std::string& group) {
            return group == "group-a" ? state_machine : nullptr;
        };
    server_config.lora_manifest_read_identity_bindings = {
        {"x509_subject_alternative_name", "node1.test", "group-a",
         "trainer-a"},
    };
    ShardRPCServer server(server_config);
    ASSERT_TRUE(server.start());

    ShardRPCClient client(raftClientConfig(
        root.path, server_config.listen_address, "node1", "node2"));
    const auto state =
        client.getLoRAManifestState("node2", "group-a", 1000);
    EXPECT_EQ(state.shard_id, "group-a");
    EXPECT_EQ(state.cursor_index, 0U);
    EXPECT_EQ(state.cursor_term, 0U);
    EXPECT_EQ(state.projection_sha256, sha256(state.canonical_projection));
    const auto projection =
        nlohmann::json::parse(state.canonical_projection);
    EXPECT_EQ(projection.at("shard_id"), "group-a");
    EXPECT_EQ(projection.at("cursor").at("index"), 0U);

    EXPECT_THROW(
        client.getLoRAManifestState("node2", "wrong-group", 1000),
        std::runtime_error);
    ShardRPCClient unmapped_client(raftClientConfig(
        root.path, server_config.listen_address, "node3", "node2"));
    EXPECT_THROW(
        unmapped_client.getLoRAManifestState("node2", "group-a", 1000),
        std::runtime_error);

    auto missing_resolver_config = server_config;
    missing_resolver_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    missing_resolver_config.lora_manifest_state_machine_resolver = {};
    ShardRPCServer missing_resolver_server(missing_resolver_config);
    ASSERT_TRUE(missing_resolver_server.start());
    ShardRPCClient missing_resolver_client(raftClientConfig(
        root.path, missing_resolver_config.listen_address, "node1", "node2"));
    EXPECT_THROW(
        missing_resolver_client.getLoRAManifestState(
            "node2", "group-a", 1000),
        std::runtime_error);

    auto unresolved_state_config = server_config;
    unresolved_state_config.listen_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    unresolved_state_config.lora_manifest_state_machine_resolver =
        [](const std::string&)
            -> std::shared_ptr<
                themis::llm::lora::AdapterManifestStateMachine> {
            return {};
        };
    ShardRPCServer unresolved_state_server(unresolved_state_config);
    ASSERT_TRUE(unresolved_state_server.start());
    ShardRPCClient unresolved_state_client(raftClientConfig(
        root.path, unresolved_state_config.listen_address, "node1", "node2"));
    EXPECT_THROW(
        unresolved_state_client.getLoRAManifestState(
            "node2", "group-a", 1000),
        std::runtime_error);

    themisdb::sharding::AppendEntriesRequest unapplied_entry;
    unapplied_entry.term = 1;
    unapplied_entry.leader_id = "node1";
    unapplied_entry.entries.emplace_back(1, 1, "unapplied");
    unapplied_entry.leader_commit = 1;
    ASSERT_TRUE(
        raft->getRaftState().handleAppendEntries(unapplied_entry).success);
    EXPECT_THROW(
        client.getLoRAManifestState("node2", "group-a", 1000),
        std::runtime_error);

    unresolved_state_server.stop();
    missing_resolver_server.stop();
    server.stop();
    manager.removeShard("group-a");
    state_machine.reset();
    storage->close();
}

TEST(LoRAManifestStateGrpc, ClientRejectsInvalidDigestShapeAndDeadlineFailure) {
    const FixtureDirectory root;
    writeRaftCertificates(root.path, {"node1", "node2"});
    const auto make_client_config = [&](const std::string& endpoint) {
        return raftClientConfig(root.path, endpoint, "node1", "node2");
    };

    for (const auto mode : {
             ManifestStateResponseService::ResponseMode::InvalidShape,
             ManifestStateResponseService::ResponseMode::InvalidDigest}) {
        ManifestStateResponseService service(mode);
        const auto address =
            "127.0.0.1:" + std::to_string(loopbackPort());
        auto raw_server =
            startManifestResponseServer(root.path, service, address);
        ShardRPCClient client(make_client_config(address));
        EXPECT_THROW(
            client.getLoRAManifestState("node2", "group-a", 1000),
            std::runtime_error);
        raw_server->Shutdown();
    }

    ManifestStateResponseService large_service(
        ManifestStateResponseService::ResponseMode::LargeValidProjection);
    const auto large_address =
        "127.0.0.1:" + std::to_string(loopbackPort());
    auto large_server =
        startManifestResponseServer(root.path, large_service, large_address);
    ShardRPCClient large_client(make_client_config(large_address));
    const auto large_state =
        large_client.getLoRAManifestState("node2", "group-a", 1000);
    EXPECT_GT(large_state.canonical_projection.size(), 4U * 1024U * 1024U);
    large_server->Shutdown();

    ManifestStateResponseService slow_service(
        ManifestStateResponseService::ResponseMode::WaitForDeadline);
    const auto address = "127.0.0.1:" + std::to_string(loopbackPort());
    auto raw_server =
        startManifestResponseServer(root.path, slow_service, address);
    ShardRPCClient timeout_client(make_client_config(address));
    EXPECT_THROW(
        timeout_client.getLoRAManifestState("node2", "group-a", 1),
        std::runtime_error);
    raw_server->Shutdown();
}

TEST(LoRAManifestPublishGrpc, ClientPublishesCanonicalPayloadAndRejectsInvalidProjectionDigest) {
    const FixtureDirectory root;
    writeRaftCertificates(root.path, {"node1", "node2"});
    const auto make_client_config = [&](const std::string& endpoint) {
        return raftClientConfig(root.path, endpoint, "node1", "node2");
    };
    nlohmann::json payload{
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "publish"},
        {"request_id", "123e4567-e89b-42d3-a456-426614174000"},
        {"tenant_id", "tenant-a"},
        {"shard_id", "group-a"},
        {"proposer_node_id", "node1"},
        {"base_model",
         {{"gguf_sha256", std::string(64, 'a')}}}};

    for (const auto mode :
         {ManifestStateResponseService::ResponseMode::PublishInvalidDigest,
          ManifestStateResponseService::ResponseMode::InvalidDigest}) {
        ManifestStateResponseService service(mode);
        const auto address =
            "127.0.0.1:" + std::to_string(loopbackPort());
        auto raw_server =
            startManifestResponseServer(root.path, service, address);
        ShardRPCClient client(make_client_config(address));
        if (mode ==
            ManifestStateResponseService::ResponseMode::PublishInvalidDigest) {
            EXPECT_THROW(
                (void)client.publishLoRAManifest(
                    "node2", "group-a", payload, 1000),
                std::runtime_error);
        } else {
            const auto result =
                client.publishLoRAManifest(
                    "node2", "group-a", payload, 1000);
            EXPECT_TRUE(result.applied);
            EXPECT_EQ(result.raft_index, 7U);
            EXPECT_EQ(result.raft_term, 3U);
        }
        raw_server->Shutdown();
    }
}

} // namespace

#else

TEST(ShardTransferGrpc, ResumesAfterReceiverCrashAndRejectsInvalidTransfers) {
    GTEST_SKIP() << "Receiver self-exec and parent-death cleanup require Linux";
}

#endif

int main(int argc, char** argv) {
#if defined(__linux__)
    if (argc == 6 && std::string_view(argv[1]) == kReceiverMode) {
        try {
            return runReceiver(argv[2], argv[3], argv[4],
                               static_cast<pid_t>(std::stol(argv[5])));
        } catch (const std::exception& e) {
            std::cerr << "shard transfer receiver: " << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    if (argc == 8 && (std::string_view(argv[1]) == kRaftReceiverMode ||
                      std::string_view(argv[1]) == kRaftManualRestartReceiverMode ||
                      std::string_view(argv[1]) == kRaftDbReceiverMode ||
                      std::string_view(argv[1]) == kRaftDbCrashReceiverMode)) {
        try {
            std::vector<std::string> members;
            std::string member_list(argv[5]);
            std::size_t start = 0;
            while (start < member_list.size()) {
                const auto separator = member_list.find(',', start);
                members.push_back(member_list.substr(
                    start, separator == std::string::npos
                               ? std::string::npos
                               : separator - start));
                if (separator == std::string::npos) {
                    break;
                }
                start = separator + 1;
            }
            if (members.empty() ||
                std::find(members.begin(), members.end(), std::string{}) != members.end()) {
                throw std::invalid_argument("Raft peer membership must not be empty");
            }
            const auto parent = static_cast<pid_t>(std::stol(argv[7]));
            if (std::string_view(argv[1]) == kRaftDbReceiverMode ||
                std::string_view(argv[1]) == kRaftDbCrashReceiverMode) {
                return runRaftDbReceiver(
                    argv[2], argv[3], argv[4], members, parent,
                    std::string_view(argv[1]) == kRaftDbCrashReceiverMode);
            }
            return runRaftReceiver(
                argv[2], argv[3], argv[4], members, argv[6], parent,
                std::string_view(argv[1]) == kRaftManualRestartReceiverMode);
        } catch (const std::exception& e) {
            std::cerr << "Raft peer receiver: " << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    if (argc == 8 && std::string_view(argv[1]) == kRaftLeaderMode) {
        try {
            std::vector<std::string> members;
            std::string member_list(argv[4]);
            std::size_t start = 0;
            while (start < member_list.size()) {
                const auto separator = member_list.find(',', start);
                members.push_back(member_list.substr(
                    start, separator == std::string::npos
                               ? std::string::npos
                               : separator - start));
                if (separator == std::string::npos) {
                    break;
                }
                start = separator + 1;
            }
            if (members.empty() ||
                std::find(members.begin(), members.end(), std::string{}) != members.end()) {
                throw std::invalid_argument("Raft leader membership must not be empty");
            }
            const std::string_view startup_mode(argv[7]);
            if (startup_mode != "commit" && startup_mode != "recover") {
                throw std::invalid_argument("Raft leader startup mode must be commit or recover");
            }
            return runRaftLeader(argv[2], argv[3], members, argv[5],
                                 static_cast<pid_t>(std::stol(argv[6])),
                                 startup_mode == "commit");
        } catch (const std::exception& e) {
            std::cerr << "Raft leader process: " << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
#endif
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
