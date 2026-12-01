/**
 * @file sd_plugin.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.10
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "stable_diffusion/sd_plugin.h"
#if defined(THEMIS_SD_ENABLE_SHA256)
#include "utils/checksum_utils.h"
#endif
#include <stdexcept>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string_view>

namespace themis {
namespace imggen {

// ── constructors ──────────────────────────────────────────────────────────────

SDPlugin::SDPlugin()
#ifdef THEMIS_ENABLE_STABLE_DIFFUSION
    : generator_(std::make_unique<SDCppGenerator>())
#else
    : generator_(std::make_unique<SDStubGenerator>())
#endif
    , base_sanitizer_()
    , sanitizer_(base_sanitizer_) {}

SDPlugin::SDPlugin(std::unique_ptr<ISDGenerator> generator, SDPromptSanitizer sanitizer)
    : generator_(std::move(generator))
    , base_sanitizer_(std::move(sanitizer))
    , sanitizer_(base_sanitizer_) {}

/**
 * @brief ── initialize ────────────────────────────────────────────────────────────────
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: SDConfig::fromJson(), empty(), SDPromptSanitizer::fromFile(), defined(), normalizeLowerHex(), themis::utils::calculateSHA256(), else().
 */

bool SDPlugin::initialize(const std::string& model_path, const nlohmann::json& config) {
    initialized_ = false;
    model_path_.clear();
    SDConfig cfg;
    try {
        cfg = SDConfig::fromJson(config);
    } catch (const std::exception&) {
        return false;
    }
    cfg.model_path = model_path;
    sanitizer_ = base_sanitizer_;

    // Load content-policy keywords if configured
    if (!cfg.blocked_keywords_file.empty()) {
        try {
            sanitizer_ = SDPromptSanitizer::fromFile(cfg.blocked_keywords_file);
        } catch (...) {
            return false;
        }
    }

    if (!model_path.empty() && !supportsModelLoading()) {
        return false;
    }

    if (!cfg.model_sha256.empty() && cfg.model_path.empty()) {
        return false;
    }
    if (!cfg.model_sha256.empty()) {
#if defined(THEMIS_SD_ENABLE_SHA256)
        const std::string expected = normalizeLowerHex(cfg.model_sha256);
        if (expected.size() != 64
                || !std::all_of(expected.begin(), expected.end(), [](unsigned char c) {
                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                })) {
            return false;
        }
        const std::string actual = themis::utils::calculateSHA256(cfg.model_path);
        if (actual.empty()) {
            return false;
        }
        if (actual != expected) {
            return false;
        }
#else
        return false;
#endif
    }

    model_path_ = model_path;
    if (!generator_) {
        return false;
    }
    initialized_ = generator_->initialize(cfg);
    return initialized_;
}

// ── isPromptAllowed ───────────────────────────────────────────────────────────

bool SDPlugin::isPromptAllowed(const std::string& prompt) const {
    return sanitizer_.isAllowed(prompt);
}

/**
 * @brief Validate Generation Dimensions.
 * @param[in] width Input parameter.
 * @param[in] height Input parameter.
 * @param[in,out] error_out Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: max(), clear().
 */
bool SDPlugin::validateGenerationDimensions(int width, int height, std::string& error_out) {
    constexpr int kMaxDimension = 8192;
    if (width <= 0 || height <= 0) {
        error_out = "invalid image dimensions";
        return false;
    }
    if (width > kMaxDimension || height > kMaxDimension) {
        error_out = "image dimensions exceed limit";
        return false;
    }
    const auto total_pixels = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (total_pixels > static_cast<uint64_t>(std::numeric_limits<size_t>::max() / 3)) {
        error_out = "image dimensions overflow";
        return false;
    }
    error_out.clear();
    return true;
}

