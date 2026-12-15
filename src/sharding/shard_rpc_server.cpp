/**
 * @file shard_rpc_server.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/shard_rpc_server.h"
#include "sharding/raft_consensus.h"
#include "sharding/shard_transfer_store.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "core/production_mode.h"
#include "detail/tensor_fragment_stream_framer.h"
#include "shard_rpc_tls_validation.h"
#include "utils/logger.h"
#include "utils/file_utils.h"
#include <openssl/evp.h>
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <chrono>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>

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

namespace themis::sharding {


#if THEMIS_HAS_SHARD_GRPC

namespace {

struct AuthenticatedPeerIdentity {
    std::string property_name;
    std::vector<std::string> values;
};

std::optional<AuthenticatedPeerIdentity> getAuthenticatedPeerIdentity(
    grpc::ServerContext* context) {
    if (!context) {
        return std::nullopt;
    }

    const auto auth_context = context->auth_context();
    if (!auth_context || !auth_context->IsPeerAuthenticated()) {
        return std::nullopt;
    }

    const auto identity_property = auth_context->GetPeerIdentityPropertyName();
    if (identity_property.rfind("x509_", 0) != 0) {
        return std::nullopt;
    }

    const auto peer_identities = auth_context->GetPeerIdentity();
    if (peer_identities.empty()) {
        return std::nullopt;
    }

    AuthenticatedPeerIdentity identity;
    identity.property_name = identity_property;
    identity.values.reserve(peer_identities.size());
    for (const auto& peer_identity : peer_identities) {
        if (peer_identity.empty()) {
            return std::nullopt;
        }
        identity.values.emplace_back(peer_identity.data(), peer_identity.size());
    }
    return identity;
}

std::optional<std::string> resolveCoordinatorShardId(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<ShardRPCServer::CoordinatorIdentityBinding>& bindings) {
    std::optional<std::string> resolved_shard_id;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved_shard_id &&
                *resolved_shard_id != binding.coordinator_shard_id) {
                return std::nullopt;
            }
            resolved_shard_id = binding.coordinator_shard_id;
        }
    }
    return resolved_shard_id;
}

grpc::Status authorizeTerminalCoordinator(
    grpc::ServerContext* context,
    const std::vector<ShardRPCServer::CoordinatorIdentityBinding>& bindings,
    std::string& coordinator_shard_id) {
    const auto peer = getAuthenticatedPeerIdentity(context);
    if (!peer) {
        return {grpc::StatusCode::UNAUTHENTICATED,
                "terminal transaction RPC requires an authenticated X.509 shard identity"};
    }
    const auto resolved = resolveCoordinatorShardId(*peer, bindings);
    if (!resolved) {
        return {grpc::StatusCode::PERMISSION_DENIED,
                "authenticated X.509 identity is not configured for shard coordination"};
    }
    coordinator_shard_id = *resolved;
    return grpc::Status::OK;
}

std::optional<std::string> resolveRaftNodeId(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<ShardRPCServer::RaftIdentityBinding>& bindings) {
    std::optional<std::string> resolved_node_id;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved_node_id && *resolved_node_id != binding.node_id) {
                return std::nullopt;
            }
            resolved_node_id = binding.node_id;
        }
    }
    return resolved_node_id;
}

std::optional<std::string> resolveFragmentPrincipal(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<ShardRPCServer::Config::FragmentFetchIdentityBinding>& bindings) {
    std::optional<std::string> resolved_principal;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved_principal && *resolved_principal != binding.principal_id) {
                return std::nullopt;
            }
            resolved_principal = binding.principal_id;
        }
    }
    return resolved_principal;
}

std::optional<ShardRPCServer::Config::FragmentFetchIdentityBinding>
resolveFragmentIdentity(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<ShardRPCServer::Config::FragmentFetchIdentityBinding>& bindings) {
    std::optional<ShardRPCServer::Config::FragmentFetchIdentityBinding> resolved;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved &&
                (resolved->principal_id != binding.principal_id ||
                 resolved->tenant_id != binding.tenant_id)) {
                return std::nullopt;
            }
            resolved = binding;
        }
    }
    return resolved;
}

std::optional<ShardRPCServer::LoRAManifestReadIdentityBinding>
resolveLoRAManifestReadIdentity(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<ShardRPCServer::LoRAManifestReadIdentityBinding>& bindings) {
    std::optional<ShardRPCServer::LoRAManifestReadIdentityBinding> resolved;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved &&
                (resolved->shard_id != binding.shard_id ||
                 resolved->principal_id != binding.principal_id ||
                 resolved->tenant_id != binding.tenant_id)) {
                return std::nullopt;
            }
            resolved = binding;
        }
    }
    return resolved;
}

std::optional<ShardRPCServer::LoRAManifestPublishIdentityBinding>
resolveLoRAManifestPublishIdentity(
    const AuthenticatedPeerIdentity& peer_identity,
    const std::vector<
        ShardRPCServer::LoRAManifestPublishIdentityBinding>& bindings) {
    std::optional<ShardRPCServer::LoRAManifestPublishIdentityBinding> resolved;
    for (const auto& binding : bindings) {
        if (binding.property_name != peer_identity.property_name) {
            continue;
        }
        for (const auto& value : peer_identity.values) {
            if (binding.property_value != value) {
                continue;
            }
            if (resolved &&
                (resolved->owner_shard_id != binding.owner_shard_id ||
                 resolved->principal_id != binding.principal_id ||
                 resolved->tenant_id != binding.tenant_id ||
                 resolved->proposer_node_id != binding.proposer_node_id ||
                 resolved->base_model_sha256 != binding.base_model_sha256)) {
                return std::nullopt;
            }
            resolved = binding;
        }
    }
    return resolved;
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

} // namespace

class ShardServiceImpl final : public themis::sharding::proto::ShardService::Service {
public:
    /**
     * @brief Shard Service Impl.
     * @param[in,out] handler Input/output parameter.
     * @return Return value.
     */
    ShardServiceImpl(
        ShardRPCServer::RequestHandler* handler,
        std::vector<ShardRPCServer::CoordinatorIdentityBinding> identity_bindings,
        std::shared_ptr<ShardTransferStore> transfer_store,
        std::vector<ShardRPCServer::CoordinatorIdentityBinding> transfer_bindings,
        std::string tensor_fragment_shard_id,
        ShardRPCServer::Config::TensorFragmentReader tensor_fragment_reader,
        ShardRPCServer::Config::TensorFragmentStreamReader
            tensor_fragment_stream_reader,
        ShardRPCServer::Config::TensorArtifactCatalogReader
            tensor_artifact_catalog_reader,
        std::vector<ShardRPCServer::Config::FragmentFetchIdentityBinding>
            tensor_fragment_identity_bindings,
        uint64_t max_tensor_fragment_bytes,
        uint32_t tensor_fragment_chunk_bytes,
        uint32_t tensor_fragment_max_deadline_ms,
        std::function<std::shared_ptr<themisdb::sharding::RaftConsensus>(
            const std::string&)> raft_group_resolver,
        std::vector<ShardRPCServer::RaftIdentityBinding> raft_identity_bindings,
        std::function<std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine>(
            const std::string&)> lora_manifest_state_machine_resolver,
        std::vector<ShardRPCServer::LoRAManifestReadIdentityBinding>
            lora_manifest_read_identity_bindings,
        std::vector<ShardRPCServer::LoRAManifestPublishIdentityBinding>
            lora_manifest_publish_identity_bindings,
        std::function<ShardRPCServer::LoRAManifestPublishResult(
            const std::string&,
            const nlohmann::json&,
            std::chrono::milliseconds)> lora_manifest_owner_publish_handler,
        std::function<std::shared_ptr<themisdb::sharding::RaftSnapshotManager>(
            const std::string&)> raft_snapshot_manager_resolver,
        ShardRPCServer::Config::RaftSnapshotInstallHandler
            raft_snapshot_install_handler,
        uint64_t max_raft_snapshot_bytes,
        uint32_t raft_snapshot_max_deadline_ms)
        : handler_(handler),
          identity_bindings_(std::move(identity_bindings)),
          transfer_store_(std::move(transfer_store)),
          transfer_bindings_(std::move(transfer_bindings)),
          tensor_fragment_shard_id_(std::move(tensor_fragment_shard_id)),
          tensor_fragment_reader_(std::move(tensor_fragment_reader)),
          tensor_fragment_stream_reader_(
              std::move(tensor_fragment_stream_reader)),
          tensor_artifact_catalog_reader_(
              std::move(tensor_artifact_catalog_reader)),
          tensor_fragment_identity_bindings_(
              std::move(tensor_fragment_identity_bindings)),
          max_tensor_fragment_bytes_(max_tensor_fragment_bytes),
          tensor_fragment_chunk_bytes_(tensor_fragment_chunk_bytes),
          tensor_fragment_max_deadline_ms_(tensor_fragment_max_deadline_ms),
          raft_group_resolver_(std::move(raft_group_resolver)),
          raft_identity_bindings_(std::move(raft_identity_bindings)),
          lora_manifest_state_machine_resolver_(
              std::move(lora_manifest_state_machine_resolver)),
          lora_manifest_read_identity_bindings_(
              std::move(lora_manifest_read_identity_bindings)),
          lora_manifest_publish_identity_bindings_(
              std::move(lora_manifest_publish_identity_bindings)),
          lora_manifest_owner_publish_handler_(
              std::move(lora_manifest_owner_publish_handler)),
          raft_snapshot_manager_resolver_(
              std::move(raft_snapshot_manager_resolver)),
          raft_snapshot_install_handler_(
              std::move(raft_snapshot_install_handler)),
          max_raft_snapshot_bytes_(max_raft_snapshot_bytes),
          raft_snapshot_max_deadline_ms_(raft_snapshot_max_deadline_ms) {}

    grpc::Status PrepareShardTransfer(
        grpc::ServerContext* context, const proto::ShardTransferManifest* request,
        proto::ShardTransferCheckpoint* response) override {
        return withTransferPrincipal(context, [&](const std::string& principal) {
            ShardTransferManifest manifest;
            manifest.id = request->migration_id();
            manifest.source = request->source_shard();
            manifest.target = request->target_shard();
            manifest.range_start = request->range_start();
            manifest.range_end = request->range_end();
            manifest.epoch = request->topology_epoch();
            manifest.watermark = request->snapshot_watermark();
            manifest.chunks = request->chunks();
            manifest.bytes = request->bytes();
            manifest.sha256 = request->sha256();
            response->set_next_chunk(transfer_store_->prepare(manifest, principal));
            return grpc::Status::OK;
        });
    }

    grpc::Status StreamShardTransfer(
        grpc::ServerContext* context,
        grpc::ServerReaderWriter<proto::ShardTransferCheckpoint, proto::ShardTransferChunk>* stream) override {
        return withTransferPrincipal(context, [&](const std::string& principal) {
            proto::ShardTransferChunk chunk;
            std::optional<std::string> id;
            // Bound replay traffic independently of staged bytes and manifest size.
            constexpr unsigned max_frames = 256;
            for (unsigned frames = 0; stream->Read(&chunk); ++frames) {
                if (context->IsCancelled()) {
                    return grpc::Status(grpc::StatusCode::CANCELLED, "transfer interrupted");
                }
                if (frames == max_frames || chunk.payload().size() > ShardTransferStore::kMaxChunkBytes ||
                    (id && *id != chunk.migration_id())) {
                    return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "invalid transfer stream frame");
                }
                if (!id) {
                    id = chunk.migration_id();
                }
                proto::ShardTransferCheckpoint ack;
                ack.set_next_chunk(transfer_store_->append(
                    *id, principal, chunk.index(), chunk.payload(), chunk.sha256()));
                if (!stream->Write(ack)) {
                    return grpc::Status(grpc::StatusCode::CANCELLED, "checkpoint delivery interrupted");
                }
            }
            return context->IsCancelled()
                ? grpc::Status(grpc::StatusCode::CANCELLED, "transfer interrupted")
                : grpc::Status::OK;
        });
    }

    grpc::Status VerifyShardTransfer(
        grpc::ServerContext* context, const proto::ShardTransferId* request,
        proto::ShardTransferVerified* response) override {
        return withTransferPrincipal(context, [&](const std::string& principal) {
            transfer_store_->verify(request->migration_id(), principal);
            response->set_verified(true);
            return grpc::Status::OK;
        });
    }

    grpc::Status AbortShardTransfer(
        grpc::ServerContext* context, const proto::ShardTransferId* request,
        proto::ShardTransferAborted* response) override {
        return withTransferPrincipal(context, [&](const std::string& principal) {
            transfer_store_->abort(request->migration_id(), principal);
            response->set_aborted(true);
            return grpc::Status::OK;
        });
    }

    grpc::Status FetchTensorFragment(
        grpc::ServerContext* context,
        const proto::FetchTensorFragmentRequest* request,
        grpc::ServerWriter<proto::FetchTensorFragmentChunk>* writer) override {
        return withFragmentPrincipal(
            context,
            [&](const ShardRPCServer::Config::FragmentFetchIdentityBinding&
                    identity) {
            if (request->shard_id() != tensor_fragment_shard_id_) {
                return grpc::Status(grpc::StatusCode::PERMISSION_DENIED,
                                    "requested shard is not served by this endpoint");
            }
            if (request->artifact_id().empty() ||
                request->correlation_id().size() > 256 ||
                request->max_bytes() == 0 ||
                request->max_bytes() > max_tensor_fragment_bytes_) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "invalid tensor fragment request bounds");
            }

            if (tensor_fragment_stream_reader_) {
                std::optional<TensorFragmentStreamSource> source;
                try {
                    source = tensor_fragment_stream_reader_(
                        identity.principal_id, identity.tenant_id,
                        tensor_fragment_shard_id_,
                        request->artifact_id(), request->max_bytes());
                } catch (const std::invalid_argument&) {
                    return grpc::Status(
                        grpc::StatusCode::INVALID_ARGUMENT,
                        "invalid tensor fragment request");
                } catch (const std::exception& error) {
                    THEMIS_ERROR(
                        "Tensor fragment streaming source failed: {}",
                        error.what());
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "tensor fragment storage read failed");
                } catch (...) {
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "tensor fragment storage read failed");
                }
                if (!source) {
                    return grpc::Status(
                        grpc::StatusCode::NOT_FOUND,
                        "tensor fragment not found");
                }
                if (source->size_bytes > request->max_bytes() ||
                    source->size_bytes > max_tensor_fragment_bytes_) {
                    return grpc::Status(
                        grpc::StatusCode::RESOURCE_EXHAUSTED,
                        "tensor fragment exceeds the requested limit");
                }
                if (!isLowercaseSha256(source->sha256) || !source->stream) {
                    return grpc::Status(
                        grpc::StatusCode::FAILED_PRECONDITION,
                        "storage reader returned invalid stream metadata");
                }

                uint64_t sequence = 0;
                bool interrupted = false;
                bool exceeded_frame_limit = false;
                try {
                    detail::TensorFragmentStreamFramer framer(
                        source->size_bytes, tensor_fragment_chunk_bytes_);
                    const auto emit =
                        [&](std::span<const char> bytes, bool final) {
                            if (context->IsCancelled()) {
                                interrupted = true;
                                throw std::runtime_error(
                                    "tensor fragment stream cancelled");
                            }
                            if (sequence >= 4096) {
                                exceeded_frame_limit = true;
                                throw std::length_error(
                                    "tensor fragment stream exceeds frame limit");
                            }
                            proto::FetchTensorFragmentChunk frame;
                            frame.set_shard_id(tensor_fragment_shard_id_);
                            frame.set_artifact_id(request->artifact_id());
                            frame.set_correlation_id(request->correlation_id());
                            frame.set_sequence(sequence++);
                            frame.set_total_size_bytes(source->size_bytes);
                            frame.set_content_sha256(source->sha256);
                            frame.set_is_final(final);
                            if (!bytes.empty()) {
                                frame.set_payload(bytes.data(), bytes.size());
                            }
                            if (!writer->Write(frame)) {
                                interrupted = true;
                                throw std::runtime_error(
                                    "tensor fragment stream interrupted");
                            }
                        };
                    TensorFragmentStreamControl control;
                    const auto system_deadline = context->deadline();
                    if (system_deadline !=
                            std::chrono::system_clock::time_point::max()) {
                        control.deadline =
                            std::chrono::steady_clock::now() +
                            std::chrono::ceil<
                                std::chrono::steady_clock::duration>(
                                system_deadline -
                                std::chrono::system_clock::now());
                    }
                    source->stream(
                        control,
                        [&](std::span<const char> bytes) {
                            if (context->IsCancelled()) {
                                interrupted = true;
                                throw std::runtime_error(
                                    "tensor fragment stream cancelled");
                            }
                            framer.append(bytes, emit);
                        });
                    framer.finish(emit);
                } catch (const std::exception& error) {
                    if (interrupted || context->IsCancelled()) {
                        return grpc::Status(
                            grpc::StatusCode::CANCELLED,
                            "tensor fragment stream interrupted");
                    }
                    if (exceeded_frame_limit) {
                        return grpc::Status(
                            grpc::StatusCode::RESOURCE_EXHAUSTED,
                            "tensor fragment stream exceeds frame limit");
                    }
                    THEMIS_ERROR(
                        "Tensor fragment stream source failed: {}", error.what());
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "tensor fragment storage read failed");
                } catch (...) {
                    if (interrupted || context->IsCancelled()) {
                        return grpc::Status(
                            grpc::StatusCode::CANCELLED,
                            "tensor fragment stream interrupted");
                    }
                    if (exceeded_frame_limit) {
                        return grpc::Status(
                            grpc::StatusCode::RESOURCE_EXHAUSTED,
                            "tensor fragment stream exceeds frame limit");
                    }
                    return grpc::Status(
                        grpc::StatusCode::INTERNAL,
                        "tensor fragment storage read failed");
                }
                return grpc::Status::OK;
            }

            std::optional<TensorFragmentPayload> payload;
            try {
                payload = tensor_fragment_reader_(
                    identity.principal_id, tensor_fragment_shard_id_,
                    request->artifact_id(),
                    request->max_bytes());
            } catch (const std::invalid_argument&) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "invalid tensor fragment request");
            } catch (const std::exception& error) {
                THEMIS_ERROR("Tensor fragment storage reader failed: {}", error.what());
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "tensor fragment storage read failed");
            } catch (...) {
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "tensor fragment storage read failed");
            }
            if (!payload) {
                return grpc::Status(grpc::StatusCode::NOT_FOUND,
                                    "tensor fragment not found");
            }
            if (payload->bytes.size() > request->max_bytes() ||
                payload->bytes.size() > max_tensor_fragment_bytes_) {
                return grpc::Status(grpc::StatusCode::RESOURCE_EXHAUSTED,
                                    "tensor fragment exceeds the requested limit");
            }
            if (!isLowercaseSha256(payload->sha256)) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "storage reader returned an invalid SHA-256 digest");
            }

            const auto total_size = static_cast<uint64_t>(payload->bytes.size());
            const auto frame_count = total_size == 0
                ? 1
                : 1 + (total_size - 1) / tensor_fragment_chunk_bytes_;
            uint64_t offset = 0;
            for (uint64_t sequence = 0; sequence < frame_count; ++sequence) {
                if (context->IsCancelled()) {
                    return grpc::Status(grpc::StatusCode::CANCELLED,
                                        "tensor fragment stream cancelled");
                }
                const auto frame_size = static_cast<std::size_t>(
                    std::min<uint64_t>(tensor_fragment_chunk_bytes_,
                                       total_size - offset));
                proto::FetchTensorFragmentChunk frame;
                frame.set_shard_id(tensor_fragment_shard_id_);
                frame.set_artifact_id(request->artifact_id());
                frame.set_correlation_id(request->correlation_id());
                frame.set_sequence(sequence);
                frame.set_total_size_bytes(total_size);
                frame.set_content_sha256(payload->sha256);
                frame.set_is_final(sequence + 1 == frame_count);
                if (frame_size == 0) {
                    frame.set_payload("", 0);
                } else {
                    frame.set_payload(
                        reinterpret_cast<const char*>(payload->bytes.data() + offset),
                        frame_size);
                }
                if (!writer->Write(frame)) {
                    return grpc::Status(grpc::StatusCode::CANCELLED,
                                        "tensor fragment stream interrupted");
                }
                offset += frame_size;
            }
            return grpc::Status::OK;
        });
    }

    grpc::Status ListTensorArtifacts(
        grpc::ServerContext* context,
        const proto::ListTensorArtifactsRequest* request,
        proto::ListTensorArtifactsResponse* response) override {
        return withFragmentIdentity(context, [&](const auto& identity) {
            if (request->shard_id() != tensor_fragment_shard_id_) {
                return grpc::Status(grpc::StatusCode::PERMISSION_DENIED,
                                    "requested shard is not served by this endpoint");
            }
            if (request->correlation_id().size() > 256 ||
                request->max_age_ms() == 0 ||
                request->max_age_ms() > kMaxTensorArtifactCatalogAgeMs ||
                request->page_size() == 0 ||
                request->page_size() > kMaxTensorArtifactCatalogPageSize ||
                request->after_artifact_id().size() > 1024) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "invalid tensor artifact catalog request bounds");
            }
            const auto now = std::chrono::system_clock::now();
            const auto now_unix_ms = std::chrono::duration_cast<
                std::chrono::milliseconds>(now.time_since_epoch()).count();
            if (now_unix_ms <= 0) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                    "server clock cannot establish artifact freshness");
            }

            try {
                const auto page = tensor_artifact_catalog_reader_(
                    identity.principal_id, identity.tenant_id,
                    tensor_fragment_shard_id_,
                    static_cast<uint64_t>(now_unix_ms),
                    request->max_age_ms(), request->page_size(),
                    request->after_artifact_id());
                if (page.entries.size() > request->page_size() ||
                    page.next_after_artifact_id.size() > 1024 ||
                    (!page.next_after_artifact_id.empty() &&
                     page.next_after_artifact_id <= request->after_artifact_id())) {
                    return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                        "catalog reader returned an invalid page");
                }
                std::string previous = request->after_artifact_id();
                for (const auto& entry : page.entries) {
                    if (entry.artifact_id.empty() ||
                        entry.artifact_id.size() > 1024 ||
                        entry.artifact_id <= previous ||
                        entry.tenant_id != identity.tenant_id ||
                        entry.published_at_unix_ms == 0 ||
                        entry.published_at_unix_ms > static_cast<uint64_t>(now_unix_ms) ||
                        static_cast<uint64_t>(now_unix_ms) -
                                entry.published_at_unix_ms >
                            request->max_age_ms()) {
                        return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                            "catalog reader returned invalid or stale metadata");
                    }
                    auto* output = response->add_entries();
                    output->set_artifact_id(entry.artifact_id);
                    output->set_tenant_id(entry.tenant_id);
                    output->set_published_at_unix_ms(entry.published_at_unix_ms);
                    previous = entry.artifact_id;
                }
                if (!page.next_after_artifact_id.empty() &&
                    !page.entries.empty() &&
                    page.next_after_artifact_id < page.entries.back().artifact_id) {
                    return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                        "catalog reader returned a regressing cursor");
                }
                response->set_shard_id(tensor_fragment_shard_id_);
                response->set_correlation_id(request->correlation_id());
                response->set_next_after_artifact_id(page.next_after_artifact_id);
                return grpc::Status::OK;
            } catch (const std::invalid_argument&) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                    "invalid tensor artifact catalog request");
            } catch (const std::exception& error) {
                THEMIS_ERROR("Tensor artifact catalog reader failed: {}", error.what());
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "tensor artifact catalog read failed");
            } catch (...) {
                return grpc::Status(grpc::StatusCode::INTERNAL,
                                    "tensor artifact catalog read failed");
            }
        });
    }

    grpc::Status GetLoRAManifestState(
        grpc::ServerContext* context,
        const proto::GetLoRAManifestStateRequest* request,
        proto::GetLoRAManifestStateResponse* response) override {
        const auto now = std::chrono::system_clock::now();
        if (!context || context->deadline() <= now ||
            context->deadline() > now + std::chrono::seconds(5)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest-state deadline is missing or exceeds five seconds"};
        }
        if (request->shard_id().empty() || request->shard_id().size() > 256) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest-state shard_id is invalid"};
        }

        const auto peer = getAuthenticatedPeerIdentity(context);
        if (!peer) {
            return {grpc::StatusCode::UNAUTHENTICATED,
                    "manifest-state read requires an authenticated X.509 peer"};
        }
        const auto identity = resolveLoRAManifestReadIdentity(
            *peer, lora_manifest_read_identity_bindings_);
        if (!identity || identity->principal_id.empty()) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "authenticated identity has no manifest-read binding"};
        }
        if (identity->shard_id != request->shard_id()) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "authenticated identity is not permitted to read this shard"};
        }
        if (!raft_group_resolver_ ||
            !lora_manifest_state_machine_resolver_) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "manifest-state resolver is not configured"};
        }

        try {
            const auto raft = raft_group_resolver_(request->shard_id());
            const auto state_machine =
                lora_manifest_state_machine_resolver_(request->shard_id());
            if (!raft || !state_machine) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "manifest state machine or local Raft group is unavailable"};
            }

            const auto projection = state_machine->readProjection();
            if (projection.status !=
                themis::llm::lora::AdapterManifestStateMachine::Status::READY) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "durable manifest projection is not READY"};
            }
            if (!projection.projection.is_object() ||
                !projection.projection.contains("shard_id") ||
                !projection.projection["shard_id"].is_string() ||
                projection.projection["shard_id"].get<std::string>() !=
                    request->shard_id() ||
                !projection.projection.contains("cursor") ||
                !projection.projection["cursor"].is_object()) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "durable manifest projection identity or cursor is invalid"};
            }
            const auto& cursor_json = projection.projection["cursor"];
            if (!cursor_json.contains("index") ||
                !isNonNegativeJsonInteger(cursor_json["index"]) ||
                !cursor_json.contains("term") ||
                !isNonNegativeJsonInteger(cursor_json["term"]) ||
                cursor_json["index"].get<uint64_t>() != projection.cursor.index ||
                cursor_json["term"].get<uint64_t>() != projection.cursor.term ||
                ((projection.cursor.index == 0) !=
                 (projection.cursor.term == 0))) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "durable manifest projection cursor is invalid"};
            }

            const auto& log = raft->getRaftState().getLog();
            const auto first_commit_index = log.getCommitIndexChecked();
            if (!first_commit_index ||
                projection.cursor.index != *first_commit_index) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "manifest applied cursor is not at the current commit index"};
            }
            if (projection.cursor.index != 0) {
                const auto snapshot_index = log.getSnapshotIndex();
                uint64_t committed_term = 0;
                if (projection.cursor.index == snapshot_index) {
                    committed_term = log.getSnapshotTerm();
                } else if (projection.cursor.index > snapshot_index) {
                    const auto committed_entry =
                        log.getEntry(projection.cursor.index);
                    if (committed_entry) {
                        committed_term = committed_entry->term;
                    }
                }
                if (committed_term == 0 ||
                    committed_term != projection.cursor.term) {
                    return {grpc::StatusCode::FAILED_PRECONDITION,
                            "manifest cursor term does not match the local Raft boundary"};
                }
            }

            auto tenant_projection = projection.projection;
            for (auto alias_it = tenant_projection["aliases"].begin();
                 alias_it != tenant_projection["aliases"].end();) {
                if (!alias_it.value().is_object() ||
                    alias_it.value().value("tenant_id", "") !=
                        identity->tenant_id) {
                    alias_it = tenant_projection["aliases"].erase(alias_it);
                } else {
                    ++alias_it;
                }
            }
            tenant_projection["dedup"] = nlohmann::json::object();
            tenant_projection["outcomes"] = nlohmann::json::array();
            const auto canonical_projection = tenant_projection.dump();
            constexpr std::size_t kMaxManifestProjectionBytes = 16U * 1024U * 1024U;
            if (canonical_projection.empty() ||
                canonical_projection.size() > kMaxManifestProjectionBytes) {
                return {grpc::StatusCode::RESOURCE_EXHAUSTED,
                        "manifest projection exceeds the response limit"};
            }
            const auto projection_digest = sha256Hex(canonical_projection);
            const auto final_commit_index = log.getCommitIndexChecked();
            if (!final_commit_index ||
                *final_commit_index != *first_commit_index) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "Raft commit index advanced while reading the manifest projection"};
            }

            response->set_shard_id(request->shard_id());
            response->set_cursor_index(projection.cursor.index);
            response->set_cursor_term(projection.cursor.term);
            response->set_canonical_projection(canonical_projection);
            response->set_projection_sha256(projection_digest);
            return grpc::Status::OK;
        } catch (const std::exception& error) {
            THEMIS_ERROR("LoRA manifest-state RPC failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL,
                    "manifest-state read failed"};
        } catch (...) {
            return {grpc::StatusCode::INTERNAL,
                    "manifest-state read failed"};
        }
    }

    grpc::Status PublishLoRAManifest(
        grpc::ServerContext* context,
        const proto::PublishLoRAManifestRequest* request,
        proto::PublishLoRAManifestResponse* response) override {
        const auto now = std::chrono::system_clock::now();
        if (!context || context->deadline() <= now ||
            context->deadline() > now + std::chrono::seconds(5)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest publish deadline is missing or exceeds five seconds"};
        }
        if (!request || !response ||
            request->shard_id().empty() ||
            request->shard_id().size() > 256 ||
            request->tenant_id().empty() ||
            request->tenant_id().size() > 256 ||
            request->proposer_node_id().empty() ||
            request->proposer_node_id().size() > 256 ||
            !isLowercaseSha256(request->base_model_sha256()) ||
            request->request_id().empty() ||
            request->request_id().size() > 256 ||
            request->correlation_id().size() > 256 ||
            request->canonical_payload().empty() ||
            request->canonical_payload().size() > 16U * 1024U * 1024U) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest publish request fields are invalid"};
        }

        const auto peer = getAuthenticatedPeerIdentity(context);
        if (!peer) {
            return {grpc::StatusCode::UNAUTHENTICATED,
                    "manifest publish requires an authenticated X.509 peer"};
        }
        const auto identity = resolveLoRAManifestPublishIdentity(
            *peer, lora_manifest_publish_identity_bindings_);
        if (!identity || identity->principal_id.empty()) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "authenticated identity has no manifest-publish binding"};
        }
        if (identity->owner_shard_id != request->shard_id() ||
            identity->tenant_id != request->tenant_id() ||
            identity->proposer_node_id != request->proposer_node_id() ||
            identity->base_model_sha256 != request->base_model_sha256()) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "manifest publish metadata is not bound to the authenticated owner"};
        }
        if (!lora_manifest_owner_publish_handler_) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "manifest owner-publish handler is not configured"};
        }

        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(request->canonical_payload());
        } catch (const std::exception&) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest publish canonical payload is not valid JSON"};
        }
        if (!payload.is_object() ||
            payload.dump() != request->canonical_payload() ||
            payload.value("schema", "") != "themisdb.lora.manifest.v1" ||
            payload.value("op", "") != "publish" ||
            payload.value("shard_id", "") != request->shard_id() ||
            payload.value("tenant_id", "") != request->tenant_id() ||
            payload.value("proposer_node_id", "") !=
                request->proposer_node_id() ||
            payload.value("request_id", "") != request->request_id() ||
            !payload.contains("base_model") ||
            !payload["base_model"].is_object() ||
            payload["base_model"].value("gguf_sha256", "") !=
                request->base_model_sha256()) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "manifest publish canonical payload or metadata mismatch"};
        }

        try {
            const auto remaining_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    context->deadline() - now).count();
            const auto result = lora_manifest_owner_publish_handler_(
                request->shard_id(), payload,
                std::chrono::milliseconds{
                    std::min<std::int64_t>(5000, remaining_ms)});
            response->set_shard_id(request->shard_id());
            response->set_request_id(request->request_id());
            response->set_applied(result.applied);
            response->set_raft_index(result.raft_index);
            response->set_raft_term(result.raft_term);
            response->set_error(result.error);
            response->set_correlation_id(request->correlation_id());
            if (result.applied) {
                if (!result.projection.is_object()) {
                    return {grpc::StatusCode::INTERNAL,
                            "manifest owner-publish returned an invalid projection"};
                }
                auto tenant_projection = result.projection;
                if (!tenant_projection.contains("aliases") ||
                    !tenant_projection["aliases"].is_object()) {
                    return {grpc::StatusCode::INTERNAL,
                            "manifest owner-publish projection aliases are invalid"};
                }
                for (auto alias_it =
                         tenant_projection["aliases"].begin();
                     alias_it !=
                         tenant_projection["aliases"].end();) {
                    if (!alias_it.value().is_object() ||
                        alias_it.value().value("tenant_id", "") !=
                            identity->tenant_id) {
                        alias_it =
                            tenant_projection["aliases"].erase(
                                alias_it);
                    } else {
                        ++alias_it;
                    }
                }
                tenant_projection["dedup"] =
                    nlohmann::json::object();
                tenant_projection["outcomes"] =
                    nlohmann::json::array();
                const auto canonical_projection =
                    tenant_projection.dump();
                if (canonical_projection.empty() ||
                    canonical_projection.size() > 16U * 1024U * 1024U) {
                    return {grpc::StatusCode::INTERNAL,
                            "manifest owner-publish projection exceeds the limit"};
                }
                response->set_canonical_projection(canonical_projection);
                response->set_projection_sha256(
                    sha256Hex(canonical_projection));
            }
            return grpc::Status::OK;
        } catch (const std::exception& error) {
            THEMIS_ERROR(
                "LoRA manifest owner-publish RPC failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL,
                    "manifest owner-publish failed"};
        } catch (...) {
            return {grpc::StatusCode::INTERNAL,
                    "manifest owner-publish failed"};
        }
    }

    /**
     * @brief Called once Impl is constructed so we can serve shard identity.
     * @param[in] address Input parameter.
     * @details Implements setImplRef without additional internal calls.
     */
    void setImplRef(const std::string& address) {
        listen_address_ = address;
    }
    
    grpc::Status PrepareTransaction(
        grpc::ServerContext* context,
        const themis::sharding::proto::PrepareRequest* request,
        themis::sharding::proto::PrepareResponse* response
    ) override {
        if (!handler_) {
            return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, "No request handler configured");
        }

        const auto peer_identity = getAuthenticatedPeerIdentity(context);
        if (!peer_identity) {
            return grpc::Status(
                grpc::StatusCode::UNAUTHENTICATED,
                "PREPARE requires an authenticated X.509 shard identity");
        }
        const auto coordinator_shard_id =
            resolveCoordinatorShardId(*peer_identity, identity_bindings_);
        if (!coordinator_shard_id) {
            return grpc::Status(
                grpc::StatusCode::PERMISSION_DENIED,
                "authenticated X.509 identity is not configured for shard coordination");
        }
        if (*coordinator_shard_id != request->coordinator_shard_id()) {
            THEMIS_WARN(
                "gRPC PrepareTransaction rejected coordinator identity mismatch: "
                "authenticated={}, claimed={}",
                *coordinator_shard_id,
                request->coordinator_shard_id());
            return grpc::Status(
                grpc::StatusCode::PERMISSION_DENIED,
                "coordinator identity does not match authenticated peer");
        }
        
        THEMIS_DEBUG("gRPC PrepareTransaction: txn_id={}", request->transaction_id());
        
        try {
            bool vote_commit = handler_->onPrepare(
                request->transaction_id(),
                request->coordinator_shard_id(),
                request->transaction_data()
            );
            
            response->set_vote_commit(vote_commit);
            
            return grpc::Status::OK;
            
        } catch (const std::exception& e) {
            THEMIS_ERROR("PrepareTransaction failed: {}", e.what());
            response->set_vote_commit(false);
            response->set_error(e.what());
            return grpc::Status(grpc::StatusCode::INTERNAL, e.what());
        }
    }
    
    grpc::Status CommitTransaction(
        grpc::ServerContext*,
        const themis::sharding::proto::CommitRequest*,
        themis::sharding::proto::CommitResponse*
    ) override {
        // Retained RPC name is intentionally disabled. Timestamped 2PC must use
        // CommitTransactionV2 so an old server returns UNIMPLEMENTED instead of
        // ignoring the timestamp field and applying a locally generated value.
        return grpc::Status(
            grpc::StatusCode::UNIMPLEMENTED,
            "timestamped 2PC requires CommitTransactionV2");
    }

    grpc::Status CommitTransactionV2(
        grpc::ServerContext* context,
        const themis::sharding::proto::CommitRequest* request,
        themis::sharding::proto::CommitResponse* response
    ) override {
        if (!handler_) {
            return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, "No request handler configured");
        }
        std::string coordinator_shard_id;
        const auto authorization = authorizeTerminalCoordinator(
            context, identity_bindings_, coordinator_shard_id);
        if (!authorization.ok()) {
            return authorization;
        }
        if (request->coordinator_shard_id() != coordinator_shard_id) {
            return grpc::Status(grpc::StatusCode::PERMISSION_DENIED,
                                "claimed coordinator identity does not match authenticated peer");
        }
        if (request->commit_timestamp_ns() <= 0) {
            response->set_success(false);
            return grpc::Status(
                grpc::StatusCode::INVALID_ARGUMENT,
                "COMMIT requires a positive durable decision timestamp");
        }
        
        THEMIS_DEBUG("gRPC CommitTransactionV2: txn_id={}", request->transaction_id());
        
        try {
            bool success = handler_->onCommitFromCoordinator(
                request->transaction_id(), coordinator_shard_id,
                request->commit_timestamp_ns());
            response->set_success(success);
            
            return grpc::Status::OK;
            
        } catch (const std::exception& e) {
            THEMIS_ERROR("CommitTransactionV2 failed: {}", e.what());
            response->set_success(false);
            response->set_error(e.what());
            return grpc::Status(grpc::StatusCode::INTERNAL, e.what());
        }
    }
    
    grpc::Status AbortTransaction(
        grpc::ServerContext* context,
        const themis::sharding::proto::AbortRequest* request,
        themis::sharding::proto::AbortResponse* response
    ) override {
        if (!handler_) {
            return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, "No request handler configured");
        }
        std::string coordinator_shard_id;
        const auto authorization = authorizeTerminalCoordinator(
            context, identity_bindings_, coordinator_shard_id);
        if (!authorization.ok()) {
            return authorization;
        }
        if (request->coordinator_shard_id() != coordinator_shard_id) {
            return grpc::Status(grpc::StatusCode::PERMISSION_DENIED,
                                "claimed coordinator identity does not match authenticated peer");
        }
        
        THEMIS_DEBUG("gRPC AbortTransaction: txn_id={}", request->transaction_id());
        
        try {
            bool success = handler_->onAbortFromCoordinator(
                request->transaction_id(), coordinator_shard_id);
            response->set_success(success);
            
            return grpc::Status::OK;
            
        } catch (const std::exception& e) {
            THEMIS_ERROR("AbortTransaction failed: {}", e.what());
            response->set_success(false);
            return grpc::Status(grpc::StatusCode::INTERNAL, e.what());
        }
    }
    
    grpc::Status HealthCheck(
        grpc::ServerContext* context,
        const themis::sharding::proto::HealthRequest* request,
        themis::sharding::proto::HealthResponse* response
    ) override {
        THEMIS_DEBUG("gRPC HealthCheck");
        
        if (handler_) {
            auto health_info = handler_->onHealthCheck();
            response->set_status(health_info.is_healthy ? "healthy" : "unhealthy");
            response->set_version(health_info.version);
            response->set_uptime_seconds(health_info.uptime_seconds);
        } else {
            response->set_status("healthy");
            // Use compile-time version string
#ifdef THEMIS_VERSION_STRING
            response->set_version(THEMIS_VERSION_STRING);
#else
            response->set_version("unknown");
#endif
            response->set_uptime_seconds(0);
        }
        
        return grpc::Status::OK;
    }

    grpc::Status RequestVote(
        grpc::ServerContext* context,
        const proto::RaftVoteRequestProto* request,
        proto::RaftVoteResponseProto* response) override {
        if (!hasBoundedRaftDeadline(context)) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "Raft RPC requires a deadline of at most five seconds"};
        }
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
        const auto status = validateRaftPeer(context, request->raft_group_id(),
                                             request->candidate_id(), raft);
        if (!status.ok()) {
            return status;
        }
        if (request->raft_group_id().empty() || request->candidate_id().empty()) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "Raft group and candidate IDs are required"};
        }
        try {
            const auto result = raft->getRaftState().handleVoteRequest(
                {request->candidate_id(), request->term(),
                 request->last_log_index(), request->last_log_term()});
            response->set_voter_id(result.voter_id);
            response->set_term(result.term);
            response->set_vote_granted(result.vote_granted);
            response->set_reason(result.reason);
            return grpc::Status::OK;
        } catch (const std::exception& error) {
            THEMIS_ERROR("Raft vote handler failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL, "Raft vote handler failed"};
        }
    }

    grpc::Status AppendEntries(
        grpc::ServerContext* context,
        const proto::RaftAppendEntriesRequestProto* request,
        proto::RaftAppendEntriesResponseProto* response) override {
        if (!hasBoundedRaftDeadline(context)) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "Raft RPC requires a deadline of at most five seconds"};
        }
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
        const auto status = validateRaftPeer(context, request->raft_group_id(),
                                             request->leader_id(), raft);
        if (!status.ok()) {
            return status;
        }
        if (request->raft_group_id().empty() || request->leader_id().empty()) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "Raft group and leader IDs are required"};
        }
        if (static_cast<std::size_t>(request->entries_size()) >
            themisdb::sharding::RaftAppendEntriesLimits::max_entries_per_rpc) {
            return {grpc::StatusCode::RESOURCE_EXHAUSTED, "too many Raft log entries"};
        }

        try {
            themisdb::sharding::AppendEntriesRequest append;
            append.term = request->term();
            append.leader_id = request->leader_id();
            append.prev_log_index = request->prev_log_index();
            append.prev_log_term = request->prev_log_term();
            append.leader_commit = request->leader_commit();
            append.entries.reserve(static_cast<std::size_t>(request->entries_size()));
            std::size_t payload_bytes = 0;
            for (const auto& entry : request->entries()) {
                if (entry.command().size() >
                        themisdb::sharding::RaftAppendEntriesLimits::max_command_bytes ||
                    payload_bytes >
                        themisdb::sharding::RaftAppendEntriesLimits::max_payload_bytes -
                            entry.command().size()) {
                    return {grpc::StatusCode::RESOURCE_EXHAUSTED,
                            "Raft AppendEntries exceeds the payload size limit"};
                }
                payload_bytes += entry.command().size();
                append.entries.emplace_back(entry.term(), entry.index(), entry.command(),
                                            entry.timestamp_ns());
            }
            const auto result = raft->getRaftState().handleAppendEntries(append);
            response->set_follower_id(raft->getRaftState().getNodeId());
            response->set_term(result.term);
            response->set_success(result.success);
            response->set_match_index(result.match_index);
            return grpc::Status::OK;
        } catch (const std::exception& error) {
            THEMIS_ERROR("Raft AppendEntries handler failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL, "Raft AppendEntries handler failed"};
        }
    }

    grpc::Status InstallRaftSnapshot(
        grpc::ServerContext* context,
        grpc::ServerReader<proto::RaftSnapshotChunkProto>* reader,
        proto::RaftSnapshotInstallResponseProto* response) override {
        const auto deadline_status = validateRaftSnapshotDeadline(context);
        if (!deadline_status.ok()) {
            return deadline_status;
        }
        if (!reader) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft snapshot stream is missing"};
        }

        proto::RaftSnapshotChunkProto frame;
        if (!reader->Read(&frame)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft snapshot stream is empty"};
        }
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
        const auto peer_status = validateRaftPeer(
            context, frame.raft_group_id(), frame.leader_id(), raft);
        if (!peer_status.ok()) {
            return peer_status;
        }
        if (!raft_snapshot_manager_resolver_ ||
            !raft_snapshot_install_handler_) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "Raft snapshot restoration is not configured"};
        }
        std::unique_lock snapshot_lock(snapshot_install_mutex_,
                                       std::try_to_lock);
        if (!snapshot_lock.owns_lock()) {
            return {grpc::StatusCode::RESOURCE_EXHAUSTED,
                    "another Raft snapshot installation is already in progress"};
        }
        constexpr uint64_t kMaxSnapshotChunks = 4096;
        constexpr std::size_t kMaxSnapshotChunkBytes = 4U * 1024U * 1024U;
        const auto group_id = frame.raft_group_id();
        const auto leader_id = frame.leader_id();
        const auto leader_term = frame.leader_term();
        const auto snapshot_index = frame.snapshot_index();
        const auto snapshot_term = frame.snapshot_term();
        const auto total_chunks = frame.total_chunks();
        if (group_id.empty() || leader_id.empty() || leader_term == 0 ||
            snapshot_index == 0 || snapshot_term == 0 ||
            snapshot_term > leader_term || total_chunks == 0 ||
            total_chunks > kMaxSnapshotChunks ||
            max_raft_snapshot_bytes_ == 0 ||
            max_raft_snapshot_bytes_ > (512ULL * 1024ULL * 1024ULL)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft snapshot stream metadata or configured limits are invalid"};
        }
        const auto local_term = raft->getRaftState().getCurrentTerm();
        if (leader_term < local_term) {
            response->set_follower_id(raft->getRaftState().getNodeId());
            response->set_term(local_term);
            response->set_snapshot_index(snapshot_index);
            response->set_snapshot_term(snapshot_term);
            response->set_installed(false);
            return grpc::Status::OK;
        }

        std::vector<themisdb::sharding::RaftSnapshotChunk> chunks;
        chunks.reserve(static_cast<std::size_t>(total_chunks));
        uint64_t total_bytes = 0;
        for (uint64_t expected_index = 0; expected_index < total_chunks;
             ++expected_index) {
            if (context->IsCancelled()) {
                return {grpc::StatusCode::CANCELLED,
                        "Raft snapshot installation was cancelled"};
            }
            if (expected_index != 0 && !reader->Read(&frame)) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "Raft snapshot stream ended before all chunks arrived"};
            }
            if (frame.raft_group_id() != group_id ||
                frame.leader_id() != leader_id ||
                frame.leader_term() != leader_term ||
                frame.snapshot_index() != snapshot_index ||
                frame.snapshot_term() != snapshot_term ||
                frame.chunk_index() != expected_index ||
                frame.total_chunks() != total_chunks ||
                frame.data().empty() ||
                frame.data().size() > kMaxSnapshotChunkBytes ||
                frame.data().size() > max_raft_snapshot_bytes_ ||
                !isLowercaseSha256(frame.checksum_sha256()) ||
                total_bytes > max_raft_snapshot_bytes_ - frame.data().size()) {
                return {grpc::StatusCode::INVALID_ARGUMENT,
                        "Raft snapshot chunk metadata or size is invalid"};
            }
            total_bytes += static_cast<uint64_t>(frame.data().size());
            themisdb::sharding::RaftSnapshotChunk chunk;
            chunk.snapshot_index = snapshot_index;
            chunk.chunk_index = expected_index;
            chunk.total_chunks = total_chunks;
            chunk.data.assign(frame.data().begin(), frame.data().end());
            chunk.checksum = frame.checksum_sha256();
            chunk.last_chunk = expected_index + 1 == total_chunks;
            chunks.emplace_back(std::move(chunk));
        }
        if (reader->Read(&frame)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft snapshot stream contains more chunks than declared"};
        }
        if (context->IsCancelled()) {
            return {grpc::StatusCode::CANCELLED,
                    "Raft snapshot installation was cancelled"};
        }

        try {
            auto snapshots = raft_snapshot_manager_resolver_(group_id);
            if (!snapshots) {
                return {grpc::StatusCode::NOT_FOUND,
                        "Raft snapshot manager is not configured for the group"};
            }
            if (!snapshots->installTransferredSnapshot(
                    snapshot_index, snapshot_term, chunks)) {
                return {grpc::StatusCode::DATA_LOSS,
                        "Raft snapshot validation or durable installation failed"};
            }
            const auto snapshot = snapshots->loadSnapshot(snapshot_index);
            if (!snapshot || snapshot->snapshot_index != snapshot_index ||
                snapshot->snapshot_term != snapshot_term) {
                return {grpc::StatusCode::DATA_LOSS,
                        "installed Raft snapshot boundary does not match the stream"};
            }
            const auto prior_snapshot_index =
                raft->getRaftState().getSnapshotIndex();
            const auto prior_snapshot_term =
                raft->getRaftState().getSnapshotTerm();
            const auto prior_current_term =
                raft->getRaftState().getCurrentTerm();
            bool installed = false;
            try {
                installed = raft_snapshot_install_handler_(
                    *raft, *snapshots, leader_id, leader_term, *snapshot);
            } catch (const std::exception& error) {
                const auto& state = raft->getRaftState();
                if (state.getSnapshotIndex() != prior_snapshot_index ||
                    state.getSnapshotTerm() != prior_snapshot_term ||
                    state.getCurrentTerm() != prior_current_term) {
                    THEMIS_ERROR(
                        "Raft snapshot installer changed state before throwing "
                        "(group={}, leader={}, requested={}/{}, prior={}/{}): {}",
                        group_id, leader_id, snapshot_index, snapshot_term,
                        prior_snapshot_index, prior_snapshot_term, error.what());
                    return {grpc::StatusCode::DATA_LOSS,
                            "snapshot installer threw after mutating Raft state"};
                }
                THEMIS_ERROR("Raft snapshot installer failed: {}", error.what());
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "application and Raft snapshot restoration failed"};
            }
            if (!installed) {
                const auto& state = raft->getRaftState();
                if (state.getSnapshotIndex() != prior_snapshot_index ||
                    state.getSnapshotTerm() != prior_snapshot_term ||
                    state.getCurrentTerm() != prior_current_term) {
                    THEMIS_ERROR(
                        "Raft snapshot installer changed state despite reporting failure "
                        "(group={}, leader={}, requested={}/{}, prior={}/{})",
                        group_id, leader_id, snapshot_index, snapshot_term,
                        prior_snapshot_index, prior_snapshot_term);
                    return {grpc::StatusCode::DATA_LOSS,
                            "snapshot installer mutated Raft state on failure"};
                }
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "application and Raft snapshot restoration was not committed"};
            }
            const auto& state = raft->getRaftState();
            if (state.getSnapshotIndex() != snapshot_index ||
                state.getSnapshotTerm() != snapshot_term ||
                state.getCurrentTerm() < leader_term) {
                return {grpc::StatusCode::FAILED_PRECONDITION,
                        "snapshot installer did not activate the requested Raft boundary"};
            }
            response->set_follower_id(state.getNodeId());
            response->set_term(state.getCurrentTerm());
            response->set_snapshot_index(snapshot_index);
            response->set_snapshot_term(snapshot_term);
            response->set_installed(true);
            return grpc::Status::OK;
        } catch (const std::exception& error) {
            THEMIS_ERROR("Raft snapshot installation failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL,
                    "Raft snapshot installation failed"};
        }
    }

    grpc::Status CollectWaitForEdges(
        grpc::ServerContext* context,
        const themis::sharding::proto::CollectWaitForEdgesRequest* request,
        themis::sharding::proto::CollectWaitForEdgesResponse* response
    ) override {
        THEMIS_DEBUG("gRPC CollectWaitForEdges");

        response->set_shard_id(listen_address_);

        if (handler_) {
            try {
                const auto edges = handler_->onCollectWaitForEdges();
                for (const auto& edge : edges) {
                    auto* proto_edge = response->add_edges();
                    proto_edge->set_waiting_transaction_id(edge.waiting_transaction_id);
                    proto_edge->set_blocking_transaction_id(edge.blocking_transaction_id);
                }
            } catch (const std::exception& e) {
                THEMIS_ERROR("CollectWaitForEdges: onCollectWaitForEdges threw: {}", e.what());
                return grpc::Status(grpc::StatusCode::INTERNAL, e.what());
            }
        }
        // No handler: return an empty edge list (fail-open — no deadlock assumed).

        return grpc::Status::OK;
    }
    
    grpc::Status GetShardStatus(
        grpc::ServerContext* context,
        const themis::sharding::proto::StatusRequest* request,
        themis::sharding::proto::StatusResponse* response
    ) override {
        THEMIS_DEBUG("gRPC GetShardStatus (include_metrics={})", request->include_metrics());

        // shard_id: use the server's listen address as the stable shard identity
        if (listen_address_.empty()) {
            return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                "Shard identity not yet initialised (setImplRef not called)");
        }
        response->set_shard_id(listen_address_);

        // state: derived from health check when handler is available
        if (handler_) {
            try {
                auto health = handler_->onHealthCheck();
                response->set_state(health.is_healthy ? "healthy" : "unhealthy");
            } catch (const std::exception& e) {
                THEMIS_ERROR("GetShardStatus: health check threw: {}", e.what());
                response->set_state("unknown");
            }
        } else {
            response->set_state("healthy");
        }

        // Token range: advertise the full uint64 range as a sentinel.
        // A full ring-aware implementation would query the ConsistentHashRing here.
        response->set_token_range_start(0);
        response->set_token_range_end(UINT64_MAX);

        return grpc::Status::OK;
    }
    
