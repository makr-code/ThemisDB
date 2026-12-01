#include "llm/inference_admission.h"

#include "llm/llm_api_contract.h"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace themis::llm {
namespace {

struct DeviceReservation {
    size_t reserved_bytes = 0;
    size_t active_reservations = 0;
    size_t budget_bytes = 0;
};

struct AdmissionState {
    std::mutex mutex;
    size_t active_calls = 0;
    std::unordered_map<std::string, size_t> active_calls_by_model;
    std::unordered_map<std::string, DeviceReservation> devices;
};

AdmissionState& state() {
    static AdmissionState instance;
    return instance;
}

std::string modelIdentity(const ILLMPlugin& plugin) {
    if (const auto info = plugin.getModelInfo()) {
        if (!info->model_id.empty()) {
            return info->model_id;
        }
        if (!info->name.empty()) {
            return info->name;
        }
    }
    return "plugin:" +
        std::to_string(reinterpret_cast<std::uintptr_t>(&plugin));
}

} // namespace

InferenceAdmissionLease::InferenceAdmissionLease(
    const ILLMPlugin& plugin,
    const InferenceRequest& request,
    InferenceWorkload workload)
    : model_id_(modelIdentity(plugin)) {
    std::string device_id;
    size_t requested_vram_bytes = 0;
    size_t device_budget_bytes = 0;

    if (plugin.getCapabilities().gpu_accelerated) {
        const auto estimate = plugin.estimatePeakInferenceVram(request, workload);
        if (!estimate || estimate->device_id.empty() ||
            estimate->peak_incremental_vram_bytes == 0 ||
            estimate->device_vram_budget_bytes == 0) {
            throw InferenceAdmissionRejected(
                "GPU inference requires a valid device and peak incremental VRAM estimate");
        }
        if (estimate->peak_incremental_vram_bytes >
            estimate->device_vram_budget_bytes) {
            throw InferenceAdmissionRejected(
                "GPU inference peak VRAM estimate exceeds the configured device budget");
        }
        device_id = estimate->device_id;
        requested_vram_bytes = estimate->peak_incremental_vram_bytes;
        device_budget_bytes = estimate->device_vram_budget_bytes;
    }

    auto& admission = state();
    std::lock_guard<std::mutex> lock(admission.mutex);
    const auto model = admission.active_calls_by_model.find(model_id_);
    const size_t active_for_model =
        model == admission.active_calls_by_model.end() ? 0 : model->second;
    if (admission.active_calls >= kMaxConcurrentInferenceRequests ||
        active_for_model >= kMaxConcurrentInferenceRequestsPerModel) {
        throw InferenceAdmissionRejected();
    }

    auto device = admission.devices.end();
    if (!device_id.empty()) {
        device = admission.devices.find(device_id);
        const size_t effective_budget =
            device == admission.devices.end()
                ? device_budget_bytes
                : std::min(device->second.budget_bytes, device_budget_bytes);
        const size_t currently_reserved =
            device == admission.devices.end() ? 0 : device->second.reserved_bytes;
        if (requested_vram_bytes > effective_budget ||
            currently_reserved > effective_budget - requested_vram_bytes) {
            throw InferenceAdmissionRejected(
                "GPU inference device VRAM admission budget is exhausted");
        }
    }

    auto [model_entry, model_inserted] =
        admission.active_calls_by_model.try_emplace(model_id_, 0);
    try {
        if (!device_id.empty() && device == admission.devices.end()) {
            device = admission.devices.try_emplace(
                device_id, DeviceReservation{0, 0, device_budget_bytes}).first;
        }
    } catch (...) {
        if (model_inserted) {
            admission.active_calls_by_model.erase(model_entry);
        }
        throw;
    }

    ++admission.active_calls;
    ++model_entry->second;
    if (!device_id.empty()) {
        device->second.budget_bytes =
            std::min(device->second.budget_bytes, device_budget_bytes);
        device->second.reserved_bytes += requested_vram_bytes;
        ++device->second.active_reservations;
        device_id_ = std::move(device_id);
        reserved_vram_bytes_ = requested_vram_bytes;
    }
    admitted_ = true;
}

InferenceAdmissionLease::~InferenceAdmissionLease() noexcept {
    if (!admitted_) {
        return;
    }
    auto& admission = state();
    std::lock_guard<std::mutex> lock(admission.mutex);
    --admission.active_calls;
    const auto model = admission.active_calls_by_model.find(model_id_);
    if (model != admission.active_calls_by_model.end() &&
        --model->second == 0) {
        admission.active_calls_by_model.erase(model);
    }
    if (!device_id_.empty()) {
        const auto device = admission.devices.find(device_id_);
        if (device != admission.devices.end()) {
            device->second.reserved_bytes -= reserved_vram_bytes_;
            if (--device->second.active_reservations == 0) {
                admission.devices.erase(device);
            }
        }
    }
}

InferenceResponse ILLMPlugin::managedGenerate(const InferenceRequest& request) {
    InferenceAdmissionLease lease(*this, request, InferenceWorkload::Generation);
    return generate(request);
}

ILLMPlugin::DraftTokensResult ILLMPlugin::managedGenerateDraftTokens(
    const InferenceRequest& request, size_t k, size_t vocab_size_hint) {
    InferenceAdmissionLease lease(*this, request, InferenceWorkload::DraftGeneration);
    return generateDraftTokens(request, k, vocab_size_hint);
}

InferenceResponse ILLMPlugin::managedGenerateRAG(
    const RAGContext& rag_context,
    const InferenceRequest& request) {
    InferenceAdmissionLease lease(*this, request, InferenceWorkload::RagGeneration);
    return generateRAG(rag_context, request);
}

std::vector<float> ILLMPlugin::managedEmbed(const std::string& text) {
    InferenceRequest request;
    request.prompt = text;
    InferenceAdmissionLease lease(*this, request, InferenceWorkload::Embedding);
    return embed(text);
}

} // namespace themis::llm
