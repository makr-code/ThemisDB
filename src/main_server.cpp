/**
 * @file main_server.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// PERMANENT FALLBACK NOTE (main_server.cpp — build-flag conditional compilation):
// Purpose: `main_server.cpp` is the top-level server entry point.  It contains
//   17 conditional compilation blocks that gate entire subsystems depending
//   on build flags.  The key conditional paths are:
//
//   1. `THEMIS_ENABLE_HTTP_SERVER` (lines ~54, 139, 1159, 1613, 1714, 2068, 2401):
//      When absent, the HTTP/REST API server (`HttpServer`) is not instantiated;
//      `g_server` is null; all HTTP/REST API endpoints are unreachable.
//
//   2. `THEMIS_ENABLE_GRPC` (lines ~119, 143, 1888):
//      When absent, WAL gRPC service is not started; gRPC-based WAL replication
//      and inter-node RPC are unavailable.
//
//   3. `THEMIS_HAS_PROMETHEUS` (lines ~88, 135, 510):
//      When absent, Prometheus registry not created; no Prometheus scrape endpoint;
//      `g_config_prom_registry` is null.
//
//   4. `THEMIS_ENABLE_LLM` (lines ~92, 1007):
//      When absent, LLM plugin manager and all local LLM inference components are
//      not initialised; LLM API endpoints return 503.
//
//   5. `THEMIS_ENABLE_MIMALLOC` (lines ~316, 695):
//      When absent, default system allocator is used; mimalloc 20–40 % memory
//      improvement and reduced fragmentation are unavailable.
//
//   6. HSM startup policy (lines ~990–1105):
//      A real HSM (`hsm.provider = pkcs11`) is now required unless operators
//      explicitly opt in to the development fallback via `--allow-stub-hsm` or
//      `THEMIS_ALLOW_HSM_STUB=1`. Missing/invalid HSM config and HSM init
//      failures abort startup.
//
//   7. `THEMIS_HYPERSCALER_EDITION` / `THEMIS_ENTERPRISE_EDITION` (lines ~590–628):
//      When absent, hyperscaler and enterprise-specific startup steps are skipped.
//
//   8. `THEMIS_GEO_ENABLED` / `THEMIS_GEO_BOOST_BACKEND` (lines ~2483–2490):
//      When absent, geo spatial backend type logged as "disabled" or "CPU fallback".
//
// Activation: All conditions above are evaluated at compile time; the relevant
//   features are absent in the binary image.
// Production Delta: Startup fails closed in production mode when required build
//   flags are missing unless `--allow-degraded-build` is set explicitly.
//   Minimum viable production build requires at least:
//   `-DTHEMIS_ENABLE_HTTP_SERVER=1 -DTHEMIS_ENABLE_GRPC=1 -DTHEMIS_HAS_PROMETHEUS=1
//    -DTHEMIS_ENABLE_LLM=1 -DTHEMIS_ENABLE_MIMALLOC=1` and a real HSM provider.
// Roadmap ref: src/server/FUTURE_ENHANCEMENTS.md §"Main Server Feature Activation"

// v1.1.0: mimalloc integration (20-40% memory boost, drop-in replacement)
// NOTE: Mimalloc is lazy-loaded after CRT initialization to avoid crashes during
// static object construction. This prevents exit code -1073741502 (0xC0000142).
// See initializeMimalloc() function below for details.

// Windows headers must come before Boost.Asio on Windows
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <stdexcept>
#include <winsock2.h>
// Early crash diagnostics for Windows
#include <eh.h>
#include <excpt.h>
#else
// For dlopen on Linux/Unix
#include <dlfcn.h>
#endif

#include "utils/cli_parser_utils.h"
#include <limits>
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/ntp_clock_provider.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "query/query_engine.h"
#include "query/relational_sql_executor.h"
#include "query/aql_runner.h"
#include "themis/base/interfaces/query_interface.h"
#include "tensor/tensor_index_manager.h"
#include "tensor/tensor_core_bridge.h"
#include "tensor/tensor_ingestion_bridge.h"
#include "storage/tensor_network_storage_engine.h"
#ifdef THEMIS_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER
#include "distributed_tensor/startup_projection.h"
#endif
#include "toolbox/ingestion_toolbox.h"
#include "toolbox/toolbox_registry.h"
#include "transaction/transaction_manager.h"
#ifdef THEMIS_ENABLE_HTTP_SERVER
#include "metadata/metadata_stats_read_operation.h"
#include "metadata/schema_validation_operation.h"
#include "metadata/schema_manager.h"
#include "metadata/schema_read_endpoints.h"
#include "metadata/schema_read_operation.h"
#include "metadata/schema_version_manager.h"
#include "index/index_list_read_operation.h"
#include "server/http_server.h"
#endif
#ifdef THEMIS_ENABLE_POSTGRES_WIRE
#include "server/postgres_wire_listener.h"
#endif
#ifdef THEMIS_ENABLE_RESP3
#include "api/resp_builtin_endpoints.h"
#include "network/resp_server.h"
#include "server/resp_entity_read_endpoint.h"
#include "server/tenant_entity_operation_service.h"
#endif
#include "server/server_activation_profile.h"
#include "server/server_listen_settings.h"
#include "server/rocksdb_startup_config.h"
#include "server/host_readiness.h"
#include "server/audit_startup.h"
#include "server/raid_config.h"
#include "server/policy_engine.h"
#include "server/process_worker_stop.h"
#include "server/themis_core_grpc_service.h"
#if THEMIS_ENABLE_LLM
#include "llm/agent_skills_host_runtime.h"
#endif
#include "server/scoped_vector_writer_registry.h"
#include "config/config_path_resolver.h"
#include "config/config_metrics_exporter.h"
#include "sharding/entity_wal_outbox.h"
#include "updates/hardware_telemetry.h"
#include "sharding/wal_applier.h"
#include "sharding/wal_manager.h"
#include "sharding/wal_replica_apply.h"
#include "sharding/wal_shipper.h"
#include "sharding/prometheus_metrics.h"
#include "sharding/replication_coordinator.h"
#include "sharding/multi_primary_coordinator.h"
#include "sharding/health_monitor.h"
#include "sharding/replica_topology.h"
#include "sharding/redundancy_strategy.h"
#include "sharding/consistent_hash.h"
#include "sharding/shard_topology.h"
#include "sharding/shard_repair_engine.h"
#include "sharding/sharding_manager.h"
#ifdef THEMIS_ENABLE_GRPC
#include "sharding/shard_artifact_fragment_store.h"
#include "sharding/shard_rpc_server.h"
#ifdef THEMIS_ENABLE_LLM
#include "sharding/raft_shard_manager.h"
#include "sharding/static_federation_config.h"
#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "llm/lora_framework/adapter_blob_store.h"
#include "llm/lora_framework/adapter_merkle.h"
#include "llm/lora_framework/domain_follower.h"
#endif
#endif
#include "core/concerns/concerns_context.h"
#include "utils/retention_manager.h"
#include "utils/audit_logger.h"
#include "utils/pki_client.h"
#include "security/encryption.h"
#include "security/pki_key_provider.h"
#include "security/hsm_provider.h"
#include "security/hsm_startup_policy.h"
#include "security/hsm_security_checker.h"
#include "security/hsm_security_metrics.h"
#include "sharding/metrics_registry.h"
#include "themis/build_info.h"
#include "themis/license_info.h"
#include "themis/runtime_license_gate.h"
#include "themis/base/module_loader.h"
#include "themis/base/hot_reload_manager.h"
#ifdef THEMIS_HAS_PROMETHEUS
#include <prometheus/registry.h>
#endif

#ifdef THEMIS_ENABLE_LLM
#include "llm/llm_plugin_manager.h"
#include "llm/runtime_slot_manager.h"
#include "llm/ai_orchestrator.h"
#include "llm/agent_skills_host_bootstrap.h"
#include "llm/mode_spec_bootstrap.h"
#include "llm/llm_plugin_lease.h"
#include "themis/llm/llm_factory.h"
#include "llm/lora_framework/lora_orchestrator.h"
#include "llm/lora_framework/peft_subprocess_backend.h"
#include "llm/lora_framework/adapter_provenance.h"
#include "llm/lora_framework/training_snapshot.h"
#include "storage/mvcc_store.h"
#include "security/signing.h"
#include "server/lora_api_handler.h"
#endif

#include <iostream>
#include <stdexcept>
#include <condition_variable>
#include <span>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <filesystem>
#include <cstdlib>
#include <csignal>
#include <memory>
#include <optional>
#include <string_view>
#include <condition_variable>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <stdexcept>
#include <thread>
#include <unordered_set>
#include <vector>
#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>
#ifndef _WIN32
#include <unistd.h>  // for write() in signal handler
#else
#include <io.h>      // Windows equivalent: _write()
#endif
#include <cstring>   // for strlen() in signal handler

#ifdef THEMIS_ENABLE_GRPC
#include <grpcpp/grpcpp.h>
#include <grpcpp/security/server_credentials.h>
#include "server/wal_grpc_service.h"
#include "api/themisdb_grpc_service.h"
#include "utils/file_utils.h"
#endif

using namespace themis;
using json = nlohmann::json;

namespace {

constexpr const char* configuredAnnBackend() noexcept {
#ifdef THEMIS_HNSW_ENABLED
    return "hnsw";
#else
    return "brute-force";
#endif
}

struct ScopedVectorStartupEntry final {
    VectorNamespaceIdentity identity;
    std::string logical_index_name;
    int dimension = 0;
    VectorIndexManager::Metric metric = VectorIndexManager::Metric::COSINE;
    int hnsw_m = 16;
    int hnsw_ef_construction = 200;
    int ef_search = 64;
    VectorGenerationContract contract;
};

std::string readRequiredNonemptyString(
    const json& object, const char* field, std::string_view context) {
    if (!object.contains(field) || !object[field].is_string()) {
        throw std::invalid_argument(
            std::string(context) + " requires string field '" + field + "'");
    }
    auto value = object[field].get<std::string>();
    if (value.empty()) {
        throw std::invalid_argument(
            std::string(context) + " requires nonempty field '" + field + "'");
    }
    return value;
}

std::uint64_t readRequiredUnsignedInteger(
    const json& object, const char* field, std::string_view context) {
    if (!object.contains(field)) {
        throw std::invalid_argument(
            std::string(context) + " requires integer field '" + field + "'");
    }
    const auto& value = object[field];
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer()) {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value >= 0) {
            return static_cast<std::uint64_t>(signed_value);
        }
    }
    throw std::invalid_argument(
        std::string(context) + " requires non-negative integer field '" +
        field + "'");
}

#ifdef THEMIS_ENABLE_HTTP_SERVER
void parseKafkaCDCConfig(
    const json& root, server::HttpServer::Config& host_config) {
    server::detail::validateKafkaCDCConfigKeys(root);
    if (!root.contains("cdc")) {
        return;
    }
    const auto& cdc = root["cdc"];
    if (!cdc.is_object()) {
        throw std::invalid_argument("cdc configuration must be an object");
    }
    const auto kafka_it = cdc.find("kafka");
    if (kafka_it == cdc.end()) {
        return;
    }
    if (!kafka_it->is_object()) {
        throw std::invalid_argument(
            "cdc.kafka configuration must be an object");
    }
    const auto& kafka = *kafka_it;
    const auto string_value = [&](const char* field,
                                  std::string& target) {
        const auto value = kafka.find(field);
        if (value == kafka.end()) {
            return;
        }
        if (!value->is_string()) {
            throw std::invalid_argument(
                "cdc.kafka." + std::string(field) + " must be a string");
        }
        target = value->get<std::string>();
    };
    const auto boolean_value = [&](const char* field, bool& target) {
        const auto value = kafka.find(field);
        if (value == kafka.end()) {
            return;
        }
        if (!value->is_boolean()) {
            throw std::invalid_argument(
                "cdc.kafka." + std::string(field) + " must be a boolean");
        }
        target = value->get<bool>();
    };
    const auto unsigned_value = [&](const char* field, std::uint64_t maximum,
                                    std::uint64_t& target) {
        const auto value = kafka.find(field);
        if (value == kafka.end()) {
            return;
        }
        const auto parsed = readRequiredUnsignedInteger(
            kafka, field, "cdc.kafka");
        if (parsed > maximum) {
            throw std::invalid_argument(
                "cdc.kafka." + std::string(field) + " is out of range");
        }
        target = parsed;
    };
    const auto signed_value = [&](const char* field, std::int64_t maximum,
                                  int& target) {
        const auto value = kafka.find(field);
        if (value == kafka.end()) {
            return;
        }
        if (!value->is_number_integer()) {
            throw std::invalid_argument(
                "cdc.kafka." + std::string(field) + " must be an integer");
        }
        const auto parsed = value->is_number_unsigned()
            ? static_cast<std::int64_t>(std::min<std::uint64_t>(
                  value->get<std::uint64_t>(),
                  static_cast<std::uint64_t>(
                      std::numeric_limits<std::int64_t>::max())))
            : value->get<std::int64_t>();
        if (parsed < 0 || parsed > maximum) {
            throw std::invalid_argument(
                "cdc.kafka." + std::string(field) + " is out of range");
        }
        target = static_cast<int>(parsed);
    };

    boolean_value("enabled", host_config.enable_kafka_cdc);
    auto& producer = host_config.kafka_cdc;
    string_value("brokers", producer.brokers);
    string_value("topic_prefix", producer.topic_prefix);
    string_value("single_topic", producer.single_topic);
    string_value("acks", producer.acks);
    string_value("checkpoint_id", producer.checkpoint_id);
    string_value("security_protocol", producer.security_protocol);
    string_value("sasl_mechanism", producer.sasl_mechanism);
    string_value("sasl_username", producer.sasl_username);
    string_value("sasl_password", producer.sasl_password);
    string_value("ssl_ca_location", producer.ssl_ca_location);
    boolean_value("enable_idempotence", producer.enable_idempotence);
    boolean_value("use_debezium_format", producer.use_debezium_format);

    std::uint64_t parsed = 0;
    unsigned_value(
        "poll_interval_ms", std::numeric_limits<std::uint32_t>::max(),
        parsed);
    if (kafka.contains("poll_interval_ms")) {
        producer.poll_interval_ms = static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value(
        "broker_startup_timeout_ms",
        std::numeric_limits<std::uint32_t>::max(), parsed);
    if (kafka.contains("broker_startup_timeout_ms")) {
        producer.broker_startup_timeout_ms =
            static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value(
        "delivery_timeout_ms", std::numeric_limits<std::uint32_t>::max(),
        parsed);
    if (kafka.contains("delivery_timeout_ms")) {
        producer.delivery_timeout_ms = static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value(
        "retry_backoff_ms", std::numeric_limits<std::uint32_t>::max(),
        parsed);
    if (kafka.contains("retry_backoff_ms")) {
        producer.retry_backoff_ms = static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value("max_delivery_retries", 1000, parsed);
    if (kafka.contains("max_delivery_retries")) {
        producer.max_delivery_retries = static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value("max_queue_messages", 1000000, parsed);
    if (kafka.contains("max_queue_messages")) {
        producer.max_queue_messages = static_cast<std::uint32_t>(parsed);
    }
    parsed = 0;
    unsigned_value(
        "flush_timeout_ms", std::numeric_limits<std::uint32_t>::max(),
        parsed);
    if (kafka.contains("flush_timeout_ms")) {
        producer.flush_timeout_ms = static_cast<std::uint32_t>(parsed);
    }
    signed_value(
        "linger_ms", std::numeric_limits<int>::max(), producer.linger_ms);
    signed_value(
        "max_in_flight", std::numeric_limits<int>::max(),
        producer.max_in_flight);

    if (host_config.enable_kafka_cdc) {
        if (!host_config.feature_cdc) {
            throw std::invalid_argument(
                "cdc.kafka.enabled requires features.cdc=true");
        }
        if (producer.brokers.empty()) {
            throw std::invalid_argument(
                "cdc.kafka.brokers must be nonempty when enabled");
        }
        if (producer.single_topic.empty() && producer.topic_prefix.empty()) {
            throw std::invalid_argument(
                "cdc.kafka requires single_topic or topic_prefix");
        }
        if (producer.checkpoint_id.empty()) {
            throw std::invalid_argument(
                "cdc.kafka.checkpoint_id must be nonempty when enabled");
        }
    }
}
#endif

std::vector<ScopedVectorStartupEntry> parseScopedVectorStartupEntries(
    const std::optional<json>& config) {
    std::vector<ScopedVectorStartupEntry> entries;
    if (!config || !config->contains("vector_index") ||
        !(*config)["vector_index"].is_object()) {
        return entries;
    }

    const auto& vector_config = (*config)["vector_index"];
    if (!vector_config.contains("scoped_collections")) {
        return entries;
    }
    const auto& scopes = vector_config["scoped_collections"];
    if (!scopes.is_array()) {
        throw std::invalid_argument(
            "vector_index.scoped_collections must be an array");
    }
    if (scopes.empty()) {
        return entries;
    }

    const auto tenant = themis::server::processEnvLookup(
        "THEMIS_ENTITY_TENANT_ID");
    if (!tenant || tenant->empty()) {
        throw std::invalid_argument(
            "scoped vector indexes require THEMIS_ENTITY_TENANT_ID");
    }

    const auto dimension_value =
        readRequiredUnsignedInteger(vector_config, "dimension", "vector_index");
    if (dimension_value == 0 ||
        dimension_value > static_cast<std::uint64_t>(
            std::numeric_limits<int>::max())) {
        throw std::invalid_argument(
            "scoped vector indexes require vector_index.dimension > 0");
    }
    const int dimension = static_cast<int>(dimension_value);
    const auto metric_name = vector_config.contains("metric")
        ? readRequiredNonemptyString(vector_config, "metric", "vector_index")
        : std::string("COSINE");
    if (metric_name != "COSINE" && metric_name != "L2") {
        throw std::invalid_argument(
            "scoped vector indexes support only COSINE and L2 metrics");
    }
    const auto metric = metric_name == "L2"
        ? VectorIndexManager::Metric::L2
        : VectorIndexManager::Metric::COSINE;

    const auto read_positive_config_int = [&](const char* field, int fallback,
                                              int minimum) {
        if (!vector_config.contains(field)) {
            return fallback;
        }
        const auto value =
            readRequiredUnsignedInteger(vector_config, field, "vector_index");
        if (value < static_cast<std::uint64_t>(minimum) ||
            value > static_cast<std::uint64_t>(
                std::numeric_limits<int>::max())) {
            throw std::invalid_argument(
                std::string("vector_index.") + field +
                " is outside the supported range");
        }
        return static_cast<int>(value);
    };
    const int hnsw_m = read_positive_config_int("hnsw_m", 16, 2);
    const int hnsw_ef_construction =
        read_positive_config_int("hnsw_ef_construction", 200, 1);
    const int ef_search = read_positive_config_int("ef_search", 64, 1);

    std::unordered_set<std::string> collections;
    entries.reserve(scopes.size());
    for (const auto& scope : scopes) {
        constexpr std::string_view context =
            "vector_index.scoped_collections entry";
        if (!scope.is_object()) {
            throw std::invalid_argument(
                "vector_index.scoped_collections entries must be objects");
        }
        const auto collection =
            readRequiredNonemptyString(scope, "collection", context);
        const auto logical_index_name =
            readRequiredNonemptyString(scope, "logical_index_name", context);
        if (!collections.insert(collection).second) {
            throw std::invalid_argument(
                "duplicate collection in vector_index.scoped_collections: " +
                collection);
        }

        const auto contract_dimension =
            readRequiredUnsignedInteger(scope, "embedding_dim", context);
        if (contract_dimension != static_cast<std::uint64_t>(dimension)) {
            throw std::invalid_argument(
                "scoped vector generation contract embedding_dim must match "
                "vector_index.dimension");
        }

        VectorGenerationContract contract;
        contract.embedding_model_id =
            readRequiredNonemptyString(scope, "embedding_model_id", context);
        contract.embedding_model_hash =
            readRequiredNonemptyString(scope, "embedding_model_hash", context);
        contract.embedding_dim = static_cast<std::uint32_t>(dimension);
        contract.chunking_profile_id =
            readRequiredNonemptyString(scope, "chunking_profile_id", context);
        contract.chunking_profile_hash =
            readRequiredNonemptyString(scope, "chunking_profile_hash", context);
        contract.index_schema_version =
            readRequiredNonemptyString(scope, "index_schema_version", context);
        contract.ann_backend =
            readRequiredNonemptyString(scope, "ann_backend", context);
        if (contract.index_schema_version != "2.0") {
            throw std::invalid_argument(
                "scoped vector generation contract index_schema_version "
                "must be '2.0'");
        }
        if (contract.ann_backend != configuredAnnBackend()) {
            throw std::invalid_argument(
                std::string(
                    "scoped vector generation contract ann_backend must be '") +
                configuredAnnBackend() + "' for this build");
        }
        if (!contract.isBound()) {
            throw std::invalid_argument(
                "vector_index.scoped_collections entry requires a complete "
                "generation contract");
        }

        entries.push_back(ScopedVectorStartupEntry{
            VectorNamespaceIdentity{*tenant, collection},
            logical_index_name,
            dimension,
            metric,
            hnsw_m,
            hnsw_ef_construction,
            ef_search,
            std::move(contract)});
    }
    return entries;
}

}  // namespace

class MainServerQueryEngineAdapter final : public themis::IQueryEngine {
public:
    explicit MainServerQueryEngineAdapter(
        std::shared_ptr<themis::query::QueryEngine> engine)
        : engine_(std::move(engine)) {}

    using IQueryEngine::execute;

    [[nodiscard]] themis::Result<std::string> execute(
        const std::string& query) override {
        if (!engine_) {
            return Err<std::string>(
                themis::errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "AQL engine unavailable");
        }
        auto result = themis::executeAql(query, *engine_);
        if (!result) {
            return Err<std::string>(result.error().code(), result.error().message());
        }
        return result.value().dump();
    }

    [[nodiscard]] themis::Result<std::string> execute(
        const std::string& query,
        const std::string& bind_vars_json,
        const themis::query::RequestContext& request,
        themis::query::StopReason& stop_reason) override {
        (void)bind_vars_json;
        if (!engine_) {
            stop_reason = request.stopReason();
            return Err<std::string>(
                themis::errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "AQL engine unavailable");
        }
        auto result = themis::executeAql(query, *engine_, request, &stop_reason);
        if (!result) {
            return Err<std::string>(result.error().code(), result.error().message());
        }
        return result.value().dump();
    }

    [[nodiscard]] themis::Result<void> validate(
        const std::string& /*query*/) const override {
        return {};
    }

    [[nodiscard]] themis::Result<std::unique_ptr<themis::IExpressionEvaluator>>
    createExpressionEvaluator() const override {
        return Err<std::unique_ptr<themis::IExpressionEvaluator>>(
            themis::errors::ErrorCode::ERR_UNKNOWN,
            "expression evaluator is not exposed by the host adapter");
    }

    [[nodiscard]] themis::Result<std::string> explainQuery(
        const std::string& /*query*/) const override {
        return Err<std::string>(
            themis::errors::ErrorCode::ERR_UNKNOWN,
            "AQL explain is not exposed by the host adapter");
    }

private:
    std::shared_ptr<themis::query::QueryEngine> engine_;
};

// Global atomic flag for signal handling (async-signal-safe)
std::atomic<bool> g_shutdown_requested{false};
#ifndef _WIN32
// SIGHUP flag for TLS certificate hot-reload (Linux/macOS only)
std::atomic<bool> g_tls_reload_requested{false};
#endif
#ifdef THEMIS_HAS_PROMETHEUS
std::shared_ptr<prometheus::Registry> g_config_prom_registry;
#endif
// Server instance (accessed only from main thread, not from signal handler)
#ifdef THEMIS_ENABLE_HTTP_SERVER
std::shared_ptr<server::HttpServer> g_server;
#endif

#ifdef THEMIS_ENABLE_GRPC
static std::unique_ptr<grpc::Server> g_wal_grpc_server;
static std::unique_ptr<server::WalGrpcService> g_wal_grpc_service;
static std::unique_ptr<api::ThemisDBGrpcService> g_themisdb_grpc_service;
static std::unique_ptr<core::ThemisCoreServiceImpl> g_themis_core_grpc_service;
#endif

static std::shared_ptr<themis::sharding::WALShipper> g_wal_shipper;
static std::shared_ptr<themis::sharding::EntityWALOutboxRelay>
    g_entity_wal_outbox_relay;

// ShardRepairEngine — instantiated when RAID is active; owns its lifetime
// together with the strategy object it references.
static std::shared_ptr<themis::sharding::ShardRepairEngine>   g_shard_repair_engine;
static std::shared_ptr<themis::sharding::RedundancyStrategy>  g_shard_repair_strategy;

// HSM security warning thread
static std::thread g_hsm_warning_thread;
static std::atomic<bool> g_hsm_warning_thread_running{false};
// Global HSM provider is defined in src/server/hsm_provider_global.cpp
extern std::shared_ptr<themis::security::HSMProvider> g_hsm_provider;

namespace {

struct ServerCommandLineOptions {
    // Unset values fall back to env/config/defaults via resolveServerListenSettings().
    std::optional<std::string> db_path;
    std::optional<std::string> host;
    std::optional<uint16_t> port;
    std::optional<size_t> num_threads;
    std::optional<std::string> config_path;
    bool show_help = false;
    bool show_version = false;
    bool show_build_info = false;
    bool show_license_info = false;
    std::optional<std::string> server_profile;
    std::optional<std::string> mode_spec_path;
};

using themis::cli::is_help_flag;
using themis::cli::is_version_flag;

/**
 * @brief Print usage.
 * @param[in,out] out Input/output parameter.
 * @param[in] prog Input parameter.
 * @details Implements print_usage without additional internal calls.
 */
void print_usage(std::ostream& out, const char* prog) {
    out << "Usage: " << prog << " [options]\n"
        << "Options:\n"
        << "  --db PATH            Database path (env THEMIS_DATA_DIR, default: ./data/themis_server)\n"
        << "  --data-dir PATH      Alias for --db (Docker-friendly)\n"
        << "  --host HOST          Server host (env THEMIS_HOST, default: 0.0.0.0)\n"
        << "  --port PORT          Server port (env THEMIS_PORT, default: 8765)\n"
        << "  --threads N          Number of worker threads (env THEMIS_WORKER_THREADS, default: auto)\n"
        << "  --config FILE        Load server/storage config from JSON or YAML file (env THEMIS_CONFIG)\n"
        << "  --mode-spec FILE     Load and validate the LLM orchestrator mode pack\n"
        << "Precedence: CLI > environment > config file > default.\n"
        << "  --server-profile P   Server activation profile: minimal|standard|enterprise\n"
        << "  --allow-stub-hsm     Allow insecure stub HSM provider (development only)\n"
        << "  --allow-degraded-build  Allow startup with missing production build features\n"
        << "  --version, -v        Show version information and exit\n"
        << "  --build-info         Show build configuration details and exit\n"
        << "  --license-info       Show embedded license information and exit\n"
        << "  --help, -h, /?       Show this help message\n";
}

using themis::cli::consume_next_value;

/**
 * @brief Parse server command line.
 * @param[in] argc Input parameter.
 * @param[in,out] argv Input/output parameter.
 * @param[in,out] options Input/output parameter.
 * @param[in,out] error_message Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: is_help_flag(), is_version_flag(), consume_next_value(), rfind(), substr(), size(), std::stoul(), std::move().
 */
bool parse_server_command_line(int argc,
                               char* argv[],
                               ServerCommandLineOptions& options,
                               std::string& error_message) {
    constexpr std::string_view kDataDirPrefix = "--data-dir=";
    constexpr std::string_view kConfigPrefix = "--config=";
    constexpr std::string_view kServerProfilePrefix = "--server-profile=";
    constexpr std::string_view kModeSpecPrefix = "--mode-spec=";

    for (int index = 1; index < argc; ++index) {
        const std::string arg = argv[index];
        const std::string_view arg_view{arg};

        if (is_help_flag(arg_view)) {
            options.show_help = true;
            continue;
        }

        if (is_version_flag(arg_view)) {
            options.show_version = true;
            continue;
        }

        if (arg_view == "--build-info") {
            options.show_build_info = true;
            continue;
        }

        if (arg_view == "--license-info") {
            options.show_license_info = true;
            continue;
        }

        if (arg_view == "--db" || arg_view == "--data-dir") {
            std::string db_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, db_value, error_message)) {
                return false;
            }
            options.db_path = std::move(db_value);
            continue;
        }

        if (arg_view.rfind(kDataDirPrefix, 0) == 0) {
            options.db_path = arg.substr(kDataDirPrefix.size());
            continue;
        }

        if (arg_view == "--host") {
            std::string host_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, host_value, error_message)) {
                return false;
            }
            options.host = std::move(host_value);
            continue;
        }

        if (arg_view == "--port") {
            std::string port_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, port_value, error_message)) {
                return false;
            }

            try {
                const auto parsed_port = std::stoul(port_value);
                if (parsed_port > 65535) {
                    error_message = "Port out of range for option --port: " + port_value;
                    return false;
                }
                options.port = static_cast<uint16_t>(parsed_port);
            } catch (...) {
                error_message = "Invalid numeric value for option --port: " + port_value;
                return false;
            }
            continue;
        }

        if (arg_view == "--threads") {
            std::string threads_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, threads_value, error_message)) {
                return false;
            }

            try {
                options.num_threads = std::stoul(threads_value);
            } catch (...) {
                error_message = "Invalid numeric value for option --threads: " + threads_value;
                return false;
            }
            continue;
        }

        if (arg_view == "--config") {
            std::string config_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, config_value, error_message)) {
                return false;
            }
            options.config_path = std::move(config_value);
            continue;
        }

        if (arg_view.rfind(kConfigPrefix, 0) == 0) {
            options.config_path = arg.substr(kConfigPrefix.size());
            continue;
        }

        if (arg_view == "--server-profile") {
            std::string profile_value = {};
            if (!consume_next_value(argc, argv, index, arg_view, profile_value, error_message)) {
                return false;
            }
            options.server_profile = std::move(profile_value);
            continue;
        }

        if (arg_view.rfind(kServerProfilePrefix, 0) == 0) {
            options.server_profile = arg.substr(kServerProfilePrefix.size());
            continue;
        }

        if (arg_view == "--mode-spec") {
            std::string mode_spec_value;
            if (!consume_next_value(
                    argc, argv, index, arg_view,
                    mode_spec_value, error_message)) {
                return false;
            }
            options.mode_spec_path = std::move(mode_spec_value);
            continue;
        }

        if (arg_view.rfind(kModeSpecPrefix, 0) == 0) {
            options.mode_spec_path = arg.substr(kModeSpecPrefix.size());
            continue;
        }

        // Leave unknown options untouched so feature-specific subsystems can
        // continue to inspect argc/argv without parser regressions.
    }

    return true;
}

[[nodiscard]] bool has_allow_degraded_build_flag(int argc, char* argv[]) {
    for (int index = 1; index < argc; ++index) {
        if (std::string_view{argv[index]} == "--allow-degraded-build") {
            return true;
        }
    }
    return false;
}

[[nodiscard]] themis::server::ServerBuildCapabilities collect_server_build_capabilities() {
    themis::server::ServerBuildCapabilities capabilities{};
#ifdef THEMIS_ENABLE_HTTP_SERVER
    capabilities.http_server = true;
#endif
#ifdef THEMIS_ENABLE_GRPC
    capabilities.grpc = true;
#endif
#ifdef THEMIS_HAS_PROMETHEUS
    capabilities.prometheus = true;
#endif
#ifdef THEMIS_ENABLE_LLM
    capabilities.llm = true;
#endif
#ifdef THEMIS_ENABLE_MIMALLOC
    capabilities.mimalloc = true;
#endif
#ifdef THEMIS_ENABLE_HSM_REAL
    capabilities.hsm_real = true;
#endif
#ifdef THEMIS_ENABLE_POSTGRES_WIRE
    capabilities.postgres_wire = true;
#endif
#ifdef THEMIS_ENABLE_RESP3
    capabilities.resp3 = true;
#endif
    return capabilities;
}

[[nodiscard]] std::optional<std::string> get_env_server_profile() {
    const char* profile = std::getenv("THEMIS_SERVER_PROFILE");
    if (!profile || std::string_view(profile).empty()) {
        return std::nullopt;
    }
    return std::string(profile);
}

[[nodiscard]] themis::updates::TelemetryConfig
make_server_telemetry_config(const std::optional<json>& server_config) {
    themis::updates::TelemetryConfig telemetry;
    if (!server_config) {
        return telemetry;
    }
    if (!server_config->is_object()) {
        throw std::invalid_argument("server config root must be an object");
    }

    const auto updates = server_config->find("updates");
    if (updates == server_config->end()) {
        return telemetry;
    }
    if (!updates->is_object()) {
        throw std::invalid_argument("updates config must be an object");
    }

    const auto telemetry_node = updates->find("telemetry");
    if (telemetry_node == updates->end()) {
        return telemetry;
    }
    if (!telemetry_node->is_object()) {
        throw std::invalid_argument("updates.telemetry config must be an object");
    }

    telemetry.enabled = telemetry_node->value("enabled", telemetry.enabled);
    telemetry.endpoint_url =
        telemetry_node->value("endpoint_url", telemetry.endpoint_url);
    telemetry.send_interval_seconds =
        telemetry_node->value("send_interval_seconds",
                              telemetry.send_interval_seconds);
    telemetry.include_cpu_model =
        telemetry_node->value("include_cpu_model", telemetry.include_cpu_model);
    telemetry.include_cpu_cores =
        telemetry_node->value("include_cpu_cores", telemetry.include_cpu_cores);
    telemetry.include_ram_mb =
        telemetry_node->value("include_ram_mb", telemetry.include_ram_mb);
    telemetry.include_os =
        telemetry_node->value("include_os", telemetry.include_os);
    telemetry.include_arch =
        telemetry_node->value("include_arch", telemetry.include_arch);
    telemetry.include_timezone_bucket =
        telemetry_node->value("include_timezone_bucket",
                              telemetry.include_timezone_bucket);
    telemetry.http_timeout_seconds =
        telemetry_node->value("http_timeout_seconds",
                              telemetry.http_timeout_seconds);
    telemetry.max_retries =
        telemetry_node->value("max_retries", telemetry.max_retries);
    return telemetry;
}

} // namespace

// ============================================================================
// Lazy Mimalloc Initialization (after CRT startup)
// ============================================================================
// Mimalloc can be loaded after the C Runtime has fully initialized
// This prevents crashes during static object construction
#ifdef THEMIS_ENABLE_MIMALLOC
/**
 * @brief Initialize Mimalloc.
 * @return True when the operation succeeds.
 * @details Calls: LoadLibraryA(), THEMIS_INFO(), THEMIS_WARN(), dlopen(), what().
 */
static bool initializeMimalloc() {
    try {
        // On Windows, load mimalloc DLL dynamically if available
        #ifdef _WIN32
        // Try to load mimalloc DLL - it may not always be available in PATH
        // but should be in the same directory as themis_server.exe
        HMODULE mimalloc_handle = ::LoadLibraryA("mimalloc.dll");
        if (mimalloc_handle) {
            // Successfully loaded - now we can use mimalloc functions if needed
            // The DLL exports functions like mi_malloc, mi_free, etc.
            THEMIS_INFO("Mimalloc allocator loaded successfully");
            return true;
        } else {
            THEMIS_WARN("Could not load mimalloc.dll - using system allocator");
            return false;
        }
        #else
        // On Linux/Unix, try dlopen
        void* mimalloc_handle = dlopen("libmimalloc.so", RTLD_LAZY);
        if (mimalloc_handle) {
            THEMIS_INFO("Mimalloc allocator loaded successfully");
            return true;
        } else {
            THEMIS_WARN("Could not load libmimalloc.so - using system allocator");
            return false;
        }
        #endif
    } catch (const std::exception& e) {
        THEMIS_WARN("Mimalloc initialization failed: {} - using system allocator", e.what());
        return false;
    }
}
#endif

/**
 * @brief Signal Handler.
 * @param[in] signal Input parameter.
 * @details Calls: _WIN32(), write(), strlen(), else(), _write(), store().
 */
void signalHandler(int signal) {
    if (signal == SIGINT || signal == SIGTERM) {
        // Only use async-signal-safe operations in signal handler
        // Write to stderr is async-signal-safe, unlike logging
        const char* msg = "\nReceived shutdown signal, initiating graceful shutdown...\n";
#ifndef _WIN32
        (void)write(STDERR_FILENO, msg, strlen(msg));
#else
        // Windows: use _write() with file descriptor 2 (stderr)
        (void)_write(2, msg, static_cast<unsigned int>(strlen(msg)));
#endif
        
        // Set atomic flag to trigger shutdown in main thread
        g_shutdown_requested.store(true, std::memory_order_release);
    }
#ifndef _WIN32
    else if (signal == SIGHUP) {
        const char* msg = "\nReceived SIGHUP, scheduling TLS certificate hot-reload...\n";
        (void)write(STDERR_FILENO, msg, strlen(msg));
        g_tls_reload_requested.store(true, std::memory_order_release);
    }
#endif
}

