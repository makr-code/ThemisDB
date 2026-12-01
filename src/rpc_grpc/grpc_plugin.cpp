/**
 * @file grpc_plugin.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.2
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "grpc_plugin.h"
#include "rpc_grpc/rpc_grpc_api_contract.h"
#include "core/production_mode.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <memory>

namespace themis {
namespace plugins {
namespace rpc {
namespace grpc_plugin {

namespace {

bool tryParseConfigInt(const std::string& value, int& parsed_value) noexcept {
    try {
        parsed_value = std::stoi(value);
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::out_of_range&) {
        return false;
    }
}

bool isLoopbackHost(const std::string& host) {
    std::string normalized = host;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return normalized == "localhost" ||
           normalized == "127.0.0.1" ||
           normalized == "::1" ||
           normalized == "[::1]";
}

} // namespace

// ============================================================================
// GRPCServer Implementation
// ============================================================================

GRPCServer::GRPCServer() {
    stats_.total_requests = 0;
    stats_.successful_requests = 0;
    stats_.failed_requests = 0;
    stats_.active_connections = 0;
}

GRPCServer::~GRPCServer() {
    if (running_) {
        stop();
    }
}

RPCProtocol GRPCServer::getProtocol() const {
    return RPCProtocol::GRPC;
}

/**
 * @brief Initialize.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::to_string().
 */
bool GRPCServer::initialize(const RPCServerConfig& config) {
    if (config.host.empty()) {
        spdlog::error("[RPC-E8302] Server initialization rejected: empty host");
        return false;
    }

    if (config.tls_enabled) {
        if (config.tls_cert_path.empty() || config.tls_key_path.empty() ||
            config.tls_ca_cert_path.empty()) {
            spdlog::error(
                "[RPC-E8302] Server initialization rejected: incomplete TLS configuration");
            return false;
        }

        auto is_readable_file = [](const std::string& path) {
            std::ifstream file(path, std::ios::binary);
            return file.good();
        };
        std::vector<std::string> unreadable_paths;
        if (!is_readable_file(config.tls_cert_path)) {
            unreadable_paths.push_back(config.tls_cert_path);
        }
        if (!is_readable_file(config.tls_key_path)) {
            unreadable_paths.push_back(config.tls_key_path);
        }
        if (!is_readable_file(config.tls_ca_cert_path)) {
            unreadable_paths.push_back(config.tls_ca_cert_path);
        }
        if (!unreadable_paths.empty()) {
            std::ostringstream oss;
            bool first = true;
            for (const auto& unreadable_path : unreadable_paths) {
                if (!first) {
                    oss << ", ";
                }
                oss << unreadable_path;
                first = false;
            }
            spdlog::error(
                "[RPC-E8302] Server initialization rejected: TLS certificate files are not readable: {}",
                oss.str());
            return false;
        }
    }

    config_ = config;
    if (config_.host.empty()) {
        std::cerr << "[RPC-E8302] gRPC server initialization rejected: empty host" << std::endl;
        return false;
    }

    if (config_.port == 0) {
        // 0 is valid for OS-assigned loopback ports, but callers must deliberately choose it.
        // We only reject missing TLS material, not the ephemeral-port signaling itself.
    }

    if (config_.tls_enabled) {
        if (config_.tls_cert_path.empty() || config_.tls_key_path.empty() ||
            config_.tls_ca_cert_path.empty()) {
            std::cerr << "[RPC-E8302] gRPC server initialization rejected: TLS config incomplete"
                      << std::endl;
            return false;
        }

        const std::array<std::string, 3> paths = {
            config_.tls_cert_path,
            config_.tls_key_path,
            config_.tls_ca_cert_path,
        };

        for (const auto& path : paths) {
            if (path.empty()) {
                std::cerr << "[RPC-E8302] gRPC server initialization rejected: empty TLS path" << std::endl;
                return false;
            }
            std::error_code ec;
            if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
                std::cerr << "[RPC-E8302] gRPC server initialization rejected: missing TLS file: "
                          << path << std::endl;
                return false;
            }
            std::ifstream stream(path, std::ios::binary);
            if (!stream) {
                std::cerr << "[RPC-E8302] gRPC server initialization rejected: unreadable TLS file: "
                          << path << std::endl;
                return false;
            }
        }
    }

    server_address_ = config_.host + ":" + std::to_string(config_.port);
    return true;
}

