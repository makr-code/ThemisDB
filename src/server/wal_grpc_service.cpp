/**
 * @file wal_grpc_service.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @author makr-code
 * @version 0.0.47
 * @date 2026-06-02 20:56:29
 * @note Maturity: 🟡 RELEASE-CANDIDATE
 * @note Score: 78/100
 * @note Lines: 283
 * @note PR History (last 5): none
 * @note Status: Release Candidate
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/wal_grpc_service.h"

#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "sharding/wal_transport_detail.h"
#include "utils/zstd_codec.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if __has_include("shard_rpc.grpc.pb.h")
#include <grpcpp/grpcpp.h>
#include "shard_rpc.grpc.pb.h"
#include "shard_rpc.pb.h"
#define THEMIS_HAS_SHARD_GRPC 1
#else
#error "THEMIS_ENABLE_GRPC requires generated shard_rpc gRPC stubs"
#endif

namespace themis {
namespace server {

class WalGrpcService::Impl {
public:
    Impl(
        std::shared_ptr<sharding::WALApplier> wal_applier,
        std::string expected_replica_id,
        std::string authorization_header)
        : wal_applier_(std::move(wal_applier))
        , service_(
              wal_applier_,
              std::move(expected_replica_id),
              std::move(authorization_header)) {}

    /**
     * @brief Get.
     * @return Pointer to the result.
     * @details Implements get without additional internal calls.
     */
    themis::sharding::proto::ShardService::Service* get() { return &service_; }

