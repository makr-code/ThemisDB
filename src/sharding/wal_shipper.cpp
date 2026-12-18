/**
 * @file wal_shipper.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/wal_shipper.h"
#include "sharding/prometheus_metrics.h"
#include "utils/zstd_codec.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <openssl/sha.h>
#include <sstream>
#include <thread>
#include <lz4.h>

namespace themis::sharding {

WALShipper::WALShipper(std::shared_ptr<WALManager> wal_manager,
                       const WALShipperConfig& config)
    : config_(config), wal_manager_(wal_manager) {
    
    if (!wal_manager_) {
        throw std::invalid_argument("WAL manager cannot be null");
    }
    
    // Create mTLS client if certificates provided
    if (!config_.cert_path.empty()) {
        MTLSClient::Config mtls_config;
        mtls_config.cert_path = config_.cert_path;
        mtls_config.key_path = config_.key_path;
        mtls_config.ca_cert_path = config_.ca_cert_path;
        mtls_client_ = std::make_shared<MTLSClient>(mtls_config);
    }
}

WALShipper::~WALShipper() {
    stop();
}

/**
 * @brief Add Replica.
 * @param[in] replica_id Identifier of the replica.
 * @param[in] endpoint Input parameter.
 * @details Calls: lock(), LSN().
 */
void WALShipper::addReplica(const std::string& replica_id, const std::string& endpoint) {
    if (replica_id.empty() || endpoint.empty()) {
        throw std::invalid_argument("Replica identity and endpoint are required");
    }
    std::lock_guard<std::mutex> lock(replicas_mutex_);
    if (replicas_.contains(replica_id)) {
        throw std::invalid_argument("Duplicate replica identity: " + replica_id);
    }
    
    ReplicaInfo info;
    info.replica_id = replica_id;
    info.endpoint = endpoint;
    info.last_confirmed_lsn = LSN(0, 0);  // Start from beginning
    info.is_healthy = true;
    
    replicas_[replica_id] = info;
}

/**
 * @brief Remove Replica.
 * @param[in] replica_id Identifier of the replica.
 * @details Calls: lock(), erase().
 */
void WALShipper::removeReplica(const std::string& replica_id) {
    std::lock_guard<std::mutex> lock(replicas_mutex_);
    replicas_.erase(replica_id);
}

/**
 * @brief Start.
 * @details Implements start without additional internal calls.
 */
void WALShipper::start() {
    if (running_) {
        return;  // Already running
    }
    
    running_ = true;
    shipper_thread_ = std::make_unique<std::thread>(&WALShipper::shippingLoop, this);
}

/**
 * @brief Stop.
 * @details Calls: notify_all(), joinable(), join().
 */
void WALShipper::stop() {
    if (!running_) {
        return;
    }
    
    running_ = false;
    cv_.notify_all();
    
    if (shipper_thread_ && shipper_thread_->joinable()) {
        shipper_thread_->join();
    }
}

bool WALShipper::isRunning() const {
    return running_;
}

void WALShipper::setAcknowledgmentCallback(AcknowledgmentCallback callback) {
    std::lock_guard<std::mutex> lock(acknowledgment_callback_mutex_);
    acknowledgment_callback_ = std::move(callback);
}

void WALShipper::notifyAcknowledgment(
    const ReplicationAcknowledgment& acknowledgment) {
    std::lock_guard<std::mutex> lock(acknowledgment_callback_mutex_);
    if (acknowledgment_callback_) {
        acknowledgment_callback_(acknowledgment);
    }
}

std::string WALShipper::getPrimaryId() const {
    return config_.primary_id;
}

uint64_t WALShipper::getSourceEpoch() const {
    return config_.source_epoch;
}

