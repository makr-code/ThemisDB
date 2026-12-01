/**
 * @file sd_config.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.10
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "stable_diffusion/sd_config.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace themis {
namespace imggen {

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: contains().
 */
SDConfig SDConfig::fromJson(const json& j) {
    SDConfig cfg = {};
    if (j.contains("model_path")) {
      cfg.model_path            = j["model_path"].get<std::string>();
    }
    if (j.contains("width")) {
      cfg.width                 = j["width"].get<int>();
    }
    if (j.contains("height")) {
      cfg.height                = j["height"].get<int>();
    }
    if (j.contains("steps")) {
      cfg.steps                 = j["steps"].get<int>();
    }
    if (j.contains("cfg_scale")) {
      cfg.cfg_scale             = j["cfg_scale"].get<float>();
    }
    if (j.contains("sampler")) {
      cfg.sampler               = j["sampler"].get<std::string>();
    }
    if (j.contains("seed")) {
      cfg.seed                  = j["seed"].get<int64_t>();
    }
    if (j.contains("blocked_keywords_file")) {
      cfg.blocked_keywords_file = j["blocked_keywords_file"].get<std::string>();
    }
    if (j.contains("negative_prompt")) {
      cfg.negative_prompt       = j["negative_prompt"].get<std::string>();
    }
    if (j.contains("model_sha256")) {
      cfg.model_sha256          = j["model_sha256"].get<std::string>();
    }
    if (cfg.width < 1 || cfg.width > 8192
            || cfg.height < 1 || cfg.height > 8192) {
      throw std::invalid_argument("SDConfig: invalid image dimensions");
    }
    if (cfg.steps < 1 || cfg.steps > 1000) {
      throw std::invalid_argument("SDConfig: invalid generation steps");
    }
    if (!std::isfinite(cfg.cfg_scale) || cfg.cfg_scale <= 0.0f) {
      throw std::invalid_argument("SDConfig: invalid cfg scale");
    }
    static constexpr std::array<std::string_view, 8> kSupportedSamplers{
        "euler", "euler_a", "heun", "dpm2",
        "dpm++2s_a", "dpm++2m", "dpm++2mv2", "lcm"
    };
    if (std::find(kSupportedSamplers.begin(), kSupportedSamplers.end(),
                  std::string_view(cfg.sampler)) == kSupportedSamplers.end()) {
      throw std::invalid_argument("SDConfig: unsupported sampler");
    }
    return cfg;
}

json SDConfig::toJson() const {
    return {
        {"model_path",            model_path},
        {"width",                 width},
        {"height",                height},
        {"steps",                 steps},
        {"cfg_scale",             cfg_scale},
        {"sampler",               sampler},
        {"seed",                  seed},
        {"blocked_keywords_file", blocked_keywords_file},
        {"negative_prompt",       negative_prompt},
        {"model_sha256",          model_sha256}
    };
}

} // namespace imggen
} // namespace themis
