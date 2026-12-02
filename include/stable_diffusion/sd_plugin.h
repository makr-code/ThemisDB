/**
 * @file sd_plugin.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.10
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "plugins/image_generation_interface.h"
#include "stable_diffusion/sd_config.h"
#include "stable_diffusion/sd_generator.h"
#include "stable_diffusion/sd_prompt_sanitizer.h"
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>

namespace themis {
namespace imggen {

/**
 * @brief Top-level image-generation plugin implementing IImageGenerationBackend.
 *
 * Wires together:
 *  - ISDGenerator       (model inference – injected or SDStubGenerator)
 *  - SDPromptSanitizer  (content policy)
 *
 * Successful generated images receive provenance fields:
 *  - generation_timestamp (Unix epoch ms)
 *  - prompt_hash          (FNV-1a 64-bit hex of the sanitised prompt)
 *  - plugin_version       "2.3.0"
 * Backend identity and degraded status are exposed by getBackendMode(),
 * isDegraded(), and getStatistics(). Early failures do not fabricate
 * completion-only fields such as timestamps or PNG data.
 *
 * Thread safety: generate(), generateBatch(), and generateImg2Img() are
 * serialised by an internal mutex.  Statistics counters are updated atomically
 * under the same lock.
 */
class SDPlugin : public IImageGenerationBackend {
public:
    /**
     * @brief Construct the build-selected strategy.
     * Native builds select SDCppGenerator; default builds select the explicitly
     * degraded SDStubGenerator.
     */
    SDPlugin();

    /**
     * @brief Construct the plugin with an injected generator and baseline sanitizer.
     *
     * The provided sanitizer remains the fallback policy across repeated
     * initialize() calls unless a non-empty `blocked_keywords_file` is supplied
     * in the runtime config.
     */
    SDPlugin(std::unique_ptr<ISDGenerator> generator, SDPromptSanitizer sanitizer);

    ~SDPlugin() override = default;

    // ── IImageGenerationBackend ────────────────────────────────────────────
    /**
     * @brief Initialize the plugin for stub or real-backend generation.
     *
     * @param model_path Backend model path. Empty paths are valid only for an
     *        explicitly initialized stub/test strategy; non-empty paths require
     *        model-loading capability.
     * @param config Runtime configuration. When `blocked_keywords_file` is
     *        present and non-empty, it overrides the constructor-provided
     *        sanitizer for this initialization cycle; otherwise the baseline
     *        sanitizer is restored.
     * @return true when the active generator initializes successfully;
     *         false on malformed config, policy loading failure, unavailable
     *         model/digest capability, integrity failure, or generator init failure.
     */
    bool initialize(const std::string& model_path,
                    const nlohmann::json& config) override;

    bool isInitialized() const override { return initialized_; }

    GeneratedImage generate(const std::string& prompt,
                            const SDGenerationConfig& cfg) override;

    /**
     * @brief Generate multiple images from a list of prompts (batch mode).
     *
     * Each prompt is screened independently by SDPromptSanitizer.
     * Results are returned in the same order as the input prompts.
     */
    std::vector<GeneratedImage> generateBatch(
            const std::vector<std::string>& prompts,
            const SDGenerationConfig& cfg) override;

    /**
     * @brief Modify an existing image guided by a text prompt (img2img).
     *
     * Native and test generators may opt into this operation. Stub pass-through
     * is explicitly degraded; unsupported generators return success=false.
     * Img2img masks are rejected until a backend capability is implemented.
     *
     * Both the positive prompt and the negative_prompt in cfg are screened
     * by SDPromptSanitizer before reaching the generator.
     */
    GeneratedImage generateImg2Img(const std::string& prompt,
                                   const Img2ImgConfig& cfg) override;

    bool isPromptAllowed(const std::string& prompt) const override;

    std::string getModelId() const override;
    std::string getPluginVersion() const override { return "2.3.0"; }
    [[nodiscard]] std::string getBackendMode() const;
    [[nodiscard]] bool isDegraded() const;
    nlohmann::json getStatistics() const override;

private:
    mutable std::mutex            generate_mutex_;
    std::unique_ptr<ISDGenerator> generator_;
    SDPromptSanitizer             base_sanitizer_;
    SDPromptSanitizer             sanitizer_;
    bool     initialized_ = false;
    uint64_t generation_count_ = 0;
    uint64_t blocked_count_    = 0;
    uint64_t error_count_      = 0;
    std::string model_path_;

    // Internal helper: run generate without locking (caller holds generate_mutex_)
    GeneratedImage generateLocked(const std::string& prompt,
                                   const SDGenerationConfig& cfg);
    GeneratedImage generateImg2ImgLocked(const std::string& prompt,
                                         const Img2ImgConfig& cfg);
    static bool validateGenerationDimensions(int width, int height, std::string& error_out);
    static bool validateGenerationRequest(const SDGenerationConfig& cfg, std::string& error_out);
    static bool validateRgbBufferShape(const std::vector<uint8_t>& rgb,
                                       int width,
                                       int height,
                                       std::string& error_out);
    void populateBackendMetadata(GeneratedImage& img) const;
    [[nodiscard]] bool supportsModelLoading() const;
    [[nodiscard]] bool supportsImg2Img() const;
    [[nodiscard]] bool supportsControlNet() const;
    [[nodiscard]] bool supportsLoRA() const;
    static std::string normalizeLowerHex(const std::string& hex);

    static std::string sha256Hex(const std::string& input);
    static std::optional<std::string> computePerceptualHash(const std::vector<uint8_t>& rgb,
                                                            int width, int height) noexcept;
    static std::vector<uint8_t> encodeMinimalPng(const std::vector<uint8_t>& rgb,
                                                  int width, int height);
};

} // namespace imggen
} // namespace themis

// Export symbols for dynamic loading
THEMIS_IMGGEN_PLUGIN();
