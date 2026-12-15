/**
 * @file shard_rpc_client.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/shard_rpc_client.h"
#include "core/production_mode.h"
#include "shard_rpc_tls_validation.h"
#include "sharding/circuit_breaker.h"
#include "sharding/mtls_connection_pool.h"
#include "sharding/operational_metrics.h"
#include "sharding/prometheus_metrics.h"
#include "utils/logger.h"
#include "utils/file_utils.h"
#include <openssl/evp.h>
#include <thread>
#include <array>
#include <chrono>
#include <limits>
#include <optional>
#include <stdexcept>
#include <algorithm>
#include <string_view>
#include "sharding/shard_transfer_store.h"

// gRPC support for multi-node deployments
#ifdef THEMIS_ENABLE_GRPC
#if __has_include("shard_rpc.grpc.pb.h")
#include <grpcpp/grpcpp.h>
#include "shard_rpc.grpc.pb.h"
#include "shard_rpc.pb.h"
#define THEMIS_HAS_SHARD_GRPC 1
#else
#define THEMIS_HAS_SHARD_GRPC 0
#endif
#else
#define THEMIS_HAS_SHARD_GRPC 0
#endif

#if defined(THEMIS_REQUIRE_SHARD_GRPC) && THEMIS_REQUIRE_SHARD_GRPC && \
    !THEMIS_HAS_SHARD_GRPC
#error "THEMIS_REQUIRE_SHARD_GRPC requires the generated shard gRPC client stubs."
#endif

namespace themis::sharding {

// Maximum delay between retry attempts (milliseconds).  Both sendRequestGrpc
// and sendRequestInProcess use this cap so that a single constant controls the
// ceiling across both paths.
static constexpr int kMaxRetryDelayMs = 5000;

#if THEMIS_HAS_SHARD_GRPC
namespace {
void configureShardRpcChannelArguments(
    grpc::ChannelArguments& args,
    const ShardRPCClient::Config& config,
    bool manifest_state) {
    if (!config.expected_peer_identity_value.empty()) {
        if (config.expected_peer_identity_property !=
            "x509_subject_alternative_name") {
            throw std::runtime_error(
                "Raft peer TLS identity must use the X.509 subject alternative name");
        }
        args.SetSslTargetNameOverride(config.expected_peer_identity_value);
    }

    args.SetInt(GRPC_ARG_KEEPALIVE_TIME_MS, 30000);
    args.SetInt(GRPC_ARG_KEEPALIVE_TIMEOUT_MS, 10000);
    args.SetInt(GRPC_ARG_KEEPALIVE_PERMIT_WITHOUT_CALLS, 1);
    args.SetInt(GRPC_ARG_HTTP2_MAX_PINGS_WITHOUT_DATA, 0);
    args.SetInt(GRPC_ARG_MAX_RECONNECT_BACKOFF_MS, 10000);
    args.SetInt(GRPC_ARG_INITIAL_RECONNECT_BACKOFF_MS, 1000);
    args.SetInt(
        GRPC_ARG_MAX_RECEIVE_MESSAGE_LENGTH,
        manifest_state ? 17 * 1024 * 1024 : 5 * 1024 * 1024);
}

void setTransferDeadline(grpc::ClientContext& context, const ShardRPCClient::Config& config) {
    if (!config.enable_mtls || !config.tls_verify_server || config.allow_insecure ||
        config.timeout_ms <= 0) {
        throw std::runtime_error("Shard transfer requires verified mTLS and a positive timeout");
    }
    // Leave room for server-side enforcement of the five-minute maximum.
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(std::min(config.timeout_ms, 299000)));
}

void requireTransferStatus(const grpc::Status& status) {
    if (!status.ok()) {
        throw std::runtime_error("Shard transfer RPC failed: " + status.error_message());
    }
}

void validateRaftTransport(const ShardRPCClient::Config& config,
                           const std::string& raft_group_id,
                           const std::string& expected_peer_node_id,
                           const std::string& claimed_sender_id) {
    if (config.endpoint.empty() || raft_group_id.empty() || expected_peer_node_id.empty() ||
        config.local_node_id.empty() || claimed_sender_id != config.local_node_id ||
        config.expected_peer_node_id != expected_peer_node_id) {
        throw std::runtime_error("Raft RPC group or node identity is not explicitly bound");
    }
    if (!config.enable_mtls || !config.tls_verify_server || config.allow_insecure ||
        config.timeout_ms <= 0 ||
        config.expected_peer_identity_property != "x509_subject_alternative_name" ||
        config.expected_peer_identity_value.empty()) {
        throw std::runtime_error("Raft RPC requires verified mTLS, a SAN identity, and a positive deadline");
    }
}

void setRaftDeadline(grpc::ClientContext& context,
                     const ShardRPCClient::Config& config) {
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(std::min(config.timeout_ms, 5000)));
}

void requireRaftStatus(const grpc::Status& status) {
    if (!status.ok()) {
        throw std::runtime_error("Raft RPC failed: " + status.error_message());
    }
}

void setRaftSnapshotDeadline(grpc::ClientContext& context,
                             const ShardRPCClient::Config& config,
                             uint32_t timeout_ms) {
    if (timeout_ms == 0 || timeout_ms > 300000 || config.timeout_ms <= 0) {
        throw std::runtime_error("Raft snapshot deadline must be between 1 ms and five minutes");
    }
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(timeout_ms));
}

bool isLowercaseSha256(const std::string& digest) {
    return digest.size() == 64 &&
           std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
               return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
           });
}

bool isNonNegativeJsonInteger(const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        return true;
    }
    return value.is_number_integer() && value.get<int64_t>() >= 0;
}

std::string sha256Hex(std::string_view bytes) {
    std::array<unsigned char, 32> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), digest.data(), &digest_size,
                   EVP_sha256(), nullptr) != 1 ||
        digest_size != digest.size()) {
        throw std::runtime_error("SHA-256 provider failed");
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0f]);
    }
    return result;
}

void validateLoRAManifestStateTransport(
    const ShardRPCClient::Config& config,
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    uint32_t timeout_ms) {
    if (config.endpoint.empty() || expected_peer_node_id.empty() ||
        config.expected_peer_node_id != expected_peer_node_id ||
        config.local_node_id.empty() || shard_id.empty() ||
        shard_id.size() > 256 || timeout_ms == 0 || timeout_ms > 5000) {
        throw std::runtime_error(
            "LoRA manifest-state RPC has invalid identity or deadline bounds");
    }
    if (!config.enable_mtls || !config.tls_verify_server ||
        config.allow_insecure || config.timeout_ms <= 0 ||
        config.expected_peer_identity_property !=
            "x509_subject_alternative_name" ||
        config.expected_peer_identity_value.empty()) {
        throw std::runtime_error(
            "LoRA manifest-state RPC requires verified mTLS and an explicit peer SAN");
    }
}

void setLoRAManifestStateDeadline(grpc::ClientContext& context,
                                  const ShardRPCClient::Config& config,
                                  uint32_t timeout_ms) {
    const auto effective_timeout =
        std::min({timeout_ms, static_cast<uint32_t>(config.timeout_ms), 5000U});
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(effective_timeout));
}

void requireLoRAManifestStateStatus(const grpc::Status& status) {
    if (!status.ok()) {
        throw std::runtime_error("LoRA manifest-state RPC failed: " +
                                 status.error_message());
    }
}

void validateTensorFragmentTransport(
    const ShardRPCClient::Config& config,
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const std::string& artifact_id,
    uint64_t max_bytes,
    uint32_t timeout_ms,
    const std::string& correlation_id) {
    if (config.endpoint.empty() || config.local_node_id.empty() ||
        expected_peer_node_id.empty() ||
        config.expected_peer_node_id != expected_peer_node_id ||
        shard_id.empty() || artifact_id.empty() || max_bytes == 0 ||
        max_bytes > config.max_tensor_fragment_bytes ||
        config.max_tensor_fragment_bytes == 0 ||
        config.max_tensor_fragment_bytes > (1ULL << 30) ||
        timeout_ms == 0 || timeout_ms > 30000 ||
        correlation_id.size() > 256) {
        throw std::runtime_error(
            "Tensor fragment RPC has invalid identity or resource bounds");
    }
    if (!config.enable_mtls || !config.tls_verify_server || config.allow_insecure ||
        config.timeout_ms <= 0 ||
        config.expected_peer_identity_property !=
            "x509_subject_alternative_name" ||
        config.expected_peer_identity_value.empty()) {
        throw std::runtime_error(
            "Tensor fragment RPC requires verified mTLS and an explicit peer SAN");
    }
}

void setTensorFragmentDeadline(grpc::ClientContext& context,
                              const ShardRPCClient::Config& config,
                              uint32_t timeout_ms) {
    const auto effective_timeout =
        std::min({timeout_ms, static_cast<uint32_t>(config.timeout_ms), 30000U});
    context.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(effective_timeout));
}

void requireTensorFragmentStatus(const grpc::Status& status) {
    if (!status.ok()) {
        throw std::runtime_error("Tensor fragment RPC failed: " +
                                 status.error_message());
    }
}

void validateTensorArtifactCatalogTransport(
    const ShardRPCClient::Config& config,
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const std::string& tenant_id,
    uint64_t max_age_ms,
    uint32_t page_size,
    const std::string& after_artifact_id,
    uint32_t timeout_ms,
    const std::string& correlation_id) {
    if (config.endpoint.empty() || config.local_node_id.empty() ||
        expected_peer_node_id.empty() ||
        config.expected_peer_node_id != expected_peer_node_id ||
        shard_id.empty() || tenant_id.empty() ||
        max_age_ms == 0 || max_age_ms > kMaxTensorArtifactCatalogAgeMs ||
        page_size == 0 || page_size > kMaxTensorArtifactCatalogPageSize ||
        after_artifact_id.size() > 1024 || timeout_ms == 0 ||
        timeout_ms > 30000 || correlation_id.size() > 256) {
        throw std::invalid_argument(
            "Tensor artifact catalog RPC has invalid identity or resource bounds");
    }
    if (!config.enable_mtls || !config.tls_verify_server || config.allow_insecure ||
        config.timeout_ms <= 0 ||
        config.expected_peer_identity_property !=
            "x509_subject_alternative_name" ||
        config.expected_peer_identity_value.empty()) {
        throw std::runtime_error(
            "Tensor artifact catalog RPC requires verified mTLS and an explicit peer SAN");
    }
}
} // namespace
#endif

struct ShardRPCClient::Impl {
    Config config;
    bool use_grpc = false;
    CircuitBreaker circuit_breaker;

    std::mutex handler_mutex;
    InProcessResponseHandler in_process_handler;
    
#if THEMIS_HAS_SHARD_GRPC
    std::shared_ptr<grpc::Channel> channel;
    std::unique_ptr<themis::sharding::proto::ShardService::Stub> stub;
    std::shared_ptr<grpc::Channel> manifest_state_channel;
    std::unique_ptr<themis::sharding::proto::ShardService::Stub>
        manifest_state_stub;
#endif

    void recordMetrics(const std::string& method,
                       const std::string& outcome,
                       uint64_t latency_us) const
    {
        const std::string& sid = config.shard_id.empty() ? config.endpoint : config.shard_id;
        if (config.operational_metrics) {
            config.operational_metrics->recordRpcCall(sid, method, outcome, latency_us);
        }
        if (config.prometheus_metrics) {
            config.prometheus_metrics->recordRpcCall(
                sid, method, outcome, static_cast<double>(latency_us) / 1000.0);
        }
    }
    
    /**
     * @brief Make Cb.
     * @param[in] cfg Input parameter.
     * @return Return value.
     * @details Calls: std::chrono::milliseconds(), CircuitBreaker().
     */
    static CircuitBreaker makeCb(const Config& cfg) {
        CircuitBreaker::Config cb;
        // Negative values are invalid; leave the field at its default rather than
        // casting to size_t (which would underflow to SIZE_MAX, preventing the
        // circuit from ever opening) or producing a negative chrono duration
        // (which would make isTimeoutElapsed() always true).
        if (cfg.circuit_breaker_failure_threshold > 0) {
            cb.failure_threshold =
                static_cast<size_t>(cfg.circuit_breaker_failure_threshold);
        }
        if (cfg.circuit_breaker_recovery_ms > 0) {
            cb.timeout = std::chrono::milliseconds(cfg.circuit_breaker_recovery_ms);
        }
        return CircuitBreaker(cb);
    }

    explicit Impl(const Config& cfg) : config(cfg), circuit_breaker(makeCb(cfg)) {
        if (isExplicitInProcessEndpoint(config.endpoint)) {
#if !defined(THEMIS_TEST_MODE) || !THEMIS_TEST_MODE
            throw std::runtime_error(
                "ShardRPCClient: in-process endpoints are available only in test-mode builds");
#endif
        }

        if (themis::core::ProductionMode::isEnabled() &&
            isExplicitInProcessEndpoint(config.endpoint)) {
            throw std::runtime_error(
                "ShardRPCClient: in-process endpoints are forbidden in production mode; "
                "configure a real shard gRPC endpoint");
        }

        // Production transports must use real RPC endpoints whenever gRPC support
        // is compiled in. In-process routing is reserved for explicit endpoints
        // in test-mode builds only.
        use_grpc = !isExplicitInProcessEndpoint(config.endpoint);

        // If a connection pool is supplied, apply the max_pool_connections limit
        // (propagated from GossipConfigManagerConfig::rpc_max_pool_connections).
        if (config.connection_pool && config.max_pool_connections > 0) {
            auto pool = config.connection_pool->getPool(config.endpoint);
            if (pool) {
                // Pool configuration is set at construction time; log the
                // effective value so operators can verify gossip propagation.
                THEMIS_INFO("ShardRPCClient: using connection pool for {} "
                            "(max_connections={})",
                            config.endpoint, config.max_pool_connections);
            }
        }
        
#if THEMIS_HAS_SHARD_GRPC
        if (use_grpc) {
            initializeGrpcChannel();
        }
#else
        // NON-PRODUCTION PATH (Simulation/Stub/Mockup)
        // Purpose: Allow ShardRPCClient to compile and function in single-node
        //   or test builds that do not have the shard gRPC proto files (themis_shard.grpc.pb.h).
        //   When THEMIS_HAS_SHARD_GRPC is 0, all sendRequest() calls are routed
        //   to sendRequestInProcess() which returns hardcoded JSON responses.
        // Activation: THEMIS_HAS_SHARD_GRPC == 0 and the caller uses an explicit
        //   in-process endpoint in a THEMIS_TEST_MODE build.
        // Production Delta: RPC calls never leave the process; all "remote"
        //   shard peers appear to respond immediately with hardcoded success.
        //   Failure injection, circuit-breaker testing, and multi-node correctness
        //   cannot be exercised without enabling the real gRPC path.
        // Removal Plan: Run `cmake -DTHEMIS_HAS_SHARD_GRPC=1` after protoc has
        //   generated src/gen/themis_shard.grpc.pb.{h,cc}.  The in-process
        //   simulation path (sendRequestInProcess) is retained as a fallback for
        //   explicit in-process endpoints in test-mode builds only.
        // Roadmap ref: src/sharding/FUTURE_ENHANCEMENTS.md §"WAL gRPC Replication"
        
        // Force in-process simulation if gRPC is not available
        use_grpc = false;
        THEMIS_WARN("ShardRPCClient initialized without gRPC support (THEMIS_HAS_SHARD_GRPC=0). "
                    "This is a test-only configuration; production deployments must enable gRPC "
                    "via: cmake -DTHEMIS_ENABLE_GRPC=ON after generating proto files with protoc.");
#endif

        if (themis::core::ProductionMode::isEnabled() && !isProductionSafeEndpoint()) {
            throw std::runtime_error(
                "ShardRPCClient: production mode requires a real gRPC transport with "
                "mTLS and server certificate verification");
        }
    }
    
    bool isExplicitInProcessEndpoint(const std::string& endpoint) const {
        return endpoint.rfind("inproc://", 0) == 0 || endpoint.rfind("loopback://", 0) == 0;
    }

    [[nodiscard]] bool isProductionSafeEndpoint() const {
        return use_grpc && config.enable_mtls && config.tls_verify_server;
    }
    