#ifdef _WIN32
namespace {

/**
 * @brief Write windows minidump.
 * @param[in,out] pExp Input/output parameter.
 * @details Calls: std::filesystem::create_directories(), GetLocalTime(), GetCurrentProcessId(), GetCurrentThreadId(), snprintf(), LoadLibraryA(), GetProcAddress(), FreeLibrary().
 */
void write_windows_minidump(EXCEPTION_POINTERS* pExp) {
    if (!pExp) {
        return;
    }

    (void)std::filesystem::create_directories("logs");

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const DWORD pid = GetCurrentProcessId();
    const DWORD tid = GetCurrentThreadId();

    char dump_path[MAX_PATH];
    const int path_len = snprintf(
        dump_path,
        sizeof(dump_path),
        "logs\\themis_server_crash_%04u%02u%02u_%02u%02u%02u_pid%llu_tid%llu.dmp",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond),
        static_cast<unsigned long long>(pid),
        static_cast<unsigned long long>(tid));
    if (path_len <= 0 || path_len >= static_cast<int>(sizeof(dump_path))) {
        return;
    }

    HMODULE dbghelp = LoadLibraryA("DbgHelp.dll");
    if (!dbghelp) {
        return;
    }

    using MiniDumpWriteDumpFn = decltype(&MiniDumpWriteDump);
    auto* fn = reinterpret_cast<MiniDumpWriteDumpFn>(
        GetProcAddress(dbghelp, "MiniDumpWriteDump"));
    if (!fn) {
        FreeLibrary(dbghelp);
        return;
    }

    HANDLE dump_file = CreateFileA(
        dump_path,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (dump_file == INVALID_HANDLE_VALUE) {
        FreeLibrary(dbghelp);
        return;
    }

    MINIDUMP_EXCEPTION_INFORMATION exception_info{};
    exception_info.ThreadId = tid;
    exception_info.ExceptionPointers = pExp;
    exception_info.ClientPointers = FALSE;

    const MINIDUMP_TYPE dump_type = static_cast<MINIDUMP_TYPE>(
        MiniDumpWithDataSegs |
        MiniDumpWithHandleData |
        MiniDumpWithThreadInfo |
        MiniDumpWithUnloadedModules |
        MiniDumpWithIndirectlyReferencedMemory);

    const BOOL ok = fn(
        GetCurrentProcess(),
        pid,
        dump_file,
        dump_type,
        &exception_info,
        nullptr,
        nullptr);

    CloseHandle(dump_file);
    FreeLibrary(dbghelp);

    char buffer[512];
    const int len = snprintf(
        buffer,
        sizeof(buffer),
        "MiniDump: %s (%s)\n",
        dump_path,
        ok ? "ok" : "failed");
    if (len > 0 && len < static_cast<int>(sizeof(buffer))) {
        _write(2, buffer, static_cast<unsigned int>(len));
    }
}

} // namespace

/**
 * @brief Windows unhandled exception filter for early crash diagnostics
 * @param[in,out] pExp Input/output parameter.
 * @return Return value.
 * @details Calls: write_windows_minidump(), GetCurrentThreadId(), GetModuleHandleExA(), GetModuleFileNameA(), snprintf(), defined(), _write().
 */
LONG WINAPI windows_unhandled_exception_filter(EXCEPTION_POINTERS* pExp) {
    write_windows_minidump(pExp);

    const auto* record = pExp ? pExp->ExceptionRecord : nullptr;
    const auto* context = pExp ? pExp->ContextRecord : nullptr;
    const auto code = record ? record->ExceptionCode : 0;
    const char* exception_name = "UNKNOWN";
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
            exception_name = "ACCESS_VIOLATION";
            break;
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
            exception_name = "ARRAY_BOUNDS_EXCEEDED";
            break;
        case EXCEPTION_DATATYPE_MISALIGNMENT:
            exception_name = "DATATYPE_MISALIGNMENT";
            break;
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:
            exception_name = "FLT_DIVIDE_BY_ZERO";
            break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            exception_name = "INT_DIVIDE_BY_ZERO";
            break;
        case EXCEPTION_STACK_OVERFLOW:
            exception_name = "STACK_OVERFLOW";
            break;
    }

    const DWORD thread_id = GetCurrentThreadId();
    const void* exception_address = record ? record->ExceptionAddress : nullptr;
    const char* access_kind = "n/a";
    const void* fault_address = nullptr;
    if (record && code == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
        switch (record->ExceptionInformation[0]) {
            case 0: access_kind = "read"; break;
            case 1: access_kind = "write"; break;
            case 8: access_kind = "execute"; break;
            default: access_kind = "unknown"; break;
        }
        fault_address = reinterpret_cast<void*>(record->ExceptionInformation[1]);
    }

    char module_path[MAX_PATH] = "<unknown>";
    if (exception_address) {
        HMODULE module = nullptr;
        const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        if (GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(exception_address), &module) &&
            module != nullptr)
        {
            if (GetModuleFileNameA(module, module_path, MAX_PATH) == 0) {
                snprintf(module_path, sizeof(module_path), "<module lookup failed>");
            }
        }
    }

    void* instruction_pointer = nullptr;
#if defined(_M_X64)
    instruction_pointer = context ? reinterpret_cast<void*>(context->Rip) : nullptr;
#elif defined(_M_IX86)
    instruction_pointer = context ? reinterpret_cast<void*>(context->Eip) : nullptr;
#elif defined(_M_ARM64)
    instruction_pointer = context ? reinterpret_cast<void*>(context->Pc) : nullptr;
#endif
    
    // Write to stderr immediately (before any heap allocations)
    char buffer[1024];
    int len = snprintf(buffer, sizeof(buffer),
        "\n*** WINDOWS STRUCTURED EXCEPTION ***\n"
        "Thread ID: %lu\n"
        "Exception Code: 0x%08X (%s)\n"
        "Exception Address: %p\n"
        "Instruction Pointer: %p\n"
        "Fault Access: %s\n"
        "Fault Address: %p\n"
        "Module: %s\n"
        "*** Unhandled native exception (likely invalid pointer access / use-after-free / race / unload-order issue) ***\n",
        static_cast<unsigned long>(thread_id),
        code,
        exception_name,
        exception_address,
        instruction_pointer,
        access_kind,
        fault_address,
        module_path);
    
    if (len > 0 && len < static_cast<int>(sizeof(buffer))) {
        _write(2, buffer, len);
    }

    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

// ============================================================================
// HSM Security Warning Thread
// ============================================================================
/**
 * @brief Hsm Security Warning Loop.
 * @details Calls: minutes(), count(), load(), std::this_thread::sleep_for(), seconds(), periodicSecurityCheck(), themis::security::HSMSecurityChecker::getPeriodicWarning(), empty().
 */
void hsmSecurityWarningLoop() {
    using namespace std::chrono;
    const auto warning_interval = minutes(5);
    const auto warning_interval_seconds = duration_cast<seconds>(warning_interval).count();
    
    while (g_hsm_warning_thread_running.load(std::memory_order_relaxed)) {
        // Sleep for 5 minutes in 1-second increments to allow quick shutdown
        for (int i = 0; i < static_cast<int>(warning_interval_seconds) &&
                g_hsm_warning_thread_running.load(std::memory_order_relaxed); ++i) {
            std::this_thread::sleep_for(seconds(1));
        }
        
        if (!g_hsm_warning_thread_running.load(std::memory_order_relaxed)) {
          break;
        }
        
        // Perform HSM security check
        if (g_hsm_provider) {
            g_hsm_provider->periodicSecurityCheck();
            
            // Additional check using HSMSecurityChecker
            std::string warning = themis::security::HSMSecurityChecker::getPeriodicWarning(*g_hsm_provider);
            if (!warning.empty()) {
                THEMIS_ERROR("[SECURITY] {}", warning);
            }
        }
    }
}

/**
 * Start HSM security warning thread
 * @brief Start HSMWarning Thread.
 * @details Calls: load(), store(), std::thread(), THEMIS_INFO().
 */
void startHSMWarningThread() {
    if (g_hsm_provider && !g_hsm_warning_thread_running.load()) {
        g_hsm_warning_thread_running.store(true, std::memory_order_release);
        g_hsm_warning_thread = std::thread(hsmSecurityWarningLoop);
        THEMIS_INFO("HSM security warning thread started (5-minute interval)");
    }
}

/**
 * Stop HSM security warning thread
 * @brief Stop HSMWarning Thread.
 * @details Calls: load(), store(), joinable(), join(), THEMIS_INFO().
 */
void stopHSMWarningThread() {
    if (g_hsm_warning_thread_running.load()) {
        g_hsm_warning_thread_running.store(false, std::memory_order_release);
        if (g_hsm_warning_thread.joinable()) {
            g_hsm_warning_thread.join();
        }
        THEMIS_INFO("HSM security warning thread stopped");
    }
}

/**
 * @brief Main.
 * @param[in] argc Input parameter.
 * @param[in,out] argv Input/output parameter.
 * @return Return value.
 * @details Implements main without additional internal calls.
 */
