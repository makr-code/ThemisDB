/**
 * @file mcp_server.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 83/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef THEMIS_ENABLE_MCP

#include "server/mcp_server.h"
#include "server/auth_middleware.h"
#include "server/tenant_entity_operation_service.h"
#include "server/policy_engine.h"
#include "metadata/imetadata_security_provider.h"
#include <stdexcept>
#include "server/http_server.h"
#include "storage/rocksdb_wrapper.h"
#include "metadata/schema_manager.h"
#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "query/aql_runner.h"
#include "query/aql_safety_validator.h"
#include "query/cypher_parser.h"
#include "index/graph_index.h"
#include "llm/embedded_llm.h"
#include "prompt_engineering/prompt_manager.h"
#include "security/ai_operation_guard.h"
#include "utils/error_registry.h"
#include "utils/string_utils.h"
#include "config/config_path_resolver.h"
#include "security/ai_snapshot_cleanup.h"
#include "utils/audit_logger.h"
#include "version.h"
#ifdef THEMIS_ENABLE_LLM
#include "llm/ai_orchestrator.h"
#endif
#include <yaml-cpp/yaml.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <string_view>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>
#include <unordered_set>
#include <fmt/format.h>
#include <regex>
#include <cctype>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <conio.h>  // For _kbhit() if needed
#include "server/mcp_windows_stdout_cancel.h"
#elif defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#include <sys/select.h>
#endif

namespace themis {
namespace server {

namespace {

#ifdef _WIN32
class WindowsStdoutBroker {
public:
    static constexpr std::size_t kMaxFrameBytes = 16 * 1024 * 1024;
    static constexpr std::size_t kMaxQueueBytes = 64 * 1024 * 1024;
    static constexpr DWORD kCancelWaitMs = 250;

    WindowsStdoutBroker() {
        write_done_event_ = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        if (write_done_event_ == nullptr) {
            throw std::system_error(static_cast<int>(GetLastError()),
                                    std::system_category(),
                                    "Failed to create MCP stdout completion event");
        }
        cancellation_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (cancellation_event_ == nullptr) {
            const auto error = GetLastError();
            CloseHandle(write_done_event_);
            write_done_event_ = nullptr;
            throw std::system_error(static_cast<int>(error), std::system_category(),
                                    "Failed to create MCP stdout cancellation event");
        }
        try {
            worker_ = std::thread([this] { workerLoop(); });
            cancellation_worker_ = std::thread([this] { cancellationLoop(); });
        } catch (...) {
            {
                std::lock_guard lock(mutex_);
                running_ = false;
            }
            cv_.notify_all();
            SetEvent(cancellation_event_);
            if (worker_.joinable()) worker_.join();
            if (cancellation_worker_.joinable()) cancellation_worker_.join();
            CloseHandle(cancellation_event_);
            CloseHandle(write_done_event_);
            cancellation_event_ = nullptr;
            write_done_event_ = nullptr;
            throw;
        }
    }

    [[nodiscard]] static std::uint64_t createOwner() {
        return next_owner_id_.fetch_add(1, std::memory_order_relaxed);
    }

    [[nodiscard]] std::uint64_t activate(std::uint64_t owner) {
        std::lock_guard lock(mutex_);
        if (terminal_) {
            throw std::ios_base::failure("MCP stdout stream is permanently failed");
        }
        if (output_handle_ == nullptr || output_handle_ == INVALID_HANDLE_VALUE) {
            const HANDLE candidate = GetStdHandle(STD_OUTPUT_HANDLE);
            if (candidate == nullptr || candidate == INVALID_HANDLE_VALUE) {
                throw std::ios_base::failure("MCP stdout handle is unavailable");
            }
            const DWORD type = GetFileType(candidate);
            if (type != FILE_TYPE_PIPE && type != FILE_TYPE_CHAR &&
                type != FILE_TYPE_DISK) {
                throw std::ios_base::failure("MCP stdout handle type is unsupported");
            }
            output_handle_ = candidate;
        }
        const auto generation = next_generation_.fetch_add(1, std::memory_order_relaxed);
        active_generations_[owner] = generation;
        return generation;
    }

    void enqueue(std::uint64_t owner, std::uint64_t generation, std::string data) {
        std::lock_guard lock(mutex_);
        if (terminal_) {
            throw std::ios_base::failure("MCP stdout stream is permanently failed");
        }
        const auto active = active_generations_.find(owner);
        if (active == active_generations_.end() || generation != active->second) return;
        if (data.size() > kMaxFrameBytes) {
            failLocked();
            throw std::invalid_argument("MCP stdout frame exceeds 16 MiB");
        }
        if (queued_bytes_ > kMaxQueueBytes - data.size()) {
            failLocked();
            throw std::overflow_error("MCP stdout queue exceeds 64 MiB");
        }
        try {
            queue_.push_back(Frame{owner, generation, std::move(data)});
        } catch (...) {
            failLocked();
            throw;
        }
        queued_bytes_ += queue_.back().data.size();
        cv_.notify_one();
    }

    void fail() {
        std::lock_guard lock(mutex_);
        failLocked();
    }

    void cancel(std::uint64_t owner, std::uint64_t generation) {
        bool cancel_active_write = false;
        {
            std::lock_guard lock(mutex_);
            const auto active = active_generations_.find(owner);
            if (active != active_generations_.end() && active->second == generation) {
                active_generations_.erase(active);
            }
            for (auto item = queue_.begin(); item != queue_.end();) {
                if (item->owner == owner) {
                    queued_bytes_ -= item->data.size();
                    item = queue_.erase(item);
                } else {
                    ++item;
                }
            }
            cancel_active_write = write_in_progress_ && writing_owner_ == owner;
            if (cancel_active_write) {
                terminal_ = true;
                cancellation_in_progress_ = true;
                queue_.clear();
                queued_bytes_ = 0;
            }
        }
        cv_.notify_all();

        if (cancel_active_write) {
            OutputDebugStringA(
                "MCP stdout: stopping during an active write; stream permanently closed\n");
            if (!SetEvent(cancellation_event_)) {
                OutputDebugStringA("MCP stdout: failed to signal cancellation worker\n");
            }
            const DWORD result =
                detail::waitForStdoutCompletion(write_done_event_, kCancelWaitMs);
            {
                std::lock_guard lock(mutex_);
                if (result != WAIT_OBJECT_0) terminal_ = true;
                cancellation_in_progress_ = false;
            }
            cv_.notify_all();
        }
    }

private:
    void failLocked() {
        terminal_ = true;
        queue_.clear();
        queued_bytes_ = 0;
    }

    struct Frame {
        std::uint64_t owner;
        std::uint64_t generation;
        std::string data;
    };

    HANDLE workerThreadHandle() {
        return reinterpret_cast<HANDLE>(worker_.native_handle());
    }

    void cancellationLoop() {
        for (;;) {
            const DWORD request = WaitForSingleObject(cancellation_event_, INFINITE);
            if (request == WAIT_FAILED) {
                OutputDebugStringA("MCP stdout: cancellation worker event wait failed\n");
                return;
            }
            if (request != WAIT_OBJECT_0) {
                continue;
            }
            {
                std::lock_guard lock(mutex_);
                if (!running_) return;
            }

            // CancelSynchronousIo can stall too; keep it off the stop caller.
            bool cancellation_error_reported = false;
            while (WaitForSingleObject(write_done_event_, 0) == WAIT_TIMEOUT) {
                const HANDLE thread = workerThreadHandle();
                if (thread != nullptr && !CancelSynchronousIo(thread)) {
                    const DWORD error = GetLastError();
                    if (error != ERROR_NOT_FOUND && !cancellation_error_reported) {
                        OutputDebugStringA(
                            "MCP stdout: synchronous write cancellation failed\n");
                        cancellation_error_reported = true;
                    }
                }
                if (WaitForSingleObject(write_done_event_, 10) != WAIT_TIMEOUT) break;
            }
        }
    }

    void workerLoop() {
        for (;;) {
            Frame frame;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock, [this] {
                    return (!queue_.empty() && !cancellation_in_progress_) || !running_;
                });
                if (!running_) return;
                if (queue_.empty()) continue;
                frame = std::move(queue_.front());
                queue_.pop_front();
                queued_bytes_ -= frame.data.size();
                const auto active = active_generations_.find(frame.owner);
                if (active == active_generations_.end() ||
                    frame.generation != active->second || terminal_) continue;
                ResetEvent(write_done_event_);
                writing_owner_ = frame.owner;
                write_in_progress_ = true;
            }

            bool failed = false;
            std::size_t written_total = 0;
            while (written_total < frame.data.size()) {
                DWORD written = 0;
                const DWORD chunk = static_cast<DWORD>(
                    std::min<std::size_t>(frame.data.size() - written_total, 64 * 1024));
                if (!WriteFile(output_handle_, frame.data.data() + written_total, chunk,
                               &written, nullptr)) {
                    failed = true;
                    break;
                }
                written_total += written;
                if (written == 0) {
                    failed = true;
                    break;
                }
            }

            bool log_failure = false;
            {
                std::lock_guard lock(mutex_);
                write_in_progress_ = false;
                writing_owner_ = 0;
                if (failed || written_total != frame.data.size()) {
                    terminal_ = true;
                    log_failure = true;
                }
                if (terminal_) {
                    queue_.clear();
                    queued_bytes_ = 0;
                }
                SetEvent(write_done_event_);
            }
            if (log_failure) {
                OutputDebugStringA("MCP stdout write failed; stream permanently closed\n");
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Frame> queue_;
    std::size_t queued_bytes_{0};
    std::unordered_map<std::uint64_t, std::uint64_t> active_generations_;
    std::uint64_t writing_owner_{0};
    bool write_in_progress_{false};
    bool cancellation_in_progress_{false};
    bool terminal_{false};
    bool running_{true};
    std::thread worker_;
    std::thread cancellation_worker_;
    HANDLE write_done_event_{nullptr};
    HANDLE cancellation_event_{nullptr};
    HANDLE output_handle_{nullptr};
    inline static std::atomic<std::uint64_t> next_owner_id_{1};
    inline static std::atomic<std::uint64_t> next_generation_{1};
};

WindowsStdoutBroker& windowsStdoutBroker() {
    // Keep both workers and pending frame storage alive through process
    // teardown: joining either worker could wait forever on borrowed handles.
    static WindowsStdoutBroker* broker = new WindowsStdoutBroker();
    return *broker;
}
#endif

struct RequestIdentity {
    std::string principal_id;
    std::string tenant_id;
    std::vector<std::string> groups;
    std::string credential_revision_handle;
    const McpServer* network_server = nullptr;
};

bool networkHandlerDispatch(const McpServer* server, const RequestIdentity* identity) {
    // The registry separately marks only reviewed immutable production bindings
    // as network-authorized. Replacements clear that admission.
    return identity && identity->network_server == server;
}

json authorizationError(std::string_view error_code, std::string_view message,
                        unsigned http_status = 403) {
    json data = {
        {"error_code", std::string(error_code)},
        {"message", std::string(message)}
    };
    if (http_status != 403) {
        data["http_status"] = http_status;
    }
    return {
        {"jsonrpc", "2.0"},
        {"error", {
            {"code", -32001},
            {"message", "Authorization denied"},
            {"data", std::move(data)}
        }}
    };
}

struct ApprovedOperation {
    const McpServer* server;
    const std::string& tool;
    const json& args;
    RequestIdentity identity;
    RequestIdentity approver_identity;
    std::string operation;
    std::string resource;
    std::uint64_t handler_identity = 0;
    bool consumed = false;
};

thread_local ApprovedOperation* current_approval = nullptr;
thread_local const RequestIdentity* current_request_identity = nullptr;

class RequestIdentityScope {
public:
    explicit RequestIdentityScope(const RequestIdentity& identity)
        : previous_(current_request_identity) {
        current_request_identity = &identity;
    }

    ~RequestIdentityScope() { current_request_identity = previous_; }
    RequestIdentityScope(const RequestIdentityScope&) = delete;
    RequestIdentityScope& operator=(const RequestIdentityScope&) = delete;

private:
    const RequestIdentity* previous_;
};

struct ToolDispatch {
    const McpServer* server;
    const std::string& tool;
    const McpServer::ToolHandler& handler;
    RequestIdentity identity;
    std::uint64_t handler_identity = 0;
    bool approval_bound = false;
};

thread_local const ToolDispatch* current_tool_dispatch = nullptr;

class ToolDispatchScope {
public:
    explicit ToolDispatchScope(const ToolDispatch& dispatch)
        : previous_(current_tool_dispatch) {
        current_tool_dispatch = &dispatch;
    }

    ~ToolDispatchScope() { current_tool_dispatch = previous_; }
    ToolDispatchScope(const ToolDispatchScope&) = delete;
    ToolDispatchScope& operator=(const ToolDispatchScope&) = delete;

private:
    const ToolDispatch* previous_;
};

class ApprovalScope {
public:
    explicit ApprovalScope(ApprovedOperation& approval)
        : previous_(current_approval) {
        current_approval = &approval;
    }

    ~ApprovalScope() { current_approval = previous_; }
    ApprovalScope(const ApprovalScope&) = delete;
    ApprovalScope& operator=(const ApprovalScope&) = delete;

private:
    ApprovedOperation* previous_;
};

bool validGraphLiteral(const std::string& value) {
    return value.size() <= 1024 &&
        std::none_of(value.begin(), value.end(), [](unsigned char ch) {
            return ch < 0x20 || ch == 0x7f;
        });
}

bool validGraphNodeId(const std::string& value) {
    if (value.empty() || !validGraphLiteral(value) ||
        value.find(':') != std::string::npos) {
        return false;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto ch = static_cast<unsigned char>(value[i]);
        if (ch == 0xc2 && i + 1 < value.size()) {
            const auto next = static_cast<unsigned char>(value[i + 1]);
            if (next >= 0x80 && next <= 0x9f) {
                return false;
            }
        }
    }
    return true;
}

struct ApprovalOperationBinding {
    std::string operation;
    std::string resource;
};

std::optional<ApprovalOperationBinding> approvalOperationBinding(
    std::string_view tool,
    const json& args,
    std::string_view tenant_id) {
    if (!args.is_object()) {
        return std::nullopt;
    }

    std::string operation;
    if (tool == "put_entity") {
        operation = "write";
        if (args.size() != 3 || !args.contains("value") ||
            !args["value"].is_object()) {
            return std::nullopt;
        }
    } else if (tool == "delete_entity") {
        operation = "delete";
        if (args.size() > 3 ||
            (args.contains("dry_run") &&
             (!args["dry_run"].is_boolean() || args["dry_run"].get<bool>()))) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }

    if (!args.contains("collection") || !args["collection"].is_string() ||
        !args.contains("key") || !args["key"].is_string()) {
        return std::nullopt;
    }
    for (const auto& [name, unused] : args.items()) {
        (void)unused;
        if (name != "collection" && name != "key" && name != "value" &&
            name != "dry_run") {
            return std::nullopt;
        }
    }

    const auto& key = args["key"].get_ref<const std::string&>();
    if (key.empty() || key.size() > 1024 ||
        std::any_of(key.begin(), key.end(), [](unsigned char ch) {
            return ch < 0x20 || ch == 0x7f || ch == ':';
        })) {
        return std::nullopt;
    }
    const auto resource = PolicyEngine::canonicalTenantCollectionResource(
        tenant_id, args["collection"].get_ref<const std::string&>());
    if (!resource) {
        return std::nullopt;
    }
    return ApprovalOperationBinding{std::move(operation), *resource};
}

void logTransportError(const char* context, const std::exception& error) {
    static spdlog::logger logger(
        "mcp_transport_errors", std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
    logger.error("{}: {}", context, error.what());
}

json dispatchTransportMessage(const std::function<json(const json&)>& handler,
                              const json& request) {
    if (!handler) {
        return nullptr;
    }
    try {
        return handler(request);
    } catch (const std::exception& e) {
        logTransportError("MCP message handler failed", e);
        const bool notification = request.is_object() &&
            request.value("jsonrpc", json()) == "2.0" &&
            request.contains("method") && request["method"].is_string() &&
            !request.contains("id");
        if (notification) {
            return nullptr;
        }
        json id = nullptr;
        if (request.is_object() && request.contains("id") &&
            (request["id"].is_string() || request["id"].is_number_integer())) {
            id = request["id"];
        }
        return {{"jsonrpc", "2.0"}, {"id", id},
                {"error", {{"code", -32603}, {"message", "Internal error"}}}};
    }
}

void routeStdoutLoggerSinksToStderr() {
    const auto current_logger = spdlog::default_logger();
    std::vector<spdlog::sink_ptr> sinks;
    sinks.reserve(current_logger->sinks().size());

    bool replaced_stdout_sink = false;
    for (const auto& sink : current_logger->sinks()) {
        if (std::dynamic_pointer_cast<spdlog::sinks::stdout_color_sink_mt>(sink)) {
            sinks.emplace_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
            replaced_stdout_sink = true;
        } else if (std::dynamic_pointer_cast<spdlog::sinks::stdout_sink_mt>(sink)) {
            sinks.emplace_back(std::make_shared<spdlog::sinks::stderr_sink_mt>());
            replaced_stdout_sink = true;
        } else {
            sinks.emplace_back(sink);
        }
    }

    if (!replaced_stdout_sink) {
        return;
    }

    auto stderr_logger = std::make_shared<spdlog::logger>(
        current_logger->name(), sinks.begin(), sinks.end());
    stderr_logger->set_level(current_logger->level());
    spdlog::set_default_logger(std::move(stderr_logger));
}

} // namespace

// ============================================================================
// McpServer Implementation
// ============================================================================

McpServer::McpServer(asio::io_context& io_context)
    : McpServer(io_context, Config{}) {
}

McpServer::McpServer(asio::io_context& io_context, const Config& config)
    : io_context_(io_context), config_(config) {
    if (config_.enable_stdio) {
        routeStdoutLoggerSinksToStderr();
    }
    spdlog::info("MCP Server initializing with transports: stdio={}, sse={}, websocket={}",
                 config_.enable_stdio, config_.enable_sse, config_.enable_websocket);

    // AI Safety Layer — Schichten 1 & 2: Initialise Destructive Operation Guard.
    // Docs: docs/de/security/ai_safety/AI_SAFETY_OPERATION_GUARD.md
    // Roadmap: src/security/ROADMAP.md § Phase 2 (ASL-4)
    themis::security::AiOperationGuard::Config guard_cfg;
    guard_cfg.enabled                = true;
    guard_cfg.approval_threshold     = themis::security::OperationClass::DESTRUCTIVE;
    guard_cfg.approval_timeout_s     = 60;
    guard_cfg.auto_snapshot          = true;
    guard_cfg.snapshot_dir           = themisDefaultSnapshotDir();
    guard_cfg.environment            = "development";  // Override via attachConfig()
    guard_cfg.block_critical_in_prod = true;
    operation_guard_ = std::make_unique<themis::security::AiOperationGuard>(std::move(guard_cfg));
    spdlog::info("MCP AI Safety Guard initialised (DOG+HILG, threshold=DESTRUCTIVE)");

    // ASL-9: Load security.yaml to override guard config with deployment settings.
    // Docs: src/security/ROADMAP.md § Phase 3 (ASL-9)
    try {
        std::string yaml_path = {};
        if (auto resolved = themis::config::ConfigPathResolver::tryResolve("config/security.yaml")) {
            yaml_path = *resolved;
        } else {
            yaml_path = "config/security.yaml";
        }

        const YAML::Node root = YAML::LoadFile(yaml_path);

        themis::security::AiOperationGuard::Config new_cfg = operation_guard_->config();

        if (const auto& env = root["environment"]) {
            if (env["name"]) {
                new_cfg.environment = env["name"].as<std::string>(new_cfg.environment);
            }
            if (const auto& restrictions = env["ai_agent_restrictions"]) {
                if (restrictions["block_destructive"]) {
                    new_cfg.block_critical_in_prod = restrictions["block_destructive"].as<bool>(
                        new_cfg.block_critical_in_prod);
                }
                if (restrictions["denied_collections"]) {
                    new_cfg.denied_collections.clear();
                    for (const auto& c : restrictions["denied_collections"]) {
                        new_cfg.denied_collections.push_back(c.as<std::string>());
                    }
                }
                if (restrictions["allowed_collections"]) {
                    new_cfg.allowed_collections.clear();
                    for (const auto& c : restrictions["allowed_collections"]) {
                        new_cfg.allowed_collections.push_back(c.as<std::string>());
                    }
                }
                if (restrictions["require_role_for_critical"]) {
                    new_cfg.critical_ops_role = restrictions["require_role_for_critical"].as<std::string>(
                        new_cfg.critical_ops_role);
                }
            }
        }

        if (const auto& ai_safety = root["ai_safety"]) {
            if (const auto& snapshot = ai_safety["snapshot"]) {
                if (snapshot["dir"]) {
                    new_cfg.snapshot_dir = snapshot["dir"].as<std::string>(new_cfg.snapshot_dir);
                }
                if (snapshot["retention_days"]) {
                    snapshot_retention_days_ = snapshot["retention_days"].as<int>(snapshot_retention_days_);
                }
                if (snapshot["max_total_size_gb"]) {
                    snapshot_max_total_gb_ = snapshot["max_total_size_gb"].as<int>(snapshot_max_total_gb_);
                }
            }
        }

        operation_guard_ = std::make_unique<themis::security::AiOperationGuard>(std::move(new_cfg));
        spdlog::info("MCP AI Safety Guard: config loaded from '{}' (env='{}', snapshot_dir='{}')",
                     yaml_path, operation_guard_->config().environment,
                     operation_guard_->config().snapshot_dir);
    } catch (const std::exception& ex) {
        spdlog::warn("MCP AI Safety Guard: could not load security.yaml ({}), using defaults", ex.what());
    }

    // ASL-7: Load the 'agentic' mode safety: block from the Mode-YAML spec.
    // Overrides guard config fields (enabled, approval_threshold, approval_timeout_s,
    // auto_snapshot, snapshot_dir, dry_run_preview) with values from the agentic mode.
    // Falls back silently to the defaults already set by the security.yaml (ASL-9) load above.
    // Docs:    src/security/ROADMAP.md § Phase 2 (ASL-7)
    // Config:  config/ai_ml/llm/modes/default.yaml → modes[id=agentic].safety
    try {
        std::string mode_yaml_path = {};
        // HIGH-GAP FIX: unnecessary_copy — use string_view for const static path
        constexpr std::string_view kModeYamlKey = "config/ai_ml/llm/modes/default.yaml";
        if (auto resolved = themis::config::ConfigPathResolver::tryResolve(std::string(kModeYamlKey))) {
            mode_yaml_path = *resolved;
        } else {
            mode_yaml_path = std::string(kModeYamlKey);
        }

        const YAML::Node mode_root = YAML::LoadFile(mode_yaml_path);
        const auto& modes_node = mode_root["modes"];
        if (modes_node && modes_node.IsSequence()) {
            themis::security::AiOperationGuard::Config mode_cfg = operation_guard_->config();
            bool applied = false;
            for (const auto& mode : modes_node) {
                const auto& id_node = mode["id"];
                if (!id_node || id_node.as<std::string>() != "agentic") {
                  continue;
                }
                const auto& safety = mode["safety"];
                if (!safety || !safety.IsMap()) {
                  break;
                }

                if (safety["enabled"]) {
                    mode_cfg.enabled = safety["enabled"].as<bool>(mode_cfg.enabled);
                }
                if (safety["approval_timeout_s"]) {
                    mode_cfg.approval_timeout_s =
                        safety["approval_timeout_s"].as<int>(mode_cfg.approval_timeout_s);
                }
                if (safety["auto_snapshot"]) {
                    mode_cfg.auto_snapshot =
                        safety["auto_snapshot"].as<bool>(mode_cfg.auto_snapshot);
                }
                if (safety["snapshot_dir"]) {
                    mode_cfg.snapshot_dir =
                        safety["snapshot_dir"].as<std::string>(mode_cfg.snapshot_dir);
                }
                if (safety["dry_run_preview"]) {
                    mode_cfg.dry_run_preview =
                        safety["dry_run_preview"].as<bool>(mode_cfg.dry_run_preview);
                }
                // require_approval_for: [DESTRUCTIVE, CRITICAL]
                // → approval_threshold = lowest class in the list
                if (safety["require_approval_for"] &&
                    safety["require_approval_for"].IsSequence()) {
                    themis::security::OperationClass min_threshold =
                        themis::security::OperationClass::CRITICAL;
                    for (const auto& cls : safety["require_approval_for"]) {
                        // HIGH-GAP FIX: unnecessary_copy — avoid std::string copy, use string_view
                        const std::string_view cls_name = cls.as<std::string>();
                        if (cls_name == "WRITE_SAFE") {
                            min_threshold = themis::security::OperationClass::WRITE_SAFE;
                            break;
                        }
                        if (cls_name == "DESTRUCTIVE") {
                            // DESTRUCTIVE < CRITICAL, keep searching for lower
                            min_threshold = themis::security::OperationClass::DESTRUCTIVE;
                        }
                    }
                    mode_cfg.approval_threshold = min_threshold;
                }

                applied = true;
                break;
            }
            if (applied) {
                operation_guard_ =
                    std::make_unique<themis::security::AiOperationGuard>(std::move(mode_cfg));
                spdlog::info(
                    "MCP ASL-7: agentic mode safety config applied from '{}' "
                    "(threshold={}, timeout={}s, auto_snapshot={}, dry_run_preview={})",
                    mode_yaml_path,
                    themis::security::operationClassName(operation_guard_->config().approval_threshold),
                    operation_guard_->config().approval_timeout_s,
                    operation_guard_->config().auto_snapshot,
                    operation_guard_->config().dry_run_preview);
            } else {
                spdlog::debug(
                    "MCP ASL-7: no 'agentic' mode with safety: block in '{}', "
                    "guard config unchanged", mode_yaml_path);
            }
        }
    } catch (const std::exception& ex) {
        spdlog::warn("MCP ASL-7: could not load mode YAML ({}), guard config unchanged", ex.what());
    }
}

McpServer::~McpServer() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), spdlog::warn(), spdlog::info(), registerDefaultTools(), registerDefaultResources(), registerDefaultPrompts(), setMessageHandler(), handleProtocolRequest(), handleRequest().
 */