bool SDPlugin::validateGenerationRequest(const SDGenerationConfig& cfg,
                                        std::string& error_out) {
    constexpr int kMaxSteps = 1000;
    if (cfg.steps <= 0 || cfg.steps > kMaxSteps) {
        error_out = "invalid generation steps";
        return false;
    }
    if (!std::isfinite(cfg.cfg_scale) || cfg.cfg_scale <= 0.0f) {
        error_out = "invalid cfg scale";
        return false;
    }
    static constexpr std::array<std::string_view, 8> kSupportedSamplers{
        "euler", "euler_a", "heun", "dpm2",
        "dpm++2s_a", "dpm++2m", "dpm++2mv2", "lcm"
    };
    if (std::find(kSupportedSamplers.begin(), kSupportedSamplers.end(),
                  std::string_view(cfg.sampler)) == kSupportedSamplers.end()) {
        error_out = "unsupported sampler";
        return false;
    }
    error_out.clear();
    return true;
}

/**
 * @brief Validate Rgb Buffer Shape.
 * @param[in] rgb Input parameter.
 * @param[in] width Input parameter.
 * @param[in] height Input parameter.
 * @param[in,out] error_out Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateGenerationDimensions(), size(), clear().
 */
bool SDPlugin::validateRgbBufferShape(const std::vector<uint8_t>& rgb,
                                      int width,
                                      int height,
                                      std::string& error_out) {
    if (!validateGenerationDimensions(width, height, error_out)) {
        return false;
    }
    const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
    if (rgb.size() != expected) {
        error_out = "generator returned invalid RGB buffer size";
        return false;
    }

    error_out.clear();
    return true;
}

void SDPlugin::populateBackendMetadata(GeneratedImage& img) const {
    img.model_id = getModelId();
    img.plugin_version = getPluginVersion();
}

bool SDPlugin::supportsModelLoading() const {
    const auto* capabilities =
        dynamic_cast<const ISDGeneratorCapabilities*>(generator_.get());
    return capabilities ? capabilities->supportsModelLoading() : true;
}

bool SDPlugin::supportsImg2Img() const {
    const auto* capabilities =
        dynamic_cast<const ISDGeneratorCapabilities*>(generator_.get());
    return capabilities ? capabilities->supportsImg2Img() : true;
}

bool SDPlugin::supportsControlNet() const {
    const auto* capabilities =
        dynamic_cast<const ISDGeneratorCapabilities*>(generator_.get());
    return capabilities ? capabilities->supportsControlNet() : true;
}

bool SDPlugin::supportsLoRA() const {
    const auto* capabilities =
        dynamic_cast<const ISDGeneratorCapabilities*>(generator_.get());
    return capabilities ? capabilities->supportsLoRA() : true;
}

/**
 * @brief Normalize Lower Hex.
 * @param[in] hex Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), std::isspace(), push_back(), std::tolower().
 */
