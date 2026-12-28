/**
 * @file agent_skills_host_runtime.cpp
 * @brief Process-owned Agent Skills runtime activation.
 */

#include "llm/agent_skills_host_runtime.h"

#include "llm/runtime_slot_manager.h"
#include "llm/skill_tool_adapter.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <exception>
#include <utility>

namespace themis::llm {
namespace {

using ::themis::errors::ErrorCode;

template <typename T>
[[nodiscard]] ::themis::Result<T> runtimeError(
    ErrorCode code, std::string message) {
    return ::themis::Err<T>(
        code, "llm.agent_skills runtime: " + std::move(message));
}

[[nodiscard]] AgentSkillsHostRuntimeDiagnostics unavailableDiagnostics(
    AgentSkillsHostRuntimeDiagnostics diagnostics,
    int error_code,
    std::string error) {
    diagnostics.state = AgentSkillsHostRuntimeState::Unavailable;
    diagnostics.last_error_code = error_code;
    diagnostics.last_error = std::move(error);
    return diagnostics;
}

} // namespace

AgentSkillsHostRuntime::AgentSkillsHostRuntime(
    ConstructionTag,
    std::shared_ptr<AgentSkillsHost> host,
    std::optional<ModePack> mode_pack,
    AgentSkillsHostRuntimeDiagnostics diagnostics)
    : host_(std::move(host)),
      mode_pack_(std::move(mode_pack)),
      issuer_(host_ && host_->registry()
                  ? std::make_unique<SkillSelectionIssuer>(host_->registry())
                  : nullptr),
      diagnostics_(std::move(diagnostics)) {
    std::lock_guard lock(mutex_);
    if (diagnostics_.catalog.ready() && mode_pack_) {
        activateBaseOrchestratorLocked();
    }
}

AgentSkillsHostRuntime::~AgentSkillsHostRuntime() {
    shutdown();
}

void AgentSkillsHostRuntime::activateBaseOrchestratorLocked() {
    if (stopped_ || !host_ || !mode_pack_) {
        return;
    }
    if (!base_orchestrator_) {
        base_orchestrator_ = std::make_unique<AIOrchestrator>(*mode_pack_);
        if (runtime_slot_manager_ && !runtime_slot_id_.empty()) {
            base_orchestrator_->setRuntimeSlotManager(
                runtime_slot_manager_, runtime_slot_id_);
        }
    }
    diagnostics_.state = AgentSkillsHostRuntimeState::Ready;
    diagnostics_.last_error_code = 0;
    diagnostics_.last_error.clear();
}

::themis::Result<std::size_t> AgentSkillsHostRuntime::refresh() {
    std::lock_guard lock(mutex_);
    if (stopped_ || !host_) {
        return runtimeError<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT, "host is stopped");
    }
    const auto refreshed = host_->refresh();
    diagnostics_.catalog = host_->diagnostics();
    if (!refreshed) {
        diagnostics_.state = AgentSkillsHostRuntimeState::Unavailable;
        diagnostics_.last_error_code =
            static_cast<int>(refreshed.error().code());
        diagnostics_.last_error = refreshed.error().message();
        return ::tl::unexpected(refreshed.error());
    }
    try {
        activateBaseOrchestratorLocked();
    } catch (const std::exception& error) {
        diagnostics_ = unavailableDiagnostics(
            std::move(diagnostics_),
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
            error.what());
        return runtimeError<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT, error.what());
    }
    if (!base_orchestrator_) {
        constexpr auto error =
            "validated mode spec is not available";
        diagnostics_ = unavailableDiagnostics(
            std::move(diagnostics_),
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
            error);
        return runtimeError<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            error);
    }
    return *refreshed;
}

::themis::Result<SkillSelectionHandle>
AgentSkillsHostRuntime::activateSelection(SkillSelectionRequest request) {
    std::lock_guard lock(mutex_);
    if (stopped_ || diagnostics_.state != AgentSkillsHostRuntimeState::Ready ||
        !host_ || !issuer_ || !mode_pack_ || !runtime_slot_manager_ ||
        runtime_slot_id_.empty()) {
        return runtimeError<SkillSelectionHandle>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "runtime is unavailable or stopped");
    }

    auto selection = issuer_->issue(std::move(request));
    if (!selection) {
        return ::tl::unexpected(selection.error());
    }

    try {
        auto orchestrator = std::make_unique<AIOrchestrator>(*mode_pack_);
        orchestrator->setRuntimeSlotManager(
            runtime_slot_manager_, runtime_slot_id_);
        registerSelectedSkillTools(
            orchestrator->toolRegistry(), host_->registry(),
            *issuer_, *selection);
        selected_orchestrator_ = std::move(orchestrator);
        selection_ = std::move(*selection);
        return selection_->handle();
    } catch (const std::exception& error) {
        return runtimeError<SkillSelectionHandle>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            std::string("could not register selection tools: ") + error.what());
    }
}