void McpServer::start() {
    const auto weak_server = weak_from_this();
    if ((config_.enable_stdio || config_.enable_sse || config_.enable_websocket) &&
        weak_server.expired()) {
        throw std::logic_error("MCP transports require a shared-owned server");
    }
    bool expected = false;
    if (!is_running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        spdlog::warn("MCP Server already running");
        return;
    }

    spdlog::info("Starting MCP Server '{}' version {}", config_.server_name, config_.server_version);

    // Register default tools, resources, and prompts
    registerDefaultTools();
    registerDefaultResources();
    registerDefaultPrompts();

    const auto dispatch = [weak_server](const json& req) -> json {
        if (const auto server = weak_server.lock()) {
            return server->handleProtocolRequest(req);
        }
        return nullptr;
    };
    const auto network_dispatch = [weak_server](const json& req) -> json {
        if (const auto server = weak_server.lock()) {
            const RequestIdentity identity{{}, {}, {}, {}, server.get()};
            const RequestIdentityScope scope(identity);
            return server->handleRequest(req);
        }
        return nullptr;
    };

    // Initialize transports
    if (config_.enable_stdio) {
        stdio_transport_ = std::make_shared<StdioTransport>(io_context_, config_.stdio_buffer_size);
        // Defensive null guard: make_shared throws on OOM, so stdio_transport_
        // is always non-null here; the guard makes the invariant explicit for
        // static analyzers and future refactors.
        if (stdio_transport_) {
            stdio_transport_->setMessageHandler(dispatch);
            stdio_transport_->start();
            const auto stdio = std::static_pointer_cast<StdioTransport>(stdio_transport_);
            if (stdio->isRunning()) {
                spdlog::info("MCP stdio transport started");
            } else {
                spdlog::warn("MCP stdio transport disabled: no supported stdio reader is available on this platform");
            }
        } else {
            spdlog::error("MCP: stdio transport allocation failed — stdio disabled");
        }
    }

    if (config_.enable_sse) {
        sse_transport_ = std::make_shared<SseTransport>(io_context_, config_.sse_keepalive_ms);
        if (sse_transport_) {
            sse_transport_->setMessageHandler(network_dispatch);
            sse_transport_->start();
            spdlog::info("MCP SSE transport started");
        } else {
            spdlog::error("MCP: SSE transport allocation failed — SSE disabled");
        }
    }

    if (config_.enable_websocket) {
        ws_transport_ = std::make_shared<WebSocketTransport>(io_context_, config_.websocket_ping_interval_ms);
        if (ws_transport_) {
            ws_transport_->setMessageHandler(network_dispatch);
            ws_transport_->start();
            spdlog::info("MCP WebSocket transport started");
        } else {
            spdlog::error("MCP: WebSocket transport allocation failed — WebSocket disabled");
        }
    }

    spdlog::info("MCP Server started successfully");
}

/**
 * @brief Stop.
 * @details Calls: exchange(), spdlog::info().
 */
void McpServer::stop() {
    if (!is_running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    spdlog::info("Stopping MCP Server");

    if (stdio_transport_) {
        stdio_transport_->stop();
    }
    if (sse_transport_) {
        sse_transport_->stop();
    }
    if (ws_transport_) {
        ws_transport_->stop();
    }

    spdlog::info("MCP Server stopped");
}

/**
 * @brief Attach Http Server.
 * @param[in] http_server Input parameter.
 * @details Calls: spdlog::info().
 */
void McpServer::attachHttpServer(std::shared_ptr<HttpServer> http_server) {
    http_server_ = http_server;
    spdlog::info("MCP Server attached to HTTP server for SSE/WebSocket endpoints");
}

/**
 * @brief Attach Database.
 * @param[in] db Input parameter.
 * @details Calls: isOpen(), get(), themis::config::ConfigPathResolver::mapLegacyToNew(), std::filesystem::exists(), loadFromYAML(), spdlog::info(), spdlog::warn().
 */
void McpServer::attachDatabase(std::shared_ptr<RocksDBWrapper> db) {
    attachDatabase(std::move(db), false);
}

void McpServer::attachDatabase(std::shared_ptr<RocksDBWrapper> db,
                               bool fresh_v2_graph_storage) {
    std::unordered_map<std::string, PendingApprovalState> invalidated;
    {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);
        const auto claimed = std::any_of(
            pending_approvals_.begin(), pending_approvals_.end(),
            [](const auto& entry) { return entry.second.claimed; });
        if (claimed) {
            throw std::logic_error("Cannot attach database while an approval is executing");
        }

        invalidated.swap(pending_approvals_);
    }
    if (!invalidated.empty()) {
        spdlog::warn("AI Safety HILG: {} approvals invalidated by database attachment",
                     invalidated.size());
    }

    // Drop borrowers before replacing their backing database and indexes.
    query_engine_.reset();
    graph_mgr_.reset();
    schema_mgr_.reset();
    index_mgr_.reset();
    db_ = db;
    
    // Initialize SchemaManager with the database
    if (db && db->isOpen()) {
        // Create SecondaryIndexManager for index metadata
        index_mgr_ = std::make_shared<SecondaryIndexManager>(*db);
        
        // Create SchemaManager with database and index manager
        schema_mgr_ = std::make_unique<SchemaManager>(*db, index_mgr_.get());
        
        // Create GraphIndexManager for graph queries
        graph_mgr_ = std::make_shared<GraphIndexManager>(
            *db,
            fresh_v2_graph_storage
                ? GraphIndexManager::StorageMode::FreshV2
                : GraphIndexManager::StorageMode::Legacy);
        
        // Create QueryEngine for AQL execution
        // Note: VectorIndexManager and SpatialIndexManager are optional
        query_engine_ = std::make_unique<QueryEngine>(*db, *index_mgr_, *graph_mgr_);
        
        // Initialize PromptManager and load system prompts
        prompt_mgr_ = std::make_unique<themis::prompt_engineering::PromptManager>();
        
        // Try to load prompts from YAML file
        std::string prompt_file = themis::config::ConfigPathResolver::mapLegacyToNew("config/llm_system_prompts.yaml");
        // Fall back to legacy path if new one doesn't exist
        if (!std::filesystem::exists(prompt_file)) {
            prompt_file = "config/llm_system_prompts.yaml";
        }
        size_t loaded = prompt_mgr_->loadFromYAML(prompt_file);
        if (loaded > 0) {
            spdlog::info("MCP Server loaded {} system prompts from {}", loaded, prompt_file);
        } else {
            spdlog::warn("MCP Server could not load system prompts from {}", prompt_file);
        }
        
        spdlog::info("MCP Server attached to RocksDB database with SchemaManager, QueryEngine, and PromptManager initialized");
    } else {
        spdlog::info("MCP Server attached to RocksDB database (not open yet)");
    }
    for (const auto& [id, approval] : invalidated) {
        const auto& binding = *approval.binding;
        logAiEvent(themis::utils::SecurityEventType::AI_OPERATION_DENIED,
                   binding.tool_name, binding.ai_session_id,
                   {{"operation_id", id}, {"requested_by", binding.requester_id},
                    {"outcome", "DATABASE_REATTACHED"}});
    }
}

void McpServer::attachTenantEntityOperationService(
    std::shared_ptr<TenantEntityOperationService> service) {
    if (isRunning()) {
        throw std::logic_error(
            "Tenant entity service must be attached before MCP transports start");
    }
    std::lock_guard<std::mutex> lock(registry_mutex_);
    tenant_entity_service_ = std::move(service);
}

void McpServer::setAuthorizationProviders(
    std::shared_ptr<AuthMiddleware> auth_middleware,
    std::shared_ptr<const metadata::IMetadataSecurityProvider> metadata_provider,
    PolicyEngine* policy_engine,
    std::string database_tenant_id) {
    if (isRunning()) {
        throw std::logic_error(
            "MCP authorization providers must be attached before transports start");
    }
    auth_middleware_ = std::move(auth_middleware);
    metadata_security_provider_ = std::move(metadata_provider);
    policy_engine_ = policy_engine;
    database_tenant_id_ = std::move(database_tenant_id);
}

/**
 * @brief ============================================================================ ASL-12: AI Session Audit Trail — setAuditLogger + logAiEvent Docs: docs/de/security/ai_safety/AI_SAFETY_AUDIT_TRAIL.
 * @param[in] logger Input parameter.
 * @details md Roadmap: src/security/ROADMAP.md § Phase 4 (ASL-12) ============================================================================ Calls: std::move().
 */

void McpServer::setAuditLogger(std::shared_ptr<themis::utils::AuditLogger> logger) {
    audit_logger_ = std::move(logger);
}

/**
 * @brief Log Ai Event.
 * @param[in] type Input parameter.
 * @param[in] tool_name Name of the tool.
 * @param[in] ai_session_id Identifier of the ai session.
 * @param[in] details Input parameter.
 * @details Calls: logSecurityEvent().
 */
void McpServer::logAiEvent(
    themis::utils::SecurityEventType type,
    const std::string&               tool_name,
    const std::string&               ai_session_id,
    const nlohmann::json&            details
) {
    if (!audit_logger_) [[unlikely]] {
        return;
    }
    auto& audit_logger = *audit_logger_;
    audit_logger.logSecurityEvent(
        type,
        ai_session_id,
        "mcp://" + tool_name,
        details
    );
}

// ============================================================================
// AI Orchestrator Integration
// ============================================================================

#ifdef THEMIS_ENABLE_LLM
/**
 * @brief Attach Orchestrator.
 * @param[in] orchestrator Input parameter.
 * @details Calls: std::move(), spdlog::warn(), registerTool(), toolLLMOrchestrate(), toolLLMListModes(), modePack(), spdlog::info(), size().
 */
void McpServer::attachOrchestrator(std::shared_ptr<themis::llm::AIOrchestrator> orchestrator) {
    orchestrator_ = std::move(orchestrator);
    if (!orchestrator_) {
        spdlog::warn("MCP Server: attachOrchestrator called with null orchestrator");
        return;
    }
    auto& orchestrator_ref = *orchestrator_;

    // Register llm_orchestrate: run a named pipeline mode via the orchestrator
    registerTool("llm_orchestrate",
        "Execute a named LLM pipeline mode (ask, edit, rag, agentic, ethics, …) "
        "using the ThemisDB AI Orchestrator. Supports YAML-configured retrieval, "
        "tool use, budgets and observability.",
        {
            {"type", "object"},
            {"properties", {
                {"query",   {{"type", "string"}, {"description", "The user query or instruction"}}},
                {"mode",    {{"type", "string"}, {"description",
                              "Mode id (ask, edit, rag, agentic, ethics, multi_agent, …). "
                              "Omit to use the pack's default mode."}}},
                {"request_id", {{"type", "string"}, {"description", "Optional request id for tracing"}}},
                {"max_tokens", {{"type", "integer"}, {"description", "Override max tokens for this request"}}},
                {"temperature", {{"type", "number"}, {"description", "Override temperature for this request"}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolLLMOrchestrate(args); });

    // Register llm_list_modes: enumerate available orchestration modes
    registerTool("llm_list_modes",
        "List all LLM orchestration modes available in the loaded ModePack, "
        "including their descriptions, retrieval settings, tool permissions and budgets.",
        {
            {"type", "object"},
            {"properties", {}}
        },
        [this](const json& args) { return toolLLMListModes(args); });

    const auto& pack = orchestrator_ref.modePack();
    spdlog::info("MCP Server: AIOrchestrator attached (pack='{}' v{}, {} mode(s), default='{}')",
                 pack.name, pack.version,pack.modes.size(), pack.default_mode);
}
#endif

// ============================================================================
// Tool Registration
// ============================================================================

/**
 * @brief Register Tool.
 * @param[in] name Input parameter.
 * @param[in] description Input parameter.
 * @param[in] input_schema Input parameter.
 * @param[in] handler Input parameter.
 * @details Calls: std::move(), spdlog::debug().
 */
void McpServer::registerTool(const std::string& name, const std::string& description,
                              const json& input_schema, ToolHandler handler) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto handler_identity =
            tools_revision_.fetch_add(1, std::memory_order_release) + 1;
        tools_[name] = {
            description, input_schema, std::move(handler), handler_identity, false};
        approval_handler_identities_.erase(name);
    }
    spdlog::debug("Registered MCP tool: {}", name);
}

void McpServer::registerApprovalBoundTool(
    const std::string& name,
    const std::string& description,
    const json& input_schema,
    ToolHandler handler) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto handler_identity =
            tools_revision_.fetch_add(1, std::memory_order_release) + 1;
        tools_[name] = {
            description, input_schema, std::move(handler), handler_identity, true};
        approval_handler_identities_[name] = handler_identity;
    }
    spdlog::debug("Registered approval-bound MCP tool: {}", name);
}

/**
 * @brief Unregister Tool.
 * @param[in] name Input parameter.
 * @details Calls: erase(), spdlog::debug().
 */
void McpServer::unregisterTool(const std::string& name) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        if (tools_.erase(name) != 0) {
            approval_handler_identities_.erase(name);
            tools_revision_.fetch_add(1, std::memory_order_release);
        }
    }
    spdlog::debug("Unregistered MCP tool: {}", name);
}

// ============================================================================
// Resource Registration
// ============================================================================

/**
 * @brief Register Resource.
 * @param[in] uri Input parameter.
 * @param[in] description Input parameter.
 * @param[in] mime_type Input parameter.
 * @param[in] handler Input parameter.
 * @details Calls: std::move(), spdlog::debug().
 */
void McpServer::registerResource(const std::string& uri, const std::string& description,
                                  const std::string& mime_type, ResourceHandler handler) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        resources_[uri] = {description, mime_type, std::move(handler)};
        resources_revision_.fetch_add(1, std::memory_order_release);
    }
    spdlog::debug("Registered MCP resource: {}", uri);
}

/**
 * @brief Unregister Resource.
 * @param[in] uri Input parameter.
 * @details Calls: erase(), spdlog::debug().
 */
void McpServer::unregisterResource(const std::string& uri) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        if (resources_.erase(uri) != 0) {
            resources_revision_.fetch_add(1, std::memory_order_release);
        }
    }
    spdlog::debug("Unregistered MCP resource: {}", uri);
}

// ============================================================================
// Prompt Registration
// ============================================================================

/**
 * @brief Register Prompt.
 * @param[in] name Input parameter.
 * @param[in] description Input parameter.
 * @param[in] arguments_schema Input parameter.
 * @param[in] handler Input parameter.
 * @details Calls: std::move(), spdlog::debug().
 */
void McpServer::registerPrompt(const std::string& name, const std::string& description,
                                const json& arguments_schema, PromptHandler handler) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        prompts_[name] = {description, arguments_schema, std::move(handler)};
        prompts_revision_.fetch_add(1, std::memory_order_release);
    }
    spdlog::debug("Registered MCP prompt: {}", name);
}

/**
 * @brief Unregister Prompt.
 * @param[in] name Input parameter.
 * @details Calls: erase(), spdlog::debug().
 */
void McpServer::unregisterPrompt(const std::string& name) {
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        if (prompts_.erase(name) != 0) {
            prompts_revision_.fetch_add(1, std::memory_order_release);
        }
    }
    spdlog::debug("Unregistered MCP prompt: {}", name);
}

// ============================================================================
// Request Handling
// ============================================================================

/**
 * @brief Handle Request.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: contains(), createError(), json::object(), handleInitialize(), handleToolsList(), handleToolsCall(), handleResourcesList(), handleResourcesRead().
 */
json McpServer::handleRequest(const json& request) {
    json id = nullptr;
    auto respond = [&id](json response) {
        response["id"] = id;
        return response;
    };

    try {
        if (!request.is_object() || !request.contains("jsonrpc") || request["jsonrpc"] != "2.0") {
            return respond(createError(-32600, "Invalid Request: missing or invalid 'jsonrpc' field"));
        }
        if (request.contains("id")) {
            if (!request["id"].is_string() && !request["id"].is_number_integer()) {
                return respond(createError(-32600, "Invalid Request: invalid 'id' field"));
            }
            id = request["id"];
        }
        if (!request.contains("method") || !request["method"].is_string()) {
            return respond(createError(-32600, "Invalid Request: missing or invalid 'method' field"));
        }

        std::string method = request["method"];
        if (!request.contains("id")) {
            return nullptr;
        }

        json params = request.contains("params") ? request["params"] : json::object();
        if (!params.is_object()) {
            return respond(createError(-32602, "Invalid params: expected an object"));
        }

        if (method == "initialize") {
            return respond(handleInitialize(params));
        } else if (method == "server/discover") {
            return respond(createSuccessResponse({
                {"supportedVersions", {kProtocolVersion}},
                {"capabilities", {
                    {"tools", json::object()},
                    {"resources", json::object()},
                    {"prompts", json::object()}
                }},
                {"_meta", {
                    {"io.modelcontextprotocol/serverInfo", {
                        {"name", config_.server_name},
                        {"version", config_.server_version}
                    }}
                }}
            }));
        } else if (method == "ping") {
            return respond(createSuccessResponse(json::object()));
        } else if (method == "tools/list") {
            return respond(handleToolsList(params));
        } else if (method == "tools/call") {
            return respond(handleToolsCall(params));
        } else if (method == "resources/list") {
            return respond(handleResourcesList(params));
        } else if (method == "resources/read") {
            return respond(handleResourcesRead(params));
        } else if (method == "prompts/list") {
            return respond(handlePromptsList(params));
        } else if (method == "prompts/get") {
            return respond(handlePromptsGet(params));
        } else {
            return respond(createError(-32601, "Method not found: " + method));
        }
    } catch (const std::exception& e) {
        logTransportError("MCP request dispatch failed", e);
        return respond(createError(-32603, "Internal error"));
    }
}

json McpServer::handleProtocolRequest(const json& request) {
    return handleProtocolRequestImpl(request, {}, {}, {}, {}, false);
}

json McpServer::handleProtocolRequest(
    const json& request, const std::string& authenticated_principal) {
    return handleProtocolRequest(request, authenticated_principal, std::string{}, {});
}

json McpServer::handleProtocolRequest(
    const json& request, const std::string& authenticated_principal,
    const std::string& authenticated_tenant,
    const std::vector<std::string>& authenticated_groups,
    const std::string& credential_revision_handle) {
    return handleProtocolRequestImpl(request, authenticated_principal,
        authenticated_tenant, authenticated_groups, credential_revision_handle, true);
}

json McpServer::handleProtocolRequestImpl(
    const json& request, const std::string& authenticated_principal,
    const std::string& authenticated_tenant,
    const std::vector<std::string>& authenticated_groups,
    const std::string& credential_revision_handle, bool network_request) {
    const RequestIdentity request_identity{
        authenticated_principal, authenticated_tenant, authenticated_groups,
        credential_revision_handle, network_request ? this : nullptr};
    const RequestIdentityScope identity_scope(request_identity);
    json id = nullptr;
    const bool has_id = request.is_object() && request.contains("id");
    if (has_id && (request["id"].is_string() || request["id"].is_number_integer())) {
        id = request["id"];
    }
    const bool notification = !has_id && request.is_object() &&
        request.contains("jsonrpc") && request["jsonrpc"] == "2.0" &&
        request.contains("method") && request["method"].is_string() &&
        (!request.contains("params") || request["params"].is_structured());

    auto error_response = [this, &id, notification](int code, const std::string& message,
                                json data = nullptr) {
        if (notification) {
            spdlog::warn("MCP notification rejected: {}", message);
            return json(nullptr);
        }
        json response = createError(code, message);
        response["id"] = id;
        if (!data.is_null()) {
            response["error"]["data"] = std::move(data);
        }
        return response;
    };

    if (!request.is_object() || !request.contains("jsonrpc") ||
        !request["jsonrpc"].is_string() || request["jsonrpc"] != "2.0" ||
        !request.contains("method") || !request["method"].is_string()) {
        return error_response(-32600, "Invalid Request");
    }
    if (has_id && id.is_null()) {
        return error_response(-32600, "Invalid Request: invalid 'id' field");
    }
    if (request["method"] == "initialize") {
        return error_response(
            -32601, "Method not found: initialize",
            {{"supported", {kProtocolVersion}}});
    }

    const json params = request.value("params", json::object());
    if (!params.is_object() || !params.contains("_meta") ||
        !params["_meta"].is_object()) {
        return error_response(-32600, "Invalid Request: missing request metadata");
    }
    const auto& meta = params["_meta"];
    constexpr auto kProtocolVersionKey = "io.modelcontextprotocol/protocolVersion";
    constexpr auto kClientInfoKey = "io.modelcontextprotocol/clientInfo";
    constexpr auto kClientCapabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
    if (!meta.contains(kProtocolVersionKey) ||
        !meta[kProtocolVersionKey].is_string()) {
        return error_response(-32600, "Invalid Request: missing protocol version metadata");
    }
    const std::string requested_version = meta[kProtocolVersionKey].get<std::string>();
    if (requested_version != kProtocolVersion) {
        return error_response(
            -32022, "Unsupported protocol version",
            {{"supported", {kProtocolVersion}}, {"requested", requested_version}});
    }
    if (!meta.contains(kClientCapabilitiesKey) ||
        !meta[kClientCapabilitiesKey].is_object() ||
        (meta.contains(kClientInfoKey) && !meta[kClientInfoKey].is_object())) {
        return error_response(-32600, "Invalid Request: invalid client metadata");
    }

    json response = handleRequest(request);
    if (response.is_object() && response.contains("result") &&
        response["result"].is_object()) {
        response["result"]["resultType"] = "complete";
        const auto& method = request["method"];
        if (method == "server/discover" || method == "tools/list" ||
            method == "resources/list" || method == "prompts/list") {
            response["result"]["ttlMs"] = 0;
            response["result"]["cacheScope"] = "private";
        }
        if (method == "prompts/list") {
            for (auto& prompt : response["result"]["prompts"]) {
                auto& schema = prompt["arguments"];
                if (schema.is_array()) {
                    continue;
                }
                if (!schema.is_object() ||
                    (schema.contains("properties") && !schema["properties"].is_object()) ||
                    (schema.contains("required") && !schema["required"].is_array())) {
                    spdlog::error("Invalid MCP prompt argument schema for {}", prompt["name"].dump());
                    return error_response(-32603, "Invalid prompt argument schema");
                }
                json arguments = json::array();
                if (schema.contains("properties")) {
                    for (auto it = schema["properties"].begin(); it != schema["properties"].end(); ++it) {
                        json argument = {{"name", it.key()}};
                        if (it.value().is_object() && it.value().contains("description") &&
                            it.value()["description"].is_string()) {
                            argument["description"] = it.value()["description"];
                        }
                        if (schema.contains("required")) {
                            argument["required"] = std::find(schema["required"].begin(),
                                schema["required"].end(), json(it.key())) != schema["required"].end();
                        }
                        arguments.push_back(std::move(argument));
                    }
                }
                schema = std::move(arguments);
            }
        }
    }
    return response;
}

/**
 * @brief Handle Initialize.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: store(), contains(), dump(), spdlog::info(), createSuccessResponse().
 */
json McpServer::handleInitialize(const json& params) {
    const std::string client_info = params.contains("clientInfo")
        ? params["clientInfo"].dump()
        : std::string{};
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        client_info_ = client_info;
    }
    initialized_.store(true, std::memory_order_release);

    json capabilities = {
        {"tools", {{"listChanged", false}}},
        {"resources", {{"subscribe", false}, {"listChanged", false}}},
        {"prompts", {{"listChanged", false}}}
    };

    json result = {
        {"protocolVersion", "2024-11-05"},
        {"capabilities", capabilities},
        {"serverInfo", {
            {"name", config_.server_name},
            {"version", config_.server_version}
        }}
    };

    spdlog::info("MCP initialized for client: {}", client_info);
    return createSuccessResponse(result);
}

std::optional<json> McpServer::authorizeMetadataRead() const {
    if (!current_request_identity) {
        return std::nullopt;
    }

    const auto& identity = *current_request_identity;
    if (identity.principal_id.empty() || identity.tenant_id.empty()) {
        return authorizationError(
            "MCP_VERIFIED_IDENTITY_REQUIRED",
            "Metadata access requires a verified principal and tenant");
    }
    if (!database_tenant_id_.empty() &&
        identity.tenant_id != database_tenant_id_) {
        return authorizationError(
            "MCP_TENANT_MISMATCH",
            "Verified tenant does not own this database");
    }
    if (const auto stale = revalidateNetworkCredential()) {
        return stale;
    }
    if (!metadata_security_provider_) {
        return authorizationError(
            "MCP_METADATA_PROVIDER_UNAVAILABLE",
            "Metadata authorization provider is not configured");
    }
    try {
        metadata_security_provider_->assertPermission(
            identity.principal_id, metadata::MetadataOperation::READ_SCHEMA, "*");
    } catch (const metadata::MetadataAccessDeniedException&) {
        return authorizationError(
            "MCP_METADATA_ACCESS_DENIED",
            "Metadata schema permission denied");
    } catch (const std::exception&) {
        return authorizationError(
            "MCP_METADATA_PROVIDER_FAILED",
            "Metadata authorization provider failed");
    }
    return std::nullopt;
}