std::string SDPlugin::normalizeLowerHex(const std::string& hex) {
    std::string out = {};
    out.reserve(hex.size());
    for (unsigned char c : hex) {
        if (!std::isspace(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

/**
 * @brief ── sha256Hex (FNV-based hex fingerprint; name kept for API compatibility) ─────
 * @param[in] input Input parameter.
 * @return Return value.
 * @details Calls: std::setfill(), std::setw(), str().
 */

std::string SDPlugin::sha256Hex(const std::string& input) {
    // FNV-1a 64-bit – not cryptographic but sufficient as a stable prompt fingerprint
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned char c : input) {
        hash ^= static_cast<uint64_t>(c);
        hash *= UINT64_C(1099511628211);
    }
    std::ostringstream oss = {};
    oss << std::hex << std::setfill('0') << std::setw(16) << hash;
    return oss.str();
}

std::optional<std::string> SDPlugin::computePerceptualHash(const std::vector<uint8_t>& rgb,
                                                           int width,
                                                           int height) noexcept {
    if (width <= 0 || height <= 0) {
        return std::nullopt;
    }
    if (width < 8 || height < 8) {
        return std::nullopt;
    }
    const size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
    if (rgb.size() < expected) {
        return std::nullopt;
    }

    std::array<uint8_t, 64> luma{};
    uint64_t sum = 0;
    for (int by = 0; by < 8; ++by) {
        const int sy = (by * height) / 8;
        for (int bx = 0; bx < 8; ++bx) {
            const int sx = (bx * width) / 8;
            const size_t idx = (static_cast<size_t>(sy) * static_cast<size_t>(width)
                              + static_cast<size_t>(sx)) * 3;
            if (idx + 2 >= rgb.size()) {
                return std::nullopt;
            }
            const uint16_t y = static_cast<uint16_t>((static_cast<uint16_t>(rgb[idx]) * 30
                               + static_cast<uint16_t>(rgb[idx + 1]) * 59
                               + static_cast<uint16_t>(rgb[idx + 2]) * 11) / 100);
            const size_t pos = static_cast<size_t>(by) * 8 + static_cast<size_t>(bx);
            luma[pos] = static_cast<uint8_t>(y);
            sum += y;
        }
    }

    const uint8_t avg = static_cast<uint8_t>(sum / 64);
    uint64_t bits = 0;
    for (size_t i = 0; i < luma.size(); ++i) {
        if (luma[i] >= avg) {
            bits |= (1 << i);
        }
    }

    std::ostringstream oss = {};
    oss << std::hex << std::setfill('0') << std::setw(16) << bits;
    return oss.str();
}

/**
 * @brief ── encodeMinimalPng ──────────────────────────────────────────────────────────
 * @param[in] rgb Input parameter.
 * @param[in] width Input parameter.
 * @param[in] height Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: validateGenerationDimensions(), push_back(), put_be32(), size(), insert(), end(), crc32_of(), data().
 */

std::vector<uint8_t> SDPlugin::encodeMinimalPng(const std::vector<uint8_t>& rgb,
                                                  int width, int height) {
    std::string dim_error = {};
    if (!validateGenerationDimensions(width, height, dim_error)) {
        throw std::runtime_error("encodeMinimalPng: " + dim_error);
    }
    // ── CRC-32 (ISO 3309) ─────────────────────────────────────────────────────
    static const auto kCrcTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[n] = c;
        }
        return t;
    }();

    auto crc32_of = [&](const uint8_t* data, size_t len) -> uint32_t {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i)
            crc = kCrcTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    };

    // ── Adler-32 (RFC 1950) ───────────────────────────────────────────────────
    auto adler32_of = [](const uint8_t* data, size_t len) -> uint32_t {
        uint32_t s1 = 1, s2 = 0;
        for (size_t i = 0; i < len; ++i) {
            s1 = (s1 + data[i]) % 65521;
            s2 = (s2 + s1)      % 65521;
        }
        return (s2 << 16) | s1;
    };

    // ── Write helpers ─────────────────────────────────────────────────────────
    auto put_be32 = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(static_cast<uint8_t>(x >> 24));
        v.push_back(static_cast<uint8_t>(x >> 16));
        v.push_back(static_cast<uint8_t>(x >>  8));
        v.push_back(static_cast<uint8_t>(x      ));
    };
    auto put_le16 = [](std::vector<uint8_t>& v, uint16_t x) {
        v.push_back(static_cast<uint8_t>(x     ));
        v.push_back(static_cast<uint8_t>(x >> 8));
    };

    // Append a PNG chunk: 4-byte length + 4-byte type + data + 4-byte CRC-32.
    auto append_chunk = [&](std::vector<uint8_t>& png,
                             const uint8_t type[4],
                             const uint8_t* data, uint32_t data_len) {
        put_be32(png, data_len);
        const size_t type_pos = png.size();
        png.insert(png.end(), type, type + 4);
        if (data_len > 0)
            png.insert(png.end(), data, data + data_len);
        put_be32(png, crc32_of(png.data() + type_pos, 4 + data_len));
    };

    // ── Filtered scanlines (PNG filter method 0: None) ────────────────────────
    // Each row is preceded by a 0x00 "None" filter byte.
    const size_t row_bytes = static_cast<size_t>(width)  * 3;
    const size_t num_rows  = static_cast<size_t>(height);
    const size_t filt_size = num_rows * (1 + row_bytes);

    std::vector<uint8_t> filtered(filt_size, 0);
    for (size_t y = 0; y < num_rows; ++y) {
        filtered[y * (1 + row_bytes)] = 0x00u;  // filter type: None
        const size_t src_off = y * row_bytes;
        const size_t dst_off = y * (1 + row_bytes) + 1;
        const size_t avail = (src_off < rgb.size()) ? std::min(row_bytes, rgb.size() - src_off)
                                                     : static_cast<size_t>(0);
        if (avail > 0)
            std::copy(rgb.begin() + static_cast<ptrdiff_t>(src_off),
                      rgb.begin() + static_cast<ptrdiff_t>(src_off + avail),
                      filtered.begin() + static_cast<ptrdiff_t>(dst_off));
    }

    // ── zlib stream wrapping uncompressed (stored) deflate blocks ────────────
    // zlib header CMF=0x78, FLG=0x01  →  (0x78*256 + 0x01) % 31 == 0  ✓
    std::vector<uint8_t> idat_payload;
    idat_payload.push_back(0x78u);
    idat_payload.push_back(0x01u);

    const uint8_t* src_ptr  = filtered.data();
    size_t remaining = filtered.size();

    // Emit at least one stored deflate block (handles empty images too).
    do {
        const uint16_t block_len = static_cast<uint16_t>(
                std::min(remaining, static_cast<size_t>(0xFFFFu)));
        const bool is_final = (remaining - block_len == 0);

        idat_payload.push_back(is_final ? 0x01u : 0x00u);  // BFINAL | BTYPE=00
        put_le16(idat_payload, block_len);
        put_le16(idat_payload, static_cast<uint16_t>(~block_len));
        idat_payload.insert(idat_payload.end(), src_ptr, src_ptr + block_len);

        src_ptr   += block_len;
        remaining -= block_len;
    } while (remaining > 0);

    put_be32(idat_payload, adler32_of(filtered.data(), filtered.size()));

    // ── Assemble PNG ──────────────────────────────────────────────────────────
    std::vector<uint8_t> png = {};

    png.reserve(8 + 25 + 12 + idat_payload.size() + 12);

    static const uint8_t kSig[] = {0x89u,'P','N','G','\r','\n',0x1Au,'\n'};
    png.insert(png.end(), kSig, kSig + 8);

    // IHDR: width(4) + height(4) + bit_depth(1) + color_type(1)
    //       + compression(1) + filter(1) + interlace(1) = 13 bytes
    uint8_t ihdr[13];
    ihdr[0]  = static_cast<uint8_t>(width  >> 24); ihdr[1]  = static_cast<uint8_t>(width  >> 16);
    ihdr[2]  = static_cast<uint8_t>(width  >>  8); ihdr[3]  = static_cast<uint8_t>(width       );
    ihdr[4]  = static_cast<uint8_t>(height >> 24); ihdr[5]  = static_cast<uint8_t>(height >> 16);
    ihdr[6]  = static_cast<uint8_t>(height >>  8); ihdr[7]  = static_cast<uint8_t>(height      );
    ihdr[8]  = 8;   // bit depth: 8
    ihdr[9]  = 2;   // color type: RGB truecolor
    ihdr[10] = 0;   // compression method: deflate
    ihdr[11] = 0;   // filter method: adaptive
    ihdr[12] = 0;   // interlace: none
    static const uint8_t kIHDR[4] = {'I','H','D','R'};
    append_chunk(png, kIHDR, ihdr, 13);

    // IDAT: one chunk containing the full zlib stream
    static const uint8_t kIDAT[4] = {'I','D','A','T'};
    append_chunk(png, kIDAT,
                 idat_payload.data(),
                 static_cast<uint32_t>(idat_payload.size()));

    // IEND
    static const uint8_t kIEND[4] = {'I','E','N','D'};
    append_chunk(png, kIEND, nullptr, 0);

    return png;
}