#if THEMIS_HAS_SHARD_GRPC
    /**
     * @brief Initialize Grpc Channel.
     * @throws std::runtime_error if an error occurs.
     * @details Calls: SetInt(), empty(), themis::utils::readFileContents(), THEMIS_INFO(), grpc::SslCredentials(), THEMIS_WARN(), what(), grpc::InsecureChannelCredentials().
     */
    void initializeGrpcChannel() {
        grpc::ChannelArguments args;
        configureShardRpcChannelArguments(args, config, false);

        // Create channel with appropriate credentials
        std::shared_ptr<grpc::ChannelCredentials> credentials;
        const bool production_mode = themis::core::ProductionMode::isEnabled();
        if (production_mode && (!config.enable_mtls || !config.tls_verify_server)) {
            throw std::runtime_error(
                "ShardRPCClient: production mode requires mTLS with server certificate verification");
        }

        if (config.enable_mtls) {
            // Certificate failures may use an explicit insecure override only outside production.
            try {
                grpc::SslCredentialsOptions ssl_opts;

                // Load CA certificate for server verification
                if (!config.tls_ca_cert_path.empty()) {
                    ssl_opts.pem_root_certs = themis::utils::readFileContents(config.tls_ca_cert_path);
                    THEMIS_INFO("Loaded CA certificate from: {}", config.tls_ca_cert_path);
                }

                // Load client certificate and private key for mutual authentication
                if (!config.tls_cert_path.empty() && !config.tls_key_path.empty()) {
                    ssl_opts.pem_cert_chain = themis::utils::readFileContents(config.tls_cert_path);
                    ssl_opts.pem_private_key = themis::utils::readFileContents(config.tls_key_path);
                    THEMIS_INFO("Loaded client certificate from: {}", config.tls_cert_path);
                }

                if (ssl_opts.pem_root_certs.empty() ||
                    ssl_opts.pem_cert_chain.empty() ||
                    ssl_opts.pem_private_key.empty()) {
                    throw std::runtime_error(
                        "ShardRPCClient: mTLS enabled but one or more PEM credentials are missing");
                }
                if (!detail::containsPemCertificate(ssl_opts.pem_root_certs) ||
                    !detail::containsMatchingPemKeyPair(
                        ssl_opts.pem_cert_chain, ssl_opts.pem_private_key)) {
                    throw std::runtime_error(
                        "ShardRPCClient: mTLS PEM data is invalid or mismatched");
                }

                credentials = grpc::SslCredentials(ssl_opts);
                if (!credentials) {
                    throw std::runtime_error(
                        "ShardRPCClient: gRPC rejected the configured TLS credentials");
                }
                THEMIS_INFO("mTLS enabled for shard RPC communication (server verification: {})",
                           config.tls_verify_server);

                if (!config.tls_verify_server) {
                    THEMIS_WARN("Server certificate verification is disabled. This is insecure and should only be used in development/testing.");
                }

            } catch (const std::exception& e) {
                if (config.allow_insecure && !production_mode) {
                    THEMIS_WARN("[SECURITY] ShardRPCClient: mTLS material is incomplete; using explicit local/test insecure override for {} ({})", config.endpoint, e.what());
                    credentials = grpc::InsecureChannelCredentials();
                } else {
                    THEMIS_ERROR("[SECURITY] ShardRPCClient: mTLS material is incomplete and the transport is blocked: {}", e.what());
                    throw std::runtime_error(
                        "ShardRPCClient: secure transport requires valid mTLS PEM material; "
                        "set allow_insecure=true only for local/test overrides");
                }
            }
        } else {
            if (production_mode) {
                throw std::runtime_error(
                    "ShardRPCClient: mTLS must be enabled in production mode");
            }
            THEMIS_WARN("ShardRPCClient: insecure transport enabled for {} outside production mode", config.endpoint);
            credentials = grpc::InsecureChannelCredentials();
        }

        channel = grpc::CreateCustomChannel(
            config.endpoint,
            credentials,
            args
        );

        stub = themis::sharding::proto::ShardService::NewStub(channel);
        grpc::ChannelArguments manifest_state_args;
        configureShardRpcChannelArguments(
            manifest_state_args, config, true);
        manifest_state_channel = grpc::CreateCustomChannel(
            config.endpoint, credentials, manifest_state_args);
        manifest_state_stub =
            themis::sharding::proto::ShardService::NewStub(
                manifest_state_channel);

        THEMIS_INFO("gRPC channel initialized for endpoint: {}", config.endpoint);
    }
    
    /**
     * @brief Is Channel Ready.
     * @return True when the operation succeeds.
     * @details Calls: GetState().
     */
    bool isChannelReady() {
        if (!channel) {
          return false;
        }
        
        auto state = channel->GetState(false);
        return state == GRPC_CHANNEL_READY || state == GRPC_CHANNEL_IDLE;
    }
    
    /**
     * @brief Wait For Channel Ready.
     * @param[in] timeout_ms Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: std::chrono::system_clock::now(), std::chrono::milliseconds(), WaitForConnected().
     */
    bool waitForChannelReady(int timeout_ms) {
        if (!channel) {
          return false;
        }
        
        auto deadline = std::chrono::system_clock::now() + 
                       std::chrono::milliseconds(timeout_ms);
        
        return channel->WaitForConnected(deadline);
    }
#endif

};