std::optional<ReplicationAcknowledgment> WALShipper::parseAcknowledgment(
    const nlohmann::json& body,
    const std::string& expected_replica_id,
    const std::string& expected_primary_id,
    uint64_t expected_source_epoch,
    const LSN& expected_lsn) {
    try {
        if (!body.is_object() ||
            !body.value("success", false) ||
            body.value("replica_id", std::string()) != expected_replica_id ||
            body.value("primary_id", std::string()) != expected_primary_id ||
            body.value("source_epoch", uint64_t{0}) != expected_source_epoch ||
            expected_source_epoch == 0 ||
            body.value("outcome", std::string()) != "applied") {
            return std::nullopt;
        }
        const auto applied_lsn =
            LSN::fromString(body.at("last_applied_lsn").get<std::string>());
        if (applied_lsn < expected_lsn) {
            return std::nullopt;
        }
        return ReplicationAcknowledgment{
            expected_replica_id,
            expected_primary_id,
            expected_source_epoch,
            applied_lsn,
            "applied"};
    } catch (...) {
        return std::nullopt;
    }
}

std::vector<ReplicaInfo> WALShipper::getReplicaInfo() const {
    /**
     * @brief Lock.
     * @param[in] replicas_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(replicas_mutex_);
    
    std::vector<ReplicaInfo> result = {};

    for (const auto& [id, info] : replicas_) {
        result.push_back(info);
    }
    
    return result;
}

WALShipperStats WALShipper::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

/**
 * @brief Force Ship.
 * @details Calls: notify_all().
 */
void WALShipper::forceShip() {
    cv_.notify_all();
}

/**
 * @brief Set Metrics Exporter.
 * @param[in] metrics Input parameter.
 * @details Implements setMetricsExporter without additional internal calls.
 */
void WALShipper::setMetricsExporter(std::shared_ptr<PrometheusMetrics> metrics) {
    metrics_ = metrics;
}

/**
 * @brief Shipping Loop.
 * @details Calls: std::chrono::steady_clock::now(), lock(), push_back(), find(), end(), shipToReplica(), count(), std::chrono::milliseconds().
 */
void WALShipper::shippingLoop() {
    while (running_) {
        auto start_time = std::chrono::steady_clock::now();
        
        // Get list of replicas to ship to
        std::vector<std::string> replica_ids;
        {
            std::lock_guard<std::mutex> lock(replicas_mutex_);
            for (const auto& [id, info] : replicas_) {
                replica_ids.push_back(id);
            }
        }
        
        // Ship to each replica
        for (const auto& replica_id : replica_ids) {
            if (!running_) {
              break;
            }

            ReplicaInfo snapshot;
            {
                std::lock_guard<std::mutex> lock(replicas_mutex_);
                auto it = replicas_.find(replica_id);
                if (it == replicas_.end()) {
                    continue;
                }
                snapshot = it->second;
            }

            shipToReplica(replica_id, snapshot);

            {
                std::lock_guard<std::mutex> lock(replicas_mutex_);
                auto it = replicas_.find(replica_id);
                if (it != replicas_.end() && it->second.endpoint == snapshot.endpoint) {
                    it->second = std::move(snapshot);
                }
            }
        }
        
        // Calculate average ship time
        auto end_time = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            end_time - start_time
        );
        
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            if (stats_.avg_ship_time.count() == 0) {
                stats_.avg_ship_time = duration;
            } else {
                // Moving average
                stats_.avg_ship_time = std::chrono::milliseconds(
                    (stats_.avg_ship_time.count() * 9 + duration.count()) / 10
                );
            }
        }
        
        // Wait for next interval
        std::unique_lock<std::mutex> cv_lock(cv_mutex_);
        cv_.wait_for(cv_lock, std::chrono::milliseconds(config_.ship_interval_ms),
                    [this] { return !running_; });
    }
}

/**
 * @brief Ship To Replica.
 * @param[in] param Input parameter.
 * @param[in,out] replica Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: getCurrentLSN(), readRange(), empty(), size(), shipBatch(), updateReplicaStatus(), back(), clear().
 */
