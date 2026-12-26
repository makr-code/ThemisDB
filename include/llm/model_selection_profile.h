#pragma once

/**
 * @file model_selection_profile.h
 * @brief Pinned model-selection requirements consumed by the selection policy.
 */

#include "llm/model_capability_manifest.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace themis::llm {

enum class ModelTask { General, DocumentRag, Code, Reasoning, Multilingual, Embedding };
enum class SelectionLocality { LocalOnly, ClusterOnly, ProviderOnly, Any };

/// Versioned, strict selection constraints. Fallback profile IDs are references
/// and are never activated implicitly by the policy.
struct ModelSelectionProfile {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    std::string profile_id;
    ModelTask task = ModelTask::General;
    std::string required_quality_tier;
    std::map<std::string, double> quality_thresholds;
    SelectionLocality locality = SelectionLocality::LocalOnly;
    bool allow_egress = false;
    std::string edition;
    std::uint64_t maximum_ttft_ms = 0;
    std::uint64_t maximum_tpot_us = 0;
    std::uint64_t maximum_end_to_end_ms = 0;
    std::uint64_t maximum_ram_bytes = 0;
    std::uint64_t maximum_vram_bytes = 0;
    std::uint64_t maximum_disk_io_bytes = 0;
    std::uint32_t context_tokens = 0;
    std::uint32_t output_tokens = 0;
    std::vector<std::string> candidate_model_ids;
    std::vector<std::string> required_quantizations;
    std::string required_tokenizer_family;
    std::string required_tokenizer_sha256;
    std::vector<ModelAttention> required_attention;
    std::optional<ModelDraftStrategy> required_draft_strategy;
    bool require_structured_output = false;
    bool require_grammar = false;
    bool require_lora = false;
    bool require_multimodal = false;
    bool require_embeddings = false;
    std::string fallback_profile_id;

    /**
     * @brief Strictly parse a v1 profile.
     * @throws ModelContractError for missing or invalid constraints and enum values.
     */
    [[nodiscard]] static ModelSelectionProfile fromJson(const nlohmann::json& value);

    /// @return Canonical sorted-key JSON used in decision digest computation.
    [[nodiscard]] nlohmann::json toJson() const;

    /// @throws ModelContractError if the profile is not internally consistent.
    void validate() const;
};

} // namespace themis::llm