/**
 * @brief ── generateLocked (internal, called with generate_mutex_ held) ───────────────
 * @param[in] prompt Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: getPluginVersion(), isPromptAllowed(), sha256Hex(), empty(), sanitize(), validateGenerationDimensions(), validateRgbBufferShape(), std::isfinite().
 */

GeneratedImage SDPlugin::generateLocked(const std::string& prompt,
                                         const SDGenerationConfig& cfg) {
    GeneratedImage img;
    populateBackendMetadata(img);

    if (!initialized_) {
        ++error_count_;
        img.success = false;
        img.error_message = "SDPlugin not initialized";
        return img;
    }

    if (prompt.empty()) {
        ++error_count_;
        img.success = false;
        img.error_message = "empty prompt";
        return img;
    }

    // Content policy check – positive prompt
    if (!isPromptAllowed(prompt)) {
        ++blocked_count_;
        img.success = false;
        img.error_message = "prompt blocked by content policy";
        img.prompt_hash   = sha256Hex(prompt);
        return img;
    }

    // Content policy check – negative_prompt (security: prevent policy bypass via negation)
    if (!cfg.negative_prompt.empty() && !isPromptAllowed(cfg.negative_prompt)) {
        ++blocked_count_;
        img.success = false;
        img.error_message = "negative_prompt blocked by content policy";
        img.prompt_hash   = sha256Hex(prompt);
        return img;
    }

    const std::string sanitized = sanitizer_.sanitize(prompt);
    img.prompt_hash = sha256Hex(sanitized);

    std::string dim_error = {};
    if (!validateGenerationRequest(cfg, dim_error)) {
        ++error_count_;
        img.success = false;
        img.error_message = dim_error;
        return img;
    }
    if (!validateGenerationDimensions(cfg.width, cfg.height, dim_error)) {
        ++error_count_;
        img.success = false;
        img.error_message = dim_error;
        return img;
    }
    if (!cfg.control_image_rgb.empty() || !cfg.control_model_path.empty()) {
        if (!supportsControlNet()) {
            ++error_count_;
            img.success = false;
            img.error_message = "backend does not support ControlNet";
            return img;
        }
        std::string control_error = {};
        if (!validateRgbBufferShape(cfg.control_image_rgb,
                                    cfg.control_width,
                                    cfg.control_height,
                                    control_error)) {
            ++error_count_;
            img.success = false;
            img.error_message = "invalid control image: " + control_error;
            return img;
        }
    }
    if (!std::isfinite(cfg.control_strength) || cfg.control_strength < 0.0f || cfg.control_strength > 1.0f) {
        ++error_count_;
        img.success = false;
        img.error_message = "invalid control strength";
        return img;
    }
    if (!cfg.lora_adapter_path.empty()) {
        if (!supportsLoRA()) {
            ++error_count_;
            img.success = false;
            img.error_message = "backend does not support LoRA";
            return img;
        }
        if (!std::isfinite(cfg.lora_scale) || cfg.lora_scale <= 0.0f) {
            ++error_count_;
            img.success = false;
            img.error_message = "invalid LoRA scale";
            return img;
        }
    }

    try {
        {
            std::string lora_error = {};
            const float lora_scale = cfg.lora_adapter_path.empty() ? 1.0f : cfg.lora_scale;
            if (!generator_->applyLoRA(cfg.lora_adapter_path, lora_scale, lora_error)) {
                ++error_count_;
                img.success = false;
                img.error_message = lora_error.empty()
                    ? "failed to apply LoRA adapter"
                    : lora_error;
                return img;
            }
        }

        int      w = 0, h = 0;
        uint64_t seed_used = 0;
        const auto rgb = generator_->generate(sanitized, cfg, w, h, seed_used);
        std::string rgb_error = {};
        if (!validateRgbBufferShape(rgb, w, h, rgb_error)) {
            ++error_count_;
            img.success = false;
            img.error_message = rgb_error;
            return img;
        }

        img.png_data   = encodeMinimalPng(rgb, w, h);
        img.width      = w;
        img.height     = h;
        img.sampler    = cfg.sampler;
        img.seed_used  = seed_used;
        img.model_id   = getModelId();
        img.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        img.perceptual_hash = computePerceptualHash(rgb, w, h);
        img.success = true;
        ++generation_count_;
    } catch (const std::exception& ex) {
        ++error_count_;
        img.success       = false;
        img.error_message = ex.what();
    }

    return img;
}

