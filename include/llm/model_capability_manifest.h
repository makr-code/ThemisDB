#pragma once

/**
 * @file model_capability_manifest.h
 * @brief Versioned, fail-closed model and plugin capability contracts.
 */

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace themis::llm {

/// Error category emitted by strict model-contract parsing and registration.
enum class ModelContractErrorCode {
    MalformedSchema,
    UnsupportedSchemaVersion,
    DigestMismatch,
    DuplicateModelId,
    ConflictingManifest,
    StaleManifest,
    UnsupportedCapability
};

/// Exception used for invalid or conflicting model contracts.
class ModelContractError : public std::runtime_error {
public:
    /**
     * @brief Construct a categorized contract failure.
     * @param code Stable machine-readable error category.
     * @param message Human-readable invariant that failed.
     */
    ModelContractError(ModelContractErrorCode code, std::string message);

    /// @return Stable error category without exposing parser text as policy.
    [[nodiscard]] ModelContractErrorCode code() const noexcept;

private:
    ModelContractErrorCode code_;
};

enum class ModelArchitecture { Dense, MoE };
enum class ModelAttention { Full, Flash, Sparse, Linear };
enum class ModelCapabilityStatus { BackendNative, Unsupported };
enum class ModelDraftStrategy { None, DraftModel, PromptLookup, NativeMultiToken };
enum class ModelLocality { Local, Cluster, Provider };
struct ModelCapabilityManifest;

/**
 * @brief Runtime disposition of a manifest attention declaration.
 *
 * Sparse and linear declarations remain provenance for the model contract,
 * but are explicitly UNSUPPORTED until the pinned backend exposes a
 * post-create-verifiable control. Full and Flash require context validation.
 */
[[nodiscard]] ModelCapabilityStatus attentionCapabilityStatus(
    ModelAttention attention) noexcept;

/// Layer looping is unsupported until a backend supplies declaration and
/// post-context verification APIs. A manifest declaration alone is not enough.
[[nodiscard]] ModelCapabilityStatus layerLoopCapabilityStatus(
    const ModelCapabilityManifest& manifest) noexcept;

/// Resource envelope declared by an immutable model artifact manifest.
struct ModelMemoryEnvelope {
    std::uint64_t minimum_ram_bytes = 0;
    std::uint64_t minimum_vram_bytes = 0;
    std::uint64_t measured_ram_bytes = 0;
    std::uint64_t measured_vram_bytes = 0;
    std::uint64_t model_file_bytes = 0;
    std::uint64_t page_io_bytes = 0;
};

/**
 * @brief Immutable v1 capability and artifact manifest for one logical model.
 *
 * Catalog and leaderboard fields are provenance only and never participate in
 * policy admission. A manifest is valid only after strict parsing and digest,
 * schema, context, parameter, memory and capability consistency checks.
 */
struct ModelCapabilityManifest {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    std::string model_id;
    std::string artifact_sha256;
    std::string model_family;
    std::string tokenizer_family;
    std::string tokenizer_sha256;
    ModelArchitecture architecture = ModelArchitecture::Dense;
    std::uint64_t total_parameter_count = 0;
    std::uint64_t active_parameter_count = 0;
    std::uint32_t expert_count = 0;
    std::uint32_t experts_active_per_token = 0;
    std::string gguf_format;
    std::vector<std::string> supported_quantizations;
    std::vector<std::string> supported_backends;
    std::uint32_t minimum_context_tokens = 0;
    std::uint32_t maximum_context_tokens = 0;
    std::vector<ModelAttention> supported_attention;
    std::vector<ModelDraftStrategy> supported_draft_strategies;
    bool layer_looping_declared = false;
    std::uint32_t maximum_loop_count = 0;
    bool supports_lora = false;
    bool supports_multimodal = false;
    bool supports_embeddings = false;
    bool supports_structured_output = false;
    bool supports_grammar = false;
    ModelLocality locality = ModelLocality::Local;
    bool supports_egress = false;
    std::string license_id;
    bool license_approved = false;
    std::vector<std::string> allowed_editions;
    ModelMemoryEnvelope memory;
    std::string quality_tier;
    std::map<std::string, double> measured_quality;
    std::optional<std::uint64_t> measured_ttft_ms;
    std::optional<std::uint64_t> measured_tpot_us;
    std::optional<std::uint64_t> measured_end_to_end_ms;
    std::optional<std::uint64_t> valid_until_unix_ms;
    nlohmann::json catalog_provenance = nlohmann::json::object();
    nlohmann::json leaderboard_provenance = nlohmann::json::object();

    /**
     * @brief Strictly parse a v1 manifest JSON object.
     * @param value JSON object using the documented v1 schema.
     * @return Validated manifest value.
     * @throws ModelContractError for missing, mistyped, unknown, conflicting or stale fields.
     */
    [[nodiscard]] static ModelCapabilityManifest fromJson(
        const nlohmann::json& value,
        std::uint64_t now_unix_ms = 0);

    /// @return Canonical, sorted-key JSON suitable for deterministic decision hashing.
    [[nodiscard]] nlohmann::json toJson() const;

    /// @throws ModelContractError when this value violates the v1 invariants.
    void validate(std::uint64_t now_unix_ms = 0) const;
};

/**
 * @brief Versioned capability extension for LLM plugins.
 *
 * Existing ILLMPlugin vtables remain unchanged. A plugin opting into model
 * selection implements this additional interface and is rebuilt from source;
 * this is deliberately a source-safe extension boundary, not a promise of
 * binary compatibility for the extension itself.
 */
class ILLMPluginCapabilityExtensionV1 {
public:
    static constexpr std::uint32_t kExtensionVersion = 1;
    virtual ~ILLMPluginCapabilityExtensionV1() = default;

    /// @return Version of the extension implemented by this plugin.
    [[nodiscard]] virtual std::uint32_t capabilityExtensionVersion() const noexcept {
        return kExtensionVersion;
    }

    /// @return Exact v1 manifest JSON for the currently registered model.
    /// @note Implementations must not synthesize values from a model name or rank.
    [[nodiscard]] virtual nlohmann::json modelCapabilityManifestJsonV1() const = 0;
};

/**
 * @brief Parse the optional v1 extension from an existing plugin.
 * @return Parsed manifest, or nullopt if the plugin does not implement v1.
 * @throws ModelContractError if the extension declares the wrong version or malformed data.
 */
[[nodiscard]] std::optional<ModelCapabilityManifest> parsePluginCapabilityManifestV1(
    const class ILLMPlugin& plugin,
    std::uint64_t now_unix_ms = 0);

} // namespace themis::llm