bool WALShipper::shipToReplica(const std::string& replica_id, ReplicaInfo& replica) {
    // Get current LSN
    LSN current_lsn = wal_manager_->getCurrentLSN();
    
    // Check if there's anything to ship
    if (replica.last_confirmed_lsn >= current_lsn) {
        return true;  // Nothing new to ship
    }
    
    // Read entries to ship.
    // Edge case: readRange may return empty when LSN advanced due to sparse
    // segment boundaries or retention windows; treat as non-fatal and retry
    // in next loop iteration.
    LSN next_lsn = replica.last_confirmed_lsn;
    next_lsn.offset++;  // Start from next entry
    
    std::vector<WALEntry> entries = wal_manager_->readRange(next_lsn, current_lsn);
    
    if (entries.empty()) {
        return true;  // No entries to ship
    }
    
    // Batch entries
    std::vector<WALEntry> batch;
    size_t batch_bytes = 0;
    
    for (const auto& entry : entries) {
        size_t entry_size = entry.size();
        
        // Check if adding this entry would exceed limits
        if (!batch.empty() && 
            (batch.size() >= config_.batch_size || 
             batch_bytes + entry_size > config_.max_batch_bytes)) {
            // Ship current batch
            const auto acknowledgment =
                shipBatch(replica_id, replica.endpoint, batch);
            if (!acknowledgment) {
                updateReplicaStatus(replica, false, 0);
                return false;
            }
            
            // Update confirmed LSN
            replica.last_confirmed_lsn = batch.back().lsn;
            updateReplicaStatus(replica, true, batch_bytes);
            for (const auto& acknowledged_entry : batch) {
                ReplicationAcknowledgment entry_acknowledgment =
                    *acknowledgment;
                entry_acknowledgment.applied_lsn = acknowledged_entry.lsn;
                notifyAcknowledgment(entry_acknowledgment);
            }
            
            // Start new batch
            batch.clear();
            batch_bytes = 0;
        }
        
        batch.push_back(entry);
        batch_bytes += entry_size;
    }
    
    // Ship remaining batch
    if (!batch.empty()) {
        const auto acknowledgment =
            shipBatch(replica_id, replica.endpoint, batch);
        if (!acknowledgment) {
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        
        replica.last_confirmed_lsn = batch.back().lsn;
        updateReplicaStatus(replica, true, batch_bytes);
        for (const auto& acknowledged_entry : batch) {
            ReplicationAcknowledgment entry_acknowledgment = *acknowledgment;
            entry_acknowledgment.applied_lsn = acknowledged_entry.lsn;
            notifyAcknowledgment(entry_acknowledgment);
        }
    }
    
    // Calculate lag
    calculateLag(replica);
    
    return true;
}

/**
 * @brief Ship Batch.
 * @param[in] endpoint Input parameter.
 * @param[in] entries Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: isReady(), nlohmann::json::array(), toString(), push_back(), dump(), size(), utils::zstd_compress(), empty().
 */
std::optional<ReplicationAcknowledgment> WALShipper::shipBatch(
    const std::string& replica_id,
    const std::string& endpoint,
    const std::vector<WALEntry>& entries) {
    if (!mtls_client_ || !mtls_client_->isReady()) {
        std::cerr << "WALShipper: mTLS client not ready" << std::endl;
        return std::nullopt;
    }
    
    // Serialize entries to JSON for transfer
    nlohmann::json batch_json = nlohmann::json::array();
    
    for (const auto& entry : entries) {
        nlohmann::json entry_json;
        entry_json["lsn"] = entry.lsn.toString();
        entry_json["type"] = static_cast<int>(entry.type);
        entry_json["timestamp"] = entry.timestamp;
        entry_json["transaction_id"] = entry.transaction_id;
        entry_json["data"] = entry.data;
        
        batch_json.push_back(entry_json);
    }
    
    nlohmann::json request;
    request["primary_id"] = config_.primary_id;
    request["source_epoch"] = config_.source_epoch;
    request["replica_id"] = replica_id;
    
    // Serialize and potentially compress the batch
    std::string serialized_entries = batch_json.dump();
    size_t uncompressed_size = serialized_entries.size();
    std::string payload_data = {};
    bool compressed = false;
    
    // Apply compression if configured
    if (config_.compression != WALShipperConfig::CompressionType::None && 
        uncompressed_size > 1024) {  // Only compress if > 1KB
        
        if (config_.compression == WALShipperConfig::CompressionType::Zstd) {
            auto compressed_bytes = utils::zstd_compress(serialized_entries, config_.compression_level);
            if (!compressed_bytes.empty()) {
                // Convert to base64 or hex string for JSON transport
                payload_data = std::string(compressed_bytes.begin(), compressed_bytes.end());
                request["compression"] = "zstd";
                compressed = true;
                
                // Update statistics
                {
                    std::lock_guard<std::mutex> lock(stats_mutex_);
                    stats_.total_bytes_uncompressed += uncompressed_size;
                    double ratio = static_cast<double>(uncompressed_size) / compressed_bytes.size();
                    // Running average: use total_batches (count before this batch) as N-1
                    double n = static_cast<double>(stats_.total_batches);
                    stats_.avg_compression_ratio = (stats_.avg_compression_ratio * n + ratio) / (n + 1.0);
                }
            }
        } else if (config_.compression == WALShipperConfig::CompressionType::LZ4) {
            int src_size = static_cast<int>(uncompressed_size);
            int bound = LZ4_compressBound(src_size);
            std::vector<char> lz4_buf(static_cast<size_t>(bound));
            int lz4_size = LZ4_compress_default(
                serialized_entries.data(), lz4_buf.data(), src_size, bound
            );
            if (lz4_size > 0) {
                payload_data = std::string(lz4_buf.data(), static_cast<size_t>(lz4_size));
                request["compression"] = "lz4";
                compressed = true;

                // Update statistics
                {
                    std::lock_guard<std::mutex> lock(stats_mutex_);
                    stats_.total_bytes_uncompressed += uncompressed_size;
                    double ratio = static_cast<double>(uncompressed_size) / lz4_size;
                    double n = static_cast<double>(stats_.total_batches);
                    stats_.avg_compression_ratio = (stats_.avg_compression_ratio * n + ratio) / (n + 1.0);
                }
            }
        }
    }
    
    // If compression failed or not enabled, use uncompressed
    if (!compressed) {
        request["entries"] = batch_json;
        request["compression"] = "none";
        
        // Update statistics for uncompressed
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.total_bytes_uncompressed += uncompressed_size;
        }
    } else {
        // Store compressed data as binary (base64 encoded for JSON)
        request["entries_compressed"] = nlohmann::json::binary(
            std::vector<uint8_t>(payload_data.begin(), payload_data.end())
        );
        request["uncompressed_size"] = uncompressed_size;
    }
    
    // Ship via mTLS POST request.
    // Endpoint contract: /api/v1/wal/apply returns response.success=true
    // when payload was accepted (independent from eventual apply latency).
    auto response = mtls_client_->post(endpoint, "/api/v1/wal/apply", request.dump());
    
    if (!response.success) {
        std::cerr << "WALShipper: Failed to ship batch to " << endpoint 
                  << " - " << response.error << std::endl;
        return std::nullopt;
    }

    const auto expected_last_lsn = entries.back().lsn;
    const auto acknowledgment = parseAcknowledgment(
        response.body, replica_id, config_.primary_id,
        config_.source_epoch, expected_last_lsn);
    if (!acknowledgment) {
        std::cerr << "WALShipper: Invalid verified apply acknowledgement from "
                  << endpoint << std::endl;
        return std::nullopt;
    }
    
    // Update statistics
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_.total_batches++;
        stats_.total_entries_shipped += entries.size();
        
        for (const auto& entry : entries) {
            stats_.total_bytes_shipped += entry.size();
        }
    }
    
    return acknowledgment;
}