std::optional<json> McpServer::authorizeQueryExecution(
    const json& args) const {
    if (!current_request_identity) {
        return std::nullopt;
    }

    for (const auto* identity_field :
         {"principal", "principal_id", "tenant", "tenant_id",
          "user_id", "credential_revision_handle", "groups"}) {
        if (args.contains(identity_field)) {
            return authorizationError(
                "MCP_CALLER_IDENTITY_IN_ARGUMENTS",
                "Caller identity must come from transport authentication");
        }
    }

    const auto& identity = *current_request_identity;
    if (identity.principal_id.empty() || identity.tenant_id.empty()) {
        return authorizationError(
            "MCP_VERIFIED_IDENTITY_REQUIRED",
            "Query execution requires a verified principal and tenant");
    }
    if (!database_tenant_id_.empty() &&
        identity.tenant_id != database_tenant_id_) {
        return authorizationError(
            "MCP_TENANT_MISMATCH",
            "Verified tenant does not own this database");
    }
    if (const auto stale = revalidateNetworkCredential()) {
        return stale;
    }
    if (!policy_engine_) {
        return authorizationError(
            "MCP_QUERY_POLICY_UNAVAILABLE",
            "Tenant collection policy provider is not configured");
    }
    if (!args.contains("query") || !args["query"].is_string()) {
        return authorizationError(
            "MCP_QUERY_INVALID",
            "A string query is required");
    }

    const std::string query = args["query"].get<std::string>();
    std::string language = args.value("language", "aql");
    if (language == "auto") {
        std::string upper_query = query;
        std::transform(
            upper_query.begin(), upper_query.end(), upper_query.begin(),
            [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
        if (upper_query.find("FOR ") != std::string::npos &&
            upper_query.find("RETURN") != std::string::npos) {
            language = "aql";
        } else if (upper_query.find("SELECT") != std::string::npos) {
            language = "sql";
        } else if (upper_query.find("MATCH") != std::string::npos) {
            language = "cypher";
        } else {
            language = "aql";
        }
    }

    std::string aql_query = query;
    if (language == "sql") {
        query::SQLParser parser;
        const auto parsed = parser.parse(query);
        if (!parsed) {
            return authorizationError("MCP_QUERY_INVALID", "SQL query cannot be parsed");
        }
        query::SQLToAQLTranspiler transpiler;
        const auto transpiled = transpiler.transpile(*parsed);
        if (!transpiled) {
            return authorizationError(
                "MCP_QUERY_INVALID", "SQL query cannot be translated to AQL");
        }
        aql_query = *transpiled;
    } else if (language == "cypher") {
        query::CypherParser parser;
        const auto parsed = parser.parse(query);
        if (!parsed) {
            return authorizationError("MCP_QUERY_INVALID", "Cypher query cannot be parsed");
        }
        query::CypherToAQLTranspiler transpiler;
        const auto transpiled = transpiler.transpile(*parsed);
        if (!transpiled) {
            return authorizationError(
                "MCP_QUERY_INVALID", "Cypher query cannot be translated to AQL");
        }
        aql_query = *transpiled;
    } else if (language != "aql") {
        return authorizationError("MCP_QUERY_INVALID", "Unsupported query language");
    }

    query::AQLParser parser;
    const auto parsed = parser.parse(aql_query);
    if (!parsed || !*parsed) {
        return authorizationError("MCP_QUERY_INVALID", "AQL query cannot be parsed");
    }

    std::unordered_set<std::string> collections;
    const auto collect_collections = [&collections](
                                         const auto& self, const json& value) -> void {
        if (value.is_object()) {
            if (value.contains("type") && value["type"].is_string() &&
                value["type"] == "for" &&
                value.contains("collection") && value["collection"].is_string()) {
                collections.insert(value["collection"].get<std::string>());
            }
            for (const auto& [unused, child] : value.items()) {
                (void)unused;
                self(self, child);
            }
        } else if (value.is_array()) {
            for (const auto& child : value) {
                self(self, child);
            }
        }
    };
    collect_collections(collect_collections, (*parsed)->toJSON());
    collections.erase("");
    if (collections.empty()) {
        return authorizationError(
            "MCP_QUERY_SCOPE_REQUIRED",
            "Query must address at least one explicit collection");
    }

    try {
        for (const auto& collection : collections) {
            const auto decision = policy_engine_->authorizeTenantCollection(
                identity.principal_id, identity.tenant_id, collection, "read");
            if (!decision.allowed || !decision.grant ||
                decision.grant->principal != identity.principal_id ||
                decision.grant->tenant_id != identity.tenant_id ||
                decision.grant->collection != collection ||
                decision.grant->action != "read") {
                return authorizationError(
                    "MCP_QUERY_ACCESS_DENIED",
                    "Exact tenant collection read permission denied");
            }
        }
    } catch (const std::exception&) {
        return authorizationError(
            "MCP_QUERY_POLICY_FAILED",
            "Tenant collection authorization failed");
    }
    return std::nullopt;
}

std::optional<json> McpServer::revalidateNetworkCredential() const {
    if (!current_request_identity) {
        return std::nullopt;
    }
    if (!auth_middleware_) {
        return authorizationError(
            "MCP_CREDENTIAL_PROVIDER_UNAVAILABLE",
            "Credential currentness provider is not configured", 503);
    }

    const auto& identity = *current_request_identity;
    AuthMiddleware::CredentialFenceRequirement requirement{
        identity.credential_revision_handle,
        identity.principal_id,
        identity.tenant_id,
        "admin"
    };
    if (!auth_middleware_->acquireCredentialCommitFence({requirement})) {
        return authorizationError(
            "MCP_CREDENTIAL_STALE",
            "Credential is no longer current", 401);
    }
    return std::nullopt;
}

/**
 * @brief Handle Tools List.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: json::array(), push_back(), createSuccessResponse().
 */
json McpServer::handleToolsList(const json& params) {
    json tools_list = json::array();
    if (networkHandlerDispatch(this, current_request_identity)) {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        for (const auto& [name, info] : tools_) {
            if (!info.network_authorized) {
                continue;
            }
            tools_list.push_back({
                {"name", name},
                {"description", info.description},
                {"inputSchema", info.input_schema}
            });
        }
        return createSuccessResponse({{"tools", tools_list}});
    }
    std::lock_guard<std::mutex> lock(registry_mutex_);
    for (const auto& [name, info] : tools_) {
        tools_list.push_back({
            {"name", name},
            {"description", info.description},
            {"inputSchema", info.input_schema}
        });
    }

    return createSuccessResponse({{"tools", tools_list}});
}

/**
 * @brief Handle Tools Call.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: contains(), createError(), find(), end(), json::object(), handler(), createSuccessResponse(), dump().
 */
json McpServer::handleToolsCall(const json& params) {
    if (!params.contains("name") || !params["name"].is_string()) {
        return createError(-32602, "Invalid params: missing or invalid 'name'");
    }

    std::string name = params["name"];
    ToolHandler handler;
    std::uint64_t handler_identity = 0;
    bool approval_bound = false;
    bool network_authorized = false;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto it = tools_.find(name);
        if (it == tools_.end()) {
            return createError(-32602, "Tool not found: " + name);
        }
        handler = it->second.handler;
        handler_identity = it->second.handler_identity;
        approval_bound = it->second.approval_bound;
        network_authorized = it->second.network_authorized;
    }
    if (networkHandlerDispatch(this, current_request_identity) &&
        !network_authorized) {
        return createError(-32602, "Tool not found: " + name);
    }

    json args = params.contains("arguments") ? params["arguments"] : json::object();
    if (!args.is_object()) {
        return createError(-32602, "Invalid params: 'arguments' must be an object");
    }
    if (current_request_identity && network_authorized) {
        std::optional<json> authorization_failure;
        if (name == "get_schema") {
            authorization_failure = authorizeMetadataRead();
        } else if (name == "query") {
            authorization_failure = authorizeQueryExecution(args);
        }
        if (authorization_failure) {
            return *authorization_failure;
        }
    }
    
    // Guard against an empty/null std::function stored for this tool.
    // Calling an empty std::function throws std::bad_function_call; we
    // catch that below, but making the guard explicit surfaces registration
    // bugs as a distinct, unambiguous error code.
    if (!handler) {
        return createError(-32601, "Tool handler not available: " + name);
    }
    try {
        if (network_authorized) {
            if (const auto stale = revalidateNetworkCredential()) {
                return *stale;
            }
        }
        const RequestIdentity request_identity = current_request_identity
            ? *current_request_identity
            : RequestIdentity{};
        const ToolDispatch dispatch{
            this, name, handler, request_identity,
            handler_identity, approval_bound};
        const ToolDispatchScope scope(dispatch);
        json result = handler(args);
        const bool is_error = result.is_object() &&
            (result.value("status", json()) == "error" ||
             result.value("status", json()) == "blocked" ||
             (result.contains("error") && !result["error"].is_null() &&
              result["error"] != ""));
        return createSuccessResponse({
            {"content", {{{"type", "text"}, {"text", result.dump()}}}},
            {"isError", is_error}
        });
    } catch (const std::exception& e) {
        logTransportError("MCP tool handler failed", e);
        return createSuccessResponse({
            {"content", {{{"type", "text"}, {"text", "Tool execution failed"}}}},
            {"isError", true}
        });
    }
}

/**
 * @brief Handle Resources List.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: json::array(), push_back(), createSuccessResponse().
 */
json McpServer::handleResourcesList(const json& params) {
    json resources_list = json::array();
    if (networkHandlerDispatch(this, current_request_identity)) {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        for (const auto& [uri, info] : resources_) {
            if (!info.network_authorized) {
                continue;
            }
            resources_list.push_back({
                {"uri", uri},
                {"name", uri},
                {"description", info.description},
                {"mimeType", info.mime_type}
            });
        }
        return createSuccessResponse({{"resources", resources_list}});
    }
    std::lock_guard<std::mutex> lock(registry_mutex_);
    for (const auto& [uri, info] : resources_) {
        resources_list.push_back({
            {"uri", uri},
            {"name", uri},
            {"description", info.description},
            {"mimeType", info.mime_type}
        });
    }

    return createSuccessResponse({{"resources", resources_list}});
}

/**
 * @brief Handle Resources Read.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: contains(), createError(), find(), end(), handler(), createSuccessResponse(), dump(), std::string().
 */
json McpServer::handleResourcesRead(const json& params) {
    if (!params.contains("uri") || !params["uri"].is_string()) {
        return createError(-32602, "Invalid params: missing or invalid 'uri'");
    }

    std::string uri = params["uri"];
    ResourceInfo resource;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto it = resources_.find(uri);
        if (it == resources_.end()) {
            return createError(-32602, "Resource not found: " + uri);
        }
        resource = it->second;
    }
    if (networkHandlerDispatch(this, current_request_identity) &&
        !resource.network_authorized) {
        return createError(-32602, "Resource not found: " + uri);
    }

    // Guard against an empty/null std::function stored for this resource.
    if (!resource.handler) {
        return createError(-32601, "Resource handler not available: " + uri);
    }
    if (current_request_identity && resource.network_authorized &&
        uri == "schema://database") {
        if (const auto denied = authorizeMetadataRead()) {
            return *denied;
        }
    }
    try {
        if (resource.network_authorized) {
            if (const auto stale = revalidateNetworkCredential()) {
                return *stale;
            }
        }
        json content = resource.handler(uri);
        return createSuccessResponse({
            {"contents", {{
                {"uri", uri},
                {"mimeType", resource.mime_type},
                {"text", content.dump()}
            }}}
        });
    } catch (const std::exception& e) {
        logTransportError("MCP resource handler failed", e);
        return createError(-32000, "Resource read failed");
    }
}

/**
 * @brief Handle Prompts List.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: json::array(), push_back(), createSuccessResponse().
 */
json McpServer::handlePromptsList(const json& params) {
    json prompts_list = json::array();
    if (networkHandlerDispatch(this, current_request_identity)) {
        return createSuccessResponse({{"prompts", prompts_list}});
    }
    std::lock_guard<std::mutex> lock(registry_mutex_);
    for (const auto& [name, info] : prompts_) {
        prompts_list.push_back({
            {"name", name},
            {"description", info.description},
            {"arguments", info.arguments_schema}
        });
    }

    return createSuccessResponse({{"prompts", prompts_list}});
}

/**
 * @brief Handle Prompts Get.
 * @param[in] params Input parameter.
 * @return Return value.
 * @details Calls: contains(), createError(), find(), end(), json::object(), handler(), createSuccessResponse(), std::string().
 */
json McpServer::handlePromptsGet(const json& params) {
    if (!params.contains("name") || !params["name"].is_string()) {
        return createError(-32602, "Invalid params: missing or invalid 'name'");
    }

    std::string name = params["name"];
    if (networkHandlerDispatch(this, current_request_identity)) {
        return createError(-32602, "Prompt not found: " + name);
    }
    PromptHandler handler;
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto it = prompts_.find(name);
        if (it == prompts_.end()) {
            return createError(-32602, "Prompt not found: " + name);
        }
        handler = it->second.handler;
    }

    json args = params.contains("arguments") ? params["arguments"] : json::object();
    if (!args.is_object()) {
        return createError(-32602, "Invalid params: 'arguments' must be an object");
    }
    // Guard against an empty/null std::function stored for this prompt.
    if (!handler) {
        return createError(-32601, "Prompt handler not available: " + name);
    }
    try {
        json messages = handler(name, args);
        return createSuccessResponse({{"messages", messages}});
    } catch (const std::exception& e) {
        logTransportError("MCP prompt handler failed", e);
        return createError(-32000, "Prompt execution failed");
    }
}

// ============================================================================
// Default Tool Handlers (Stubs)
// ============================================================================

/**
 * @brief Register Default Tools.
 * @details Calls: registerTool(), toolQuery(), toolPutEntity(), toolGetEntity(), toolDeleteEntity(), toolGetSchema(), toolGetStats(), toolCreateIndex().
 */