/**
 * @brief ── generate ──────────────────────────────────────────────────────────────────
 * @param[in] prompt Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: lock(), generateLocked().
 */

GeneratedImage SDPlugin::generate(const std::string& prompt,
                                   const SDGenerationConfig& cfg) {
    std::lock_guard<std::mutex> lock(generate_mutex_);
    return generateLocked(prompt, cfg);
}

/**
 * @brief ── generateBatch ─────────────────────────────────────────────────────────────
 * @param[in] prompts Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: lock(), reserve(), size(), push_back(), generateLocked().
 */

std::vector<GeneratedImage> SDPlugin::generateBatch(
        const std::vector<std::string>& prompts,
        const SDGenerationConfig& cfg) {
    std::lock_guard<std::mutex> lock(generate_mutex_);
    std::vector<GeneratedImage> results = {};

    results.reserve(prompts.size());
    for (const auto& p : prompts) {
        results.push_back(generateLocked(p, cfg));
    }
    return results;
}

/**
 * @brief ── generateImg2Img ───────────────────────────────────────────────────────────
 * @param[in] prompt Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: lock(), generateImg2ImgLocked().
 */

GeneratedImage SDPlugin::generateImg2Img(const std::string& prompt,
                                          const Img2ImgConfig& cfg) {
    std::lock_guard<std::mutex> lock(generate_mutex_);
    return generateImg2ImgLocked(prompt, cfg);
}