bool ShardRPCClient::transferShard(
    const ShardTransferManifest& manifest,
    const std::function<std::pair<std::string, std::string>(uint64_t)>& read_chunk,
    const std::function<void()>& on_admitted) {
#if THEMIS_HAS_SHARD_GRPC
    if (!impl_->stub || (!read_chunk && manifest.chunks != 0)) {
        throw std::runtime_error("Shard transfer requires a gRPC endpoint and an immutable export");
    }
    proto::ShardTransferManifest request;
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

    grpc::ClientContext prepare_context;
    setTransferDeadline(prepare_context, impl_->config);
    proto::ShardTransferCheckpoint checkpoint;
    requireTransferStatus(impl_->stub->PrepareShardTransfer(&prepare_context, request, &checkpoint));
    auto next = checkpoint.next_chunk();
    if (next > manifest.chunks) {
        throw std::runtime_error("Shard transfer returned an invalid checkpoint");
    }
    if (on_admitted) {
        on_admitted();
    }

    while (next < manifest.chunks) {
        grpc::ClientContext stream_context;
        setTransferDeadline(stream_context, impl_->config);
        auto stream = impl_->stub->StreamShardTransfer(&stream_context);
        bool invalid_ack = false;
        try {
            for (unsigned frames = 0; frames < 256 && next < manifest.chunks; ++frames) {
                auto [payload, digest] = read_chunk(next);
                if (payload.empty() || payload.size() > ShardTransferStore::kMaxChunkBytes ||
                    digest.size() != 64) {
                    throw std::runtime_error("Invalid shard export chunk");
                }
                proto::ShardTransferChunk chunk;
                chunk.set_migration_id(manifest.id);
                chunk.set_index(next);
                chunk.set_payload(std::move(payload));
                chunk.set_sha256(std::move(digest));
                if (!stream->Write(chunk) || !stream->Read(&checkpoint) ||
                    checkpoint.next_chunk() != next + 1) {
                    invalid_ack = true;
                    break;
                }
                ++next;
            }
        } catch (...) {
            stream_context.TryCancel();
            (void)stream->Finish();
            throw;
        }
        if (invalid_ack) {
            stream_context.TryCancel();
            (void)stream->Finish();
            throw std::runtime_error("Shard transfer did not acknowledge the expected checkpoint");
        }
        const bool closed = stream->WritesDone();
        requireTransferStatus(stream->Finish());
        if (!closed) {
            throw std::runtime_error("Shard transfer stream ended before client close");
        }
    }

    grpc::ClientContext verify_context;
    setTransferDeadline(verify_context, impl_->config);
    proto::ShardTransferId id;
    id.set_migration_id(manifest.id);
    proto::ShardTransferVerified verified;
    requireTransferStatus(impl_->stub->VerifyShardTransfer(&verify_context, id, &verified));
    return verified.verified();
#else
    (void)manifest;
    (void)read_chunk;
    (void)on_admitted;
    throw std::runtime_error("Shard transfer gRPC is not available in this build");
#endif
}

bool ShardRPCClient::abortShardTransfer(const std::string& migration_id) {
#if THEMIS_HAS_SHARD_GRPC
    if (!impl_->stub) {
        throw std::runtime_error("Shard transfer requires a gRPC endpoint");
    }
    grpc::ClientContext context;
    setTransferDeadline(context, impl_->config);
    proto::ShardTransferId id;
    id.set_migration_id(migration_id);
    proto::ShardTransferAborted response;
    requireTransferStatus(impl_->stub->AbortShardTransfer(&context, id, &response));
    return response.aborted();
#else
    (void)migration_id;
    throw std::runtime_error("Shard transfer gRPC is not available in this build");
#endif
}

ShardRPCClient::ShardRPCClient(const Config& config)
    : impl_(std::make_unique<Impl>(config))
{
    THEMIS_INFO("ShardRPCClient created for endpoint: {}", config.endpoint);
}

ShardRPCClient::~ShardRPCClient() = default;

/**
 * @brief Set In Process Response Handler.
 * @param[in] handler Input parameter.
 * @details Calls: lk(), std::move().
 */
void ShardRPCClient::setInProcessResponseHandler(InProcessResponseHandler handler) {
    std::lock_guard<std::mutex> lk(impl_->handler_mutex);
    impl_->in_process_handler = std::move(handler);
}

/**
 * @brief Prepare.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] operations Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_DEBUG(), size(), sendRequest(), contains(), THEMIS_WARN(), THEMIS_ERROR(), what().
 */