void McpServer::registerDefaultTools() {
    // Query tool
    registerTool("query", "Execute AQL, Cypher, or SQL query on ThemisDB",
        {
            {"type", "object"},
            {"properties", {
                {"query", {{"type", "string"}, {"description", "Query string"}}},
                {"language", {{"type", "string"}, {"enum", {"aql", "cypher", "sql", "auto"}}, {"default", "aql"}, {"description", "Query language (aql=full support, others pending)"}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolQuery(args); });

    // Entity operations
    registerApprovalBoundTool("put_entity", "Create or update an entity",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"},
                                {"description", "Logical tenant collection"}}},
                {"key", {{"type", "string"},
                         {"description", "Unqualified entity primary key"}}},
                {"value", {{"type", "object"}}}
            }},
            {"required", {"collection", "key", "value"}}
        },
        [this](const json& args) { return toolPutEntity(args); });

    registerTool("get_entity", "Retrieve an entity by key",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"}}},
                {"key", {{"type", "string"},
                         {"description", "Unqualified entity primary key"}}}
            }},
            {"required", {"collection", "key"}}
        },
        [this](const json& args) { return toolGetEntity(args); });

    registerApprovalBoundTool("delete_entity", "Delete an entity by key",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"}}},
                {"key", {{"type", "string"},
                         {"description", "Unqualified entity primary key"}}},
                {"dry_run", {{"type", "boolean"}, {"default", false},
                             {"description", "AI Safety: preview the delete without executing it (Phase 1 guard)"}}}
            }},
            {"required", {"collection", "key"}}
        },
        [this](const json& args) { return toolDeleteEntity(args); });

    // Schema and stats
    registerTool("get_schema", "Get database schema information",
        {{"type", "object"}, {"properties", {}}},
        [this](const json& args) { return toolGetSchema(args); });

    registerTool("get_stats", "Get database statistics",
        {{"type", "object"}, {"properties", {}}},
        [this](const json& args) { return toolGetStats(args); });

    registerTool("create_index", "Create a database index",
        {
            {"type", "object"},
            {"properties", {
                {"table", {{"type", "string"}, {"description", "Table/collection name"}}},
                {"column", {{"type", "string"}, {"description", "Column/property name"}}},
                {"type", {{"type", "string"}, {"enum", {"regular", "range", "sparse", "geo", "fulltext", "ttl"}}, {"default", "regular"}, {"description", "Index type"}}},
                {"unique", {{"type", "boolean"}, {"default", false}, {"description", "Unique constraint (for regular/sparse indexes)"}}},
                {"ttl_seconds", {{"type", "integer"}, {"description", "TTL in seconds (for ttl index type)"}}},
                {"fulltext_config", {{"type", "object"}, {"description", "Fulltext configuration (for fulltext index type)"}}}
            }},
            {"required", {"table", "column"}}
        },
        [this](const json& args) { return toolCreateIndex(args); });

    registerTool("drop_index", "Drop a database index",
        {
            {"type", "object"},
            {"properties", {
                {"table", {{"type", "string"}, {"description", "Table/collection name"}}},
                {"column", {{"type", "string"}, {"description", "Column/property name"}}},
                {"type", {{"type", "string"}, {"enum", {"regular", "range", "sparse", "geo", "fulltext", "ttl"}}, {"default", "regular"}, {"description", "Index type"}}},
                {"dry_run", {{"type", "boolean"}, {"default", false},
                             {"description", "AI Safety: preview the drop without executing it (Phase 1 guard)"}}}
            }},
            {"required", {"table", "column"}}
        },
        [this](const json& args) { return toolDropIndex(args); });

    registerTool("list_indexes", "List all database indexes",
        {
            {"type", "object"},
            {"properties", {}}
        },
        [this](const json& args) { return toolListIndexes(args); });

    // ASL-11: AI snapshot cleanup tool
    registerTool("ai_cleanup_snapshots",
        "Snapshot cleanup is unavailable until authorization and safe coordination are implemented",
        {{"type", "object"}, {"properties", json::object()}},
        [this](const json& args) { return toolAiCleanupSnapshots(args); });

    // ========================================================================
    // LLM Tools (NEW)
    // ========================================================================
    
    #ifdef THEMIS_ENABLE_LLM
    registerTool("llm_complete", "Generate text completion using LLM",
        {
            {"type", "object"},
            {"properties", {
                {"prompt", {{"type", "string"}, {"description", "Text prompt for generation"}}},
                {"max_tokens", {{"type", "integer"}, {"description", "Maximum tokens to generate"}, {"default", 512}}},
                {"temperature", {{"type", "number"}, {"description", "Sampling temperature (0.0-2.0)"}, {"default", 0.7}}}
            }},
            {"required", {"prompt"}}
        },
        [this](const json& args) { return toolLLMComplete(args); });

    registerTool("llm_embed", "Generate embeddings for text",
        {
            {"type", "object"},
            {"properties", {
                {"text", {{"type", "string"}, {"description", "Text to embed"}}}
            }},
            {"required", {"text"}}
        },
        [this](const json& args) { return toolLLMEmbed(args); });

    registerTool("llm_chat", "Multi-turn chat completion",
        {
            {"type", "object"},
            {"properties", {
                {"messages", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"properties", {
                            {"role", {{"type", "string"}, {"enum", {"system", "user", "assistant"}}}},
                            {"content", {{"type", "string"}}}
                        }},
                        {"required", {"role", "content"}}
                    }}
                }}
            }},
            {"required", {"messages"}}
        },
        [this](const json& args) { return toolLLMChat(args); });

    registerTool("database_query_with_llm", "Execute query and analyze with LLM",
        {
            {"type", "object"},
            {"properties", {
                {"query", {{"type", "string"}, {"description", "Database query"}}},
                {"analysis_prompt", {{"type", "string"}, {"description", "How to analyze results"}}}
            }},
            {"required", {"query", "analysis_prompt"}}
        },
        [this](const json& args) { return toolDatabaseQueryWithLLM(args); });
    #endif

    // ========================================================================
    // Error Introspection Tools (NEW)
    // ========================================================================
    
    registerTool("get_error_info", "Get detailed information about an error code or message",
        {
            {"type", "object"},
            {"properties", {
                {"query", {
                    {"type", "string"},
                    {"description", "Error code (e.g., '2000') or search query"}
                }}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolGetErrorInfo(args); });

    registerTool("search_errors", "Search for errors by category, keyword, or description",
        {
            {"type", "object"},
            {"properties", {
                {"query", {
                    {"type", "string"},
                    {"description", "Search query (e.g., 'gpu', 'lora', 'storage')"}
                }},
                {"category", {
                    {"type", "string"},
                    {"description", "Filter by category (optional)"}
                }}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolSearchErrors(args); });

    registerTool("introspect_database", "Ask questions about the database capabilities, errors, and features",
        {
            {"type", "object"},
            {"properties", {
                {"question", {
                    {"type", "string"},
                    {"description", "Natural language question about the database"}
                }}
            }},
            {"required", {"question"}}
        },
        [this](const json& args) { return toolIntrospectDatabase(args); });

    // ========================================================================
    // Group 1: Knowledge Graph Tools (Q4 2026)
    // ========================================================================

    registerTool("kg_neighbours",
        "Retrieve neighbours of a graph node with configurable depth and edge-type filters",
        {
            {"type", "object"},
            {"properties", {
                {"node_id",    {{"type", "string"},  {"description", "Source node ID"}}},
                {"depth",      {{"type", "integer"}, {"description", "BFS depth (1–5)"}, {"default", 1}, {"minimum", 1}, {"maximum", 5}}},
                {"edge_types", {{"type", "array"},   {"items", {{"type", "string"}}}, {"description", "Edge type filter (empty = all)"}}},
                {"max_nodes",  {{"type", "integer"}, {"description", "Max nodes returned (1–1000)"}, {"default", 100}, {"minimum", 1}, {"maximum", 1000}}},
                {"collection", {{"type", "string"},  {"description", "Graph/collection name (optional)"}}}
            }},
            {"required", {"node_id"}}
        },
        [this](const json& args) { return toolKgNeighbours(args); });

    registerTool("kg_shortest_path",
        "Find the shortest path between two graph nodes",
        {
            {"type", "object"},
            {"properties", {
                {"from_node",  {{"type", "string"},  {"description", "Start node ID"}}},
                {"to_node",    {{"type", "string"},  {"description", "End node ID"}}},
                {"collection", {{"type", "string"},  {"description", "Graph/collection name (optional)"}}},
                {"max_hops",   {{"type", "integer"}, {"description", "Maximum hop count"}, {"default", 10}}}
            }},
            {"required", {"from_node", "to_node"}}
        },
        [this](const json& args) { return toolKgShortestPath(args); });

    registerTool("kg_node_properties",
        "Get all properties of a graph node from one verified collection",
        {
            {"type", "object"},
            {"properties", {
                {"node_id",    {{"type", "string"}, {"minLength", 1}, {"maxLength", 1024},
                                {"description", "Unqualified graph vertex primary key; no control characters or ':'"}}},
                {"collection", {{"type", "string"},
                                {"minLength", 1},
                                {"description", "Exact tenant collection to read"}}}
            }},
            {"required", {"node_id", "collection"}}
        },
        [this](const json& args) { return toolKgNodeProperties(args); });

    // ========================================================================
    // Group 2: Vector / Hybrid / RAG Tools (Q4 2026)
    // ========================================================================

    registerTool("semantic_search",
        "Perform vector-based semantic (kNN) search using an auto-embedded text query",
        {
            {"type", "object"},
            {"properties", {
                {"query",      {{"type", "string"},  {"description", "Text query (auto-embedded)"}}},
                {"top_k",      {{"type", "integer"}, {"description", "Results to return (max 200)"}, {"default", 10}}},
                {"collection", {{"type", "string"},  {"description", "Target collection (optional)"}}},
                {"filter",     {{"type", "object"},  {"description", "Optional metadata filter"}}},
                {"threshold",  {{"type", "number"},  {"description", "Minimum similarity score (0.0–1.0)"}, {"minimum", 0.0}, {"maximum", 1.0}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolSemanticSearch(args); });

    registerTool("hybrid_search",
        "Combine vector similarity and BM25 full-text scores via RRF merge",
        {
            {"type", "object"},
            {"properties", {
                {"query",         {{"type", "string"},  {"description", "Search query"}}},
                {"top_k",         {{"type", "integer"}, {"description", "Results to return"}, {"default", 10}}},
                {"collection",    {{"type", "string"},  {"description", "Target collection (optional)"}}},
                {"vector_weight", {{"type", "number"},  {"description", "Weight for vector score (0.0–1.0)"}, {"default", 0.5}}},
                {"bm25_weight",   {{"type", "number"},  {"description", "Weight for BM25 score (0.0–1.0)"}, {"default", 0.5}}},
                {"filter",        {{"type", "object"},  {"description", "Optional metadata filter"}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolHybridSearch(args); });

    registerTool("rag_retrieve",
        "Retrieve ranked document chunks for RAG context assembly",
        {
            {"type", "object"},
            {"properties", {
                {"query",            {{"type", "string"},  {"description", "Retrieval query"}}},
                {"top_k",            {{"type", "integer"}, {"description", "Chunks to retrieve (max 20)"}, {"default", 5}}},
                {"collection",       {{"type", "string"},  {"description", "Source collection (optional)"}}},
                {"rerank",           {{"type", "boolean"}, {"description", "Apply score-based reranking"}, {"default", true}}},
                {"include_sources",  {{"type", "boolean"}, {"description", "Include source metadata"}, {"default", true}}},
                {"max_chunk_tokens", {{"type", "integer"}, {"description", "Max tokens per chunk"}, {"default", 512}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolRagRetrieve(args); });

    registerTool("vector_index_list",
        "List all vector indexes, optionally filtered by collection",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"}, {"description", "Filter by collection (optional)"}}}
            }}
        },
        [this](const json& args) { return toolVectorIndexList(args); });

    // ========================================================================
    // Group 7: Schema Extension Tools (Q4 2026)
    // ========================================================================

    registerTool("schema_diff",
        "Compare schema versions for a collection and return added/removed/changed fields",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"}, {"description", "Collection name"}}},
                {"version_a",  {{"type", "string"}, {"description", "Base version (default: current)"}}},
                {"version_b",  {{"type", "string"}, {"description", "Target version (optional)"}}}
            }},
            {"required", {"collection"}}
        },
        [this](const json& args) { return toolSchemaDiff(args); });

    registerTool("schema_validate",
        "Validate a document against the collection schema",
        {
            {"type", "object"},
            {"properties", {
                {"collection", {{"type", "string"},  {"description", "Collection name"}}},
                {"document",   {{"type", "object"},  {"description", "Document to validate"}}}
            }},
            {"required", {"collection", "document"}}
        },
        [this](const json& args) { return toolSchemaValidate(args); });

    registerTool("explain_query",
        "Return the query execution plan and cost estimate",
        {
            {"type", "object"},
            {"properties", {
                {"query",    {{"type", "string"}, {"description", "Query string"}}},
                {"language", {{"type", "string"}, {"enum", {"aql", "cypher", "sql"}}, {"default", "aql"}, {"description", "Query language"}}}
            }},
            {"required", {"query"}}
        },
        [this](const json& args) { return toolExplainQuery(args); });

    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        for (const auto* name : {"query", "get_schema"}) {
            if (const auto it = tools_.find(name); it != tools_.end()) {
                it->second.network_authorized = true;
            }
        }
    }
}

/**
 * @brief Tool Query.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: value(), spdlog::info(), isOpen(), std::transform(), begin(), end(), find(), validate().
 */
json McpServer::toolQuery(const json& args) {
    std::string query = args["query"];
    std::string language = args.value("language", "aql");
    if (args.contains("bind_vars") && (!args["bind_vars"].is_object() || !args["bind_vars"].empty())) {
        return {{"status", "error"}, {"error_code", "BIND_VARIABLES_UNSUPPORTED"},
                {"message", "MCP query execution does not support bind variables"}};
    }
    // AI Safety Layer (Schicht 3): enforce_read_only flag carried in args
    // when this tool is called from the `agentic` mode with aql_execute.
    // The flag is set by the MCP tool spec (enforce_read_only: true in YAML).
    const bool enforce_read_only = args.value("enforce_read_only", false);
    
    spdlog::info("MCP Tool 'query' called: {} ({})", query, language);
    
    if (!db_ || !db_->isOpen()) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"},
            {"query", query},
            {"language", language}
        };
    }

    try {
        // Detect query language if set to "auto"
        if (language == "auto") {
            // Simple heuristic: if query contains "FOR", "FILTER", "RETURN" -> AQL
            // if query contains "SELECT", "FROM" -> SQL
            // if query contains "MATCH", "WHERE" -> Cypher
            std::string upper_query = query;
            std::transform(upper_query.begin(), upper_query.end(), upper_query.begin(), ::toupper);
            
            if (upper_query.find("FOR ") != std::string::npos && 
                upper_query.find("RETURN") != std::string::npos) {
                language = "aql";
            } else if (upper_query.find("SELECT") != std::string::npos) {
                language = "sql";
            } else if (upper_query.find("MATCH") != std::string::npos) {
                language = "cypher";
            } else {
                language = "aql"; // default
            }
        }
        
        const auto checkAqlSafety = [&](const std::string& effective_query,
                                        const json& guard_args) -> std::optional<json> {
            if (enforce_read_only) {
                themis::query::AqlSafetyValidator aql_validator;
                if (const auto violation = aql_validator.validate(effective_query)) {
                    spdlog::warn("AI Safety Layer (ASL-3): AQL read-only violation "
                                 "blocked: keyword='{}' pos={}",
                                 violation->keyword, violation->position);
                    return json{
                        {"status", "error"},
                        {"error_code", "AQL_READ_ONLY_VIOLATION"},
                        {"message", violation->message},
                        {"query", query},
                        {"language", language},
                        {"blocked_by", "AqlSafetyValidator"},
                        {"violation_keyword", violation->keyword},
                        {"violation_position", violation->position}
                    };
                }
            }
            return checkOperationGuard("query", guard_args,
                                       /*ai_session_id=*/"", /*caller_role=*/"");
        };

        // Execute AQL queries using the query engine
        if (language == "aql") {
            if (!query_engine_) {
                return {
                    {"status", "error"},
                    {"message", "Query engine not initialized"},
                    {"query", query},
                    {"language", language}
                };
            }

            if (const auto safety_response = checkAqlSafety(query, args)) {
                return *safety_response;
            }

            // Execute AQL query
            auto result = executeAql(query, *query_engine_);
            
            if (!result) {
                return {
                    {"status", "error"},
                    {"message", fmt::format("AQL execution failed: {}", result.error().message())},
                    {"query", query},
                    {"language", language}
                };
            }
            
            // Return successful result
            return {
                {"status", "success"},
                {"message", "AQL query executed successfully"},
                {"query", query},
                {"language", language},
                {"results", *result}
            };
        }
        // SQL and Cypher: transpile to AQL, then execute through the AQL engine
        else if (language == "sql" || language == "cypher") {
            if (!query_engine_) {
                return {
                    {"status", "error"},
                    {"message", "Query engine not initialized"},
                    {"query", query},
                    {"language", language}
                };
            }

            // Transpile SQL/Cypher → AQL
            std::string aql_query = {};
            if (language == "sql") {
                themis::query::SQLParser sql_parser;
                auto parse_result = sql_parser.parse(query);
                if (!parse_result) {
                    return {
                        {"status", "error"},
                        {"message", fmt::format("SQL parse error: {}", parse_result.error().message())},
                        {"query", query},
                        {"language", language}
                    };
                }
                themis::query::SQLToAQLTranspiler transpiler;
                auto transpile_result = transpiler.transpile(*parse_result);
                if (!transpile_result) {
                    return {
                        {"status", "error"},
                        {"message", fmt::format("SQL→AQL transpilation failed: {}", transpile_result.error().message())},
                        {"query", query},
                        {"language", language}
                    };
                }
                aql_query = *transpile_result;
            } else {  // cypher
                themis::query::CypherParser cypher_parser;
                auto parse_result = cypher_parser.parse(query);
                if (!parse_result) {
                    return {
                        {"status", "error"},
                        {"message", fmt::format("Cypher parse error: {}", parse_result.error().message())},
                        {"query", query},
                        {"language", language}
                    };
                }
                themis::query::CypherToAQLTranspiler transpiler;
                auto transpile_result = transpiler.transpile(*parse_result);
                if (!transpile_result) {
                    return {
                        {"status", "error"},
                        {"message", fmt::format("Cypher→AQL transpilation failed: {}", transpile_result.error().message())},
                        {"query", query},
                        {"language", language}
                    };
                }
                aql_query = *transpile_result;
            }

            json translated_args = args;
            translated_args["query"] = aql_query;
            translated_args["language"] = "aql";
            if (const auto safety_response = checkAqlSafety(aql_query, translated_args)) {
                return *safety_response;
            }

            // Execute the transpiled AQL query
            auto result = executeAql(aql_query, *query_engine_);
            if (!result) {
                return {
                    {"status", "error"},
                    {"message", fmt::format("{} execution failed (via AQL transpilation): {}",
                                           language == "sql" ? "SQL" : "Cypher",
                                           result.error().message())},
                    {"query", query},
                    {"transpiled_aql", aql_query},
                    {"language", language}
                };
            }

            return {
                {"status", "success"},
                {"message", fmt::format("{} query executed successfully (via AQL transpilation)",
                                        language == "sql" ? "SQL" : "Cypher")},
                {"query", query},
                {"transpiled_aql", aql_query},
                {"language", language},
                {"results", *result}
            };
        }
        // Unknown language
        else {
            return {
                {"status", "error"},
                {"message", fmt::format("Unsupported query language: {}", language)},
                {"query", query},
                {"language", language},
                {"supported_languages", json::array({"aql", "sql", "cypher"})}
            };
        }
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", fmt::format("Query execution failed: {}", e.what())},
            {"query", query},
            {"language", language}
        };
    }
}

/**
 * @brief Routes an MCP upsert through the shared tenant-aware operation service.
 * @param[in] args Must contain collection, unqualified key, and JSON value.
 * @return Tool result; missing trusted identity or any authorization/storage
 *         failure is reported as an error without a raw-key fallback.
 */
json McpServer::toolPutEntity(const json& args) {
    if (const auto guard_resp = checkOperationGuard(
            "put_entity", args, /*ai_session_id=*/"", /*caller_role=*/"")) {
        return *guard_resp;
    }
    try {
        const bool approved_execution = current_approval &&
            current_approval->server == this &&
            current_approval->operation == "write" &&
            current_approval->handler_identity != 0;
        if (!tenant_entity_service_ || current_request_identity == nullptr ||
            (!approved_execution &&
             current_request_identity->network_server != this)) {
            return {{"status", "error"},
                    {"message", "Verified tenant identity is unavailable"}};
        }
        const auto collection = args.at("collection").get<std::string>();
        const auto key = args.at("key").get<std::string>();
        const auto value = args.at("value");
        const TenantEntityOperationService::Identity identity{
            current_request_identity->principal_id,
            current_request_identity->tenant_id,
            current_request_identity->credential_revision_handle};
        const auto result = approved_execution
            ? tenant_entity_service_->putApproved(
                  identity,
                  TenantEntityOperationService::Identity{
                      current_approval->approver_identity.principal_id,
                      current_approval->approver_identity.tenant_id,
                      current_approval->approver_identity.credential_revision_handle},
                  collection, key, value.dump())
            : tenant_entity_service_->put(
                  identity, collection, key, value.dump());
        if (!result.ok()) {
            return {{"status", "error"}, {"message", result.message}};
        }
        return {{"status", "success"},
                {"message", "Entity stored successfully"},
                {"collection", collection},
                {"key", key}};
    } catch (const std::exception& e) {
        return {{"status", "error"},
                {"message", std::string("Put operation failed: ") + e.what()}};
    }
}

/**
 * @brief Read one entity through the verified tenant collection provider.
 * @param[in] args Requires collection and an unqualified entity key.
 * @return Typed success, not-found, authorization, input, or storage outcome.
 * @note No raw or global RocksDB key is constructed by MCP code.
 */
json McpServer::toolGetEntity(const json& args) {
    if (!args.is_object()) {
        return {{"status", "error"}, {"error_code", "INVALID_INPUT"},
                {"message", "Tool arguments must be an object"}};
    }
    if (!args.contains("collection") ||
        !args["collection"].is_string() ||
        args["collection"].get_ref<const std::string&>().empty()) {
        return {{"status", "error"}, {"error_code", "COLLECTION_REQUIRED"},
                {"message", "An exact collection is required"}};
    }
    if (!args.contains("key") || !args["key"].is_string()) {
        return {{"status", "error"}, {"error_code", "INVALID_ENTITY_KEY"},
                {"message", "key must be an unqualified entity primary key"}};
    }
    if (!tenant_entity_service_) {
        return {{"status", "error"}, {"error_code", "ENTITY_PROVIDER_UNAVAILABLE"},
                {"message", "Tenant-aware entity provider is unavailable"}};
    }
    if (!current_request_identity) {
        return {{"status", "error"}, {"error_code", "AUTHENTICATION_REQUIRED"},
                {"message", "Verified tenant identity is required"}};
    }

    constexpr std::size_t kMaxEntityBytes = 1024 * 1024;
    const auto collection = args["collection"].get<std::string>();
    const auto key = args["key"].get<std::string>();
    const TenantEntityOperationService::Identity identity{
        current_request_identity->principal_id,
        current_request_identity->tenant_id,
        current_request_identity->credential_revision_handle};
    TenantEntityOperationService::Result result;
    try {
        result = tenant_entity_service_->read(
            identity, collection, key, kMaxEntityBytes);
    } catch (const std::exception&) {
        return {{"status", "error"}, {"error_code", "STORAGE_ERROR"},
                {"message", "Entity storage read failed"}};
    }
    if (result.ok()) {
        if (!result.entity_json) {
            return {{"status", "success"}, {"outcome", "NOT_FOUND"},
                    {"collection", collection}, {"key", key}, {"found", false}};
        }
        try {
            return {{"status", "success"}, {"outcome", "FOUND"},
                    {"collection", collection}, {"key", key},
                    {"value", json::parse(*result.entity_json)},
                    {"found", true}};
        } catch (const std::exception&) {
            return {{"status", "error"}, {"error_code", "DESERIALIZATION_ERROR"},
                    {"message", "Entity data could not be decoded"}};
        }
    }

    using Failure = TenantEntityOperationService::Failure;
    switch (result.failure) {
        case Failure::InvalidInput:
            return {{"status", "error"}, {"error_code", "INVALID_INPUT"},
                    {"message", result.message}};
        case Failure::AuthenticationRequired:
            return {{"status", "error"}, {"error_code", "AUTHENTICATION_REQUIRED"},
                    {"message", result.message}};
        case Failure::AuthorizationDenied:
            return {{"status", "error"}, {"error_code", "ACCESS_DENIED"},
                    {"message", result.message}};
        case Failure::TenantUnavailable:
            return {{"status", "error"}, {"error_code", "TENANT_UNAVAILABLE"},
                    {"message", result.message}};
        case Failure::NotFound:
            return {{"status", "success"}, {"outcome", "NOT_FOUND"},
                    {"collection", collection}, {"key", key}, {"found", false}};
        case Failure::TransactionFailure:
        case Failure::ResultTooLarge:
            return {{"status", "error"},
                    {"error_code", result.failure == Failure::ResultTooLarge
                                       ? "ENTITY_TOO_LARGE" : "STORAGE_ERROR"},
                    {"message", result.message}};
        case Failure::None:
            break;
    }
    return {{"status", "error"}, {"error_code", "STORAGE_ERROR"},
            {"message", "Entity lookup failed"}};
}

/**
 * @brief Routes an MCP delete through the shared tenant-aware operation service.
 * @param[in] args Must contain collection and an unqualified key.
 * @return Tool result; missing trusted identity or any authorization/storage
 *         failure is reported as an error without a raw-key fallback.
 */
json McpServer::toolDeleteEntity(const json& args) {
    const auto key = args.value("key", std::string{});
    const auto collection = args.value("collection", std::string{});
    // AI Safety Layer (Phase 1): dry_run flag — preview the operation without
    // executing it. Phase 2 will replace this with the full HILG Approval-Flow.
    const bool dry_run = args.value("dry_run", false);

    // AI Safety Layer — Schichten 1 & 2: DOG + HILG (ASL-4/5)
    // Guard intercept for DESTRUCTIVE operations.
    if (const auto guard_resp = checkOperationGuard(
            "delete_entity", args,
            /*ai_session_id=*/"", /*caller_role=*/"")) {
        return *guard_resp;
    }

    // Dry-run mode: return a preview without touching the database.
    if (dry_run) {
        return {
            {"status", "dry_run"},
            {"message", "Dry-run preview: entity would be deleted (not executed)"},
            {"collection", collection},
            {"key", key},
            {"dry_run", true},
            {"classification", "DESTRUCTIVE"},
            {"note", "Submit with dry_run=false after human approval to execute."}
        };
    }

    try {
        const bool approved_execution = current_approval &&
            current_approval->server == this &&
            current_approval->operation == "delete" &&
            current_approval->handler_identity != 0;
        if (!tenant_entity_service_ || current_request_identity == nullptr ||
            (!approved_execution &&
             current_request_identity->network_server != this)) {
            return {{"status", "error"},
                    {"message", "Verified tenant identity is unavailable"}};
        }
        const TenantEntityOperationService::Identity identity{
            current_request_identity->principal_id,
            current_request_identity->tenant_id,
            current_request_identity->credential_revision_handle};
        const auto result = approved_execution
            ? tenant_entity_service_->eraseApproved(
                  identity,
                  TenantEntityOperationService::Identity{
                      current_approval->approver_identity.principal_id,
                      current_approval->approver_identity.tenant_id,
                      current_approval->approver_identity.credential_revision_handle},
                  collection, key)
            : tenant_entity_service_->erase(identity, collection, key);
        if (!result.ok()) {
            return {{"status", "error"}, {"message", result.message}};
        }
        return {{"status", "success"},
                {"message", "Entity deleted successfully"},
                {"collection", collection},
                {"key", key}};
    } catch (const std::exception& e) {
        return {{"status", "error"},
                {"message", std::string("Delete operation failed: ") + e.what()}};
    }
}

/**
 * @brief Tool Create Index.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), isOpen(), value(), empty(), createIndex(), createRangeIndex(), createSparseIndex(), createGeoIndex().
 */
json McpServer::toolCreateIndex(const json& args) {
    spdlog::info("MCP Tool 'create_index' called");
    
    if (!db_ || !db_->isOpen()) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"}
        };
    }
    
    if (!index_mgr_) {
        return {
            {"status", "error"},
            {"message", "Index manager not initialized"}
        };
    }
    auto& index_mgr = *index_mgr_;
    
    // Extract parameters
    std::string table = args.value("table", "");
    std::string column = args.value("column", "");
    std::string index_type = args.value("type", "regular");
    bool unique = args.value("unique", false);
    
    if (table.empty()) {
        return {
            {"status", "error"},
            {"message", "Missing required parameter: table"}
        };
    }
    
    if (column.empty()) {
        return {
            {"status", "error"},
            {"message", "Missing required parameter: column"}
        };
    }

    if (const auto guard_resp = checkOperationGuard(
            "create_index", args, /*ai_session_id=*/"", /*caller_role=*/"")) {
        return *guard_resp;
    }

    try {
        SecondaryIndexManager::Status status;
        
        // Convert index_type string to enum and create appropriate index
        if (index_type == "regular" || index_type == "secondary") {
            status = index_mgr.createIndex(table, column, unique);
        } else if (index_type == "range") {
            status = index_mgr.createRangeIndex(table, column);
        } else if (index_type == "sparse") {
            status = index_mgr.createSparseIndex(table, column, unique);
        } else if (index_type == "geo" || index_type == "geospatial") {
            status = index_mgr.createGeoIndex(table, column);
        } else if (index_type == "fulltext") {
            // Get optional fulltext configuration from args
            SecondaryIndexManager::FulltextConfig config;
            if (args.contains("fulltext_config")) {
                auto ft_config = args["fulltext_config"];
                config.stemming_enabled = ft_config.value("stemming", false);
                config.language = ft_config.value("language", "none");
                config.stopwords_enabled = ft_config.value("stopwords", false);
                config.normalize_umlauts = ft_config.value("normalize_umlauts", false);
            }
            status = index_mgr.createFulltextIndex(table, column, config);
        } else if (index_type == "ttl") {
            int64_t ttl_seconds = args.value("ttl_seconds", 86400); // default 1 day
            status = index_mgr.createTTLIndex(table, column, ttl_seconds);
        } else {
            return {
                {"status", "error"},
                {"message", fmt::format("Unsupported index type: {}. Supported types: regular, range, sparse, geo, fulltext, ttl", index_type)}
            };
        }
        
        if (status.ok) {
            return {
                {"status", "success"},
                {"message", fmt::format("Index created successfully on {}.{}", table, column)},
                {"table", table},
                {"column", column},
                {"index_type", index_type},
                {"unique", unique}
            };
        } else {
            return {
                {"status", "error"},
                {"message", status.message},
                {"table", table},
                {"column", column},
                {"index_type", index_type}
            };
        }
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", fmt::format("Index creation failed: {}", e.what())},
            {"table", table},
            {"column", column},
            {"index_type", index_type}
        };
    }
}

/**
 * @brief Tool Drop Index.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), isOpen(), value(), empty(), checkOperationGuard(), fmt::format(), dropIndex(), dropRangeIndex().
 */
json McpServer::toolDropIndex(const json& args) {
    spdlog::info("MCP Tool 'drop_index' called");
    
    if (!db_ || !db_->isOpen()) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"}
        };
    }
    
    if (!index_mgr_) {
        return {
            {"status", "error"},
            {"message", "Index manager not initialized"}
        };
    }
    auto& index_mgr = *index_mgr_;
    
    // Extract parameters
    std::string table = args.value("table", "");
    std::string column = args.value("column", "");
    std::string index_type = args.value("type", "regular");
    // AI Safety Layer (Phase 1): dry_run flag — preview the drop without
    // executing it. Phase 2 will replace this with the full HILG Approval-Flow.
    const bool dry_run = args.value("dry_run", false);
    
    if (table.empty() || column.empty()) {
        return {
            {"status", "error"},
            {"message", "Missing required parameters: table and column"}
        };
    }

    // AI Safety Layer — Schichten 1 & 2: DOG + HILG (ASL-4/5)
    if (const auto guard_resp = checkOperationGuard(
            "drop_index", args,
            /*ai_session_id=*/"", /*caller_role=*/"")) {
        return *guard_resp;
    }

    // Dry-run mode: return a preview without dropping the index.
    if (dry_run) {
        spdlog::info("AI Safety dry_run: drop_index {}.{} ({}) — preview only",
                     table, column, index_type);
        return {
            {"status", "dry_run"},
            {"message", fmt::format("Dry-run preview: index {}.{} ({}) would be dropped (not executed)",
                                    table, column, index_type)},
            {"table", table},
            {"column", column},
            {"index_type", index_type},
            {"dry_run", true},
            {"classification", "DESTRUCTIVE"},
            {"note", "Submit with dry_run=false after human approval to execute."}
        };
    }

    try {
        SecondaryIndexManager::Status status;
        
        // Drop the appropriate index type
        if (index_type == "regular" || index_type == "secondary") {
            status = index_mgr.dropIndex(table, column);
        } else if (index_type == "range") {
            status = index_mgr.dropRangeIndex(table, column);
        } else if (index_type == "sparse") {
            status = index_mgr.dropSparseIndex(table, column);
        } else if (index_type == "geo" || index_type == "geospatial") {
            status = index_mgr.dropGeoIndex(table, column);
        } else if (index_type == "fulltext") {
            status = index_mgr.dropFulltextIndex(table, column);
        } else if (index_type == "ttl") {
            status = index_mgr.dropTTLIndex(table, column);
        } else {
            return {
                {"status", "error"},
                {"message", fmt::format("Unsupported index type: {}", index_type)}
            };
        }
        
        if (status.ok) {
            return {
                {"status", "success"},
                {"message", fmt::format("Index dropped successfully from {}.{}", table, column)},
                {"table", table},
                {"column", column},
                {"index_type", index_type}
            };
        } else {
            return {
                {"status", "error"},
                {"message", status.message},
                {"table", table},
                {"column", column}
            };
        }
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", fmt::format("Index drop failed: {}", e.what())},
            {"table", table},
            {"column", column}
        };
    }
}

/**
 * @brief Tool List Indexes.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), isOpen(), json::array(), getAllTables(), getAllIndexStats(), push_back(), size(), fmt::format().
 */
json McpServer::toolListIndexes(const json& args) {
    spdlog::info("MCP Tool 'list_indexes' called");
    
    if (!db_ || !db_->isOpen()) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"},
            {"indexes", json::array()}
        };
    }
    
    if (!index_mgr_) {
        return {
            {"status", "error"},
            {"message", "Index manager not initialized"},
            {"indexes", json::array()}
        };
    }
    auto& index_mgr = *index_mgr_;
    
    try {
        // Get all tables from schema manager
        json indexes = json::array();
        
        if (schema_mgr_) {
            auto& schema_mgr = *schema_mgr_;
            auto tables = schema_mgr.getAllTables();
            
            for (const auto& table : tables) {
                // Get index stats for each table
                auto stats = index_mgr.getAllIndexStats(table.name);
                
                for (const auto& stat : stats) {
                    json index_info = {
                        {"table", stat.table},
                        {"column", stat.column},
                        {"type", stat.type},
                        {"unique", stat.unique},
                        {"estimated_size_bytes", stat.estimated_size_bytes},
                        {"entry_count", stat.entry_count},
                        {"additional_info", stat.additional_info}
                    };
                    indexes.push_back(index_info);
                }
            }
        }
        
        return {
            {"status", "success"},
            {"indexes", indexes},
            {"total_count",indexes.size()}
        };
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", fmt::format("Failed to list indexes: {}", e.what())},
            {"indexes", json::array()}
        };
    }
}

/**
 * @brief Tool Get Schema.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), isOpen(), json::array(), json::object(), toJSON(), spdlog::error(), what(), std::string().
 */
json McpServer::toolGetSchema(const json& args) {
    spdlog::info("MCP Tool 'get_schema' called");

    const bool database_connected = db_ && db_->isOpen();
    if (!database_connected) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"},
            {"database_connected", false},
            {"nodes", json::array()},
            {"edges", json::array()},
            {"properties", json::object()}
        };
    }

    if (!schema_mgr_) {
        return {
            {"status", "error"},
            {"message", "SchemaManager not initialized"},
            {"database_connected", true},
            {"integration_level", "minimal"},
            {"nodes", json::array()},
            {"edges", json::array()},
            {"properties", json::object()}
        };
    }
    auto& schema_mgr = *schema_mgr_;

    // Full integration: return real schema data from SchemaManager
    try {
        auto schema_json = schema_mgr.toJSON();
        
        // Add integration level indicator
        schema_json["integration_level"] = "full";
        schema_json["database_connected"] = database_connected;
        
        return schema_json;
    } catch (const std::exception& e) {
        spdlog::error("Error retrieving schema: {}", e.what());
        return {
            {"status", "error"},
            {"message", std::string("Failed to retrieve schema: ") + e.what()},
            {"database_connected", database_connected},
            {"integration_level", "full"},
            {"nodes", json::array()},
            {"edges", json::array()},
            {"properties", json::object()}
        };
    }
}

/**
 * @brief Tool Get Stats.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), isOpen(), getDatabaseMetadata(), spdlog::error(), what(), std::string().
 */
json McpServer::toolGetStats(const json& args) {
    spdlog::info("MCP Tool 'get_stats' called");

    const bool database_connected = db_ && db_->isOpen();
    if (!database_connected) {
        return {
            {"status", "error"},
            {"message", "Database not attached or not open"},
            {"database_connected", false},
            {"node_count", 0},
            {"edge_count", 0},
            {"storage_size_bytes", 0}
        };
    }

    // Full integration: return real statistics from SchemaManager
    if (schema_mgr_) {
        auto& schema_mgr = *schema_mgr_;
        try {
            auto metadata = schema_mgr.getDatabaseMetadata();
            return {
                {"status", "success"},
                {"database_connected", database_connected},
                {"integration_level", "full"},
                {"version", metadata.version},
                {"table_count", metadata.table_count},
                {"total_rows", metadata.total_rows},
                {"capabilities", metadata.capabilities}
            };
        } catch (const std::exception& e) {
            spdlog::error("Error retrieving stats: {}", e.what());
            return {
                {"status", "error"},
                {"message", std::string("Failed to retrieve stats: ") + e.what()},
                {"database_connected", database_connected},
                {"integration_level", "full"}
            };
        }
    }

    // Minimal integration: return connection status
    return {
        {"status", "success"},
        {"database_connected", database_connected},
        {"message", "Detailed statistics require full query engine integration"},
        {"integration_level", "minimal"},
        {"node_count", 0},
        {"edge_count", 0},
        {"storage_size_bytes", 0},
        {"note", "Full statistics available in production integration"}
    };
}

// ============================================================================
// LLM Tool Handlers (NEW)
// ============================================================================

#ifdef THEMIS_ENABLE_LLM
/**
 * @brief Tool LLMComplete.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), at(), value(), THEMIS_LLM_GENERATE(), length(), std::string(), what().
 */