/**
 * @brief Start.
 * @return True when the operation succeeds.
 * @details Calls: configureCredentials(), what(), clear(), AddListeningPort(), find(), end(), tryParseConfigInt(), AddChannelArgument().
 */
bool GRPCServer::start() {
    if (running_) {
        std::cerr << "[RPC-E8300] Server start rejected: already running" << std::endl;
        return false;
    }

    try {
        return startWithCredentials(configureCredentials());
    } catch (const std::exception& e) {
        std::cerr << "[RPC-E8302] Server start failed: credentials configuration error — "
                  << e.what() << std::endl;
        admin_address_.clear();
        return false;
    }
}

bool GRPCServer::startWithCredentials(
    std::shared_ptr<grpc::ServerCredentials> credentials) {
    if (running_) {
        std::cerr << "[RPC-E8300] Server start rejected: already running" << std::endl;
        return false;
    }
    if (!credentials) {
        std::cerr << "[RPC-E8302] Server start failed: credentials are null" << std::endl;
        admin_address_.clear();
        return false;
    }

    try {
        grpc::ServerBuilder builder;
        builder.AddListeningPort(server_address_, credentials);

        // ---- v0.2.0: keepalive tuning ----------------------------------------
        auto ka_it = config_.extra_config.find("keepalive_time_ms");
        if (ka_it != config_.extra_config.end()) {
            int ms = 0;
            if (tryParseConfigInt(ka_it->second, ms)) {
                builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIME_MS, ms);
            }
        }
        auto kt_it = config_.extra_config.find("keepalive_timeout_ms");
        if (kt_it != config_.extra_config.end()) {
            int ms = 0;
            if (tryParseConfigInt(kt_it->second, ms)) {
                builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIMEOUT_MS, ms);
            }
        }

        // ---- v0.2.0: admin port binding ----------------------------------------
        auto ap_it = config_.extra_config.find("admin_port");
        if (ap_it != config_.extra_config.end()) {
            int admin_port = 0;
            if (tryParseConfigInt(ap_it->second, admin_port)
                && admin_port > 0 && admin_port < 65536) {
                if (!config_.tls_enabled &&
                    (!isLoopbackHost(config_.host) ||
                     themis::core::ProductionMode::isEnabled())) {
                    std::cerr << "[RPC-E8302] gRPC admin listener rejected: plaintext "
                                 "credentials are permitted only on development loopback binds"
                              << std::endl;
                    admin_address_.clear();
                    return false;
                }

                admin_address_ = config_.host + ":" + std::to_string(admin_port);
                if (!config_.tls_enabled) {
                    std::cerr << "[RPC-W/GAP-016] GRPCServer: development admin listener "
                              << admin_address_
                              << " uses plaintext credentials on loopback."
                              << std::endl;
                }
                builder.AddListeningPort(admin_address_, credentials);
            } else {
                admin_address_.clear();
            }
        }

        // Register all services
        if (services_.empty()) {
            std::cerr << "[RPC-W] Server start with no registered services" << std::endl;
        }
        for (auto* service : services_) {
            if (!service) {
                std::cerr << "[RPC-E8301] Server start rejected: null service pointer" << std::endl;
                admin_address_.clear();
                return false;
            }
            builder.RegisterService(service);
        }
        // gRPC requires at least one completion queue or a registered sync service.
        if (services_.empty()) {
            idle_cq_ = builder.AddCompletionQueue();
        }

        // Max message sizes
        builder.SetMaxReceiveMessageSize(
            static_cast<int>(::themis::rpc_grpc::kDefaultMaxReceiveMessageBytes));
        builder.SetMaxSendMessageSize(
            static_cast<int>(::themis::rpc_grpc::kDefaultMaxSendMessageBytes));

        server_ = builder.BuildAndStart();

        if (server_) {
            {
                std::lock_guard<std::mutex> lock(tls_mutex_);
                credentials_ = std::move(credentials);
            }
            running_ = true;
            start_time_ = std::chrono::steady_clock::now();
            std::cout << "gRPC server listening on " << server_address_ << std::endl;
            if (!admin_address_.empty()) {
                std::cout << "gRPC admin port bound on " << admin_address_ << " using "
                          << (config_.tls_enabled
                                  ? (config_.auth_required ? "mTLS" : "TLS")
                                  : "development-loopback plaintext")
                          << " credentials" << std::endl;
            }

            // v0.3.0: mark global health as SERVING
            setServiceHealth("", true);

            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                stats_.uptime_seconds = 0;
            }
            return true;
        } else {
            std::cerr << "[RPC-E8306] Server start failed: BuildAndStart() returned nullptr" << std::endl;
            admin_address_.clear();
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[RPC-E8306] Server start failed: unexpected exception — "
                  << e.what() << std::endl;
        admin_address_.clear();
        return false;
    }
}