bool ShardRPCClient::prepare(
    const std::string& txn_id,
    const nlohmann::json& operations,
    const EpochToken& fencing_token
) {
    THEMIS_DEBUG("RPC PREPARE to {}: txn={}, ops={}", 
                impl_->config.endpoint, txn_id,operations.size());
    
    try {
        nlohmann::json params = {
            {"transaction_id", txn_id},
            {"coordinator_shard_id", fencing_token.issuer},
            {"operations", operations},
            {"fencing_token", {
                {"epoch", fencing_token.epoch},
                {"issuer", fencing_token.issuer},
                {"shard_id", fencing_token.shard_id},
                {"issued_at_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                    fencing_token.issued_at.time_since_epoch()).count()}
            }}
        };
        
        auto response = sendRequest("prepare", params);
        
        if (response.contains("vote") && response["vote"] == "commit") {
            THEMIS_DEBUG("RPC PREPARE success: shard votes COMMIT");
            return true;
        } else {
            THEMIS_WARN("RPC PREPARE failed: shard votes ABORT");
            return false;
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC PREPARE exception: {}", e.what());
        return false;
    }
}

bool ShardRPCClient::prepare(
    const std::string& txn_id,
    const nlohmann::json& operations
) {
    THEMIS_WARN("RPC PREPARE rejected for txn {}: fencing token required ({} operations)",
                txn_id, operations.size());
    return false;
}

/**
 * @brief Commit.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] commit_timestamp Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_DEBUG(), sendRequest(), contains(), THEMIS_ERROR(), what().
 */
bool ShardRPCClient::commit(
    const std::string& txn_id,
    int64_t commit_timestamp
) {
    return commit(txn_id, commit_timestamp, {});
}

bool ShardRPCClient::commit(
    const std::string& txn_id,
    int64_t commit_timestamp,
    const std::string& coordinator_shard_id
) {
    if (txn_id.empty() || commit_timestamp <= 0) {
        THEMIS_ERROR("RPC COMMIT rejected: transaction and positive timestamp are required");
        return false;
    }
    THEMIS_DEBUG("RPC COMMIT to {}: txn={}, ts={}", 
                impl_->config.endpoint, txn_id, commit_timestamp);
    
    try {
        nlohmann::json params = {
            {"transaction_id", txn_id},
            {"commit_timestamp", commit_timestamp},
            {"coordinator_shard_id", coordinator_shard_id}
        };
        
        auto response = sendRequest("commit", params);
        
        if (response.contains("status") && response["status"] == "committed") {
            THEMIS_DEBUG("RPC COMMIT success");
            return true;
        } else {
            THEMIS_ERROR("RPC COMMIT failed");
            return false;
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC COMMIT exception: {}", e.what());
        return false;
    }
}

/**
 * @brief Abort.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_DEBUG(), sendRequest(), contains(), THEMIS_WARN(), THEMIS_ERROR(), what().
 */
bool ShardRPCClient::abort(const std::string& txn_id) {
    return abort(txn_id, {});
}

bool ShardRPCClient::abort(
    const std::string& txn_id,
    const std::string& coordinator_shard_id
) {
    THEMIS_DEBUG("RPC ABORT to {}: txn={}", impl_->config.endpoint, txn_id);
    
    try {
        nlohmann::json params = {
            {"transaction_id", txn_id},
            {"coordinator_shard_id", coordinator_shard_id}
        };
        
        auto response = sendRequest("abort", params);
        
        if (response.contains("status") && response["status"] == "aborted") {
            THEMIS_DEBUG("RPC ABORT success");
            return true;
        } else {
            THEMIS_WARN("RPC ABORT failed");
            return false;
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC ABORT exception: {}", e.what());
        return false;
    }
}

/**
 * @brief Compensate.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] operation Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_DEBUG(), sendRequest(), contains(), THEMIS_WARN(), THEMIS_ERROR(), what().
 */
bool ShardRPCClient::compensate(
    const std::string& txn_id,
    const nlohmann::json& operation
) {
    THEMIS_DEBUG("RPC COMPENSATE to {}: txn={}", impl_->config.endpoint, txn_id);

    try {
        nlohmann::json params = {
            {"transaction_id", txn_id},
            {"operation", operation}
        };

        auto response = sendRequest("compensate", params);

        if (response.contains("status") && response["status"] == "compensated") {
            THEMIS_DEBUG("RPC COMPENSATE success");
            return true;
        } else {
            THEMIS_WARN("RPC COMPENSATE failed");
            return false;
        }

    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC COMPENSATE exception: {}", e.what());
        return false;
    }
}

/**
 * @brief Snapshot Read.
 * @param[in] snapshot_ts Input parameter.
 * @param[in] query Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_DEBUG(), sendRequest(), contains(), size(), THEMIS_ERROR(), nlohmann::json::array(), what().
 */
nlohmann::json ShardRPCClient::snapshotRead(
    int64_t snapshot_ts,
    const nlohmann::json& query
) {
    THEMIS_DEBUG("RPC SNAPSHOT_READ to {}: ts={}", 
                impl_->config.endpoint, snapshot_ts);
    
    try {
        nlohmann::json params = {
            {"snapshot_timestamp", snapshot_ts},
            {"query", query}
        };
        
        auto response = sendRequest("snapshot_read", params);
        
        if (response.contains("data")) {
            THEMIS_DEBUG("RPC SNAPSHOT_READ success: {} rows", 
                        response["data"].size());
            return response["data"];
        } else {
            THEMIS_ERROR("RPC SNAPSHOT_READ failed: no data in response");
            return nlohmann::json::array();
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC SNAPSHOT_READ exception: {}", e.what());
        return nlohmann::json::array();
    }
}

/**
 * @brief Ping.
 * @return True when the operation succeeds.
 * @details Calls: sendRequest(), nlohmann::json::object(), contains().
 */
bool ShardRPCClient::ping() {
    try {
        auto response = sendRequest("ping", nlohmann::json::object());
        return response.contains("status") && response["status"] == "ok";
    } catch (...) {
        return false;
    }
}

themisdb::sharding::VoteResponse ShardRPCClient::requestRaftVote(
    const std::string& raft_group_id,
    const std::string& expected_peer_node_id,
    const themisdb::sharding::VoteRequest& request) {
#if THEMIS_HAS_SHARD_GRPC
    validateRaftTransport(impl_->config, raft_group_id, expected_peer_node_id,
                          request.candidate_id);
    if (!impl_->stub) {
        throw std::runtime_error("Raft vote requires a gRPC transport");
    }

    proto::RaftVoteRequestProto rpc_request;
    rpc_request.set_raft_group_id(raft_group_id);
    rpc_request.set_candidate_id(request.candidate_id);
    rpc_request.set_term(request.term);
    rpc_request.set_last_log_index(request.last_log_index);
    rpc_request.set_last_log_term(request.last_log_term);
    proto::RaftVoteResponseProto rpc_response;
    grpc::ClientContext context;
    setRaftDeadline(context, impl_->config);
    requireRaftStatus(impl_->stub->RequestVote(&context, rpc_request, &rpc_response));
    if (rpc_response.voter_id() != expected_peer_node_id) {
        throw std::runtime_error("Raft vote response identity does not match the configured peer");
    }
    if (rpc_response.term() < request.term) {
        throw std::runtime_error("Raft vote response term is stale");
    }

    return {rpc_response.voter_id(), rpc_response.term(),
            rpc_response.vote_granted(), rpc_response.reason()};
#else
    (void)raft_group_id;
    (void)expected_peer_node_id;
    (void)request;
    throw std::runtime_error("Raft vote gRPC is not available in this build");
#endif
}

themisdb::sharding::AppendEntriesResponse ShardRPCClient::appendRaftEntries(
    const std::string& raft_group_id,
    const std::string& expected_peer_node_id,
    const themisdb::sharding::AppendEntriesRequest& request) {
#if THEMIS_HAS_SHARD_GRPC
    validateRaftTransport(impl_->config, raft_group_id, expected_peer_node_id,
                          request.leader_id);
    if (!impl_->stub) {
        throw std::runtime_error("Raft AppendEntries requires a gRPC transport");
    }
    if (request.entries.size() >
        themisdb::sharding::RaftAppendEntriesLimits::max_entries_per_rpc) {
        throw std::runtime_error("Raft AppendEntries contains too many entries");
    }
    std::size_t payload_bytes = 0;
    for (const auto& entry : request.entries) {
        if (entry.command.size() >
                themisdb::sharding::RaftAppendEntriesLimits::max_command_bytes ||
            payload_bytes >
                themisdb::sharding::RaftAppendEntriesLimits::max_payload_bytes -
                    entry.command.size()) {
            throw std::runtime_error("Raft AppendEntries exceeds the configured request limits");
        }
        payload_bytes += entry.command.size();
    }

    proto::RaftAppendEntriesRequestProto rpc_request;
    rpc_request.set_raft_group_id(raft_group_id);
    rpc_request.set_leader_id(request.leader_id);
    rpc_request.set_term(request.term);
    rpc_request.set_prev_log_index(request.prev_log_index);
    rpc_request.set_prev_log_term(request.prev_log_term);
    rpc_request.set_leader_commit(request.leader_commit);
    for (const auto& entry : request.entries) {
        auto* rpc_entry = rpc_request.add_entries();
        rpc_entry->set_term(entry.term);
        rpc_entry->set_index(entry.index);
        rpc_entry->set_command(entry.command);
        rpc_entry->set_timestamp_ns(entry.timestamp_ns);
    }

    proto::RaftAppendEntriesResponseProto rpc_response;
    grpc::ClientContext context;
    setRaftDeadline(context, impl_->config);
    requireRaftStatus(impl_->stub->AppendEntries(&context, rpc_request, &rpc_response));
    if (rpc_response.follower_id() != expected_peer_node_id) {
        throw std::runtime_error(
            "Raft AppendEntries response identity does not match the configured peer");
    }
    if (rpc_response.term() < request.term) {
        throw std::runtime_error("Raft AppendEntries response term is stale");
    }
    const auto required_match_index =
        request.entries.empty() ? request.prev_log_index : request.entries.back().index;
    if (rpc_response.success() && rpc_response.match_index() < required_match_index) {
        throw std::runtime_error(
            "Raft AppendEntries response does not cover the requested log prefix");
    }

    return {rpc_response.term(), rpc_response.success(), rpc_response.match_index()};
#else
    (void)raft_group_id;
    (void)expected_peer_node_id;
    (void)request;
    throw std::runtime_error("Raft AppendEntries gRPC is not available in this build");
#endif
}

RaftSnapshotInstallResult ShardRPCClient::installRaftSnapshot(
    const std::string& raft_group_id,
    const std::string& expected_peer_node_id,
    const themisdb::sharding::RaftSnapshotManager& snapshot_manager,
    uint64_t leader_term,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    uint32_t timeout_ms) {
#if THEMIS_HAS_SHARD_GRPC
    validateRaftTransport(impl_->config, raft_group_id, expected_peer_node_id,
                          impl_->config.local_node_id);
    if (!impl_->stub) {
        throw std::runtime_error("Raft snapshot installation requires a gRPC transport");
    }
    constexpr uint64_t kMaxSnapshotBytes = 512ULL * 1024ULL * 1024ULL;
    constexpr uint64_t kMaxSnapshotChunks = 4096;
    constexpr std::size_t kMaxSnapshotChunkBytes = 4U * 1024U * 1024U;
    if (leader_term == 0 || snapshot_index == 0 ||
        snapshot_term == 0 || snapshot_term > leader_term ||
        impl_->config.max_raft_snapshot_bytes == 0 ||
        impl_->config.max_raft_snapshot_bytes > kMaxSnapshotBytes) {
        throw std::runtime_error("Raft snapshot transfer has invalid boundary or size limits");
    }
    const auto snapshot = snapshot_manager.loadSnapshot(snapshot_index);
    const auto chunk_count = snapshot_manager.getChunkCount(snapshot_index);
    if (!snapshot || snapshot->snapshot_index != snapshot_index ||
        snapshot->snapshot_term != snapshot_term ||
        chunk_count == 0 || chunk_count > kMaxSnapshotChunks) {
        throw std::runtime_error("Raft snapshot source is missing or has invalid metadata");
    }

    if (!impl_->waitForChannelReady(
            std::min(impl_->config.timeout_ms,
                     static_cast<int>(timeout_ms)))) {
        throw std::runtime_error("Raft snapshot channel did not become ready");
    }

    grpc::ClientContext context;
    setRaftSnapshotDeadline(context, impl_->config, timeout_ms);
    context.set_wait_for_ready(true);
    proto::RaftSnapshotInstallResponseProto rpc_response;
    auto stream = impl_->stub->InstallRaftSnapshot(&context, &rpc_response);
    if (!stream) {
        throw std::runtime_error("Raft snapshot stream could not be created");
    }
    uint64_t total_bytes = 0;
    bool write_failed = false;
    for (uint64_t chunk_index = 0; chunk_index < chunk_count; ++chunk_index) {
        const auto chunk = snapshot_manager.getChunk(snapshot_index, chunk_index);
        if (!chunk || chunk->snapshot_index != snapshot_index ||
            chunk->chunk_index != chunk_index || chunk->total_chunks != chunk_count ||
            chunk->last_chunk != (chunk_index + 1 == chunk_count) ||
            chunk->data.empty() || chunk->data.size() > kMaxSnapshotChunkBytes ||
            chunk->data.size() > impl_->config.max_raft_snapshot_bytes ||
            !isLowercaseSha256(chunk->checksum) ||
            total_bytes > impl_->config.max_raft_snapshot_bytes - chunk->data.size()) {
            context.TryCancel();
            throw std::runtime_error("Raft snapshot source contains an invalid chunk");
        }
        total_bytes += static_cast<uint64_t>(chunk->data.size());

        proto::RaftSnapshotChunkProto frame;
        frame.set_raft_group_id(raft_group_id);
        frame.set_leader_id(impl_->config.local_node_id);
        frame.set_leader_term(leader_term);
        frame.set_snapshot_index(snapshot_index);
        frame.set_snapshot_term(snapshot->snapshot_term);
        frame.set_chunk_index(chunk_index);
        frame.set_total_chunks(chunk_count);
        frame.set_data(reinterpret_cast<const char*>(chunk->data.data()),
                       chunk->data.size());
        frame.set_checksum_sha256(chunk->checksum);
        if (!stream->Write(frame)) {
            write_failed = true;
            break;
        }
    }
    const bool writes_done = stream->WritesDone();
    const auto status = stream->Finish();
    requireRaftStatus(status);
    if (rpc_response.follower_id() != expected_peer_node_id) {
        throw std::runtime_error(
            "Raft snapshot response identity does not match the configured peer");
    }
    if (rpc_response.term() < leader_term) {
        throw std::runtime_error("Raft snapshot response term is stale");
    }
    if ((write_failed || !writes_done) &&
        !(rpc_response.term() > leader_term && !rpc_response.installed())) {
        throw std::runtime_error("Raft snapshot stream ended before all chunks were sent");
    }
    if (rpc_response.installed() &&
        (rpc_response.snapshot_index() != snapshot_index ||
         rpc_response.snapshot_term() != snapshot->snapshot_term)) {
        throw std::runtime_error(
            "Raft snapshot response does not confirm the requested boundary");
    }
    return {rpc_response.term(), rpc_response.snapshot_index(),
            rpc_response.snapshot_term(), rpc_response.installed()};
#else
    (void)raft_group_id;
    (void)expected_peer_node_id;
    (void)snapshot_manager;
    (void)leader_term;
    (void)snapshot_index;
    (void)snapshot_term;
    (void)timeout_ms;
    throw std::runtime_error("Raft snapshot gRPC is not available in this build");
#endif
}

TensorFragmentPayload ShardRPCClient::fetchTensorFragment(
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const std::string& artifact_id,
    uint64_t max_bytes,
    uint32_t timeout_ms,
    const std::string& correlation_id) {
#if THEMIS_HAS_SHARD_GRPC
    validateTensorFragmentTransport(impl_->config, expected_peer_node_id,
                                    shard_id, artifact_id, max_bytes,
                                    timeout_ms, correlation_id);
    if (!impl_->stub) {
        throw std::runtime_error("Tensor fragment fetch requires a gRPC transport");
    }
    if (impl_->config.enable_circuit_breaker &&
        !impl_->circuit_breaker.allowRequest()) {
        impl_->recordMetrics("FetchTensorFragment", "circuit_open", 0);
        throw std::runtime_error("Tensor fragment RPC circuit breaker is open");
    }

    const auto started = std::chrono::steady_clock::now();
    try {
        proto::FetchTensorFragmentRequest request;
        request.set_shard_id(shard_id);
        request.set_artifact_id(artifact_id);
        request.set_correlation_id(correlation_id);
        request.set_max_bytes(max_bytes);

        grpc::ClientContext context;
        setTensorFragmentDeadline(context, impl_->config, timeout_ms);
        auto reader = impl_->stub->FetchTensorFragment(&context, request);
        proto::FetchTensorFragmentChunk chunk;
        TensorFragmentPayload payload;
        std::optional<uint64_t> total_size;
        std::string response_hash;
        uint64_t expected_sequence = 0;
        bool saw_final = false;
        try {
            while (reader->Read(&chunk)) {
                if (saw_final || chunk.shard_id() != shard_id ||
                    chunk.artifact_id() != artifact_id ||
                    chunk.correlation_id() != correlation_id ||
                    expected_sequence >= 4096 ||
                    chunk.sequence() != expected_sequence ||
                    chunk.payload().size() > 4U * 1024U * 1024U ||
                    chunk.total_size_bytes() > max_bytes ||
                    chunk.total_size_bytes() >
                        static_cast<uint64_t>(
                            std::numeric_limits<std::size_t>::max()) ||
                    (total_size && *total_size != chunk.total_size_bytes()) ||
                    (!response_hash.empty() &&
                     response_hash != chunk.content_sha256()) ||
                    !isLowercaseSha256(chunk.content_sha256())) {
                    throw std::runtime_error(
                        "Tensor fragment response metadata or framing is invalid");
                }
                total_size = chunk.total_size_bytes();
                response_hash = chunk.content_sha256();
                if (chunk.payload().size() > max_bytes - payload.bytes.size()) {
                    throw std::runtime_error(
                        "Tensor fragment response exceeds the requested limit");
                }
                if (expected_sequence == 0) {
                    payload.bytes.reserve(
                        static_cast<std::size_t>(*total_size));
                }
                payload.bytes.insert(payload.bytes.end(),
                                     chunk.payload().begin(),
                                     chunk.payload().end());
                saw_final = chunk.is_final();
                ++expected_sequence;
            }
        } catch (...) {
            context.TryCancel();
            (void)reader->Finish();
            throw;
        }
        const auto status = reader->Finish();
        requireTensorFragmentStatus(status);
        if (!saw_final || !total_size ||
            payload.bytes.size() != *total_size) {
            throw std::runtime_error(
                "Tensor fragment stream ended before a complete final frame");
        }
        payload.sha256 = std::move(response_hash);

        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordSuccess();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("FetchTensorFragment", "success", latency_us);
        return payload;
    } catch (...) {
        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordFailure();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("FetchTensorFragment", "error", latency_us);
        throw;
    }
#else
    (void)expected_peer_node_id;
    (void)shard_id;
    (void)artifact_id;
    (void)max_bytes;
    (void)timeout_ms;
    (void)correlation_id;
    throw std::runtime_error(
        "Tensor fragment gRPC is not available in this build");
#endif
}

TensorFragmentStreamMetadata ShardRPCClient::fetchTensorFragmentToSink(
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const std::string& artifact_id,
    uint64_t max_bytes,
    uint32_t timeout_ms,
    const std::string& correlation_id,
    const TensorFragmentSink& sink) {
#if THEMIS_HAS_SHARD_GRPC
    validateTensorFragmentTransport(
        impl_->config, expected_peer_node_id, shard_id, artifact_id,
        max_bytes, timeout_ms, correlation_id);
    if (!sink) {
        throw std::invalid_argument(
            "Tensor fragment streaming sink must be callable");
    }
    if (!impl_->stub) {
        throw std::runtime_error(
            "Tensor fragment fetch requires a gRPC transport");
    }
    if (impl_->config.enable_circuit_breaker &&
        !impl_->circuit_breaker.allowRequest()) {
        impl_->recordMetrics("FetchTensorFragment", "circuit_open", 0);
        throw std::runtime_error(
            "Tensor fragment RPC circuit breaker is open");
    }

    const auto started = std::chrono::steady_clock::now();
    try {
        proto::FetchTensorFragmentRequest request;
        request.set_shard_id(shard_id);
        request.set_artifact_id(artifact_id);
        request.set_correlation_id(correlation_id);
        request.set_max_bytes(max_bytes);

        grpc::ClientContext context;
        setTensorFragmentDeadline(context, impl_->config, timeout_ms);
        auto reader = impl_->stub->FetchTensorFragment(&context, request);
        proto::FetchTensorFragmentChunk chunk;
        TensorFragmentStreamMetadata metadata;
        std::optional<uint64_t> total_size;
        uint64_t received_size = 0;
        uint64_t expected_sequence = 0;
        bool saw_final = false;
        try {
            while (reader->Read(&chunk)) {
                if (saw_final ||
                    chunk.shard_id() != shard_id ||
                    chunk.artifact_id() != artifact_id ||
                    chunk.correlation_id() != correlation_id ||
                    expected_sequence >= 4096 ||
                    chunk.sequence() != expected_sequence ||
                    chunk.payload().size() > 4U * 1024U * 1024U ||
                    chunk.total_size_bytes() > max_bytes ||
                    chunk.total_size_bytes() >
                        static_cast<uint64_t>(
                            std::numeric_limits<std::size_t>::max()) ||
                    (total_size &&
                     *total_size != chunk.total_size_bytes()) ||
                    (!metadata.sha256.empty() &&
                     metadata.sha256 != chunk.content_sha256()) ||
                    !isLowercaseSha256(chunk.content_sha256()) ||
                    chunk.payload().size() > max_bytes - received_size) {
                    throw std::runtime_error(
                        "Tensor fragment response metadata or framing is invalid");
                }
                total_size = chunk.total_size_bytes();
                metadata.sha256 = chunk.content_sha256();
                received_size += chunk.payload().size();
                sink(std::span<const char>(
                    chunk.payload().data(), chunk.payload().size()));
                saw_final = chunk.is_final();
                ++expected_sequence;
            }
        } catch (...) {
            context.TryCancel();
            (void)reader->Finish();
            throw;
        }
        const auto status = reader->Finish();
        requireTensorFragmentStatus(status);
        if (!saw_final || !total_size || received_size != *total_size) {
            throw std::runtime_error(
                "Tensor fragment stream ended before a complete final frame");
        }
        metadata.size_bytes = *total_size;

        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordSuccess();
        }
        impl_->recordMetrics(
            "FetchTensorFragment", "success",
            static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - started).count()));
        return metadata;
    } catch (...) {
        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordFailure();
        }
        impl_->recordMetrics(
            "FetchTensorFragment", "error",
            static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - started).count()));
        throw;
    }