/**
 * @brief Update Replica Status.
 * @param[in,out] replica Input/output parameter.
 * @param[in] success Input parameter.
 * @param[in] bytes_shipped Input parameter.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), recordWalShipBatch(), lock().
 */
void WALShipper::updateReplicaStatus(ReplicaInfo& replica, bool success, size_t bytes_shipped) {
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    
    // Record metrics if exporter available
    if (metrics_) {
        metrics_->recordWalShipBatch(replica.replica_id, 
                                     success ? 1 : 0, 
                                     success ? bytes_shipped : 0, 
                                     success);
    }
    
    if (success) {
        replica.is_healthy = true;
        replica.last_success_ts = now;
        replica.consecutive_failures = 0;
    } else {
        replica.consecutive_failures++;
        
        if (replica.consecutive_failures >= config_.max_retries) {
            replica.is_healthy = false;
        }
        
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.failed_ships++;
        }
    }
}

/**
 * @brief Calculate Lag.
 * @param[in,out] replica Input/output parameter.
 * @details Calls: getCurrentLSN(), std::chrono::system_clock::now(), time_since_epoch(), count(), lock(), std::chrono::milliseconds(), recordWalReplicationLag(), setWalBacklogBytes().
 */
void WALShipper::calculateLag(ReplicaInfo& replica) {
    LSN current_lsn = wal_manager_->getCurrentLSN();
    
    // Calculate byte lag
    if (replica.last_confirmed_lsn.segment == current_lsn.segment) {
        replica.lag_bytes = current_lsn.offset - replica.last_confirmed_lsn.offset;
    } else {
        // Approximate lag (segment size * segment difference + offset difference)
        uint64_t segment_diff = current_lsn.segment - replica.last_confirmed_lsn.segment;
        replica.lag_bytes = segment_diff * 16 * 1024 * 1024 + current_lsn.offset;
    }
    
    // Calculate time lag
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    
    if (replica.last_success_ts > 0) {
        replica.lag_ms = now - replica.last_success_ts;
        
        // Update max lag statistic
        std::lock_guard<std::mutex> lock(stats_mutex_);
        if (std::chrono::milliseconds(replica.lag_ms) > stats_.max_lag) {
            stats_.max_lag = std::chrono::milliseconds(replica.lag_ms);
        }
    }
    
    // Record lag metrics if exporter available
    if (metrics_) {
        metrics_->recordWalReplicationLag(replica.replica_id, replica.lag_ms / 1000.0);
        metrics_->setWalBacklogBytes(replica.replica_id, static_cast<int64_t>(replica.lag_bytes));
    }
}