private:
    static bool hasBoundedRaftDeadline(grpc::ServerContext* context) {
        const auto now = std::chrono::system_clock::now();
        return context && context->deadline() > now &&
               context->deadline() <= now + std::chrono::seconds(5);
    }

    grpc::Status validateRaftSnapshotDeadline(
        grpc::ServerContext* context) const {
        const auto now = std::chrono::system_clock::now();
        if (!context || raft_snapshot_max_deadline_ms_ == 0 ||
            raft_snapshot_max_deadline_ms_ > 300000 ||
            context->deadline() <= now ||
            context->deadline() >
                now + std::chrono::milliseconds(raft_snapshot_max_deadline_ms_)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft snapshot RPC requires a bounded configured deadline"};
        }
        return grpc::Status::OK;
    }

    grpc::Status validateRaftPeer(grpc::ServerContext* context,
                                  const std::string& group_id,
                                  const std::string& claimed_node_id,
                                  std::shared_ptr<themisdb::sharding::RaftConsensus>& raft) const {
        if (!raft_group_resolver_ || raft_identity_bindings_.empty()) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "authenticated Raft transport is not configured"};
        }
        if (group_id.empty() || claimed_node_id.empty()) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "Raft group and member IDs are required"};
        }
        const auto peer = getAuthenticatedPeerIdentity(context);
        if (!peer) {
            return {grpc::StatusCode::UNAUTHENTICATED, "verified X.509 peer required"};
        }
        const auto authenticated_node_id = resolveRaftNodeId(*peer, raft_identity_bindings_);
        if (!authenticated_node_id || *authenticated_node_id != claimed_node_id) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "Raft member ID does not match the authenticated X.509 identity"};
        }
        try {
            raft = raft_group_resolver_(group_id);
        } catch (const std::exception& error) {
            THEMIS_ERROR("Raft group resolver failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL, "Raft group resolver failed"};
        }
        if (!raft) {
            return {grpc::StatusCode::NOT_FOUND, "Raft group is not configured"};
        }
        const auto members = raft->getRaftState().getClusterMembers();
        if (std::find(members.begin(), members.end(), *authenticated_node_id) == members.end()) {
            return {grpc::StatusCode::PERMISSION_DENIED,
                    "authenticated node is not a member of the requested Raft group"};
        }
        return grpc::Status::OK;
    }

    template <typename Operation>
    grpc::Status withTransferPrincipal(grpc::ServerContext* context, Operation&& operation) {
        if (!transfer_store_) {
            return {grpc::StatusCode::FAILED_PRECONDITION, "no shard transfer store configured"};
        }
        if (context->deadline() > std::chrono::system_clock::now() + std::chrono::minutes(5)) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "transfer deadline exceeds five minutes"};
        }
        try {
            const auto peer = getAuthenticatedPeerIdentity(context);
            if (!peer) {
                return {grpc::StatusCode::UNAUTHENTICATED, "verified X.509 peer required"};
            }
            const auto principal = resolveCoordinatorShardId(*peer, transfer_bindings_);
            if (!principal) {
                return {grpc::StatusCode::PERMISSION_DENIED, "no matching transfer principal"};
            }
            return operation(*principal);
        } catch (const std::invalid_argument&) {
            return {grpc::StatusCode::INVALID_ARGUMENT, "invalid transfer metadata or payload"};
        } catch (const std::logic_error&) {
            return {grpc::StatusCode::FAILED_PRECONDITION, "transfer assignment or state rejected"};
        } catch (const std::exception& e) {
            THEMIS_ERROR("Shard transfer storage operation failed: {}", e.what());
            return {grpc::StatusCode::INTERNAL, "transfer storage operation failed"};
        } catch (...) {
            return {grpc::StatusCode::INTERNAL, "transfer operation failed"};
        }
    }

    template <typename Operation>
    grpc::Status withFragmentPrincipal(grpc::ServerContext* context,
                                       Operation&& operation) {
        if (!tensor_fragment_reader_ && !tensor_fragment_stream_reader_) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "no tensor fragment storage reader configured"};
        }
        const auto now = std::chrono::system_clock::now();
        if (!context || context->deadline() <= now ||
            context->deadline() >
                now + std::chrono::milliseconds(tensor_fragment_max_deadline_ms_)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "tensor fragment deadline is missing or exceeds the configured maximum"};
        }
        try {
            const auto peer = getAuthenticatedPeerIdentity(context);
            if (!peer) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "verified X.509 peer required"};
            }
            const auto identity = resolveFragmentIdentity(
                *peer, tensor_fragment_identity_bindings_);
            if (!identity) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "no matching tensor fragment principal"};
            }
            return operation(*identity);
        } catch (const std::exception& error) {
            THEMIS_ERROR("Tensor fragment RPC failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL, "tensor fragment RPC failed"};
        } catch (...) {
            return {grpc::StatusCode::INTERNAL, "tensor fragment RPC failed"};
        }
    }

    template <typename Operation>
    grpc::Status withFragmentIdentity(grpc::ServerContext* context,
                                      Operation&& operation) {
        if (!tensor_artifact_catalog_reader_) {
            return {grpc::StatusCode::FAILED_PRECONDITION,
                    "no tensor artifact catalog reader configured"};
        }
        const auto now = std::chrono::system_clock::now();
        if (!context || context->deadline() <= now ||
            context->deadline() >
                now + std::chrono::milliseconds(tensor_fragment_max_deadline_ms_)) {
            return {grpc::StatusCode::INVALID_ARGUMENT,
                    "tensor artifact catalog deadline is missing or exceeds the configured maximum"};
        }
        try {
            const auto peer = getAuthenticatedPeerIdentity(context);
            if (!peer) {
                return {grpc::StatusCode::UNAUTHENTICATED,
                        "verified X.509 peer required"};
            }
            const auto identity = resolveFragmentIdentity(
                *peer, tensor_fragment_identity_bindings_);
            if (!identity) {
                return {grpc::StatusCode::PERMISSION_DENIED,
                        "no matching tensor artifact catalog identity"};
            }
            return operation(*identity);
        } catch (const std::exception& error) {
            THEMIS_ERROR("Tensor artifact catalog RPC failed: {}", error.what());
            return {grpc::StatusCode::INTERNAL,
                    "tensor artifact catalog RPC failed"};
        } catch (...) {
            return {grpc::StatusCode::INTERNAL,
                    "tensor artifact catalog RPC failed"};
        }
    }

    ShardRPCServer::RequestHandler* handler_;
    std::vector<ShardRPCServer::CoordinatorIdentityBinding> identity_bindings_;
    std::shared_ptr<ShardTransferStore> transfer_store_;
    std::vector<ShardRPCServer::CoordinatorIdentityBinding> transfer_bindings_;
    std::string tensor_fragment_shard_id_;
    ShardRPCServer::Config::TensorFragmentReader tensor_fragment_reader_;
    ShardRPCServer::Config::TensorFragmentStreamReader
        tensor_fragment_stream_reader_;
    ShardRPCServer::Config::TensorArtifactCatalogReader
        tensor_artifact_catalog_reader_;
    std::vector<ShardRPCServer::Config::FragmentFetchIdentityBinding>
        tensor_fragment_identity_bindings_;
    uint64_t max_tensor_fragment_bytes_;
    uint32_t tensor_fragment_chunk_bytes_;
    uint32_t tensor_fragment_max_deadline_ms_;
    std::function<std::shared_ptr<themisdb::sharding::RaftConsensus>(
        const std::string&)> raft_group_resolver_;
    std::vector<ShardRPCServer::RaftIdentityBinding> raft_identity_bindings_;
    std::function<std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine>(
        const std::string&)> lora_manifest_state_machine_resolver_;
    std::vector<ShardRPCServer::LoRAManifestReadIdentityBinding>
        lora_manifest_read_identity_bindings_;
    std::vector<ShardRPCServer::LoRAManifestPublishIdentityBinding>
        lora_manifest_publish_identity_bindings_;
    std::function<ShardRPCServer::LoRAManifestPublishResult(
        const std::string&,
        const nlohmann::json&,
        std::chrono::milliseconds)> lora_manifest_owner_publish_handler_;
    std::function<std::shared_ptr<themisdb::sharding::RaftSnapshotManager>(
        const std::string&)> raft_snapshot_manager_resolver_;
    ShardRPCServer::Config::RaftSnapshotInstallHandler
        raft_snapshot_install_handler_;
    uint64_t max_raft_snapshot_bytes_;
    uint32_t raft_snapshot_max_deadline_ms_;
    std::mutex snapshot_install_mutex_;
    std::string listen_address_;
};

