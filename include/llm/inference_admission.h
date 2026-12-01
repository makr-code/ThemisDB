#pragma once

#include "llm/llm_plugin_interface.h"

#include <string>

namespace themis::llm {

/**
 * @brief RAII reservation shared by all managed in-process LLM dispatch paths.
 * @param plugin Backend whose logical model and hardware capabilities define the reservation.
 * @param request Effective operation request forwarded to the backend estimator.
 * @param workload Operation category used to obtain its incremental-memory bound.
 * @throws InferenceAdmissionRejected when shared count or device-memory capacity is unavailable.
 * @note Acquires process-wide and per-model call capacity and, for GPU backends,
 *       a per-device incremental-VRAM reservation. Construction rejects rather
 *       than queues; destruction releases every acquired reservation.
 */
class InferenceAdmissionLease {
public:
    InferenceAdmissionLease(const ILLMPlugin& plugin,
                            const InferenceRequest& request,
                            InferenceWorkload workload);
    ~InferenceAdmissionLease() noexcept;

    InferenceAdmissionLease(const InferenceAdmissionLease&) = delete;
    InferenceAdmissionLease& operator=(const InferenceAdmissionLease&) = delete;

private:
    std::string model_id_;
    std::string device_id_;
    size_t reserved_vram_bytes_ = 0;
    bool admitted_ = false;
};

} // namespace themis::llm