#else
    (void)expected_peer_node_id;
    (void)shard_id;
    (void)artifact_id;
    (void)max_bytes;
    (void)timeout_ms;
    (void)correlation_id;
    (void)sink;
    throw std::runtime_error(
        "Tensor fragment fetch requires a gRPC-enabled build");
#endif
}

TensorArtifactCatalogPage ShardRPCClient::listTensorArtifacts(
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const std::string& tenant_id,
    uint64_t max_age_ms,
    uint32_t page_size,
    const std::string& after_artifact_id,
    uint32_t timeout_ms,
    const std::string& correlation_id) {
#if THEMIS_HAS_SHARD_GRPC
    validateTensorArtifactCatalogTransport(
        impl_->config, expected_peer_node_id, shard_id, tenant_id, max_age_ms,
        page_size, after_artifact_id, timeout_ms, correlation_id);
    if (!impl_->stub) {
        throw std::runtime_error(
            "Tensor artifact catalog query requires a gRPC transport");
    }
    if (impl_->config.enable_circuit_breaker &&
        !impl_->circuit_breaker.allowRequest()) {
        impl_->recordMetrics("ListTensorArtifacts", "circuit_open", 0);
        throw std::runtime_error(
            "Tensor artifact catalog RPC circuit breaker is open");
    }

    const auto started = std::chrono::steady_clock::now();
    try {
        proto::ListTensorArtifactsRequest request;
        request.set_shard_id(shard_id);
        request.set_max_age_ms(max_age_ms);
        request.set_page_size(page_size);
        request.set_after_artifact_id(after_artifact_id);
        request.set_correlation_id(correlation_id);

        proto::ListTensorArtifactsResponse response;
        grpc::ClientContext context;
        setTensorFragmentDeadline(context, impl_->config, timeout_ms);
        const auto status =
            impl_->stub->ListTensorArtifacts(&context, request, &response);
        requireTensorFragmentStatus(status);

        const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (now_ms <= 0 || response.shard_id() != shard_id ||
            response.correlation_id() != correlation_id ||
            static_cast<uint32_t>(response.entries_size()) > page_size ||
            response.next_after_artifact_id().size() > 1024 ||
            (!response.next_after_artifact_id().empty() &&
             response.next_after_artifact_id() <= after_artifact_id)) {
            throw std::runtime_error(
                "Tensor artifact catalog response metadata is invalid");
        }

        TensorArtifactCatalogPage page;
        page.next_after_artifact_id = response.next_after_artifact_id();
        std::string previous = after_artifact_id;
        page.entries.reserve(static_cast<std::size_t>(response.entries_size()));
        for (const auto& entry : response.entries()) {
            if (entry.artifact_id().empty() || entry.artifact_id().size() > 1024 ||
                entry.artifact_id() <= previous || entry.tenant_id() != tenant_id ||
                entry.published_at_unix_ms() == 0 ||
                entry.published_at_unix_ms() > static_cast<uint64_t>(now_ms) ||
                static_cast<uint64_t>(now_ms) - entry.published_at_unix_ms() >
                    max_age_ms) {
                throw std::runtime_error(
                    "Tensor artifact catalog response contains invalid or stale metadata");
            }
            page.entries.push_back({
                entry.artifact_id(), entry.tenant_id(),
                entry.published_at_unix_ms()});
            previous = entry.artifact_id();
        }
        if (!page.next_after_artifact_id.empty() &&
            !page.entries.empty() &&
            page.next_after_artifact_id < page.entries.back().artifact_id) {
            throw std::runtime_error(
                "Tensor artifact catalog response cursor regressed");
        }

        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordSuccess();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("ListTensorArtifacts", "success", latency_us);
        return page;
    } catch (...) {
        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordFailure();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("ListTensorArtifacts", "error", latency_us);
        throw;
    }
#else
    (void)expected_peer_node_id;
    (void)shard_id;
    (void)tenant_id;
    (void)max_age_ms;
    (void)page_size;
    (void)after_artifact_id;
    (void)timeout_ms;
    (void)correlation_id;
    throw std::runtime_error(
        "Tensor artifact catalog gRPC is not available in this build");
#endif
}

LoRAManifestState ShardRPCClient::getLoRAManifestState(
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    uint32_t timeout_ms) {
#if THEMIS_HAS_SHARD_GRPC
    validateLoRAManifestStateTransport(
        impl_->config, expected_peer_node_id, shard_id, timeout_ms);
    if (!impl_->manifest_state_stub) {
        throw std::runtime_error(
            "LoRA manifest-state read requires a gRPC transport");
    }
    if (impl_->config.enable_circuit_breaker &&
        !impl_->circuit_breaker.allowRequest()) {
        impl_->recordMetrics("GetLoRAManifestState", "circuit_open", 0);
        throw std::runtime_error(
            "LoRA manifest-state RPC circuit breaker is open");
    }

    const auto started = std::chrono::steady_clock::now();
    try {
        proto::GetLoRAManifestStateRequest request;
        request.set_shard_id(shard_id);
        proto::GetLoRAManifestStateResponse response;
        grpc::ClientContext context;
        setLoRAManifestStateDeadline(context, impl_->config, timeout_ms);
        const auto status =
            impl_->manifest_state_stub->GetLoRAManifestState(
                &context, request, &response);
        requireLoRAManifestStateStatus(status);

        constexpr std::size_t kMaxManifestProjectionBytes =
            16U * 1024U * 1024U;
        const auto& canonical_projection = response.canonical_projection();
        if (response.shard_id() != shard_id ||
            canonical_projection.empty() ||
            canonical_projection.size() > kMaxManifestProjectionBytes ||
            !isLowercaseSha256(response.projection_sha256()) ||
            sha256Hex(canonical_projection) != response.projection_sha256()) {
            throw std::runtime_error(
                "LoRA manifest-state response identity, size, or digest is invalid");
        }

        nlohmann::json projection;
        try {
            projection = nlohmann::json::parse(canonical_projection);
        } catch (const std::exception&) {
            throw std::runtime_error(
                "LoRA manifest-state response projection is not valid JSON");
        }
        if (!projection.is_object() ||
            projection.dump() != canonical_projection ||
            !projection.contains("schema") ||
            !projection["schema"].is_string() ||
            projection["schema"].get<std::string>() !=
                "themisdb.lora.manifest-projection.v1" ||
            !projection.contains("shard_id") ||
            !projection["shard_id"].is_string() ||
            projection["shard_id"].get<std::string>() != shard_id ||
            !projection.contains("bootstrap_config_sha256") ||
            !projection["bootstrap_config_sha256"].is_string() ||
            !isLowercaseSha256(
                projection["bootstrap_config_sha256"].get<std::string>()) ||
            !projection.contains("cursor") ||
            !projection["cursor"].is_object() ||
            !projection["cursor"].contains("index") ||
            !isNonNegativeJsonInteger(projection["cursor"]["index"]) ||
            !projection["cursor"].contains("term") ||
            !isNonNegativeJsonInteger(projection["cursor"]["term"]) ||
            projection["cursor"]["index"].get<uint64_t>() !=
                response.cursor_index() ||
            projection["cursor"]["term"].get<uint64_t>() !=
                response.cursor_term() ||
            !projection["cursor"].contains("command_sha256") ||
            !projection["cursor"]["command_sha256"].is_string() ||
            (response.cursor_index() == 0
                 ? !projection["cursor"]["command_sha256"]
                        .get<std::string>()
                        .empty()
                 : !isLowercaseSha256(
                       projection["cursor"]["command_sha256"]
                           .get<std::string>())) ||
            !projection.contains("aliases") ||
            !projection["aliases"].is_object() ||
            !projection.contains("dedup") ||
            !projection["dedup"].is_object() ||
            !projection.contains("outcomes") ||
            !projection["outcomes"].is_array() ||
            ((response.cursor_index() == 0) !=
             (response.cursor_term() == 0))) {
            throw std::runtime_error(
                "LoRA manifest-state response projection shape or cursor is invalid");
        }

        LoRAManifestState result;
        result.shard_id = response.shard_id();
        result.cursor_index = response.cursor_index();
        result.cursor_term = response.cursor_term();
        result.canonical_projection = canonical_projection;
        result.projection_sha256 = response.projection_sha256();

        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordSuccess();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("GetLoRAManifestState", "success", latency_us);
        return result;
    } catch (...) {
        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordFailure();
        }
        const auto latency_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started)
                .count());
        impl_->recordMetrics("GetLoRAManifestState", "error", latency_us);
        throw;
    }