/**
 * @brief Stop.
 * @details Calls: lock(), Shutdown(), Next(), reset(), what().
 */
void GRPCServer::stop() {
    // Phase 3: Deterministic shutdown with explicit diagnostics
    if (!server_ || !running_) {
        std::cerr << "[RPC-W] Server stop called but not running" << std::endl;
        return;
    }

    try {
        std::cout << "[RPC-I] Shutting down gRPC server..." << std::endl;
        
        // Mark all services as NOT_SERVING (graceful degradation)
        {
            std::lock_guard<std::mutex> lock(health_mutex_);
            for (auto& kv : health_states_) {
                kv.second = false;
            }
        }

        // Shutdown server (blocks until all in-flight RPCs complete or timeout)
        server_->Shutdown();

        // Drain idle completion queue if present
        if (idle_cq_) {
            idle_cq_->Shutdown();
            void* tag = nullptr;
            bool ok = false;
            while (idle_cq_->Next(&tag, &ok)) {
                // Drain all remaining messages
            }
            idle_cq_.reset();
        }

        running_ = false;
        std::cout << "[RPC-I] gRPC server stopped successfully" << std::endl;

    } catch (const std::exception& e) {
        std::cerr << "[RPC-E8306] Server stop failed: " << e.what() << std::endl;
        running_ = false;
    }
}

/**
 * @brief Register Service.
 * @param[in,out] service_impl Input/output parameter.
 * @details Calls: push_back(), size().
 */
void GRPCServer::registerService(void* service_impl) {
    // Phase 3: Bounded registration with explicit error handling
    if (!service_impl) {
        std::cerr << "[RPC-E8301] Service registration failed: null service pointer" << std::endl;
        return;
    }

    if (running_) {
        std::cerr << "[RPC-E8300] Service registration rejected: server already running "
                  << "(register services before start())" << std::endl;
        return;
    }

    // Idempotent check: verify same service not registered twice
    auto* service = static_cast<grpc::Service*>(service_impl);
    for (auto* existing : services_) {
        if (existing == service) {
            std::cerr << "[RPC-W] Service registration: service already registered (idempotent)"
                      << std::endl;
            return;
        }
    }

    services_.push_back(service);
    std::cout << "[RPC-I] Service registered (count=" <<services_.size() << ")" << std::endl;
}

std::string GRPCServer::getAddress() const {
    return server_address_;
}

bool GRPCServer::isRunning() const {
    return running_.load(std::memory_order_acquire);
}