#endif // THEMIS_HAS_SHARD_GRPC

struct ShardRPCServer::Impl {
    std::string listen_address = {};
    RequestHandler* handler = nullptr;
    ShardRPCServer::Config config;  // Store full configuration
    
#if THEMIS_HAS_SHARD_GRPC
    std::unique_ptr<grpc::Server> server;
    std::unique_ptr<ShardServiceImpl> service;
#endif
    
    explicit Impl(const std::string& addr) : listen_address(addr) {
        config.listen_address = addr;
    }
    
    explicit Impl(const ShardRPCServer::Config& cfg) : listen_address(cfg.listen_address), config(cfg) {}
};

ShardRPCServer::ShardRPCServer(const std::string& listen_address)
    : impl_(std::make_unique<Impl>(listen_address))
{
    THEMIS_INFO("ShardRPCServer created on: {}", listen_address);
}

ShardRPCServer::ShardRPCServer(const Config& config)
    : impl_(std::make_unique<Impl>(config))
{
    THEMIS_INFO("ShardRPCServer created on: {} (mTLS: {})", config.listen_address, config.enable_mtls);
}

ShardRPCServer::~ShardRPCServer() {
    stop();
}

/**
 * @brief Set Request Handler.
 * @param[in,out] handler Input/output parameter.
 * @details Implements setRequestHandler without additional internal calls.
 */