json McpServer::toolLLMComplete(const json& args) {
    spdlog::info("MCP Tool 'llm_complete' called");
    
    try {
        std::string prompt = args.at("prompt");
        int max_tokens = args.value("max_tokens", 512);
        float temperature = args.value("temperature", 0.7f);
        
        // Use EmbeddedLLM for generation
        std::string result = THEMIS_LLM_GENERATE(prompt);
        
        return {
            {"status", "success"},
            {"text", result},
            {"prompt_length", prompt.length()},
            {"model", "default"}
        };
        
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", std::string("LLM completion failed: ") + e.what()}
        };
    }
}

/**
 * @brief Tool LLMEmbed.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), at(), THEMIS_LLM_EMBED(), size(), length(), std::string(), what().
 */
json McpServer::toolLLMEmbed(const json& args) {
    spdlog::info("MCP Tool 'llm_embed' called");
    
    try {
        std::string text = args.at("text");
        
        // Use EmbeddedLLM for embeddings
        auto embedding = THEMIS_LLM_EMBED(text);
        
        return {
            {"status", "success"},
            {"embedding", embedding},
            {"dimensions",embedding.size()},
            {"text_length", text.length()}
        };
        
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", std::string("LLM embedding failed: ") + e.what()}
        };
    }
}

/**
 * @brief Tool LLMChat.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), at(), push_back(), THEMIS_LLM_CHAT(), size(), std::string(), what().
 */
json McpServer::toolLLMChat(const json& args) {
    spdlog::info("MCP Tool 'llm_chat' called");
    
    try {
        auto messages_json = args.at("messages");
        
        // Convert JSON messages to ChatMessage objects
        std::vector<llm::ChatMessage> messages = {};

        for (const auto& msg : messages_json) {
            messages.push_back({
                msg.at("role").get<std::string>(),
                msg.at("content").get<std::string>()
            });
        }
        
        // Use EmbeddedLLM for chat
        std::string response = THEMIS_LLM_CHAT(messages);
        
        return {
            {"status", "success"},
            {"response", response},
            {"message_count",messages.size()}
        };
        
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", std::string("LLM chat failed: ") + e.what()}
        };
    }
}

/**
 * @brief Tool Database Query With LLM.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), at(), toolQuery(), dump(), THEMIS_LLM_GENERATE(), std::string(), what().
 */
json McpServer::toolDatabaseQueryWithLLM(const json& args) {
    spdlog::info("MCP Tool 'database_query_with_llm' called");
    
    try {
        std::string query = args.at("query");
        std::string analysis_prompt = args.at("analysis_prompt");
        
        json query_results = toolQuery({{"query", query}, {"language", "cypher"}});
        if (query_results.value("status", "") != "success") {
            return query_results;
        }
        
        // Analyze results with LLM
        std::string llm_prompt = analysis_prompt + "\n\nQuery Results:\n" + query_results.dump(2);
        std::string analysis = THEMIS_LLM_GENERATE(llm_prompt);
        
        return {
            {"status", "success"},
            {"query", query},
            {"results", query_results},
            {"analysis", analysis}
        };
        
    } catch (const std::exception& e) {
        return {
            {"status", "error"},
            {"message", std::string("Query with LLM failed: ") + e.what()}
        };
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// AI Orchestrator Tool Handlers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Tool LLMOrchestrate.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), at(), value(), contains(), run(), empty(), std::string(), what().
 */
json McpServer::toolLLMOrchestrate(const json& args) {
    spdlog::info("MCP Tool 'llm_orchestrate' called");

    if (!orchestrator_) {
        return {{"status", "error"}, {"message", "AIOrchestrator not attached. Call attachOrchestrator() first."}};
    }
    auto& orchestrator = *orchestrator_;

    const auto& pack = orchestrator.modePack();
    const auto requested_mode = args.value("mode", std::string{});
    const auto& effective_mode = requested_mode.empty() ? pack.default_mode : requested_mode;
    for (const auto& mode : pack.modes) {
        if (mode.id == effective_mode && mode.retrieval.enabled) {
            return {
                {"status", "error"},
                {"error", "retrieval authorization context is unavailable for MCP orchestration"}
            };
        }
    }

    try {
        themis::llm::OrchestratorContext ctx;
        ctx.query      = args.at("query").get<std::string>();
        ctx.mode_id    = args.value("mode", "");
        ctx.request_id = args.value("request_id", "");

        if (args.contains("max_tokens")) {
            ctx.max_tokens = args["max_tokens"].get<int>();
        }
        if (args.contains("temperature")) {
            ctx.temperature = args["temperature"].get<float>();
        }

        const auto result = orchestrator.run(ctx);

        json out;
        out["status"]          = result.success ? "success" : "error";
        out["text"]            = result.text;
        out["mode_id"]         = result.metadata.mode_id;
        out["model_id"]        = result.metadata.model_id;
        out["tokens_prompt"]   = result.metadata.tokens_prompt;
        out["tokens_generated"]= result.metadata.tokens_generated;
        out["retrieved_docs"]  = result.metadata.retrieved_docs;
        out["latency_ms"]      = result.metadata.latency.total_ms;
        if (!result.metadata.tool_calls_made.empty()) {
            out["tool_calls_made"] = result.metadata.tool_calls_made;
        }
        if (!result.success) {
            out["error"] = result.error;
        }
        return out;

    } catch (const std::exception& e) {
        return {{"status", "error"}, {"message", std::string("llm_orchestrate failed: ") + e.what()}};
    }
}

/**
 * @brief Tool LLMList Modes.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), modePack(), json::array(), push_back(), std::move().
 */
json McpServer::toolLLMListModes(const json& /*args*/) {
    spdlog::info("MCP Tool 'llm_list_modes' called");

    if (!orchestrator_) {
        return {{"status", "error"}, {"message", "AIOrchestrator not attached."}};
    }

    auto& orchestrator = *orchestrator_;
    const auto& pack = orchestrator.modePack();

    json modes_arr = json::array();
    for (const auto& m : pack.modes) {
        json entry;
        entry["id"]          = m.id;
        entry["description"] = m.description;
        entry["model"]       = m.model_id;
        entry["retrieval_enabled"] = m.retrieval.enabled;
        entry["tools_allowed"]     = m.tools_allowed;
        entry["max_tokens"]        = m.budgets.max_tokens;
        entry["temperature"]       = m.budgets.temperature;
        modes_arr.push_back(std::move(entry));
    }

    return {
        {"status",       "success"},
        {"pack_name",    pack.name},
        {"pack_version", pack.version},
        {"default_mode", pack.default_mode},
        {"modes",        std::move(modes_arr)}
    };
}

#endif // THEMIS_ENABLE_LLM

/**
 * @brief ============================================================================ Error Introspection Tool Handlers (NEW) ============================================================================
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), value(), errors::ErrorRegistry::getInstance(), std::stoi(), getError(), toJSON(), THEMIS_DEBUG(), searchErrors().
 */

json McpServer::toolGetErrorInfo(const json& args) {
    spdlog::info("MCP Tool 'get_error_info' called");
    
    std::string query = args.value("query", "");
    
    auto& registry = errors::ErrorRegistry::getInstance();
    
    // Try to parse as error code
    try {
        int code = std::stoi(query);
        auto metadata = registry.getError(static_cast<errors::ErrorCode>(code));
        
        return {
            {"status", "success"},
            {"error", metadata.toJSON()}
        };
    } catch (...) {
        THEMIS_DEBUG("mcp_server: unhandled exception caught");
        // Search by query
        auto results = registry.searchErrors(query);
        
        if (results.empty()) {
            return {
                {"status", "not_found"},
                {"message", "No errors found matching query"}
            };
        }
        
        json errors_json = json::array();
        for (const auto& error : results) {
            errors_json.push_back(error.toJSON());
        }
        
        return {
            {"status", "success"},
            {"errors", errors_json},
            {"count",results.size()}
        };
    }
}

/**
 * @brief Tool Search Errors.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: spdlog::info(), value(), errors::ErrorRegistry::getInstance(), empty(), getErrorsByCategory(), searchErrors(), json::array(), push_back().
 */
json McpServer::toolSearchErrors(const json& args) {
    spdlog::info("MCP Tool 'search_errors' called");
    
    std::string query = args.value("query", "");
    std::string category = args.value("category", "");
    
    auto& registry = errors::ErrorRegistry::getInstance();
    std::vector<errors::ErrorMetadata> results;
    
    if (!category.empty()) {
        results = registry.getErrorsByCategory(category);
    } else {
        results = registry.searchErrors(query);
    }
    
    json errors_json = json::array();
    for (const auto& error : results) {
        errors_json.push_back(error.toJSON());
    }
    
    return {
        {"status", "success"},
        {"errors", errors_json},
        {"count",results.size()}
    };
}

/**
 * @brief Tool Introspect Database.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: value(), spdlog::info(), empty(), spdlog::warn(), themis::prompt_engineering::PromptManager::buildContextFromSchema(), themis::version::getEditionString(), themis::version::getVersionString(), utils::containsCaseInsensitive().
 */
json McpServer::toolIntrospectDatabase(const json& args) {
    std::string question = args.value("question", "");
    
    spdlog::info("MCP Tool 'introspect_database' called: {}", question);
    
    if (question.empty()) {
        return {{"status", "error"}, {"message", "No question provided"}};
    }
    
    // If PromptManager or SchemaManager not available, fall back to basic response
    if (!prompt_mgr_ || !schema_mgr_) {
        spdlog::warn("PromptManager or SchemaManager not initialized, using fallback response");
        return {
            {"status", "success"},
            {"question", question},
            {"answer", "Schema introspection not available. Database may not be fully initialized."}
        };
    }
    
    // Build context from SchemaManager
    auto& schema_mgr = *schema_mgr_;
    auto context = themis::prompt_engineering::PromptManager::buildContextFromSchema(
        &schema_mgr,
        themis::version::getEditionString(),
        themis::version::getVersionString()
    );
    
    std::string answer = {};
    std::string prompt_id = {};
    
    // Determine question type and select appropriate prompt
    // Error-related questions (preserve existing functionality)
    if (utils::containsCaseInsensitive(question, "fehler") ||
        utils::containsCaseInsensitive(question, "error") ||
        utils::containsCaseInsensitive(question, "problem")) {
        // Keep existing error handling
        answer = generateErrorAnswer(question);
        return {
            {"status", "success"},
            {"question", question},
            {"answer", answer}
        };
    }
    // "What can you do?" / "Was kannst du?"
    else if (utils::containsCaseInsensitive(question, "what can") ||
             utils::containsCaseInsensitive(question, "was kannst") ||
             utils::containsCaseInsensitive(question, "capabilities") ||
             utils::containsCaseInsensitive(question, "features")) {
        prompt_id = "what_can_you_do_prompt";
    }
    // "How is data structured?" / "Wie sind die Daten aufgebaut?"
    else if (utils::containsCaseInsensitive(question, "data structure") ||
             utils::containsCaseInsensitive(question, "aufgebaut") ||
             utils::containsCaseInsensitive(question, "tables") ||
             utils::containsCaseInsensitive(question, "schema") ||
             utils::containsCaseInsensitive(question, "how is") ||
             utils::containsCaseInsensitive(question, "wie sind")) {
        prompt_id = "data_structure_prompt";
    }
    // "What is your purpose?" / "Was ist deine Aufgabe?"
    else if (utils::containsCaseInsensitive(question, "purpose") ||
             utils::containsCaseInsensitive(question, "aufgabe") ||
             utils::containsCaseInsensitive(question, "why") ||
             utils::containsCaseInsensitive(question, "warum")) {
        prompt_id = "purpose_prompt";
    }
    // Specific table inquiry
    else if (utils::containsCaseInsensitive(question, "table ") ||
             utils::containsCaseInsensitive(question, "about ")) {
        prompt_id = "table_inquiry_prompt";
        
        // Try to extract table name from question
        // This is a simple implementation - could be enhanced
        auto tables = schema_mgr.getAllTables();
        for (const auto& table : tables) {
            if (utils::containsCaseInsensitive(question, table.name)) {
                auto table_json = table.toJSON();
                context["table_details"] = table_json.dump(2);
                break;
            }
        }
    }
    // Schema introspection
    else if (utils::containsCaseInsensitive(question, "introspect") ||
             utils::containsCaseInsensitive(question, "analyze") ||
             utils::containsCaseInsensitive(question, "describe")) {
        prompt_id = "schema_introspection_prompt";
    }
    // Default: self-awareness
    else {
        prompt_id = "self_awareness_prompt";
    }
    
    // Get prompt with context injection
    auto prompt_opt = prompt_mgr_->getPromptWithContext(prompt_id, context);
    
    if (prompt_opt.has_value()) {
        answer = *prompt_opt;
        spdlog::debug("Used prompt '{}' for introspection query", prompt_id);
    } else {
        // Fallback if prompt not found
        prompt_id = "unknown_query_prompt";
        prompt_opt = prompt_mgr_->getPromptWithContext(prompt_id, context);
        
        if (prompt_opt.has_value()) {
            answer = *prompt_opt;
        } else {
            answer = "I don't have enough information to answer this question. "
                    "Please try asking about my capabilities, data structure, or purpose.";
        }
    }
    
    return {
        {"status", "success"},
        {"question", question},
        {"answer", answer},
        {"prompt_used", prompt_id}
    };
}

/**
 * @brief Generate Error Answer.
 * @param[in] question Input parameter.
 * @return Return value.
 * @details Calls: errors::ErrorRegistry::getInstance(), utils::containsCaseInsensitive(), getAllCategories(), getErrorsByCategory(), fmt::format(), size(), code_regex(), std::regex_search().
 */
std::string McpServer::generateErrorAnswer(const std::string& question) {
    auto& registry = errors::ErrorRegistry::getInstance();
    
    // "Welche Fehler können auftreten?" / "What errors can occur?"
    if (utils::containsCaseInsensitive(question, "welche fehler") ||
        utils::containsCaseInsensitive(question, "what errors") ||
        utils::containsCaseInsensitive(question, "which errors")) {
        
        auto categories = registry.getAllCategories();
        std::string answer = "I can help with the following error categories:\n\n";
        
        for (const auto& category : categories) {
            auto errors = registry.getErrorsByCategory(category);
            answer += fmt::format("**{}** ({} error types)\n", category,errors.size());
        }
        
        answer += "\nAsk me about specific errors, e.g., 'What does error 2000 mean?'";
        return answer;
    }
    
    // "Was bedeutet Fehler X?" / "What does error X mean?"
    if (utils::containsCaseInsensitive(question, "bedeutet") ||
        utils::containsCaseInsensitive(question, "mean") ||
        utils::containsCaseInsensitive(question, "what is")) {
        
        // Extract error code
        std::regex code_regex(R"(\b\d{4}\b)");
        std::smatch match = {};
        
        if (std::regex_search(question, match, code_regex)) {
            int code = std::stoi(match.str());
            auto metadata = registry.getError(static_cast<errors::ErrorCode>(code));
            
            if (static_cast<int>(metadata.code) != static_cast<int>(errors::ErrorCode::ERR_UNKNOWN) || 
                code == static_cast<int>(errors::ErrorCode::ERR_UNKNOWN)) {
                
                // Manual join for documentation links (fmt::join may not be available in all versions)
                std::string docs_str = {};
                for (size_t i = 0; i <metadata.related_docs.size(); ++i) {
                    if (i > 0) {
                      docs_str += ", ";
                    }
                    docs_str += metadata.related_docs[i];
                }
                
                return fmt::format(
                    "**Error {}: {}**\n\n"
                    "**Category:** {}\n"
                    "**Severity:** {}\n\n"
                    "**Cause:**\n{}\n\n"
                    "**Solution:**\n{}\n\n"
                    "**Documentation:** {}",
                    code,
                    metadata.message_template,
                    metadata.category,
                    metadata.severity,
                    metadata.cause,
                    metadata.solution,
                    docs_str
                );
            }
        }
    }
    
    // "How do I fix...?" / "Wie behebe ich...?"
    if (utils::containsCaseInsensitive(question, "fix") ||
        utils::containsCaseInsensitive(question, "solve") ||
        utils::containsCaseInsensitive(question, "behebe")) {
        
        // Search by keywords in question
        auto results = registry.searchErrors(question);
        if (!results.empty()) {
            std::string answer = fmt::format("I found {} relevant error(s) that might help:\n\n", 
                                            results.size());
            
            for (size_t i = 0; i < std::min(results.size(), size_t(3)); ++i) {
                const auto& error = results[i];
                answer += fmt::format(
                    "**[{}] {}**\n{}\n\n**Solution:**\n{}\n\n",
                    static_cast<int>(error.code),
                    error.message_template,
                    error.cause,
                    error.solution
                );
            }
            
            return answer;
        }
    }
    
    // Fallback: Search by keywords
    auto results = registry.searchErrors(question);
    if (!results.empty()) {
        std::string answer = fmt::format("I found {} relevant error(s):\n\n", 
                                        results.size());
        
        for (size_t i = 0; i < std::min(results.size(), size_t(3)); ++i) {
            const auto& error = results[i];
            answer += fmt::format(
                "**[{}] {}**\n{}\n\n",
                static_cast<int>(error.code),
                error.message_template,
                error.cause
            );
        }
        
        return answer;
    }
    
    return "I couldn't find matching error information. "
           "Try asking with a specific error code or keyword like 'gpu', 'model', 'storage', etc.";
}

// ============================================================================
// Default Resource Handlers (Stubs)
// ============================================================================

/**
 * @brief Register Default Resources.
 * @details Calls: registerResource(), resourceSchema(), resourceStats(), resourceMetadata(), resourceExamples().
 */
void McpServer::registerDefaultResources() {
    registerResource("schema://database", "Database schema information",
        "application/json",
        [this](const std::string& uri) { return resourceSchema(uri); });

    registerResource("stats://database", "Database statistics",
        "application/json",
        [this](const std::string& uri) { return resourceStats(uri); });

    registerResource("metadata://database", "Database metadata",
        "application/json",
        [this](const std::string& uri) { return resourceMetadata(uri); });

    registerResource("examples://queries", "Example query patterns",
        "application/json",
        [this](const std::string& uri) { return resourceExamples(uri); });

    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        if (const auto it = resources_.find("schema://database");
            it != resources_.end()) {
            it->second.network_authorized = true;
        }
    }
}

/**
 * @brief Resource Schema.
 * @param[in] uri Input parameter.
 * @return Return value.
 * @details Calls: json::array(), toJSON(), spdlog::error(), what(), std::string().
 */
json McpServer::resourceSchema(const std::string& uri) {
    // Full integration: return real schema data from SchemaManager
    if (!schema_mgr_) {
        return {
            {"status", "error"},
            {"message", "SchemaManager not initialized"},
            {"nodes", json::array()},
            {"edges", json::array()}
        };
    }
    auto& schema_mgr = *schema_mgr_;
    
    try {
        return schema_mgr.toJSON();
    } catch (const std::exception& e) {
        spdlog::error("Error retrieving schema resource: {}", e.what());
        return {
            {"status", "error"},
            {"message", std::string("Failed to retrieve schema: ") + e.what()},
            {"nodes", json::array()},
            {"edges", json::array()}
        };
    }
}

/**
 * @brief Resource Stats.
 * @param[in] uri Input parameter.
 * @return Return value.
 * @details Calls: isOpen(), getDatabaseMetadata(), toJSON(), spdlog::error(), what(), std::string().
 */
json McpServer::resourceStats(const std::string& uri) {
    // Provide real statistics if SchemaManager is available
    if (!db_ || !db_->isOpen()) {
        return {
            {"status", "disconnected"},
            {"database_open", false},
            {"message", "Database not attached or not open"}
        };
    }
    
    if (schema_mgr_) {
        auto& schema_mgr = *schema_mgr_;
        try {
            auto metadata = schema_mgr.getDatabaseMetadata();
            return {
                {"status", "connected"},
                {"database_open", true},
                {"version", metadata.version},
                {"table_count", metadata.table_count},
                {"total_rows", metadata.total_rows},
                {"capabilities", metadata.capabilities},
                {"last_refresh", metadata.toJSON()["last_refresh"]}
            };
        } catch (const std::exception& e) {
            spdlog::error("Error retrieving stats: {}", e.what());
            return {
                {"status", "connected"},
                {"database_open", true},
                {"message", std::string("Error retrieving stats: ") + e.what()}
            };
        }
    }
    
    return {
        {"status", "connected"},
        {"database_open", true},
        {"message", "Database statistics available in full integration"},
        {"note", "Minimal integration provides basic connectivity status only"}
    };
}

/**
 * @brief Resource Metadata.
 * @param[in] uri Input parameter.
 * @return Return value.
 * @details Calls: json::array(), push_back(), isOpen().
 */
json McpServer::resourceMetadata(const std::string& uri) {
    // Determine integration level based on SchemaManager availability
    std::string integration_level = schema_mgr_ ? "full" : "minimal";
    
    json supported_ops = json::array();
    json pending_ops = json::array();
    {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        for (const auto* name : {"put_entity", "get_entity", "delete_entity", "create_index"}) {
            if (tools_.find(name) != tools_.end()) {
                supported_ops.push_back(name);
            }
        }
        if (schema_mgr_ && tools_.find("get_schema") != tools_.end()) {
            supported_ops.push_back("get_schema");
        }
    }

    if (schema_mgr_) {
        supported_ops.push_back("schema_discovery");
        supported_ops.push_back("full_query");
    } else {
        pending_ops.push_back("full_query");
        pending_ops.push_back("schema_discovery");
    }
    
    return {
        {"version", config_.server_version},
        {"name", config_.server_name},
        {"integration_level", integration_level},
        {"supported_operations", supported_ops},
        {"pending_operations", pending_ops},
        {"database_attached", db_ != nullptr},
        {"database_open", db_ && db_->isOpen()}
    };
}

/**
 * @brief Resource Examples.
 * @param[in] uri Input parameter.
 * @return Return value.
 * @details Implements resourceExamples without additional internal calls.
 */
json McpServer::resourceExamples(const std::string& uri) {
    return {
        {"examples", {
            {"simple_match", "MATCH (n:User) RETURN n LIMIT 10"},
            {"with_filter", "MATCH (n:User) WHERE n.age > 25 RETURN n"}
        }}
    };
}

// ============================================================================
// Default Prompt Handlers (Stubs)
// ============================================================================

/**
 * @brief Register Default Prompts.
 * @details Calls: registerPrompt(), promptSimpleQuery(), promptComplexQuery(), promptEntityOperation().
 */
void McpServer::registerDefaultPrompts() {
    registerPrompt("simple_query", "Generate a simple Cypher query",
        {
            {"type", "object"},
            {"properties", {
                {"node_type", {{"type", "string"}}},
                {"limit", {{"type", "integer"}, {"default", 10}}}
            }}
        },
        [this](const std::string& name, const json& args) { return promptSimpleQuery(name, args); });

    registerPrompt("complex_query", "Generate a complex Cypher query with filters",
        {
            {"type", "object"},
            {"properties", {
                {"node_type", {{"type", "string"}}},
                {"filters", {{"type", "array"}}}
            }}
        },
        [this](const std::string& name, const json& args) { return promptComplexQuery(name, args); });

    registerPrompt("entity_operation", "Generate entity operation prompt",
        {
            {"type", "object"},
            {"properties", {
                {"operation", {{"type", "string"}, {"enum", {"create", "update", "delete"}}}},
                {"entity_type", {{"type", "string"}}}
            }}
        },
        [this](const std::string& name, const json& args) { return promptEntityOperation(name, args); });
}

/**
 * @brief Prompt Simple Query.
 * @param[in] name Input parameter.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: value(), json::array(), std::to_string().
 */
json McpServer::promptSimpleQuery(const std::string& name, const json& args) {
    std::string node_type = args.value("node_type", "User");
    int limit = args.value("limit", 10);
    
    return json::array({
        {
            {"role", "user"},
            {"content", {
                {"type", "text"},
                {"text", "Generate a simple Cypher query for " + node_type + " nodes (limit: " + std::to_string(limit) + ")"}
            }}
        }
    });
}

/**
 * @brief Prompt Complex Query.
 * @param[in] name Input parameter.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: json::array().
 */
json McpServer::promptComplexQuery(const std::string& name, const json& args) {
    return json::array({
        {
            {"role", "user"},
            {"content", {
                {"type", "text"},
                {"text", "Generate a complex Cypher query with filters"}
            }}
        }
    });
}

/**
 * @brief Prompt Entity Operation.
 * @param[in] name Input parameter.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: json::array().
 */
json McpServer::promptEntityOperation(const std::string& name, const json& args) {
    return json::array({
        {
            {"role", "user"},
            {"content", {
                {"type", "text"},
                {"text", "Perform an entity operation"}
            }}
        }
    });
}

// ============================================================================
// Utility Methods
// ============================================================================

/**
 * @brief Create Error.
 * @param[in] code Input parameter.
 * @param[in] message Input parameter.
 * @return Return value.
 * @details Implements createError without additional internal calls.
 */
json McpServer::createError(int code, const std::string& message) {
    return {
        {"jsonrpc", "2.0"},
        {"error", {
            {"code", code},
            {"message", message}
        }}
    };
}

/**
 * @brief Create Success Response.
 * @param[in] result Input parameter.
 * @return Return value.
 * @details Implements createSuccessResponse without additional internal calls.
 */
json McpServer::createSuccessResponse(const json& result) {
    return {
        {"jsonrpc", "2.0"},
        {"result", result}
    };
}

/**
 * @brief ============================================================================ AI Safety Layer — HILG: Approval Pipeline (ASL-4.
 * @param[in] tool_name Name of the tool.
 * @param[in] args Input parameter.
 * @param[in] ai_session_id Identifier of the ai session.
 * @param[in] caller_role Input parameter.
 * @return Return value.
 * @details .6) Docs: docs/de/security/ai_safety/AI_SAFETY_OPERATION_GUARD.md Roadmap: src/security/ROADMAP.md § Phase 2 ============================================================================ Calls: evaluate(), empty(), spdlog::warn(), logAiEvent(), themis::security::operationClassName(), buildBlockedResponse(), buildRequiresApprovalResponse(), lock().
 */

std::optional<json> McpServer::checkOperationGuard(
    const std::string& tool_name,
    const json&        args,
    const std::string& ai_session_id,
    const std::string& caller_role
) {
    RequestIdentity request_identity;
    if (current_tool_dispatch && current_tool_dispatch->server == this) {
        request_identity = current_tool_dispatch->identity;
    } else if (current_approval && current_approval->server == this) {
        request_identity = current_approval->identity;
    }
    const std::string& requester_id = request_identity.principal_id;

    if (!operation_guard_) {
        spdlog::error("AI Safety DOG: operation guard unavailable for tool='{}'", tool_name);
        return json{{"status", "error"}, {"error_code", "OPERATION_GUARD_UNAVAILABLE"},
                    {"message", "Operation guard is unavailable"}};
    }
    auto& operation_guard = *operation_guard_;

    const auto decision = operation_guard.evaluate(
        tool_name, args, ai_session_id, caller_role);

    // Hard block: return immediately without storing in queue
    if (!decision.block_reason.empty()) {
        spdlog::warn("AI Safety DOG: HARD BLOCK tool='{}' reason='{}'",
                     tool_name, decision.block_reason);
        json details{
            {"reason", decision.block_reason},
            {"op_class", themis::security::operationClassName(decision.op_class)}};
        if (!requester_id.empty()) {
            details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_OPERATION_DENIED,
                   tool_name, ai_session_id, details);
        return operation_guard.buildBlockedResponse(decision);
    }

    // READ_ONLY / WRITE_SAFE: no interception needed
    if (!decision.requires_approval) {
        json details{
            {"op_class", themis::security::operationClassName(decision.op_class)}};
        if (!requester_id.empty()) {
            details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL,
                   tool_name, ai_session_id, details);
        return std::nullopt;
    }

    if (current_approval && !current_approval->consumed &&
        current_approval->server == this && current_approval->tool == tool_name &&
        current_approval->args == args) {
        const auto binding = approvalOperationBinding(
            tool_name, args, current_approval->identity.tenant_id);
        const bool same_handler = current_tool_dispatch &&
            current_tool_dispatch->server == this &&
            current_tool_dispatch->tool == tool_name &&
            (current_approval->operation.empty()
                 ? current_tool_dispatch->handler_identity ==
                       current_approval->handler_identity
                 : current_tool_dispatch->approval_bound &&
                       current_tool_dispatch->handler_identity ==
                           current_approval->handler_identity);
        const bool same_operation =
            current_approval->operation.empty() ||
            (binding && binding->operation == current_approval->operation &&
             binding->resource == current_approval->resource);
        if (same_handler && same_operation) {
            current_approval->consumed = true;
            return std::nullopt;
        }
        return json{{"status", "error"},
                    {"error_code", "APPROVAL_BINDING_MISMATCH"},
                    {"message", "The approved operation binding changed"}};
    }

    // DESTRUCTIVE / CRITICAL: enter HILG queue
    spdlog::warn("AI Safety HILG: requires_approval tool='{}' class='{}' op_id='{}'",
                 tool_name,
                 themis::security::operationClassName(decision.op_class),
                 decision.operation_id);

    if (args.dump().size() > kMaxApprovalArgumentsBytes) {
        spdlog::warn("AI Safety HILG: approval arguments too large for tool='{}'", tool_name);
        return json{{"status", "error"}, {"error_code", "APPROVAL_ARGUMENTS_TOO_LARGE"},
                    {"message", "Approval arguments exceed the maximum size"}};
    }

    // Build the approval response before locking
    const auto created_at = std::chrono::system_clock::now();
    const json approval_resp = operation_guard.buildRequiresApprovalResponse(decision, created_at);
    ToolHandler handler;
    std::uint64_t handler_identity = 0;
    bool approval_bound = false;
    if (current_tool_dispatch && current_tool_dispatch->server == this &&
        current_tool_dispatch->tool == tool_name) {
        handler = current_tool_dispatch->handler;
        handler_identity = current_tool_dispatch->handler_identity;
        approval_bound = current_tool_dispatch->approval_bound;
    } else if (tool_name == "query" && current_tool_dispatch &&
               current_tool_dispatch->server == this) {
        handler = [this](const json& query_args) { return toolQuery(query_args); };
    } else {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto tool_it = tools_.find(tool_name);
        if (tool_it != tools_.end()) {
            handler = tool_it->second.handler;
            handler_identity = tool_it->second.handler_identity;
            approval_bound = tool_it->second.approval_bound;
        }
    }
    if (!handler) {
        spdlog::error("AI Safety HILG: no handler for queued tool '{}'", tool_name);
        return json{{"status", "error"}, {"message", "Approval handler unavailable"}};
    }
    if (approval_bound) {
        std::lock_guard<std::mutex> lock(registry_mutex_);
        const auto bound_it = approval_handler_identities_.find(tool_name);
        approval_bound = bound_it != approval_handler_identities_.end() &&
                         bound_it->second == handler_identity;
    }
    const auto operation_binding = approvalOperationBinding(
        tool_name, args, request_identity.tenant_id);

    std::vector<ExpiredApproval> expired;
    std::optional<json> queue_error;
    {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);

        // Expired entries cannot consume the queue's capacity.
        expired = purgeExpiredApprovals();
        if (pending_approvals_.size() >= kMaxPendingApprovals) {
            spdlog::warn("AI Safety HILG: approval queue is full");
            queue_error = json{{"status", "error"}, {"error_code", "APPROVAL_QUEUE_FULL"},
                               {"message", "Approval queue is full"}};
        } else {
            PendingApproval pa;
            pa.operation_id      = decision.operation_id;
            pa.ai_session_id     = ai_session_id;
            pa.requester_id      = requester_id;
            pa.requester_tenant_id = request_identity.tenant_id;
            pa.requester_groups  = request_identity.groups;
            pa.requester_credential_revision_handle =
                request_identity.credential_revision_handle;
            if (operation_binding) {
                pa.operation = operation_binding->operation;
                pa.resource = operation_binding->resource;
            }
            pa.handler_identity = handler_identity;
            pa.approval_bound_handler = approval_bound;
            pa.network_request = request_identity.network_server == this;
            pa.tool_name         = tool_name;
            pa.operation_args    = args;
            pa.handler           = std::move(handler);
            pa.classification    =
                themis::security::operationClassName(decision.op_class);
            pa.approval_response = approval_resp;
            pa.created_at        = created_at;
            pa.expires_at        = pa.created_at +
                std::chrono::seconds(operation_guard.config().approval_timeout_s);
            auto binding = std::make_shared<const PendingApproval>(std::move(pa));
            if (!pending_approvals_.emplace(
                    decision.operation_id,
                    PendingApprovalState{std::move(binding), false}).second) {
                spdlog::error("AI Safety HILG: duplicate operation id '{}'", decision.operation_id);
                queue_error = json{{"status", "error"}, {"message", "Could not queue approval"}};
            }
        }
    }

    logExpiredApprovals(expired);
    if (queue_error) {
        return *queue_error;
    }

    json approval_details{
        {"operation_id", decision.operation_id},
        {"op_class", themis::security::operationClassName(decision.op_class)}};
    if (!requester_id.empty()) {
        approval_details["requested_by"] = requester_id;
    }
    logAiEvent(themis::utils::SecurityEventType::AI_APPROVAL_REQUIRED,
               tool_name, ai_session_id, approval_details);

    return approval_resp;
}