/**
 * @brief Health Check.
 * @param[in,out] replica Input/output parameter.
 * @details Calls: isReady(), get().
 */
void WALShipper::healthCheck(ReplicaInfo& replica) {
    // Perform health check via ping endpoint
    if (!mtls_client_ || !mtls_client_->isReady()) {
        replica.is_healthy = false;
        return;
    }
    
    auto response = mtls_client_->get(replica.endpoint, "/api/v1/health");
    replica.is_healthy = response.success;
}

// Phase 3: Adaptive batch sizing
size_t WALShipper::calculateOptimalBatchSize(double network_latency_ms,
                                             double cpu_utilization,
                                             size_t disk_iops_available) const {
    // Base batch size from config
    size_t base_batch_size = config_.batch_size;
    
    if (!config_.adaptive_batch_size) {
        return base_batch_size;
    }
    
    // Factor 1: Network latency adjustment
    // Lower latency = smaller batches (reduce lag)
    // Higher latency = larger batches (amortize overhead)
    double latency_factor = 1.0;
    if (network_latency_ms < 1.0) {
        latency_factor = 0.5;  // Very fast network, use smaller batches
    } else if (network_latency_ms < 5.0) {
        latency_factor = 0.75;
    } else if (network_latency_ms > 50.0) {
        latency_factor = 2.0;  // Slow network, use larger batches
    } else if (network_latency_ms > 20.0) {
        latency_factor = 1.5;
    }
    
    // Factor 2: CPU utilization adjustment
    // Lower CPU = larger batches (more compression)
    // Higher CPU = smaller batches (reduce load)
    double cpu_factor = 1.0;
    if (cpu_utilization < 0.3) {
        cpu_factor = 1.5;  // Low CPU, can handle larger batches
    } else if (cpu_utilization > 0.8) {
        cpu_factor = 0.6;  // High CPU, reduce batch size
    }
    
    // Factor 3: Disk IOPS adjustment
    // Higher IOPS available = larger batches (maximize throughput)
    double iops_factor = 1.0;
    if (disk_iops_available > 50000) {
        iops_factor = 1.5;  // Abundant IOPS, use larger batches
    } else if (disk_iops_available < 10000) {
        iops_factor = 0.7;  // Limited IOPS, smaller batches
    }
    
    // Combine factors
    double combined_factor = latency_factor * cpu_factor * iops_factor;
    size_t optimal_batch_size = static_cast<size_t>(base_batch_size * combined_factor);
    
    // Clamp to configured min/max
    optimal_batch_size = std::max(optimal_batch_size, config_.min_batch_size);
    optimal_batch_size = std::min(optimal_batch_size, config_.max_batch_size);
    
    return optimal_batch_size;
}