::themis::Result<std::unique_ptr<AIOrchestrator>>
AgentSkillsHostRuntime::createSelectionOrchestrator(
    SkillSelectionRequest request) {
    std::lock_guard lock(mutex_);
    if (stopped_ || diagnostics_.state != AgentSkillsHostRuntimeState::Ready ||
        !host_ || !issuer_ || !mode_pack_ || !runtime_slot_manager_ ||
        runtime_slot_id_.empty()) {
        return runtimeError<std::unique_ptr<AIOrchestrator>>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "runtime is unavailable or stopped");
    }

    const ModeSpec* agentic_mode = nullptr;
    for (const auto& mode : mode_pack_->modes) {
        if (mode.mode_id != ModeId::Agentic) {
            continue;
        }
        if (agentic_mode != nullptr) {
            return runtimeError<std::unique_ptr<AIOrchestrator>>(
                ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
                "mode spec must define exactly one Agentic mode");
        }
        agentic_mode = &mode;
    }
    if (agentic_mode == nullptr) {
        return runtimeError<std::unique_ptr<AIOrchestrator>>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "mode spec does not define an Agentic mode");
    }

    request.resolved_mode = agentic_mode->id;
    auto selection = issuer_->issue(std::move(request));
    if (!selection) {
        return ::tl::unexpected(selection.error());
    }

    try {
        ModePack selection_pack = *mode_pack_;
        auto selected_mode = std::find_if(
            selection_pack.modes.begin(), selection_pack.modes.end(),
            [&](const ModeSpec& mode) { return mode.id == agentic_mode->id; });
        if (selected_mode == selection_pack.modes.end()) {
            return runtimeError<std::unique_ptr<AIOrchestrator>>(
                ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
                "resolved Agentic mode is unavailable");
        }
        selected_mode->retrieval.enabled = false;
        selected_mode->tools_allowed = {
            "list_skills", "load_skill", "read_skill_resource"};
        selected_mode->tools_denied.clear();
        selected_mode->budgets.max_tokens =
            std::min(selected_mode->budgets.max_tokens, 512);

        auto orchestrator =
            std::make_unique<AIOrchestrator>(selection_pack);
        orchestrator->setRuntimeSlotManager(
            runtime_slot_manager_, runtime_slot_id_);
        registerSelectedSkillTools(
            orchestrator->toolRegistry(), host_->registry(),
            *issuer_, std::move(*selection));
        return orchestrator;
    } catch (const std::exception& error) {
        return runtimeError<std::unique_ptr<AIOrchestrator>>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            std::string("could not create selection orchestrator: ") +
                error.what());
    }
}

AIOrchestrator* AgentSkillsHostRuntime::orchestrator() const {
    std::lock_guard lock(mutex_);
    return base_orchestrator_.get();
}

AIOrchestrator* AgentSkillsHostRuntime::selectedOrchestrator() const {
    std::lock_guard lock(mutex_);
    return selected_orchestrator_.get();
}

SkillSelectionIssuer&
AgentSkillsHostRuntime::selectionIssuer() noexcept {
    return *issuer_;
}

void AgentSkillsHostRuntime::setRuntimeSlotManager(
    std::shared_ptr<RuntimeSlotManager> runtime,
    std::string runtime_slot_id) {
    std::lock_guard lock(mutex_);
    if (!runtime || runtime_slot_id.empty()) {
        runtime_slot_manager_.reset();
        runtime_slot_id_.clear();
        return;
    }
    const auto status = runtime->getStatus(runtime_slot_id);
    if (!status || status->lifecycle != RuntimeSlotLifecycle::Ready) {
        runtime_slot_manager_.reset();
        runtime_slot_id_.clear();
        return;
    }
    runtime_slot_manager_ = std::move(runtime);
    runtime_slot_id_ = std::move(runtime_slot_id);
    if (base_orchestrator_) {
        base_orchestrator_->setRuntimeSlotManager(
            runtime_slot_manager_, runtime_slot_id_);
    }
}