/**
 * @brief Handle Ai Approve.
 * @param[in] operation_id Identifier of the operation.
 * @return Return value.
 * @details Calls: lock(), purgeExpiredApprovals(), find(), end(), fmt::format(), spdlog::info(), config(), createCheckpoint().
 */
json McpServer::handleAiApprove(const std::string& operation_id, const std::string& approved_by) {
    return handleAiApproveImpl(operation_id, approved_by, nullptr);
}

json McpServer::handleAiApprove(
    const std::string& operation_id,
    const ApprovalIdentity& approver) {
    return handleAiApproveImpl(operation_id, approver.principal, &approver);
}

json McpServer::handleAiApproveImpl(
    const std::string& operation_id,
    const std::string& approved_by,
    const ApprovalIdentity* approver) {
    std::string requester_id;
    const auto auditFailure = [&](const char* error_code) {
        json details{{"operation_id", operation_id}, {"operator_id", approved_by},
                     {"outcome", error_code}};
        if (!requester_id.empty()) {
            details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL, "ai_approve", "", details);
    };
    if (approved_by.empty()) {
        auditFailure("IDENTITY_REQUIRED");
        return {{"status", "error"}, {"error_code", "IDENTITY_REQUIRED"},
                {"message", "An authenticated approver identity is required"}};
    }
    const std::optional<ApprovalIdentity> approver_claim =
        approver ? std::optional<ApprovalIdentity>(*approver) : std::nullopt;
    std::shared_ptr<const PendingApproval> binding;
    const char* rejection = nullptr;
    std::vector<ExpiredApproval> expired;
    {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);
        expired = purgeExpiredApprovals();
        auto it = pending_approvals_.find(operation_id);
        if (it == pending_approvals_.end()) {
            rejection = "OPERATION_NOT_FOUND";
        } else if (it->second.claimed) {
            rejection = "ALREADY_EXECUTED";
        } else {
            binding = it->second.binding;
            requester_id = binding->requester_id;
            it->second.claimed = true;
        }
    }
    if (rejection) {
        logExpiredApprovals(expired);
        auditFailure(rejection);
        const auto message = std::string_view(rejection) == "OPERATION_NOT_FOUND"
            ? fmt::format("Operation '{}' not found. It may have expired or already been executed.",
                          operation_id)
            : fmt::format("Operation '{}' was already claimed.", operation_id);
        return {{"status", "error"}, {"error_code", rejection}, {"message", message}};
    }

    const auto finish = [this, &operation_id]() {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);
        pending_approvals_.erase(operation_id);
    };
    struct ClaimCleanup {
        const decltype(finish)& callback;
        ~ClaimCleanup() { callback(); }
    } cleanup{finish};
    logExpiredApprovals(expired);
    const PendingApproval& approval = *binding;

    if (approver_claim) {
        const auto operation_binding = approvalOperationBinding(
            approval.tool_name, approval.operation_args,
            approval.requester_tenant_id);
        if (approval.requester_id.empty() ||
            approval.requester_tenant_id.empty() ||
            approval.requester_credential_revision_handle.empty() ||
            approver_claim->principal.empty() ||
            approver_claim->tenant_id.empty() ||
            approver_claim->credential_revision_handle.empty()) {
            auditFailure("AUTHORIZATION_REVALIDATION_REQUIRED");
            return {{"status", "error"},
                    {"error_code", "AUTHORIZATION_REVALIDATION_REQUIRED"},
                    {"message", "Verified requester and approver identities are required"}};
        }
        if (approver_claim->tenant_id != approval.requester_tenant_id) {
            auditFailure("APPROVER_TENANT_MISMATCH");
            return {{"status", "error"},
                    {"error_code", "APPROVER_TENANT_MISMATCH"},
                    {"message", "Approver must belong to the requester's tenant"}};
        }
        if (!operation_binding || !approval.approval_bound_handler ||
            approval.handler_identity == 0 ||
            operation_binding->operation != approval.operation ||
            operation_binding->resource != approval.resource) {
            auditFailure("APPROVAL_BINDING_MISMATCH");
            return {{"status", "error"},
                    {"error_code", "APPROVAL_BINDING_MISMATCH"},
                    {"message", "The approved operation binding is invalid"}};
        }
    }

    // Any request-time authorization claim requires revalidation, including
    // incomplete contexts without a principal or tenant. None of these claims
    // proves that authorization remains valid at execution time.
    if (!approver_claim && (approval.network_request ||
        !approval.requester_id.empty() || !approval.requester_tenant_id.empty() ||
        !approval.requester_groups.empty() ||
        !approval.requester_credential_revision_handle.empty())) {
        auditFailure("AUTHORIZATION_REVALIDATION_REQUIRED");
        return {
            {"status", "error"},
            {"error_code", "AUTHORIZATION_REVALIDATION_REQUIRED"},
            {"message",
             "Authenticated approval execution is unavailable until authorization is revalidated"}
        };
    }

    const std::string& tool = approval.tool_name;

    spdlog::info("AI Safety HILG: APPROVED tool='{}' op_id='{}'", tool, operation_id);

    std::string pre_snapshot_path = {};
    const bool needs_snapshot = operation_guard_ && operation_guard_->config().auto_snapshot &&
        (approval.classification == "DESTRUCTIVE" || approval.classification == "CRITICAL");
    if (needs_snapshot) {
        pre_snapshot_path = operation_guard_->config().snapshot_dir +
                            "/" + operation_id + "_pre_op";
        bool snapshot_created = false;
        try {
            snapshot_created = db_ && db_->isOpen() && db_->createCheckpoint(pre_snapshot_path);
        } catch (const std::exception& ex) {
            spdlog::error("AI Safety ASL-8: snapshot failed for op_id='{}': {}", operation_id, ex.what());
        }
        if (!snapshot_created) {
            spdlog::error("AI Safety ASL-8: snapshot unavailable for op_id='{}'", operation_id);
            auditFailure("SNAPSHOT_FAILED");
            return {{"status", "error"}, {"error_code", "SNAPSHOT_FAILED"},
                    {"message", "Required pre-operation snapshot failed"}};
        }
        spdlog::info("AI Safety ASL-8: pre-op snapshot created at '{}' for op_id='{}'",
                     pre_snapshot_path, operation_id);
        logAiEvent(themis::utils::SecurityEventType::AI_SNAPSHOT_CREATED,
                   tool, approval.ai_session_id,
                   {{"operation_id", operation_id}, {"snapshot_path", pre_snapshot_path}});
    }

    // A snapshot or audit sink may take longer than the approval's lifetime.
    // Recheck before invoking even a custom handler; the claim remains consumed.
    if (std::chrono::system_clock::now() >= approval.expires_at) {
        auditFailure("OPERATION_EXPIRED");
        return {{"status", "error"}, {"error_code", "OPERATION_EXPIRED"},
                {"message", "Approval expired before execution"}};
    }

    // A registered handler is not required to call checkOperationGuard again.
    // Recheck the bound operation here, without treating this as an auth fence.
    try {
        if (!operation_guard_) {
            auditFailure("OPERATION_GUARD_UNAVAILABLE");
            return {{"status", "error"}, {"error_code", "OPERATION_GUARD_UNAVAILABLE"},
                    {"message", "Operation guard is unavailable"}};
        }
        const auto decision = operation_guard_->evaluate(
            tool, approval.operation_args, approval.ai_session_id, "");
        if (!decision.block_reason.empty() ||
            (approver_claim && !decision.requires_approval)) {
            auditFailure("EXECUTION_FAILED");
            return {{"status", "error"}, {"error_code", "EXECUTION_FAILED"},
                    {"operation_id", operation_id},
                    {"result", operation_guard_->buildBlockedResponse(decision)}};
        }
    } catch (const std::exception& ex) {
        spdlog::error("AI Safety HILG: guard recheck failed for op_id='{}': {}", operation_id, ex.what());
        auditFailure("OPERATION_GUARD_REVALIDATION_FAILED");
        return {{"status", "error"}, {"error_code", "OPERATION_GUARD_REVALIDATION_FAILED"},
                {"message", "Operation guard recheck failed"}};
    } catch (...) {
        auditFailure("OPERATION_GUARD_REVALIDATION_FAILED");
        return {{"status", "error"}, {"error_code", "OPERATION_GUARD_REVALIDATION_FAILED"},
                {"message", "Operation guard recheck failed"}};
    }

    if (std::chrono::system_clock::now() >= approval.expires_at) {
        auditFailure("OPERATION_EXPIRED");
        return {{"status", "error"}, {"error_code", "OPERATION_EXPIRED"},
                {"message", "Approval expired before execution"}};
    }

    json exec_result;
    try {
        if (!approval.handler) {
            exec_result = {{"status","error"},{"message","Approval handler unavailable"}};
        } else {
            ApprovedOperation context{
                this, tool, approval.operation_args,
                RequestIdentity{approval.requester_id, approval.requester_tenant_id,
                                approval.requester_groups,
                                approval.requester_credential_revision_handle},
                RequestIdentity{approver_claim ? approver_claim->principal : std::string{},
                                approver_claim ? approver_claim->tenant_id : std::string{}, {},
                                approver_claim ? approver_claim->credential_revision_handle
                                         : std::string{}},
                approval.operation,
                approval.resource,
                approval.handler_identity};
            const ToolDispatch dispatch{
                this, tool, approval.handler, context.identity,
                approval.handler_identity, approval.approval_bound_handler};
            RequestIdentityScope identity_scope(context.identity);
            ToolDispatchScope dispatch_scope(dispatch);
            ApprovalScope scope(context);
            exec_result = approval.handler(approval.operation_args);
            if (approver_claim && !context.consumed) {
                exec_result = {{"status", "error"},
                               {"error_code", "APPROVAL_HANDLER_NOT_CONSUMED"}};
            }
        }
    } catch (const std::exception& e) {
        spdlog::error("AI Safety HILG: execution failed for op_id='{}': {}", operation_id, e.what());
        exec_result = {{"status","error"},{"message", "Execution failed"}};
    }

    std::string result_status;
    if (exec_result.is_object() && exec_result.contains("status") &&
        exec_result["status"].is_string()) {
        result_status = exec_result["status"].get<std::string>();
    }
    if ((result_status != "success" && result_status != "dry_run") ||
        (exec_result.is_object() && exec_result.contains("error"))) {
        spdlog::warn("AI Safety HILG: approved operation failed for op_id='{}'", operation_id);
        auditFailure("EXECUTION_FAILED");
        return {{"status", "error"}, {"error_code", "EXECUTION_FAILED"},
                {"operation_id", operation_id}, {"result", exec_result}};
    }

    if (result_status != "dry_run") {
        json execution_details{
            {"operation_id", operation_id}, {"pre_snapshot", pre_snapshot_path},
            {"approved_by", approved_by}};
        if (!requester_id.empty()) {
            execution_details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_OPERATION_EXECUTED,
                   tool, approval.ai_session_id, execution_details);
    } else {
        json dry_run_details{
            {"operation_id", operation_id}, {"operator_id", approved_by},
            {"outcome", "dry_run"}};
        if (!requester_id.empty()) {
            dry_run_details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL, "ai_approve",
                   approval.ai_session_id, dry_run_details);
    }

    json response{
        {"status",                  result_status == "dry_run" ? "dry_run" : "executed"},
        {"operation_id",            operation_id},
        {"approved_by",             approved_by},
        {"pre_operation_snapshot",  pre_snapshot_path},
        {"result",                  exec_result}
    };
    if (!requester_id.empty()) {
        response["requested_by"] = requester_id;
    }
    return response;
}

/**
 * @brief Handle Ai Deny.
 * @param[in] operation_id Identifier of the operation.
 * @return Return value.
 * @details Calls: lock(), find(), end(), fmt::format(), spdlog::info(), erase(), logAiEvent().
 */
json McpServer::handleAiDeny(const std::string& operation_id, const std::string& denied_by) {
    std::string requester_id;
    const auto auditFailure = [&](const char* error_code) {
        json details{{"operation_id", operation_id}, {"operator_id", denied_by},
                     {"outcome", error_code}};
        if (!requester_id.empty()) {
            details["requested_by"] = requester_id;
        }
        logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL, "ai_deny", "", details);
    };
    if (denied_by.empty()) {
        auditFailure("IDENTITY_REQUIRED");
        return {{"status", "error"}, {"error_code", "IDENTITY_REQUIRED"},
                {"message", "An authenticated operator identity is required"}};
    }
    std::string denied_tool;
    std::string denied_session;
    const char* rejection = nullptr;
    std::vector<ExpiredApproval> expired;
    {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);
        expired = purgeExpiredApprovals();
        auto it = pending_approvals_.find(operation_id);
        if (it == pending_approvals_.end()) {
            rejection = "OPERATION_NOT_FOUND";
        } else if (it->second.claimed) {
            rejection = "ALREADY_EXECUTED";
        } else {
            denied_tool = it->second.binding->tool_name;
            denied_session = it->second.binding->ai_session_id;
            requester_id = it->second.binding->requester_id;
            pending_approvals_.erase(it);
        }
    }
    logExpiredApprovals(expired);
    if (rejection) {
        auditFailure(rejection);
        const auto message = std::string_view(rejection) == "OPERATION_NOT_FOUND"
            ? fmt::format("Operation '{}' not found.", operation_id)
            : "Operation has already been claimed.";
        return {{"status", "error"}, {"error_code", rejection}, {"message", message}};
    }
    spdlog::info("AI Safety HILG: DENIED tool='{}' op_id='{}'", denied_tool, operation_id);

    json denial_details{{"operation_id", operation_id}, {"denied_by", denied_by}};
    if (!requester_id.empty()) {
        denial_details["requested_by"] = requester_id;
    }
    logAiEvent(themis::utils::SecurityEventType::AI_OPERATION_DENIED,
               denied_tool, denied_session, denial_details);

    json response{
        {"status",       "denied"},
        {"operation_id", operation_id},
        {"denied_by",    denied_by},
        {"message",      "Operation was denied by operator."}
    };
    if (!requester_id.empty()) {
        response["requested_by"] = requester_id;
    }
    return response;
}

/**
 * @brief Handle Ai Pending Approvals.
 * @return Return value.
 * @details Calls: lock(), purgeExpiredApprovals(), json::array(), push_back(), value(), fmt::format(), size().
 */
json McpServer::handleAiPendingApprovals() {
    json list = json::array();
    std::vector<ExpiredApproval> expired;
    {
        std::lock_guard<std::mutex> lock(pending_approvals_mutex_);
        expired = purgeExpiredApprovals();
        for (const auto& [op_id, state] : pending_approvals_) {
            if (!state.claimed) {
                const auto& pa = *state.binding;
                list.push_back({
                    {"operation_id",  pa.operation_id},
                    {"tool_name",     pa.tool_name},
                    {"classification",pa.classification},
                    {"ai_session_id", pa.ai_session_id},
                    {"requested_by",  pa.requester_id},
                    {"created_at",    pa.approval_response.value("created_at", "")},
                    {"expires_at",    pa.approval_response.value("expires_at", "")},
                    {"approve_url",   fmt::format("/v1/ai/approve/{}", pa.operation_id)},
                    {"deny_url",      fmt::format("/v1/ai/deny/{}", pa.operation_id)}
                });
            }
        }
    }
    logExpiredApprovals(expired);

    return {
        {"status",  "success"},
        {"count",list.size()},
        {"pending", list}
    };
}

/**
 * @brief Purge Expired Approvals.
 * @details Returns audit details for delivery after releasing the queue mutex.
 */
std::vector<McpServer::ExpiredApproval> McpServer::purgeExpiredApprovals() {
    // Caller holds pending_approvals_mutex_.
    std::vector<ExpiredApproval> expired;
    const auto now = std::chrono::system_clock::now();
    for (auto it = pending_approvals_.begin(); it != pending_approvals_.end(); ) {
        if (!it->second.claimed && now >= it->second.binding->expires_at) {
            const auto& approval = *it->second.binding;
            expired.push_back({approval.operation_id, approval.tool_name,
                               approval.ai_session_id, approval.requester_id});
            it = pending_approvals_.erase(it);
        } else {
            ++it;
        }
    }
    return expired;
}

void McpServer::logExpiredApprovals(const std::vector<ExpiredApproval>& expired) {
    for (const auto& item : expired) {
        spdlog::debug("AI Safety HILG: expired op_id='{}' tool='{}'",
                      item.operation_id, item.tool_name);
        logAiEvent(themis::utils::SecurityEventType::AI_OPERATION_EXPIRED,
                   item.tool_name, item.ai_session_id,
                   {{"operation_id", item.operation_id},
                    {"requested_by", item.requester_id}});
    }
}

/**
 * @brief ============================================================================ ASL-10: Rollback endpoint Docs: src/security/ROADMAP.
 * @param[in] snapshot_id Identifier of the snapshot.
 * @return Return value.
 * @details md § Phase 3 (ASL-10) ============================================================================ Calls: size(), std::isalpha(), empty(), std::iscntrl(), std::isalnum(), lexically_relative(), is_absolute(), isOpen().
 */

