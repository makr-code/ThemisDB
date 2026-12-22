/**
 * @file wal_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/wal_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "sharding/replication_coordinator.h"
#include "sharding/wal_transport_detail.h"
#include "server/auth_middleware.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include <openssl/hmac.h>
#include <openssl/evp.h>
#include <chrono>
#include <lz4.h>

namespace themis {
namespace server {

using themis::AuthMiddleware;

WALApiHandler::WALApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<sharding::WALApplier> wal_applier,
    std::shared_ptr<sharding::WALManager> wal_manager,
    std::shared_ptr<sharding::ReplicationCoordinator> replication_coordinator,
    std::shared_ptr<AuthMiddleware> auth,
    const std::string& wal_shared_secret,
    const std::string& wal_hmac_secret,
    const std::string& local_shard_id,
    const std::string& expected_source_id,
    uint64_t expected_source_epoch
)
    : storage_(std::move(storage))
    , wal_applier_(std::move(wal_applier))
    , wal_manager_(std::move(wal_manager))
    , replication_coordinator_(std::move(replication_coordinator))
    , auth_(std::move(auth))
    , wal_shared_secret_(wal_shared_secret)
    , wal_hmac_secret_(wal_hmac_secret)
    , local_shard_id_(local_shard_id)
    , expected_source_id_(expected_source_id)
    , expected_source_epoch_(expected_source_epoch)
{
}

/**
 * @brief Handle Apply.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), empty(), find(), end(), value(), makeErrorResponse(), hmacSha256Hex(), body().
 */
http::response<http::string_body> WALApiHandler::handleApply(
    const http::request<http::string_body>& req
) {
    auto span = Tracer::startSpan("handleApply");
    // HMAC/shared-secret auth (optional)
    if (!wal_shared_secret_.empty()) {
        auto hdr = req.find("X-WAL-Auth");
        if (hdr == req.end() || hdr->value() != wal_shared_secret_) {
            return makeErrorResponse(http::status::unauthorized, "Unauthorized", req);
        }

    }

    if (!wal_hmac_secret_.empty()) {
        auto hdr = req.find("X-WAL-HMAC");
        if (hdr == req.end()) {
            return makeErrorResponse(http::status::unauthorized, "Unauthorized", req);
        }
        std::string expected = hmacSha256Hex(wal_hmac_secret_, req.body());
        if (expected.empty() || !timingSafeEqual(expected, std::string(hdr->value()))) {
            return makeErrorResponse(http::status::unauthorized, "Unauthorized", req);
        }
    }

    auto apply_start = std::chrono::steady_clock::now();

    if (!wal_applier_) {
        return makeErrorResponse(http::status::service_unavailable, "WAL applier not configured", req);
    }
    auto& wal_applier = *wal_applier_;

    nlohmann::json payload;
    try {
        payload = nlohmann::json::parse(req.body());
    } catch (const std::exception& e) {
        return makeErrorResponse(http::status::bad_request, std::string("Invalid JSON: ") + e.what(), req);
    }

    if (!payload.is_object() ||
        !payload.contains("primary_id") ||
        !payload["primary_id"].is_string() ||
        payload["primary_id"].get_ref<const std::string&>().empty() ||
        !payload.contains("replica_id") ||
        !payload["replica_id"].is_string() ||
        !payload.contains("source_epoch") ||
        !payload["source_epoch"].is_number_unsigned() ||
        payload["source_epoch"].get<uint64_t>() == 0) {
        return makeErrorResponse(
            http::status::bad_request,
            "WAL apply payload is missing valid replication source identity",
            req);
    }
    const auto primary_id = payload["primary_id"].get<std::string>();
    const auto replica_id = payload["replica_id"].get<std::string>();
    const auto source_epoch = payload["source_epoch"].get<uint64_t>();
    if (local_shard_id_.empty() ||
        replica_id != local_shard_id_) {
        return makeErrorResponse(
            http::status::service_unavailable,
            "WAL apply endpoint is not configured for verified follower acknowledgements",
            req);
    }

    nlohmann::json entries_json;
    std::string transport_error;
    constexpr size_t kMaxDecodedWalPayloadBytes = 64ULL * 1024 * 1024;
    if (!sharding::detail::decodeTransportEntries(
            payload, kMaxDecodedWalPayloadBytes,
            entries_json, transport_error)) {
        return makeErrorResponse(
            http::status::bad_request, transport_error, req);
    }

    std::vector<sharding::WALEntry> entries = {};

    if (entries_json.empty()) {
        return makeErrorResponse(
            http::status::bad_request,
            "WAL request requires at least one entry",
            req);
    }
    entries.reserve(entries_json.size());

    for (size_t index = 0; index < entries_json.size(); ++index) {
        sharding::WALEntry entry;
        std::string entry_error;
        if (!sharding::detail::parseReplicaApplyEntry(
                entries_json[index], entry, entry_error)) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid WAL entry at index " +
                    std::to_string(index) + ": " + entry_error,
                req);
        }
        entries.push_back(std::move(entry));
    }

    auto result =
        wal_applier.applyBatch(entries, primary_id, source_epoch);
    auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - apply_start).count();
    recordLatency(elapsed_us);
    
    if (!result.success) {
        wal_apply_fail_.fetch_add(1, std::memory_order_relaxed);
        nlohmann::json body = {
            {"error", true},
            {"message", "Apply failed"},
            {"errors", result.errors},
            {"status_code", static_cast<int>(http::status::internal_server_error)}
        };
        return makeResponse(http::status::internal_server_error, body.dump(), req);
    }

    wal_apply_success_.fetch_add(1, std::memory_order_relaxed);
    {
        std::unique_lock<std::shared_mutex> lock(wal_metrics_mutex_);
        wal_last_applied_lsn_ = result.last_applied_lsn.toString();
    }

    nlohmann::json body = {
        {"success", true},
        {"replica_id", local_shard_id_},
        {"primary_id", primary_id},
        {"source_epoch", source_epoch},
        {"outcome", "applied"},
        {"entries_applied", result.entries_applied},
        {"last_applied_lsn", result.last_applied_lsn.toString()}
    };
    return makeResponse(http::status::ok, body.dump(), req);
}