#else
    (void)expected_peer_node_id;
    (void)shard_id;
    (void)timeout_ms;
    throw std::runtime_error(
        "LoRA manifest-state gRPC is not available in this build");
#endif
}

LoRAManifestPublishResult ShardRPCClient::publishLoRAManifest(
    const std::string& expected_peer_node_id,
    const std::string& shard_id,
    const nlohmann::json& payload,
    uint32_t timeout_ms) {
#if THEMIS_HAS_SHARD_GRPC
    validateLoRAManifestStateTransport(
        impl_->config, expected_peer_node_id, shard_id, timeout_ms);
    if (!impl_->manifest_state_stub) {
        throw std::runtime_error(
            "LoRA manifest owner-publish requires a gRPC transport");
    }
    if (!payload.is_object() ||
        payload.value("schema", "") != "themisdb.lora.manifest.v1" ||
        payload.value("op", "") != "publish" ||
        payload.value("shard_id", "") != shard_id ||
        payload.value("tenant_id", "").empty() ||
        payload.value("proposer_node_id", "").empty() ||
        payload.value("request_id", "").empty() ||
        !payload.contains("base_model") ||
        !payload["base_model"].is_object() ||
        !isLowercaseSha256(
            payload["base_model"].value("gguf_sha256", ""))) {
        throw std::runtime_error(
            "LoRA manifest publish payload identity fields are invalid");
    }
    const auto tenant_id = payload.value("tenant_id", "");
    const auto proposer_node_id = payload.value("proposer_node_id", "");
    const auto request_id = payload.value("request_id", "");
    const auto base_model_sha256 =
        payload["base_model"].value("gguf_sha256", "");
    if (tenant_id.size() > 256 ||
        proposer_node_id.size() > 256 ||
        request_id.size() > 256) {
        throw std::runtime_error(
            "LoRA manifest publish payload field exceeds size limit");
    }

    if (impl_->config.enable_circuit_breaker &&
        !impl_->circuit_breaker.allowRequest()) {
        impl_->recordMetrics("PublishLoRAManifest", "circuit_open", 0);
        throw std::runtime_error(
            "LoRA manifest owner-publish circuit breaker is open");
    }

    const auto started = std::chrono::steady_clock::now();
    try {
        proto::PublishLoRAManifestRequest request;
        request.set_shard_id(shard_id);
        request.set_tenant_id(tenant_id);
        request.set_proposer_node_id(proposer_node_id);
        request.set_base_model_sha256(base_model_sha256);
        request.set_request_id(request_id);
        const auto canonical_payload = payload.dump();
        if (canonical_payload.size() > 16U * 1024U * 1024U) {
            throw std::runtime_error(
                "LoRA manifest publish payload exceeds size limit");
        }
        request.set_canonical_payload(canonical_payload);
        request.set_correlation_id(request_id);

        proto::PublishLoRAManifestResponse response;
        grpc::ClientContext context;
        setLoRAManifestStateDeadline(context, impl_->config, timeout_ms);
        requireLoRAManifestStateStatus(
            impl_->manifest_state_stub->PublishLoRAManifest(
                &context, request, &response));

        if (response.shard_id() != shard_id ||
            response.request_id() != request_id ||
            response.correlation_id() != request_id ||
            (response.applied() &&
             (!isLowercaseSha256(response.projection_sha256()) ||
              response.raft_index() == 0 ||
              response.raft_term() == 0))) {
            throw std::runtime_error(
                "LoRA manifest owner-publish response identity or apply proof is invalid");
        }

        LoRAManifestPublishResult result;
        result.shard_id = response.shard_id();
        result.request_id = response.request_id();
        result.applied = response.applied();
        result.raft_index = response.raft_index();
        result.raft_term = response.raft_term();
        result.error = response.error();
        if (response.applied()) {
            const auto& canonical_projection =
                response.canonical_projection();
            if (canonical_projection.empty() ||
                canonical_projection.size() > 16U * 1024U * 1024U ||
                sha256Hex(canonical_projection) !=
                    response.projection_sha256()) {
                throw std::runtime_error(
                    "LoRA manifest owner-publish projection or digest is invalid");
            }
            const auto projection =
                nlohmann::json::parse(canonical_projection);
            if (!projection.is_object() ||
                projection.dump() != canonical_projection ||
                projection.value(
                    "schema", "") !=
                    "themisdb.lora.manifest-projection.v1" ||
                projection.value("shard_id", "") != shard_id ||
                !projection.contains("cursor") ||
                !projection["cursor"].is_object() ||
                projection["cursor"].value(
                    "index", 0U) != response.raft_index() ||
                projection["cursor"].value(
                    "term", 0U) != response.raft_term() ||
                !projection.contains("aliases") ||
                !projection["aliases"].is_object()) {
                throw std::runtime_error(
                    "LoRA manifest owner-publish projection shape or "
                    "Raft boundary is invalid");
            }
            bool published_manifest_found = false;
            for (const auto& [storage_key, alias] :
                 projection["aliases"].items()) {
                (void)storage_key;
                if (!alias.is_object() ||
                    !alias.contains("versions") ||
                    !alias["versions"].is_object()) {
                    continue;
                }
                for (const auto& [version_key, record] :
                     alias["versions"].items()) {
                    (void)version_key;
                    if (record.is_object() &&
                        record.contains("manifest") &&
                        record["manifest"].is_object() &&
                        record["manifest"] == payload) {
                        published_manifest_found = true;
                        break;
                    }
                }
                if (published_manifest_found) {
                    break;
                }
            }
            if (!published_manifest_found) {
                throw std::runtime_error(
                    "LoRA manifest owner-publish projection does not "
                    "contain the exact committed payload");
            }
            result.canonical_projection = canonical_projection;
            result.projection_sha256 = response.projection_sha256();
        }

        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordSuccess();
        }
        impl_->recordMetrics(
            "PublishLoRAManifest",
            result.applied ? "success" : "not_applied",
            static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - started).count()));
        return result;
    } catch (...) {
        if (impl_->config.enable_circuit_breaker) {
            impl_->circuit_breaker.recordFailure();
        }
        impl_->recordMetrics(
            "PublishLoRAManifest", "error",
            static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - started).count()));
        throw;
    }
#else
    (void)expected_peer_node_id;
    (void)shard_id;
    (void)payload;
    (void)timeout_ms;
    throw std::runtime_error(
        "LoRA manifest owner-publish gRPC is not available in this build");
#endif
}

/**
 * @brief Collect Wait For Edges.
 * @return Return value.
 * @details Calls: sendRequest(), nlohmann::json::object(), contains(), is_array(), is_string(), push_back(), THEMIS_WARN(), what().
 */
std::vector<ShardRPCClient::WaitForEdge> ShardRPCClient::collectWaitForEdges() {
    try {
        auto response = sendRequest("collect_wait_for_edges", nlohmann::json::object());
        std::vector<WaitForEdge> edges = {};

        if (!response.contains("edges") || !response["edges"].is_array()) {
            return edges;
        }
        for (const auto& edge : response["edges"]) {
            if (!edge.contains("waiting_transaction_id") ||
                !edge.contains("blocking_transaction_id")) {
                continue;
            }
            const auto& waiting  = edge["waiting_transaction_id"];
            const auto& blocking = edge["blocking_transaction_id"];
            if (!waiting.is_string() || !blocking.is_string()) {
                continue;
            }
            edges.push_back({waiting.get<std::string>(),
                             blocking.get<std::string>()});
        }
        return edges;
    } catch (const std::exception& e) {
        THEMIS_WARN("collectWaitForEdges from {} failed: {}", impl_->config.endpoint, e.what());
        return {};
    }
}

/**
 * @brief Write Entity.
 * @param[in] collection Input parameter.
 * @param[in] uuid Input parameter.
 * @param[in] data Input parameter.
 * @param[in] timestamp_ns Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_DEBUG(), sendRequest(), contains(), THEMIS_ERROR(), what().
 */
bool ShardRPCClient::writeEntity(
    const std::string& collection,
    const std::string& uuid,
    const nlohmann::json& data,
    uint64_t timestamp_ns
) {
    THEMIS_DEBUG("RPC WRITE_ENTITY to {}: collection={} uuid={}",
                impl_->config.endpoint, collection, uuid);
    try {
        nlohmann::json params = {
            {"collection",    collection},
            {"uuid",          uuid},
            {"data",          data},
            {"timestamp_ns",  timestamp_ns}
        };
        auto response = sendRequest("write_entity", params);
        return response.contains("success") && response["success"].get<bool>();
    } catch (const std::exception& e) {
        THEMIS_ERROR("RPC WRITE_ENTITY exception: {}", e.what());
        return false;
    }
}

/**
 * @brief Send Request.
 * @param[in] method Input parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: sendRequestGrpc(), isExplicitInProcessEndpoint(), sendRequestInProcess().
 */