std::shared_ptr<RuntimeSlotManager>
AgentSkillsHostRuntime::runtimeSlotManager() const noexcept {
    std::lock_guard lock(mutex_);
    return runtime_slot_manager_;
}

std::shared_ptr<AgentSkillsHost>
AgentSkillsHostRuntime::catalogHost() const noexcept {
    return host_;
}

AgentSkillsHostRuntimeDiagnostics
AgentSkillsHostRuntime::diagnostics() const {
    std::lock_guard lock(mutex_);
    auto result = diagnostics_;
    if (host_) {
        result.catalog = host_->diagnostics();
    }
    return result;
}

void AgentSkillsHostRuntime::shutdown() noexcept {
    std::lock_guard lock(mutex_);
    if (stopped_) {
        return;
    }
    stopped_ = true;
    selected_orchestrator_.reset();
    selection_.reset();
    base_orchestrator_.reset();
    if (host_) {
        host_->shutdown();
    }
    diagnostics_.state = AgentSkillsHostRuntimeState::Stopped;
}

AgentSkillsHostRuntimeBootstrapResult bootstrapAgentSkillsHostRuntime(
    const nlohmann::json& server_config,
    const AgentSkillsPlatformRoots& platform_roots,
    const std::optional<std::string>& mode_spec_cli_override) {
    auto catalog = bootstrapAgentSkillsHost(server_config, platform_roots);

    AgentSkillsHostRuntimeBootstrapResult result;
    result.diagnostics.catalog = catalog.diagnostics;
    if (!catalog.diagnostics.enabled) {
        return result;
    }
    if (!catalog.startupAllowed()) {
        result.diagnostics = unavailableDiagnostics(
            std::move(result.diagnostics),
            catalog.diagnostics.last_error_code,
            catalog.diagnostics.last_error);
        return result;
    }
    if (!catalog.host) {
        result.diagnostics = unavailableDiagnostics(
            std::move(result.diagnostics),
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
            "enabled Agent Skills configuration produced no catalog host");
        return result;
    }
    if (!catalog.diagnostics.ready()) {
        result.diagnostics = unavailableDiagnostics(
            std::move(result.diagnostics),
            catalog.diagnostics.last_error_code,
            catalog.diagnostics.last_error);
    }

    auto mode = loadModeSpecForServer(
        server_config, mode_spec_cli_override);
    if (mode.loaded()) {
        const auto agentic_count = std::count_if(
            mode.pack.modes.begin(), mode.pack.modes.end(),
            [](const ModeSpec& candidate) {
                return candidate.mode_id == ModeId::Agentic;
            });
        if (agentic_count != 1) {
            mode.status = ModeSpecBootstrapResult::Status::Failed;
            mode.error = "Agent Skills requires exactly one Agentic mode; found " +
                std::to_string(agentic_count);
            mode.validation.ok = false;
            mode.validation.errors.push_back(mode.error);
        }
    }
    result.diagnostics.mode_spec_status = mode.status;
    result.diagnostics.mode_spec_source = mode.source;
    result.diagnostics.mode_spec_path = mode.path;
    result.diagnostics.mode_spec_error = mode.error;

    std::optional<ModePack> mode_pack;
    if (mode.loaded()) {
        mode_pack = std::move(mode.pack);
    } else {
        const std::string error = mode.failed()
            ? mode.error
            : "enabled Agent Skills requires a validated llm.orchestrator mode spec";
        if (catalog.diagnostics.failure_policy ==
            AgentSkillsStartupFailurePolicy::Required) {
            catalog.host->shutdown();
            result.diagnostics = unavailableDiagnostics(
                std::move(result.diagnostics),
                static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
                error);
            return result;
        }
        result.diagnostics = unavailableDiagnostics(
            std::move(result.diagnostics),
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
            error);
    }

    try {
        result.runtime = std::make_shared<AgentSkillsHostRuntime>(
            AgentSkillsHostRuntime::ConstructionTag{},
            catalog.host,
            std::move(mode_pack),
            result.diagnostics);
        result.diagnostics = result.runtime->diagnostics();
    } catch (const std::exception& error) {
        catalog.host->shutdown();
        result.runtime.reset();
        result.diagnostics = unavailableDiagnostics(
            std::move(result.diagnostics),
            static_cast<int>(ErrorCode::ERR_UTIL_INVALID_ARGUMENT),
            error.what());
    }
    return result;
}

} // namespace themis::llm