RPCServerStats GRPCServer::getStats() const {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

/**
 * @brief Reset Stats.
 * @details Calls: lock().
 */
void GRPCServer::resetStats() {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_ = RPCServerStats{};
}

bool GRPCServer::reloadTls(const std::string& cert_path,
                             const std::string& key_path,
                             const std::string& ca_path)
{
    if (!running_) {
        std::cerr << "[RPC-E8300] TLS reload rejected: server not running" << std::endl;
        return false;
    }
    if (!config_.tls_enabled) {
        std::cerr << "[RPC-E8302] TLS reload rejected: TLS not enabled in config" << std::endl;
        return false;
    }
    if (cert_path.empty() || key_path.empty() || ca_path.empty()) {
        std::cerr << "[RPC-E8302] TLS reload rejected: empty certificate paths" << std::endl;
        return false;
    }

    try {
        std::string cert, key, ca;
        try {
            cert = loadFile(cert_path);
            key  = loadFile(key_path);
            ca   = loadFile(ca_path);
        } catch (const std::exception& e) {
            std::cerr << "[RPC-E8302] TLS reload failed: file load error — "
                      << e.what() << " (listener unchanged)" << std::endl;
            return false;
        }

        if (cert.empty() || key.empty()) {
            std::cerr << "[RPC-E8302] TLS reload failed: certificate or key is empty "
                      << "(listener unchanged)" << std::endl;
            return false;
        }

        const auto candidate_credentials =
            buildSslCredentials(cert, key, ca, config_.auth_required);
        if (!candidate_credentials) {
            std::cerr << "[RPC-E8302] TLS reload failed: credential construction returned null "
                      << "(listener unchanged)" << std::endl;
            return false;
        }

        auto previous_config = config_;
        auto updated_config = previous_config;
        updated_config.tls_cert_path = cert_path;
        updated_config.tls_key_path = key_path;
        updated_config.tls_ca_cert_path = ca_path;

        std::shared_ptr<grpc::ServerCredentials> previous_credentials;
        {
            std::lock_guard<std::mutex> lock(tls_mutex_);
            previous_credentials = credentials_;
        }

        std::map<std::string, bool> previous_health_states;
        {
            std::lock_guard<std::mutex> lock(health_mutex_);
            previous_health_states = health_states_;
        }
        const auto restore_health_states = [this, &previous_health_states]() noexcept {
            std::lock_guard<std::mutex> lock(health_mutex_);
            health_states_.swap(previous_health_states);
        };

        // A gRPC listener cannot adopt credentials after BuildAndStart().
        // Drain it and start a new listener using this validated credential
        // object so the files cannot change between validation and activation.
        stop();
        config_ = std::move(updated_config);
        if (startWithCredentials(candidate_credentials)) {
            restore_health_states();
            std::cerr << "[RPC-I] TLS listener restarted with new certificates (cert_path="
                      << cert_path << ")" << std::endl;
            return true;
        }

        // Preserve availability when new credentials cannot start the listener.
        config_ = std::move(previous_config);
        if (previous_credentials && startWithCredentials(previous_credentials)) {
            restore_health_states();
            std::cerr << "[RPC-E8302] TLS reload failed to start with new credentials; "
                         "previous listener configuration restored" << std::endl;
            return false;
        }

        std::cerr << "[RPC-E8306] TLS reload and rollback both failed; server remains stopped"
                  << std::endl;
        return false;

    } catch (const std::exception& e) {
        std::cerr << "[RPC-E8306] TLS reload failed: unexpected error — "
                  << e.what() << std::endl;
        return false;
    }
}

// ============================================================================
// v0.2.0 — Admin Address
// ============================================================================

std::string GRPCServer::getAdminAddress() const {
    return admin_address_;
}

/**
 * @brief ============================================================================ v0.
 * @param[in] service_name Name of the service.
 * @param[in] serving Input parameter.
 * @details 3.0 — Health Service ============================================================================ Calls: lock().
 */

void GRPCServer::setServiceHealth(const std::string& service_name, bool serving) {
    std::lock_guard<std::mutex> lock(health_mutex_);
    health_states_[service_name] = serving;
}

bool GRPCServer::isServiceHealthy(const std::string& service_name) const {
    /**
     * @brief Lock.
     * @param[in] health_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(health_mutex_);
    auto it = health_states_.find(service_name);
    if (it == health_states_.end()) return true; // not tracked → assume SERVING
    return it->second;
}

/**
 * @brief ============================================================================ v0.
 * @param[in] method Input parameter.
 * @return Return value.
 * @details 3.0 — Interceptor Metrics ============================================================================ Calls: find(), end(), emplace().
 */

GRPCServer::MethodMetrics& GRPCServer::methodMetricsLocked(const std::string& method) {
    auto it = method_metrics_.find(method);
    if (it == method_metrics_.end()) {
        it = method_metrics_.emplace(method,
                                     std::make_unique<MethodMetrics>()).first;
    }
    return *it->second;
}

/**
 * @brief Record RPC.
 * @param[in] method Input parameter.
 * @param[in] success Input parameter.
 * @param[in] duration_ms Input parameter.
 */
void GRPCServer::recordRPC(const std::string& method, bool success,
                             uint64_t duration_ms)
{
    {
        /**
         * @brief Lock.
         * @param[in] metrics_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(metrics_mutex_);
        auto& m = methodMetricsLocked(method);
        ++m.requests;
        if (!success) {
          ++m.errors;
        }
        m.latency_ms += duration_ms;
    }

    {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(stats_mutex_);
        ++stats_.total_requests;
        if (success) {
          ++stats_.successful_requests;
        }
        else         ++stats_.failed_requests;
    }

    // Emit access log entry
    const int status_code = success ? 0 : 2; // 0=OK, 2=UNKNOWN
    logAccess(method, status_code, duration_ms, "");
}

// ============================================================================
// v0.3.0 — Prometheus Metrics Text
// ============================================================================

std::string GRPCServer::getMetricsText() const {
    std::ostringstream out = {};

    // Snapshot method-level counters
    std::unordered_map<std::string, uint64_t> reqs, errs, lats;
    {
        /**
         * @brief Lock.
         * @param[in] metrics_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(metrics_mutex_);
        for (const auto& kv : method_metrics_) {
            reqs[kv.first] = kv.second->requests.load();
            errs[kv.first] = kv.second->errors.load();
            lats[kv.first] = kv.second->latency_ms.load();
        }
    }

    if (reqs.empty()) {
      return "";
    }

    // grpc_server_requests_total
    out << "# HELP grpc_server_requests_total Total gRPC requests received.\n";
    out << "# TYPE grpc_server_requests_total counter\n";
    for (const auto& kv : reqs)
        out << "grpc_server_requests_total{method=\"" << kv.first << "\"} "
            << kv.second << "\n";

    // grpc_server_errors_total
    out << "# HELP grpc_server_errors_total Total gRPC requests that returned non-OK status.\n";
    out << "# TYPE grpc_server_errors_total counter\n";
    for (const auto& kv : errs)
        out << "grpc_server_errors_total{method=\"" << kv.first << "\"} "
            << kv.second << "\n";

    // grpc_server_latency_ms_total
    out << "# HELP grpc_server_latency_ms_total Cumulative call latency in milliseconds.\n";
    out << "# TYPE grpc_server_latency_ms_total counter\n";
    for (const auto& kv : lats)
        out << "grpc_server_latency_ms_total{method=\"" << kv.first << "\"} "
            << kv.second << "\n";

    // grpc_server_active_connections
    uint64_t active = 0;
    {
        /**
         * @brief Lock.
         * @param[in] stats_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(stats_mutex_);
        active = stats_.active_connections;
    }
    out << "# HELP grpc_server_active_connections Current number of active gRPC connections.\n";
    out << "# TYPE grpc_server_active_connections gauge\n";
    out << "grpc_server_active_connections " << active << "\n";

    return out.str();
}

// ============================================================================
// v0.3.0 — Structured Access Log
// ============================================================================

void GRPCServer::setAccessLogSink(std::function<void(const std::string&)> sink) {
    /**
     * @brief Lock.
     * @param[in] log_sink_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(log_sink_mutex_);
    access_log_sink_ = std::move(sink);
}

/**
 * @brief Log Access.
 * @param[in] method Input parameter.
 * @param[in] status_code Input parameter.
 * @param[in] duration_ms Input parameter.
 * @param[in] client_cn Input parameter.
 */
void GRPCServer::logAccess(const std::string& method, int status_code,
                             uint64_t duration_ms,
                             const std::string& client_cn)
{
    std::function<void(const std::string&)> sink_copy;
    {
        /**
         * @brief Lock.
         * @param[in] log_sink_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(log_sink_mutex_);
        if (!access_log_sink_) {
          return;
        }
        sink_copy = access_log_sink_;
    }

    // Build a minimal JSON object (no external JSON library required)
    auto jsEscape = [](const std::string& s) {
        std::string out = {};
        out.reserve(s.size() + 2);
        out += '"';
        for (char c : s) {
            if      (c == '"') {
              out += "\\\"";
            }
            else if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else                out += c;
        }
        out += '"';
        return out;
    };

    std::ostringstream js = {};
    js << "{"
       << "\"timestamp_ms\":" << std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch()).count()
       << ",\"method\":"      << jsEscape(method)
       << ",\"status_code\":" << status_code
       << ",\"duration_ms\":" << duration_ms
       << ",\"client_cn\":"   << jsEscape(client_cn)
       << "}";

    sink_copy(js.str());
}

// ============================================================================
// Internal helpers
// ============================================================================

/**
 * @brief Load File.
 * @param[in] path Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: file(), rdbuf(), str().
 */
std::string GRPCServer::loadFile(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
      throw std::runtime_error("Failed to open file: " + path);
    }
    std::ostringstream buf = {};
    buf << file.rdbuf();
    return buf.str();
}

std::shared_ptr<grpc::ServerCredentials>
GRPCServer::configureCredentials() {
    // Phase 3: Fail-closed credential configuration with explicit validation
    if (!config_.tls_enabled) {
        std::cerr << "[RPC-W/GAP-016] GRPCServer: TLS is disabled — using insecure gRPC "
                     "credentials. All gRPC traffic is unencrypted. "
                     "Enable TLS in production (CWE-295)." << std::endl;
        return grpc::InsecureServerCredentials();
    }

    try {
        // Validate paths exist and are readable (fail-closed)
        if (config_.tls_cert_path.empty() || config_.tls_key_path.empty() || 
            config_.tls_ca_cert_path.empty()) {
            throw std::runtime_error("TLS configuration incomplete: empty certificate paths");
        }

        std::string cert, key, ca;
        try {
            cert = loadFile(config_.tls_cert_path);
            key  = loadFile(config_.tls_key_path);
            ca   = loadFile(config_.tls_ca_cert_path);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string("Failed to load TLS files: ") + e.what());
        }

        if (cert.empty() || key.empty()) {
            throw std::runtime_error("TLS certificate or key is empty");
        }

        return buildSslCredentials(cert, key, ca, config_.auth_required);

    } catch (const std::exception& e) {
        std::cerr << "[RPC-E8302] CRITICAL: Failed to configure TLS: " << e.what() 
                  << std::endl;
        std::cerr << "[RPC-E8302] Server will NOT start with insecure credentials for security"
                  << std::endl;
        throw std::runtime_error("TLS configuration failed - aborting for security");
    }
}

std::shared_ptr<grpc::ServerCredentials>
GRPCServer::buildSslCredentials(const std::string& cert_pem,
                                  const std::string& key_pem,
                                  const std::string& ca_pem,
                                  bool require_client_cert)
{
    // Phase 3: Explicit validation before building credentials
    if (cert_pem.empty() || key_pem.empty()) {
        throw std::runtime_error("Certificate or key PEM is empty");
    }

    try {
        grpc::SslServerCredentialsOptions ssl_opts;

        if (require_client_cert) {
            ssl_opts.client_certificate_request =
                GRPC_SSL_REQUEST_AND_REQUIRE_CLIENT_CERTIFICATE_AND_VERIFY;
            std::cout << "[RPC-I] gRPC server configured for mutual TLS (mTLS)" << std::endl;
        } else {
            ssl_opts.client_certificate_request =
                GRPC_SSL_DONT_REQUEST_CLIENT_CERTIFICATE;
            std::cout << "[RPC-I] gRPC server configured for server-side TLS only" << std::endl;
        }

        ssl_opts.pem_root_certs = ca_pem;

        grpc::SslServerCredentialsOptions::PemKeyCertPair pair;
        pair.private_key = key_pem;
        pair.cert_chain  = cert_pem;
        ssl_opts.pem_key_cert_pairs.push_back(pair);

        return grpc::SslServerCredentials(ssl_opts);

    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Failed to build SSL credentials: ") + e.what());
    }
}

const char* GRPCPlugin::getName() const {
    return "grpc";
}

const char* GRPCPlugin::getVersion() const {
    return "2.0.0";
}

PluginType GRPCPlugin::getType() const {
    return PluginType::CUSTOM;
}

PluginCapabilities GRPCPlugin::getCapabilities() const {
    PluginCapabilities caps;
    caps.supports_streaming     = true;
    caps.supports_batching      = true;
    caps.thread_safe            = true;
    caps.supports_transactions  = false;
    caps.gpu_accelerated        = false;
    return caps;
}

/**
 * @brief Initialize.
 * @param[in] config_json Input parameter.
 * @return True when the operation succeeds.
 * @details Implements initialize without additional internal calls.
 */
bool GRPCPlugin::initialize(const char* config_json) {
    (void)config_json;
    initialized_ = true;
    return true;
}

/**
 * @brief Shutdown.
 * @details Implements shutdown without additional internal calls.
 */
void GRPCPlugin::shutdown() {
    initialized_ = false;
}

/**
 * @brief Get Instance.
 * @return Pointer to the result.
 * @details Implements getInstance without additional internal calls.
 */
void* GRPCPlugin::getInstance() {
    return this;
}

/**
 * @brief Create Server.
 * @return Return value.
 * @details Implements createServer without additional internal calls.
 */
std::unique_ptr<IRPCServer> GRPCPlugin::createServer() {
    return std::make_unique<GRPCServer>();
}

RPCProtocol GRPCPlugin::getProtocol() const {
    return RPCProtocol::GRPC;
}

uint16_t GRPCPlugin::getDefaultPort() const {
    return 50051;
}

const char* GRPCPlugin::getProtocolDescription() const {
    return "gRPC - High-performance RPC framework using HTTP/2 and Protocol Buffers";
}

} // namespace grpc_plugin
} // namespace rpc
} // namespace plugins
} // namespace themis

// ============================================================================
// Plugin Export
// ============================================================================

extern "C" {

/**
 * @brief Create Plugin.
 * @return Pointer to the result.
 * @details Calls: release().
 */
themis::plugins::IThemisPlugin* createPlugin() {
    auto plugin = std::make_unique<themis::plugins::rpc::grpc_plugin::GRPCPlugin>();
    return plugin.release();
}

/**
 * @brief Destroy Plugin.
 * @param[in,out] plugin Input/output parameter.
 * @details Implements destroyPlugin without additional internal calls.
 */
void destroyPlugin(themis::plugins::IThemisPlugin* plugin) {
    delete plugin;
}

} // extern "C"