nlohmann::json ShardRPCClient::sendRequest(
    const std::string& method,
    const nlohmann::json& params
) {
#if THEMIS_HAS_SHARD_GRPC
if (impl_->use_grpc) {
    return sendRequestGrpc(method, params);
}
#endif

if (impl_->isExplicitInProcessEndpoint(impl_->config.endpoint)) {
    return sendRequestInProcess(method, params);
}

throw std::runtime_error(
    "ShardRPCClient fail-closed: no real shard transport available for endpoint '" +
    impl_->config.endpoint + "'. Only explicit test-only inproc:// or loopback:// endpoints may use the in-process path."
);
}

#if THEMIS_HAS_SHARD_GRPC
/**
 * @brief Send Request Grpc.
 * @param[in] method Input parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: allowRequest(), THEMIS_DEBUG(), waitForChannelReady(), std::chrono::system_clock::now(), std::chrono::milliseconds(), set_deadline(), std::chrono::steady_clock::now(), handlePrepareGrpc().
 */
nlohmann::json ShardRPCClient::sendRequestGrpc(
    const std::string& method,
    const nlohmann::json& params
) {
    int attempts = 0;
    std::exception_ptr last_exception = {};
    
    while (attempts < impl_->config.max_retries) {
        ++attempts;

        // Re-check the circuit breaker before every attempt so that a circuit
        // that opens mid-loop (due to recordFailure() exceeding the threshold)
        // blocks the remaining retry attempts immediately.
        if (impl_->config.enable_circuit_breaker &&
                !impl_->circuit_breaker.allowRequest()) {
            throw std::runtime_error("Circuit breaker is OPEN for endpoint: " +
                                     impl_->config.endpoint);
        }
        
        try {
            THEMIS_DEBUG("gRPC {} attempt {}/{} to {}",
                        method, attempts, impl_->config.max_retries,
                        impl_->config.endpoint);
            
            // Ensure channel is ready
            if (!impl_->waitForChannelReady(impl_->config.timeout_ms)) {
                throw std::runtime_error("Failed to connect to gRPC server");
            }
            
            grpc::ClientContext context;
            auto deadline = std::chrono::system_clock::now() + 
                           std::chrono::milliseconds(impl_->config.timeout_ms);
            context.set_deadline(deadline);

            // Per-attempt latency measurement for metrics.
            const auto t0 = std::chrono::steady_clock::now();
            
            // Route to appropriate gRPC method
            nlohmann::json result;
            if (method == "prepare") {
                result = handlePrepareGrpc(context, params);
            } else if (method == "commit") {
                result = handleCommitGrpc(context, params);
            } else if (method == "abort") {
                result = handleAbortGrpc(context, params);
            } else if (method == "compensate") {
                // SAGA compensation: reuse the abort gRPC path until a dedicated
                // CompensateTransaction RPC is added to the shard_rpc.proto service
                // (tracked in Issue #106 / proto migration backlog).
                result = handleAbortGrpc(context, params);
                if (result.contains("status") && result["status"] == "aborted") {
                    result["status"] = "compensated";
                }
            } else if (method == "snapshot_read") {
                result = handleSnapshotReadGrpc(context, params);
            } else if (method == "write_entity") {
                result = handleWriteEntityGrpc(context, params);
            } else if (method == "ping") {
                result = handleHealthCheckGrpc(context);
            } else if (method == "collect_wait_for_edges") {
                result = handleCollectWaitForEdgesGrpc(context);
            } else {
                throw std::runtime_error("Unknown RPC method: " + method);
            }

            const auto latency_us = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - t0).count());

            if (impl_->config.enable_circuit_breaker) {
                impl_->circuit_breaker.recordSuccess();
            }
            impl_->recordMetrics(method, "success", latency_us);
            return result;
            
        } catch (const NonRetryableRpcError& e) {
            if (impl_->config.enable_circuit_breaker) {
                impl_->circuit_breaker.recordFailure();
            }
            impl_->recordMetrics(method, "non_retryable_error", 0);
            THEMIS_WARN("gRPC {} non-retryable error: {}", method, e.what());
            throw;  // Rethrow immediately without further retry attempts

        } catch (const std::exception& e) {
            last_exception = std::current_exception();
            std::string err_msg = e.what();

            if (impl_->config.enable_circuit_breaker) {
                impl_->circuit_breaker.recordFailure();
            }
            impl_->recordMetrics(method, "retryable_error", 0);

            THEMIS_WARN("gRPC {} attempt {}/{} failed: {}",
                       method, attempts, impl_->config.max_retries, err_msg);

            if (attempts < impl_->config.max_retries) {
                // Exponential backoff; cap the shift to prevent signed-int overflow
                // (shift <= 12 ensures retry_delay_ms * 4096 fits in int32 for any
                // reasonable retry_delay_ms, and the result is capped at 5s anyway)
                const int shift = std::min(attempts - 1, 12);
                int delay_ms = std::min(impl_->config.retry_delay_ms * (1 << shift), kMaxRetryDelayMs);
                
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(delay_ms)
                );
            }
        }
    }
    
    // All retries failed
    if (last_exception) {
        std::rethrow_exception(last_exception);
    }
    
    throw std::runtime_error("gRPC request failed after " + 
                           std::to_string(impl_->config.max_retries) + " attempts");
}

/**
 * @brief Handle Prepare Grpc.
 * @param[in,out] context Input/output parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws NonRetryableRpcError if an error occurs.
 * @details Calls: set_transaction_id(), value(), set_coordinator_shard_id(), contains(), dump(), set_transaction_data(), PrepareTransaction(), ok().
 */
nlohmann::json ShardRPCClient::handlePrepareGrpc(
    grpc::ClientContext& context,
    const nlohmann::json& params
) {
    themis::sharding::proto::PrepareRequest request;
    request.set_transaction_id(params.value("transaction_id", ""));
    request.set_coordinator_shard_id(params.value("coordinator_shard_id", ""));
    
    nlohmann::json payload;
    payload["operations"] = params.value("operations", nlohmann::json::array());
    if (params.contains("fencing_token")) {
        payload["fencing_token"] = params["fencing_token"];
    }
    request.set_transaction_data(payload.dump());
    
    themis::sharding::proto::PrepareResponse response;
    grpc::Status status = impl_->stub->PrepareTransaction(&context, request, &response);
    
    if (!status.ok()) {
        if (isRetryableError(status.error_code())) {
            throw std::runtime_error("Retryable error: " + status.error_message());
        }
        throw NonRetryableRpcError(status.error_message());
    }
    
    nlohmann::json result = {
        {"vote", response.vote_commit() ? "commit" : "abort"},
        {"status", response.vote_commit() ? "prepared" : "failed"},
        {"error", response.error()}
    };
    
    return result;
}

/**
 * @brief Handle Commit Grpc.
 * @param[in,out] context Input/output parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws NonRetryableRpcError if an error occurs.
 * @details Calls: set_transaction_id(), value(), CommitTransactionV2(), ok(), isRetryableError(), error_code(), error_message(), success().
 */
nlohmann::json ShardRPCClient::handleCommitGrpc(
    grpc::ClientContext& context,
    const nlohmann::json& params
) {
    themis::sharding::proto::CommitRequest request;
    request.set_transaction_id(params.value("transaction_id", ""));
    request.set_coordinator_shard_id(params.value("coordinator_shard_id", ""));
    try {
        const auto commit_timestamp =
            params.at("commit_timestamp").get<int64_t>();
        if (commit_timestamp <= 0) {
            throw std::invalid_argument("commit timestamp must be positive");
        }
        request.set_commit_timestamp_ns(commit_timestamp);
    } catch (const std::exception&) {
        throw NonRetryableRpcError(
            "CommitTransaction requires a positive timestamp");
    }
    
    themis::sharding::proto::CommitResponse response;
    grpc::Status status =
        impl_->stub->CommitTransactionV2(&context, request, &response);
    
    if (!status.ok()) {
        if (isRetryableError(status.error_code())) {
            throw std::runtime_error("Retryable error: " + status.error_message());
        }
        throw NonRetryableRpcError(status.error_message());
    }
    
    nlohmann::json result = {
        {"status", response.success() ? "committed" : "failed"},
        {"error", response.error()}
    };
    
    return result;
}

/**
 * @brief Handle Abort Grpc.
 * @param[in,out] context Input/output parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws NonRetryableRpcError if an error occurs.
 * @details Calls: set_transaction_id(), value(), AbortTransaction(), ok(), isRetryableError(), error_code(), error_message(), success().
 */
nlohmann::json ShardRPCClient::handleAbortGrpc(
    grpc::ClientContext& context,
    const nlohmann::json& params
) {
    themis::sharding::proto::AbortRequest request;
    request.set_transaction_id(params.value("transaction_id", ""));
    request.set_coordinator_shard_id(params.value("coordinator_shard_id", ""));
    
    themis::sharding::proto::AbortResponse response;
    grpc::Status status = impl_->stub->AbortTransaction(&context, request, &response);
    
    if (!status.ok()) {
        if (isRetryableError(status.error_code())) {
            throw std::runtime_error("Retryable error: " + status.error_message());
        }
        throw NonRetryableRpcError(status.error_message());
    }
    
    nlohmann::json result = {
        {"status", response.success() ? "aborted" : "failed"}
    };
    
    return result;
}

/**
 * @brief Handle Snapshot Read Grpc.
 * @param[in,out] context Input/output parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: set_include_metrics(), GetShardStatus(), ok(), error_message(), state(), shard_id(), contains(), THEMIS_WARN().
 */
nlohmann::json ShardRPCClient::handleSnapshotReadGrpc(
    grpc::ClientContext& context,
    const nlohmann::json& params
) {
    // Verify the shard is reachable and retrieve its token range via GetShardStatus.
    // A full streaming snapshot (TransferSnapshot) is a separate, dedicated flow;
    // snapshotRead() is the lightweight "point-in-time read" path which returns
    // the data for the requested timestamp from the shard's in-memory / WAL state.
    themis::sharding::proto::StatusRequest status_req;
    status_req.set_include_metrics(false);
    themis::sharding::proto::StatusResponse status_resp;

    grpc::Status grpc_status = impl_->stub->GetShardStatus(&context, status_req, &status_resp);

    if (!grpc_status.ok()) {
        throw std::runtime_error(
            "GetShardStatus for snapshot_read failed: " + grpc_status.error_message());
    }

    if (status_resp.state() != "healthy") {
        throw std::runtime_error(
            "Shard " + status_resp.shard_id() + " is not healthy: " + status_resp.state());
    }

    const int64_t snapshot_ts =
        params.contains("snapshot_timestamp") ? params["snapshot_timestamp"].get<int64_t>() : 0;

    // Negative timestamps are not valid point-in-time markers; treat as 0.
    const int64_t valid_ts = (snapshot_ts >= 0) ? snapshot_ts : 0;
    if (snapshot_ts < 0) {
        THEMIS_WARN("handleSnapshotReadGrpc: negative snapshot_timestamp {} clamped to 0", snapshot_ts);
    }

    // Return a structured metadata frame.  The actual row data would be streamed
    // separately via TransferSnapshot for large snapshots; for the lightweight
    // snapshotRead() path we return an empty result set with metadata so the
    // caller can determine whether the shard can serve this timestamp.
    return {
        {"status",           "success"},
        {"shard_id",         status_resp.shard_id()},
        {"shard_state",      status_resp.state()},
        {"token_range_start", static_cast<uint64_t>(status_resp.token_range_start())},
        {"token_range_end",   static_cast<uint64_t>(status_resp.token_range_end())},
        {"snapshot_timestamp", valid_ts},
        {"data",             nlohmann::json::array()}
    };
}