json McpServer::handleAiRollback(const std::string& snapshot_id, const std::string& operator_id) {
    if (operator_id.empty()) {
        return {{"status", "error"}, {"error_code", "IDENTITY_REQUIRED"},
                {"message", "An authenticated operator identity is required"}};
    }
    auto hasWindowsDrivePrefix = [](const std::string& value) {
        return value.size() >= 2 &&
               std::isalpha(static_cast<unsigned char>(value[0])) &&
               value[1] == ':';
    };
    auto isSafeSnapshotId = [](const std::string& value) {
        constexpr size_t kMaxSnapshotIdLength = 128;
        if (value.empty() || value.size() > kMaxSnapshotIdLength) {
            return false;
        }

        for (const unsigned char ch : value) {
            if (std::iscntrl(ch)) {
                return false;
            }
            const bool is_alnum = std::isalnum(ch) != 0;
            const bool is_allowed_symbol = (ch == '_') || (ch == '-') || (ch == '.');
            if (!is_alnum && !is_allowed_symbol) {
                return false;
            }
        }
        return true;
    };
    auto isPathWithinBase = [](const std::filesystem::path& child,
                               const std::filesystem::path& base) {
        const std::filesystem::path rel = child.lexically_relative(base);
        if (rel.empty() || rel.is_absolute()) {
            return false;
        }
        for (const auto& part : rel) {
            if (part == "..") {
                return false;
            }
        }
        return true;
    };

    if (!db_ || !db_->isOpen()) {
        spdlog::warn("AI Safety ASL-10: rollback requested but database not attached/open");
        return {
            {"status",  "error"},
            {"error_code", "NO_DATABASE"},
            {"message", "Database not attached or not open"}
        };
    }

    // Security: reject path traversal and absolute paths.
    // Use lexically_normal() to normalise the path and verify it stays
    // within the allowed snapshot directory after resolution.
    if (!isSafeSnapshotId(snapshot_id) ||
        snapshot_id.find("..") != std::string::npos ||
        snapshot_id.find('%') != std::string::npos ||
        snapshot_id.find('/') != std::string::npos ||
        snapshot_id.find('\\') != std::string::npos ||
        hasWindowsDrivePrefix(snapshot_id) ||
        std::filesystem::path(snapshot_id).is_absolute()) {
        spdlog::warn("AI Safety ASL-10: rejected invalid snapshot_id='{}'", snapshot_id);
        return {
            {"status",  "error"},
            {"error_code", "INVALID_SNAPSHOT_ID"},
            {"message", "Invalid snapshot ID"}
        };
    }

    const std::string snap_base = operation_guard_
        ? operation_guard_->config().snapshot_dir
        : themisDefaultSnapshotDir();
    const std::filesystem::path base_normal =
        std::filesystem::path(snap_base).lexically_normal();
    const std::filesystem::path snapshot_path =
        (base_normal / snapshot_id).lexically_normal();

    std::error_code ec = {};
    const std::filesystem::path base_abs = std::filesystem::absolute(base_normal, ec).lexically_normal();
    if (ec) {
        spdlog::warn("AI Safety ASL-10: failed to resolve snapshot base path '{}'", snap_base);
        return {
            {"status",  "error"},
            {"error_code", "INVALID_SNAPSHOT_ID"},
            {"message", "Invalid snapshot ID"}
        };
    }
    ec.clear();
    const std::filesystem::path snapshot_abs =
        std::filesystem::absolute(snapshot_path, ec).lexically_normal();
    if (ec || !isPathWithinBase(snapshot_abs, base_abs)) {
        spdlog::warn("AI Safety ASL-10: path escape attempt, snapshot_id='{}'", snapshot_id);
        return {
            {"status",  "error"},
            {"error_code", "INVALID_SNAPSHOT_ID"},
            {"message", "Invalid snapshot ID"}
        };
    }

    spdlog::warn("AI Safety ASL-10: rollback unavailable for snapshot_id='{}' operator='{}'",
                 snapshot_id, operator_id);
    logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL, "ai_rollback", "",
               {{"snapshot_id", snapshot_id}, {"operator_id", operator_id},
                {"outcome", "unavailable"}});
    return {{"status", "error"}, {"error_code", "ROLLBACK_UNAVAILABLE"},
            {"message", "Rollback requires a safe, coordinated checkpoint restore"}};
}

/**
 * @brief Reject MCP snapshot cleanup until safe authorization and coordination exist.
 * @param[in] args Unused tool arguments.
 * @return CLEANUP_UNAVAILABLE without deleting snapshots.
 */

json McpServer::toolAiCleanupSnapshots(const json& /*args*/) {
    spdlog::warn("AI Safety ASL-11: MCP snapshot cleanup unavailable");
    logAiEvent(themis::utils::SecurityEventType::AI_TOOL_CALL,
               "ai_cleanup_snapshots", "", {{"outcome", "unavailable"}});
    return {{"status", "error"}, {"error_code", "CLEANUP_UNAVAILABLE"},
            {"message", "Snapshot cleanup requires authorization and safe coordination"}};
}

// ============================================================================
// StdioTransport Implementation
// ============================================================================

/**
 * @brief Stdio Read Fn Mutex.
 * @return Return value.
 * @details Implements stdioReadFnMutex without additional internal calls.
 */
static std::mutex& stdioReadFnMutex() { static std::mutex m; return m; }
/**
 * @brief Stdio Read Fn Storage.
 * @return Return value.
 * @details Implements stdioReadFnStorage without additional internal calls.
 */
static StdioTransport::StdioReadFn& stdioReadFnStorage() {
    static StdioTransport::StdioReadFn fn;
    return fn;
}
/**
 * @brief Set Stdio Read Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lk(), stdioReadFnMutex(), stdioReadFnStorage(), std::move().
 */
void StdioTransport::setStdioReadFn(StdioReadFn fn) {
    std::lock_guard<std::mutex> lk(stdioReadFnMutex());
    stdioReadFnStorage() = std::move(fn);
}

#ifdef _WIN32
struct StdioTransport::WindowsStdinState {
    explicit WindowsStdinState(asio::io_context& io, HANDLE input)
        : timer(io), handle(input) {}
    asio::steady_timer timer;
    HANDLE handle; // Borrowed; the caller must keep stdin open and exclusive.
    std::string line;
    bool discard_line = false;
};

namespace {
std::mutex& windowsPipeOwnerMutex() {
    static std::mutex mutex;
    return mutex;
}
std::weak_ptr<void>& windowsPipeOwner() {
    static std::weak_ptr<void> owner;
    return owner;
}
bool claimWindowsPipe(const std::shared_ptr<void>& state) {
    std::lock_guard lock(windowsPipeOwnerMutex());
    if (!windowsPipeOwner().expired()) return false;
    windowsPipeOwner() = state;
    return true;
}
void releaseWindowsPipe(const std::shared_ptr<void>& state) {
    std::lock_guard lock(windowsPipeOwnerMutex());
    if (windowsPipeOwner().lock() == state) windowsPipeOwner().reset();
}
}
#endif

StdioTransport::StdioTransport(asio::io_context& io_context, int buffer_size)
    : io_context_(io_context), buffer_size_(buffer_size), read_buffer_(buffer_size)
#ifdef _WIN32
    , stdin_strand_(asio::make_strand(io_context))
#endif
{
#ifdef _WIN32
    output_owner_id_ = WindowsStdoutBroker::createOwner();
#endif
}

StdioTransport::~StdioTransport() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), defined(), spdlog::info(), readStdin(), lk(), stdioReadFnMutex(), stdioReadFnStorage(), fn().
 */
void StdioTransport::start() {
#ifdef _WIN32
    std::lock_guard lock(stdin_mutex_);
#endif
    bool expected = false;
    if (!is_running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
      return;
    }
#ifdef _WIN32
    if (weak_from_this().expired()) {
        is_running_.store(false, std::memory_order_release);
        throw std::logic_error("Windows MCP stdio transport requires shared ownership");
    }
    try {
        output_generation_ = windowsStdoutBroker().activate(output_owner_id_);
    } catch (...) {
        is_running_.store(false, std::memory_order_release);
        throw;
    }
#endif
    
#if defined(_WIN32) || defined(__unix__) || defined(__APPLE__)
    // Start async stdin reading
#ifdef _WIN32
    OutputDebugStringA("MCP stdio transport started\n");
#else
    spdlog::info("MCP stdio transport started");
#endif
    try {
        readStdin();
    } catch (...) {
#ifdef _WIN32
        if (stdin_state_) releaseWindowsPipe(stdin_state_);
        stdin_state_.reset();
#endif
        is_running_.store(false, std::memory_order_release);
        throw;
    }
#else
    // PERMANENT HARDWARE FALLBACK NOTE (MCP StdioTransport — exotic platform):
    // Purpose: Allow McpServer StdioTransport to be compiled and linked on
    //   platforms other than Windows, Unix, and macOS (e.g., embedded or
    //   exotic toolchain targets).  On those platforms, async stdin reading
    //   via platform threads is not implemented; the transport runs but
    //   silently ignores all stdin input — unless a StdioReadFn is injected
    //   via StdioTransport::setStdioReadFn().
    // Activation: Compiled when none of _WIN32, __unix__, __APPLE__ are defined.
    // Production Delta: Without an injected StdioReadFn, MCP clients connected
    //   via stdio receive no responses (transport deaf).
    // Note: Inject a platform-specific reader via setStdioReadFn() at startup,
    //   or add the target platform guard to the `#if` condition above.
    {
        StdioReadFn fn;
        {
            std::lock_guard<std::mutex> lk(stdioReadFnMutex());
            fn = stdioReadFnStorage();
        }
        if (fn) {
            spdlog::info("MCP stdio transport started with injected platform reader");
            try { fn(); } catch (...) {}
        } else {
            is_running_.store(false, std::memory_order_release);
            spdlog::warn("MCP stdio transport disabled: unsupported platform and no StdioReadFn injected");
        }
    }
#endif
}

/**
 * @brief Stop.
 * @details Calls: exchange(), spdlog::info().
 */
void StdioTransport::stop() {
#ifdef _WIN32
    std::lock_guard lock(stdin_mutex_);
#endif
    const bool was_running = is_running_.exchange(false, std::memory_order_acq_rel);
#ifdef _WIN32
    const auto output_generation = output_generation_.exchange(0, std::memory_order_acq_rel);
    if (output_generation != 0) {
        windowsStdoutBroker().cancel(output_owner_id_, output_generation);
    }
    if (!was_running && !stdin_state_) return;
    if (stdin_state_) {
        // Destroying the generation cancels its timer; callbacks hold only weak references.
        releaseWindowsPipe(stdin_state_);
        stdin_state_.reset();
    }
#else
    if (!was_running) return;
#endif
    if (was_running) {
#ifdef _WIN32
        OutputDebugStringA("MCP stdio transport stopped\n");
#else
        spdlog::info("MCP stdio transport stopped");
#endif
    }
}

/**
 * @brief Send.
 * @param[in] message Input parameter.
 * @details Calls: load(), writeStdout(), dump().
 */
void StdioTransport::send(const json& message) {
#ifdef _WIN32
    const auto generation = output_generation_.load(std::memory_order_acquire);
#else
    constexpr std::uint64_t generation = 0;
#endif
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    writeStdout(message.dump() + "\n", generation);
}

void StdioTransport::handleInputLine(const std::string& line) {
    const json response = inputLineResponse(line);
    if (!response.is_null()) {
        send(response);
    }
}

json StdioTransport::inputLineResponse(const std::string& line) {
    json request;
    try {
        request = json::parse(line);
    } catch (const json::exception& e) {
        logTransportError("MCP stdio parse failed", e);
        return {{"jsonrpc", "2.0"}, {"id", nullptr},
                {"error", {{"code", -32700}, {"message", "Parse error"}}}};
    }

    return dispatchTransportMessage(message_handler_, request);
}

#ifdef _WIN32
bool StdioTransport::isCurrentWindowsStdin(const std::shared_ptr<WindowsStdinState>& state) {
    std::lock_guard lock(stdin_mutex_);
    return stdin_state_ == state && is_running_.load(std::memory_order_acquire);
}

void StdioTransport::finishWindowsStdin(const std::shared_ptr<WindowsStdinState>& state) {
    std::lock_guard lock(stdin_mutex_);
    if (stdin_state_ == state) {
        is_running_.store(false, std::memory_order_release);
        releaseWindowsPipe(state);
        stdin_state_.reset();
    }
}

void StdioTransport::pollWindowsPipe(const std::shared_ptr<WindowsStdinState>& state) {
    char buffer[4096];
    DWORD bytes_read = 0;
    {
        // No other generation can start a read between PeekNamedPipe and ReadFile.
        // The stdin handle must also have no readers outside this transport.
        std::lock_guard lock(stdin_mutex_);
        if (stdin_state_ != state || !is_running_.load(std::memory_order_acquire)) {
            return;
        }
        DWORD available = 0;
        if (!PeekNamedPipe(state->handle, nullptr, 0, nullptr, &available, nullptr)) {
            const DWORD error = GetLastError();
            if (error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF && error != ERROR_NO_DATA) {
                errors::logError(errors::ErrorCode::ERR_MCP_TRANSPORT_FAILED,
                                 "Failed to inspect MCP stdin pipe");
            }
            is_running_.store(false, std::memory_order_release);
            releaseWindowsPipe(state);
            stdin_state_.reset();
            return;
        }
        if (available != 0) {
            const DWORD requested = std::min(available, static_cast<DWORD>(sizeof(buffer)));
            const BOOL read_ok = ReadFile(state->handle, buffer, requested, &bytes_read, nullptr);
            if (!read_ok || bytes_read == 0) {
                const DWORD error = read_ok ? ERROR_HANDLE_EOF : GetLastError();
                if (error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF && error != ERROR_NO_DATA) {
                    errors::logError(errors::ErrorCode::ERR_MCP_TRANSPORT_FAILED,
                                     "Failed to read MCP stdin pipe");
                }
                is_running_.store(false, std::memory_order_release);
                releaseWindowsPipe(state);
                stdin_state_.reset();
                return;
            }
        }
    }

    for (DWORD i = 0; i < bytes_read; ++i) {
        if (!isCurrentWindowsStdin(state)) {
            return;
        }
        if (buffer[i] == '\n') {
            json response;
            if (state->discard_line) {
                response = {{"jsonrpc", "2.0"}, {"id", nullptr},
                            {"error", {{"code", -32600}, {"message", "Request line too large"}}}};
            } else {
                response = inputLineResponse(state->line);
            }
            state->line.clear();
            state->discard_line = false;
            if (!response.is_null()) {
                bool send_failed = false;
                {
                    std::lock_guard lock(stdin_mutex_);
                    if (stdin_state_ == state && is_running_.load(std::memory_order_acquire)) {
                        try {
                            send(response);
                        } catch (const std::exception& e) {
                            windowsStdoutBroker().fail();
                            logTransportError("MCP stdio response enqueue failed", e);
                            send_failed = true;
                        }
                    }
                }
                if (send_failed) {
                    finishWindowsStdin(state);
                    return;
                }
            }
        } else if (!state->discard_line) {
            if (state->line.size() == kMaxPipeLineBytes) {
                state->line.clear();
                state->discard_line = true;
            } else {
                state->line.push_back(buffer[i]);
            }
        }
    }

    std::lock_guard lock(stdin_mutex_);
    if (stdin_state_ != state || !is_running_.load(std::memory_order_acquire)) {
        return;
    }
    std::weak_ptr<StdioTransport> weak_self = weak_from_this();
    std::weak_ptr<WindowsStdinState> weak_state = state;
    auto next = [weak_self, weak_state]() {
        const auto self = weak_self.lock();
        const auto current = weak_state.lock();
        if (self && current) {
            try {
                self->pollWindowsPipe(current);
            } catch (...) {
                self->finishWindowsStdin(current);
                throw;
            }
        }
    };
    if (bytes_read != 0) {
        asio::post(stdin_strand_, std::move(next));
    } else {
        state->timer.expires_after(std::chrono::milliseconds(10));
        state->timer.async_wait(asio::bind_executor(stdin_strand_,
            [next = std::move(next)](const boost::system::error_code& error) {
                if (!error) next();
            }));
    }
}
#endif

/**
 * @brief Read Stdin.
 * @details Calls: defined(), weak_from_this(), asio::post(), lock(), GetStdHandle(), errors::logError(), load(), PeekNamedPipe().
 */
void StdioTransport::readStdin() {
#if defined(_WIN32)
    // start() holds stdin_mutex_ while publishing this generation.
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    auto state = std::make_shared<WindowsStdinState>(io_context_, input);
    stdin_state_ = state;
    std::weak_ptr<StdioTransport> weak_self = weak_from_this();
    std::weak_ptr<WindowsStdinState> weak_state = state;
    if (input != nullptr && input != INVALID_HANDLE_VALUE && GetFileType(input) == FILE_TYPE_PIPE) {
        if (!claimWindowsPipe(state)) {
            stdin_state_.reset();
            is_running_.store(false, std::memory_order_release);
            OutputDebugStringA("MCP stdin pipe already has a StdioTransport reader\n");
            return;
        }
        asio::post(stdin_strand_, [weak_self, weak_state]() {
            const auto self = weak_self.lock();
            const auto current = weak_state.lock();
            if (self && current) {
                try {
                    self->pollWindowsPipe(current);
                } catch (...) {
                    self->finishWindowsStdin(current);
                    throw;
                }
            }
        });
        return;
    }

    // Legacy console/file fallback remains blocking and outside the pipe contract.
    asio::post(io_context_, [weak_self, weak_state]() {
        auto self = weak_self.lock();
        auto current = weak_state.lock();
        if (!self || !current || !self->isCurrentWindowsStdin(current)) {
          return;
        }
        HANDLE h_stdin = current->handle;
        if (h_stdin == INVALID_HANDLE_VALUE || h_stdin == nullptr) {
            errors::logError(errors::ErrorCode::ERR_MCP_STDIO_INIT_FAILED, "stdin handle");
            self->finishWindowsStdin(current);
            return;
        }

        while (self->isCurrentWindowsStdin(current)) {
            DWORD bytes_read = 0;
            char buffer[1];
            DWORD mode = 0;
            GetConsoleMode(h_stdin, &mode);
            if (ReadFile(h_stdin, buffer, 1, &bytes_read, nullptr) && bytes_read > 0) {
                std::string line(1, buffer[0]);
                while (std::cin.peek() != '\n' && std::cin.peek() != EOF) {
                    char ch = 0;
                    if (std::cin.get(ch)) line += ch;
                    else break;
                }
                if (std::cin.peek() == '\n') std::cin.get();
                if (!self->isCurrentWindowsStdin(current)) continue;
                const auto response = self->inputLineResponse(line);
                if (!response.is_null()) {
                    std::lock_guard lock(self->stdin_mutex_);
                    if (self->stdin_state_ == current &&
                        self->is_running_.load(std::memory_order_acquire)) {
                        self->send(response);
                    }
                }
            }
        }
    });
#elif defined(__unix__) || defined(__APPLE__)
    // POSIX implementation using select()
    std::weak_ptr<StdioTransport> weak_self = weak_from_this();
    asio::post(io_context_, [weak_self]() {
        auto self = weak_self.lock();
        if (!self) {
          return;
        }

        while (self->is_running_.load(std::memory_order_acquire)) {
            // Use select to check if stdin has data with timeout
            fd_set readfds;
            FD_ZERO(&readfds);
            FD_SET(STDIN_FILENO, &readfds);
            
            struct timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 100000; // 100ms timeout
            
            int result = select(STDIN_FILENO + 1, &readfds, NULL, NULL, &tv);
            
            if (result > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
                // Read available data
                std::string line = {};
                if (std::getline(std::cin, line)) {
                    self->handleInputLine(line);
                } else {
                    // EOF on stdin
                    self->is_running_.store(false, std::memory_order_release);
                    break;
                }
            }
        }
    });
#else
    spdlog::warn("MCP stdio transport not supported on this platform");
#endif
}

/**
 * @brief Write Stdout.
 * @param[in] data Input parameter.
 * @details Implements writeStdout without additional internal calls.
 */
void StdioTransport::writeStdout(const std::string& data, [[maybe_unused]] std::uint64_t generation) {
#ifdef _WIN32
    windowsStdoutBroker().enqueue(output_owner_id_, generation, data);
#else
    static std::mutex stdout_mutex;
    std::lock_guard lock(stdout_mutex);
    std::cout << data << std::flush;
#endif
}

// ============================================================================
// SseTransport Implementation
// ============================================================================

SseTransport::SseTransport(asio::io_context& io_context, int keepalive_ms)
    : io_context_(io_context), keepalive_ms_(keepalive_ms),
      keepalive_timer_(io_context) {
}

SseTransport::~SseTransport() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), spdlog::info(), scheduleKeepalive().
 */
void SseTransport::start() {
    bool expected = false;
    if (!is_running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
      return;
    }
    spdlog::info("MCP SSE transport started with {}ms keepalive interval", keepalive_ms_);
    
    // Start keepalive timer
    scheduleKeepalive();
}

/**
 * @brief Stop.
 * @details Calls: exchange(), cancel(), lock(), clear(), spdlog::info().
 */
void SseTransport::stop() {
    if (!is_running_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    keepalive_timer_.cancel();
    
    // Clear all clients
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        clients_.clear();
    }
    
    spdlog::info("MCP SSE transport stopped");
}

/**
 * @brief Send.
 * @param[in] message Input parameter.
 * @details Calls: load(), dump(), lock(), spdlog::debug(), size().
 */
void SseTransport::send(const json& message) {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    // Format as SSE event
    std::string event_data = "data: " + message.dump() + "\n\n";
    
    // Store in all clients' buffers
    std::lock_guard<std::mutex> lock(clients_mutex_);
    for (auto& [client_id, buffer] : clients_) {
        buffer += event_data;
    }
    
    spdlog::debug("MCP SSE event sent to {} clients",clients_.size());
}

/**
 * @brief Add Client.
 * @param[in] client_id Identifier of the client.
 * @details Calls: lock(), spdlog::debug(), size().
 */
void SseTransport::addClient(const std::string& client_id) {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    clients_[client_id] = "";
    spdlog::debug("MCP SSE client added: {}, total clients: {}", client_id,clients_.size());
}

/**
 * @brief Remove Client.
 * @param[in] client_id Identifier of the client.
 * @details Calls: lock(), erase(), spdlog::debug(), size().
 */
void SseTransport::removeClient(const std::string& client_id) {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    clients_.erase(client_id);
    spdlog::debug("MCP SSE client removed: {}, remaining clients: {}", client_id,clients_.size());
}

/**
 * @brief Get Client Data.
 * @param[in] client_id Identifier of the client.
 * @return Return value.
 * @details Calls: lock(), find(), end(), clear().
 */
std::string SseTransport::getClientData(const std::string& client_id) {
    std::lock_guard<std::mutex> lock(clients_mutex_);
    auto it = clients_.find(client_id);
    if (it != clients_.end()) {
        std::string data = it->second;
        it->second.clear(); // Clear buffer after retrieval
        return data;
    }
    return "";
}

/**
 * @brief Send Keepalive.
 * @details Calls: load(), lock(), spdlog::trace(), size().
 */
void SseTransport::sendKeepalive() {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    // Send SSE comment as keepalive
    std::string keepalive = ": keepalive\n\n";
    
    std::lock_guard<std::mutex> lock(clients_mutex_);
    for (auto& [client_id, buffer] : clients_) {
        buffer += keepalive;
    }
    
    spdlog::trace("MCP SSE keepalive sent to {} clients",clients_.size());
}

/**
 * @brief Schedule Keepalive.
 * @details Calls: load(), expires_after(), std::chrono::milliseconds(), weak_from_this(), async_wait(), lock(), sendKeepalive().
 */
void SseTransport::scheduleKeepalive() {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    keepalive_timer_.expires_after(std::chrono::milliseconds(keepalive_ms_));
    std::weak_ptr<SseTransport> weak_self = weak_from_this();
    keepalive_timer_.async_wait([weak_self](const boost::system::error_code& ec) {
        auto self = weak_self.lock();
        if (!self) {
          return;
        }

        if (!ec && self->is_running_.load(std::memory_order_acquire)) {
            self->sendKeepalive();
            self->scheduleKeepalive();
        }
    });
}

// ============================================================================
// WebSocketTransport Implementation
// ============================================================================

WebSocketTransport::WebSocketTransport(asio::io_context& io_context, int ping_interval_ms)
    : io_context_(io_context), ping_interval_ms_(ping_interval_ms),
      ping_timer_(io_context) {
}

WebSocketTransport::~WebSocketTransport() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), spdlog::info(), schedulePing().
 */
void WebSocketTransport::start() {
    bool expected = false;
    if (!is_running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
      return;
    }
    spdlog::info("MCP WebSocket transport started with {}ms ping interval", ping_interval_ms_);
    
    // Start ping timer
    schedulePing();
}

/**
 * @brief Stop.
 * @details Calls: exchange(), cancel(), lock(), clear(), spdlog::info().
 */
void WebSocketTransport::stop() {
    if (!is_running_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    ping_timer_.cancel();
    
    // Clear all sessions
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        sessions_.clear();
    }
    
    spdlog::info("MCP WebSocket transport stopped");
}

/**
 * @brief Send.
 * @param[in] message Input parameter.
 * @details Calls: load(), dump(), lock(), push(), spdlog::debug().
 */
void WebSocketTransport::send(const json& message) {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    std::string msg_str = message.dump();
    
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    for (auto& [session_id, session_data] : sessions_) {
        if (session_data.is_active) {
            // Queue message for session
            session_data.pending_messages.push(msg_str);
            spdlog::debug("MCP WebSocket message queued for session: {}", session_id);
        }
    }
}

/**
 * @brief Send To Session.
 * @param[in] session_id Identifier of the session.
 * @param[in] message Input parameter.
 * @details Calls: load(), dump(), lock(), find(), end(), push(), spdlog::debug().
 */
void WebSocketTransport::sendToSession(const std::string& session_id, const json& message) {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    std::string msg_str = message.dump();
    
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    auto it = sessions_.find(session_id);
    if (it != sessions_.end() && it->second.is_active) {
        it->second.pending_messages.push(msg_str);
        spdlog::debug("MCP WebSocket message sent to session: {}", session_id);
    }
}

/**
 * @brief Add Session.
 * @param[in] session_id Identifier of the session.
 * @details Calls: lock(), spdlog::debug(), size().
 */
void WebSocketTransport::addSession(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    sessions_[session_id] = SessionData{true, {}};
    spdlog::debug("MCP WebSocket session added: {}, total sessions: {}", session_id,sessions_.size());
}

/**
 * @brief Remove Session.
 * @param[in] session_id Identifier of the session.
 * @details Calls: lock(), erase(), spdlog::debug(), size().
 */
void WebSocketTransport::removeSession(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    sessions_.erase(session_id);
    spdlog::debug("MCP WebSocket session removed: {}, remaining sessions: {}", session_id,sessions_.size());
}

/**
 * @brief Get Pending Messages.
 * @param[in] session_id Identifier of the session.
 * @return Return value.
 * @details Calls: lock(), find(), end(), empty(), push_back(), std::move(), front(), pop().
 */
std::vector<std::string> WebSocketTransport::getPendingMessages(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    auto it = sessions_.find(session_id);
    if (it != sessions_.end()) {
        std::vector<std::string> messages = {};

        while (!it->second.pending_messages.empty()) {
            messages.push_back(std::move(it->second.pending_messages.front()));
            it->second.pending_messages.pop();
        }
        return messages;
    }
    return {};
}

/**
 * @brief Handle Message.
 * @param[in] session_id Identifier of the session.
 * @param[in] message Input parameter.
 * @details Calls: load(), json::parse(), message_handler_(), sendToSession(), errors::logError(), what(), std::string().
 */
void WebSocketTransport::handleMessage(const std::string& session_id, const std::string& message) {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    json request;
    try {
        request = json::parse(message);
    } catch (const json::exception& e) {
        logTransportError("MCP WebSocket parse failed", e);
        sendToSession(session_id, {{"jsonrpc", "2.0"}, {"id", nullptr},
                                   {"error", {{"code", -32700}, {"message", "Parse error"}}}});
        return;
    }

    const json response = dispatchTransportMessage(message_handler_, request);
    if (!response.is_null()) {
        sendToSession(session_id, response);
    }
}