private:
    class ServiceImpl final : public themis::sharding::proto::ShardService::Service {
    public:
        /**
         * @brief Service Impl.
         * @param[in] wal_applier Input parameter.
         * @return Return value.
         */
        ServiceImpl(
            std::shared_ptr<sharding::WALApplier> wal_applier,
            std::string expected_replica_id,
            std::string authorization_header)
            : wal_applier_(std::move(wal_applier))
            , expected_replica_id_(std::move(expected_replica_id))
            , authorization_header_(std::move(authorization_header)) {}

        grpc::Status ApplyWalBatch(
            grpc::ServerContext* context,
            const themis::sharding::proto::ApplyWalBatchRequest* request,
            themis::sharding::proto::ApplyWalBatchResponse* response
        ) override {
            if (!wal_applier_) {
                return grpc::Status(grpc::StatusCode::FAILED_PRECONDITION, "WALApplier not configured");
            }
            if (!authorization_header_.empty()) {
                const auto metadata = context->client_metadata();
                const auto authorization = metadata.find("authorization");
                if (authorization == metadata.end() ||
                    std::string(
                        authorization->second.data(),
                        authorization->second.size()) !=
                        authorization_header_) {
                    return grpc::Status(
                        grpc::StatusCode::UNAUTHENTICATED,
                        "authorization is required");
                }
            }
            if (!expected_replica_id_.empty() &&
                request->replica_id() != expected_replica_id_) {
                return grpc::Status(
                    grpc::StatusCode::PERMISSION_DENIED,
                    "replica_id does not match receiver identity");
            }
            if (request->primary_id().empty()) {
                return grpc::Status(
                    grpc::StatusCode::INVALID_ARGUMENT,
                    "primary_id is required");
            }
            auto& wal_applier = *wal_applier_;

            std::vector<sharding::WALEntry> entries;
            auto status = hydrateEntries(*request, entries);
            if (!status.ok()) {
                return status;
            }

            auto result = wal_applier.applyBatch(
                entries, request->primary_id(), request->source_epoch());
            response->set_success(result.success);
            response->set_entries_applied(static_cast<uint32_t>(result.entries_applied));
            response->set_last_applied_lsn(result.last_applied_lsn.toString());
            for (const auto& err : result.errors) {
              response->add_errors(err);
            }

            if (!result.success) {
                return grpc::Status(grpc::StatusCode::INTERNAL, "Apply failed");
            }
            return grpc::Status::OK;
        }

        /**
         * @brief Rejects direct entity mutation without a source WAL identity.
         * @return UNIMPLEMENTED for every request; no storage is mutated.
         */
        grpc::Status ReplicateData(
            grpc::ServerContext* /*context*/,
            const themis::sharding::proto::ReplicateRequest* /*request*/,
            themis::sharding::proto::ReplicateResponse* /*response*/
        ) override {
            return grpc::Status(
                grpc::StatusCode::UNIMPLEMENTED,
                "ReplicateData is unavailable; replicate source-aware WAL "
                "entries through ApplyWalBatch");
        }

    private:
        /**
         * @brief Parse Json Array.
         * @param[in] payload Input parameter.
         * @param[in,out] out Input/output parameter.
         * @return Return value.
         * @details Calls: nlohmann::json::parse(), is_array(), grpc::Status(), reserve(), size(), contains(), sharding::LSN::fromString(), value().
         */
        static grpc::Status parseJsonArray(const std::string& payload, std::vector<sharding::WALEntry>& out) {
            try {
                auto json_entries = nlohmann::json::parse(payload);
                if (!json_entries.is_array()) {
                    return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "entries_compressed is not an array");
                }
                if (json_entries.empty()) {
                    return grpc::Status(
                        grpc::StatusCode::INVALID_ARGUMENT,
                        "entries_compressed contains no entries");
                }
                out.reserve(json_entries.size());
                for (size_t index = 0; index < json_entries.size(); ++index) {
                    sharding::WALEntry entry;
                    std::string error;
                    if (!sharding::detail::parseReplicaApplyEntry(
                            json_entries[index], entry, error)) {
                        return grpc::Status(
                            grpc::StatusCode::INVALID_ARGUMENT,
                            "Invalid entries_compressed entry at index " +
                                std::to_string(index) + ": " + error);
                    }
                    out.push_back(std::move(entry));
                }
                return grpc::Status::OK;
            } catch (const std::exception& e) {
                return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, std::string("Failed to parse entries_compressed: ") + e.what());
            }
        }

        /**
         * @brief Hydrate Entries.
         * @param[in] request Input parameter.
         * @param[in,out] out Input/output parameter.
         * @return Return value.
         * @details Calls: entries_size(), reserve(), entries(), sharding::LSN::fromString(), lsn(), toInternalType(), type(), timestamp().
         */
        static grpc::Status hydrateEntries(const themis::sharding::proto::ApplyWalBatchRequest& request,
                                           std::vector<sharding::WALEntry>& out) {
            const bool has_entries = request.entries_size() > 0;
            const bool has_compressed = !request.entries_compressed().empty();
            if (has_entries == has_compressed) {
                return grpc::Status(
                    grpc::StatusCode::INVALID_ARGUMENT,
                    "entries or entries_compressed must be provided exactly once");
            }

            if (has_entries) {
                out.reserve(request.entries_size());
                for (int index = 0; index < request.entries_size(); ++index) {
                    const auto& item = request.entries(index);
                    nlohmann::json data;
                    try {
                        if (item.data_json().empty()) {
                            return grpc::Status(
                                grpc::StatusCode::INVALID_ARGUMENT,
                                "data_json is required");
                        }
                        data = nlohmann::json::parse(
                            item.data_json().begin(),
                            item.data_json().end());
                    } catch (const std::exception& ex) {
                        return grpc::Status(
                            grpc::StatusCode::INVALID_ARGUMENT,
                            std::string("Invalid data_json: ") + ex.what());
                    }
                    const nlohmann::json wire_entry = {
                        {"lsn", item.lsn()},
                        {"type", static_cast<int64_t>(item.type())},
                        {"timestamp", item.timestamp()},
                        {"transaction_id", item.transaction_id()},
                        {"data", data},
                    };
                    sharding::WALEntry entry;
                    std::string error;
                    if (!sharding::detail::parseReplicaApplyEntry(
                            wire_entry, entry, error)) {
                        return grpc::Status(
                            grpc::StatusCode::INVALID_ARGUMENT,
                            "Invalid WAL entry at index " +
                                std::to_string(index) + ": " + error);
                    }
                    out.push_back(std::move(entry));
                }
                return grpc::Status::OK;
            }

            if (has_compressed) {
                std::vector<uint8_t> compressed(request.entries_compressed().begin(), request.entries_compressed().end());
                constexpr size_t kMaxDecodedWalPayloadBytes = 64ULL * 1024 * 1024;
                const auto decoded =
                    themis::utils::zstd_decompress_safe(
                        compressed, kMaxDecodedWalPayloadBytes);
                if (!decoded) {
                    return grpc::Status(
                        grpc::StatusCode::INVALID_ARGUMENT,
                        "Failed to decompress entries_compressed: " +
                            decoded.error().message());
                }
                const auto& decompressed = *decoded;
                std::string payload(
                    reinterpret_cast<const char*>(decompressed.data()),
                    decompressed.size());
                return parseJsonArray(payload, out);
            }

            return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "entries or entries_compressed must be provided");
        }

        std::shared_ptr<sharding::WALApplier> wal_applier_;
        std::string expected_replica_id_;
        std::string authorization_header_;
    };

    std::shared_ptr<sharding::WALApplier> wal_applier_;
    ServiceImpl service_;
};

WalGrpcService::WalGrpcService(
    std::shared_ptr<sharding::WALApplier> wal_applier,
    std::string expected_replica_id,
    std::string authorization_header) {
    impl_ = std::make_unique<Impl>(
        std::move(wal_applier),
        std::move(expected_replica_id),
        std::move(authorization_header));
}

WalGrpcService::~WalGrpcService() = default;

/**
 * @brief Service.
 * @return Pointer to the result.
 * @details Calls: get().
 */
void* WalGrpcService::service() {
    return impl_ ? static_cast<void*>(impl_->get()) : nullptr;
}

} // namespace server
} // namespace themis