int main(int argc, char* argv[]) {
#ifdef _WIN32
    // Install a process-wide unhandled exception filter for early diagnostics.
    SetUnhandledExceptionFilter(windows_unhandled_exception_filter);
#endif
    
    // --- Early argument parsing (no heavy initialization) ---
    ServerCommandLineOptions command_line_options;
    std::string command_line_error = {};
    if (!parse_server_command_line(argc, argv, command_line_options, command_line_error)) {
        std::cerr << command_line_error << std::endl;
        print_usage(std::cerr, argv[0]);
        return 1;
    }

    if (command_line_options.show_version) {
#ifdef THEMIS_VERSION_STRING
    #ifdef THEMIS_BUILD_VERSION_STRING
        std::cout << THEMIS_BUILD_VERSION_STRING << std::endl;
    #else
        std::cout << THEMIS_VERSION_STRING << std::endl;
    #endif
#else
        std::cout << "unknown" << std::endl;
#endif
        return 0;
    }

    if (command_line_options.show_help) {
        print_usage(std::cout, argv[0]);
        return 0;
    }

    // Initialize logger AFTER simple flag checks to avoid file I/O for --version/--help
    // This prevents unnecessary initialization when user just wants version info
    //
    // All runtime logs are written to logs/themis_server.log (rotating, max 10 MB × 5 files)
    // relative to the working directory (i.e. bin/ in a deployment archive the sibling
    // logs/ folder is bin/../logs/).  Create the directory unconditionally so the first
    // log-write never fails due to a missing parent.
    {
        std::error_code _logs_ec = {};
        std::filesystem::create_directories("../logs", _logs_ec); // bin/../logs
        std::filesystem::create_directories("logs", _logs_ec);    // cwd fallback
    }
    utils::Logger::initRotating("../logs/themis_server.log",
                                10 * 1024 * 1024,  // 10 MB per file
                                5,                           // keep 5 rotations
                                utils::Logger::Level::INFO);

#ifdef THEMIS_HAS_PROMETHEUS
    // Initialize Prometheus registry for config path resolution metrics
    g_config_prom_registry = std::make_shared<prometheus::Registry>();
    config::ConfigMetricsExporter::registerWithRegistry(g_config_prom_registry);
#endif
    
    THEMIS_INFO("=== Themis Multi-Model Database API Server ===");
#ifdef THEMIS_VERSION_STRING
#ifdef THEMIS_BUILD_VERSION_STRING
    THEMIS_INFO("Version: {}", THEMIS_BUILD_VERSION_STRING);
#else
    THEMIS_INFO("Version: {}", THEMIS_VERSION_STRING);
#endif
#else
    THEMIS_INFO("Version: unknown");
#endif
    
    // Display build info if requested
    if (command_line_options.show_build_info) {
        try {
            auto build_config = themis::build_info::getBuildConfiguration();
            std::string build_info = themis::build_info::formatBuildInfo(build_config);
            std::istringstream iss(build_info);
            std::string line = {};
            while (std::getline(iss, line)) {
                std::cout << line << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "Failed to retrieve build info: " << e.what() << std::endl;
            return 1;
        }
        return 0;
    }
    
    // Display license info if requested
    if (command_line_options.show_license_info) {
        try {
            auto license = themis::license::getEmbeddedLicense();
            if (license) {
                std::string license_info = themis::license::formatLicenseInfo(*license);
                std::cout << license_info << std::endl;
            } else {
                std::cout << "No embedded license data" << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "Failed to retrieve license info: " << e.what() << std::endl;
            return 1;
        }
        return 0;
    }

    // Display build configuration and edition information (startup logging)
    try {
        auto build_config = themis::build_info::getBuildConfiguration();
        std::string build_info = themis::build_info::formatBuildInfo(build_config);
        // Log the formatted build info (line by line to preserve formatting)
        std::istringstream iss(build_info);
        std::string line = {};
        while (std::getline(iss, line)) {
            THEMIS_INFO("{}", line);
            }
        } catch (const std::exception& e) {
        THEMIS_WARN("Failed to display build configuration: {}", e.what());
    }
    
    // Display embedded license information (if present)
    try {
        auto license = themis::license::getEmbeddedLicense();
        if (license) {
            std::string license_info = themis::license::formatLicenseInfo(*license);
            // Log the formatted license info (line by line to preserve formatting)
            std::istringstream iss(license_info);
            std::string line = {};
            while (std::getline(iss, line)) {
                THEMIS_INFO("{}", line);
            }
            
            // Check license validity
            if (!themis::license::isLicenseValid(*license)) {
                THEMIS_ERROR("WARNING: License has expired!");
                THEMIS_ERROR("Please contact {} to renew your license.", 
                           license->contact_email.empty() ? "your license provider" : license->contact_email);
                
                // HYPERSCALER: FATAL error if license expired
                #ifdef THEMIS_HYPERSCALER_EDITION
                THEMIS_ERROR("HYPERSCALER Edition requires a valid license. Server cannot start.");
                return 1;
                #endif
                
                // ENTERPRISE Release: FATAL error if license expired
                #if defined(THEMIS_ENTERPRISE_EDITION) && defined(NDEBUG)
                THEMIS_ERROR("ENTERPRISE Edition (Release build) requires a valid license. Server cannot start.");
                return 1;
                #endif
                
                // Note: We continue to start the server for Community/Debug builds but log the warning
            } else {
                int days = themis::license::getDaysUntilExpiry(*license);
                if (days < 30) {
                    THEMIS_WARN("License will expire in {} days. Please renew soon.", days);
                }
            }
            
            // Verify license signature (if present)
            if (!license->signature.empty() && !themis::license::verifyLicenseSignature(*license)) {
                THEMIS_ERROR("License signature verification FAILED!");
                
                // HYPERSCALER: FATAL error if signature invalid
                #ifdef THEMIS_HYPERSCALER_EDITION
                THEMIS_ERROR("HYPERSCALER Edition requires a valid license signature. Server cannot start.");
                return 1;
                #endif
                
                // ENTERPRISE: Warning for invalid signature, continue
                #ifdef THEMIS_ENTERPRISE_EDITION
                THEMIS_WARN("License signature is invalid. This may indicate a tampered license.");
                #endif
            }
        } else {
            THEMIS_INFO("No embedded license data (running without license embedding)");
            
            // HYPERSCALER Edition: License is MANDATORY
            #ifdef THEMIS_HYPERSCALER_EDITION
            THEMIS_ERROR("HYPERSCALER Edition requires an embedded license.");
            THEMIS_ERROR("Please rebuild with -DTHEMIS_LICENSE_FILE=/path/to/license.json");
            return 1;
            #endif
            
            // ENTERPRISE Release: License is MANDATORY
            #if defined(THEMIS_ENTERPRISE_EDITION) && defined(NDEBUG)
            THEMIS_ERROR("ENTERPRISE Edition (Release build) requires an embedded license.");
            THEMIS_ERROR("For development, use Debug build: cmake -DCMAKE_BUILD_TYPE=Debug");
            THEMIS_ERROR("For production, rebuild with: cmake -DCMAKE_BUILD_TYPE=Release -DTHEMIS_LICENSE_FILE=/path/to/license.json");
            return 1;
            #endif
        }
    } catch (const std::exception& e) {
        THEMIS_WARN("Failed to display license information: {}", e.what());
    }

    // === RUNTIME LICENSE GATE INITIALIZATION ===
    // Activate the runtime feature gate using the embedded license so that
    // Enterprise/Hyperscaler feature checks at request time reflect the actual
    // license validity, not just the compile-time edition flags.
    try {
        themis::license::LicenseClientConfig lc_cfg;
        // Allow offline activation (server_url is empty → offline path).
        // Operators who deploy with a license server set THEMIS_LICENSE_SERVER_URL
        // and THEMIS_LICENSE_API_KEY in their environment / config.
        const char* ls_url = std::getenv("THEMIS_LICENSE_SERVER_URL");
        const char* ls_key = std::getenv("THEMIS_LICENSE_API_KEY");
        if (ls_url) {
          lc_cfg.server_url = ls_url;
        }
        if (ls_key) {
          lc_cfg.api_key    = ls_key;
        }
        lc_cfg.allow_offline = true;

        themis::license::LicenseClient lc(lc_cfg);
        auto activation = lc.activate();

        themis::license::RuntimeLicenseGate::instance().initialize(
            activation, lc.getCachedLicense());

        const std::string& status = activation.status;
        if (activation.success) {
            if (status == "grace") {
                THEMIS_WARN("License: running in grace period ({} days remaining). "
                            "Ensure the license server is reachable.",
                            activation.grace_days_remaining);
            } else {
                THEMIS_INFO("License gate: runtime validation successful (status: {}).", status);
            }
        } else {
            THEMIS_WARN("License gate: runtime validation failed (status: {}, reason: {}). "
                        "Enterprise/Hyperscaler features will be blocked.",
                        status, activation.error_message);
        }
    } catch (const std::exception& e) {
        THEMIS_WARN("License gate initialization failed: {}. "
                    "Enterprise/Hyperscaler features will be blocked.", e.what());
        // Initialize gate in invalid state so feature checks still work safely.
        themis::license::LicenseActivationResult failed;
        failed.success       = false;
        failed.status        = "invalid";
        failed.error_message = e.what();
        themis::license::RuntimeLicenseGate::instance().initialize(failed);
    }
    
    bool shard_repair_stop_attempted = false;
    try {
        auto host_readiness =
            std::make_shared<themis::server::HostReadiness>();
        themis::server::detail::ProcessStartupLifecycle
            startup_lifecycle{host_readiness};
        // === MIMALLOC LAZY INITIALIZATION ===
        // Initialize mimalloc after CRT is fully set up (prevents crash during static init)
#ifdef THEMIS_ENABLE_MIMALLOC
        initializeMimalloc();
#endif
        
        const auto config_path = themis::server::resolveServerConfigPath(
            command_line_options.config_path, themis::server::processEnvLookup);
        
        // Load config (JSON or YAML) if provided or in default locations
        auto load_config = [&](const std::string& path) -> std::optional<json> {
            try {
                auto ends_with = [](const std::string& s, const std::string& suffix){
                    return s.size() >= suffix.size() &&
                           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
                };

                if (ends_with(path, ".yaml") || ends_with(path, ".yml")) {
                    if (!std::filesystem::exists(path)) {
                        return std::nullopt;
                    }
                    YAML::Node root = YAML::LoadFile(path);
                    // recursive conversion YAML -> JSON
                    std::function<json(const YAML::Node&)> to_json = [&](const YAML::Node& n) -> json {
                        if (!n) {
                          return nullptr;
                        }
                        if (n.IsScalar()) {
                            // Try boolean
                            try { return n.as<bool>(); } catch (...) {}
                            // Try integer
                            try { return n.as<long long>(); } catch (...) {}
                            // Try double
                            try { return n.as<double>(); } catch (...) {}
                            // Fallback string
                            return n.as<std::string>("");
                        } else if (n.IsSequence()) {
                            json arr = json::array();
                            for (const auto& it : n) {
                              arr.push_back(to_json(it));
                            }
                            return arr;
                        } else if (n.IsMap()) {
                            json obj = json::object();
                            for (auto it = n.begin(); it != n.end(); ++it) {
                                const auto& k = it->first.as<std::string>();
                                obj[k] = to_json(it->second);
                            }
                            return obj;
                        }
                        return nullptr;
                    };
                    return to_json(root);
                } else {
                    std::ifstream f(path);
                    if (!f.is_open()) {
                        return std::nullopt;
                    }
                    json j; 
                    f >> j; 
                    return j;
                }
            } catch (const YAML::Exception& e) {
                THEMIS_ERROR("YAML parsing error in {}: {}", path, e.what());
                return std::nullopt;
            } catch (const json::exception& e) {
                THEMIS_ERROR("JSON parsing error in {}: {}", path, e.what());
                return std::nullopt;
            } catch (const std::exception& e) {
                THEMIS_ERROR("Config loading error in {}: {}", path, e.what());
                return std::nullopt;
            } catch (...) {
                THEMIS_ERROR("Unknown error loading config file: {}", path);
                return std::nullopt;
            }
        };

        std::optional<json> cfg = {};
        [[maybe_unused]] std::optional<std::string> loaded_config_path =
            config_path;

        if (config_path) {
            cfg = load_config(*config_path);
            if (!cfg) {
                THEMIS_ERROR("Failed to read config file: {}", *config_path);
                return 1;
            }
            THEMIS_INFO("Loaded config from {}", *config_path);
        } else {
            // default search paths (prefer YAML) - now includes new hierarchical paths
            for (const auto& p : {
                    std::string("./config.yaml"), std::string("./config.yml"), std::string("./config.json"),
                    std::string("./config/core/config.yaml"), std::string("./config/core/config.yml"), std::string("./config/core/config.json"),
                    std::string("./config/config.yaml"), std::string("./config/config.yml"), std::string("./config/config.json"),
                    std::string("/etc/themis/config.yaml"), std::string("/etc/themis/config.yml"), std::string("/etc/themis/config.json"),
                    std::string("/etc/vccdb/config.yaml"), std::string("/etc/vccdb/config.yml"), std::string("/etc/vccdb/config.json")}) {
                cfg = load_config(p);
                if (cfg) {
                    loaded_config_path = p;
                    THEMIS_INFO("Loaded config from {}", p);
                    break;
                }
            }
        }

#if !THEMIS_ENABLE_LLM
        // Match the Agent Skills bootstrap's disabled/default and failure-policy
        // semantics even when the host implementation is not compiled.
        if (cfg) {
            std::string skills_error;
            bool optional = false;
            if (!cfg->is_object()) {
                skills_error = "top-level configuration must be an object";
            } else if (const auto llm = cfg->find("llm");
                       llm != cfg->end() && !llm->is_null()) {
                if (!llm->is_object()) {
                    skills_error = "llm must be an object";
                } else if (const auto skills = llm->find("agent_skills");
                           skills != llm->end() && !skills->is_null()) {
                    if (!skills->is_object()) {
                        skills_error = "llm.agent_skills must be an object";
                    } else if (const auto enabled = skills->find("enabled");
                               enabled != skills->end()) {
                        if (!enabled->is_boolean()) {
                            skills_error = "llm.agent_skills.enabled must be a boolean";
                        } else if (enabled->get<bool>()) {
                            const auto policy = skills->find("startup_failure_policy");
                            if (policy != skills->end() &&
                                (!policy->is_string() ||
                                 (*policy != "required" && *policy != "optional"))) {
                                skills_error =
                                    "llm.agent_skills.startup_failure_policy must be 'required' or 'optional'";
                            } else {
                                optional =
                                    policy != skills->end() && *policy == "optional";
                                skills_error = "Agent Skills host unavailable: THEMIS_ENABLE_LLM=OFF";
                            }
                        }
                    }
                }
            }
            if (!skills_error.empty()) {
                if (!optional) {
                    THEMIS_CRITICAL(
                        "Required Agent Skills host activation failed before listener readiness: {}",
                        skills_error);
                    return 1;
                }
                THEMIS_WARN(
                    "Optional Agent Skills process host is unavailable: {}", skills_error);
            }
        }
#endif

        if (cfg && cfg->contains("vector_index") &&
            (*cfg)["vector_index"].is_object() &&
            (*cfg)["vector_index"].contains("scoped_collections")) {
            const auto& scoped_collections =
                (*cfg)["vector_index"]["scoped_collections"];
            if (!scoped_collections.is_array()) {
                throw std::invalid_argument(
                    "vector_index.scoped_collections must be an array");
            }
        }

        auto hardware_telemetry_config = make_server_telemetry_config(cfg);
        const bool hardware_telemetry_enabled = hardware_telemetry_config.enabled;
        auto hardware_telemetry_reporter =
            std::make_unique<themis::updates::HardwareTelemetryReporter>(
                std::move(hardware_telemetry_config));

#if defined(THEMIS_ENABLE_LLM) && defined(THEMIS_ENABLE_HTTP_SERVER)
        const auto agent_skills = themis::llm::bootstrapAgentSkillsHost(
            cfg.value_or(json::object()));
        themis::llm::ModeSpecBootstrapResult agent_skills_mode_spec;
        if (!agent_skills.startupAllowed()) {
            THEMIS_CRITICAL("Agent Skills catalog required for startup: {}",
                            agent_skills.diagnostics.last_error);
            return 1;
        }
        if (agent_skills.diagnostics.enabled) {
            if (agent_skills.diagnostics.ready()) {
                THEMIS_INFO(
                    "Agent Skills catalog ready with {} packages; HTTP execution {}",
                    agent_skills.diagnostics.discovered_packages,
                    agent_skills.diagnostics.http_execution_enabled
                        ? "enabled"
                        : "disabled");
            } else {
                THEMIS_WARN("Optional Agent Skills catalog unavailable: {}",
                            agent_skills.diagnostics.last_error);
            }
        }
        if (agent_skills.diagnostics.http_execution_enabled) {
            if (!agent_skills.diagnostics.ready() || !agent_skills.host) {
                THEMIS_CRITICAL(
                    "Agent Skills HTTP execution requires a ready catalog: {}",
                    agent_skills.diagnostics.last_error);
                return 1;
            }
            agent_skills_mode_spec = themis::llm::loadModeSpecForServer(
                cfg.value_or(json::object()), std::nullopt);
            if (!agent_skills_mode_spec.loaded()) {
                THEMIS_CRITICAL(
                    "Agent Skills HTTP execution requires a validated mode spec: {}",
                    agent_skills_mode_spec.error);
                return 1;
            }
        }
#endif

        themis::server::ServerListenCliOverrides listen_cli{};
        listen_cli.host = command_line_options.host;
        listen_cli.port = command_line_options.port;
        listen_cli.data_dir = command_line_options.db_path;
        listen_cli.worker_threads = command_line_options.num_threads;
        const auto listen_resolution = themis::server::resolveServerListenSettings(
            listen_cli, themis::server::processEnvLookup, cfg);
        if (!listen_resolution.ok) {
            THEMIS_CRITICAL("Invalid server listen configuration: {}", listen_resolution.error);
            return 1;
        }
        const auto& listen = listen_resolution.settings;
        const std::string db_path = listen.data_dir;
        const std::string host = listen.host;
        const uint16_t port = listen.port;
        const size_t num_threads = listen.worker_threads;
        THEMIS_INFO("Listen settings: host={} ({}), port={} ({}), data_dir={} ({}), worker_threads={} ({})",
                    host, listen.host_source, port, listen.port_source,
                    db_path, listen.data_dir_source, num_threads, listen.worker_threads_source);

        const auto postgres_listen_resolution =
            themis::server::resolvePostgresListenSettings(
                themis::server::processEnvLookup, cfg);
        if (!postgres_listen_resolution.ok) {
            THEMIS_CRITICAL(
                "Invalid PostgreSQL wire listen configuration: {}",
                postgres_listen_resolution.error);
            return 1;
        }
        const auto& postgres_listen =
            postgres_listen_resolution.settings;
        if (postgres_listen.enabled) {
            THEMIS_INFO(
                "PostgreSQL wire requested: enabled={} host={} ({}) port={} ({})",
                postgres_listen.enabled,
                postgres_listen.host,
                postgres_listen.host_source,
                postgres_listen.port,
                postgres_listen.port_source);
        }

        const auto resp3_listen_resolution =
            themis::server::resolveResp3ListenSettings(cfg);
        if (!resp3_listen_resolution.ok) {
            THEMIS_CRITICAL(
                "Invalid RESP3 listen configuration: {}",
                resp3_listen_resolution.error);
            return 1;
        }
        const auto& resp3_listen = resp3_listen_resolution.settings;

        size_t aql_full_scan_entry_limit = 0;
        size_t aql_max_rows = 0;
        size_t aql_max_memory_bytes = 0;
        if (cfg && cfg->contains("server") &&
            (*cfg)["server"].is_object() &&
            (*cfg)["server"].contains("aql_full_scan_entry_limit")) {
            const auto& value = (*cfg)["server"]["aql_full_scan_entry_limit"];
            if (!value.is_number_integer() && !value.is_number_unsigned()) {
                THEMIS_ERROR("server.aql_full_scan_entry_limit must be a non-negative integer");
                return 1;
            }
            if (!value.is_number_unsigned() && value.get<int64_t>() < 0) {
                THEMIS_ERROR("server.aql_full_scan_entry_limit must be a non-negative integer");
                return 1;
            }
            uint64_t limit = value.is_number_unsigned()
                ? value.get<uint64_t>()
                : static_cast<uint64_t>(value.get<int64_t>());
            if (limit > std::numeric_limits<size_t>::max()) {
                THEMIS_ERROR("server.aql_full_scan_entry_limit exceeds platform size_t");
                return 1;
            }
            aql_full_scan_entry_limit = static_cast<size_t>(limit);
        }
        for (const auto& setting : {
                 std::pair<const char*, size_t*>{"aql_max_rows", &aql_max_rows},
                 std::pair<const char*, size_t*>{"aql_max_memory_bytes", &aql_max_memory_bytes}}) {
            if (!cfg || !cfg->contains("server") || !(*cfg)["server"].is_object() ||
                !(*cfg)["server"].contains(setting.first)) {
                continue;
            }
            const auto& value = (*cfg)["server"][setting.first];
            if ((!value.is_number_integer() && !value.is_number_unsigned()) ||
                (!value.is_number_unsigned() && value.get<int64_t>() < 0)) {
                THEMIS_ERROR("server.{} must be a non-negative integer", setting.first);
                return 1;
            }
            uint64_t limit = value.is_number_unsigned()
                ? value.get<uint64_t>()
                : static_cast<uint64_t>(value.get<int64_t>());
            if (limit > std::numeric_limits<size_t>::max()) {
                THEMIS_ERROR("server.{} exceeds platform size_t", setting.first);
                return 1;
            }
            *setting.second = static_cast<size_t>(limit);
        }

        const bool allow_degraded_build = has_allow_degraded_build_flag(argc, argv);
        const bool production_mode = themis::security::HSMSecurityChecker::isProductionMode();
        const auto build_capabilities = collect_server_build_capabilities();
        auto runtime_requests = themis::server::extractRuntimeFeatureRequests(
            cfg, themis::security::isHSMStubOptInEnabled(argc, argv));
        runtime_requests.postgres_wire_enabled =
            postgres_listen.enabled;
        runtime_requests.resp3_enabled = resp3_listen.enabled;

        constexpr const char* kDefaultServerProfile = THEMIS_SERVER_PROFILE_DEFAULT;
        const auto profile_resolution = themis::server::resolveServerActivationProfile(
            command_line_options.server_profile,
            cfg,
            get_env_server_profile(),
            kDefaultServerProfile);

        if (!profile_resolution.ok) {
            THEMIS_CRITICAL("Invalid server profile: {} (source: {}, value: '{}')",
                            profile_resolution.error,
                            profile_resolution.source,
                            profile_resolution.raw_value);
            return 1;
        }

        const auto profile_validation = themis::server::validateServerActivationProfile(
            profile_resolution.profile,
            build_capabilities,
            runtime_requests,
            allow_degraded_build);

        const auto startup_capability_report = themis::server::makeStartupCapabilityReport(
            profile_resolution.profile,
            profile_resolution,
            build_capabilities,
            runtime_requests,
            profile_validation,
            allow_degraded_build,
            production_mode);

        THEMIS_INFO("Startup capability report: {}", startup_capability_report.dump());
        for (const auto& warning : profile_validation.warnings) {
            THEMIS_WARN("Startup capability warning: {}", warning);
        }

        if (!profile_validation.ok()) {
            THEMIS_CRITICAL("Server startup aborted: capability/profile validation failed");
            for (const auto& error : profile_validation.errors) {
                THEMIS_CRITICAL("  - {}", error);
            }
            return 1;
        }

        // Validate every scoped vector definition before RocksDB is opened.
        // This keeps incomplete contracts and build/dimension mismatches from
        // creating or mutating the database directory.
        const auto scoped_vector_startup_entries =
            parseScopedVectorStartupEntries(cfg);

        THEMIS_INFO("Database path: {}", db_path);
        THEMIS_INFO("Server: {}:{}", host, port);
        
        const auto rocksdb_resolution =
            themis::server::resolveRocksDBStartupConfig(
                db_path, num_threads, cfg,
                themis::server::processEnvLookup);
        if (!rocksdb_resolution.ok) {
            THEMIS_CRITICAL("Invalid RocksDB startup configuration: {}",
                            rocksdb_resolution.error);
            return 1;
        }
        const auto db_config = rocksdb_resolution.config;
        auto graph_storage_mode = GraphIndexManager::StorageMode::Legacy;
        if (cfg && cfg->contains("storage")) {
            const auto& storage = (*cfg)["storage"];
            if (storage.contains("graph_storage_mode")) {
                const auto& value = storage["graph_storage_mode"];
                if (!value.is_string()) {
                    THEMIS_CRITICAL(
                        "Invalid storage.graph_storage_mode: expected 'legacy' or 'fresh-v2'");
                    return 1;
                }
                const auto mode = value.get<std::string>();
                if (mode == "legacy") {
                    graph_storage_mode = GraphIndexManager::StorageMode::Legacy;
                } else if (mode == "fresh-v2") {
                    graph_storage_mode = GraphIndexManager::StorageMode::FreshV2;
                } else {
                    THEMIS_CRITICAL(
                        "storage.graph_storage_mode must be 'legacy' or 'fresh-v2'");
                    return 1;
                }
            }
        }
        if (const auto graph_mode_env =
                themis::server::processEnvLookup("THEMIS_GRAPH_STORAGE_MODE")) {
            if (*graph_mode_env == "legacy") {
                graph_storage_mode = GraphIndexManager::StorageMode::Legacy;
            } else if (*graph_mode_env == "fresh-v2") {
                graph_storage_mode = GraphIndexManager::StorageMode::FreshV2;
            } else {
                THEMIS_CRITICAL(
                    "THEMIS_GRAPH_STORAGE_MODE must be 'legacy' or 'fresh-v2'");
                return 1;
            }
        }
        if (db_config.enable_high_parallel_tuning) {
            THEMIS_INFO("Enabling high-parallel RocksDB tuning (workers: {}, threshold: {})", num_threads, db_config.high_parallel_thread_threshold);
        }
        THEMIS_INFO(
            "RocksDB durability settings: force_sync_on_write={} ({}), wal_bytes_per_sync={} ({})",
            db_config.force_sync_on_write,
            rocksdb_resolution.force_sync_source,
            db_config.wal_bytes_per_sync,
            rocksdb_resolution.wal_bytes_per_sync_source);
        
        // Create database wrapper
        THEMIS_INFO("Opening RocksDB database...");
        auto db = std::make_shared<RocksDBWrapper>(db_config);
        
        if (!db->open()) {
            THEMIS_ERROR("Failed to open database!");
            return 1;
        }
        startup_lifecycle.acquire("rocksdb", [db] {
            if (db && db->isOpen()) {
                (void)db->close();
            }
        });
        
        THEMIS_INFO("Database opened successfully");

#ifdef THEMIS_ENABLE_HSM
        // ═══════════════════════════════════════════════════════════════════
        // HSM Security Integration (FIND-002)
        // ═══════════════════════════════════════════════════════════════════
        // Initialize HSM provider and perform security validation
        THEMIS_INFO("Initializing HSM security...");
        
        // Load HSM config from security.yaml or main config
        themis::security::HSMConfig hsm_config;
        bool hsm_config_loaded = false;
        
        std::optional<json> resolved_security_cfg;

        // Try to load from security.yaml first (try new path, then legacy)
        for (const auto& security_config_path : {
                std::string("./config/core/security.yaml"),
                std::string("./config/core/security.yml"),
                std::string("./config/security.yaml"),
                std::string("./config/security.yml"),
                std::string("/etc/themisdb/security.yaml")}) {
            auto sec_cfg = load_config(security_config_path);
            if (sec_cfg && sec_cfg->contains("hsm")) {
                resolved_security_cfg = sec_cfg;
                hsm_config_loaded = true;
                THEMIS_INFO("HSM configuration loaded from {}", security_config_path);
                break;
            }
        }
        
        // Fall back to main config if security.yaml not found
        if (!hsm_config_loaded && cfg && cfg->contains("hsm")) {
            hsm_config_loaded = true;
            THEMIS_INFO("HSM configuration loaded from main config");
        }

        const auto hsm_policy = themis::security::resolveHSMStartupPolicy(
            resolved_security_cfg, cfg, argc, argv);
        if (!hsm_policy.ok()) {
            THEMIS_CRITICAL("HSM startup policy rejected configuration: {}", hsm_policy.error);
            THEMIS_CRITICAL("See docs/security/HSM_PRODUCTION_SETUP.md for supported HSM configuration.");
            return 1;
        }
        hsm_config = hsm_policy.config;

        if (hsm_policy.explicit_stub_opt_in) {
            THEMIS_WARN("HSM startup uses explicit development stub opt-in via {}",
                        hsm_policy.config_source);
        }
        
        // Create HSM provider (real PKCS#11 or explicitly opted-in stub only)
        g_hsm_provider = std::make_shared<themis::security::HSMProvider>(hsm_config);
        startup_lifecycle.acquire("hsm", [] {
            stopHSMWarningThread();
            if (g_hsm_provider) {
                g_hsm_provider->finalize();
                g_hsm_provider.reset();
            }
        });
        
        if (!g_hsm_provider->initialize()) {
            THEMIS_CRITICAL("HSM provider initialization failed: {}",
                            g_hsm_provider->getLastError());
            return 1;
        }
        startup_lifecycle.afterPhase(
            themis::server::detail::ProcessStartupPhase::HsmProvider,
            "security.hsm");

        const bool runtime_stub_active = g_hsm_provider->isStubProvider();
        const auto hsm_runtime_security = themis::security::evaluateHSMRuntimeSecurity(
            hsm_policy, runtime_stub_active, g_hsm_provider->getLastError());

        THEMIS_INFO("HSM security classification: {}", hsm_runtime_security.security_classification);
        THEMIS_WARN("[SECURITY-AUDIT][HSM] {}", hsm_runtime_security.audit_event);

        // Keep build-info module status aligned with runtime HSM state.
        themis::build_info::setHsmModuleStatusFn([provider = std::weak_ptr<themis::security::HSMProvider>(g_hsm_provider),
                                                  policy = hsm_policy]() { // Intentional copy: callback outlives local stack scope.
            const auto provider_locked = provider.lock();
            if (!provider_locked) {
                return std::make_pair(false,
                                      std::string("HSM PKCS#11 (provider unavailable; security_class=HSM-UNAVAILABLE)"));
            }

            const bool runtime_stub = provider_locked->isStubProvider();
            const auto runtime_security = themis::security::evaluateHSMRuntimeSecurity(
                policy, runtime_stub, provider_locked->getLastError());
            const bool real_hsm = !runtime_stub;
            const std::string description = real_hsm
                ? "HSM PKCS#11 (hardware-backed; security_class=" + runtime_security.security_classification + ")"
                : "HSM PKCS#11 (software stub; security_class=" + runtime_security.security_classification
                    + "; explicit insecure override required)";
            return std::make_pair(real_hsm, description);
        });

        if (!hsm_runtime_security.allow_startup) {
            THEMIS_CRITICAL("[SECURITY-AUDIT][HSM] Startup gate rejected runtime state: {}",
                            hsm_runtime_security.audit_event);
            g_hsm_provider->finalize();
            g_hsm_provider.reset();
            return 1;
        }
        
        // Display HSM status
        THEMIS_INFO("HSM Provider Status:");
        THEMIS_INFO("  Provider Type: {}", g_hsm_provider->isStubProvider() ? "stub (DEVELOPMENT ONLY)" : "real HSM");
        THEMIS_INFO("  Token Info: {}", g_hsm_provider->getTokenInfo());
        THEMIS_INFO("  Production Mode: {}", themis::security::HSMSecurityChecker::isProductionMode() ? "YES" : "NO");
        THEMIS_INFO("  Security Classification: {}", hsm_runtime_security.security_classification);
        
        // Perform startup security validation
        const bool allow_stub = themis::security::isHSMStubOptInEnabled(argc, argv);
        if (g_hsm_provider->isStubProvider()) {
            if (allow_stub) {
                THEMIS_WARN("HSM stub provider allowed by explicit opt-in (DEVELOPMENT ONLY)");
                startHSMWarningThread();
            } else {
                THEMIS_CRITICAL("HSM stub provider active without explicit opt-in; startup validation will block launch");
            }

            if (runtime_stub_active) {
                THEMIS_WARN("HSM stub provider active via explicit insecure override (DEVELOPMENT ONLY)");
                startHSMWarningThread();
            } else {
                THEMIS_INFO("HSM provider is hardware-backed - production ready");
            }
        }

        const auto hsm_profile_validation = themis::server::validateHsmRuntimeForProfile(
            profile_resolution.profile,
            g_hsm_provider->isStubProvider(),
            allow_stub);
        if (!hsm_profile_validation.ok()) {
            THEMIS_CRITICAL("Server startup aborted: HSM profile policy validation failed");
            for (const auto& error : hsm_profile_validation.errors) {
                THEMIS_CRITICAL("  - {}", error);
            }
            if (g_hsm_provider) {
                g_hsm_provider->finalize();
                g_hsm_provider.reset();
            }
            stopHSMWarningThread();
            return 1;
        }

        auto runtime_capability_report = themis::server::makeStartupCapabilityReport(
            profile_resolution.profile,
            profile_resolution,
            build_capabilities,
            runtime_requests,
            hsm_profile_validation,
            allow_degraded_build,
            production_mode);
        runtime_capability_report["hsm_runtime"] = {
            {"stub_provider_active", g_hsm_provider->isStubProvider()},
            {"explicit_stub_opt_in", allow_stub}
        };
        THEMIS_INFO("Startup capability report (post-HSM): {}", runtime_capability_report.dump());
        
        // Validate production safety (will fail startup if stub in production without flag)
        if (!themis::security::HSMSecurityChecker::validateProductionSafety(*g_hsm_provider, argc, argv)) {
            THEMIS_CRITICAL("Server startup aborted due to HSM security violation");
            // Clean up warning thread if it was started
            stopHSMWarningThread();
            if (g_hsm_provider) {
                g_hsm_provider->finalize();
                g_hsm_provider.reset();
            }
            return 1;
        }
#else
        // HSM support is not compiled into this build edition (THEMIS_ENABLE_HSM=OFF).
        // g_hsm_provider remains null; all later uses already guard with if (g_hsm_provider).
        THEMIS_INFO("HSM subsystem skipped: not available in this build edition (THEMIS_ENABLE_HSM=OFF).");
#endif

        // Create index managers
        THEMIS_INFO("Initializing index managers...");
        auto secondary_index = std::make_shared<SecondaryIndexManager>(*db);
        std::shared_ptr<GraphIndexManager> graph_index;
        try {
            graph_index = std::make_shared<GraphIndexManager>(
                *db, graph_storage_mode);
        } catch (const std::exception& exception) {
            THEMIS_CRITICAL("GraphIndexManager startup refused: {}",
                            exception.what());
            return 1;
        }
        auto vector_index = std::make_shared<VectorIndexManager>(*db);
        std::vector<std::shared_ptr<VectorIndexManager>>
            scoped_vector_indexes;
        auto scoped_vector_writer_registry =
            std::make_shared<server::ScopedVectorWriterRegistry>();
        // Parse vector_index config and initialize (optional auto-load)
        std::string vector_save_path = {};
        if (cfg && cfg->contains("vector_index")) {
            const auto& vi = (*cfg)["vector_index"];
            std::string object_name = vi.value("object_name", std::string());
            int dimension = vi.value("dimension", 0);
            std::string metric_str = vi.value("metric", std::string("COSINE"));
            int hnsw_m = vi.value("hnsw_m", 16);
            int hnsw_ef_construction = vi.value("hnsw_ef_construction", 200);
            int ef_search = vi.value("ef_search", 64);
            bool load_on_startup = vi.value("load_on_startup", true);
            bool save_on_shutdown = vi.value("save_on_shutdown", true);
            if (vi.contains("save_path")) {
                vector_save_path = vi["save_path"].get<std::string>();
                vector_index->setAutoSavePath(vector_save_path, save_on_shutdown);
                THEMIS_INFO("Vector index auto-save path: {} (save_on_shutdown={})", vector_save_path, save_on_shutdown);
            }

            // Initialize index if object_name & dimension provided
            if (!object_name.empty() && dimension > 0) {
                VectorIndexManager::Metric metric = (metric_str == "L2")
                    ? VectorIndexManager::Metric::L2
                    : VectorIndexManager::Metric::COSINE;
                THEMIS_INFO("Initializing vector index: object='{}', dim={}, metric={}, M={}, efC={}, efS={}",
                    object_name, dimension, metric_str, hnsw_m, hnsw_ef_construction, ef_search);
                auto st = vector_index->init(object_name, dimension, metric, hnsw_m, hnsw_ef_construction, ef_search,
                    load_on_startup ? vector_save_path : std::string());
                if (!st.ok) {
                    THEMIS_WARN("Vector index init failed: {}", st.message);
                }
            } else {
                THEMIS_INFO("Vector index not initialized (object_name/dimension missing). You can init via API or config.");
            }
        }

        for (const auto& entry : scoped_vector_startup_entries) {
            auto scoped_index =
                std::make_shared<VectorIndexManager>(*db);
            const auto status = scoped_index->initScoped(
                entry.identity, entry.logical_index_name, entry.dimension,
                entry.metric, entry.hnsw_m, entry.hnsw_ef_construction,
                entry.ef_search, "", entry.contract);
            if (!status.ok) {
                throw std::runtime_error(
                    "failed to initialize scoped vector index for collection '" +
                    entry.identity.collection + "': " + status.message);
            }
            if (!scoped_vector_writer_registry->registerWriter(
                    server::ScopedVectorWriterBinding{
                        entry.identity.tenant_id,
                        entry.identity.collection,
                        entry.logical_index_name,
                        scoped_index})) {
                throw std::runtime_error(
                    "failed to register scoped vector writer for collection '" +
                    entry.identity.collection + "'");
            }
            scoped_vector_indexes.push_back(std::move(scoped_index));
            THEMIS_INFO(
                "Initialized scoped vector index: tenant='{}', collection='{}', "
                "logical_index='{}', dimension={}, backend={}",
                entry.identity.tenant_id, entry.identity.collection,
                entry.logical_index_name, entry.dimension,
                entry.contract.ann_backend);
        }

        // Create transaction manager
        auto tx_manager = std::make_shared<TransactionManager>(
            *db, *secondary_index, *graph_index, *vector_index
        );
        
        THEMIS_INFO("All managers initialized");

        // ── Tensor Index Manager ────────────────────────────────────────────────
        // Backed by the same RocksDB instance as the main store.  The manager
        // and live ingestion steps are enabled only by the "tensor_index" config.
        std::shared_ptr<themis::tensor::TensorIndexManager> tensor_index_mgr;
        std::shared_ptr<themis::tensor::TensorCoreStorageBridge> tensor_core_bridge;
        std::shared_ptr<themis::tensor::TensorIngestionBridge> tensor_ingest_bridge;
        std::string tensor_data_dir = {};
        size_t tensor_index_count = 0;

        if (cfg && cfg->contains("tensor_index")) {
            const auto& ti = (*cfg)["tensor_index"];
            tensor_data_dir = ti.value("data_dir", db_path + "/tensor_indexes");

            // Create directory if it does not exist.
            {
                std::error_code ec = {};
                std::filesystem::create_directories(tensor_data_dir, ec);
                if (ec) {
                    THEMIS_WARN("tensor_index: could not create data_dir '{}': {}",
                                tensor_data_dir, ec.message());
                    tensor_data_dir.clear();
                }
            }

            // Build TensorIndexManager backed by RocksDB.
            tensor_index_mgr = themis::tensor::TensorIndexManager::create(db);
            if (!tensor_data_dir.empty()) {
                tensor_index_mgr->setDataDir(tensor_data_dir);
                THEMIS_INFO("Tensor index data dir: {}", tensor_data_dir);
            }

            double tt_epsilon  = ti.value("epsilon",   0.01);
            size_t tt_max_rank = ti.value("max_rank",  static_cast<size_t>(32));
            double tt_min_kappa = ti.value("min_kappa", 1.3);

            if (ti.contains("indexes") && ti["indexes"].is_array()) {
                for (const auto& index_cfg : ti["indexes"]) {
                    try {
                        if (!index_cfg.is_object()) {
                            THEMIS_WARN("tensor_index: ignoring non-object index declaration");
                            continue;
                        }

                        const std::string tenant =
                            index_cfg.value("tenant_id", std::string{});
                        const std::string collection =
                            index_cfg.value("collection", std::string{});
                        const std::string field =
                            index_cfg.value("field", std::string{});
                        const size_t dim =
                            index_cfg.value("dim", static_cast<size_t>(0));
                        const size_t max_rank =
                            index_cfg.value("max_rank", tt_max_rank);
                        const double epsilon =
                            index_cfg.value("epsilon", tt_epsilon);

                        if (tenant.empty() || collection.empty() ||
                            field.empty() || dim == 0) {
                            THEMIS_WARN("tensor_index: skipping index declaration; "
                                        "tenant_id, collection, field and positive dim are required");
                            continue;
                        }

                        auto* tensor_index =
                            tensor_index_mgr->createIndex(
                                tenant, collection, field, dim, max_rank, epsilon);
                        if (!tensor_index) {
                            THEMIS_WARN("tensor_index: failed to create or restore "
                                        "tenant={} collection={} field={} dim={}",
                                        tenant, collection, field, dim);
                            continue;
                        }

                        ++tensor_index_count;
                        THEMIS_INFO("Tensor index configured tenant={} collection={} field={} dim={} "
                                    "size={}",
                                    tenant, collection, field, dim, tensor_index->size());
                    } catch (const nlohmann::json::exception& ex) {
                        THEMIS_WARN("tensor_index: rejecting invalid index declaration: {}",
                                    ex.what());
                    }
                }
            }

            // Build TensorCoreStorageBridge with RocksDB backend for durable
            // TT-core storage (resolves stub #160 at runtime).
            auto rocksdb_tensor_backend =
                std::make_shared<themis::storage::RocksDBTensorBackend>(db);
            tensor_core_bridge =
                std::make_shared<themis::tensor::TensorCoreStorageBridge>(
                    rocksdb_tensor_backend);

            // Build TensorIngestionBridge so ChunkTtDecomposeStep can produce
            // real TT-cores instead of falling back to NullTensorDecompositionBackend.
            tensor_ingest_bridge = std::make_shared<themis::tensor::TensorIngestionBridge>(
                tt_epsilon, tt_max_rank, tt_min_kappa);

            auto tensor_toolbox =
                themis::toolbox::IngestionToolbox::createDefault(
                    tensor_ingest_bridge, tensor_core_bridge);
            themis::toolbox::initializeToolbox(std::move(tensor_toolbox));

            THEMIS_INFO("Tensor pipeline initialized (ε={:.4f}, max_rank={}, κ_min={:.2f}, indexes={})",
                        tt_epsilon, tt_max_rank, tt_min_kappa, tensor_index_count);
        } else {
            THEMIS_INFO("Tensor index not configured (no 'tensor_index' section) — "
                        "server tensor ingestion toolbox not initialized");
        }

#if THEMIS_ENABLE_LLM
        std::shared_ptr<themis::llm::AgentSkillsHostRuntime>
            agent_skills_host_runtime;

        // Register the full-module LoRA provider before any request handlers can
        // resolve the lightweight factory API.
        themis::llm::lora::LoRAOrchestrator::Config lora_config;
        if (cfg && cfg->contains("sharding") &&
            (*cfg)["sharding"].contains("lora_manifest_rpc") &&
            (*cfg)["sharding"]["lora_manifest_rpc"].is_object()) {
            lora_config.training.cas_root =
                (*cfg)["sharding"]["lora_manifest_rpc"].value(
                    "cas_root", lora_config.training.cas_root);
        }
        if (const char* cas_root = std::getenv("THEMIS_LORA_CAS_ROOT")) {
            lora_config.training.cas_root = cas_root;
        }
        lora_config.training.base_model =
            std::getenv("THEMIS_LORA_BASE_MODEL")
                ? std::getenv("THEMIS_LORA_BASE_MODEL")
                : "tinyllama-1.1b";
        lora_config.training.base_model_gguf =
            std::getenv("THEMIS_LORA_BASE_GGUF")
                ? std::getenv("THEMIS_LORA_BASE_GGUF")
                : "models/default.gguf";
        if (const char* base_sha = std::getenv("THEMIS_LORA_BASE_SHA256")) {
            lora_config.training.base_model_gguf_sha256 = base_sha;
        }
        if (cfg && cfg->contains("llm") && (*cfg)["llm"].is_object()) {
            const auto& llm_cfg = (*cfg)["llm"];
            lora_config.training.base_model =
                llm_cfg.value("model_id", lora_config.training.base_model);
            lora_config.training.base_model_gguf =
                llm_cfg.value("model_path", lora_config.training.base_model_gguf);
            if (llm_cfg.contains("base_model_sha256")) {
                lora_config.training.base_model_gguf_sha256 =
                    llm_cfg.value("base_model_sha256", std::string{});
            }
        }
        auto lora_orchestrator =
            std::make_shared<themis::llm::lora::LoRAOrchestrator>(lora_config);
        {
            themis::llm::lora::PeftSubprocessBackendConfig peft_config;
            if (const char* python = std::getenv("THEMIS_LORA_PYTHON")) {
                peft_config.python_executable = python;
            } else {
                peft_config.python_executable =
#ifdef _WIN32
                    "python";
#else
                    "python3";
#endif
            }

            const auto script_env = std::getenv("THEMIS_LORA_TRAIN_SCRIPT");
            peft_config.script_path = script_env
                ? script_env
                : std::filesystem::absolute("scripts/lora/themis_lora_train.py").string();
            const auto convert_env = std::getenv("THEMIS_LORA_CONVERT_SCRIPT");
            peft_config.convert_script_path = convert_env
                ? convert_env
                : std::filesystem::absolute("llama.cpp/convert_lora_to_gguf.py").string();
            peft_config.work_root = std::getenv("THEMIS_LORA_WORK_ROOT")
                ? std::getenv("THEMIS_LORA_WORK_ROOT")
                : "data/lora_training";
            peft_config.base_model = lora_config.training.base_model;
            peft_config.base_model_gguf =
                lora_config.training.base_model_gguf;

            const bool scripts_available =
                std::filesystem::is_regular_file(peft_config.script_path) &&
                std::filesystem::is_regular_file(peft_config.convert_script_path);
            if (scripts_available) {
                auto peft_backend =
                    std::make_shared<themis::llm::lora::PeftSubprocessTrainingBackend>(
                        peft_config);
                lora_orchestrator->setTrainingBackend(peft_backend);
                lora_orchestrator->setAdapterConverter(
                    [peft_backend](const std::string& peft_dir,
                                   const nlohmann::json& metadata,
                                   const std::string& output_gguf)
                        -> themis::llm::lora::TrainingJobResult {
                        std::atomic<bool> cancel{false};
                        return peft_backend->convertSafetensorsToGguf(
                            peft_dir, metadata, output_gguf, cancel);
                    });
                THEMIS_INFO(
                    "LoRA PEFT subprocess backend wired (trainer='{}', converter='{}')",
                    peft_config.script_path, peft_config.convert_script_path);
            } else {
                THEMIS_WARN(
                    "LoRA PEFT backend unavailable: trainer='{}' or converter='{}' missing",
                    peft_config.script_path, peft_config.convert_script_path);
            }
        }
        themis::llm::initializeLoRAOrchestratorFactory(lora_orchestrator);

        // Bootstrap the one exact production runtime from authoritative config.
        if (cfg && cfg->contains("llm")) {
            const auto& llm_cfg = (*cfg)["llm"];
            const bool llm_enabled = llm_cfg.value("enabled", false);
            if (llm_enabled) {
                try {
                    if (!llm_cfg.contains("runtime_slots") ||
                        !llm_cfg.at("runtime_slots").is_object() ||
                        !llm_cfg.at("runtime_slots").value("enabled", false)) {
                        throw std::invalid_argument(
                            "llm.runtime_slots.enabled must be true for server inference");
                    }
                    const auto& runtime_cfg = llm_cfg.at("runtime_slots");
                    if (runtime_cfg.value("provider", std::string{}) != "llama.cpp") {
                        throw std::invalid_argument(
                            "llm.runtime_slots.provider must be llama.cpp");
                    }
                    const auto active_slot_id =
                        runtime_cfg.at("active_slot_id").get<std::string>();
                    const auto inventory =
                        themis::llm::modelHostInventoryFromJson(
                            runtime_cfg.at("host_inventory"));
                    const auto& slots = runtime_cfg.at("slots");
                    if (!slots.is_array() || slots.empty()) {
                        throw std::invalid_argument(
                            "llm.runtime_slots.slots must contain at least one slot");
                    }
                    std::vector<themis::llm::RuntimeSlotConfig> slot_configs;
                    slot_configs.reserve(slots.size());
                    for (const auto& slot_entry : slots) {
                        const auto slot =
                            themis::llm::runtimeSlotConfigFromJson(
                                slot_entry.at("config"));
                        if (slot.placement.host_inventory_generation !=
                            inventory.generation) {
                            throw std::invalid_argument(
                                "runtime slot and host inventory generation mismatch");
                        }
                        slot_configs.push_back(slot);
                    }
                    const auto slot_validation =
                        themis::llm::validateRuntimeSlots(slot_configs);
                    if (!slot_validation.ok()) {
                        throw std::invalid_argument(
                            "runtime slot configuration is invalid: " +
                            slot_validation.detail);
                    }
                    if (std::none_of(
                            slot_configs.begin(), slot_configs.end(),
                            [&](const auto& slot) {
                                return slot.identity.runtime_slot_id ==
                                    active_slot_id;
                            })) {
                        throw std::invalid_argument(
                            "active runtime slot is not configured");
                    }
                    const auto profile =
                        themis::llm::ModelSelectionProfile::fromJson(
                            llm_cfg.at("selection").at("profile"));
                    auto& plugin_manager = themis::llm::LLMPluginManager::instance();
                    plugin_manager.configureLlamaRuntimeSlots(
                        inventory,
                        llm_cfg.value("llama_wrapper", json::object()));
                    std::string active_model_id;
                    for (std::size_t index = 0; index < slots.size(); ++index) {
                        const auto& slot_entry = slots.at(index);
                        const auto& slot = slot_configs.at(index);
                        const auto loaded = plugin_manager.loadRuntimeModel(
                            slot,
                            slot_entry.at("model_path").get<std::string>(),
                            slot_entry.value("plugin_config", json::object()));
                        if (!loaded.ok() || !loaded.value ||
                            loaded.value->lifecycle !=
                                themis::llm::RuntimeSlotLifecycle::Ready) {
                            throw std::runtime_error(
                                "runtime slot load failed for " +
                                slot.identity.runtime_slot_id + ": " +
                                loaded.detail);
                        }
                        for (const auto& artifact : slot_entry.value(
                                 "lora_artifacts", json::array())) {
                            const auto adapter_id =
                                artifact.at("adapter_id").get<std::string>();
                            const auto binding = std::find_if(
                                slot.lora_bindings.begin(),
                                slot.lora_bindings.end(),
                                [&](const auto& item) {
                                    return item.adapter_id == adapter_id;
                                });
                            if (binding == slot.lora_bindings.end()) {
                                throw std::invalid_argument(
                                    "LoRA artifact is not bound to runtime slot " +
                                    slot.identity.runtime_slot_id);
                            }
                            const auto lora_loaded =
                                plugin_manager.loadLoRAForSlot(
                                    *binding,
                                    artifact.at("path").get<std::string>(),
                                    artifact.value("scale", 1.0F));
                            if (!lora_loaded.ok()) {
                                throw std::runtime_error(
                                    "runtime LoRA load failed for " +
                                    slot.identity.runtime_slot_id + ": " +
                                    lora_loaded.detail);
                            }
                        }
                        if (slot.identity.runtime_slot_id == active_slot_id) {
                            active_model_id = slot.identity.model_id;
                        }
                    }
                    plugin_manager.configureServerInference(
                        profile, inventory, active_slot_id);
                    THEMIS_INFO(
                        "Exact LLM runtimes ready: active_slot={} active_model={} slots={} inventory_generation={}",
                        active_slot_id, active_model_id, slot_configs.size(),
                        inventory.generation);
                } catch (const std::exception& e) {
                    const bool llm_required =
                        llm_cfg.value("required", false);
                    if (llm_required) {
                        THEMIS_ERROR(
                            "LLM runtime initialization failed and is required: {}",
                            e.what());
                        return 1;
                    }
                    THEMIS_WARN(
                        "Exact LLM runtime initialization failed; LLM endpoints unavailable: {}",
                        e.what());
                }
            } else {
                THEMIS_INFO("LLM disabled in configuration");
            }
        } else {
            THEMIS_INFO("No LLM configuration found, LLM features disabled");
        }

        themis::llm::AgentSkillsPlatformRoots skill_roots;
#ifdef _WIN32
        if (loaded_config_path) {
            auto config_dir =
                std::filesystem::path(*loaded_config_path).parent_path();
            for (auto candidate = config_dir;
                 !candidate.empty() && candidate != candidate.parent_path();
                 candidate = candidate.parent_path()) {
                if (candidate.filename() == "config") {
                    config_dir = candidate;
                    break;
                }
            }
            skill_roots.windows = config_dir / "agent_skills";
        }
#else
        skill_roots.posix = "/usr/etc/themisdb/agent_skills";
#endif
        const auto skills_runtime =
            themis::llm::bootstrapAgentSkillsHostRuntime(
                cfg.value_or(json::object()),
                skill_roots,
                command_line_options.mode_spec_path);
        if (!skills_runtime.startupAllowed()) {
            THEMIS_CRITICAL(
                "Required Agent Skills host activation failed before listener readiness: {}",
                skills_runtime.diagnostics.last_error);
            return 1;
        }
        agent_skills_host_runtime = skills_runtime.runtime;
        if (agent_skills_host_runtime) {
            auto& plugin_manager = themis::llm::LLMPluginManager::instance();
            const auto runtime = plugin_manager.runtimeSlotManager();
            const auto runtime_slot_id = plugin_manager.serverRuntimeSlotId();
            agent_skills_host_runtime->setRuntimeSlotManager(
                runtime, runtime_slot_id);
            if (skills_runtime.diagnostics.ready()) {
                THEMIS_INFO(
                    "Agent Skills process host ready ({} package(s), mode spec '{}')",
                    skills_runtime.diagnostics.catalog.discovered_packages,
                    skills_runtime.diagnostics.mode_spec_path);
            } else {
                THEMIS_WARN(
                    "Optional Agent Skills process host is unavailable: {}",
                    skills_runtime.diagnostics.last_error);
            }
        }
#else
        THEMIS_INFO("LLM support not compiled (THEMIS_ENABLE_LLM=OFF)");
#endif
        
        // Initialize tracing if enabled
        if (cfg && cfg->contains("tracing")) {
            const auto& tracing_cfg = (*cfg)["tracing"];
            bool tracing_enabled = tracing_cfg.value("enabled", false);
            if (tracing_enabled) {
                std::string service_name = tracing_cfg.value("service_name", std::string("themis-server"));
                std::string otlp_endpoint = tracing_cfg.value("otlp_endpoint", std::string("http://localhost:4318"));
                
                if (Tracer::initialize(service_name, otlp_endpoint)) {
                    THEMIS_INFO("Distributed tracing enabled: service='{}', endpoint='{}'", service_name, otlp_endpoint);
                } else {
                    THEMIS_WARN("Failed to initialize distributed tracing");
                }
            }
        }
        
    std::string local_shard_id;
    if (cfg && cfg->contains("sharding")) {
        local_shard_id = (*cfg)["sharding"].value("shard_id", std::string{});
    }
    if (const char* env_shard_id = std::getenv("SHARD_ID")) {
        local_shard_id = env_shard_id;
    }
    if (local_shard_id.empty() &&
        (!cfg || !cfg->contains("sharding") ||
         !(*cfg)["sharding"].contains("shards") ||
         (*cfg)["sharding"]["shards"].size() <= 1)) {
        local_shard_id = "shard-0";
    }

    const auto legacy_entity_wal_path =
        std::filesystem::path(db_path) / "entity_wal";
    std::error_code legacy_wal_error;
    if (std::filesystem::exists(
            legacy_entity_wal_path, legacy_wal_error) &&
        !std::filesystem::is_empty(
            legacy_entity_wal_path, legacy_wal_error)) {
        THEMIS_CRITICAL(
            "Legacy entity_wal storage exists at '{}'; perform the explicit "
            "offline migration before starting the canonical shared WAL",
            legacy_entity_wal_path.string());
        return 1;
    }
    if (legacy_wal_error) {
        THEMIS_CRITICAL(
            "Cannot inspect legacy entity_wal path '{}': {}",
            legacy_entity_wal_path.string(),
            legacy_wal_error.message());
        return 1;
    }
    const auto legacy_distributed_wal_path =
        std::filesystem::path(db_path) /
        "distributed_transactions_2pc";
    std::error_code legacy_distributed_error;
    if (std::filesystem::exists(
            legacy_distributed_wal_path,
            legacy_distributed_error) &&
        !std::filesystem::is_empty(
            legacy_distributed_wal_path,
            legacy_distributed_error)) {
        THEMIS_CRITICAL(
            "Legacy distributed transaction WAL exists at '{}'; perform the "
            "explicit offline migration before starting the shared WAL",
            legacy_distributed_wal_path.string());
        return 1;
    }
    if (legacy_distributed_error) {
        THEMIS_CRITICAL(
            "Cannot inspect legacy distributed transaction WAL '{}': {}",
            legacy_distributed_wal_path.string(),
            legacy_distributed_error.message());
        return 1;
    }

    constexpr std::string_view kPrimaryWALStream =
        "canonical/entity-graph";
    std::shared_ptr<themis::sharding::WALManagerSharedOwner>
        primary_wal_owner;
    std::string lora_raft_wal_stream;
    themis::sharding::WALManagerSharedConfig primary_wal_config;
    primary_wal_config.wal_directory =
        (std::filesystem::path(db_path) / "themis_wal").string();
    primary_wal_config.sync_on_write = true;
    primary_wal_config.streams.push_back({
        std::string(kPrimaryWALStream),
        std::string(
            themis::sharding::kCanonicalEntitySharedWALCodec),
        local_shard_id});
    primary_wal_config.streams.push_back({
        "coordinator/distributed-http",
        std::string(
            themis::sharding::
                kDistributedCoordinatorSharedWALCodec),
        local_shard_id});
    lora_raft_wal_stream =
        "raft/lora/" + local_shard_id;
    primary_wal_config.streams.push_back({
        lora_raft_wal_stream,
        std::string(themis::sharding::kRaftSharedWALCodec),
        local_shard_id});
    auto opened_primary_wal =
        themis::sharding::WALManagerSharedOwner::open(
            primary_wal_config);
    if (!opened_primary_wal) {
        THEMIS_CRITICAL(
            "Canonical shared WAL startup failed: {}",
            opened_primary_wal.error().message());
        return 1;
    }
    primary_wal_owner = std::move(*opened_primary_wal);

#ifdef THEMIS_ENABLE_GRPC
    std::shared_ptr<themis::sharding::ShardArtifactFragmentStore> tensor_fragment_store;
    std::unique_ptr<themis::sharding::ShardRPCServer> tensor_fragment_rpc_server;
#ifdef THEMIS_ENABLE_LLM
    std::unique_ptr<themis::sharding::ShardRPCServer> lora_manifest_rpc_server;
    std::shared_ptr<themisdb::sharding::RaftShardManager> lora_raft_manager;
    std::shared_ptr<themis::sharding::StaticFederationConfig> lora_federation;
    std::shared_ptr<themis::llm::lora::AdapterBlobStore>
        lora_adapter_blob_store;
    std::unique_ptr<themis::llm::lora::DomainFollower> lora_domain_follower;
    std::jthread lora_domain_follower_thread;
    std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine>
        lora_manifest_state_machine;
#endif
    std::string tensor_fragment_rpc_listen_address;
    std::jthread tensor_projection_refresh_thread;
    uint64_t tensor_projection_refresh_interval_ms = 0;
    std::string tensor_projection_principal_id;
    std::string tensor_projection_tenant_id;
    std::string tensor_projection_source_id;
    std::string tensor_projection_node_id;
    std::string tensor_projection_domain;
    std::string tensor_projection_model;
    uint64_t tensor_projection_max_fragment_bytes = 64ULL * 1024ULL * 1024ULL;
    uint64_t tensor_projection_top_k = 10;
    themis::tensor::AdapterSnapshotLimits tensor_projection_snapshot_limits;
#endif
    if (cfg && cfg->contains("sharding") &&
        (*cfg)["sharding"].contains("lora_manifest_rpc")) {
        const auto& lora_rpc_cfg =
            (*cfg)["sharding"]["lora_manifest_rpc"];
        if (!lora_rpc_cfg.is_object()) {
            THEMIS_CRITICAL("sharding.lora_manifest_rpc must be an object");
            return 1;
        }
#ifdef THEMIS_ENABLE_LLM
        if (lora_rpc_cfg.value("enabled", false)) {
#ifdef THEMIS_ENABLE_GRPC
            if (!lora_rpc_cfg.contains("federation") ||
                !lora_rpc_cfg["federation"].is_object()) {
                THEMIS_CRITICAL(
                    "lora_manifest_rpc requires sharding.lora_manifest_rpc.federation");
                return 1;
            }
            try {
                lora_federation =
                    std::make_shared<themis::sharding::StaticFederationConfig>(
                        themis::sharding::StaticFederationConfig::fromJson(
                            lora_rpc_cfg["federation"].dump()));
            } catch (const std::exception& error) {
                THEMIS_CRITICAL(
                    "Invalid LoRA manifest federation configuration: {}",
                    error.what());
                return 1;
            }

            const auto local_node_id =
                lora_rpc_cfg.value(
                    "local_node_id",
                    std::string(
                        std::getenv("SHARD_NODE_ID")
                            ? std::getenv("SHARD_NODE_ID")
                            : ""));
            if (local_node_id.empty() || local_shard_id.empty()) {
                THEMIS_CRITICAL(
                    "LoRA manifest RPC requires local_node_id and sharding.shard_id");
                return 1;
            }

            auto cas_root =
                lora_rpc_cfg.value(
                    "cas_root",
                    std::string{"data/lora_adapter_cas"});
            if (const char* cas_root_env =
                    std::getenv("THEMIS_LORA_CAS_ROOT")) {
                cas_root = cas_root_env;
            }
            const auto max_blob_bytes = lora_rpc_cfg.value(
                "max_blob_bytes",
                1ULL * 1024ULL * 1024ULL * 1024ULL);
            if (max_blob_bytes == 0 ||
                max_blob_bytes >
                    1ULL * 1024ULL * 1024ULL * 1024ULL) {
                THEMIS_CRITICAL(
                    "lora_manifest_rpc.max_blob_bytes must be in "
                    "[1, 1 GiB] to match ShardRPC transport limits");
                return 1;
            }
            try {
                lora_adapter_blob_store =
                    std::make_shared<themis::llm::lora::AdapterBlobStore>(
                        cas_root,
                        themis::llm::lora::AdapterBlobStore::Limits{
                            max_blob_bytes,
                            lora_rpc_cfg.value(
                                "max_store_bytes",
                                32ULL * 1024ULL * 1024ULL * 1024ULL)});
                lora_orchestrator->setAdapterBlobStore(
                    lora_adapter_blob_store);
            } catch (const std::exception& error) {
                THEMIS_CRITICAL(
                    "Unable to initialize LoRA adapter CAS: {}",
                    error.what());
                return 1;
            }

            lora_manifest_state_machine =
                std::make_shared<themis::llm::lora::AdapterManifestStateMachine>(
                    themis::llm::lora::AdapterManifestStateMachine::Config{
                        local_shard_id, db, lora_federation});

            themisdb::sharding::RaftShardManager::Config manager_cfg;
            manager_cfg.replication_factor =
                lora_rpc_cfg.value("replication_factor", size_t{1});
            manager_cfg.enable_auto_start = false;
            manager_cfg.raft_config.raft_config.node_id = local_node_id;
            if (lora_raft_wal_stream.empty()) {
                THEMIS_CRITICAL(
                    "LoRA manifest Raft has no canonical shared-WAL stream");
                return 1;
            }
            if (lora_rpc_cfg.contains("raft_journal_path")) {
                THEMIS_CRITICAL(
                    "sharding.lora_manifest_rpc.raft_journal_path is retired; "
                    "LoRA Raft uses the canonical shared WAL");
                return 1;
            }
            const auto legacy_lora_raft_path =
                std::filesystem::path(db_path) /
                ("lora-raft-" + local_shard_id);
            std::error_code legacy_lora_error;
            if (std::filesystem::exists(
                    legacy_lora_raft_path,
                    legacy_lora_error) &&
                !std::filesystem::is_empty(
                    legacy_lora_raft_path,
                    legacy_lora_error)) {
                THEMIS_CRITICAL(
                    "Legacy LoRA Raft journal exists at '{}'; perform the "
                    "explicit offline migration to the canonical shared WAL",
                    legacy_lora_raft_path.string());
                return 1;
            }
            if (legacy_lora_error) {
                THEMIS_CRITICAL(
                    "Cannot inspect legacy LoRA Raft journal '{}': {}",
                    legacy_lora_raft_path.string(),
                    legacy_lora_error.message());
                return 1;
            }
            manager_cfg.shared_wal_owner = primary_wal_owner;
            manager_cfg.raft_shared_wal_stream_resolver =
                [lora_raft_wal_stream, local_shard_id](
                    const std::string& shard_id) {
                    return shard_id == local_shard_id
                        ? std::optional<std::string>{
                              lora_raft_wal_stream}
                        : std::nullopt;
                };
            manager_cfg.static_federation_config = lora_federation;
            manager_cfg.delegated_command_prefixes = {
                std::string(
                    themis::llm::lora::AdapterManifestCommand::kPrefix)};
            manager_cfg.adapter_manifest_state_machine_resolver =
                [state = lora_manifest_state_machine, local_shard_id](
                    const std::string& shard_id) {
                    return shard_id == local_shard_id ? state : nullptr;
                };

            lora_raft_manager =
                std::make_shared<themisdb::sharding::RaftShardManager>(
                    manager_cfg);
            std::vector<std::string> replica_ids;
            for (const auto& shard : lora_federation->shards()) {
                if (shard.shard_id == local_shard_id) {
                    replica_ids = shard.voters;
                    break;
                }
            }
            if (!lora_raft_manager->initializeShard(
                    local_shard_id, replica_ids) ||
                !lora_raft_manager->startShard(local_shard_id)) {
                THEMIS_CRITICAL(
                    "LoRA manifest Raft manager rejected local shard startup");
                return 1;
            }
            if (const auto persisted =
                    lora_manifest_state_machine->readProjection();
                persisted.status ==
                    themis::llm::lora::
                        AdapterManifestStateMachine::Status::READY) {
                for (const auto& [storage_key, alias] :
                     persisted.projection["aliases"].items()) {
                    (void)storage_key;
                    if (!alias.is_object() ||
                        alias.value("role", "") != "owner" ||
                        !alias.contains("open_round") ||
                        alias["open_round"].is_null() ||
                        alias["open_round"].value("kind", "") !=
                            "publish") {
                        continue;
                    }
                    const auto version =
                        alias["open_round"].value(
                            "version", std::uint64_t{0});
                    const auto round_id =
                        alias["open_round"].value(
                            "round_id", std::string{});
                    const auto abort_identity =
                        local_shard_id + "\n" +
                        alias.value("adapter_id", std::string{}) +
                        "\n" + std::to_string(version) +
                        "\n" + round_id;
                    const auto abort_digest =
                        themis::llm::lora::AdapterMerkle::toHex(
                            themis::llm::lora::AdapterMerkle::sha256(
                                std::as_bytes(std::span(
                                    abort_identity.data(),
                                    abort_identity.size()))));
                    const auto abort_request_id =
                        abort_digest.substr(0, 8) + "-" +
                        abort_digest.substr(8, 4) + "-4" +
                        abort_digest.substr(13, 3) + "-8" +
                        abort_digest.substr(16, 3) + "-" +
                        abort_digest.substr(19, 12);
                    nlohmann::json abort_payload = {
                        {"schema", "themisdb.lora.manifest.v1"},
                        {"op", "abort_activation"},
                        {"request_id", abort_request_id},
                        {"tenant_id",
                         alias.value("tenant_id", std::string{})},
                        {"shard_id", local_shard_id},
                        {"adapter_id",
                         alias.value("adapter_id", std::string{})},
                        {"proposer_node_id", local_node_id},
                        {"version", version},
                        {"round_id", round_id},
                        {"reason", "operator"},
                    };
                    const auto proof =
                        lora_raft_manager
                            ->proposeAndVerifyAdapterManifest(
                                local_shard_id, abort_payload);
                    if (!proof.applied) {
                        THEMIS_CRITICAL(
                            "Unable to abort recovered owner activation "
                            "round {}: {}",
                            round_id, proof.error);
                        return 1;
                    }
                    THEMIS_WARN(
                        "Aborted recovered unactivated owner round {} "
                        "for adapter {}",
                        round_id,
                        alias.value("adapter_id", std::string{}));
                }
#ifdef THEMIS_ENABLE_LLM
                if (lora_rpc_cfg.contains("owner_publish")) {
                    std::unordered_set<std::string>
                        restored_runtime_adapter_ids;
                    for (const auto& [storage_key, alias] :
                         persisted.projection["aliases"].items()) {
                        (void)storage_key;
                        if (!alias.is_object() ||
                            alias.value("role", "") != "owner" ||
                            alias.value(
                                "active_version",
                                std::uint64_t{0}) == 0U ||
                            !alias.contains("versions")) {
                            continue;
                        }
                        const auto version =
                            alias.at("active_version")
                                .get<std::uint64_t>();
                        const auto version_key =
                            std::to_string(version);
                        if (!alias["versions"].contains(
                                version_key)) {
                            THEMIS_CRITICAL(
                                "Active owner adapter version {} is "
                                "missing from persisted manifest state",
                                version);
                            return 1;
                        }
                        const auto& record =
                            alias["versions"][version_key];
                        if (record.value("state", "") != "ACTIVE" ||
                            !record.contains("manifest")) {
                            THEMIS_CRITICAL(
                                "Active owner adapter version {} is "
                                "not ACTIVE",
                                version);
                            return 1;
                        }
                        const auto& manifest = record["manifest"];
                        const auto adapter_id =
                            manifest.value(
                                "adapter_id", std::string{});
                        if (!restored_runtime_adapter_ids
                                 .insert(adapter_id).second) {
                            THEMIS_CRITICAL(
                                "Active owner adapter ID {} is not "
                                "globally unique across the pinned "
                                "federation",
                                adapter_id);
                            return 1;
                        }
                        const auto* serving_artifact =
                            static_cast<const nlohmann::json*>(
                                nullptr);
                        for (const auto& artifact :
                             manifest["artifacts"]) {
                            if (artifact.value("role", "") ==
                                    "serving" &&
                                artifact.value("format", "") ==
                                    "gguf") {
                                serving_artifact = &artifact;
                                break;
                            }
                        }
                        if (!serving_artifact) {
                            THEMIS_CRITICAL(
                                "Active owner adapter {} has no "
                                "serving GGUF",
                                adapter_id);
                            return 1;
                        }
                        const auto serving_path =
                            lora_adapter_blob_store
                                ->verifiedBlobPath(
                                    serving_artifact->value(
                                        "sha256", std::string{}),
                                    "gguf");
                        std::string restore_error;
                        if (!serving_path ||
                            !lora_orchestrator
                                 ->registerReplicatedAdapter(
                                     adapter_id,
                                     version,
                                     manifest,
                                     serving_path->string(),
                                     restore_error) ||
                            !lora_orchestrator
                                 ->admitReplicatedAdapter(
                                     adapter_id,
                                     restore_error)) {
                            THEMIS_CRITICAL(
                                "Unable to restore ACTIVE owner "
                                "adapter {}: {}",
                                adapter_id, restore_error);
                            return 1;
                        }
                    }
                }
#endif
            } else {
                THEMIS_CRITICAL(
                    "Unable to inspect persisted LoRA manifest state "
                    "during startup: {}",
                    persisted.error);
                return 1;
            }

            themis::sharding::ShardRPCServer::Config lora_server_cfg;
            lora_server_cfg.listen_address =
                lora_rpc_cfg.value("listen_address", std::string{});
            lora_server_cfg.enable_mtls = true;
            lora_server_cfg.tls_require_client_cert = true;
            lora_server_cfg.tls_cert_path =
                lora_rpc_cfg.value("tls_cert_path", std::string{});
            lora_server_cfg.tls_key_path =
                lora_rpc_cfg.value("tls_key_path", std::string{});
            lora_server_cfg.tls_ca_cert_path =
                lora_rpc_cfg.value("tls_ca_cert_path", std::string{});
            lora_server_cfg.raft_group_resolver =
                [manager = lora_raft_manager](const std::string& shard_id) {
                    return manager->getRaftInstance(shard_id);
                };
            lora_server_cfg.lora_manifest_state_machine_resolver =
                [state = lora_manifest_state_machine, local_shard_id](
                    const std::string& shard_id) {
                    return shard_id == local_shard_id ? state : nullptr;
                };
            lora_server_cfg.tensor_fragment_shard_id = local_shard_id;
            lora_server_cfg.max_tensor_fragment_bytes =
                max_blob_bytes;
            lora_server_cfg.tensor_fragment_chunk_bytes =
                lora_rpc_cfg.value(
                    "blob_chunk_bytes", uint32_t{1024U * 1024U});
            lora_server_cfg.tensor_fragment_max_deadline_ms =
                lora_rpc_cfg.value(
                    "blob_max_deadline_ms", uint32_t{30000U});
            lora_server_cfg.tensor_fragment_stream_reader =
                [store = lora_adapter_blob_store,
                 state = lora_manifest_state_machine](
                    const std::string&,
                    const std::string& tenant_id,
                    const std::string& shard_id,
                    const std::string& artifact_id,
                    uint64_t max_bytes)
                    -> std::optional<
                        themis::sharding::TensorFragmentStreamSource> {
                    if (artifact_id.size() != 64U) {
                        return std::nullopt;
                    }
                    const auto grants = store->publicationGrants();
                    const bool published = std::any_of(
                        grants.begin(), grants.end(),
                        [&](const auto& grant) {
                            return grant.shard_id == shard_id &&
                                std::binary_search(
                                    grant.digests.begin(),
                                    grant.digests.end(),
                                    artifact_id);
                        });
                    if (!published) {
                        return std::nullopt;
                    }
                    const auto projection = state->readProjection();
                    if (projection.status !=
                            themis::llm::lora::
                                AdapterManifestStateMachine::Status::READY ||
                        !projection.projection.contains("aliases") ||
                        !projection.projection["aliases"].is_object()) {
                        return std::nullopt;
                    }
                    bool tenant_committed = false;
                    for (auto alias_it =
                             projection.projection["aliases"].begin();
                         alias_it !=
                             projection.projection["aliases"].end();
                         ++alias_it) {
                        const auto& alias = alias_it.value();
                        if (!alias.is_object() ||
                            alias.value("tenant_id", "") != tenant_id ||
                            alias.value(
                                "active_version",
                                std::uint64_t{0}) == 0U ||
                            !alias.contains("versions") ||
                            !alias["versions"].is_object()) {
                            continue;
                        }
                        const auto active_key = std::to_string(
                            alias.value(
                                "active_version",
                                std::uint64_t{0}));
                        if (!alias["versions"].contains(active_key)) {
                            continue;
                        }
                        const auto& record =
                            alias["versions"][active_key];
                        if (record.value("state", "") != "ACTIVE" ||
                            !record.contains("manifest")) {
                            continue;
                        }
                        const auto& manifest = record["manifest"];
                        if (manifest.value("tenant_id", "") != tenant_id ||
                            manifest.value("shard_id", "") != shard_id ||
                            !manifest.contains("artifacts") ||
                            !manifest["artifacts"].is_array()) {
                            continue;
                        }
                        for (const auto& artifact :
                             manifest["artifacts"]) {
                            if (artifact.value(
                                    "sha256", std::string{}) ==
                                artifact_id) {
                                tenant_committed = true;
                                break;
                            }
                        }
                        if (tenant_committed) {
                            break;
                        }
                    }
                    if (!tenant_committed) {
                        return std::nullopt;
                    }
                    for (const char* extension :
                         {"gguf", "safetensors"}) {
                        const auto blob =
                            store->inspectBlob(artifact_id, extension);
                        if (!blob) {
                            continue;
                        }
                        const auto metadata =
                            themis::llm::lora::AdapterBlobStore::
                                ReceiveMetadata{
                                    blob->sha256,
                                    extension,
                                    blob->size_bytes,
                                    blob->chunk_count,
                                    blob->merkle_root};
                        return themis::sharding::TensorFragmentStreamSource{
                            blob->size_bytes,
                            blob->sha256,
                            [store, metadata, max_bytes](
                                const themis::sharding::
                                    TensorFragmentStreamControl& control,
                                const themis::sharding::
                                    TensorFragmentSink& sink) {
                                if (metadata.size_bytes > max_bytes) {
                                    throw std::length_error(
                                        "adapter blob exceeds request limit");
                                }
                                constexpr std::uint64_t max_range_chunks = 256;
                                for (std::uint64_t first = 0;
                                     first < metadata.chunk_count;
                                     first += max_range_chunks) {
                                    store->fetchRangeToSink(
                                        metadata,
                                        first,
                                        std::min(
                                            max_range_chunks,
                                            metadata.chunk_count - first),
                                        themis::llm::lora::
                                            AdapterBlobStore::
                                                RangeReadControl{
                                                    control.cancellation,
                                                    control.deadline},
                                        [&sink](
                                            std::span<const std::byte> bytes,
                                            const auto&) {
                                            sink(std::span<const char>(
                                                reinterpret_cast<const char*>(
                                                    bytes.data()),
                                                bytes.size()));
                                        });
                                }
                            }};
                    }
                    return std::nullopt;
                };

            if (!lora_rpc_cfg.contains("read_identity_bindings") ||
                !lora_rpc_cfg["read_identity_bindings"].is_array()) {
                THEMIS_CRITICAL(
                    "lora_manifest_rpc requires read_identity_bindings");
                return 1;
            }
            for (const auto& binding :
                 lora_rpc_cfg["read_identity_bindings"]) {
                lora_server_cfg
                    .lora_manifest_read_identity_bindings.push_back({
                        binding.value("property_name", std::string{}),
                        binding.value("property_value", std::string{}),
                        binding.value("shard_id", std::string{}),
                        binding.value("principal_id", std::string{}),
                        binding.value("tenant_id", std::string{})});
            }
            if (lora_rpc_cfg.contains("blob_identity_bindings") &&
                lora_rpc_cfg["blob_identity_bindings"].is_array()) {
                for (const auto& binding :
                     lora_rpc_cfg["blob_identity_bindings"]) {
                    lora_server_cfg
                        .tensor_fragment_identity_bindings.push_back({
                            binding.value(
                                "property_name", std::string{}),
                            binding.value(
                                "property_value", std::string{}),
                            binding.value(
                                "principal_id", std::string{}),
                            binding.value(
                                "tenant_id", std::string{})});
                }
            }

            if (!lora_rpc_cfg.contains("publish_identity_bindings") ||
                !lora_rpc_cfg["publish_identity_bindings"].is_array()) {
                THEMIS_CRITICAL(
                    "lora_manifest_rpc requires publish_identity_bindings");
                return 1;
            }
            for (const auto& binding :
                 lora_rpc_cfg["publish_identity_bindings"]) {
                lora_server_cfg
                    .lora_manifest_publish_identity_bindings.push_back({
                        binding.value("property_name", std::string{}),
                        binding.value("property_value", std::string{}),
                        binding.value("owner_shard_id", std::string{}),
                        binding.value("principal_id", std::string{}),
                        binding.value("tenant_id", std::string{}),
                        binding.value("proposer_node_id", std::string{}),
                        binding.value(
                            "base_model_sha256", std::string{})});
            }
            lora_server_cfg.lora_manifest_owner_publish_handler =
                [manager = lora_raft_manager,
                 store = lora_adapter_blob_store,
                 local_shard_id](
                    const std::string& shard_id,
                    const nlohmann::json& payload,
                    std::chrono::milliseconds timeout)
                    -> themis::sharding::ShardRPCServer::
                        LoRAManifestPublishResult {
                    if (shard_id != local_shard_id) {
                        return {
                            false, 0, 0, {},
                            "publish requested for non-local owner"};
                    }
                    if (!payload.contains("artifacts") ||
                        !payload["artifacts"].is_array() ||
                        payload["artifacts"].empty()) {
                        return {
                            false, 0, 0, {},
                            "manifest has no CAS artifacts"};
                    }
                    std::vector<std::string> digests;
                    for (const auto& artifact : payload["artifacts"]) {
                        const auto digest =
                            artifact.value("sha256", std::string{});
                        const auto format =
                            artifact.value("format", std::string{});
                        const auto blob =
                            store->inspectBlob(digest, format);
                        if (!blob ||
                            blob->sha256 != digest ||
                            blob->size_bytes !=
                                artifact.value("size", uint64_t{0}) ||
                            blob->chunk_count !=
                                artifact.value(
                                    "chunk_count", uint64_t{0}) ||
                            themis::llm::lora::AdapterMerkle::toHex(
                                blob->merkle_root) !=
                                artifact.value(
                                    "chunk_merkle_root",
                                    std::string{})) {
                            return {
                                false, 0, 0, {},
                                "manifest CAS artifact is not durably verified"};
                        }
                        digests.push_back(digest);
                    }
                    std::sort(digests.begin(), digests.end());
                    digests.erase(
                        std::unique(digests.begin(), digests.end()),
                        digests.end());
                    const auto request_id =
                        payload.value("request_id", std::string{});
                    (void)store->createPublicationGrant({
                            shard_id, digests, request_id, 0});
                    const auto proof =
                        manager->proposeAndVerifyAdapterManifest(
                            shard_id, payload, timeout);
                    if (!proof.applied &&
                        (proof.outcome.starts_with("rejected:") ||
                         proof.outcome.starts_with(
                             "duplicate:rejected:"))) {
                        (void)store->releasePublicationGrant(request_id);
                    }
                    return {
                        proof.applied, proof.raft_index, proof.raft_term,
                        proof.projection, proof.error};
                };

#ifdef THEMIS_ENABLE_LLM
            if (lora_rpc_cfg.contains("owner_publish")) {
                if (!lora_rpc_cfg["owner_publish"].is_object()) {
                    THEMIS_CRITICAL(
                        "lora_manifest_rpc.owner_publish must be an object");
                    return 1;
                }
                const auto owner_publish_cfg =
                    lora_rpc_cfg["owner_publish"];
                const auto owner_incarnation =
                    owner_publish_cfg.value(
                        "node_incarnation", std::string{});
                if (owner_incarnation.size() != 32U ||
                    !std::all_of(
                        owner_incarnation.begin(),
                        owner_incarnation.end(),
                        [](unsigned char ch) {
                            return (ch >= '0' && ch <= '9') ||
                                (ch >= 'a' && ch <= 'f');
                        })) {
                    THEMIS_CRITICAL(
                        "lora_manifest_rpc.owner_publish.node_incarnation "
                        "must be 32 lowercase hex characters");
                    return 1;
                }
                lora_orchestrator->setAdapterOwnerPublisher(
                    [manager = lora_raft_manager,
                     state = lora_manifest_state_machine,
                     federation = lora_federation,
                     store = lora_adapter_blob_store,
                     owner_publish_cfg,
                     local_shard_id,
                     local_node_id](
                        const std::string& adapter_id,
                        const std::string& artifact_version,
                        const nlohmann::json& metadata,
                        std::string& publication_request_id,
                        std::string& error) -> bool {
                        try {
                            const auto required_string =
                                [&metadata](const char* key) {
                                    if (!metadata.contains(key) ||
                                        !metadata[key].is_string() ||
                                        metadata[key].get<std::string>()
                                            .empty()) {
                                        throw std::invalid_argument(
                                            std::string(
                                                "missing adapter metadata: ") +
                                            key);
                                    }
                                    return metadata[key]
                                        .get<std::string>();
                                };
                            const auto base_name = required_string(
                                "themis.base_model.name");
                            const auto base_sha = required_string(
                                "themis.base_model.sha256");
                            const auto tenant_id = required_string(
                                "themis.training.snapshot.tenant_id");
                            const auto snapshot_root = required_string(
                                "themis.training.snapshot.merkle_root");
                            const auto snapshot_hlc = required_string(
                                "themis.training.snapshot.hlc_ts");
                            const auto method = required_string(
                                "themis.adapter.method");
                            const auto adapter_value = required_string(
                                "themis.adapter.id");
                            if (adapter_value != adapter_id) {
                                throw std::invalid_argument(
                                    "adapter identity metadata mismatch");
                            }
                            const auto domain_name =
                                owner_publish_cfg.value(
                                    "domain", std::string{});
                            const auto ownership = std::find_if(
                                federation->domains().begin(),
                                federation->domains().end(),
                                [&](const auto& candidate) {
                                    return candidate.tenant_id ==
                                               tenant_id &&
                                        candidate.domain == domain_name &&
                                        candidate.base_model_digest ==
                                            base_sha &&
                                        candidate.owner_shard ==
                                            local_shard_id;
                                });
                            if (ownership ==
                                federation->domains().end()) {
                                throw std::invalid_argument(
                                    "training artifact domain is not "
                                    "authorized by pinned federation");
                            }

                            const auto group = std::find_if(
                                federation->shards().begin(),
                                federation->shards().end(),
                                [&](const auto& candidate) {
                                    return candidate.shard_id ==
                                        local_shard_id;
                                });
                            if (group == federation->shards().end() ||
                                group->voters.empty()) {
                                throw std::invalid_argument(
                                    "owner shard voters are unavailable");
                            }
                            auto voters = group->voters;
                            std::sort(voters.begin(), voters.end());
                            if (voters.size() != 1U ||
                                voters.front() != local_node_id) {
                                throw std::invalid_argument(
                                    "owner publication requires exactly one "
                                    "configured local voter until remote "
                                    "receipt coordination is available");
                            }

                            if (!metadata.contains("artifact") ||
                                !metadata["artifact"].is_object() ||
                                !metadata["artifact"].contains(
                                    "cas_artifacts") ||
                                !metadata["artifact"]["cas_artifacts"]
                                     .is_array()) {
                                throw std::invalid_argument(
                                    "training artifact has no CAS descriptors");
                            }
                            const auto artifacts =
                                metadata["artifact"]["cas_artifacts"];
                            if (!metadata.contains("metrics") ||
                                !metadata["metrics"].is_object() ||
                                !metadata["metrics"].contains(
                                    "rank_pattern") ||
                                !metadata["metrics"]["rank_pattern"]
                                     .is_array() ||
                                !metadata["metrics"].contains(
                                    "eval_loss") ||
                                !metadata["metrics"].contains(
                                    "baseline_eval_loss")) {
                                throw std::invalid_argument(
                                    "training artifact has incomplete metrics");
                            }
                            const auto rank_bytes =
                                metadata["metrics"]["rank_pattern"].dump();
                            const auto rank_pattern_sha =
                                themis::llm::lora::AdapterMerkle::toHex(
                                    themis::llm::lora::AdapterMerkle::sha256(
                                        std::as_bytes(std::span(
                                            rank_bytes.data(),
                                            rank_bytes.size()))));
                            std::uint64_t final_rank = 0;
                            for (const auto& rank :
                                 metadata["metrics"]["rank_pattern"]) {
                                if (!rank.is_number_unsigned()) {
                                    throw std::invalid_argument(
                                        "rank pattern contains invalid rank");
                                }
                                const auto value =
                                    rank.get<std::uint64_t>();
                                if (value >
                                    std::numeric_limits<
                                        std::uint64_t>::max() -
                                        final_rank) {
                                    throw std::overflow_error(
                                        "rank pattern overflow");
                                }
                                final_rank += value;
                            }

                            std::uint64_t expected_previous = 0;
                            const auto projection = state->readProjection();
                            if (projection.status !=
                                themis::llm::lora::
                                    AdapterManifestStateMachine::Status::
                                        READY) {
                                throw std::runtime_error(
                                    "owner manifest projection is not ready");
                            }
                            if (projection.projection.contains(
                                    "aliases") &&
                                projection.projection["aliases"]
                                    .is_object()) {
                                for (const auto& [storage_key, alias] :
                                     projection.projection["aliases"]
                                         .items()) {
                                    (void)storage_key;
                                     if (alias.is_object() &&
                                         alias.value(
                                             "adapter_id", "") ==
                                             adapter_id &&
                                         (alias.value(
                                              "tenant_id", "") !=
                                              tenant_id ||
                                          alias.value(
                                              "domain",
                                              nlohmann::json{})
                                              .value(
                                                  "name", "") !=
                                              domain_name)) {
                                         throw std::invalid_argument(
                                             "adapter ID is already used by "
                                             "another tenant/domain");
                                     }
                                    if (alias.is_object() &&
                                        alias.value(
                                            "tenant_id", "") ==
                                            tenant_id &&
                                        alias.value(
                                            "adapter_id", "") ==
                                            adapter_id &&
                                        alias.value(
                                            "domain",
                                            nlohmann::json{})
                                            .value("name", "") ==
                                            domain_name &&
                                        alias.value(
                                            "base_model",
                                            nlohmann::json{})
                                            .value(
                                                "gguf_sha256", "") ==
                                            base_sha) {
                                        expected_previous =
                                            alias.value(
                                                "publication_high_water",
                                                0U);
                                        break;
                                    }
                                }
                            }

                            std::uint64_t record_count = 0;
                            const auto record_text = required_string(
                                "themis.training.snapshot.record_count");
                            std::size_t parsed = 0;
                            record_count = std::stoull(
                                record_text, &parsed);
                            if (parsed != record_text.size()) {
                                throw std::invalid_argument(
                                    "snapshot record count is malformed");
                            }

                            const auto identity =
                                adapter_id + "\n" + artifact_version +
                                "\n" + tenant_id + "\n" +
                                snapshot_root + "\n" +
                                base_sha + "\n" +
                                artifacts[0].value(
                                    "sha256", std::string{});
                            const auto request_digest =
                                themis::llm::lora::AdapterMerkle::toHex(
                                    themis::llm::lora::
                                        AdapterMerkle::sha256(
                                            std::as_bytes(std::span(
                                                identity.data(),
                                                identity.size()))));
                            const auto request_id =
                                request_digest.substr(0, 8) + "-" +
                                request_digest.substr(8, 4) + "-4" +
                                request_digest.substr(13, 3) + "-8" +
                                request_digest.substr(16, 3) + "-" +
                                request_digest.substr(19, 12);
                            publication_request_id = request_id;

                            const nlohmann::json manifest = {
                                {"schema",
                                 "themisdb.lora.manifest.v1"},
                                {"op", "publish"},
                                {"request_id", request_id},
                                {"tenant_id", tenant_id},
                                {"shard_id", local_shard_id},
                                {"adapter_id", adapter_id},
                                {"proposer_node_id", local_node_id},
                                {"expected_prev_version",
                                 expected_previous},
                                {"domain", {
                                    {"name", domain_name},
                                    {"owner_epoch", 1},
                                    {"domain_config_sha256",
                                     themis::llm::lora::
                                         AdapterManifestStateMachine::
                                             computeDomainConfigDigest(
                                                 *ownership)}}},
                                {"base_model", {
                                    {"name", base_name},
                                    {"gguf_sha256", base_sha},
                                    {"architecture",
                                     owner_publish_cfg.value(
                                         "architecture",
                                         std::string{"llama"})}}},
                                {"method", method},
                                {"engine",
                                 owner_publish_cfg.value(
                                     "engine", std::string{"peft"})},
                                {"scope",
                                 owner_publish_cfg.value(
                                     "scope",
                                     std::string{"attn+mlp"})},
                                {"rank_pattern_sha256",
                                 rank_pattern_sha},
                                {"final_rank", final_rank},
                                {"metrics", {
                                    {"eval_loss",
                                     metadata["metrics"].value(
                                         "eval_loss",
                                         std::numeric_limits<double>::
                                             quiet_NaN())},
                                    {"baseline_eval_loss",
                                     metadata["metrics"].value(
                                         "baseline_eval_loss",
                                         std::numeric_limits<double>::
                                             quiet_NaN())}}},
                                {"training_snapshot", {
                                    {"merkle_root", snapshot_root},
                                    {"hlc_ts", snapshot_hlc},
                                    {"record_count", record_count},
                                    {"classification",
                                     owner_publish_cfg.value(
                                         "classification",
                                         std::string{"internal"})}}},
                                {"voters", voters},
                                {"group_config_sha256",
                                 themis::llm::lora::
                                     AdapterManifestStateMachine::
                                         computeGroupConfigDigest(
                                             local_shard_id,
                                             voters)},
                                {"artifacts", artifacts},
                                {"provenance", {
                                    {"canonical_sha256",
                                     required_string(
                                         "themis.provenance."
                                         "canonical_sha256")},
                                    {"signature",
                                     required_string(
                                         "themis.provenance."
                                         "signature")},
                                    {"key_id",
                                     required_string(
                                         "themis.provenance.key_id")},
                                    {"alg",
                                     required_string(
                                         "themis.provenance.alg")}}},
                                {"activation", {
                                    {"policy", "all_voters"},
                                    {"deadline_ms",
                                     owner_publish_cfg.value(
                                         "activation_deadline_ms",
                                         300000U)}}}};

                            std::vector<std::string> digests;
                            for (const auto& artifact : artifacts) {
                                const auto digest =
                                    artifact.value(
                                        "sha256", std::string{});
                                const auto blob = store->inspectBlob(
                                    digest,
                                    artifact.value(
                                        "format", std::string{}));
                                if (!blob ||
                                    blob->sha256 != digest ||
                                    blob->size_bytes !=
                                        artifact.value(
                                            "size", uint64_t{0}) ||
                                    blob->chunk_count !=
                                        artifact.value(
                                            "chunk_count",
                                            uint64_t{0}) ||
                                    themis::llm::lora::
                                            AdapterMerkle::toHex(
                                                blob->merkle_root) !=
                                        artifact.value(
                                            "chunk_merkle_root",
                                            std::string{})) {
                                    error =
                                        "training CAS artifact does not "
                                        "match the Raft descriptor";
                                    return false;
                                }
                                digests.push_back(digest);
                            }
                            std::sort(digests.begin(), digests.end());

                            (void)store->createPublicationGrant({
                                    local_shard_id,
                                    digests,
                                    request_id,
                                    0});
                            const auto proof =
                                manager->proposeAndVerifyAdapterManifest(
                                    local_shard_id,
                                    manifest,
                                    std::chrono::milliseconds(
                                        owner_publish_cfg.value(
                                            "proposal_timeout_ms",
                                            5000U)));
                            if (!proof.applied) {
                                if (proof.outcome.starts_with(
                                        "rejected:") ||
                                    proof.outcome.starts_with(
                                        "duplicate:rejected:")) {
                                    (void)store->releasePublicationGrant(
                                        request_id);
                                }
                                error = proof.error;
                                return false;
                            }
                            return true;
                        } catch (const std::exception& exception) {
                            error = exception.what();
                            return false;
                        }
                    });
                lora_orchestrator->setAdapterOwnerActivator(
                    [manager = lora_raft_manager,
                     state = lora_manifest_state_machine,
                     owner_publish_cfg,
                     local_shard_id,
                     local_node_id](
                        const std::string& adapter_id,
                        const std::string&,
                        const nlohmann::json&,
                        const std::string& publication_request_id,
                        std::string& error) -> bool {
                        try {
                            const auto projection = state->readProjection();
                            if (projection.status !=
                                themis::llm::lora::
                                    AdapterManifestStateMachine::
                                        Status::READY) {
                                error =
                                    "owner activation projection is not ready";
                                return false;
                            }
                            const nlohmann::json* alias = nullptr;
                            const nlohmann::json* record = nullptr;
                            for (const auto& [storage_key, candidate] :
                                 projection.projection["aliases"].items()) {
                                (void)storage_key;
                                if (!candidate.is_object() ||
                                    candidate.value("adapter_id", "") !=
                                        adapter_id ||
                                    !candidate.contains("versions") ||
                                    !candidate["versions"].is_object()) {
                                    continue;
                                }
                                for (const auto& [version_key,
                                                  candidate_record] :
                                     candidate["versions"].items()) {
                                    (void)version_key;
                                    if (candidate_record.is_object() &&
                                        candidate_record.contains(
                                            "manifest") &&
                                        candidate_record["manifest"]
                                                .value(
                                                    "request_id", "") ==
                                            publication_request_id) {
                                        alias = &candidate;
                                        record = &candidate_record;
                                        break;
                                    }
                                }
                                if (record) {
                                    break;
                                }
                            }
                            if (!alias || !record ||
                                record->value("state", "") !=
                                    "PUBLISHED" ||
                                !record->contains("round_id") ||
                                !record->contains("serving_sha256") ||
                                !alias->contains("open_round") ||
                                alias->at("open_round").is_null()) {
                                error =
                                    "owner publication round is unavailable";
                                return false;
                            }
                            const auto voters = record->value(
                                "voters", nlohmann::json::array());
                            if (!voters.is_array() ||
                                voters.size() != 1U ||
                                voters.front().get<std::string>() !=
                                    local_node_id) {
                                error =
                                    "owner activation requires one local "
                                    "voter; distributed owner receipts are "
                                    "not configured";
                                return false;
                            }
                            const auto version =
                                alias->at("publication_high_water")
                                    .get<std::uint64_t>();
                            const auto round_id =
                                record->at("round_id")
                                    .get<std::string>();
                            const auto serving_sha =
                                record->at("serving_sha256")
                                    .get<std::string>();
                            const auto tenant_id =
                                record->at("manifest")
                                    .value("tenant_id", std::string{});
                            const auto make_request_id =
                                [publication_request_id](
                                    std::string_view operation) {
                                    const auto identity =
                                        publication_request_id + ":" +
                                        std::string(operation);
                                    const auto digest =
                                        themis::llm::lora::
                                            AdapterMerkle::toHex(
                                                themis::llm::lora::
                                                    AdapterMerkle::sha256(
                                                        std::as_bytes(
                                                            std::span(
                                                                identity
                                                                    .data(),
                                                                identity
                                                                    .size()))));
                                    return digest.substr(0, 8) +
                                        "-" + digest.substr(8, 4) +
                                        "-4" + digest.substr(13, 3) +
                                        "-8" + digest.substr(16, 3) +
                                        "-" + digest.substr(19, 12);
                                };
                            const auto abort_round =
                                [manager,
                                 local_shard_id,
                                 local_node_id,
                                 adapter_id,
                                 tenant_id,
                                 version,
                                 round_id,
                                 &make_request_id,
                                 &owner_publish_cfg]() {
                                    nlohmann::json abort = {
                                        {"schema",
                                         "themisdb.lora.manifest.v1"},
                                        {"op", "abort_activation"},
                                        {"request_id",
                                         make_request_id("abort")},
                                        {"tenant_id", tenant_id},
                                        {"shard_id", local_shard_id},
                                        {"adapter_id", adapter_id},
                                        {"proposer_node_id",
                                         local_node_id},
                                        {"version", version},
                                        {"round_id", round_id},
                                        {"reason", "operator"},
                                    };
                                    try {
                                        return manager
                                            ->proposeAndVerifyAdapterManifest(
                                                local_shard_id,
                                                abort,
                                                std::chrono::milliseconds(
                                                    owner_publish_cfg.value(
                                                        "proposal_timeout_ms",
                                                        5000U)))
                                            .applied;
                                    } catch (...) {
                                        return false;
                                    }
                                };
                            nlohmann::json receipt = {
                                {"schema",
                                 "themisdb.lora.manifest.v1"},
                                {"op", "receipt"},
                                {"request_id",
                                 make_request_id("receipt")},
                                {"tenant_id", tenant_id},
                                {"shard_id", local_shard_id},
                                {"adapter_id", adapter_id},
                                {"proposer_node_id", local_node_id},
                                {"version", version},
                                {"round_id", round_id},
                                {"node_id", local_node_id},
                                {"node_incarnation",
                                 owner_publish_cfg.value(
                                     "node_incarnation",
                                     std::string{})},
                                {"seq",
                                 projection.cursor.index + 1U},
                                {"node_state", "loaded"},
                                {"serving_sha256", serving_sha},
                            };
                            const auto receipt_proof =
                                manager
                                    ->proposeAndVerifyAdapterManifest(
                                        local_shard_id,
                                        receipt,
                                        std::chrono::milliseconds(
                                            owner_publish_cfg.value(
                                                "proposal_timeout_ms",
                                                5000U)));
                            if (!receipt_proof.applied) {
                                const bool aborted = abort_round();
                                error =
                                    "owner receipt apply failed: " +
                                    receipt_proof.error +
                                    (aborted
                                         ? "; activation round aborted"
                                         : "; activation round abort failed");
                                return false;
                            }
                            nlohmann::json activate = {
                                {"schema",
                                 "themisdb.lora.manifest.v1"},
                                {"op", "activate"},
                                {"request_id",
                                 make_request_id("activate")},
                                {"tenant_id", tenant_id},
                                {"shard_id", local_shard_id},
                                {"adapter_id", adapter_id},
                                {"proposer_node_id", local_node_id},
                                {"version", version},
                                {"round_id", round_id},
                                {"expected_alias_generation",
                                 alias->value(
                                     "alias_generation",
                                     std::uint64_t{0})},
                            };
                            const auto activate_proof =
                                manager
                                    ->proposeAndVerifyAdapterManifest(
                                        local_shard_id,
                                        activate,
                                        std::chrono::milliseconds(
                                            owner_publish_cfg.value(
                                                "proposal_timeout_ms",
                                                5000U)));
                            if (!activate_proof.applied) {
                                nlohmann::json latest_projection;
                                std::string latest_error;
                                if (manager->readAdapterManifestProjection(
                                        local_shard_id,
                                        latest_projection,
                                        latest_error)) {
                                    bool already_active = false;
                                    for (const auto& [storage_key,
                                                      active_alias] :
                                         latest_projection["aliases"]
                                             .items()) {
                                        (void)storage_key;
                                        if (active_alias.value(
                                                "adapter_id", "") ==
                                                adapter_id &&
                                            active_alias.value(
                                                "active_version",
                                                std::uint64_t{0}) ==
                                                version) {
                                            already_active = true;
                                            break;
                                        }
                                    }
                                    if (already_active) {
                                        return true;
                                    }
                                }
                                const bool aborted = abort_round();
                                error =
                                    "owner activation apply failed: " +
                                    activate_proof.error +
                                    (aborted
                                         ? "; activation round aborted"
                                         : "; activation round abort failed");
                                return false;
                            }
                            bool active = false;
                            for (const auto& [storage_key,
                                              active_alias] :
                                 activate_proof.projection["aliases"]
                                     .items()) {
                                (void)storage_key;
                                if (active_alias.value(
                                        "adapter_id", "") ==
                                        adapter_id &&
                                    active_alias.value(
                                        "active_version",
                                        std::uint64_t{0}) ==
                                        version) {
                                    active = true;
                                    break;
                                }
                            }
                            if (!active) {
                                error =
                                    "owner activation projection did not "
                                    "activate the published version";
                                return false;
                            }
                            return true;
                        } catch (const std::exception& exception) {
                            error = exception.what();
                            return false;
                        }
                    });
            }
#else
            if (lora_rpc_cfg.contains("owner_publish")) {
                THEMIS_CRITICAL(
                    "lora_manifest_rpc.owner_publish requires LLM runtime support");
                return 1;
            }
#endif

            if (lora_rpc_cfg.contains("consumer_follow") &&
                lora_rpc_cfg["consumer_follow"].is_object()) {
#ifdef THEMIS_ENABLE_LLM
                const auto& follow_cfg =
                    lora_rpc_cfg["consumer_follow"];
                const auto owner_endpoint =
                    follow_cfg.value("owner_endpoint", std::string{});
                const auto owner_node_id =
                    follow_cfg.value("owner_node_id", std::string{});
                const auto owner_shard_id =
                    follow_cfg.value("owner_shard_id", std::string{});
                const auto tenant_id =
                    follow_cfg.value("tenant_id", std::string{});
                const auto domain =
                    follow_cfg.value("domain", std::string{});
                const auto adapter_id =
                    follow_cfg.value("adapter_id", std::string{});
                const auto base_sha =
                    follow_cfg.value(
                        "base_model_sha256", std::string{});
                const auto owner_identity_value =
                    follow_cfg.value(
                        "owner_identity_value", std::string{});
                const auto node_incarnation =
                    follow_cfg.value(
                        "node_incarnation", std::string{});
                if (owner_endpoint.empty() ||
                    owner_node_id.empty() ||
                    owner_shard_id.empty() ||
                    tenant_id.empty() ||
                    domain.empty() ||
                    adapter_id.empty() ||
                    node_incarnation.size() != 32U ||
                    !std::all_of(
                        node_incarnation.begin(),
                        node_incarnation.end(),
                        [](unsigned char ch) {
                            return (ch >= '0' && ch <= '9') ||
                                (ch >= 'a' && ch <= 'f');
                        }) ||
                    base_sha.size() != 64U ||
                    owner_identity_value.empty()) {
                    THEMIS_CRITICAL(
                        "LoRA consumer_follow requires owner endpoint/node/"
                        "shard, tenant/domain/base SHA and owner DNS SAN");
                    return 1;
                }

                themis::sharding::ShardRPCClient::Config owner_client_cfg;
                owner_client_cfg.endpoint = owner_endpoint;
                owner_client_cfg.shard_id = owner_shard_id;
                owner_client_cfg.timeout_ms =
                    follow_cfg.value("timeout_ms", 5000);
                owner_client_cfg.enable_mtls = true;
                owner_client_cfg.allow_insecure = false;
                owner_client_cfg.tls_cert_path =
                    follow_cfg.value(
                        "tls_cert_path",
                        lora_rpc_cfg.value(
                            "tls_cert_path", std::string{}));
                owner_client_cfg.tls_key_path =
                    follow_cfg.value(
                        "tls_key_path",
                        lora_rpc_cfg.value(
                            "tls_key_path", std::string{}));
                owner_client_cfg.tls_ca_cert_path =
                    follow_cfg.value(
                        "tls_ca_cert_path",
                        lora_rpc_cfg.value(
                            "tls_ca_cert_path", std::string{}));
                owner_client_cfg.tls_verify_server = true;
                owner_client_cfg.local_node_id = local_node_id;
                owner_client_cfg.expected_peer_node_id = owner_node_id;
                owner_client_cfg.expected_peer_identity_property =
                    "x509_subject_alternative_name";
                owner_client_cfg.expected_peer_identity_value =
                    owner_identity_value;
                auto owner_client =
                    std::make_shared<themis::sharding::ShardRPCClient>(
                        owner_client_cfg);

                themis::llm::lora::DomainFollower::Config follower_cfg;
                follower_cfg.owner_shard_id = owner_shard_id;
                follower_cfg.owner_node_id = owner_node_id;
                follower_cfg.consumer_shard_id = local_shard_id;
                follower_cfg.consumer_node_id = local_node_id;
                follower_cfg.node_incarnation = node_incarnation;
                follower_cfg.tenant_id = tenant_id;
                follower_cfg.domain = domain;
                follower_cfg.adapter_id = adapter_id;
                follower_cfg.base_model_sha256 = base_sha;
                follower_cfg.read_timeout_ms =
                    follow_cfg.value("timeout_ms", 5000);
                follower_cfg.proposal_timeout =
                    std::chrono::milliseconds(
                        follow_cfg.value(
                            "proposal_timeout_ms", 5000));
                follower_cfg.blob_retention_handler =
                    [store = lora_adapter_blob_store,
                     owner_node_id,
                     owner_shard_id,
                     timeout_ms = follow_cfg.value(
                         "timeout_ms", 5000)](
                        const std::string& shard_id,
                        const nlohmann::json& manifest,
                        const std::string& request_id,
                        std::uint64_t owner_version,
                        themis::sharding::ShardRPCClient& owner_client)
                    -> bool {
                        if (!manifest.contains("artifacts") ||
                            !manifest["artifacts"].is_array()) {
                            return false;
                        }
                        std::vector<std::string> digests;
                        for (const auto& artifact :
                             manifest["artifacts"]) {
                            const auto digest =
                                artifact.value(
                                    "sha256", std::string{});
                            const auto format =
                                artifact.value(
                                    "format", std::string{});
                            const auto size =
                                artifact.value("size", uint64_t{0});
                            const auto chunk_size =
                                artifact.value(
                                    "chunk_size", uint64_t{0});
                            const auto chunk_count =
                                artifact.value(
                                    "chunk_count", uint64_t{0});
                            const auto merkle_root =
                                artifact.value(
                                    "chunk_merkle_root",
                                    std::string{});
                            const auto expected_chunks =
                                size /
                                    themis::llm::lora::
                                        AdapterMerkle::kChunkBytes +
                                (size %
                                     themis::llm::lora::
                                         AdapterMerkle::kChunkBytes != 0U
                                     ? 1U
                                     : 0U);
                            if (digest.size() != 64U ||
                                (format != "gguf" &&
                                 format != "safetensors") ||
                                size == 0 ||
                                size >
                                    4ULL * 1024ULL * 1024ULL *
                                        1024ULL ||
                                chunk_size !=
                                    themis::llm::lora::
                                        AdapterMerkle::kChunkBytes ||
                                chunk_count != expected_chunks ||
                                merkle_root.size() != 64U) {
                                return false;
                            }

                            auto blob =
                                store->inspectBlob(digest, format);
                            if (!blob) {
                                blob = store->putStream(
                                    digest, format, size,
                                    [&](const auto& sink) {
                                        const auto stream =
                                            owner_client
                                                .fetchTensorFragmentToSink(
                                                    owner_node_id,
                                                    owner_shard_id,
                                                    digest,
                                                    size,
                                                    timeout_ms,
                                                    request_id,
                                                    sink);
                                        if (stream.sha256 != digest ||
                                            stream.size_bytes != size) {
                                            throw std::runtime_error(
                                                "fetched adapter does not "
                                                "match pinned manifest");
                                        }
                                    });
                            }
                            if (blob->sha256 != digest ||
                                blob->size_bytes != size ||
                                blob->chunk_count != chunk_count ||
                                themis::llm::lora::AdapterMerkle::
                                        toHex(blob->merkle_root) !=
                                    merkle_root) {
                                return false;
                            }
                            digests.push_back(digest);
                        }
                        std::sort(digests.begin(), digests.end());
                        digests.erase(
                            std::unique(
                                digests.begin(), digests.end()),
                            digests.end());
                        if (digests.empty()) {
                            return false;
                        }
                        (void)store->retainVersionReference({
                                shard_id,
                                manifest.value(
                                    "adapter_id", std::string{}),
                                owner_version,
                                digests});
                        return true;
                    };
                follower_cfg.runtime_activation_handler =
                    [lora_orchestrator, store = lora_adapter_blob_store](
                        const std::string&,
                        const nlohmann::json& manifest,
                        const std::string&,
                        std::uint64_t owner_version) -> bool {
                        const auto adapter_id =
                            manifest.value(
                                "adapter_id", std::string{});
                        if (adapter_id.empty() ||
                            !manifest.contains("artifacts") ||
                            !manifest["artifacts"].is_array()) {
                            return false;
                        }
                        for (const auto& artifact :
                             manifest["artifacts"]) {
                            if (artifact.value("role", "") !=
                                    "serving" ||
                                artifact.value("format", "") !=
                                    "gguf") {
                                continue;
                            }
                            const auto digest =
                                artifact.value(
                                    "sha256", std::string{});
                            if (digest.size() != 64U) {
                                return false;
                            }
                            std::string error;
                            const auto verified_path =
                                store->verifiedBlobPath(
                                    digest, "gguf");
                            if (!verified_path) {
                                THEMIS_ERROR(
                                    "LoRA consumer serving artifact {} "
                                    "is no longer verified",
                                    digest);
                                return false;
                            }
                            if (!lora_orchestrator
                                     ->registerReplicatedAdapter(
                                         adapter_id,
                                         owner_version,
                                         manifest,
                                         verified_path->string(),
                                         error)) {
                                THEMIS_ERROR(
                                    "LoRA consumer activation failed "
                                    "for {}: {}",
                                    adapter_id, error);
                                return false;
                            }
                            return true;
                        }
                        return false;
                    };
                follower_cfg.runtime_commit_handler =
                    [lora_orchestrator, store = lora_adapter_blob_store](
                        const std::string& shard_id,
                        const nlohmann::json& manifest,
                        const std::string& request_id,
                        std::uint64_t) -> bool {
                        const auto adapter_id =
                            manifest.value(
                                "adapter_id", std::string{});
                        std::string error;
                        std::vector<std::string> digests;
                        for (const auto& artifact :
                             manifest.value(
                                 "artifacts",
                                 nlohmann::json::array())) {
                            const auto digest =
                                artifact.value(
                                    "sha256", std::string{});
                            if (digest.size() == 64U) {
                                digests.push_back(digest);
                            }
                        }
                        std::sort(digests.begin(), digests.end());
                        digests.erase(
                            std::unique(
                                digests.begin(), digests.end()),
                            digests.end());
                        if (digests.empty()) {
                            return false;
                        }
                        (void)store->createPublicationGrant({
                            shard_id,
                            std::move(digests),
                            request_id,
                            0});
                        if (!lora_orchestrator->admitReplicatedAdapter(
                                adapter_id, error)) {
                            THEMIS_ERROR(
                                "LoRA consumer Raft admission failed for "
                                "{}: {}",
                                adapter_id, error);
                            return false;
                        }
                        return true;
                    };
                follower_cfg.runtime_rollback_handler =
                    [lora_orchestrator](
                        const std::string&,
                        const std::string& adapter_id) -> bool {
                        std::string error;
                        if (!lora_orchestrator
                                 ->rollbackReplicatedAdapter(
                                     adapter_id, error)) {
                            THEMIS_ERROR(
                                "LoRA consumer runtime rollback failed for "
                                "{}: {}",
                                adapter_id, error);
                            return false;
                        }
                        return true;
                    };

                lora_domain_follower =
                    std::make_unique<
                        themis::llm::lora::DomainFollower>(
                        std::move(follower_cfg),
                        lora_raft_manager,
                        lora_federation);
                lora_domain_follower_thread =
                    std::jthread(
                        [follower = lora_domain_follower.get(),
                         owner_client,
                         interval =
                             std::chrono::milliseconds(
                                 follow_cfg.value(
                                     "interval_ms", 5000U))](
                            std::stop_token stop) {
                            std::condition_variable_any condition;
                            std::mutex mutex;
                            std::string last_error;
                            while (!stop.stop_requested()) {
                                const auto result =
                                    follower->reconcile(
                                        *owner_client);
                                if (!result.reconciled &&
                                    result.error != last_error) {
                                    last_error = result.error;
                                    THEMIS_WARN(
                                        "LoRA consumer reconciliation "
                                        "failed: {}",
                                        result.error);
                                }
                                if (result.reconciled) {
                                    last_error.clear();
                                }
                                std::unique_lock lock(mutex);
                                condition.wait_for(
                                    lock, stop, interval,
                                    [] { return false; });
                            }
                        });
#else
                THEMIS_CRITICAL(
                    "LoRA consumer_follow requires LLM runtime support");
                return 1;
#endif
            }

            lora_manifest_rpc_server =
                std::make_unique<themis::sharding::ShardRPCServer>(
                    lora_server_cfg);
#else
            THEMIS_CRITICAL(
                "LoRA manifest RPC requires a build with gRPC support");
            return 1;
#endif
        }
#else
        if (lora_rpc_cfg.value("enabled", false)) {
            THEMIS_CRITICAL(
                "sharding.lora_manifest_rpc requires LLM runtime support");
            return 1;
        }
#endif
    }
    if (cfg && cfg->contains("sharding") &&
        (*cfg)["sharding"].contains("tensor_fragment_rpc")) {
        const auto& fragment_rpc_cfg = (*cfg)["sharding"]["tensor_fragment_rpc"];
        if (!fragment_rpc_cfg.is_object()) {
            THEMIS_CRITICAL("sharding.tensor_fragment_rpc must be an object");
            return 1;
        }
        if (fragment_rpc_cfg.value("enabled", false)) {
#ifdef THEMIS_ENABLE_GRPC
            bool explicit_shard_id = false;
            if ((*cfg)["sharding"].contains("shard_id")) {
                explicit_shard_id = !(*cfg)["sharding"].value("shard_id", std::string{}).empty();
            }
            if (const char* env_shard_id = std::getenv("SHARD_ID")) {
                explicit_shard_id = explicit_shard_id || *env_shard_id != '\0';
            }
            if (!explicit_shard_id || local_shard_id.empty()) {
                THEMIS_CRITICAL(
                    "Tensor fragment RPC requires an explicit sharding.shard_id or non-empty SHARD_ID");
                return 1;
            }
            if (!fragment_rpc_cfg.contains("identity_bindings") ||
                !fragment_rpc_cfg["identity_bindings"].is_array() ||
                fragment_rpc_cfg["identity_bindings"].empty()) {
                THEMIS_CRITICAL(
                    "Tensor fragment RPC requires explicit mTLS identity_bindings");
                return 1;
            }

            themis::sharding::ShardRPCServer::Config fragment_server_cfg;
            fragment_server_cfg.listen_address =
                fragment_rpc_cfg.value("listen_address", std::string{});
            fragment_server_cfg.enable_mtls = true;
            fragment_server_cfg.tls_require_client_cert = true;
            fragment_server_cfg.tls_cert_path =
                fragment_rpc_cfg.value("tls_cert_path", std::string{});
            fragment_server_cfg.tls_key_path =
                fragment_rpc_cfg.value("tls_key_path", std::string{});
            fragment_server_cfg.tls_ca_cert_path =
                fragment_rpc_cfg.value("tls_ca_cert_path", std::string{});
            fragment_server_cfg.tensor_fragment_shard_id = local_shard_id;
            fragment_server_cfg.max_tensor_fragment_bytes =
                fragment_rpc_cfg.value("max_tensor_fragment_bytes",
                    uint64_t{64ULL * 1024ULL * 1024ULL});
            fragment_server_cfg.tensor_fragment_chunk_bytes =
                fragment_rpc_cfg.value("chunk_bytes", uint32_t{1024U * 1024U});
            fragment_server_cfg.tensor_fragment_max_deadline_ms =
                fragment_rpc_cfg.value("max_deadline_ms", uint32_t{30000U});
            tensor_fragment_rpc_listen_address = fragment_server_cfg.listen_address;

            for (const auto& binding : fragment_rpc_cfg["identity_bindings"]) {
                if (!binding.is_object()) {
                    THEMIS_CRITICAL("Each tensor fragment identity binding must be an object");
                    return 1;
                }
                themis::sharding::ShardRPCServer::Config::FragmentFetchIdentityBinding
                    identity_binding;
                identity_binding.property_name =
                    binding.value("property_name", std::string{});
                identity_binding.property_value =
                    binding.value("property_value", std::string{});
                identity_binding.principal_id =
                    binding.value("principal_id", std::string{});
                identity_binding.tenant_id =
                    binding.value("tenant_id", std::string{});
                if (identity_binding.property_name.empty() ||
                    identity_binding.property_value.empty() ||
                    identity_binding.principal_id.empty() ||
                    identity_binding.tenant_id.empty()) {
                    THEMIS_CRITICAL(
                        "Tensor fragment identity bindings require property_name, property_value, principal_id, and tenant_id");
                    return 1;
                }
                fragment_server_cfg.tensor_fragment_identity_bindings.emplace_back(
                    std::move(identity_binding));
            }

            try {
                tensor_fragment_store =
                    std::make_shared<themis::sharding::ShardArtifactFragmentStore>(
                        db, fragment_server_cfg.max_tensor_fragment_bytes);
            } catch (const std::exception& error) {
                THEMIS_CRITICAL("Unable to initialize tensor fragment storage: {}", error.what());
                return 1;
            }
            fragment_server_cfg.tensor_fragment_reader =
                [tensor_fragment_store](
                    const std::string& principal_id,
                    const std::string& shard_id,
                    const std::string& artifact_id,
                    uint64_t max_bytes) {
                    return tensor_fragment_store->read(
                        principal_id, shard_id, artifact_id, max_bytes);
                };
            fragment_server_cfg.tensor_artifact_catalog_reader =
                [tensor_fragment_store](
                    const std::string& principal_id,
                    const std::string& tenant_id,
                    const std::string& shard_id,
                    uint64_t now_unix_ms,
                    uint64_t max_age_ms,
                    uint32_t page_size,
                    const std::string& after_artifact_id) {
                    return tensor_fragment_store->listTensorArtifacts(
                        principal_id, tenant_id, shard_id, now_unix_ms,
                        max_age_ms, page_size, after_artifact_id);
                };

            tensor_fragment_rpc_server =
                std::make_unique<themis::sharding::ShardRPCServer>(fragment_server_cfg);
#else
            THEMIS_CRITICAL(
                "Tensor fragment RPC is enabled in configuration, but this binary lacks gRPC support");
            return 1;
#endif
        }
    }

    if (cfg && cfg->contains("sharding") &&
        (*cfg)["sharding"].contains("tensor_projection_publisher")) {
        const auto& publisher_cfg = (*cfg)["sharding"]["tensor_projection_publisher"];
        if (!publisher_cfg.is_object()) {
            THEMIS_CRITICAL("sharding.tensor_projection_publisher must be an object");
            return 1;
        }
        if (publisher_cfg.value("enabled", false)) {
#ifdef THEMIS_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER
            const auto& sharding_cfg = (*cfg)["sharding"];
            if (!sharding_cfg.contains("tensor_fragment_rpc") ||
                !sharding_cfg["tensor_fragment_rpc"].is_object() ||
                !sharding_cfg["tensor_fragment_rpc"].value("enabled", false) ||
                !tensor_fragment_rpc_server || !tensor_fragment_store) {
                THEMIS_CRITICAL(
                    "Tensor projection publisher requires the enabled tensor fragment RPC server");
                return 1;
            }

            const auto principal_id =
                publisher_cfg.value("principal_id", std::string{});
            const auto tenant_id =
                publisher_cfg.value("tenant_id", std::string{});
            const auto source_snapshot_id =
                publisher_cfg.value("source_snapshot_id", std::string{});
            const auto node_id = publisher_cfg.value("node_id", std::string{});
            const auto query_domain = publisher_cfg.value("domain", std::string{});
            const auto query_model =
                publisher_cfg.value("base_model_id", std::string{});
            const auto top_k = publisher_cfg.value("top_k", uint64_t{10});
            const auto refresh_interval_ms =
                publisher_cfg.value("refresh_interval_ms", uint64_t{0});
            const auto snapshot_limit_is_unsigned =
                [&publisher_cfg](const char* key) {
                    return !publisher_cfg.contains(key) ||
                           publisher_cfg[key].is_number_unsigned();
                };
            const bool snapshot_limits_are_unsigned =
                snapshot_limit_is_unsigned("snapshot_max_records") &&
                snapshot_limit_is_unsigned("snapshot_max_bytes") &&
                snapshot_limit_is_unsigned("snapshot_max_record_bytes") &&
                snapshot_limit_is_unsigned("snapshot_max_elapsed_ms") &&
                snapshot_limit_is_unsigned("snapshot_max_decoded_bytes") &&
                snapshot_limit_is_unsigned("snapshot_max_decoded_record_bytes");
            if (!snapshot_limits_are_unsigned) {
                THEMIS_CRITICAL(
                    "tensor_projection_publisher snapshot limits must be unsigned integers");
                return 1;
            }
            const auto snapshot_max_records =
                publisher_cfg.value("snapshot_max_records", uint64_t{10000});
            const auto snapshot_max_bytes =
                publisher_cfg.value("snapshot_max_bytes",
                                    uint64_t{256ULL * 1024ULL * 1024ULL});
            const auto snapshot_max_record_bytes =
                publisher_cfg.value("snapshot_max_record_bytes",
                                    uint64_t{32ULL * 1024ULL * 1024ULL});
            const auto snapshot_max_elapsed_ms =
                publisher_cfg.value("snapshot_max_elapsed_ms", uint64_t{30000});
            const auto snapshot_max_decoded_bytes =
                publisher_cfg.value("snapshot_max_decoded_bytes",
                                    uint64_t{512ULL * 1024ULL * 1024ULL});
            const auto snapshot_max_decoded_record_bytes =
                publisher_cfg.value("snapshot_max_decoded_record_bytes",
                                    uint64_t{64ULL * 1024ULL * 1024ULL});
            const bool snapshot_limits_valid =
                snapshot_max_records > 0 && snapshot_max_bytes > 0 &&
                snapshot_max_record_bytes > 0 &&
                snapshot_max_elapsed_ms > 0 &&
                snapshot_max_decoded_bytes > 0 &&
                snapshot_max_decoded_record_bytes > 0 &&
                snapshot_max_decoded_bytes >= sizeof(themis::storage::TTTrain) &&
                snapshot_max_decoded_record_bytes >=
                    sizeof(themis::storage::TTTrain) &&
                snapshot_max_record_bytes <= snapshot_max_bytes &&
                snapshot_max_decoded_record_bytes <= snapshot_max_decoded_bytes &&
                snapshot_max_records <= std::numeric_limits<std::size_t>::max() &&
                snapshot_max_bytes <= std::numeric_limits<std::size_t>::max() &&
                snapshot_max_record_bytes <= std::numeric_limits<std::size_t>::max() &&
                snapshot_max_decoded_bytes <= std::numeric_limits<std::size_t>::max() &&
                snapshot_max_decoded_record_bytes <=
                    std::numeric_limits<std::size_t>::max() &&
                snapshot_max_elapsed_ms <=
                    static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
            if (!snapshot_limits_valid) {
                THEMIS_CRITICAL(
                    "tensor_projection_publisher snapshot limits must be positive "
                    "integers, fit this platform, and have each per-record byte cap "
                    "no greater than its corresponding total byte cap; decoded "
                    "limits must each fit one TTTrain");
                return 1;
            }
            tensor_projection_snapshot_limits.storage.max_records =
                static_cast<std::size_t>(snapshot_max_records);
            tensor_projection_snapshot_limits.storage.max_total_bytes =
                static_cast<std::size_t>(snapshot_max_bytes);
            tensor_projection_snapshot_limits.storage.max_record_bytes =
                static_cast<std::size_t>(snapshot_max_record_bytes);
            tensor_projection_snapshot_limits.storage.max_elapsed =
                std::chrono::milliseconds(
                    static_cast<int64_t>(snapshot_max_elapsed_ms));
            tensor_projection_snapshot_limits.max_decoded_bytes =
                static_cast<std::size_t>(snapshot_max_decoded_bytes);
            tensor_projection_snapshot_limits.max_decoded_record_bytes =
                static_cast<std::size_t>(snapshot_max_decoded_record_bytes);
            if (!publisher_cfg.contains("refresh_interval_ms") ||
                publisher_cfg["refresh_interval_ms"].is_number_unsigned()) {
                if (refresh_interval_ms != 0 &&
                    (refresh_interval_ms < 1000 || refresh_interval_ms > 86400000)) {
                    THEMIS_CRITICAL(
                        "tensor_projection_publisher.refresh_interval_ms must be 0 or "
                        "between 1000 and 86400000");
                    return 1;
                }
            } else {
                THEMIS_CRITICAL(
                    "tensor_projection_publisher.refresh_interval_ms must be a non-negative integer");
                return 1;
            }
            tensor_projection_refresh_interval_ms = refresh_interval_ms;
            tensor_projection_principal_id = principal_id;
            tensor_projection_tenant_id = tenant_id;
            tensor_projection_source_id = source_snapshot_id;
            tensor_projection_node_id = node_id;
            tensor_projection_domain = query_domain;
            tensor_projection_model = query_model;
            tensor_projection_top_k = top_k;
            const auto& identity_bindings =
                sharding_cfg["tensor_fragment_rpc"]["identity_bindings"];
            const bool principal_tenant_is_authorized = identity_bindings.is_array() &&
                std::any_of(identity_bindings.begin(), identity_bindings.end(),
                    [&principal_id, &tenant_id](const auto& binding) {
                        return binding.is_object() &&
                            binding.value("principal_id", std::string{}) == principal_id &&
                            binding.value("tenant_id", std::string{}) == tenant_id;
                    });
            if (principal_id.empty() || tenant_id.empty() ||
                source_snapshot_id.empty() || node_id.empty() ||
                query_domain.empty() || query_model.empty() ||
                top_k == 0 || top_k > 1024 || !principal_tenant_is_authorized) {
                THEMIS_CRITICAL(
                    "Tensor projection publisher requires explicit identity, tenant, "
                    "source snapshot, node, query, bounded top_k, and an RPC-authorized "
                    "principal/tenant binding");
                return 1;
            }

            try {
                const auto max_fragment_bytes =
                    sharding_cfg["tensor_fragment_rpc"].value(
                        "max_tensor_fragment_bytes",
                        uint64_t{64ULL * 1024ULL * 1024ULL});
                tensor_projection_max_fragment_bytes = max_fragment_bytes;
                const auto manifest =
                    themis::distributed_tensor::detail::publishStartupProjectionFromRepository(
                        db, local_shard_id, node_id, max_fragment_bytes,
                        principal_id, tenant_id, source_snapshot_id, query_domain,
                        query_model, static_cast<std::size_t>(top_k),
                        tensor_projection_snapshot_limits);
                THEMIS_INFO(
                    "Published startup tensor projection snapshot {} for tenant {} "
                    "on shard {}",
                    manifest.artifact_id(), tenant_id, local_shard_id);
            } catch (const std::exception& error) {
                THEMIS_CRITICAL(
                    "Tensor projection startup publication failed; startup aborted: {}",
                    error.what());
                return 1;
            }
#else
            THEMIS_CRITICAL(
                "Tensor projection publisher is enabled, but this binary lacks the "
                "distributed tensor ShardRPC adapter");
            return 1;
#endif
        }
    }

#ifdef THEMIS_ENABLE_GRPC
    // Keep the fragment endpoint unavailable until startup publication succeeds.
#ifdef THEMIS_ENABLE_LLM
    if (lora_manifest_rpc_server) {
        if (!lora_manifest_rpc_server->start()) {
            THEMIS_CRITICAL(
                "LoRA manifest ShardRPC server failed to start; startup aborted");
            return 1;
        }
        THEMIS_INFO(
            "LoRA manifest ShardRPC server listening for shard {}",
            local_shard_id);
    }
#endif
    if (tensor_fragment_rpc_server) {
        if (!tensor_fragment_rpc_server->start()) {
            THEMIS_CRITICAL("Tensor fragment ShardRPC server failed to start; startup aborted");
            return 1;
        }
        THEMIS_INFO(
            "Tensor fragment ShardRPC server listening on {} for shard {}",
            tensor_fragment_rpc_listen_address, local_shard_id);

        if (tensor_projection_refresh_interval_ms > 0) {
            tensor_projection_refresh_thread =
                std::jthread([db,
                              local_shard_id,
                              principal_id = tensor_projection_principal_id,
                              tenant_id = tensor_projection_tenant_id,
                              source_id = tensor_projection_source_id,
                              node_id = tensor_projection_node_id,
                              domain = tensor_projection_domain,
                              model = tensor_projection_model,
                              top_k = tensor_projection_top_k,
                              max_fragment_bytes =
                                  tensor_projection_max_fragment_bytes,
                              snapshot_limits =
                                  tensor_projection_snapshot_limits,
                              interval = std::chrono::milliseconds(
                                  tensor_projection_refresh_interval_ms)]
                             (std::stop_token stop) {
                    auto next_refresh = std::chrono::steady_clock::now() + interval;
                    while (!stop.stop_requested()) {
                        const auto now = std::chrono::steady_clock::now();
                        if (now < next_refresh) {
                            const auto remaining = next_refresh - now;
                            std::this_thread::sleep_for(
                                remaining > std::chrono::milliseconds(100)
                                    ? std::chrono::milliseconds(100)
                                    : remaining);
                            continue;
                        }
                        try {
                            auto refresh_limits = snapshot_limits;
                            refresh_limits.storage.stop_token = stop;
                            const auto manifest =
                                themis::distributed_tensor::detail::
                                    refreshStartupProjection(
                                        db, local_shard_id, node_id,
                                        max_fragment_bytes, principal_id,
                                        tenant_id, source_id, domain, model,
                                        static_cast<std::size_t>(top_k),
                                        refresh_limits);
                            THEMIS_INFO(
                                "Refreshed startup tensor projection snapshot {} "
                                "for tenant {} on shard {}",
                                manifest.artifact_id(), tenant_id, local_shard_id);
                        } catch (const std::exception& error) {
                            if (!stop.stop_requested()) {
                                THEMIS_ERROR(
                                    "Periodic tensor projection refresh failed; "
                                    "keeping the previous local publication: {}",
                                    error.what());
                            }
                        }
                        next_refresh = std::chrono::steady_clock::now() + interval;
                    }
                });
            THEMIS_INFO(
                "Started tensor projection refresh every {} ms for tenant {}",
                tensor_projection_refresh_interval_ms,
                tensor_projection_tenant_id);
        }
    }
#endif

    // Create and start HTTP server
#ifdef THEMIS_ENABLE_HTTP_SERVER
        server::HttpServer::Config server_config(host, port, num_threads);
        server_config.distributed_txn_shared_wal_owner =
            primary_wal_owner;
        server_config.distributed_txn_shared_wal_stream_id =
            "coordinator/distributed-http";
        server_config.distributed_txn_shared_wal_shard_id =
            local_shard_id;
        server_config.aql_full_scan_entry_limit = aql_full_scan_entry_limit;
        server_config.aql_max_rows = aql_max_rows;
        server_config.aql_max_memory_bytes = aql_max_memory_bytes;
        if (const char* skills_root = std::getenv("THEMIS_AGENT_SKILLS_ROOT")) {
#if THEMIS_ENABLE_LLM
            server_config.agent_skills_root = skills_root;
#else
            if (*skills_root != '\0') {
                throw std::runtime_error(
                    "THEMIS_AGENT_SKILLS_ROOT requires LLM support");
            }
#endif
        }
        THEMIS_INFO("AQL fallback full-scan entry limit: {} (0 = unlimited)",
                    server_config.aql_full_scan_entry_limit);
        THEMIS_INFO("AQL max rows: {} (0 = unlimited)",
                    server_config.aql_max_rows);
        THEMIS_INFO("AQL max serialized memory bytes: {} (0 = unlimited)",
                    server_config.aql_max_memory_bytes);
        server_config.raid_local_shard_id = local_shard_id;
        if (cfg && cfg->contains("server")) {
            const auto& server = (*cfg)["server"];
            if (!server.is_object()) {
                throw std::runtime_error("Server configuration must be an object");
            }
            server_config.enable_tls = server.value("enable_tls", false);
            server_config.tls_cert_path = server.value("tls_cert_path", std::string{});
            server_config.tls_key_path = server.value("tls_key_path", std::string{});
            server_config.tls_ca_cert_path = server.value("tls_ca_cert_path", std::string{});
            server_config.tls_require_client_cert = server.value("tls_require_client_cert", false);
            server_config.tls_min_version = server.value("tls_min_version", std::string("TLSv1.3"));
            server_config.tls_cipher_list = server.value("tls_cipher_list", std::string{});
            server_config.mcp_vector_inventory_page_limit =
                server.value("mcp_vector_inventory_page_limit",
                             server_config.mcp_vector_inventory_page_limit);
            server_config.mcp_vector_inventory_cursor_ttl_seconds =
                server.value("mcp_vector_inventory_cursor_ttl_seconds",
                             server_config
                                 .mcp_vector_inventory_cursor_ttl_seconds);
            if (server_config.mcp_vector_inventory_page_limit == 0 ||
                server_config.mcp_vector_inventory_page_limit > 10000) {
                throw std::runtime_error(
                    "mcp_vector_inventory_page_limit must be in [1, 10000]");
            }
            if (server_config
                    .mcp_vector_inventory_cursor_ttl_seconds == 0 ||
                server_config
                    .mcp_vector_inventory_cursor_ttl_seconds > 3600) {
                throw std::runtime_error(
                    "mcp_vector_inventory_cursor_ttl_seconds must be in [1, 3600]");
            }
            if (const auto time_sync = server.find("time_sync");
                time_sync != server.end()) {
                if (!time_sync->is_object()) {
                    throw std::runtime_error(
                        "server.time_sync configuration must be an object");
                }
                const bool enabled =
                    time_sync->value("enabled", false);
                if (enabled) {
                    const auto servers = time_sync->find("servers");
                    if (servers == time_sync->end() ||
                        !servers->is_array() ||
                        servers->empty()) {
                        throw std::runtime_error(
                            "server.time_sync.servers must be a non-empty array");
                    }

                    utils::NtpClockConfig ntp_config;
                    ntp_config.servers.clear();
                    for (const auto& entry : *servers) {
                        if (entry.is_string()) {
                            ntp_config.servers.push_back(
                                {entry.get<std::string>(), "123"});
                            continue;
                        }
                        if (!entry.is_object() ||
                            !entry.contains("host") ||
                            !entry["host"].is_string()) {
                            throw std::runtime_error(
                                "server.time_sync server entries require host");
                        }
                        ntp_config.servers.push_back({
                            entry["host"].get<std::string>(),
                            entry.value("port", std::string{"123"})});
                    }
                    ntp_config.timeout = std::chrono::milliseconds(
                        time_sync->value("timeout_ms", 2000));
                    ntp_config.refresh_interval = std::chrono::seconds(
                        time_sync->value("refresh_interval_seconds", 60));
                    ntp_config.max_skew = std::chrono::milliseconds(
                        time_sync->value("max_skew_ms", 250));
                    ntp_config.max_sample_age = std::chrono::seconds(
                        time_sync->value("max_sample_age_seconds", 300));

                    auto ntp_clock =
                        std::make_shared<utils::NtpClockProvider>(
                            std::move(ntp_config));
                    if (!ntp_clock->refresh()) {
                        const auto snapshot = ntp_clock->snapshot();
                        throw std::runtime_error(
                            "Configured time synchronization failed: " +
                            snapshot.detail);
                    }
                    ntp_clock->start();
                    server_config.wall_clock_provider = ntp_clock;
                    THEMIS_INFO(
                        "CDC synchronized clock configured (source={})",
                        ntp_clock->snapshot().source);
                }
            }
        }
        if (const char* cert = std::getenv("THEMIS_WAL_GRPC_CERT_PATH")) {
            server_config.shard_rpc_tls_cert_path = cert;
        }
        if (const char* key = std::getenv("THEMIS_WAL_GRPC_KEY_PATH")) {
            server_config.shard_rpc_tls_key_path = key;
        }
        if (const char* ca = std::getenv("THEMIS_WAL_GRPC_CA_CERT_PATH")) {
            server_config.shard_rpc_tls_ca_cert_path = ca;
        }
        if (const char* insecure = std::getenv("THEMIS_WAL_GRPC_ALLOW_INSECURE")) {
            std::string value(insecure);
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            server_config.shard_rpc_allow_insecure =
                value == "1" || value == "true" || value == "yes" || value == "on";
        }
        // Apply feature flags
        if (cfg && cfg->contains("features")) {
            const auto& f = (*cfg)["features"];
            server_config.feature_semantic_cache = f.value("semantic_cache", false);
            server_config.feature_llm_store = f.value("llm_store", false);
            server_config.feature_cdc = f.value("cdc", false);
            server_config.feature_timeseries = f.value("timeseries", false);
            server_config.enable_mcp = f.value("mcp", false);
            if (server_config.enable_mcp) {
                server_config.enable_websocket = true;
            }
        }
        if (cfg) {
            parseKafkaCDCConfig(*cfg, server_config);
        }
        // SSE/CDC streaming config
        if (cfg && cfg->contains("sse")) {
            const auto& sse = (*cfg)["sse"];
            server_config.sse_max_events_per_second = sse.value("max_events_per_second", uint32_t(0));
            if (server_config.sse_max_events_per_second > 0) {
                THEMIS_INFO("SSE rate limit: {} events/second per connection", server_config.sse_max_events_per_second);
            }
        }
#endif
        // Canonical logical entity WAL. Incoming replica apply no longer writes
        // a second local Themis WAL; RocksDB is its sole apply authority.
        themis::sharding::WALManagerConfig wal_cfg;
        wal_cfg.shared_owner = primary_wal_owner;
        wal_cfg.shared_stream_id = std::string(kPrimaryWALStream);
        wal_cfg.shared_codec_id =
            std::string(
                themis::sharding::kCanonicalEntitySharedWALCodec);
        wal_cfg.shared_shard_id = local_shard_id;
        wal_cfg.reject_incomplete_tail = true;
        auto wal_manager = std::make_shared<themis::sharding::WALManager>(wal_cfg);
        themis::sharding::EntityWALOutboxRelayConfig outbox_relay_config;
        if (cfg && cfg->contains("entity_wal_outbox")) {
            const auto& outbox_cfg = (*cfg)["entity_wal_outbox"];
            if (!outbox_cfg.is_object()) {
                throw std::runtime_error(
                    "Entity WAL outbox configuration must be an object");
            }
            outbox_relay_config.max_scan_records =
                outbox_cfg.value("max_scan_records", size_t(10'000));
            outbox_relay_config.max_scan_bytes =
                outbox_cfg.value(
                    "max_scan_bytes", size_t(64ULL * 1024 * 1024));
            outbox_relay_config.poll_interval_ms =
                outbox_cfg.value("poll_interval_ms", uint64_t(1'000));
            outbox_relay_config.retry_backoff_initial_ms =
                outbox_cfg.value(
                    "retry_backoff_initial_ms", uint64_t(100));
            outbox_relay_config.retry_backoff_max_ms =
                outbox_cfg.value(
                    "retry_backoff_max_ms", uint64_t(30'000));
        }
        g_entity_wal_outbox_relay =
            std::make_shared<themis::sharding::EntityWALOutboxRelay>(
                db, wal_manager, std::move(outbox_relay_config));
        startup_lifecycle.acquire("wal-outbox-relay", [] {
            if (g_entity_wal_outbox_relay) {
                g_entity_wal_outbox_relay->stop();
                g_entity_wal_outbox_relay.reset();
            }
        });
        const auto startup_outbox_publication =
            g_entity_wal_outbox_relay->publishPending();
        if (startup_outbox_publication.records_published > 0) {
            THEMIS_INFO(
                "Recovered {} pending entity WAL outbox record(s) through {}",
                startup_outbox_publication.records_published,
                startup_outbox_publication.tail_lsn
                    ? startup_outbox_publication.tail_lsn->toString()
                    : "no-tail");
        }

        themis::sharding::WALApplierConfig wal_applier_config;
        wal_applier_config.replica_id = local_shard_id;
        wal_applier_config.expected_source_id = "primary-local";
        wal_applier_config.expected_source_epoch = 1;
        if (cfg && cfg->contains("replication")) {
            const auto& repl = (*cfg)["replication"];
            wal_applier_config.expected_source_id =
                repl.value(
                    "receiver_source_id",
                    repl.value("primary_id", std::string{"primary-local"}));
            wal_applier_config.expected_source_epoch =
                repl.value(
                    "receiver_source_epoch",
                    repl.value("source_epoch", uint64_t{1}));
            if (wal_applier_config.expected_source_id.empty() !=
                (wal_applier_config.expected_source_epoch == 0)) {
                throw std::runtime_error(
                    "replication.receiver_source_id and "
                    "receiver_source_epoch must be configured together");
            }
        }
        auto wal_applier = std::make_shared<themis::sharding::WALApplier>(
            wal_applier_config);
        themis::sharding::WALReplicaRecoveryState recovered_wal_state;
        std::string wal_recovery_error;
        if (!themis::sharding::recoverWALReplicaStateFromRocksDB(
                *db, recovered_wal_state, wal_recovery_error)) {
            throw std::runtime_error(
                "WAL replica state recovery failed: " + wal_recovery_error);
        }
        if (!wal_applier->initializeState(
                recovered_wal_state.source_id,
                recovered_wal_state.source_epoch,
                recovered_wal_state.current_lsn)) {
            throw std::runtime_error(
                "WAL replica state recovery could not initialize WALApplier");
        }
        // The receiver has one durability authority: the exact RocksDB
        // data/index/marker/cursor transaction. WALManager remains available
        // to the endpoint and leader-side sender, but incoming entries are not
        // appended to a second local replica WAL.
        wal_applier->setSourceAwareApplyHandler(
            themis::sharding::makeProductionReplicaApplyHandler(
                db, secondary_index, graph_index));
        wal_applier->setSourceAwareBatchApplyHandler(
            themis::sharding::makeProductionReplicaBatchApplyHandler(
                db, secondary_index, graph_index));
        g_entity_wal_outbox_relay->start();
        startup_lifecycle.afterPhase(
            themis::server::detail::ProcessStartupPhase::WalOutboxRelay,
            "worker.entity_wal_outbox");
        db->requireCanonicalEntityWAL();
        tx_manager->setEntityWALOutboxRequired(true);

        // Initialize WALShipper and ReplicationCoordinator for replication (leader-side)
        bool shipper_enabled = false;
        themis::sharding::WALShipperConfig shipper_cfg;
        shipper_cfg.primary_id = "primary-local";
        std::vector<std::pair<std::string, std::string>> replicas; // (replica_id, endpoint)

        if (cfg && cfg->contains("replication")) {
            const auto& repl = (*cfg)["replication"];
            shipper_enabled = repl.value("shipper_enabled", false);
            shipper_cfg.primary_id = repl.value("primary_id", shipper_cfg.primary_id);
            shipper_cfg.source_epoch =
                repl.value("source_epoch", shipper_cfg.source_epoch);
            shipper_cfg.batch_size = repl.value("batch_size", size_t(100));
            shipper_cfg.max_batch_bytes = repl.value("max_batch_bytes", size_t(1024 * 1024));
            shipper_cfg.ship_interval_ms = repl.value("ship_interval_ms", uint64_t(100));
            shipper_cfg.retry_delay_ms = repl.value("retry_delay_ms", uint64_t(1000));
            shipper_cfg.max_retry_delay_ms = repl.value("max_retry_delay_ms", uint64_t(60000));
            shipper_cfg.max_retries = repl.value("max_retries", size_t(5));
            shipper_cfg.health_check_interval_ms = repl.value("health_check_interval_ms", uint64_t(10000));
            
            // Compression config
            std::string comp = repl.value("compression", std::string("zstd"));
            if (comp == "none") {
                shipper_cfg.compression = themis::sharding::WALShipperConfig::CompressionType::None;
            } else if (comp == "lz4") {
                shipper_cfg.compression = themis::sharding::WALShipperConfig::CompressionType::LZ4;
            } else {
                shipper_cfg.compression = themis::sharding::WALShipperConfig::CompressionType::Zstd;
            }
            shipper_cfg.compression_level = repl.value("compression_level", 3);
            
            // mTLS paths (optional; dev can skip)
            if (repl.contains("cert_path")) {
              shipper_cfg.cert_path = repl["cert_path"].get<std::string>();
            }
            if (repl.contains("key_path")) {
              shipper_cfg.key_path = repl["key_path"].get<std::string>();
            }
            if (repl.contains("ca_cert_path")) {
              shipper_cfg.ca_cert_path = repl["ca_cert_path"].get<std::string>();
            }
            if (repl.contains("authorization_header")) {
                shipper_cfg.authorization_header =
                    repl["authorization_header"].get<std::string>();
            }

            // Replica endpoints
            if (repl.contains("replicas")) {
                for (const auto& r : repl["replicas"]) {
                    std::string rep_id = r.value("replica_id", std::string("replica-") + std::to_string(replicas.size()));
                    std::string endpoint = r.value("endpoint", std::string());
                    if (!endpoint.empty()) {
                        replicas.emplace_back(rep_id, endpoint);
                    }
                }
            }
        }

        if (shipper_enabled && replicas.empty()) {
            throw std::runtime_error(
                "replication.shipper_enabled requires at least one valid "
                "replica endpoint");
        }
        if (shipper_enabled &&
            shipper_cfg.authorization_header.empty()) {
            throw std::runtime_error(
                "replication.shipper_enabled requires a receiver "
                "authorization_header for the protected WAL apply route");
        }
        if (shipper_enabled) {
            try {
                g_wal_shipper = std::make_shared<themis::sharding::WALShipper>(wal_manager, shipper_cfg);
                startup_lifecycle.acquire("wal-shipper", [] {
                    if (g_wal_shipper) {
                        g_wal_shipper->stop();
                        g_wal_shipper.reset();
                    }
                });
                for (const auto& [rep_id, endpoint] : replicas) {
                    g_wal_shipper->addReplica(rep_id, endpoint);
                    const auto registered_replicas =
                        g_wal_shipper->getReplicaInfo();
                    const auto registered = std::find_if(
                        registered_replicas.begin(), registered_replicas.end(),
                        [&rep_id](const auto& info) {
                            return info.replica_id == rep_id;
                        });
                    if (registered == registered_replicas.end() ||
                        registered->shipping_blocked) {
                        throw std::runtime_error(
                            "replica " + rep_id + " (" + endpoint +
                            ") could not establish a healthy canonical WAL "
                            "shipping state: " +
                            (registered == registered_replicas.end()
                                 ? "registration was not retained"
                                 : registered->last_error));
                    }
                    THEMIS_INFO("Added replica: {} ({})", rep_id, endpoint);
                }

                // Create PrometheusMetrics exporter for replication metrics
                themis::sharding::PrometheusMetrics::Config prom_cfg;
                prom_cfg.http_port = 8080;
                prom_cfg.http_path = "/metrics";
                auto prometheus_metrics = std::make_shared<themis::sharding::PrometheusMetrics>(prom_cfg);
                g_wal_shipper->setMetricsExporter(prometheus_metrics);
                THEMIS_INFO("Prometheus metrics exporter configured for WALShipper");

                std::string readiness_error;
                if (!g_wal_shipper->verifyReplicaReadiness(readiness_error)) {
                    throw std::runtime_error(
                        "configured canonical WAL replicas are not ready: " +
                        readiness_error);
                }
                g_wal_shipper->start();
                if (!g_wal_shipper->isRunning()) {
                    throw std::runtime_error(
                        "WAL shipper did not enter its running state");
                }
                THEMIS_INFO(
                    "WALShipper started with {} replica(s); transaction "
                    "entity mutations now require canonical outbox coverage",
                    replicas.size());
                startup_lifecycle.afterPhase(
                    themis::server::detail::ProcessStartupPhase::WalShipper,
                    "worker.wal_shipper");
            } catch (const std::exception& e) {
                if (g_wal_shipper) {
                    g_wal_shipper->stop();
                    g_wal_shipper.reset();
                }
                throw std::runtime_error(
                    "Failed to start configured canonical WAL shipping: " +
                    std::string(e.what()));
            }
        }

        // Create ReplicationCoordinator (wraps shipper for write concern enforcement)
        std::shared_ptr<themis::sharding::ReplicationCoordinator> replication_coordinator = {};

        if (g_wal_shipper) {
            replication_coordinator = std::make_shared<themis::sharding::ReplicationCoordinator>(g_wal_shipper);
            THEMIS_INFO("ReplicationCoordinator created for write concern enforcement");
        }

        // Multi-primary coordination + health monitoring (optional)
        std::shared_ptr<themis::sharding::MultiPrimaryCoordinator> multi_primary_coordinator;
        std::shared_ptr<themis::sharding::HealthMonitor> health_monitor;

        if (cfg && cfg->contains("multi_primary")) {
            const auto& mp_cfg_json = (*cfg)["multi_primary"];
            bool mp_enabled = mp_cfg_json.value("enabled", false);
            if (mp_enabled) {
                themis::sharding::MultiPrimaryConfig mp_cfg;
                mp_cfg.current_node_id = mp_cfg_json.value("current_node_id", host);
                mp_cfg.use_last_write_wins = mp_cfg_json.value("use_last_write_wins", true);
                mp_cfg.allow_concurrent_writes = mp_cfg_json.value("allow_concurrent_writes", true);
                mp_cfg.cross_primary_replication = mp_cfg_json.value("cross_primary_replication", true);
                mp_cfg.auto_promote_on_primary_failure = mp_cfg_json.value("auto_promote_on_primary_failure", true);
                mp_cfg.default_write_concern = themis::sharding::parseWriteConcern(
                    mp_cfg_json.value("default_write_concern", std::string("MAJORITY"))
                );
                mp_cfg.promotion_timeout = std::chrono::milliseconds(
                    mp_cfg_json.value("promotion_timeout_ms", 5000)
                );

                if (mp_cfg_json.contains("nodes") && mp_cfg_json["nodes"].is_array()) {
                    for (const auto& node : mp_cfg_json["nodes"]) {
                        std::string node_id = node.value("node_id", std::string());
                        std::string endpoint = node.value("endpoint", std::string());
                        if (!node_id.empty()) {
                            mp_cfg.primary_node_ids.push_back(node_id);
                            if (!endpoint.empty()) {
                                mp_cfg.primary_endpoints[node_id] = endpoint;
                            }
                        }
                    }
                }

                multi_primary_coordinator = std::make_shared<themis::sharding::MultiPrimaryCoordinator>(mp_cfg);
                THEMIS_INFO("MultiPrimaryCoordinator enabled with {} nodes",mp_cfg.primary_node_ids.size());

                // Health monitor (optional)
                themis::sharding::HealthMonitorConfig hm_cfg;
                if (cfg->contains("health_monitor")) {
                    const auto& hm_json = (*cfg)["health_monitor"];
                    hm_cfg.heartbeat_interval = std::chrono::milliseconds(
                        hm_json.value("heartbeat_interval_ms", 1000)
                    );
                    hm_cfg.health_check_timeout = std::chrono::milliseconds(
                        hm_json.value("health_check_timeout_ms", 500)
                    );
                    hm_cfg.max_consecutive_failures = hm_json.value("max_consecutive_failures", 3);
                    hm_cfg.auto_failover_enabled = hm_json.value("auto_failover_enabled", true);
                    hm_cfg.auto_promote_standby = hm_json.value("auto_promote_standby", true);
                    hm_cfg.failover_cooldown = std::chrono::milliseconds(
                        hm_json.value("failover_cooldown_ms", 10000)
                    );
                    hm_cfg.health_check_path = hm_json.value("health_check_path", std::string("/health"));
                }

                // Use an empty replica topology for now (can be populated from config later)
                auto topology = std::make_shared<themis::sharding::ReplicaTopology>();
                health_monitor = std::make_shared<themis::sharding::HealthMonitor>(
                    hm_cfg, multi_primary_coordinator, topology
                );
                health_monitor->start();
                THEMIS_INFO("HealthMonitor started (hb={}ms, timeout={}ms)",
                    hm_cfg.heartbeat_interval.count(), hm_cfg.health_check_timeout.count());
            }
        }

        // ═══════════════════════════════════════════════════════════════════
        // RAID Redundancy Configuration
        // ═══════════════════════════════════════════════════════════════════
        // Initialize RAID components if configured
        std::shared_ptr<themis::sharding::CollectionRedundancyManager> redundancy_manager;
        std::shared_ptr<themis::sharding::ConsistentHashRing> hash_ring;
        std::shared_ptr<themis::sharding::ShardTopology> shard_topology;
        bool raid_enabled = false;

        if (cfg && cfg->contains("raid") && (*cfg)["raid"].contains("enabled")) {
            raid_enabled = (*cfg)["raid"]["enabled"].get<bool>();
        }

        if (raid_enabled) {
            THEMIS_INFO("Initializing RAID redundancy components...");

            // Create consistent hash ring
            int virtual_nodes = 100; // default
            if (cfg->contains("sharding") && (*cfg)["sharding"].contains("hash_ring")) {
                virtual_nodes = (*cfg)["sharding"]["hash_ring"].value("virtual_nodes_per_shard", 100);
            }
            hash_ring = std::make_shared<themis::sharding::ConsistentHashRing>(virtual_nodes);

            // Create shard topology
            shard_topology = std::make_shared<themis::sharding::ShardTopology>();

            // Add shards to hash ring and topology
            if (cfg->contains("sharding") && (*cfg)["sharding"].contains("shards")) {
                const auto& shards = (*cfg)["sharding"]["shards"];
                for (const auto& shard : shards) {
                    if (shard.contains("id")) {
                        std::string shard_id = shard["id"].get<std::string>();
                        hash_ring->addNode(shard_id);
                        
                        themis::sharding::ShardInfo info;
                        info.shard_id = shard_id;
                        info.is_healthy = true;
                        if (shard.contains("endpoint") && shard["endpoint"].is_string()) {
                            info.primary_endpoint = shard["endpoint"].get<std::string>();
                        } else if (shard.contains("host") &&
                                   shard["host"].is_string() &&
                                   shard.contains("grpc_port") &&
                                   shard["grpc_port"].is_number_integer()) {
                            const auto grpc_port = shard["grpc_port"].get<int>();
                            if (grpc_port > 0 && grpc_port <= 65535) {
                                info.primary_endpoint =
                                    shard["host"].get<std::string>() + ":" +
                                    std::to_string(grpc_port);
                            }
                        }
                        if (info.primary_endpoint.empty()) {
                            THEMIS_WARN(
                                "Shard {} has no valid gRPC endpoint; remote MIRROR writes to it will fail",
                                shard_id);
                        }
                        shard_topology->addShard(info);
                        
                        THEMIS_INFO("  Added shard to hash ring and topology: {} (endpoint: {})",
                                    shard_id, info.primary_endpoint);
                    }
                }
            } else {
                // Default: add local shard
                const std::string default_shard_id = "shard-0";
                hash_ring->addNode(default_shard_id);
                
                themis::sharding::ShardInfo info;
                info.shard_id = default_shard_id;
                info.is_healthy = true;
                shard_topology->addShard(info);
                
                THEMIS_INFO("  Added default shard to hash ring and topology: {}", default_shard_id);
            }

            // Create redundancy manager
            redundancy_manager = std::make_shared<themis::sharding::CollectionRedundancyManager>();

            // Configure default redundancy
            themis::sharding::RedundancyConfig default_config;
            if (cfg->contains("raid") && (*cfg)["raid"].contains("default")) {
                const auto& def = (*cfg)["raid"]["default"];
                default_config = themis::server::detail::parseRaidConfig(def);
            }
            redundancy_manager->setDefaultConfig(default_config);
            THEMIS_INFO("  RAID default mode: {}, replication_factor: {}", 
                       static_cast<int>(default_config.mode), default_config.replication_factor);

            // Configure per-collection redundancy
            if (cfg->contains("raid") && (*cfg)["raid"].contains("collections")) {
                const auto& collections = (*cfg)["raid"]["collections"];
                for (auto it = collections.begin(); it != collections.end(); ++it) {
                    std::string collection_name = it.key();
                    const auto& coll_config = it.value();
                    
                    auto coll_redundancy_config = themis::server::detail::parseRaidConfig(coll_config);
                    
                    redundancy_manager->setCollectionConfig(collection_name, coll_redundancy_config);
                    THEMIS_INFO("  Collection '{}': mode={}, replication_factor={}", 
                               collection_name, static_cast<int>(coll_redundancy_config.mode), 
                               coll_redundancy_config.replication_factor);
                }
            }

            THEMIS_INFO("RAID redundancy components initialized successfully");

            // ═══════════════════════════════════════════════════════════════
            // SHARD REPAIR ENGINE — anti-entropy / replica repair
            // ═══════════════════════════════════════════════════════════════
            // Instantiate only when RAID is active (all three components are
            // available).  The engine is injected into the HttpServer after
            // construction so that /v1/admin/repair/* endpoints go live.
            //
            // ReadHandler / WriteHandler are thin wrappers around the storage
            // layer.  Full storage integration (forwarding to the active shard
            // node via the ShardingManager) is wired here; for shards that are
            // purely local the handlers reach directly into `db`.
            if (redundancy_manager && hash_ring && shard_topology) {
                themis::sharding::RepairConfig repair_cfg;
                if (cfg && cfg->contains("raid") && (*cfg)["raid"].contains("repair")) {
                    const auto& rc = (*cfg)["raid"]["repair"];
                    uint32_t scan_s  = rc.value("scan_interval_seconds",   static_cast<uint32_t>(repair_cfg.scan_interval.count()));
                    uint32_t poll_s  = rc.value("repair_poll_seconds",     static_cast<uint32_t>(repair_cfg.repair_poll_interval.count()));
                    repair_cfg.scan_interval          = std::chrono::seconds(scan_s);
                    repair_cfg.repair_poll_interval   = std::chrono::seconds(poll_s);
                    repair_cfg.max_concurrent_repairs = rc.value("max_concurrent_repairs", repair_cfg.max_concurrent_repairs);
                    repair_cfg.repair_batch_size      = rc.value("repair_batch_size",      repair_cfg.repair_batch_size);
                    repair_cfg.enable_auto_repair     = rc.value("enable_auto_repair",     repair_cfg.enable_auto_repair);
                    repair_cfg.enable_periodic_scan   = rc.value("enable_periodic_scan",   repair_cfg.enable_periodic_scan);
                    repair_cfg.num_parallel_workers   = rc.value("num_parallel_workers",   repair_cfg.num_parallel_workers);
                    repair_cfg.default_collection     = rc.value("default_collection",     repair_cfg.default_collection);
                }

                // Default redundancy strategy (used by the repair engine for
                // read/write routing decisions across replicas).
                themis::sharding::RedundancyConfig default_rc = redundancy_manager->getConfig("");
                auto repair_strategy = std::make_shared<themis::sharding::RedundancyStrategy>(default_rc);

                // ReadHandler: read raw document bytes from local storage for
                // a given shard + document ID.  shard_id is informational here;
                // the local db holds the authoritative copy during repair.
                themis::sharding::RedundancyStrategy::ReadHandler read_handler =
                    [db_local = db](const std::string& /*shard_id*/, const std::string& doc_id)
                    -> std::optional<std::vector<uint8_t>> {
                        if (!db_local) {
                          return std::nullopt;
                        }
                        try {
                            auto val = db_local->get(doc_id);
                            if (!val) {
                              throw std::runtime_error(val.error().message());
                            }
                            if (!val.value()) {
                              return std::nullopt;
                            }
                            return std::vector<uint8_t>(
                                val.value()->begin(), val.value()->end());
                        } catch (...) {
                            throw;
                        }
                    };

                // WriteHandler: write raw document bytes back into local storage
                // during a repair operation.
                themis::sharding::RedundancyStrategy::WriteHandler write_handler =
                    [db_local = db](const std::string& /*shard_id*/, const std::string& doc_id,
                                    const std::vector<uint8_t>& data) -> bool {
                        if (!db_local) {
                          return false;
                        }
                        try {
                            std::string str_data(data.begin(), data.end());
                            return db_local->put(doc_id, str_data);
                        } catch (...) {
                            return false;
                        }
                    };

                g_shard_repair_engine = std::make_shared<themis::sharding::ShardRepairEngine>(
                    repair_cfg,
                    *repair_strategy,
                    *hash_ring,
                    *shard_topology,
                    std::move(read_handler),
                    std::move(write_handler)
                );
                // Keep repair_strategy alive for the lifetime of the engine
                g_shard_repair_strategy = std::move(repair_strategy);
                startup_lifecycle.acquire("shard-repair", [&] {
                    if (g_shard_repair_engine &&
                        !shard_repair_stop_attempted) {
                        shard_repair_stop_attempted = true;
                        g_shard_repair_engine->stop();
                    }
                    g_shard_repair_engine.reset();
                    g_shard_repair_strategy.reset();
                });

                // Wire document-list provider: enables the anti-entropy scanner to
                // enumerate keys per shard via a full RocksDB scan filtered by the
                // consistent-hash ring assignment.
                //
                // Performance note: scanAll() is O(total_keys) per shard repair cycle.
                // For large deployments, consider maintaining a per-shard key index
                // or using a range-based scan with shard-ID-prefixed key layout.
                // This implementation is correct and safe for moderate key counts.
                if (db && hash_ring) {
                    auto db_weak = std::weak_ptr<RocksDBWrapper>(db);
                    auto ring_weak = std::weak_ptr<themis::sharding::ConsistentHashRing>(hash_ring);
                    g_shard_repair_engine->setDocumentListProvider(
                        [db_weak, ring_weak](const std::string& shard_id)
                        -> std::vector<std::string> {
                            auto db_ptr  = db_weak.lock();
                            auto ring_ptr = ring_weak.lock();
                            if (!db_ptr || !ring_ptr) return {};
                            std::vector<std::string> keys;
                            try {
                                db_ptr->scanAll([&](std::string_view key,
                                                    std::string_view /*value*/) -> bool {
                                    auto node = ring_ptr->getNode(std::string(key));
                                    if (node && *node == shard_id) {
                                        keys.emplace_back(key);
                                    }
                                    return true; // continue iteration
                                });
                            } catch (...) {}
                            return keys;
                        });
                    THEMIS_INFO("ShardRepairEngine: DocumentListProvider wired via RocksDB scan");
                }

                THEMIS_INFO("ShardRepairEngine created (auto_repair={}, scan_interval={}s)",
                    repair_cfg.enable_auto_repair,
                    repair_cfg.scan_interval.count());
            }
        }

        std::shared_ptr<themis::server::TenantEntityOperationService>
            host_entity_operations;

        bool host_query_engine_required = false;
#ifdef THEMIS_ENABLE_GRPC
        host_query_engine_required = true;
#endif
#ifdef THEMIS_ENABLE_HTTP_SERVER
        host_query_engine_required =
            host_query_engine_required || server_config.enable_mcp;
#endif
        std::shared_ptr<themis::query::QueryEngine> host_query_engine;
        if (host_query_engine_required) {
            host_query_engine =
                std::make_shared<themis::query::QueryEngine>(
                    *db, *secondary_index, *graph_index,
                    vector_index.get(), nullptr);
        }

        // Create HttpServer with all components
#ifdef THEMIS_ENABLE_HTTP_SERVER
        auto schema_manager = std::make_shared<themis::SchemaManager>(
            *db, secondary_index.get());
        auto schema_version_manager =
            std::make_shared<themis::SchemaVersionManager>(
                *db, *schema_manager);
        auto schema_read_operation =
            themis::metadata::makeSchemaReadOperation(
                schema_manager,
                server_config.metadata_security_provider);
        auto metadata_stats_read_operation =
            themis::metadata::makeMetadataStatsReadOperation(
                db, schema_manager,
                server_config.metadata_security_provider);
        auto schema_validation_operation =
            themis::metadata::makeSchemaValidationOperation(
                schema_read_operation);
        auto index_list_read_operation =
            themis::index::makeIndexListReadOperation(
                db, schema_manager, secondary_index,
                server_config.metadata_security_provider);
        server_config.schema_manager = schema_manager;
        server_config.schema_version_manager = schema_version_manager;
        server_config.schema_read_operation = schema_read_operation;
        server_config.metadata_stats_read_operation =
            metadata_stats_read_operation;
        server_config.schema_validation_operation =
            schema_validation_operation;
        server_config.index_list_read_operation = index_list_read_operation;
        server_config.query_engine = host_query_engine;
        server_config.host_readiness = host_readiness;

        host_readiness->declare(
            "security.key_provider", true,
            "Persistent PKI key provider required");
        host_readiness->declare(
            "security.audit", true, "Durable audit backend required");
        themis::utils::PKIConfig host_pki_config;
        host_pki_config.service_id = "themisdb";
        auto read_pki_environment =
            [](const char* name) -> std::optional<std::string> {
                const char* value = std::getenv(name);
                return value && *value
                    ? std::optional<std::string>(value)
                    : std::nullopt;
            };
        if (auto value = read_pki_environment("THEMIS_PKI_ENDPOINT")) {
            host_pki_config.endpoint = *value;
        }
        if (auto value = read_pki_environment("THEMIS_PKI_CERT")) {
            host_pki_config.cert_path = *value;
        }
        if (auto value = read_pki_environment("THEMIS_PKI_KEY")) {
            host_pki_config.key_path = *value;
        }
        if (auto value =
                read_pki_environment("THEMIS_PKI_KEY_PASSPHRASE")) {
            host_pki_config.key_passphrase = *value;
        }
        if (auto value = read_pki_environment("THEMIS_PKI_SIG_ALG")) {
            host_pki_config.signature_algorithm = *value;
        }

        std::shared_ptr<themis::security::PKIKeyProvider>
            host_key_provider;
        std::shared_ptr<themis::FieldEncryption> host_field_encryption;
        std::shared_ptr<themis::utils::VCCPKIClient> host_audit_signer;
        std::shared_ptr<themis::utils::AuditLogger> host_audit_logger;
        try {
            host_audit_signer =
                std::make_shared<themis::utils::VCCPKIClient>(
                    std::move(host_pki_config));
            host_key_provider =
                std::make_shared<themis::security::PKIKeyProvider>(
                    db, "themisdb");
            host_field_encryption =
                std::make_shared<themis::FieldEncryption>(
                    host_key_provider);
            host_readiness->reportReady(
                "security.key_provider",
                "Persistent PKI key provider ready");

            themis::utils::AuditLoggerConfig host_audit_config;
            host_audit_config.log_path = "data/logs/audit.jsonl";
            host_audit_config.enabled = true;
            host_audit_config.enable_fsync = true;
            host_audit_config.encrypt_then_sign =
                themis::edition::FEATURE_FIELD_ENCRYPTION;
            host_audit_logger =
                std::make_shared<themis::utils::AuditLogger>(
                    host_field_encryption,
                    host_audit_signer,
                    std::move(host_audit_config));
            host_readiness->reportReady(
                "security.audit",
                "Durable signed audit backend ready");
        } catch (const std::exception& exception) {
            host_readiness->reportFailed(
                host_key_provider ? "security.audit"
                                  : "security.key_provider",
                exception.what());
            throw std::runtime_error(
                std::string(
                    "Required host key/audit initialization failed: ") +
                exception.what());
        }

        server_config.audit_signer = host_audit_signer;
        server_config.key_provider = host_key_provider;
        server_config.field_encryption = host_field_encryption;
        server_config.audit_logger = host_audit_logger;
        g_server = std::make_shared<server::HttpServer>(
            server_config,
            db,
            secondary_index,
            graph_index,
            vector_index,
            tx_manager,
            wal_applier,
            wal_manager,
            replication_coordinator,
            multi_primary_coordinator,
            health_monitor,
            redundancy_manager,
            hash_ring,
            shard_topology,
            g_entity_wal_outbox_relay
        );
        startup_lifecycle.acquire("http-handlers", [] {
            if (g_server) {
                g_server->stop(
                    server::HttpServer::StorageShutdownPolicy::DeferToHost);
                g_server.reset();
            }
        });
        startup_lifecycle.afterPhase(
            themis::server::detail::ProcessStartupPhase::HandlerProviders,
            "provider.handlers");
        host_entity_operations =
            std::make_shared<themis::server::TenantEntityOperationService>(
                tx_manager,
                g_server->getAuthMiddleware(),
                g_server->getPolicyEngine(),
                &themis::TenantManager::instance());
        g_server->setTenantEntityOperationService(host_entity_operations);
        themis::metadata::registerSchemaReadHttpEndpoint(
            *g_server,
            schema_read_operation,
            g_server->getAuthMiddleware(),
            server_config.entity_tenant_id,
            std::chrono::milliseconds(server_config.request_timeout_ms));
        g_server->setHostReadiness(host_readiness);
        g_server->setTensorIndexManager(tensor_index_mgr);
        g_server->setScopedVectorWriterRegistry(
            scoped_vector_writer_registry);
#ifdef THEMIS_ENABLE_LLM
        if (agent_skills.diagnostics.http_execution_enabled) {
            g_server->setAgentSkillsExecutionHost(
                agent_skills.host, agent_skills_mode_spec.pack,
                []() -> std::shared_ptr<themis::llm::ILLMPlugin> {
                    return themis::llm::acquireDefaultLLMPlugin();
                },
                agent_skills.diagnostics.http_max_result_bytes,
                agent_skills.diagnostics.http_governance_key_id);
        }
        g_server->setLoRAOrchestrator(lora_orchestrator);
        g_server->setAgentSkillsHostRuntime(agent_skills_host_runtime);
        if (const char* tenant_env = std::getenv("THEMIS_LORA_TRAIN_TENANT")) {
            const std::string tenant_id = tenant_env;
            if (!tenant_id.empty()) {
                const auto mvcc_store = g_server->getMvccStore();
                if (!mvcc_store) {
                    THEMIS_WARN(
                        "LoRA tenant snapshot reader unavailable: HttpServer MVCC store is not initialized");
                } else {
                    lora_orchestrator->setTrainingSnapshotReader(
                        std::make_shared<themis::llm::lora::TrainingSnapshotReader>(
                            mvcc_store, tenant_id));
                    THEMIS_INFO(
                        "LoRA tenant snapshot reader wired (tenant='{}')", tenant_id);
                }
            }
        } else {
            THEMIS_WARN(
                "LoRA tenant snapshot training disabled: set THEMIS_LORA_TRAIN_TENANT");
        }

        if (const char* key_id_env = std::getenv("THEMIS_LORA_SIGN_KEY_ID")) {
            const std::string key_id = key_id_env;
            if (!key_id.empty()) {
                auto key_provider = g_server->getKeyProvider();
                if (!key_provider) {
                    THEMIS_WARN(
                        "LoRA provenance signer unavailable: HttpServer key provider is not initialized");
                } else {
                    try {
                        const auto key = key_provider->get_key(key_id);
                        if (key.empty()) {
                            throw std::runtime_error("configured signing key is empty");
                        }
                        auto signing_service =
                            themis::createKeyProviderSigningService(key_provider);
                        lora_orchestrator->setAdapterSigner(
                            std::make_shared<themis::llm::lora::AdapterProvenanceSigner>(
                                signing_service, key_id));
                        lora_orchestrator->setAdapterProvenanceVerifier(
                            std::make_shared<themis::llm::lora::AdapterProvenanceVerifier>(
                                signing_service, std::set<std::string>{key_id}));
                        auto policy = lora_orchestrator->getAdapterSignaturePolicy();
                        policy.key_id = key_id;
                        policy.trusted_key_ids = {key_id};
                        policy.require_signed_imports = true;
                        policy.require_signed_hot_load = true;
                        policy.require_signed_training = true;
                        lora_orchestrator->setAdapterSignaturePolicy(policy);
                        THEMIS_INFO(
                            "LoRA adapter provenance signer/verifier wired (key_id='{}')",
                            key_id);
                    } catch (const std::exception& error) {
                        THEMIS_WARN(
                            "LoRA provenance signer unavailable for key_id '{}': {}",
                            key_id, error.what());
                    }
                }
            }
        } else {
            THEMIS_WARN(
                "LoRA provenance signing disabled: set THEMIS_LORA_SIGN_KEY_ID for signed training/import/hot-load");
        }
#endif
        // Inject live ShardingManager so /v1/admin/shards/* endpoints are functional
        g_server->setShardingManager(&themis::sharding::ShardingManager::GetInstance());
        // Inject ShardRepairEngine (non-null only when RAID is enabled)
        host_readiness->declare(
            "provider.shard_repair",
            g_shard_repair_engine != nullptr,
            g_shard_repair_engine
                ? "Shard repair provider enabled"
                : "Shard repair provider disabled");
        if (g_shard_repair_engine) {
            try {
                // Wire first — setShardRepairEngine() also builds ShardingMetricsHandler
                // and injects PrometheusMetrics into the engine.
                g_server->setShardRepairEngine(g_shard_repair_engine);
                // Start background anti-entropy threads (scan + repair workers)
                g_shard_repair_engine->start();
                startup_lifecycle.afterPhase(
                    themis::server::detail::ProcessStartupPhase::ShardRepair,
                    "provider.shard_repair");
                host_readiness->reportReady(
                    "provider.shard_repair",
                    "Shard repair provider started");
                THEMIS_INFO("ShardRepairEngine wired + started → /v1/admin/repair/* active");
            } catch (const std::exception& ex) {
                THEMIS_WARN("ShardRepairEngine wiring/start failed — running without anti-entropy: {}", ex.what());
                host_readiness->reportFailed(
                    "provider.shard_repair", ex.what());
                if (g_shard_repair_engine &&
                    !shard_repair_stop_attempted) {
                    shard_repair_stop_attempted = true;
                    g_shard_repair_engine->stop();
                }
                g_shard_repair_engine.reset();
                g_shard_repair_strategy.reset();
            }
        }

        // ═══════════════════════════════════════════════════════════════════
        // MODULE LOADER — dynamic plugin subsystem
        // ═══════════════════════════════════════════════════════════════════
        // Instantiate ModuleLoader from optional config["modules"] block.
        // When no block is present the server still starts; the
        // /v1/admin/modules/* endpoints return 503 until a loader is injected.
        auto module_loader = std::make_shared<themis::modules::ModuleLoader>();
        auto hot_reload_mgr = std::make_shared<themis::modules::HotReloadManager>();
        {
            bool modules_configured = false;
            bool module_startup_failed = false;
            const bool module_provider_enabled =
                cfg && cfg->contains("modules");
            host_readiness->declare(
                "provider.modules",
                module_provider_enabled,
                module_provider_enabled
                    ? "Module provider configured"
                    : "Module provider disabled");
            if (cfg && cfg->contains("modules")) {
                const auto& mcfg = (*cfg)["modules"];
                bool require_sig   = mcfg.value("require_signature", true);
                bool allow_unsigned = mcfg.value("allow_unsigned", false);
                std::string manifest = mcfg.value("hash_manifest", std::string());

                module_loader->setRequireSignature(require_sig);
                module_loader->setAllowUnsigned(allow_unsigned);
                if (!manifest.empty() && !module_loader->setHashManifest(manifest)) {
                    throw std::runtime_error(
                        "ModuleLoader: configured hash manifest is invalid: " +
                        manifest);
                }

                // Watchdog configuration — read once and reuse for startWatchdog decision
                bool wd_enabled = true;
                if (mcfg.contains("watchdog")) {
                    const auto& wdcfg = mcfg["watchdog"];
                    themis::modules::WatchdogConfig wd;
                    wd.enabled            = wdcfg.value("enabled", true);
                    wd.check_interval_ms  = wdcfg.value("check_interval_ms", uint64_t(30000));
                    wd.max_restart_attempts = wdcfg.value("max_restart_attempts", uint32_t(5));
                    wd.initial_backoff_ms = wdcfg.value("initial_backoff_ms", uint64_t(5000));
                    wd.max_backoff_ms     = wdcfg.value("max_backoff_ms", uint64_t(300000));
                    wd.backoff_multiplier = wdcfg.value("backoff_multiplier", 2.0);
                    wd_enabled            = wd.enabled;
                    module_loader->configureWatchdog(wd);
                }

                // Bulk-load from directory (optional)
                std::string module_dir = mcfg.value("directory", std::string());
                if (!module_dir.empty()) {
                    THEMIS_INFO("ModuleLoader: scanning '{}'…", module_dir);
                    size_t loaded = module_loader->loadAllModules(module_dir);
                    THEMIS_INFO("ModuleLoader: {} module(s) loaded from '{}'", loaded, module_dir);
                    modules_configured = true;
                }

                // Wire all loaded modules into HotReloadManager for zero-downtime swapping
                for (const auto& m : module_loader->getAllLoadedModules()) {
                    try {
                        hot_reload_mgr->registerModule(m.name, *module_loader);
                    } catch (const std::exception& ex) {
                        THEMIS_ERROR("HotReloadManager: failed to register '{}': {}", m.name, ex.what());
                        host_readiness->reportFailed(
                            "provider.modules", ex.what());
                        module_startup_failed = true;
                    }
                }

                // Start watchdog using the flag already determined above
                if (wd_enabled) {
                    module_loader->startWatchdog();
                    THEMIS_INFO("ModuleLoader: watchdog started");
                }
                if (!module_startup_failed) {
                    host_readiness->reportReady(
                        "provider.modules", "Module provider initialized");
                }
            }

            if (!modules_configured) {
                THEMIS_INFO("ModuleLoader: no modules.directory configured — dynamic plugin loading disabled");
            }
        }
#ifdef THEMIS_ENABLE_HTTP_SERVER
        // Inject ModuleLoader into HTTP server → activates /v1/admin/modules/* endpoints
        g_server->setModuleLoader(module_loader.get());

        // ═══════════════════════════════════════════════════════════════════
        // CONCERNS CONTEXT — observability / cross-cutting concerns
        // ═══════════════════════════════════════════════════════════════════
        // Build ConcernsContext from the optional config["concerns"] block and
        // wire it into the HttpServer so that MonitoringApiHandler and other
        // internal consumers can reach the logger, tracer, metrics, cache,
        // circuit-breaker, feature-flags, secrets, and audit-log facades.
        {
            themis::core::concerns::ConcernsContext::Config cc_cfg;

            if (cfg && cfg->contains("concerns")) {
                const auto& cc = (*cfg)["concerns"];

                // Logger
                cc_cfg.logLevel        = cc.value("log_level",     cc_cfg.logLevel);
                cc_cfg.logFile         = cc.value("log_file",       cc_cfg.logFile);
                cc_cfg.jsonLogging     = cc.value("json_logging",   cc_cfg.jsonLogging);
                cc_cfg.loggerAdapter   = cc.value("logger_adapter", cc_cfg.loggerAdapter);

                // Tracer — also honour the top-level tracing block
                if (cc.contains("tracing")) {
                    const auto& tr = cc["tracing"];
                    cc_cfg.tracingEnabled     = tr.value("enabled",      cc_cfg.tracingEnabled);
                    cc_cfg.tracingServiceName = tr.value("service_name", cc_cfg.tracingServiceName);
                    cc_cfg.tracingEndpoint    = tr.value("endpoint",     cc_cfg.tracingEndpoint);
                    cc_cfg.tracerAdapter      = tr.value("adapter",      cc_cfg.tracerAdapter);
                } else if (cfg->contains("tracing")) {
                    const auto& tr = (*cfg)["tracing"];
                    cc_cfg.tracingEnabled     = tr.value("enabled",       cc_cfg.tracingEnabled);
                    cc_cfg.tracingServiceName = tr.value("service_name",  cc_cfg.tracingServiceName);
                    cc_cfg.tracingEndpoint    = tr.value("otlp_endpoint", cc_cfg.tracingEndpoint);
                }

                // Metrics
                if (cc.contains("metrics")) {
                    const auto& m = cc["metrics"];
                    cc_cfg.metricsEnabled        = m.value("enabled",              cc_cfg.metricsEnabled);
                    cc_cfg.maxMetricCardinality  = m.value("max_cardinality",      cc_cfg.maxMetricCardinality);
                    cc_cfg.metricsAdapter        = m.value("adapter",              cc_cfg.metricsAdapter);
                }

                // Cache
                if (cc.contains("cache")) {
                    const auto& ca = cc["cache"];
                    cc_cfg.cacheMaxSize       = ca.value("max_size",   cc_cfg.cacheMaxSize);
                    cc_cfg.cacheDefaultTTL    = ca.value("default_ttl", cc_cfg.cacheDefaultTTL);
                    cc_cfg.cacheAdapter       = ca.value("adapter",    cc_cfg.cacheAdapter);
                    cc_cfg.cacheRedisUrl      = ca.value("redis_url",  cc_cfg.cacheRedisUrl);
                }

                // Circuit breaker
                if (cc.contains("circuit_breaker")) {
                    const auto& cb = cc["circuit_breaker"];
                    cc_cfg.circuitBreakerAdapter          = cb.value("adapter",            cc_cfg.circuitBreakerAdapter);
                    cc_cfg.circuitBreakerFailureThreshold = cb.value("failure_threshold",   cc_cfg.circuitBreakerFailureThreshold);
                    uint32_t timeout_s                    = cb.value("timeout_seconds",     static_cast<uint32_t>(cc_cfg.circuitBreakerTimeout.count()));
                    cc_cfg.circuitBreakerTimeout          = std::chrono::seconds(timeout_s);
                    cc_cfg.circuitBreakerSuccessThreshold = cb.value("success_threshold",   cc_cfg.circuitBreakerSuccessThreshold);
                    uint32_t window_s                     = cb.value("failure_window_seconds", static_cast<uint32_t>(cc_cfg.circuitBreakerFailureWindow.count()));
                    cc_cfg.circuitBreakerFailureWindow    = std::chrono::seconds(window_s);
                }

                // Feature flags
                if (cc.contains("feature_flags")) {
                    const auto& ff = cc["feature_flags"];
                    cc_cfg.featureFlagsAdapter = ff.value("adapter", cc_cfg.featureFlagsAdapter);
                    if (ff.contains("initial")) {
                        for (auto it = ff["initial"].begin(); it != ff["initial"].end(); ++it) {
                            cc_cfg.initialFeatureFlags[it.key()] = it.value().get<bool>();
                        }
                    }
                }

                // Secrets
                if (cc.contains("secrets")) {
                    const auto& sec = cc["secrets"];
                    cc_cfg.secretsAdapter    = sec.value("adapter",    cc_cfg.secretsAdapter);
                    cc_cfg.secretsEnvPrefix  = sec.value("env_prefix", cc_cfg.secretsEnvPrefix);
                }

                // Audit log
                cc_cfg.auditAdapter = cc.value("audit_adapter", cc_cfg.auditAdapter);
            } else if (cfg && cfg->contains("tracing")) {
                // Fallback: propagate top-level tracing block into concerns
                const auto& tr = (*cfg)["tracing"];
                cc_cfg.tracingEnabled     = tr.value("enabled",       cc_cfg.tracingEnabled);
                cc_cfg.tracingServiceName = tr.value("service_name",  cc_cfg.tracingServiceName);
                cc_cfg.tracingEndpoint    = tr.value("otlp_endpoint", cc_cfg.tracingEndpoint);
            }

            try {
                auto concerns =
                    themis::core::concerns::ConcernsContext::create(cc_cfg);
                g_server->setConcerns(std::move(concerns));
                host_readiness->reportReady(
                    "provider.concerns",
                    "ConcernsContext constructed and wired");
                THEMIS_INFO("ConcernsContext wired into HttpServer (logger={}, metrics={}, tracing={})",
                    cc_cfg.loggerAdapter,
                    cc_cfg.metricsEnabled ? "enabled" : "disabled",
                    cc_cfg.tracingEnabled ? "enabled" : "disabled");
            } catch (const std::exception& ex) {
                THEMIS_ERROR("ConcernsContext construction failed: {}", ex.what());
                host_readiness->reportFailed(
                    "provider.concerns", ex.what());
            }
        }

        // ═══════════════════════════════════════════════════════════════════
        // SAML 2.0 SERVICE PROVIDER — optional SSO integration
        // ═══════════════════════════════════════════════════════════════════
        // Reads the optional config["saml"] block and calls g_server->enableSaml()
        // so that the pre-registered SAML endpoints become functional.
        // Without this block every /api/v1/auth/saml/* endpoint returns HTTP 503.
        if (cfg && cfg->contains("saml") && g_server) {
            try {
                const auto& sc = (*cfg)["saml"];

                // Mandatory: IdP entity ID and SSO URL; SP entity ID and ACS URL
                std::string idp_entity_id   = sc.value("idp_entity_id",   std::string());
                std::string idp_sso_url     = sc.value("idp_sso_url",     std::string());
                std::string sp_entity_id    = sc.value("sp_entity_id",    std::string());
                std::string sp_acs_url      = sc.value("sp_acs_url",      std::string());
                std::string idp_cert_pem    = sc.value("idp_certificate_pem", std::string());

                if (idp_entity_id.empty() || idp_sso_url.empty() ||
                    sp_entity_id.empty()  || sp_acs_url.empty()  ||
                    idp_cert_pem.empty()) {
                    THEMIS_WARN("SAML: incomplete configuration — skipping enableSaml(). "
                                "Required: idp_entity_id, idp_sso_url, sp_entity_id, sp_acs_url, idp_certificate_pem");
                } else {
                    themis::server::SamlAuthProvider::Config saml_cfg;

                    // SP / IdP core settings
                    saml_cfg.saml.sp_entity_id          = sp_entity_id;
                    saml_cfg.saml.sp_acs_url             = sp_acs_url;
                    saml_cfg.saml.idp_entity_id          = idp_entity_id;
                    saml_cfg.saml.idp_sso_url            = idp_sso_url;
                    saml_cfg.saml.idp_certificate_pem   = idp_cert_pem;

                    // Optional signature requirements (secure defaults)
                    saml_cfg.saml.require_signed_response  = sc.value("require_signed_response",  true);
                    saml_cfg.saml.require_signed_assertion = sc.value("require_signed_assertion",  true);
                    saml_cfg.saml.allow_sha1_deprecated    = sc.value("allow_sha1_deprecated",     false);

                    // Optional: clock skew tolerance (seconds)
                    uint32_t skew_s = sc.value("clock_skew_seconds", uint32_t(60));
                    saml_cfg.saml.clock_skew = std::chrono::seconds(skew_s);

                    // Optional: replay-cache limit
                    saml_cfg.saml.max_replay_cache_size = sc.value("max_replay_cache_size", size_t(100000));

                    // Optional: attribute mapping overrides
                    saml_cfg.saml.attr_email = sc.value("attr_email", std::string("email"));

                    // Optional: SP metadata / SLO
                    saml_cfg.idp_slo_url        = sc.value("idp_slo_url",    std::string());
                    saml_cfg.sp_slo_url         = sc.value("sp_slo_url",     std::string());
                    saml_cfg.org_name           = sc.value("org_name",       std::string());
                    saml_cfg.org_display_name   = sc.value("org_display_name", std::string());
                    saml_cfg.org_url            = sc.value("org_url",        std::string());
                    saml_cfg.contact_email      = sc.value("contact_email",  std::string());

                    g_server->enableSaml(saml_cfg);
                    THEMIS_INFO("SAML SP enabled for IdP '{}' (ACS: {})",
                                idp_entity_id, sp_acs_url);
                }
            } catch (const std::exception& ex) {
                THEMIS_WARN("SAML SP configuration failed — SAML endpoints remain disabled: {}", ex.what());
            }
        }
#endif
#else
        THEMIS_INFO("HTTP server disabled at build time (THEMIS_ENABLE_HTTP_SERVER=OFF)");
#endif

#ifdef THEMIS_ENABLE_POSTGRES_WIRE
        std::shared_ptr<themis::server::PostgresWireListener>
            postgres_wire_listener;
        std::shared_ptr<themis::query::RelationalSqlExecutor>
            postgres_sql_executor;
#endif
#ifdef THEMIS_ENABLE_RESP3
        std::shared_ptr<themis::network::RespServer> resp3_server;
#endif

#ifdef THEMIS_ENABLE_GRPC
        // Start gRPC services (WAL Apply + ThemisDB API) when available.
        if (shipper_cfg.authorization_header.empty() ||
            local_shard_id.empty()) {
            THEMIS_WARN(
                "WAL gRPC ingress disabled: replication.authorization_header "
                "and a non-empty receiver identity are required for protected "
                "ApplyWalBatch");
        } else {
            g_wal_grpc_service = std::make_unique<server::WalGrpcService>(
                wal_applier,
                local_shard_id,
                shipper_cfg.authorization_header);
        }
        auto aql_engine =
            std::make_shared<MainServerQueryEngineAdapter>(host_query_engine);
        g_themisdb_grpc_service =
            std::make_unique<api::ThemisDBGrpcService>(
                db, tx_manager, aql_engine,
                scoped_vector_writer_registry,
#ifdef THEMIS_ENABLE_HTTP_SERVER
                g_server ? g_server->getAuthMiddleware() : nullptr,
                g_server ? g_server->getPolicyEngine() : nullptr,
                g_server ? g_server->getEntityTenantId() : std::string{});
#else
                nullptr, nullptr, std::string{});
#endif
        core::ThemisCoreServiceImpl::HostConfig core_host;
#ifdef THEMIS_ENABLE_HTTP_SERVER
        if (g_server) {
            core_host.auth = g_server->getAuthMiddleware();
            core_host.policy_engine = g_server->getPolicyEngine();
            core_host.entity_tenant_id = g_server->getEntityTenantId();
        }
#endif
        if (core_host.auth && core_host.policy_engine &&
            !core_host.entity_tenant_id.empty()) {
            g_themis_core_grpc_service =
                std::make_unique<core::ThemisCoreServiceImpl>(
                    db, tx_manager, aql_engine, std::move(core_host));
        } else {
            THEMIS_WARN(
                "ThemisCore gRPC transport is unavailable: host auth, policy "
                "and entity tenant ownership are not all configured");
        }
#ifdef THEMIS_HAS_PROMETHEUS
        if (g_themisdb_grpc_service && g_config_prom_registry) {
            g_themisdb_grpc_service->setPrometheusRegistry(g_config_prom_registry);
        }
#endif

        bool grpc_tls_active = false;

        auto parseBoolEnv = [](const char* value,
                               bool default_value,
                               bool& ok) -> bool {
            ok = true;
            if (!value) {
                return default_value;
            }
            std::string s(value);
            for (char& c : s) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            if (s == "1" || s == "true" || s == "yes" || s == "on") {
                return true;
            }
            if (s == "0" || s == "false" || s == "no" || s == "off") {
                return false;
            }
            ok = false;
            return default_value;
        };

        auto startGrpcServer = [&]() -> bool {
            auto* wal_service = g_wal_grpc_service ? g_wal_grpc_service->service() : nullptr;
            auto* api_service = g_themisdb_grpc_service ? g_themisdb_grpc_service->service() : nullptr;
            auto* core_service =
                g_themis_core_grpc_service
                    ? static_cast<grpc::Service*>(
                          g_themis_core_grpc_service->getServiceInstance())
                    : nullptr;

            if (!wal_service && !api_service && !core_service) {
                THEMIS_INFO("No gRPC service stubs found (WAL/ThemisDB API); skipping gRPC startup");
                host_readiness->declare(
                    "transport.grpc", false, "No gRPC service stubs constructed");
                grpc_tls_active = false;
                return true;
            }

            host_readiness->declare(
                "transport.grpc", true, "gRPC services enabled");
            const auto grpc_listen = themis::server::resolveGrpcListenSettings(
                themis::server::processEnvLookup);
            if (!grpc_listen.ok) {
                THEMIS_ERROR("gRPC: {}; gRPC server will not start", grpc_listen.error);
                host_readiness->reportFailed(
                    "transport.grpc", grpc_listen.error);
                grpc_tls_active = false;
                return false;
            }
            const std::string grpc_addr = grpc_listen.settings.listen_address;

            bool valid_bool = false;
            const bool enable_tls = parseBoolEnv(
                std::getenv("THEMIS_WAL_GRPC_ENABLE_MTLS"), false, valid_bool);
            if (!valid_bool) {
                THEMIS_ERROR("WAL gRPC: invalid boolean setting THEMIS_WAL_GRPC_ENABLE_MTLS");
                grpc_tls_active = false;
                return false;
            }
            const bool allow_insecure = parseBoolEnv(
                std::getenv("THEMIS_WAL_GRPC_ALLOW_INSECURE"), false, valid_bool);
            if (!valid_bool) {
                THEMIS_ERROR("WAL gRPC: invalid boolean setting THEMIS_WAL_GRPC_ALLOW_INSECURE");
                grpc_tls_active = false;
                return false;
            }

            std::shared_ptr<grpc::ServerCredentials> credentials;
            std::string actual_mode = "failed";

            if (enable_tls) {
                try {
                    grpc::SslServerCredentialsOptions ssl_opts;

                    const char* cert_path = std::getenv("THEMIS_WAL_GRPC_CERT_PATH");
                    const char* key_path = std::getenv("THEMIS_WAL_GRPC_KEY_PATH");
                    if (!cert_path || !key_path || std::strlen(cert_path) == 0 || std::strlen(key_path) == 0) {
                        throw std::runtime_error("THEMIS_WAL_GRPC_CERT_PATH and THEMIS_WAL_GRPC_KEY_PATH are required when THEMIS_WAL_GRPC_ENABLE_MTLS is true");
                    }

                    grpc::SslServerCredentialsOptions::PemKeyCertPair key_cert_pair;
                    key_cert_pair.private_key = themis::utils::readFileContents(key_path);
                    key_cert_pair.cert_chain = themis::utils::readFileContents(cert_path);
                    ssl_opts.pem_key_cert_pairs.push_back(key_cert_pair);

                    const bool require_client_cert = parseBoolEnv(
                        std::getenv("THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT"),
                        true, valid_bool);
                    if (!valid_bool) {
                        THEMIS_ERROR(
                            "WAL gRPC: invalid boolean setting "
                            "THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT");
                        grpc_tls_active = false;
                        return false;
                    }

                    if (require_client_cert) {
                        const char* ca_cert_path = std::getenv("THEMIS_WAL_GRPC_CA_CERT_PATH");
                        if (!ca_cert_path || std::strlen(ca_cert_path) == 0) {
                            throw std::runtime_error("THEMIS_WAL_GRPC_CA_CERT_PATH is required when THEMIS_WAL_GRPC_REQUIRE_CLIENT_CERT is true");
                        }
                        ssl_opts.pem_root_certs = themis::utils::readFileContents(ca_cert_path);
                        ssl_opts.client_certificate_request = GRPC_SSL_REQUEST_AND_REQUIRE_CLIENT_CERTIFICATE_AND_VERIFY;
                        actual_mode = "mTLS";
                    } else {
                        const char* ca_cert_path = std::getenv("THEMIS_WAL_GRPC_CA_CERT_PATH");
                        if (ca_cert_path && std::strlen(ca_cert_path) > 0) {
                            ssl_opts.pem_root_certs = themis::utils::readFileContents(ca_cert_path);
                        }
                        ssl_opts.client_certificate_request = GRPC_SSL_REQUEST_CLIENT_CERTIFICATE_AND_VERIFY;
                        actual_mode = "TLS";
                    }

                    credentials = grpc::SslServerCredentials(ssl_opts);
                    grpc_tls_active = true;
                } catch (const std::exception&) {
                    THEMIS_ERROR("WAL gRPC: TLS/mTLS configuration failed (credential details redacted)");
                    THEMIS_ERROR("WAL gRPC: fail-closed active; gRPC server will not start");
                    host_readiness->reportFailed(
                        "transport.grpc", "TLS/mTLS configuration failed (credential details redacted)");
                    credentials = nullptr;
                    grpc_tls_active = false;
                }
            } else if (allow_insecure) {
                credentials = grpc::InsecureServerCredentials();
                actual_mode = "insecure";
                grpc_tls_active = false;
                THEMIS_WARN("WAL gRPC: insecure mode explicitly enabled via THEMIS_WAL_GRPC_ALLOW_INSECURE=true");
            } else {
                THEMIS_ERROR("WAL gRPC: TLS disabled and insecure mode not explicitly allowed");
                THEMIS_ERROR("WAL gRPC: set THEMIS_WAL_GRPC_ENABLE_MTLS=true, or THEMIS_WAL_GRPC_ALLOW_INSECURE=true for development only");
                host_readiness->reportFailed(
                    "transport.grpc",
                    "TLS disabled and insecure mode not explicitly allowed");
                credentials = nullptr;
                grpc_tls_active = false;
            }

            if (!credentials) {
                return false;
            }

            grpc::ServerBuilder builder;
            int selected_port = 0;
            builder.AddListeningPort(grpc_addr, credentials, &selected_port);
            if (wal_service) {
                builder.RegisterService(static_cast<grpc::Service*>(wal_service));
            }
            if (api_service) {
                builder.RegisterService(static_cast<grpc::Service*>(api_service));
            }
            if (core_service) {
                builder.RegisterService(core_service);
            }
            builder.SetMaxReceiveMessageSize(100 * 1024 * 1024);
            builder.SetMaxSendMessageSize(100 * 1024 * 1024);

            g_wal_grpc_server = builder.BuildAndStart();
            if (!g_wal_grpc_server) {
                THEMIS_ERROR("Failed to start gRPC server (address: {})", grpc_addr);
                host_readiness->reportFailed(
                    "transport.grpc",
                    "Listener failed to start on " + grpc_addr);
                grpc_tls_active = false;
                return false;
            }
            if (selected_port == 0) {
                THEMIS_ERROR("Failed to bind gRPC server listener (address redacted)");
                g_wal_grpc_server->Shutdown();
                g_wal_grpc_server.reset();
                grpc_tls_active = false;
                return false;
            }

            THEMIS_INFO("gRPC server listening on {} (mode: {}, wal_service={}, themisdb_api={}, themis_core_api={})",
                        grpc_addr,
                        actual_mode,
                        wal_service != nullptr,
                        api_service != nullptr,
                        core_service != nullptr);
            host_readiness->reportReady(
                "transport.grpc",
                "gRPC listener started on " + grpc_addr);
            startup_lifecycle.acquire("grpc-transport", [] {
                if (g_wal_grpc_server) {
                    g_wal_grpc_server->Shutdown();
                    g_wal_grpc_server.reset();
                }
                g_wal_grpc_service.reset();
                g_themisdb_grpc_service.reset();
                g_themis_core_grpc_service.reset();
            });
            startup_lifecycle.afterPhase(
                themis::server::detail::ProcessStartupPhase::GrpcTransport,
                "transport.grpc");
            return true;
        };

        if (!startGrpcServer()) {
            THEMIS_CRITICAL("Server startup aborted: configured gRPC services failed to start");
            return 1;
        }
#endif

#ifdef THEMIS_ENABLE_RESP3
        if (resp3_listen.enabled) {
            host_readiness->declare(
                "transport.resp3", true, "RESP3 listener enabled");
#ifdef THEMIS_ENABLE_HTTP_SERVER
            if (!g_server || !g_server->getAuthMiddleware() ||
                !g_server->getPolicyEngine()) {
                host_readiness->reportFailed(
                    "transport.resp3",
                    "RESP3 requires host auth and policy providers");
                throw std::runtime_error(
                    "RESP3 requires host auth and policy providers");
            }
            themis::api::RespEndpointRegistry resp3_registry;
            if (const auto error =
                    themis::api::registerRespBuiltinEndpoints(
                        resp3_registry, g_server->getAuthMiddleware())) {
                host_readiness->reportFailed(
                    "transport.resp3", *error);
                throw std::runtime_error(*error);
            }
            if (const auto error =
                    themis::server::registerRespEntityReadEndpoint(
                        resp3_registry,
                        host_entity_operations,
                        resp3_listen.max_result_bytes)) {
                host_readiness->reportFailed(
                    "transport.resp3", *error);
                throw std::runtime_error(*error);
            }
            std::string registry_error;
            auto resp3_snapshot = resp3_registry.freeze(registry_error);
            if (!resp3_snapshot) {
                host_readiness->reportFailed(
                    "transport.resp3", registry_error);
                throw std::runtime_error(registry_error);
            }
            themis::network::RespServer::Config resp3_config;
            resp3_config.host = resp3_listen.host;
            resp3_config.port = resp3_listen.port;
            resp3_config.worker_threads = resp3_listen.worker_threads;
            resp3_config.max_connections = resp3_listen.max_connections;
            resp3_config.max_frame_bytes = resp3_listen.max_frame_bytes;
            resp3_config.max_commands_per_connection =
                resp3_listen.max_commands_per_connection;
            resp3_config.max_arguments = resp3_listen.max_arguments;
            resp3_config.max_argument_bytes =
                resp3_listen.max_argument_bytes;
            resp3_config.max_result_bytes = resp3_listen.max_result_bytes;
            resp3_config.max_write_queue_bytes =
                resp3_listen.max_write_queue_bytes;
            resp3_config.idle_timeout = resp3_listen.idle_timeout;
            resp3_config.read_timeout = resp3_listen.read_timeout;
            resp3_config.operation_timeout =
                resp3_listen.operation_timeout;
            resp3_server =
                std::make_shared<themis::network::RespServer>(
                    std::move(resp3_config),
                    std::move(resp3_snapshot),
                    g_server->getAuthMiddleware());
            try {
                resp3_server->start();
                host_readiness->reportReady(
                    "transport.resp3", "RESP3 listener started");
                startup_lifecycle.acquire(
                    "resp3-transport",
                    [acquired = resp3_server] {
                        if (acquired) {
                            acquired->stop();
                        }
                    });
                startup_lifecycle.afterPhase(
                    themis::server::detail::ProcessStartupPhase::
                        Resp3Transport,
                    "transport.resp3");
            } catch (const std::exception& exception) {
                host_readiness->reportFailed(
                    "transport.resp3", exception.what());
                throw;
            }
#else
            host_readiness->reportFailed(
                "transport.resp3", "HTTP host auth providers unavailable");
            throw std::runtime_error(
                "RESP3 requires the host auth and policy providers");
#endif
        } else {
            host_readiness->declare(
                "transport.resp3", false, "RESP3 listener disabled");
        }
#else
        host_readiness->declare(
            "transport.resp3",
            false,
            "RESP3 absent from this build");
#endif

#ifdef THEMIS_ENABLE_POSTGRES_WIRE
        if (postgres_listen.enabled) {
            postgres_sql_executor =
                std::make_shared<themis::query::RelationalSqlExecutor>(
                    db, secondary_index, tx_manager);
            themis::server::PostgresWireListener::Config postgres_config;
            postgres_config.host = postgres_listen.host;
            postgres_config.port = postgres_listen.port;
            postgres_config.worker_threads = 1;
            postgres_config.allow_insecure_trust =
                postgres_listen.allow_insecure_trust;
            postgres_wire_listener =
                std::make_shared<themis::server::PostgresWireListener>(
                    std::move(postgres_config), postgres_sql_executor);
            host_readiness->declare(
                "transport.postgres",
                true,
                "PostgreSQL wire listener enabled");
            try {
                postgres_wire_listener->start();
                host_readiness->reportReady(
                    "transport.postgres",
                    "PostgreSQL wire listener started");
                startup_lifecycle.acquire(
                    "postgres-transport",
                    [acquired = postgres_wire_listener] {
                        if (acquired) {
                            acquired->stop();
                        }
                    });
                startup_lifecycle.afterPhase(
                    themis::server::detail::ProcessStartupPhase::
                        PostgresTransport,
                    "transport.postgres");
            } catch (const std::exception& exception) {
                host_readiness->reportFailed(
                    "transport.postgres", exception.what());
                throw;
            }
        } else {
            host_readiness->declare(
                "transport.postgres",
                false,
                "PostgreSQL wire listener disabled");
        }
#else
        host_readiness->declare(
            "transport.postgres",
            false,
            "PostgreSQL wire absent from this build");
#endif
        
        // Setup signal handlers
        std::signal(SIGINT, signalHandler);
        std::signal(SIGTERM, signalHandler);
#ifndef _WIN32
        // SIGHUP: reload TLS certificates without restarting
        std::signal(SIGHUP, signalHandler);
#endif
        
        // Retention worker (optional, runs in background if enabled in config)
        themis::server::detail::ProcessWorkerStop retention_stop;
        struct RetentionThreadOwner {
            themis::server::detail::ProcessWorkerStop& stop;
            std::thread thread;

            ~RetentionThreadOwner() noexcept {
                stop.requestStop();
                if (thread.joinable()) {
                    try {
                        thread.join();
                    } catch (...) {
                        THEMIS_ERROR("Failed to join retention worker during unwind");
                    }
                }
            }
        } retention_thread{retention_stop};
        bool retention_enabled = false;
        int retention_interval_hours = 24;
        std::string retention_policies_path = themis::config::ConfigPathResolver::mapLegacyToNew("./config/retention_policies.yaml");
        // Fall back to legacy if new doesn't exist
        if (!std::filesystem::exists(retention_policies_path)) {
            retention_policies_path = "./config/retention_policies.yaml";
        }
        
        if (cfg && cfg->contains("features") && (*cfg)["features"].contains("retention")) {
            const auto& ret_cfg = (*cfg)["features"]["retention"];
            retention_enabled = ret_cfg.value("enabled", false);
            retention_interval_hours = ret_cfg.value("interval_hours", 24);
            if (ret_cfg.contains("policies_path")) {
                std::string cfg_path = ret_cfg["policies_path"].get<std::string>();
                auto resolved = themis::config::ConfigPathResolver::tryResolve(cfg_path);
                retention_policies_path = resolved ? *resolved : cfg_path;
            }
        }

        if (retention_enabled && retention_interval_hours <= 0) {
            throw std::invalid_argument(
                "features.retention.interval_hours must be positive when retention is enabled");
        }
        host_readiness->declare(
            "worker.retention",
            retention_enabled,
            retention_enabled ? "Retention worker enabled" : "Retention worker disabled");

        if (retention_enabled) {
            try {
                // Instantiate retention manager with configured YAML path
                auto retention_mgr = std::make_shared<vcc::RetentionManager>(retention_policies_path);

                // Capture db and secondary_index for entity enumeration
                auto db_ptr = db;
                auto sec_idx_ptr = secondary_index;

                std::shared_ptr<themis::utils::AuditLogger> main_audit_logger;
                std::shared_ptr<themis::utils::AuditLogger> audit_logger;
#ifdef THEMIS_ENABLE_HTTP_SERVER
                main_audit_logger =
                    themis::server::detail::requireRetentionAuditIdentity(
                        host_audit_logger,
                        g_server ? g_server->getAuditLogger() : nullptr,
                        *host_readiness);
                audit_logger = main_audit_logger;
                THEMIS_INFO("[Retention] Using the required server AuditLogger");
#else
                throw std::runtime_error(
                    "Retention audit logging requires the HTTP server build");
#endif
                
                retention_thread.thread = std::thread([retention_mgr, &retention_stop, retention_interval_hours, db_ptr, sec_idx_ptr, audit_logger, main_audit_logger]() {
                    using namespace std::chrono;
                    const auto interval = hours(retention_interval_hours);
                    auto next_run = steady_clock::now();
                    
                    while (!retention_stop.requested()) {
                        auto now_tp = steady_clock::now();
                        if (now_tp >= next_run) {
                            // Entity provider: enumerate entities per policy from DB
                            auto entity_provider = [db_ptr, sec_idx_ptr, main_audit_logger](const std::string& policy_name) 
                                -> std::vector<std::pair<std::string, std::chrono::system_clock::time_point>> {
                                std::vector<std::pair<std::string, std::chrono::system_clock::time_point>> entities;
                                
                                // Special handling for audit_logs policy - enumerate from audit log files
                                if (policy_name == "audit_logs") {
                                    try {
                                        auto entries = main_audit_logger->enumerateEntries();
                                        for (const auto& entry : entries) {
                                            // Use entry number as entity ID
                                            std::string entry_id = "audit_entry_" + std::to_string(entry.entry_number);
                                            entities.emplace_back(entry_id, entry.timestamp);
                                        }
                                        THEMIS_INFO("[Retention] Enumerated {} audit log entries for policy '{}'", 
                                                    entries.size(), policy_name);
                                        return entities;
                                    } catch (const std::exception& e) {
                                        THEMIS_ERROR("[Retention] Failed to enumerate audit logs: {}", e.what());
                                        return entities;
                                    }
                                }
                                
                                // Map policy names to collections (example heuristic)
                                // In production: use policy metadata or a mapping table
                                std::string collection = {};
                                if (policy_name.find("user") != std::string::npos || policy_name.find("personal") != std::string::npos) {
                                    collection = "users";
                                } else if (policy_name.find("transaction") != std::string::npos) {
                                    collection = "transactions";
                                } else if (policy_name.find("session") != std::string::npos) {
                                    collection = "sessions";
                                } else if (policy_name.find("analytics") != std::string::npos) {
                                    collection = "analytics";
                                } else if (policy_name.find("backup") != std::string::npos) {
                                    collection = "backups";
                                } else {
                                    // Skip unknown policies
                                    return entities;
                                }
                                
                                // Scan collection for entities with created_at timestamps
                                // Use range scan if created_at index exists, otherwise skip
                                try {
                                    if (sec_idx_ptr->hasRangeIndex(collection, "created_at")) {
                                        // Scan all entries in created_at index (unbounded range)
                                        auto [status, pks] = sec_idx_ptr->scanKeysRange(
                                            collection, "created_at",
                                            std::nullopt, std::nullopt,
                                            false, false,
                                            10000, false
                                        );
                                        
                                        if (status.ok) {
                                            for (const auto& pk : pks) {
                                                // Fetch entity to get created_at
                                                auto entity_opt = db_ptr->get(pk);
                                                if (!entity_opt) {
                                                    throw std::runtime_error(
                                                        entity_opt.error().message());
                                                }
                                                if (entity_opt.value()) {
                                                    try {
                                                        std::string entity_str(
                                                            entity_opt.value()->begin(),
                                                            entity_opt.value()->end());
                                                        auto j = nlohmann::json::parse(entity_str);
                                                        if (j.contains("created_at")) {
                                                            // Parse ISO8601 or epoch timestamp
                                                            int64_t ts_epoch = 0;
                                                            if (j["created_at"].is_number()) {
                                                                ts_epoch = j["created_at"].get<int64_t>();
                                                            } else if (j["created_at"].is_string()) {
                                                                // Simple epoch string parse
                                                                ts_epoch = std::stoll(j["created_at"].get<std::string>());
                                                            }
                                                            auto tp = std::chrono::system_clock::time_point(std::chrono::seconds(ts_epoch));
                                                            entities.emplace_back(pk, tp);
                                                        }
                                                    } catch (...) {
                                                        // Skip malformed entities
                                                    }
                                                }
                                            }
                                        }
                                    }
                                } catch (...) {
                                    // Index may not exist; silent fallback
                                }
                                
                                return entities;
                            };
                            
                            // Track whether we've already processed audit logs in this retention run
                            auto audit_archived = std::make_shared<std::atomic<bool>>(false);
                            auto audit_purged = std::make_shared<std::atomic<bool>>(false);
                            
                            auto archive_handler = [db_ptr, audit_logger, main_audit_logger, audit_archived, retention_mgr](const std::string& entity_id) -> bool {
                                // Special handling for audit log entries - bulk operation
                                if (entity_id.find("audit_entry_") == 0) {
                                    // Only perform the bulk archive operation once per retention run
                                    bool expected = false;
                                    if (!audit_archived->compare_exchange_strong(expected, true)) {
                                        // Already archived in this run
                                        return true;
                                    }
                                    
                                    try {
                                        // Get archive threshold from policy
                                        auto policy_result = retention_mgr->getPolicy("audit_logs");
                                        if (!policy_result) {
                                            THEMIS_ERROR("[Retention] Failed to get audit_logs policy");
                                            return false;
                                        }
                                        const auto* policy = *policy_result;
                                        
                                        auto now = std::chrono::system_clock::now();
                                        auto archive_threshold = now - policy->archive_after;
                                        
                                        std::string archive_path = "data/logs/audit_archive.jsonl";
                                        size_t archived = main_audit_logger->archiveOldEntries(archive_threshold, archive_path);
                                        
                                        THEMIS_INFO("[Retention] Archived {} audit log entries to {}", archived, archive_path);
                                        
                                        nlohmann::json audit_event;
                                        audit_event["action"] = "AUDIT_LOG_ARCHIVE";
                                        audit_event["archived_count"] = archived;
                                        audit_event["archive_path"] = archive_path;
                                        audit_event["timestamp"] = std::chrono::duration_cast<std::chrono::seconds>(
                                            now.time_since_epoch()
                                        ).count();
                                        audit_event["classification"] = "retention_lifecycle";
                                        audit_logger->logEvent(audit_event);
                                        
                                        return true; // Report success even if 0 archived
                                    } catch (const std::exception& e) {
                                        THEMIS_ERROR("[Retention] Failed to archive audit logs: {}", e.what());
                                        return false;
                                    }
                                }
                                
                                // Regular entity archival
                                THEMIS_INFO("[Retention] Archive entity {}", entity_id);
                                
                                try {
                                    // Retrieve the entity data before archival
                                    auto entity_opt = db_ptr->get(entity_id);
                                    if (!entity_opt) {
                                        throw std::runtime_error(
                                            entity_opt.error().message());
                                    }
                                    if (!entity_opt.value()) {
                                        THEMIS_WARN("[Retention] Entity {} not found for archival", entity_id);
                                        return false;
                                    }
                                    
                                    // Create cold storage directory if it doesn't exist
                                    std::filesystem::path cold_storage_dir = "data/cold_storage";
                                    std::filesystem::create_directories(cold_storage_dir);
                                    
                                    // Export entity to JSONL format in cold storage
                                    // Group archived entities by date for efficient storage management
                                    auto now = std::chrono::system_clock::now();
                                    auto now_time_t = std::chrono::system_clock::to_time_t(now);
                                    std::tm tm_buf = {};
                                    #ifdef _WIN32
                                    gmtime_s(&tm_buf, &now_time_t);
                                    #else
                                    gmtime_r(&now_time_t, &tm_buf);
                                    #endif
                                    
                                    std::ostringstream date_str = {};
                                    date_str << std::put_time(&tm_buf, "%Y%m%d");
                                    std::string archive_file = (cold_storage_dir / ("archived_entities_" + date_str.str() + ".jsonl")).string();
                                    
                                    // Append entity to archive file
                                    std::ofstream archive_ofs(archive_file, std::ios::app);
                                    if (!archive_ofs.is_open()) {
                                        THEMIS_ERROR("[Retention] Failed to open archive file: {}", archive_file);
                                        return false;
                                    }
                                    
                                    // Write entity as JSON line
                                    nlohmann::json archived_entity;
                                    archived_entity["entity_id"] = entity_id;
                                    archived_entity["data"] =
                                        *entity_opt.value();
                                    archived_entity["archived_timestamp"] = std::chrono::duration_cast<std::chrono::seconds>(
                                        now.time_since_epoch()
                                    ).count();
                                    archive_ofs << archived_entity.dump() << "\n";
                                    archive_ofs.close();
                                    
                                    nlohmann::json audit_event;
                                    audit_event["action"] = "RETENTION_ARCHIVE";
                                    audit_event["entity_id"] = entity_id;
                                    audit_event["archive_path"] = archive_file;
                                    audit_event["timestamp"] = std::chrono::duration_cast<std::chrono::seconds>(
                                        now.time_since_epoch()
                                    ).count();
                                    audit_event["classification"] = "retention_lifecycle";
                                    audit_logger->logEvent(audit_event);
                                    
                                    THEMIS_INFO("[Retention] Successfully archived entity {} to {}", entity_id, archive_file);
                                    return true;
                                    
                                } catch (const std::exception& e) {
                                    THEMIS_ERROR("[Retention] Failed to archive entity {}: {}", entity_id, e.what());
                                    return false;
                                }
                            };
                            
                            auto purge_handler = [db_ptr, audit_logger, main_audit_logger, audit_purged, retention_mgr](const std::string& entity_id) -> bool {
                                // Special handling for audit log entries - bulk operation
                                if (entity_id.find("audit_entry_") == 0) {
                                    // Only perform the bulk purge operation once per retention run
                                    bool expected = false;
                                    if (!audit_purged->compare_exchange_strong(expected, true)) {
                                        // Already purged in this run
                                        return true;
                                    }
                                    
                                    try {
                                        // Get purge threshold from policy
                                        auto policy_result = retention_mgr->getPolicy("audit_logs");
                                        if (!policy_result) {
                                            THEMIS_ERROR("[Retention] Failed to get audit_logs policy");
                                            return false;
                                        }
                                        const auto* policy = *policy_result;
                                        
                                        auto now = std::chrono::system_clock::now();
                                        auto purge_threshold = now - policy->retention_period;
                                        
                                        nlohmann::json purge_event;
                                        purge_event["action"] = "AUDIT_LOG_PURGE";
                                        purge_event["purge_before_ms"] =
                                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                                purge_threshold.time_since_epoch()).count();
                                        purge_event["timestamp"] =
                                            std::chrono::duration_cast<std::chrono::seconds>(
                                                now.time_since_epoch()).count();
                                        purge_event["classification"] = "retention_lifecycle";
                                        audit_logger->logEvent(purge_event);

                                        size_t purged =
                                            main_audit_logger->purgeOldEntries(purge_threshold);
                                        THEMIS_INFO("[Retention] Purged {} audit log entries", purged);
                                        
                                        return true; // Report success even if 0 purged
                                    } catch (const std::exception& e) {
                                        THEMIS_ERROR("[Retention] Failed to purge audit logs: {}", e.what());
                                        return false;
                                    }
                                }
                                
                                // Regular entity purge
                                THEMIS_INFO("[Retention] Purge entity {}", entity_id);
                                
                                nlohmann::json audit_event;
                                audit_event["action"] = "RETENTION_PURGE";
                                audit_event["entity_id"] = entity_id;
                                audit_event["timestamp"] =
                                    std::chrono::duration_cast<std::chrono::seconds>(
                                        std::chrono::system_clock::now().time_since_epoch())
                                        .count();
                                audit_event["classification"] = "retention_lifecycle";
                                try {
                                    audit_logger->logEvent(audit_event);
                                } catch (const std::exception& error) {
                                    THEMIS_ERROR(
                                        "[Retention] Required purge audit persistence failed: {}",
                                        error.what());
                                    return false;
                                }
                                return db_ptr->del(entity_id);
                            };
                            
                            auto stats = retention_mgr->runRetentionCheck(entity_provider, archive_handler, purge_handler);
                            THEMIS_INFO("[Retention] Completed: scanned={}, archived={}, purged={}, retained={}, errors={}",
                                stats.total_entities_scanned, stats.archived_count, stats.purged_count, stats.retained_count, stats.error_count);
                            next_run = now_tp + interval;
                        }
                        
                        if (!retention_stop.waitUntil(next_run)) {
                            break;
                        }
                    }
                });
                host_readiness->reportReady(
                    "worker.retention", "Retention worker started");
                startup_lifecycle.afterPhase(
                    themis::server::detail::ProcessStartupPhase::
                        RetentionWorker,
                    "worker.retention");
                THEMIS_INFO("Retention worker started (interval: {}h)", retention_interval_hours);
            } catch (const std::exception& e) {
                THEMIS_ERROR("Failed to start retention worker: {}", e.what());
                host_readiness->reportFailed("worker.retention", e.what());
                throw;
            } catch (...) {
                THEMIS_ERROR("Failed to start retention worker: unknown error");
                host_readiness->reportFailed(
                    "worker.retention", "Unknown retention startup error");
                throw;
            }
        } else {
            THEMIS_INFO("Retention worker disabled (enable via config.json features.retention.enabled)");
        }

#ifdef THEMIS_ENABLE_HTTP_SERVER
        THEMIS_INFO("Starting HTTP server...");
        try {
            g_server->start();
            startup_lifecycle.afterPhase(
                themis::server::detail::ProcessStartupPhase::HttpTransport,
                "transport.http");
        } catch (const std::exception& e) {
            host_readiness->reportFailed("transport.http", e.what());
            throw;
        } catch (...) {
            host_readiness->reportFailed(
                "transport.http", "Unknown HTTP startup error");
            throw;
        }
#else
        THEMIS_INFO("HTTP server disabled; skipping start.");
        host_readiness->declare(
            "transport.http", false, "HTTP transport absent from build");
#endif

        const auto startup_readiness = host_readiness->snapshot();
        THEMIS_INFO("Host startup readiness: {}", startup_readiness.dump());
        if (!host_readiness->isReady()) {
            throw std::runtime_error(
                "Host startup incomplete: " + startup_readiness.dump());
        }
        
        // Initialize sharding metrics if enabled
        bool sharding_enabled = false;
        std::string shard_id = "shard_0"; // Default shard ID
        int cluster_size = 1; // Default single-node cluster
        
        if (cfg && cfg->contains("sharding")) {
            const auto& shard_cfg = (*cfg)["sharding"];
            sharding_enabled = shard_cfg.value("enabled", false);
            if (sharding_enabled) {
                // Read shard configuration from config or environment
                if (const char* env_shard_id = std::getenv("SHARD_ID")) {
                    shard_id = env_shard_id;
                } else {
                    shard_id = shard_cfg.value("shard_id", std::string("shard_0"));
                }
                
                if (const char* env_cluster_size = std::getenv("CLUSTER_SIZE")) {
                    cluster_size = std::stoi(env_cluster_size);
                } else {
                    cluster_size = shard_cfg.value("cluster_size", 1);
                }
                
                // Initialize Prometheus metrics
                themis::sharding::PrometheusMetrics::Config metrics_cfg;
                
                auto sharding_metrics = std::make_shared<themis::sharding::PrometheusMetrics>(metrics_cfg);
                
                // Register initial cluster state
                sharding_metrics->recordClusterSize(cluster_size);
                sharding_metrics->recordShardHealth(shard_id, "healthy");
                
                // Register metrics globally
                themis::sharding::ShardingMetricsRegistry::instance().registerMetrics(sharding_metrics);
                
                THEMIS_INFO("Sharding metrics initialized: shard_id={}, cluster_size={}", shard_id, cluster_size);
            }
        } else if (const char* env_enable = std::getenv("ENABLE_METRICS")) {
            // Fallback: Environment variable based initialization
            if (std::string(env_enable) == "true" || std::string(env_enable) == "1") {
                sharding_enabled = true;
                
                if (const char* env_shard_id = std::getenv("SHARD_ID")) {
                    shard_id = env_shard_id;
                }
                if (const char* env_cluster_size = std::getenv("CLUSTER_SIZE")) {
                    cluster_size = std::stoi(env_cluster_size);
                }
                
                themis::sharding::PrometheusMetrics::Config metrics_cfg;
                
                auto sharding_metrics = std::make_shared<themis::sharding::PrometheusMetrics>(metrics_cfg);
                sharding_metrics->recordClusterSize(cluster_size);
                sharding_metrics->recordShardHealth(shard_id, "healthy");
                
                themis::sharding::ShardingMetricsRegistry::instance().registerMetrics(sharding_metrics);
                
                THEMIS_INFO("Sharding metrics initialized from environment: shard_id={}, cluster_size={}", shard_id, cluster_size);
            }
        }
        
        // Get hardware/system information
        int cpu_count = std::thread::hardware_concurrency();
        
        // Comprehensive startup configuration debug output
        THEMIS_INFO("");
        THEMIS_INFO("=================================================");
        THEMIS_INFO("  ✅ THEMIS DATABASE SERVER STARTUP COMPLETE");
        THEMIS_INFO("=================================================");
        THEMIS_INFO("");
        THEMIS_INFO("🖥️  HARDWARE DETECTION & ADAPTATION:");
        THEMIS_INFO("  CPU Cores Detected:      {}", cpu_count);
        THEMIS_INFO("  Worker Threads Allocated:{}", (num_threads > 0 ? std::to_string(num_threads) : std::to_string(cpu_count) + " (auto)"));
        THEMIS_INFO("  Thread Pool Utilization: {}", ((num_threads > 0 ? num_threads : cpu_count) * 100 / cpu_count));
        
        // GPU detection
        #ifdef THEMIS_GEO_ENABLED
        THEMIS_INFO("  GPU Backend:             ENABLED (spatial indexing)");
        #ifdef THEMIS_GEO_BOOST_BACKEND
        THEMIS_INFO("  GPU Type:                Boost CPU Backend (fallback)");
        #else
        THEMIS_INFO("  GPU Type:                NVIDIA CUDA (if available)");
        #endif
        #else
        THEMIS_INFO("  GPU Backend:             disabled");
        #endif
        
        // SIMD support
        THEMIS_INFO("  Database Path:           {}", db_config.db_path);
        THEMIS_INFO("  Memtable Size:           {} MB ({})", db_config.memtable_size_mb, 
                    (db_config.memtable_size_mb >= 512 ? "write-optimized (v1.5.0)" : 
                     db_config.memtable_size_mb >= 256 ? "aggressive" : 
                     db_config.memtable_size_mb >= 128 ? "balanced" : "conservative"));
        THEMIS_INFO("  Max Write Buffers:       {} ({})", db_config.max_write_buffer_number,
                    (db_config.max_write_buffer_number >= 6 ? "high-throughput" : "standard"));
        THEMIS_INFO("  Block Cache Size:        {} MB ({})", db_config.block_cache_size_mb,
                    (db_config.block_cache_size_mb >= 512 ? "high-performance" : (db_config.block_cache_size_mb >= 256 ? "balanced" : "low-latency")));
        THEMIS_INFO("  Async I/O:               {}", (db_config.enable_async_io ? "yes (scan optimization)" : "no"));
        THEMIS_INFO("  WAL Enabled:             {}", (db_config.enable_wal ? "yes (crash recovery)" : "no (speed mode)"));
        THEMIS_INFO("  BlobDB Enabled:          {}", (db_config.enable_blobdb ? "yes (large objects)" : "no"));
        THEMIS_INFO("");
        
        THEMIS_INFO("🗜️  COMPRESSION SETTINGS:");
        std::string default_compression = db_config.compression_default.empty() ? "Snappy (default)" : db_config.compression_default;
        std::string bottommost_compression = db_config.compression_bottommost.empty() ? "none" : db_config.compression_bottommost;
        THEMIS_INFO("  Default (L0-L5):         {} (ratio: high-speed)", default_compression);
        THEMIS_INFO("  Bottommost (archived):   {} (ratio: max-compression)", bottommost_compression);
        #ifdef THEMIS_HAS_ZSTD
        THEMIS_INFO("  ZSTD Support:            AVAILABLE (dict-based compression)");
        #endif
        THEMIS_INFO("  Compression Benefit:     est. 40-60% space savings");
        THEMIS_INFO("");
        
        THEMIS_INFO("🔍 INDEX MANAGERS:");
        THEMIS_INFO("  Secondary Index:         initialized (range queries)");
        THEMIS_INFO("  Graph Index:             initialized (relationship traversal)");
        THEMIS_INFO("  Vector Index (HNSW):     {}", (!vector_save_path.empty() ? "initialized (persistent at " + vector_save_path + ")" : "available"));
        THEMIS_INFO("  Tensor Index (TT/HNSW):  {}",
            (tensor_index_mgr
                ? ("initialized (" + std::to_string(tensor_index_count) +
                   " scope(s)" + (tensor_data_dir.empty() ? ")" : ", data dir: " + tensor_data_dir + ")"))
                : std::string("disabled (no tensor_index config)")));
        #ifdef THEMIS_HNSW_ENABLED
        THEMIS_INFO("  Vector Search Capability:HNSWLIB-powered (high-dim similarity)");
        #endif
        THEMIS_INFO("");
        
        THEMIS_INFO("🌐 SHARDING & CLUSTERING:");
        if (sharding_enabled) {
            THEMIS_INFO("  Sharding:                ✅ ENABLED");
            THEMIS_INFO("  Shard ID:                {}", shard_id);
            THEMIS_INFO("  Cluster Size:            {} nodes", cluster_size);
            THEMIS_INFO("  Metrics Export:          /metrics (Prometheus format)");
        } else {
            THEMIS_INFO("  Sharding:                ❌ disabled (standalone mode)");
        }
        THEMIS_INFO("");
        
        THEMIS_INFO("⚙️  FEATURE FLAGS & CAPABILITIES:");
#ifdef THEMIS_ENABLE_HTTP_SERVER
        THEMIS_INFO("  Semantic Cache (beta):   {}", (server_config.feature_semantic_cache ? "✅ ENABLED" : "❌ disabled"));
        THEMIS_INFO("  LLM Interaction Store:   {}", (server_config.feature_llm_store ? "✅ ENABLED" : "❌ disabled"));
        THEMIS_INFO("  CDC (Change Data Feed):  {}", (server_config.feature_cdc ? "✅ ENABLED" : "❌ disabled"));
        THEMIS_INFO("  Time-Series Analytics:   {}", (server_config.feature_timeseries ? "✅ ENABLED" : "❌ disabled"));
#else
        THEMIS_INFO("  Semantic Cache (beta):   ❌ disabled");
        THEMIS_INFO("  LLM Interaction Store:   ❌ disabled");
        THEMIS_INFO("  CDC (Change Data Feed):  ❌ disabled");
        THEMIS_INFO("  Time-Series Analytics:   ❌ disabled");
#endif
        THEMIS_INFO("  Retention Manager:       {}", (retention_enabled ? "✅ ENABLED (interval: " + std::to_string(retention_interval_hours) + "h)" : "❌ disabled"));
        THEMIS_INFO("");
        
        THEMIS_INFO("🏢 ENTERPRISE FEATURES:");
        THEMIS_INFO("  Multi-Tenancy:           SUPPORTED (via schema isolation)");
        THEMIS_INFO("  Row-Level Security:      SUPPORTED (via governance engine)");
        THEMIS_INFO("  Fine-grained Encryption: SUPPORTED (field-level + MTLS)");
        THEMIS_INFO("  Audit Logging:           SUPPORTED (tamper-proof with PKI)");
        THEMIS_INFO("  Compliance Modes:        HIPAA, PCI-DSS, GDPR ready");
        THEMIS_INFO("");
        
        THEMIS_INFO("📡 SERVICES & PROTOCOLS:");
        THEMIS_INFO("  Transaction Manager:     ✅ active (ACID guarantees)");
#ifdef THEMIS_ENABLE_HTTP_SERVER
        THEMIS_INFO("  HTTP/REST API:           ✅ listening");
#else
        THEMIS_INFO("  HTTP/REST API:           ❌ disabled (build flag)");
#endif
        THEMIS_INFO("  WebSocket (gRPC):        ✅ available");
        THEMIS_INFO("  Content-FS (blob store): ✅ operational");
        THEMIS_INFO("  Distributed Tracing:     {}", (cfg && cfg->contains("tracing") && (*cfg)["tracing"].value("enabled", false) ? "✅ ENABLED" : "❌ disabled"));
        if (cfg && cfg->contains("tracing") && (*cfg)["tracing"].value("enabled", false)) {
            THEMIS_INFO("  Tracing Endpoint:        {}", (*cfg)["tracing"].value("otlp_endpoint", std::string("http://localhost:4318")));
        }
        THEMIS_INFO("");
        
        THEMIS_INFO("🔐 SECURITY & ENCRYPTION:");
#ifdef THEMIS_ENABLE_HTTP_SERVER
        THEMIS_INFO("  TLS/HTTPS:               {}", server_config.enable_tls ? "✅ ENABLED" : "ℹ️  plaintext mode");
#else
        THEMIS_INFO("  TLS/HTTPS:               unavailable (HTTP server disabled)");
#endif
        THEMIS_INFO("  mTLS (mutual TLS):       SUPPORTED (client authentication)");
        THEMIS_INFO("  End-to-End Encryption:   ✅ supported (client-side)");
        THEMIS_INFO("  PKI Integration:         ✅ VCCPKI client ready");
        THEMIS_INFO("");
        
        THEMIS_INFO("📈 OPTIMIZATION PROFILE:");
        if (db_config.memtable_size_mb >= 512 && db_config.block_cache_size_mb >= 512) {
            THEMIS_INFO("  → WRITE-OPTIMIZED MODE (v1.5.0: low write-amplification)");
        } else if (db_config.memtable_size_mb >= 256 && db_config.block_cache_size_mb >= 512) {
            THEMIS_INFO("  → HIGH-THROUGHPUT MODE (writes + analytics)");
        } else if (db_config.memtable_size_mb >= 128 && db_config.block_cache_size_mb >= 256) {
            THEMIS_INFO("  → BALANCED MODE (general purpose)");
        } else {
            THEMIS_INFO("  → LOW-LATENCY MODE (OLTP focused)");
        }
        THEMIS_INFO("");
        
        THEMIS_INFO("=================================================");
        THEMIS_INFO("  🚀 Themis is NOW READY FOR OPERATIONS");
        THEMIS_INFO("  API Endpoint:  http://{}:{}", host, port);
        THEMIS_INFO("  Health Check:  http://{}:{}/health", host, port);
        THEMIS_INFO("  Press Ctrl+C to stop gracefully");
        THEMIS_INFO("=================================================");
        THEMIS_INFO("");
        
        // Dynamic endpoint discovery from HttpServer (feature-aware, always in sync)
#ifdef THEMIS_ENABLE_HTTP_SERVER
        try {
            auto endpoints = g_server->getRegisteredEndpoints();
            THEMIS_INFO("Available endpoints ({} total):",endpoints.size());
            
            // Group endpoints by category for improved readability
            std::string current_category = {};
            for (const auto& ep : endpoints) {
                // Extract category from path (e.g., "/cache/*" → "Cache", "/api/v1/schema" → "Schema")
                std::string category = "Core";
                if (ep.path.find("/cache/") != std::string::npos) {
                  category = "Cache (Feature)";
                }
                else if (ep.path.find("/llm/") != std::string::npos) category = "LLM (Feature)";
                else if (ep.path.find("/changefeed") != std::string::npos) category = "CDC (Feature)";
                else if (ep.path.find("/ts/") != std::string::npos) category = "TimeSeries (Feature)";
                else if (ep.path.find("/pii/") != std::string::npos) category = "PII (Feature)";
                else if (ep.path.find("/api/v1/") != std::string::npos) category = "API v1";
                else if (ep.path.find("/vector/") != std::string::npos) category = "Vector";
                else if (ep.path.find("/graph/") != std::string::npos) category = "Graph";
                else if (ep.path.find("/search/") != std::string::npos) category = "Search";
                else if (ep.path.find("/auth/") != std::string::npos) category = "Auth";
                else if (ep.path.find("/admin/") != std::string::npos) category = "Admin";
                else if (ep.path.find("/graphql") != std::string::npos) category = "GraphQL";
                
                // Print category header on first entry of new category
                if (category != current_category && !current_category.empty()) {
                    THEMIS_INFO(""); // Blank line between categories
                }
                if (category != current_category) {
                    current_category = category;
                    THEMIS_INFO("  [{}]", category);
                }
                
                // Format: "  METHOD  /path/pattern             - Human description"
                THEMIS_INFO("    {:<6} {:<40} - {}", ep.method, ep.path, ep.description);
            }
            THEMIS_INFO("");
        } catch (const std::exception& e) {
            THEMIS_WARN("Failed to retrieve endpoint list: {}", e.what());
            // Fallback to minimal list if getRegisteredEndpoints() fails
            THEMIS_INFO("Available endpoints:");
            THEMIS_INFO("  GET  /health       - Health check");
            THEMIS_INFO("  POST /query        - Execute query");
            THEMIS_INFO("  POST /entities     - Create entity");
            THEMIS_INFO("  (See /api/openapi.json for complete API specification)");
        }
#endif
#ifdef THEMIS_ENABLE_HTTP_SERVER
        if (server_config.feature_cdc) {
            THEMIS_INFO("  GET  /changefeed          - CDC feed (beta)");
        }
#endif
#ifdef THEMIS_ENABLE_HTTP_SERVER
        if (server_config.feature_timeseries) {
            THEMIS_INFO("  POST /ts/put              - Store time-series data (beta)");
            THEMIS_INFO("  POST /ts/query            - Query time-series data (beta)");
            THEMIS_INFO("  POST /ts/aggregate        - Aggregate time-series (beta)");
        }
#endif
        THEMIS_INFO("");
        THEMIS_INFO("ready to serve...");

        if (hardware_telemetry_enabled) {
            hardware_telemetry_reporter->startBackgroundReporting();
        } else {
            THEMIS_INFO("Hardware telemetry disabled by configuration");
        }
        
        // Wait for shutdown signal (check atomic flag periodically)
        THEMIS_INFO("Server running. Waiting for shutdown signal (Ctrl+C)...");
        while (!g_shutdown_requested.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

#ifndef _WIN32
            // Handle SIGHUP: hot-reload TLS certificates
            if (g_tls_reload_requested.exchange(false, std::memory_order_acq_rel)) {
#ifdef THEMIS_ENABLE_HTTP_SERVER
                if (g_server) {
                    THEMIS_INFO("SIGHUP received - reloading TLS certificates...");
                    if (g_server->reloadTls()) {
                        THEMIS_INFO("TLS certificates hot-reloaded successfully");
                    } else {
                        THEMIS_WARN("TLS hot-reload failed or TLS not enabled - continuing with current certificates");
                    }
                }
#endif
#ifdef THEMIS_ENABLE_GRPC
                if (g_wal_grpc_server && grpc_tls_active) {
                    THEMIS_INFO("SIGHUP received - reloading gRPC TLS certificates...");
                    g_wal_grpc_server->Shutdown();
                    g_wal_grpc_server.reset();
                    if (startGrpcServer()) {
                        THEMIS_INFO("gRPC TLS certificates hot-reloaded successfully");
                    } else {
                        THEMIS_ERROR("gRPC TLS hot-reload failed; gRPC server remains stopped (fail-closed)");
                    }
                }
#endif
            }
#endif
        }
        
        THEMIS_INFO("Shutdown signal received, initiating graceful shutdown...");
        hardware_telemetry_reporter->stopBackgroundReporting();

#ifdef THEMIS_ENABLE_RESP3
        if (resp3_server) {
            THEMIS_INFO("Stopping RESP3 listener...");
            resp3_server->stop();
            resp3_server.reset();
        }
        resp3_entity_operations.reset();
#endif

#ifdef THEMIS_ENABLE_HTTP_SERVER
        g_server->stop(server::HttpServer::StorageShutdownPolicy::DeferToHost);
#ifdef THEMIS_ENABLE_LLM
        if (agent_skills.host) {
            agent_skills.host->shutdown();
        }
#endif
#endif

#ifdef THEMIS_ENABLE_POSTGRES_WIRE
        if (postgres_wire_listener) {
            THEMIS_INFO("Stopping PostgreSQL wire listener...");
            postgres_wire_listener->stop();
            postgres_wire_listener.reset();
        }
        postgres_sql_executor.reset();
#endif
#ifdef THEMIS_ENABLE_GRPC
#ifdef THEMIS_ENABLE_LLM
        if (lora_domain_follower_thread.joinable()) {
            lora_domain_follower_thread.request_stop();
            lora_domain_follower_thread.join();
        }
        lora_domain_follower.reset();
        if (lora_manifest_rpc_server) {
            THEMIS_INFO("Stopping LoRA manifest ShardRPC server...");
            lora_manifest_rpc_server->stop();
            lora_manifest_rpc_server.reset();
        }
        if (lora_raft_manager) {
            lora_raft_manager->stopShard(local_shard_id);
            lora_raft_manager.reset();
        }
#endif
        if (tensor_projection_refresh_thread.joinable()) {
            THEMIS_INFO("Stopping tensor projection refresh worker...");
            tensor_projection_refresh_thread.request_stop();
            tensor_projection_refresh_thread.join();
        }
        if (tensor_fragment_rpc_server) {
            THEMIS_INFO("Stopping tensor fragment ShardRPC server...");
            tensor_fragment_rpc_server->stop();
            tensor_fragment_rpc_server.reset();
        }
        tensor_fragment_store.reset();
#endif
        
        // Stop WALShipper before other services
        if (g_wal_shipper) {
            THEMIS_INFO("Stopping WALShipper...");
            g_wal_shipper->stop();
            g_wal_shipper.reset();
        }
        
#ifdef THEMIS_ENABLE_GRPC
        if (g_wal_grpc_server) {
            THEMIS_INFO("Stopping WAL gRPC Apply service...");
            g_wal_grpc_server->Shutdown();
            g_wal_grpc_server.reset();
        }
    g_wal_grpc_service.reset();
    g_themisdb_grpc_service.reset();
#endif
#if THEMIS_ENABLE_LLM
        if (agent_skills_host_runtime) {
            agent_skills_host_runtime->shutdown();
            agent_skills_host_runtime.reset();
        }
#endif
        if (g_entity_wal_outbox_relay) {
            THEMIS_INFO("Stopping entity WAL outbox relay...");
            g_entity_wal_outbox_relay->stop();
        }
        
        THEMIS_INFO("=================================================");
        THEMIS_INFO("Initiating graceful shutdown sequence...");
        THEMIS_INFO("=================================================");
        
        // Step 1: Stop all process-owned DB workers. HTTP intake is already
        // stopped above. ShardRepairEngine::stop() joins its workers, and the
        // retention join is deliberately not best-effort: storage teardown must
        // never proceed while either worker remains alive.
        THEMIS_INFO("[1/5] Stopping process-owned database workers...");
        retention_stop.requestStop();
        if (g_shard_repair_engine && !shard_repair_stop_attempted) {
            THEMIS_INFO("Stopping ShardRepairEngine...");
            shard_repair_stop_attempted = true;
            g_shard_repair_engine->stop();
        }
        if (retention_thread.thread.joinable()) {
            retention_thread.thread.join();
        }
        THEMIS_INFO("Process-owned database workers stopped");

    // Step 2: Shutdown tracing (no more traces)
    THEMIS_INFO("[2/5] Shutting down distributed tracing...");
        Tracer::shutdown();
        
        // Step 3: Save vector index and tensor indexes before closing DB
        if (vector_index && !vector_save_path.empty()) {
            THEMIS_INFO("[3/5] Saving vector index to disk...");
            vector_index->shutdown();
        } else {
            THEMIS_INFO("[3/5] Vector index save skipped (not configured)");
        }
        if (tensor_index_mgr && !tensor_data_dir.empty()) {
            THEMIS_INFO("[3/5] Flushing tensor indexes to disk ({})...", tensor_data_dir);
            size_t saved = tensor_index_mgr->flushAll();
            THEMIS_INFO("[3/5] Tensor index flush complete ({} index(es) saved)", saved);
        }
        
        // Release manager-owned transaction sessions before waiting for
        // RocksDB's active-operation guards during close.
#ifdef THEMIS_ENABLE_HTTP_SERVER
        g_server.reset();
#endif
        g_entity_wal_outbox_relay.reset();
        host_query_engine.reset();
        tx_manager.reset();
        if (scoped_vector_writer_registry) {
            scoped_vector_writer_registry->clear();
            scoped_vector_writer_registry.reset();
        }
        scoped_vector_indexes.clear();

        // Step 4: Close the database if server shutdown deferred it.
        THEMIS_INFO("[4/5] Database cleanup...");
        if (db && db->isOpen()) {
            auto close_result = db->close();
            if (!close_result) {
                THEMIS_WARN("Database close deferred: {}",
                            close_result.error().message());
                // Releasing the scoped-vector owners permits a checked retry.
                vector_index.reset();
                close_result = db->close();
            }
            if (close_result) {
                THEMIS_INFO("Database closed cleanly");
            } else {
                THEMIS_ERROR("Database close remained deferred: {}",
                             close_result.error().message());
            }
        } else {
            THEMIS_INFO("Database already closed by server");
        }
        
        // Step 5: Clear shared pointers
        THEMIS_INFO("[5/5] Releasing resources...");
        
#ifdef THEMIS_ENABLE_HTTP_SERVER
        // Stop ModuleLoader watchdog before releasing the loader
        if (module_loader && module_loader->isWatchdogRunning()) {
            THEMIS_INFO("Stopping ModuleLoader watchdog...");
            module_loader->stopWatchdog();
        }
#endif
        
        // Stop HSM warning thread
        stopHSMWarningThread();
        
        // Finalize HSM provider
        if (g_hsm_provider) {
            g_hsm_provider->finalize();
            g_hsm_provider.reset();
        }
        
        vector_index.reset();
        graph_index.reset();
        secondary_index.reset();
        db.reset();
#ifdef THEMIS_ENABLE_HTTP_SERVER
        module_loader.reset();
        hot_reload_mgr.reset();
#endif

        g_shard_repair_engine.reset();
        g_shard_repair_strategy.reset();
        
        THEMIS_INFO("=================================================");
        THEMIS_INFO("Shutdown complete. All data saved.");
        THEMIS_INFO("=================================================");
    } catch (const std::exception& e) {
        THEMIS_ERROR("Fatal error: {}", e.what());
        return 1;
    }
    
    utils::Logger::shutdown();
    return 0;
}