/**
 * @brief Send Ping.
 * @details Calls: load(), lock(), spdlog::trace().
 */
void WebSocketTransport::sendPing() {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    // Send ping to all active sessions
    json ping_message = {
        {"jsonrpc", "2.0"},
        {"method", "ping"},
        {"params", {}}
    };
    
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    size_t active_count = 0;
    for (const auto& [session_id, session_data] : sessions_) {
        if (session_data.is_active) {
            active_count++;
        }
    }
    
    spdlog::trace("MCP WebSocket ping scheduled for {} active sessions", active_count);
}

/**
 * @brief Schedule Ping.
 * @details Calls: load(), expires_after(), std::chrono::milliseconds(), weak_from_this(), async_wait(), lock(), sendPing().
 */
void WebSocketTransport::schedulePing() {
    if (!is_running_.load(std::memory_order_acquire)) {
      return;
    }
    
    ping_timer_.expires_after(std::chrono::milliseconds(ping_interval_ms_));
    std::weak_ptr<WebSocketTransport> weak_self = weak_from_this();
    ping_timer_.async_wait([weak_self](const boost::system::error_code& ec) {
        auto self = weak_self.lock();
        if (!self) {
          return;
        }

        if (!ec && self->is_running_.load(std::memory_order_acquire)) {
            self->sendPing();
            self->schedulePing();
        }
    });
}

/**
 * @brief ============================================================================ Group 1: Knowledge Graph Tool Handlers (Q4 2026) ============================================================================
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), std::min(), std::max(), value(), fmt::format(), toolQuery().
 */

json McpServer::toolKgNeighbours(const json& args) {
    try {
        if (!args.contains("node_id") || args["node_id"].get<std::string>().empty()) {
            spdlog::warn("kg_neighbours: missing required parameter node_id");
            return {{"error", "missing parameter: node_id"}};
        }

        const std::string node_id   = args["node_id"].get<std::string>();
        const int         depth     = std::min(std::max(args.value("depth", 1), 1), 5);
        const int         max_nodes = std::min(std::max(args.value("max_nodes", 100), 1), 1000);
        const std::string collection = args.value("collection", "");
        if (!validGraphLiteral(node_id) || !validGraphLiteral(collection)) {
            return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                    {"message", "Graph identifiers must be at most 1024 bytes and contain no control characters"}};
        }

        // Build AQL graph traversal
        std::string graph_clause = "GRAPH " + json(collection.empty() ? "default" : collection).dump();
        std::string aql = fmt::format(
            "FOR v, e IN 1..{} ANY {} {} RETURN {{v: v, e: e}}",
            depth, json(node_id).dump(), graph_clause);

        json query_args = {{"query", aql}, {"language", "aql"}};
        json qresult = toolQuery(query_args);
        if (qresult.value("status", "") != "success") {
            return qresult;
        }
        if (!qresult.contains("results") || !qresult["results"].is_array()) {
            return {{"status", "error"}, {"message", "Invalid graph query result"}};
        }

        json nodes = json::array();
        json edges = json::array();
        bool truncated = false;

        for (auto& row : qresult["results"]) {
            if (nodes.size() >= max_nodes) {
                truncated = true;
                break;
            }
            if (row.contains("v") && !row["v"].is_null()) {
                json node = {{"id", row["v"].value("_id", "")}, {"properties", row["v"]}};
                nodes.push_back(node);
            }
            if (row.contains("e") && !row["e"].is_null()) {
                json edge = {
                    {"from",   row["e"].value("_from", "")},
                    {"to",     row["e"].value("_to", "")},
                    {"type",   row["e"].value("type", "")},
                    {"weight", row["e"].value("weight", 1.0)}
                };
                edges.push_back(edge);
            }
        }

        spdlog::info("kg_neighbours: node={} depth={} nodes_found={}", node_id, depth,nodes.size());
        return {
            {"node_id",      node_id},
            {"depth_reached", depth},
            {"nodes",        nodes},
            {"edges",        edges},
            {"truncated",    truncated}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Tool Kg Shortest Path.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), value(), json::array(), json::object(), fmt::format(), toolQuery().
 */
json McpServer::toolKgShortestPath(const json& args) {
    try {
        if (!args.contains("from_node") || args["from_node"].get<std::string>().empty()) {
            spdlog::warn("kg_shortest_path: missing required parameter from_node");
            return {{"error", "missing parameter: from_node"}};
        }
        if (!args.contains("to_node") || args["to_node"].get<std::string>().empty()) {
            spdlog::warn("kg_shortest_path: missing required parameter to_node");
            return {{"error", "missing parameter: to_node"}};
        }

        const std::string from_node  = args["from_node"].get<std::string>();
        const std::string to_node    = args["to_node"].get<std::string>();
        const std::string collection = args.value("collection", "");
        const int         max_hops   = args.value("max_hops", 10);
        if (!validGraphLiteral(from_node) || !validGraphLiteral(to_node) ||
            !validGraphLiteral(collection)) {
            return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                    {"message", "Graph identifiers must be at most 1024 bytes and contain no control characters"}};
        }
        if (max_hops < 0) {
            return {{"status", "error"}, {"message", "max_hops must be non-negative"}};
        }

        if (from_node == to_node) {
            if (!db_ || !db_->isOpen()) {
                return {{"status", "error"}, {"message", "Database not attached or not open"}};
            }
            return {{"status", "error"},
                    {"message", "Cannot verify graph node existence for a zero-hop path"}};
        }

        std::string graph_clause = "GRAPH " + json(collection.empty() ? "default" : collection).dump();
        std::string aql = fmt::format(
            "FOR v, e IN ANY SHORTEST_PATH {} TO {} {} RETURN {{v: v, e: e}}",
            json(from_node).dump(), json(to_node).dump(), graph_clause);

        json query_args = {{"query", aql}, {"language", "aql"}};
        json qresult = toolQuery(query_args);

        if (qresult.value("status", "") != "success") {
            return qresult;
        }
        if (!qresult.contains("results") || !qresult["results"].is_array()) {
            return {{"status", "error"}, {"message", "Invalid graph query result"}};
        }
        if (qresult["results"].empty()) {
            return {{"path", json::array()}, {"edges", json::array()}, {"hop_count", 0}, {"found", false}};
        }

        json path  = json::array();
        json edges = json::array();
        for (auto& row : qresult["results"]) {
            if (row.contains("v") && !row["v"].is_null()) {
                path.push_back({{"id", row["v"].value("_id", "")}, {"properties", row["v"]}});
            }
            if (row.contains("e") && !row["e"].is_null()) {
                edges.push_back({
                    {"from", row["e"].value("_from", "")},
                    {"to",   row["e"].value("_to", "")},
                    {"type", row["e"].value("type", "")}
                });
            }
        }

        const std::size_t hop_count = edges.size();
        const bool found = hop_count > 0 && hop_count <= static_cast<std::size_t>(max_hops);

        spdlog::info("kg_shortest_path: from={} to={} hops={} found={}", from_node, to_node, hop_count, found);
        return {
            {"path",      path},
            {"edges",     edges},
            {"hop_count", hop_count},
            {"found",     found}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Read graph-node properties through the exact tenant entity provider.
 * @param[in] args Requires collection and an unqualified node primary key.
 * @return Typed found, not-found, denied, input, or storage outcome.
 * @note The operation performs no global graph key read and has no fallback.
 */
json McpServer::toolKgNodeProperties(const json& args) {
    if (!args.is_object()) {
        return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                {"message", "Tool arguments must be an object"}};
    }
    if (!args.contains("node_id") || !args["node_id"].is_string()) {
        return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                {"message", "node_id must be an unqualified graph vertex primary key"}};
    }
    const auto node_id = args["node_id"].get<std::string>();
    if (!validGraphNodeId(node_id)) {
        return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                {"message", "node_id must be non-empty, at most 1024 bytes, unqualified, and contain no control characters"}};
    }
    if (!args.contains("collection") || !args["collection"].is_string() ||
        args["collection"].get_ref<const std::string&>().empty()) {
        return {{"status", "error"}, {"error_code", "COLLECTION_REQUIRED"},
                {"message", "An exact collection is required"}};
    }
    if (!tenant_entity_service_) {
        return {{"status", "error"}, {"error_code", "ENTITY_PROVIDER_UNAVAILABLE"},
                {"message", "Tenant-aware entity provider is unavailable"}};
    }
    if (!current_request_identity) {
        return {{"status", "error"}, {"error_code", "AUTHENTICATION_REQUIRED"},
                {"message", "Verified tenant identity is required"}};
    }

    constexpr std::size_t kMaxEntityBytes = 1024 * 1024;
    const auto collection = args["collection"].get<std::string>();
    const TenantEntityOperationService::Identity identity{
        current_request_identity->principal_id,
        current_request_identity->tenant_id,
        current_request_identity->credential_revision_handle};
    TenantEntityOperationService::Result result;
    try {
        result = tenant_entity_service_->read(
            identity, collection, node_id, kMaxEntityBytes);
    } catch (const std::exception&) {
        return {{"status", "error"}, {"error_code", "STORAGE_ERROR"},
                {"message", "Graph node storage read failed"}};
    }
    if (result.ok()) {
        if (!result.entity_json) {
            return {{"status", "success"}, {"outcome", "NOT_FOUND"},
                    {"collection", collection}, {"id", node_id},
                    {"properties", json::object()}, {"found", false}};
        }
        try {
            return {{"status", "success"}, {"outcome", "FOUND"},
                    {"collection", collection}, {"id", node_id},
                    {"properties", json::parse(*result.entity_json)},
                    {"found", true}};
        } catch (const std::exception&) {
            return {{"status", "error"}, {"error_code", "DESERIALIZATION_ERROR"},
                    {"message", "Graph node data could not be decoded"}};
        }
    }

    using Failure = TenantEntityOperationService::Failure;
    switch (result.failure) {
        case Failure::InvalidInput:
            return {{"status", "error"}, {"error_code", "INVALID_GRAPH_IDENTIFIER"},
                    {"message", result.message}};
        case Failure::AuthenticationRequired:
            return {{"status", "error"}, {"error_code", "AUTHENTICATION_REQUIRED"},
                    {"message", result.message}};
        case Failure::AuthorizationDenied:
            return {{"status", "error"}, {"error_code", "ACCESS_DENIED"},
                    {"message", result.message}};
        case Failure::TenantUnavailable:
            return {{"status", "error"}, {"error_code", "TENANT_UNAVAILABLE"},
                    {"message", result.message}};
        case Failure::NotFound:
            return {{"status", "success"}, {"outcome", "NOT_FOUND"},
                    {"collection", collection}, {"id", node_id},
                    {"properties", json::object()}, {"found", false}};
        case Failure::TransactionFailure:
        case Failure::ResultTooLarge:
            return {{"status", "error"},
                    {"error_code", result.failure == Failure::ResultTooLarge
                                       ? "ENTITY_TOO_LARGE" : "STORAGE_ERROR"},
                    {"message", result.message}};
        case Failure::None:
            break;
    }
    return {{"status", "error"}, {"error_code", "STORAGE_ERROR"},
            {"message", "Graph node lookup failed"}};
}

/**
 * @brief ============================================================================ Group 2: Vector / Hybrid / RAG Tool Handlers (Q4 2026) ============================================================================
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), std::min(), std::max(), value(), json::array(), toolLLMEmbed().
 */

json McpServer::toolSemanticSearch(const json& args) {
    try {
        if (!args.contains("query") || args["query"].get<std::string>().empty()) {
            spdlog::warn("semantic_search: missing required parameter query");
            return {{"error", "missing parameter: query"}};
        }
        if (!db_ || !db_->isOpen()) {
            return {{"status", "error"}, {"message", "Database not attached or not open"}};
        }

        const std::string query_text = args["query"].get<std::string>();
        const int         top_k      = std::min(std::max(args.value("top_k", 10), 1), 200);
        const std::string collection = args.value("collection", "");
        const double      threshold  = args.value("threshold", 0.0);

        std::string embedding_model = "default";
        json query_vec = json::array();

#ifdef THEMIS_ENABLE_LLM
        const auto embed_result = toolLLMEmbed({{"text", query_text}});
        if (embed_result.value("status", "") != "success") {
            return embed_result;
        }
        if (!embed_result.contains("embedding") || !embed_result["embedding"].is_array() ||
            embed_result["embedding"].empty()) {
            return {{"status", "error"}, {"message", "Embedding backend returned no vector"}};
        }
        query_vec = embed_result["embedding"];
#else
        return {{"status", "error"}, {"message", "Embedding backend is not available"}};
#endif

        const std::string coll_name = collection.empty() ? "documents" : collection;
        const std::string aql = fmt::format(
            "FOR doc IN {} "
            "  LET score = COSINE_SIMILARITY(doc.embedding, @qvec) "
            "  FILTER score >= @threshold "
            "  SORT score DESC "
            "  LIMIT @k "
            "  RETURN {{id: doc._id, score: score, content: doc.content, metadata: doc.metadata}}",
            coll_name);
        const json qresult = toolQuery({
            {"query", aql}, {"language", "aql"},
            {"bind_vars", {{"qvec", query_vec}, {"threshold", threshold}, {"k", top_k}}}
        });
        if (qresult.value("status", "") != "success") {
            return qresult;
        }
        if (!qresult.contains("results") || !qresult["results"].is_object() ||
            !qresult["results"].contains("results") || !qresult["results"]["results"].is_array()) {
            return {{"status", "error"}, {"message", "Invalid semantic search query result"}};
        }
        const auto& results = qresult["results"]["results"];

        spdlog::info("semantic_search: query='{}' top_k={} results={}", query_text, top_k,results.size());
        return {
            {"results",                  results},
            {"total_candidates_scanned", results.size()},
            {"query_embedding_model",    embedding_model}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Tool Hybrid Search.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), std::max(), value(), std::min(), toolSemanticSearch(), json::array().
 */
json McpServer::toolHybridSearch(const json& args) {
    try {
        if (!args.contains("query") || args["query"].get<std::string>().empty()) {
            spdlog::warn("hybrid_search: missing required parameter query");
            return {{"error", "missing parameter: query"}};
        }

        const std::string query_text   = args["query"].get<std::string>();
        const int         top_k        = std::max(args.value("top_k", 10), 1);
        const std::string collection   = args.value("collection", "");
        const double      vector_w     = std::min(std::max(args.value("vector_weight", 0.5), 0.0), 1.0);
        const double      bm25_w       = std::min(std::max(args.value("bm25_weight",   0.5), 0.0), 1.0);

        // 1. Vector leg
        json vec_args = {{"query", query_text}, {"top_k", top_k * 2}};
        if (!collection.empty()) {
          vec_args["collection"] = collection;
        }
        json vec_result = toolSemanticSearch(vec_args);
        if (vec_result.contains("error") || vec_result.value("status", "") == "error") {
            return vec_result;
        }

        // 2. BM25 leg via full-text AQL
        json bm25_results = json::array();
        std::string coll_name = collection.empty() ? "documents" : collection;
        std::string bm25_aql  = fmt::format(
            "FOR doc IN {} "
            "  FILTER CONTAINS(LOWER(doc.content), LOWER(@q)) "
            "  LIMIT @k "
            "  RETURN {{id: doc._id, bm25_score: 0.5, content: doc.content, metadata: doc.metadata}}",
            coll_name);
        json bm25_qresult = toolQuery({
            {"query", bm25_aql}, {"language", "aql"},
            {"bind_vars", {{"q", query_text}, {"k", top_k}}}
        });
        if (bm25_qresult.value("status", "") != "success") {
            return bm25_qresult;
        }
        if (bm25_qresult.value("status", "") == "success" && bm25_qresult.contains("results")) {
            bm25_results = bm25_qresult["results"];
        }

        // 3. RRF merge: score(doc) = Σ weight / (rank + 60)
        std::unordered_map<std::string, double> rrf_scores;
        std::unordered_map<std::string, json>   doc_cache;

        int rank = 1;
        if (vec_result.contains("results")) {
            for (auto& r : vec_result["results"]) {
                std::string id = r.value("id", "");
                if (id.empty()) { ++rank; continue; }
                rrf_scores[id] += vector_w / (rank + 60.0);
                if (!doc_cache.count(id)) {
                  doc_cache[id] = r;
                }
                doc_cache[id]["vector_score"] = r.value("score", 0.0);
                ++rank;
            }
        }
        rank = 1;
        for (auto& r : bm25_results) {
            std::string id = r.value("id", "");
            if (id.empty()) { ++rank; continue; }
            rrf_scores[id] += bm25_w / (rank + 60.0);
            if (!doc_cache.count(id)) {
              doc_cache[id] = r;
            }
            doc_cache[id]["bm25_score"] = r.value("bm25_score", 0.5);
            ++rank;
        }

        // Sort by merged score, take top_k
        std::vector<std::pair<std::string, double>> ranked(rrf_scores.begin(), rrf_scores.end());
        std::sort(ranked.begin(), ranked.end(), [](auto& a, auto& b){ return a.second > b.second; });

        json merged = json::array();
        for (size_t i = 0; i < ranked.size() && i < top_k; ++i) {
            const auto& [id, score] = ranked[i];
            auto it = doc_cache.find(id);
            json entry  = (it != doc_cache.end()) ? it->second : json::object();
            entry["id"]           = id;
            entry["score"]        = score;
            if (!entry.contains("vector_score")) {
              entry["vector_score"] = 0.0;
            }
            if (!entry.contains("bm25_score")) {
              entry["bm25_score"]   = 0.0;
            }
            merged.push_back(entry);
        }

        spdlog::info("hybrid_search: query='{}' top_k={} merged={}", query_text, top_k,merged.size());
        return {
            {"results",       merged},
            {"top_k_returned", merged.size()}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Tool Rag Retrieve.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), std::min(), std::max(), value(), std::chrono::steady_clock::now(), toolSemanticSearch().
 */
json McpServer::toolRagRetrieve(const json& args) {
    try {
        if (!args.contains("query") || args["query"].get<std::string>().empty()) {
            spdlog::warn("rag_retrieve: missing required parameter query");
            return {{"error", "missing parameter: query"}};
        }

        const std::string query_text      = args["query"].get<std::string>();
        const int         top_k           = std::min(std::max(args.value("top_k", 5), 1), 20);
        const std::string collection      = args.value("collection", "");
        const bool        rerank          = args.value("rerank", true);
        const bool        include_sources = args.value("include_sources", true);
        const int         max_chunk_tok   = args.value("max_chunk_tokens", 512);

        auto t_start = std::chrono::steady_clock::now();

        // Step 1: semantic search
        json sem_args = {{"query", query_text}, {"top_k", top_k * 2}};
        if (!collection.empty()) {
          sem_args["collection"] = collection;
        }
        json sem_result = toolSemanticSearch(sem_args);
        if (sem_result.contains("error") || sem_result.value("status", "") == "error") {
            return sem_result;
        }

        json raw_results = sem_result.value("results", json::array());

        // Step 2: optional rerank (score-sort is already applied; just slice)
        if (rerank) {
            std::sort(raw_results.begin(), raw_results.end(), [](const json& a, const json& b) {
                return a.value("score", 0.0) > b.value("score", 0.0);
            });
        }

        // Build context_chunks
        json chunks = json::array();
        int  total_tokens = 0;
        int  rank = 1;
        for (auto& r : raw_results) {
            if (rank > top_k) {
              break;
            }
            std::string content = r.value("content", "");
            // Naive token estimate: 1 token ≈ 4 chars
            int token_est = static_cast<int>(content.size() / 4) + 1;
            if (token_est > max_chunk_tok) {
                content   = content.substr(0, static_cast<size_t>(max_chunk_tok) * 4);
                token_est = max_chunk_tok;
            }
            total_tokens += token_est;

            json chunk = {
                {"rank",    rank},
                {"content", content},
                {"score",   r.value("score", 0.0)}
            };
            if (include_sources) {
                chunk["source"] = {
                    {"id",         r.value("id", "")},
                    {"collection", collection}
                };
            }
            chunks.push_back(chunk);
            ++rank;
        }

        auto t_end = std::chrono::steady_clock::now();
        auto latency_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t_end - t_start).count();

        spdlog::info("rag_retrieve: query='{}' chunks={} tokens_est={}", query_text,chunks.size(), total_tokens);
        return {
            {"context_chunks",        chunks},
            {"total_tokens_estimate", total_tokens},
            {"retrieval_latency_ms",  static_cast<int>(latency_ms)}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Tool Vector Index List.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: value(), toolListIndexes(), json::object(), json::array(), contains(), empty(), push_back(), spdlog::info().
 */
json McpServer::toolVectorIndexList(const json& args) {
    try {
        const std::string filter_collection = args.value("collection", "");

        // Delegate to list_indexes and filter for vector index type
        json idx_result = toolListIndexes(json::object());
        if (idx_result.value("status", "") != "success") {
            return idx_result;
        }

        json vector_indexes = json::array();
        if (idx_result.value("status", "") == "success" && idx_result.contains("indexes")) {
            for (auto& idx : idx_result["indexes"]) {
                std::string idx_type = idx.value("type", "");
                if (idx_type != "vector" && idx_type != "hnsw" && idx_type != "flat" && idx_type != "ivf") {
                  continue;
                }
                if (!filter_collection.empty() && idx.value("table", "") != filter_collection) {
                  continue;
                }
                vector_indexes.push_back({
                    {"name",         idx.value("column", "")},
                    {"collection",   idx.value("table", "")},
                    {"dimension",    idx.value("additional_info", json::object()).value("dimension", 0)},
                    {"metric",       idx.value("additional_info", json::object()).value("metric", "cosine")},
                    {"vector_count", idx.value("entry_count", 0)},
                    {"status",       "ready"}
                });
            }
        }

        spdlog::info("vector_index_list: collection='{}' count={}", filter_collection,vector_indexes.size());
        return {{"indexes", vector_indexes}};
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief ============================================================================ Group 7: Schema Extension Tool Handlers (Q4 2026) ============================================================================
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), json::object(), toolGetSchema(), spdlog::info(), json::array(), what().
 */

json McpServer::toolSchemaDiff(const json& args) {
    try {
        if (!args.contains("collection") || args["collection"].get<std::string>().empty()) {
            spdlog::warn("schema_diff: missing required parameter collection");
            return {{"error", "missing parameter: collection"}};
        }

        const std::string collection = args["collection"].get<std::string>();

        if (!schema_mgr_) {
            return {
                {"diff_available",  false},
                {"collection",      collection},
                {"current_schema",  json::object()},
                {"note",            "SchemaManager not initialized"}
            };
        }

        // Version tracking not yet available — return current schema with diff_available=false
        json current_schema = toolGetSchema(json::object());

        spdlog::info("schema_diff: collection={} diff_available=false", collection);
        return {
            {"diff_available",  false},
            {"collection",      collection},
            {"current_schema",  current_schema},
            {"added",           json::array()},
            {"removed",         json::array()},
            {"changed",         json::array()},
            {"note",            "Schema version history not yet tracked; returning current schema only"}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

/**
 * @brief Tool Schema Validate.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), is_object(), json::array(), getTable(), push_back(), fmt::format().
 */
json McpServer::toolSchemaValidate(const json& args) {
    try {
        if (!args.contains("collection") || args["collection"].get<std::string>().empty()) {
            spdlog::warn("schema_validate: missing required parameter collection");
            return {{"error", "missing parameter: collection"}};
        }
        if (!args.contains("document") || !args["document"].is_object()) {
            spdlog::warn("schema_validate: missing required parameter document");
            return {{"error", "missing parameter: document"}};
        }

        const std::string collection = args["collection"].get<std::string>();
        const json&       document   = args["document"];

        json validation_errors = json::array();

        if (!schema_mgr_) {
            return {{"status", "error"}, {"error_code", "SCHEMA_UNAVAILABLE"},
                    {"message", "SchemaManager not initialized; document not validated"}};
        }
        const auto table_info = schema_mgr_->getTable(collection);
        if (!table_info) {
            return {{"status", "error"}, {"error_code", "SCHEMA_NOT_FOUND"},
                    {"message", fmt::format("Schema for collection '{}' not found", collection)}};
        }
        for (const auto& col : table_info->properties) {
            if (!col.nullable && (!document.contains(col.name) || document[col.name].is_null())) {
                validation_errors.push_back({
                    {"field", col.name},
                    {"message", fmt::format("Required field '{}' is missing or null", col.name)}
                });
            }
        }

        bool valid = validation_errors.empty();
        spdlog::info("schema_validate: collection={} valid={} errors={}", collection, valid,validation_errors.size());
        return {{"valid", valid}, {"errors", validation_errors}, {"validation_scope", "required_fields"}};
    } catch (const std::exception& e) {
        spdlog::error("schema_validate failed: {}", e.what());
        return {{"status", "error"}, {"error_code", "SCHEMA_VALIDATION_FAILED"},
                {"message", e.what()}};
    }
}

/**
 * @brief Tool Explain Query.
 * @param[in] args Input parameter.
 * @return Return value.
 * @details Calls: contains(), empty(), spdlog::warn(), value(), spdlog::info(), json::array(), fmt::format().
 */
json McpServer::toolExplainQuery(const json& args) {
    try {
        if (!args.contains("query") || args["query"].get<std::string>().empty()) {
            spdlog::warn("explain_query: missing required parameter query");
            return {{"error", "missing parameter: query"}};
        }

        const std::string query_str = args["query"].get<std::string>();
        const std::string language  = args.value("language", "aql");

        // Return a minimal explain payload when the query planner API is not exposed.
        spdlog::info("explain_query: returning minimal plan payload for language={}", language);
        return {
            {"plan", {
                {"nodes",               json::array()},
                {"estimated_total_cost", 0},
                {"optimizations_applied", json::array()}
            }},
            {"note", fmt::format("explain not yet available for this query type (language={})", language)}
        };
    } catch (const std::exception& e) {
        return {{"error", e.what()}};
    }
}

} // namespace server
} // namespace themis

#endif // THEMIS_ENABLE_MCP
