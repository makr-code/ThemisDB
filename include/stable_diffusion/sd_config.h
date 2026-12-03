/**
 * @file sd_config.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.10
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <nlohmann/json.hpp>

namespace themis {
namespace imggen {

using json = nlohmann::json;

/**
 * @brief Runtime configuration for the Stable Diffusion image generation plugin.
 */
struct SDConfig {
    std::string model_path = {};
    int         width = 512;
    int         height = 512;
    int         steps = 20;
    float       cfg_scale = 7.0f;
    std::string sampler = "euler_a";
    int64_t     seed = -1;           // -1 = random
    std::string blocked_keywords_file;  // path to YAML with blocked prompt keywords
    std::string negative_prompt;
    std::string model_sha256;           // optional expected SHA-256 for model_path

    /**
     * @brief Parse initialization configuration without silently repairing invalid values.
     * @param j JSON object containing zero or more SDConfig fields.
     * @return Validated runtime configuration.
     * @throws nlohmann::json::exception for wrong field types.
     * @throws std::invalid_argument for invalid dimensions, steps, CFG scale, or sampler.
     */
    [[nodiscard]] static SDConfig fromJson(const json& j);

    /**
     * @brief Serialize the configured values for transport or diagnostics.
     * @return JSON object containing all SDConfig fields.
     */
    [[nodiscard]] json toJson() const;
};

} // namespace imggen
} // namespace themis