void ShardRPCServer::setRequestHandler(RequestHandler* handler) {
    impl_->handler = handler;
}

/**
 * @brief Start.
 * @return True when the operation succeeds.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: setImplRef(), empty(), themis::utils::readFileContents(), THEMIS_INFO(), push_back(), grpc::SslServerCredentials(), THEMIS_ERROR(), what().
 */
bool ShardRPCServer::start() {
#if THEMIS_HAS_SHARD_GRPC
    try {
        const bool production_mode = themis::core::ProductionMode::isEnabled();
        if (production_mode &&
            (!impl_->config.enable_mtls || !impl_->config.tls_require_client_cert)) {
            throw std::runtime_error(
                "ShardRPCServer: production mode requires mTLS and client certificate verification");
        }

        if (impl_->config.transfer_store &&
            (!impl_->config.enable_mtls || !impl_->config.tls_require_client_cert ||
             impl_->config.transfer_identity_bindings.empty())) {
            throw std::runtime_error(
                "ShardRPCServer: transfer storage requires verified mTLS and transfer identities");
        }

        const bool has_tensor_fragment_reader =
            static_cast<bool>(impl_->config.tensor_fragment_reader);
        const bool has_tensor_fragment_stream_reader =
            static_cast<bool>(
                impl_->config.tensor_fragment_stream_reader);
        const bool has_tensor_fragment_source =
            has_tensor_fragment_reader ||
            has_tensor_fragment_stream_reader;
        const bool has_tensor_artifact_catalog_reader =
            static_cast<bool>(impl_->config.tensor_artifact_catalog_reader);
        if (has_tensor_fragment_reader &&
            has_tensor_fragment_stream_reader) {
            throw std::runtime_error(
                "ShardRPCServer: configure exactly one tensor fragment reader");
        }
        if (has_tensor_artifact_catalog_reader &&
            !has_tensor_fragment_source) {
            throw std::runtime_error(
                "ShardRPCServer: tensor artifact discovery requires the authenticated fragment reader");
        }
        if (has_tensor_fragment_source !=
                !impl_->config.tensor_fragment_identity_bindings.empty() ||
            has_tensor_fragment_source !=
                !impl_->config.tensor_fragment_shard_id.empty()) {
            throw std::runtime_error(
                "ShardRPCServer: tensor fragment serving requires a local shard ID, "
                "storage reader, and explicit identity bindings");
        }
        if (has_tensor_fragment_source &&
            (!impl_->config.enable_mtls || !impl_->config.tls_require_client_cert ||
             impl_->config.max_tensor_fragment_bytes == 0 ||
             impl_->config.max_tensor_fragment_bytes > (1ULL << 30) ||
             impl_->config.tensor_fragment_chunk_bytes == 0 ||
             impl_->config.tensor_fragment_chunk_bytes > (4U * 1024U * 1024U) ||
             1 + (impl_->config.max_tensor_fragment_bytes - 1) /
                     impl_->config.tensor_fragment_chunk_bytes > 4096 ||
             impl_->config.tensor_fragment_max_deadline_ms == 0 ||
             impl_->config.tensor_fragment_max_deadline_ms > 30000)) {
            throw std::runtime_error(
                "ShardRPCServer: tensor fragment serving requires verified mTLS "
                "and bounded byte, frame, and deadline limits");
        }

        const auto validate_bindings = [](const auto& bindings) {
            std::set<std::pair<std::string, std::string>> configured_identities;
            for (const auto& binding : bindings) {
                if (binding.property_name.rfind("x509_", 0) != 0 ||
                    binding.property_value.empty() ||
                    binding.coordinator_shard_id.empty() ||
                    !configured_identities.emplace(binding.property_name,
                                                   binding.property_value).second) {
                    throw std::runtime_error(
                        "ShardRPCServer: identity bindings must be unique, "
                        "non-empty X.509 property/value mappings");
                }
            }
        };
        validate_bindings(impl_->config.coordinator_identity_bindings);
        validate_bindings(impl_->config.transfer_identity_bindings);

        if (impl_->config.lora_manifest_state_machine_resolver &&
            impl_->config.lora_manifest_read_identity_bindings.empty()) {
            throw std::runtime_error(
                "ShardRPCServer: LoRA manifest-state serving requires explicit identity bindings");
        }
        if ((!impl_->config.lora_manifest_read_identity_bindings.empty() ||
             impl_->config.lora_manifest_state_machine_resolver) &&
            (!impl_->config.enable_mtls ||
             !impl_->config.tls_require_client_cert ||
             !impl_->config.raft_group_resolver)) {
            throw std::runtime_error(
                "ShardRPCServer: LoRA manifest-state reads require verified mTLS and a local Raft resolver");
        }
        std::set<std::pair<std::string, std::string>>
            lora_manifest_read_identities;
        for (const auto& binding :
             impl_->config.lora_manifest_read_identity_bindings) {
            if (binding.property_name.rfind("x509_", 0) != 0 ||
                binding.property_value.empty() || binding.shard_id.empty() ||
                binding.principal_id.empty() ||
                binding.tenant_id.empty() ||
                !lora_manifest_read_identities.emplace(
                    binding.property_name, binding.property_value).second) {
                throw std::runtime_error(
                    "ShardRPCServer: LoRA manifest-read identities must be unique, "
                    "non-empty X.509-to-principal-and-shard mappings");
            }
        }

        std::set<std::pair<std::string, std::string>>         lora_manifest_publish_identities;
        for (const auto& binding :
         impl_->config.lora_manifest_publish_identity_bindings) {
        if (binding.property_name.rfind("x509_", 0) != 0 ||
            binding.property_value.empty() ||
            binding.owner_shard_id.empty() ||
            binding.principal_id.empty() ||
            binding.tenant_id.empty() ||
            binding.proposer_node_id.empty() ||
            !isLowercaseSha256(binding.base_model_sha256) ||
            !lora_manifest_publish_identities.emplace(
                binding.property_name, binding.property_value).second) {
            throw std::runtime_error(
                "ShardRPCServer: LoRA manifest-publish identities must be "
                "unique, non-empty owner/tenant/node/base-model bindings");
        }
        }
        if ((!impl_->config.lora_manifest_publish_identity_bindings.empty() ||
         impl_->config.lora_manifest_owner_publish_handler) &&
        (!impl_->config.enable_mtls ||
         !impl_->config.tls_require_client_cert ||
         !impl_->config.lora_manifest_owner_publish_handler ||
         impl_->config.lora_manifest_publish_identity_bindings.empty())) {
        throw std::runtime_error(
            "ShardRPCServer: LoRA manifest owner-publish requires verified "
            "mTLS, an explicit publish identity binding and a handler");
        }

        std::set<std::pair<std::string, std::string>>
        fragment_identities;
        std::map<std::string, std::string> fragment_principal_tenants;
        for (const auto& binding :
             impl_->config.tensor_fragment_identity_bindings) {
            if (binding.property_name.rfind("x509_", 0) != 0 ||
                binding.property_value.empty() || binding.principal_id.empty() ||
                binding.tenant_id.empty() ||
                !fragment_identities.emplace(binding.property_name,
                                             binding.property_value).second) {
                throw std::runtime_error(
                    "ShardRPCServer: tensor fragment identities must be unique, "
                    "non-empty X.509-to-principal-and-tenant mappings");
            }
            const auto [principal_tenant, inserted] =
                fragment_principal_tenants.emplace(binding.principal_id, binding.tenant_id);
            if (!inserted && principal_tenant->second != binding.tenant_id) {
                throw std::runtime_error(
                    "ShardRPCServer: a tensor fragment principal cannot be bound to multiple tenants");
            }
        }

        if (static_cast<bool>(impl_->config.raft_group_resolver) !=
            !impl_->config.raft_identity_bindings.empty()) {
            throw std::runtime_error(
                "ShardRPCServer: Raft transport requires both a group resolver and identity bindings");
        }
        if (static_cast<bool>(impl_->config.raft_snapshot_manager_resolver) !=
            static_cast<bool>(impl_->config.raft_snapshot_install_handler)) {
            throw std::runtime_error(
                "ShardRPCServer: Raft snapshot installation requires both a snapshot manager resolver and an installer");
        }
        if (impl_->config.raft_snapshot_manager_resolver &&
            (!impl_->config.raft_group_resolver ||
             !impl_->config.enable_mtls ||
             !impl_->config.tls_require_client_cert ||
             impl_->config.max_raft_snapshot_bytes == 0 ||
             impl_->config.max_raft_snapshot_bytes > (512ULL * 1024ULL * 1024ULL) ||
             impl_->config.raft_snapshot_max_deadline_ms == 0 ||
             impl_->config.raft_snapshot_max_deadline_ms > 300000)) {
            throw std::runtime_error(
                "ShardRPCServer: Raft snapshot installation requires mTLS and bounded transport limits");
        }
        if (impl_->config.raft_group_resolver &&
            (!impl_->config.enable_mtls || !impl_->config.tls_require_client_cert)) {
            throw std::runtime_error(
                "ShardRPCServer: Raft transport requires verified mutual TLS");
        }
        std::set<std::pair<std::string, std::string>> raft_identities;
        for (const auto& binding : impl_->config.raft_identity_bindings) {
            if (binding.property_name.rfind("x509_", 0) != 0 ||
                binding.property_value.empty() || binding.node_id.empty() ||
                !raft_identities.emplace(binding.property_name,
                                         binding.property_value).second) {
                throw std::runtime_error(
                    "ShardRPCServer: Raft identities must be unique, non-empty X.509 mappings");
            }
        }

        impl_->service = std::make_unique<ShardServiceImpl>(
            impl_->handler, impl_->config.coordinator_identity_bindings,
            impl_->config.transfer_store, impl_->config.transfer_identity_bindings,
            impl_->config.tensor_fragment_shard_id,
            impl_->config.tensor_fragment_reader,
            impl_->config.tensor_fragment_stream_reader,
            impl_->config.tensor_artifact_catalog_reader,
            impl_->config.tensor_fragment_identity_bindings,
            impl_->config.max_tensor_fragment_bytes,
            impl_->config.tensor_fragment_chunk_bytes,
            impl_->config.tensor_fragment_max_deadline_ms,
            impl_->config.raft_group_resolver, impl_->config.raft_identity_bindings,
            impl_->config.lora_manifest_state_machine_resolver,
            impl_->config.lora_manifest_read_identity_bindings,
            impl_->config.lora_manifest_publish_identity_bindings,
            impl_->config.lora_manifest_owner_publish_handler,
            impl_->config.raft_snapshot_manager_resolver,
            impl_->config.raft_snapshot_install_handler,
            impl_->config.max_raft_snapshot_bytes,
            impl_->config.raft_snapshot_max_deadline_ms);
        impl_->service->setImplRef(impl_->listen_address);
        
        grpc::ServerBuilder builder;
        if (impl_->config.lora_manifest_state_machine_resolver ||
            !impl_->config.lora_manifest_read_identity_bindings.empty() ||
            !impl_->config.lora_manifest_publish_identity_bindings.empty()) {
            // Leave room for protobuf framing around the 16 MiB bounded JSON
            // projection payload.
            builder.SetMaxSendMessageSize(17 * 1024 * 1024);
        }
        if (impl_->config.raft_snapshot_manager_resolver) {
            // A 4 MiB payload plus protobuf framing metadata exceeds gRPC's
            // default 4 MiB inbound-message limit.
            builder.SetMaxReceiveMessageSize(5 * 1024 * 1024);
        }
        
        // Configure server credentials
        std::shared_ptr<grpc::ServerCredentials> credentials;
        
        if (impl_->config.enable_mtls) {
            if (impl_->config.tls_cert_path.empty() || impl_->config.tls_key_path.empty()) {
                throw std::runtime_error(
                    "ShardRPCServer: mTLS requires both a server certificate and private key path");
            }

            grpc::SslServerCredentialsOptions ssl_opts;
            grpc::SslServerCredentialsOptions::PemKeyCertPair key_cert_pair;
            key_cert_pair.private_key =
                themis::utils::readFileContents(impl_->config.tls_key_path);
            key_cert_pair.cert_chain =
                themis::utils::readFileContents(impl_->config.tls_cert_path);
            if (key_cert_pair.private_key.empty() || key_cert_pair.cert_chain.empty()) {
                throw std::runtime_error(
                    "ShardRPCServer: mTLS certificate and private key files must not be empty");
            }
            if (!detail::containsMatchingPemKeyPair(
                    key_cert_pair.cert_chain, key_cert_pair.private_key)) {
                throw std::runtime_error(
                    "ShardRPCServer: mTLS certificate and private key are invalid or mismatched");
            }
            ssl_opts.pem_key_cert_pairs.push_back(key_cert_pair);
            THEMIS_INFO("Loaded server certificate from: {}", impl_->config.tls_cert_path);

            if (impl_->config.tls_require_client_cert) {
                if (impl_->config.tls_ca_cert_path.empty()) {
                    throw std::runtime_error(
                        "ShardRPCServer: client certificate verification requires a CA certificate path");
                }
                ssl_opts.pem_root_certs =
                    themis::utils::readFileContents(impl_->config.tls_ca_cert_path);
                if (ssl_opts.pem_root_certs.empty()) {
                    throw std::runtime_error(
                        "ShardRPCServer: CA certificate file must not be empty");
                }
                if (!detail::containsPemCertificate(ssl_opts.pem_root_certs)) {
                    throw std::runtime_error(
                        "ShardRPCServer: CA certificate data is invalid");
                }
                ssl_opts.client_certificate_request =
                    GRPC_SSL_REQUEST_AND_REQUIRE_CLIENT_CERTIFICATE_AND_VERIFY;
                THEMIS_INFO("Client certificate verification enabled (mutual TLS)");
            } else {
                ssl_opts.client_certificate_request = GRPC_SSL_DONT_REQUEST_CLIENT_CERTIFICATE;
            }

            credentials = grpc::SslServerCredentials(ssl_opts);
            if (!credentials) {
                throw std::runtime_error(
                    "ShardRPCServer: gRPC rejected the configured TLS credentials");
            }
            THEMIS_INFO("mTLS enabled for shard RPC server");
        } else {
            // Insecure credentials are permitted only outside canonical production mode.
            credentials = grpc::InsecureServerCredentials();
            THEMIS_WARN("mTLS is disabled for shard RPC server. This is insecure and should only be used in development.");
        }
        
        builder.AddListeningPort(impl_->listen_address, credentials);
        builder.RegisterService(impl_->service.get());
        
        // Keepalive settings (match client settings)
        builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIME_MS, 30000);
        builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIMEOUT_MS, 10000);
        builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_PERMIT_WITHOUT_CALLS, 1);
        builder.AddChannelArgument(GRPC_ARG_HTTP2_MAX_PINGS_WITHOUT_DATA, 0);
        
        // Connection settings
        builder.AddChannelArgument(GRPC_ARG_MAX_CONNECTION_IDLE_MS, 300000);  // 5 minutes
        builder.AddChannelArgument(GRPC_ARG_MAX_CONNECTION_AGE_MS, 3600000);  // 1 hour
        
        impl_->server = builder.BuildAndStart();
        
        if (impl_->server) {
            THEMIS_INFO("gRPC ShardService listening on: {}", impl_->listen_address);
            return true;
        } else {
            THEMIS_ERROR("Failed to start gRPC ShardService");
            return false;
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to start gRPC server: {}", e.what());
        return false;
    }
#else
    THEMIS_WARN("gRPC support not available, ShardRPCServer not started");
    return false;
#endif
}

/**
 * @brief Stop.
 * @details Calls: THEMIS_INFO(), Shutdown(), reset().
 */
void ShardRPCServer::stop() {
#if THEMIS_HAS_SHARD_GRPC
    if (impl_->server) {
        THEMIS_INFO("Stopping gRPC ShardService");
        impl_->server->Shutdown();
        impl_->server.reset();
    }
    impl_->service.reset();
#endif
}

/**
 * @brief Wait.
 * @details Calls: Wait().
 */
void ShardRPCServer::wait() {
#if THEMIS_HAS_SHARD_GRPC
    if (impl_->server) {
        impl_->server->Wait();
    }
#endif
}

} // namespace themis::sharding