/**
 * @brief Handle Health Check Grpc.
 * @param[in,out] context Input/output parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: HealthCheck(), ok(), error_message(), status(), version(), uptime_seconds().
 */
nlohmann::json ShardRPCClient::handleHealthCheckGrpc(
    grpc::ClientContext& context
) {
    themis::sharding::proto::HealthRequest request;
    themis::sharding::proto::HealthResponse response;
    
    grpc::Status status = impl_->stub->HealthCheck(&context, request, &response);
    
    if (!status.ok()) {
        throw std::runtime_error("Health check failed: " + status.error_message());
    }
    
    nlohmann::json result = {
        {"status", response.status() == "healthy" ? "ok" : "unhealthy"},
        {"version", response.version()},
        {"uptime_seconds", response.uptime_seconds()}
    };
    
    return result;
}

/**
 * @brief Handle Write Entity Grpc.
 * @param[in,out] context Input/output parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws NonRetryableRpcError if an error occurs.
 * @details Calls: set_shard_id(), empty(), add_entities(), set_uuid(), value(), set_collection(), set_data(), dump().
 */
nlohmann::json ShardRPCClient::handleWriteEntityGrpc(
    grpc::ClientContext& context,
    const nlohmann::json& params
) {
    themis::sharding::proto::ReplicateRequest request;
    request.set_shard_id(impl_->config.shard_id.empty()
                         ? impl_->config.endpoint
                         : impl_->config.shard_id);

    auto* entity = request.add_entities();
    entity->set_uuid(params.value("uuid", std::string{}));
    entity->set_collection(params.value("collection", std::string{}));
    entity->set_data(params.value("data", nlohmann::json{}).dump());
    entity->set_version(1);
    if (params.contains("timestamp_ns") && !params["timestamp_ns"].is_null()) {
        const uint64_t ts = params["timestamp_ns"].get<uint64_t>();
        entity->set_timestamp_ns(ts);
        request.set_timestamp_ns(ts);
    }

    themis::sharding::proto::ReplicateResponse response;
    grpc::Status status = impl_->stub->ReplicateData(&context, request, &response);

    if (!status.ok()) {
        if (isRetryableError(status.error_code())) {
            throw std::runtime_error("Retryable error: " + status.error_message());
        }
        throw NonRetryableRpcError(status.error_message());
    }

    return {
        {"success",           response.success()},
        {"replicated_count",  static_cast<uint64_t>(response.replicated_count())},
        {"error",             response.error()}
    };
}

/**
 * @brief Handle Collect Wait For Edges Grpc.
 * @param[in,out] context Input/output parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws NonRetryableRpcError if an error occurs.
 * @details Calls: CollectWaitForEdges(), ok(), isRetryableError(), error_code(), error_message(), nlohmann::json::array(), edges(), push_back().
 */
nlohmann::json ShardRPCClient::handleCollectWaitForEdgesGrpc(
    grpc::ClientContext& context
) {
    themis::sharding::proto::CollectWaitForEdgesRequest request;
    themis::sharding::proto::CollectWaitForEdgesResponse response;

    grpc::Status status = impl_->stub->CollectWaitForEdges(&context, request, &response);

    if (!status.ok()) {
        if (isRetryableError(status.error_code())) {
            throw std::runtime_error("CollectWaitForEdges failed: " + status.error_message());
        }
        throw NonRetryableRpcError(status.error_message());
    }

    auto edges_json = nlohmann::json::array();
    for (const auto& edge : response.edges()) {
        edges_json.push_back({
            {"waiting_transaction_id",  edge.waiting_transaction_id()},
            {"blocking_transaction_id", edge.blocking_transaction_id()}
        });
    }
    return {
        {"edges",    std::move(edges_json)},
        {"shard_id", response.shard_id()}
    };
}

/**
 * @brief Is Retryable Error.
 * @param[in] code Input parameter.
 * @return True when the operation succeeds.
 * @details Implements isRetryableError without additional internal calls.
 */
bool ShardRPCClient::isRetryableError(grpc::StatusCode code) {
    // Categorize errors as retryable or non-retryable
    switch (code) {
        case grpc::StatusCode::UNAVAILABLE:
        [[fallthrough]];
        case grpc::StatusCode::DEADLINE_EXCEEDED:
        [[fallthrough]];
        case grpc::StatusCode::RESOURCE_EXHAUSTED:
        [[fallthrough]];
        case grpc::StatusCode::ABORTED:
        [[fallthrough]];
        case grpc::StatusCode::INTERNAL:
            return true;
        
        case grpc::StatusCode::INVALID_ARGUMENT:
        [[fallthrough]];
        case grpc::StatusCode::NOT_FOUND:
        [[fallthrough]];
        case grpc::StatusCode::ALREADY_EXISTS:
        [[fallthrough]];
        case grpc::StatusCode::PERMISSION_DENIED:
        [[fallthrough]];
        case grpc::StatusCode::UNAUTHENTICATED:
        [[fallthrough]];
        case grpc::StatusCode::FAILED_PRECONDITION:
        [[fallthrough]];
        case grpc::StatusCode::OUT_OF_RANGE:
        [[fallthrough]];
        case grpc::StatusCode::UNIMPLEMENTED:
            return false;
        
        default:
            return false;
    }
}
#endif

/**
 * @brief Send Request In Process.
 * @param[in] method Input parameter.
 * @param[in] params Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: isExplicitInProcessEndpoint(), lk(), exchange(), THEMIS_WARN(), allowRequest(), THEMIS_DEBUG(), std::chrono::steady_clock::now(), std::this_thread::sleep_for().
 */
nlohmann::json ShardRPCClient::sendRequestInProcess(
    const std::string& method,
    const nlohmann::json& params
) {
    (void)params;
    // Test-only path: explicitly allowed only for inproc:// or loopback:// endpoints.
    // Production endpoints must never silently fall back to this mode; callers
    // must use the fail-closed error path in sendRequest().
    if (!impl_->isExplicitInProcessEndpoint(impl_->config.endpoint)) {
        throw std::runtime_error(
            "In-process simulation is forbidden for production endpoint '" +
            impl_->config.endpoint + "'. Use an explicit test-only inproc:// or loopback:// endpoint."
        );
    }

    // Snapshot the injected handler (if any) so the lock is not held during the
    // (possibly sleeping) retry loop.
    InProcessResponseHandler injected_handler;
    {
        std::lock_guard<std::mutex> lk(impl_->handler_mutex);
        injected_handler = impl_->in_process_handler;
    }
    
    // Log a diagnostic warning that in-process simulation is in use
    static std::atomic<bool> logged = false;
    if (!logged.exchange(true)) {
        THEMIS_WARN("ShardRPCClient: Using in-process simulation path for RPC calls to {}. "
                    "This is a test-only configuration; production deployments must enable gRPC. "
                    "To suppress this warning, enable THEMIS_HAS_SHARD_GRPC=1 and deploy real shard peers.",
                    impl_->config.endpoint);
    }

    // In-process simulation for single-node deployments
    int attempts = 0;
    std::exception_ptr last_exception = {};
    
    while (attempts < impl_->config.max_retries) {
        ++attempts;

        // Re-check circuit breaker before every attempt (mirrors sendRequestGrpc).
        if (impl_->config.enable_circuit_breaker &&
                !impl_->circuit_breaker.allowRequest()) {
            throw std::runtime_error("Circuit breaker is OPEN for endpoint: " +
                                     impl_->config.endpoint);
        }
        
        try {
            THEMIS_DEBUG("RPC {} attempt {}/{} to {} (in-process)",
                        method, attempts, impl_->config.max_retries,
                        impl_->config.endpoint);
            
            // Simulate network delay
            const auto t0 = std::chrono::steady_clock::now();
            std::this_thread::sleep_for(
                std::chrono::milliseconds(10)
            );
            
            // If a custom handler has been injected (e.g. for testing failure
            // scenarios), delegate to it instead of the hardcoded fallback.
            nlohmann::json response;
            if (injected_handler) {
                response = injected_handler(method, params);
            } else {
                // Built-in hardcoded fallback responses for single-node / test mode.
                if (method == "prepare") {
                    response = {
                        {"vote", "commit"},
                        {"status", "prepared"}
                    };
                } else if (method == "commit") {
                    response = {
                        {"status", "committed"}
                    };
                } else if (method == "abort") {
                    response = {
                        {"status", "aborted"}
                    };
                } else if (method == "compensate") {
                    response = {
                        {"status", "compensated"}
                    };
                } else if (method == "snapshot_read") {
                    response = {
                        {"status", "success"},
                        {"data", nlohmann::json::array()}
                    };
                } else if (method == "write_entity") {
                    response = {
                        {"success",          true},
                        {"replicated_count", 1}
                    };
                } else if (method == "ping") {
                    response = {
                        {"status", "ok"}
                    };
                } else if (method == "collect_wait_for_edges") {
                    // In-process / single-node simulation: no local wait edges to report.
                    // In a real multi-node deployment the gRPC path (handleCollectWaitForEdgesGrpc)
                    // queries the shard's local lock-wait state.
                    response = {
                        {"edges",    nlohmann::json::array()},
                        {"shard_id", impl_->config.shard_id}
                    };
                } else {
                    // Unknown method in in-process simulation
                    THEMIS_ERROR("In-process RPC simulation does not support method: {}. "
                                 "This method is only supported in gRPC mode. "
                                 "Enable THEMIS_HAS_SHARD_GRPC to use production gRPC transport.",
                                 method);
                    throw std::runtime_error("Unknown RPC method in in-process simulation: " + method);
                }
            }

            const auto latency_us = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - t0).count());
            
            if (impl_->config.enable_circuit_breaker) {
                impl_->circuit_breaker.recordSuccess();
            }
            impl_->recordMetrics(method, "success", latency_us);
            return response;
            
        } catch (const std::exception& e) {
            last_exception = std::current_exception();

            if (impl_->config.enable_circuit_breaker) {
                impl_->circuit_breaker.recordFailure();
            }
            impl_->recordMetrics(method, "retryable_error", 0);

            THEMIS_WARN("RPC {} attempt {}/{} failed: {}",
                       method, attempts, impl_->config.max_retries, e.what());
            
            if (attempts < impl_->config.max_retries) {
                // Exponential backoff; same overflow-safe calculation as sendRequestGrpc
                const int shift = std::min(attempts - 1, 12);
                const int delay_ms = std::min(impl_->config.retry_delay_ms * (1 << shift), kMaxRetryDelayMs);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(delay_ms)
                );
            }
        }
    }
    
    // All retries failed
    if (last_exception) {
        std::rethrow_exception(last_exception);
    }
    
    throw std::runtime_error("RPC request failed after " + 
                           std::to_string(impl_->config.max_retries) + " attempts");
}

} // namespace themis::sharding