// Phase 3: Intelligent compression selection
WALShipperConfig::CompressionType WALShipper::selectCompressionType(
    size_t payload_size,
    bool is_repetitive,
    double cpu_utilization) const {
    
    // Small payloads: No compression (overhead not worth it)
    if (payload_size < 4096) {  // < 4KB
        return WALShipperConfig::CompressionType::None;
    }
    
    // CPU constrained: Use no compression
    if (cpu_utilization > 0.85) {
        return WALShipperConfig::CompressionType::None;
    }
    
    // Medium CPU load and repetitive data: Use Zstd
    if (is_repetitive && cpu_utilization < 0.7) {
        return WALShipperConfig::CompressionType::Zstd;
    }
    
    // High CPU load but still acceptable: Use LZ4
    if (cpu_utilization < 0.85) {
        return WALShipperConfig::CompressionType::LZ4;  // Faster than Zstd
    }
    
    // Default: No compression
    return WALShipperConfig::CompressionType::None;
}

/**
 * @brief ============================================================================ Snapshot transfer: chunked delivery with per-chunk SHA-256 checksums ============================================================================
 * @param[in] data Input parameter.
 * @param[in] size Input parameter.
 * @return Return value.
 * @details Calls: SHA256(), std::setw(), std::setfill(), str().
 */

static std::string chunkSha256(const uint8_t* data, size_t size) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (size == 0) {
        static const uint8_t kEmpty[1] = {0};
        SHA256(kEmpty, 0, hash);
    } else {
        SHA256(data, size, hash);
    }
    std::ostringstream oss = {};
    for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(hash[i]);
    }
    return oss.str();
}

/**
 * @brief Base64 Encode.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
static std::string base64Encode(const std::vector<uint8_t>& data) {
    static constexpr char kB64Chars[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out = {};
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const uint8_t b0 = data[i];
        const uint8_t b1 = (i + 1 < data.size()) ? data[i + 1] : 0;
        const uint8_t b2 = (i + 2 < data.size()) ? data[i + 2] : 0;
        out += kB64Chars[(b0 >> 2) & 0x3F];
        out += kB64Chars[((b0 & 0x03) << 4) | ((b1 >> 4) & 0x0F)];
        out += (i + 1 < data.size()) ? kB64Chars[((b1 & 0x0F) << 2) | ((b2 >> 6) & 0x03)] : '=';
        out += (i + 2 < data.size()) ? kB64Chars[b2 & 0x3F] : '=';
    }
    return out;
}

/* static */ bool WALShipper::verifyChunkChecksum(const SnapshotChunk& chunk) {
    const std::string computed =
        chunkSha256(chunk.data.data(),chunk.data.size());
    return computed == chunk.checksum;
}

/**
 * @brief Send Snapshot.
 * @param[in] replica_id Identifier of the replica.
 * @param[in] chunks Input parameter.
 * @return Return value.
 * @details Calls: empty(), verifyChunkChecksum(), std::to_string(), lock(), find(), end(), spdlog::info(), front().
 */