http::response<http::string_body> WALApiHandler::handleCapabilities(
    const http::request<http::string_body>& req) {
    if (local_shard_id_.empty() || !wal_applier_) {
        return makeErrorResponse(
            http::status::service_unavailable,
            "WAL apply capability is not configured",
            req);
    }
    const auto source_id =
        expected_source_id_.empty() && wal_applier_
            ? wal_applier_->getExpectedSourceId()
            : expected_source_id_;
    const auto source_epoch =
        expected_source_epoch_ == 0 && wal_applier_
            ? wal_applier_->getExpectedSourceEpoch()
            : expected_source_epoch_;
    return makeResponse(
        http::status::ok,
        nlohmann::json{
            {"success", true},
            {"replica_id", local_shard_id_},
            {"source_id", source_id},
            {"source_epoch", source_epoch},
            {"representations",
             nlohmann::json::array({
                 "raw-kv-v1", "entity-v1", "graph-v1"})},
            {"capabilities",
             nlohmann::json::array({
                 "apply-wal-v1",
                 "entity-batch-atomic",
                 "graph-batch-atomic",
                 "exact-ack",
                 "source-epoch",
             })},
        }.dump(),
        req);
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> WALApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    nlohmann::json error_body = {
        {"error", true},
        {"message", message},
        {"status_code", static_cast<int>(status)}
    };
    return makeResponse(status, error_body.dump(), req);
}

/**
 * @brief Make Response.
 * @param[in] status Input parameter.
 * @param[in] body Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: version(), set(), keep_alive(), body(), prepare_payload().
 */
http::response<http::string_body> WALApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    res.prepare_payload();
    return res;
}

/**
 * @brief Record Latency.
 * @param[in] elapsed_us Input parameter.
 * @details Calls: fetch_add().
 */
void WALApiHandler::recordLatency(int64_t elapsed_us) {
    wal_apply_latency_sum_us_.fetch_add(static_cast<uint64_t>(elapsed_us), std::memory_order_relaxed);
    wal_apply_latency_count_.fetch_add(1, std::memory_order_relaxed);
    if (elapsed_us <= 50'000) {
        wal_apply_latency_le_50ms_.fetch_add(1, std::memory_order_relaxed);
    } else if (elapsed_us <= 200'000) {
        wal_apply_latency_le_200ms_.fetch_add(1, std::memory_order_relaxed);
    } else if (elapsed_us <= 1'000'000) {
        wal_apply_latency_le_1000ms_.fetch_add(1, std::memory_order_relaxed);
    } else {
        wal_apply_latency_gt_1000ms_.fetch_add(1, std::memory_order_relaxed);
    }
}

/**
 * @brief Hmac Sha256 Hex.
 * @param[in] key Input parameter.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: HMAC(), EVP_sha256(), data(), size(), reserve(), push_back().
 */
std::string WALApiHandler::hmacSha256Hex(const std::string& key, const std::string& data) {
    unsigned int len = 0;
    const std::size_t key_size = key.size();
    const std::size_t data_size = data.size();
    if (key_size > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        data_size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    unsigned char* result = HMAC(EVP_sha256(),
                                 key.empty() ? nullptr : key.data(),
                                 static_cast<int>(key_size),
                                 reinterpret_cast<const unsigned char*>(data.data()),
                                 static_cast<int>(data_size),
                                 nullptr, &len);
    if (!result || len == 0) {
        return {};
    }
    static constexpr char hex_digits[] = "0123456789abcdef";
    std::string hex = {};
    hex.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        hex.push_back(hex_digits[(result[i] >> 4) & 0x0F]);
        hex.push_back(hex_digits[result[i] & 0x0F]);
    }
    return hex;
}

/**
 * @brief Timing Safe Equal.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size().
 */
bool WALApiHandler::timingSafeEqual(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
      return false;
    }
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace server
} // namespace themis