/**
 * @brief Generate Img2 Img Locked.
 * @param[in] prompt Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: getPluginVersion(), isPromptAllowed(), sha256Hex(), empty(), sanitize(), validateRgbBufferShape(), validateGenerationDimensions(), std::isfinite().
 */
GeneratedImage SDPlugin::generateImg2ImgLocked(const std::string& prompt,
                                               const Img2ImgConfig& cfg) {
    GeneratedImage img;
    populateBackendMetadata(img);

    if (!initialized_) {
        ++error_count_;
        img.success = false;
        img.error_message = "SDPlugin not initialized";
        return img;
    }

    if (prompt.empty()) {
        ++error_count_;
        img.success = false;
        img.error_message = "empty prompt";
        return img;
    }

    if (!supportsImg2Img()) {
        ++error_count_;
        img.success = false;
        img.error_message = "backend does not support image-to-image generation";
        return img;
    }

    // Content policy check – positive prompt
    if (!isPromptAllowed(prompt)) {
        ++blocked_count_;
        img.success = false;
        img.error_message = "prompt blocked by content policy";
        img.prompt_hash   = sha256Hex(prompt);
        return img;
    }

    // Content policy check – negative_prompt
    if (!cfg.negative_prompt.empty() && !isPromptAllowed(cfg.negative_prompt)) {
        ++blocked_count_;
        img.success = false;
        img.error_message = "negative_prompt blocked by content policy";
        img.prompt_hash   = sha256Hex(prompt);
        return img;
    }

    const std::string sanitized = sanitizer_.sanitize(prompt);
    img.prompt_hash = sha256Hex(sanitized);

    std::string input_error = {};
    if (!validateGenerationRequest(cfg, input_error)) {
        ++error_count_;
        img.success = false;
        img.error_message = input_error;
        return img;
    }
    if (!validateRgbBufferShape(cfg.input_image_rgb,
                                cfg.input_width,
                                cfg.input_height,
                                input_error)) {
        ++error_count_;
        img.success = false;
        img.error_message = "invalid img2img input: " + input_error;
        return img;
    }
    const int target_w = (cfg.width > 0) ? cfg.width : cfg.input_width;
    const int target_h = (cfg.height > 0) ? cfg.height : cfg.input_height;
    std::string dim_error = {};
    if (!validateGenerationDimensions(target_w, target_h, dim_error)) {
        ++error_count_;
        img.success = false;
        img.error_message = dim_error;
        return img;
    }
    if (!cfg.control_image_rgb.empty() || !cfg.control_model_path.empty()) {
        if (!supportsControlNet()) {
            ++error_count_;
            img.success = false;
            img.error_message = "backend does not support ControlNet";
            return img;
        }
        std::string control_error = {};
        if (!validateRgbBufferShape(cfg.control_image_rgb,
                                    cfg.control_width,
                                    cfg.control_height,
                                    control_error)) {
            ++error_count_;
            img.success = false;
            img.error_message = "invalid control image: " + control_error;
            return img;
        }
    }
    if (!std::isfinite(cfg.control_strength) || cfg.control_strength < 0.0f || cfg.control_strength > 1.0f) {
        ++error_count_;
        img.success = false;
        img.error_message = "invalid control strength";
        return img;
    }
    if (!std::isfinite(cfg.strength) || cfg.strength < 0.0f || cfg.strength > 1.0f) {
        ++error_count_;
        img.success = false;
        img.error_message = "invalid img2img strength";
        return img;
    }
    if (!cfg.mask_rgb.empty()) {
        ++error_count_;
        img.success = false;
        img.error_message = "img2img masks are not supported";
        return img;
    }
    if (!cfg.lora_adapter_path.empty()) {
        if (!supportsLoRA()) {
            ++error_count_;
            img.success = false;
            img.error_message = "backend does not support LoRA";
            return img;
        }
        if (!std::isfinite(cfg.lora_scale) || cfg.lora_scale <= 0.0f) {
            ++error_count_;
            img.success = false;
            img.error_message = "invalid LoRA scale";
            return img;
        }
    }

    try {
        {
            std::string lora_error = {};
            const float lora_scale = cfg.lora_adapter_path.empty() ? 1.0f : cfg.lora_scale;
            if (!generator_->applyLoRA(cfg.lora_adapter_path, lora_scale, lora_error)) {
                ++error_count_;
                img.success = false;
                img.error_message = lora_error.empty()
                    ? "failed to apply LoRA adapter"
                    : lora_error;
                return img;
            }
        }

        int      w = 0, h = 0;
        uint64_t seed_used = 0;
        const auto rgb = generator_->generateImg2Img(sanitized, cfg, w, h, seed_used);
        std::string rgb_error = {};
        if (!validateRgbBufferShape(rgb, w, h, rgb_error)) {
            ++error_count_;
            img.success = false;
            img.error_message = rgb_error;
            return img;
        }

        img.png_data   = encodeMinimalPng(rgb, w, h);
        img.width      = w;
        img.height     = h;
        img.sampler    = cfg.sampler;
        img.seed_used  = seed_used;
        img.model_id   = getModelId();
        img.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        img.perceptual_hash = computePerceptualHash(rgb, w, h);
        img.success = true;
        ++generation_count_;
    } catch (const std::exception& ex) {
        ++error_count_;
        img.success       = false;
        img.error_message = ex.what();
    }

    return img;
}