SnapshotTransferResult WALShipper::sendSnapshot(const std::string& replica_id,
                                                  const std::vector<SnapshotChunk>& chunks) {
    SnapshotTransferResult result = {};

    if (chunks.empty()) {
        result.error_message = "No chunks to transfer";
        return result;
    }

    // Verify all chunks before starting the transfer
    for (const auto& chunk : chunks) {
        if (!verifyChunkChecksum(chunk)) {
            result.error_message = "Chunk checksum verification failed before transfer: "
                                   "chunk_index=" + std::to_string(chunk.chunk_index);
            return result;
        }
    }

    // Look up replica endpoint
    std::string endpoint = {};
    {
        std::lock_guard<std::mutex> lock(replicas_mutex_);
        auto it = replicas_.find(replica_id);
        if (it == replicas_.end()) {
            result.error_message = "Unknown replica: " + replica_id;
            return result;
        }
        endpoint = it->second.endpoint;
    }

    spdlog::info("WALShipper: beginning snapshot transfer to replica={} "
                 "snapshot_index={} total_chunks={}",
                 replica_id,
                 chunks.empty() ? 0 : chunks.front().snapshot_index,
                 chunks.size());

    for (const auto& chunk : chunks) {
        // Retry loop per chunk to tolerate transient network interruptions
        bool chunk_ok = false;
        size_t attempt = 0;
        uint64_t retry_delay_ms = config_.retry_delay_ms;

        while (attempt < config_.max_retries && !chunk_ok) {
            ++attempt;

            // Serialize the chunk fields to JSON and POST to the replica's
            // snapshot chunk endpoint, mirroring the existing shipBatch pattern.
            // Binary data is base64-encoded to avoid the 2× size penalty of
            // hex encoding while remaining JSON-compatible.
            bool sent = false;
            if (mtls_client_ && mtls_client_->isReady()) {
                // Base64-encode the chunk payload to avoid the 2× overhead of
                // hex encoding, while staying within JSON string constraints.
                nlohmann::json body = {
                    {"snapshot_index", chunk.snapshot_index},
                    {"snapshot_term",  chunk.snapshot_term},
                    {"chunk_index",    chunk.chunk_index},
                    {"total_chunks",   chunk.total_chunks},
                    {"last_chunk",     chunk.last_chunk},
                    {"checksum",       chunk.checksum},
                    {"data_b64",       base64Encode(chunk.data)}
                };
                auto resp = mtls_client_->post(endpoint,
                                               "/api/v1/snapshot/chunk",
                                               body);
                sent = resp.success;
            } else {
                // No configured/ready mTLS client: fail in production.
                // In test builds (THEMIS_TEST_BUILD), simulate success so that
                // unit tests that don't wire up a real transport still work.
                // This path is compile-time gated and never active in regular
                // production builds.
#if defined(THEMIS_TEST_BUILD)
                spdlog::debug("WALShipper: THEMIS_TEST_BUILD – simulating chunk send "
                              "chunk_index={}", chunk.chunk_index);
                sent = true;
#else
                spdlog::error("WALShipper: mTLS client not configured or not ready; "
                              "refusing to send snapshot chunk {} to {}",
                              chunk.chunk_index, replica_id);
                sent = false;
#endif
            }

            if (sent) {
                chunk_ok = true;
                result.chunks_sent++;
                result.bytes_sent += chunk.data.size();

                // Update statistics
                {
                    std::lock_guard<std::mutex> slock(stats_mutex_);
                    stats_.total_snapshot_chunks_sent++;
                    stats_.total_snapshot_bytes_sent += chunk.data.size();
                }
            } else {
                spdlog::warn("WALShipper: chunk send failed "
                             "replica={} chunk_index={} attempt={}/{}",
                             replica_id, chunk.chunk_index, attempt, config_.max_retries);

                if (attempt < config_.max_retries) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(retry_delay_ms));
                    retry_delay_ms = std::min(retry_delay_ms * 2,
                                              config_.max_retry_delay_ms);
                }
            }
        }

        if (!chunk_ok) {
            result.error_message =
                "Failed to send chunk " + std::to_string(chunk.chunk_index) +
                " to replica " + replica_id + " after " +
                std::to_string(config_.max_retries) + " attempts";
            spdlog::error("WALShipper: {}", result.error_message);
            return result;
        }
    }

    result.success = true;
    spdlog::info("WALShipper: snapshot transfer complete to replica={} "
                 "chunks_sent={} bytes_sent={}",
                 replica_id, result.chunks_sent, result.bytes_sent);
    return result;
}

} // namespace themis::sharding