// ── getModelId / getStatistics ────────────────────────────────────────────────

std::string SDPlugin::getModelId() const {
    return generator_ ? generator_->getModelId() : model_path_;
}

std::string SDPlugin::getBackendMode() const {
    if (!generator_) {
        return "unavailable";
    }
    const auto* capabilities =
        dynamic_cast<const ISDGeneratorCapabilities*>(generator_.get());
    if (capabilities) {
        return capabilities->getBackendMode();
    }
    return "unknown";
}

bool SDPlugin::isDegraded() const {
    return getBackendMode() != "native";
}

nlohmann::json SDPlugin::getStatistics() const {
    return {
        {"plugin",           "stable_diffusion"},
        {"plugin_version",   getPluginVersion()},
        {"model_id",         getModelId()},
        {"backend_mode",     getBackendMode()},
        {"degraded",         isDegraded()},
        {"initialized",      initialized_},
        {"generation_count", generation_count_},
        {"blocked_count",    blocked_count_},
        {"error_count",      error_count_}
    };
}

} // namespace imggen
} // namespace themis

// ── dynamic-loading entry points ──────────────────────────────────────────────

#if !defined(THEMIS_TEST_BUILD) && defined(THEMIS_PLUGIN_EXPORTS)
extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis imggen create.
 * @return Pointer to the result.
 * @details Calls: themis::imggen::SDPlugin().
 */
themis::imggen::IImageGenerationBackend* themis_imggen_create() {
    return new themis::imggen::SDPlugin();
}

extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis imggen destroy.
 * @param[in,out] p Input/output parameter.
 * @details Implements themis_imggen_destroy without additional internal calls.
 */
void themis_imggen_destroy(themis::imggen::IImageGenerationBackend* p) {
    delete p;
}
#endif
