/**
 * @file onnx_clip_plugin.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.10
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "onnx_clip_plugin.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <new>
#include <sstream>

#ifdef THEMIS_HAS_OPENSSL
#include <openssl/evp.h>
#endif

// Platform-specific headers for memory-mapped model loading (Phase 4B)
#ifndef _WIN32
// Linux/Unix: POSIX mmap
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#else
// Windows: MapViewOfFile API
#include <windows.h>
#endif

namespace themis {
namespace plugins {
namespace image {

// ---------------------------------------------------------------------------
// BRIDGE_REF #94 — ModelHashFn static bridge (non-OpenSSL SHA-256 injection)
// ---------------------------------------------------------------------------
namespace {
constexpr int kMaxEmbeddingDimension = 16384;
constexpr int kMaxBatchSize = 4096;
constexpr std::size_t kMaxImageBytes = 64U * 1024U * 1024U;
constexpr std::size_t kMaxTextBytes = 1024U * 1024U;
constexpr std::size_t kMaxBatchItems = 65536U;

std::mutex        s_model_hash_fn_mutex;
ONNXClipPlugin::ModelHashFn s_model_hash_fn;
} // namespace

/**
 * @brief Set Model Hash Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lk(), std::move().
 */
void ONNXClipPlugin::setModelHashFn(ModelHashFn fn) {
    std::lock_guard<std::mutex> lk(s_model_hash_fn_mutex);
    s_model_hash_fn = std::move(fn);
}

namespace {

/**
 * @brief Backend To String.
 * @param[in] backend Input parameter.
 * @return Pointer to the result.
 * @details Implements backendToString without additional internal calls.
 */
static const char* backendToString(BackendType backend) {
    switch (backend) {
        case BackendType::CPU: return "cpu";
        case BackendType::CUDA: return "cuda";
        case BackendType::DIRECTML: return "directml";
        case BackendType::OPENCL: return "opencl";
        case BackendType::VULKAN: return "vulkan";
        case BackendType::TENSORRT: return "tensorrt";
        case BackendType::OPENVINO: return "openvino";
        case BackendType::METAL: return "metal";
        case BackendType::ROCM: return "rocm";
        case BackendType::AUTO: return "auto";
        default: return "unknown";
    }
}

#ifdef THEMIS_HAS_OPENSSL
/**
 * @brief Compute SHA-256 hex digest of a file.
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Returns empty string on I/O error. Calls: file(), is_open(), EVP_MD_CTX_new(), EVP_DigestInit_ex(), EVP_sha256(), EVP_MD_CTX_free(), read(), gcount().
 */
static std::string sha256HexOfFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return {};
    }

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        return {};
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        return {};
    }

    char buf[65536];
    while (file.read(buf, sizeof(buf)) || file.gcount() > 0) {
        if (EVP_DigestUpdate(ctx, buf, static_cast<size_t>(file.gcount())) != 1) {
            EVP_MD_CTX_free(ctx);
            return {};
        }
    }

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &digest_len) != 1) {
        EVP_MD_CTX_free(ctx);
        return {};
    }
    EVP_MD_CTX_free(ctx);

    // Encode as lowercase hex string
    std::ostringstream hex = {};
    hex << std::hex;
    for (unsigned int i = 0; i < digest_len; ++i) {
        hex.width(2);
        hex.fill('0');
        hex << static_cast<unsigned int>(digest[i]);
    }
    return hex.str();
}
#endif // THEMIS_HAS_OPENSSL

/**
 * @brief Fnv1a64.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Implements fnv1a64 without additional internal calls.
 */
static uint64_t fnv1a64(const std::vector<uint8_t>& data) {
    uint64_t hash = UINT64_C(1469598103934665603);
    for (uint8_t b : data) {
        hash ^= static_cast<uint64_t>(b);
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/**
 * @brief Fnv1a64 str.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements fnv1a64_str without additional internal calls.
 */
static uint64_t fnv1a64_str(const std::string& s) {
    uint64_t hash = UINT64_C(1469598103934665603);
    for (unsigned char c : s) {
        hash ^= static_cast<uint64_t>(c);
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/**
 * @brief Mix Metadata.
 * @param[in] seed Input parameter.
 * @param[in] metadata Input parameter.
 * @return Return value.
 * @details Implements mixMetadata without additional internal calls.
 */
static uint64_t mixMetadata(uint64_t seed, const ImageMetadata* metadata) {
    if (!metadata) {
        return seed;
    }
    const auto width = static_cast<int64_t>(metadata->width);
    const auto height = static_cast<int64_t>(metadata->height);
    const auto channels = static_cast<int64_t>(metadata->channels);
    const auto mixed = width
        + static_cast<int64_t>(31) * height
        + static_cast<int64_t>(17) * channels;
    seed ^= static_cast<uint64_t>(mixed);
    seed *= UINT64_C(1099511628211);
    seed ^= static_cast<uint64_t>(metadata->bits_per_channel + 13);
    return seed;
}

/**
 * @brief Next Float01.
 * @param[in,out] state Input/output parameter.
 * @return Return value.
 * @details Implements nextFloat01 without additional internal calls.
 */
static float nextFloat01(uint64_t& state) {
    // xorshift64*
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    state *= 2685821657736338717ull;
    const uint32_t mantissa = static_cast<uint32_t>((state >> 40) & 0x00FFFFFFu);
    return static_cast<float>(mantissa) / 16777215.0f;
}

/**
 * @brief Simple BPE-style tokenizer: split on whitespace and punctuation, lowercase.
 * @param[in] text Input parameter.
 * @return Return value.
 * @details Calls: std::isspace(), std::ispunct(), empty(), push_back(), clear(), std::tolower().
 */
static std::vector<std::string> tokenize(const std::string& text) {
    std::vector<std::string> tokens;
    std::string token = {};
    for (char c : text) {
        if (std::isspace(static_cast<unsigned char>(c)) ||
            std::ispunct(static_cast<unsigned char>(c))) {
            if (!token.empty()) {
                tokens.push_back(token);
                token.clear();
            }
        } else {
            token += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    if (!token.empty()) {
        tokens.push_back(token);
    }
    return tokens;
}

} // namespace

struct ONNXClipPlugin::Impl {
    mutable std::mutex mutex;
    mutable std::condition_variable cv_drain_complete;
    
    bool ready = false;
    BackendType backend = BackendType::CPU;
    std::string model_name = "clip-vit-base-patch32";
    int embedding_dim = 512;
    int max_batch_size = 64;
    std::size_t max_image_bytes = kMaxImageBytes;
    std::size_t max_text_bytes = kMaxTextBytes;
    std::size_t max_batch_items = kMaxBatchItems;
    bool degraded = true;
    std::string degradation_reason =
        "deterministic reference embeddings; no ONNX model is loaded";
    bool integrity_verified = false;
    bool mmap_enabled = false;
    std::string last_error;
    uint64_t reload_generation = 0;
    uint64_t reload_drain_timeout_total = 0;
    bool last_reload_drain_timeout = false;

    // Phase 3B: in-flight request tracking for hot-swap model reloading
    std::atomic<int> in_flight_requests_{0};

    uint64_t total_inferences = 0;
    uint64_t total_successes = 0;
    uint64_t total_batches = 0;
    uint64_t total_errors = 0;
    uint64_t total_images = 0;
    uint64_t total_text_inferences = 0;
    uint64_t total_timed_requests = 0;
    double total_latency_ms = 0.0;

    // Prometheus-style counters (incremented under mutex)
    uint64_t clip_embeddings_total = 0;
    uint64_t clip_text_embeddings_total = 0;
    uint64_t clip_batch_embeddings_total = 0;

    // -----------------------------------------------------------------------
    // Memory-Mapped Model Loading (Phase 4B)
    // -----------------------------------------------------------------------
    void* mmap_ptr_{nullptr};                    ///< Mapped region pointer
    size_t mmap_size_{0};                        ///< Mapped size in bytes
#ifndef _WIN32
    int mmap_fd_{-1};                            ///< Linux: file descriptor
#else
    HANDLE mmap_file_handle_{INVALID_HANDLE_VALUE};  ///< Windows: file handle
    HANDLE mmap_view_handle_{nullptr};               ///< Windows: view handle
#endif

    /**
     * @brief Load Model Mmap.
     * @param[in] model_path Path to the model.
     * @return True when the operation succeeds.
     * @details Calls: file_check(), is_open(), seekg(), tellg(), close(), open(), c_str(), mmap().
     */
    bool loadModelMmap(const std::string& model_path) {
#ifndef _WIN32
        // Linux/Unix: POSIX mmap
        // 1. Check if file exists and is readable
        std::ifstream file_check(model_path, std::ios::binary);
        if (!file_check.is_open()) {
            return false;  // File not found or not readable
        }
        
        // 2. Get file size
        file_check.seekg(0, std::ios::end);
        std::streamsize file_size = file_check.tellg();
        file_check.seekg(0, std::ios::beg);
        if (file_size <= 0) {
            return false;  // File is empty
        }
        file_check.close();
        
        // 3. Open file for mmap
        mmap_fd_ = ::open(model_path.c_str(), O_RDONLY);
        if (mmap_fd_ < 0) {
            return false;  // Cannot open file
        }
        
        // 4. Perform mmap with MAP_SHARED for read-only model loading.
        // MAP_NORESERVE avoids swap reservation on platforms that support it.
        int mmap_flags = MAP_SHARED;
#ifdef MAP_NORESERVE
        mmap_flags |= MAP_NORESERVE;
#endif
        mmap_ptr_ = ::mmap(
            nullptr,                           // addr: let OS choose
            static_cast<size_t>(file_size),   // length
            PROT_READ,                         // read-only
            mmap_flags,                        // platform-appropriate flags
            mmap_fd_,                          // file descriptor
            0                                  // offset
        );
        
        if (mmap_ptr_ == MAP_FAILED) {
            // mmap failed, close file descriptor
            ::close(mmap_fd_);
            mmap_fd_ = -1;
            mmap_ptr_ = nullptr;
            return false;
        }
        
        // 5. Store mmap metadata
        mmap_size_ = static_cast<size_t>(file_size);
        return true;

#else
        // Windows: MapViewOfFile API
        // 1. Check if file exists and is readable
        std::ifstream file_check(model_path, std::ios::binary);
        if (!file_check.is_open()) {
            return false;  // File not found or not readable
        }
        
        // 2. Get file size
        file_check.seekg(0, std::ios::end);
        std::streamsize file_size = file_check.tellg();
        file_check.close();
        if (file_size <= 0) {
            return false;  // File is empty
        }
        
        // 3. Open file for mapping
#ifdef UNICODE
        // Convert to wide string for Windows API (simplified approach)
        std::wstring model_path_w(model_path.begin(), model_path.end());
        HANDLE file_handle = CreateFileW(
            model_path_w.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
#else
        HANDLE file_handle = CreateFileA(
            model_path.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
#endif
        if (file_handle == INVALID_HANDLE_VALUE) {
            return false;  // Cannot open file
        }
        
        // 4. Create file mapping
        HANDLE mapping_handle = CreateFileMapping(
            file_handle,
            nullptr,
            PAGE_READONLY,
            0,
            0,
            nullptr
        );
        
        if (mapping_handle == nullptr) {
            CloseHandle(file_handle);
            return false;  // Cannot create mapping
        }
        
        // 5. Map view of file
        LPVOID view_ptr = MapViewOfFile(
            mapping_handle,
            FILE_MAP_READ,
            0,
            0,
            0
        );
        
        if (view_ptr == nullptr) {
            CloseHandle(mapping_handle);
            CloseHandle(file_handle);
            return false;  // Cannot map view
        }
        
        // 6. Store mmap metadata
        mmap_ptr_ = view_ptr;
        mmap_size_ = static_cast<size_t>(file_size);
        mmap_file_handle_ = file_handle;
        mmap_view_handle_ = mapping_handle;
        return true;
#endif
    }

    void cleanupMmap() noexcept {
#ifndef _WIN32
        // Linux/Unix: cleanup
        if (mmap_ptr_ != nullptr && mmap_ptr_ != MAP_FAILED) {
            ::munmap(mmap_ptr_, mmap_size_);
            mmap_ptr_ = nullptr;
            mmap_size_ = 0;
        }
        if (mmap_fd_ >= 0) {
            ::close(mmap_fd_);
            mmap_fd_ = -1;
        }
#else
        // Windows: cleanup
        if (mmap_ptr_ != nullptr) {
            UnmapViewOfFile(mmap_ptr_);
            mmap_ptr_ = nullptr;
        }
        if (mmap_view_handle_ != nullptr) {
            CloseHandle(mmap_view_handle_);
            mmap_view_handle_ = nullptr;
        }
        if (mmap_file_handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(mmap_file_handle_);
            mmap_file_handle_ = INVALID_HANDLE_VALUE;
        }
        mmap_size_ = 0;
#endif
    }

    // Destructor: ensure mmap cleanup
    ~Impl() {
        cleanupMmap();
    }

    EmbeddingResult computeEmbedding(const std::vector<uint8_t>& image_data,
                                     const ImageMetadata* metadata,
                                     const std::string& model,
                                     int embedding_dim_value) const {
        EmbeddingResult result = {};
        if (image_data.empty()) {
            result.success = false;
            result.error_message = "Image data is empty";
            return result;
        }
        if (image_data.size() > max_image_bytes) {
            result.success = false;
            result.error_message = "Image data exceeds configured byte limit";
            return result;
        }

        const int dim = embedding_dim_value;
        result.embedding.resize(static_cast<size_t>(dim));
        result.dimension = dim;
        result.model_name = model;

        uint64_t state = mixMetadata(fnv1a64(image_data), metadata);

        double l2 = 0.0;
        for (int i = 0; i < dim; ++i) {
            const float v = (nextFloat01(state) * 2.0f) - 1.0f;
            result.embedding[static_cast<size_t>(i)] = v;
            l2 += static_cast<double>(v) * static_cast<double>(v);
        }

        if (l2 > 0.0) {
            const float inv = 1.0f / static_cast<float>(std::sqrt(l2));
            for (float& v : result.embedding) {
                v *= inv;
            }
        }

        result.success = true;
        result.degraded = degraded;
        result.degradation_reason = degraded ? degradation_reason : std::string{};
        return result;
    }

    EmbeddingResult computeTextEmbedding(const std::string& text,
                                         const std::string& model,
                                         int embedding_dim_value) const {
        EmbeddingResult result = {};
        if (text.empty()) {
            result.success = false;
            result.error_message = "Text input is empty";
            return result;
        }
        if (text.size() > max_text_bytes) {
            result.success = false;
            result.error_message = "Text input exceeds configured byte limit";
            return result;
        }

        const int dim = embedding_dim_value;
        result.embedding.resize(static_cast<size_t>(dim));
        result.dimension = dim;
        result.model_name = model + "_text";

        // BPE-style tokenization: hash each token then XOR-mix into seed
        const auto tokens = tokenize(text);
        uint64_t seed = UINT64_C(1469598103934665603) ^ fnv1a64_str(text);
        seed *= UINT64_C(1099511628211);
        for (const auto& tok : tokens) {
            seed ^= fnv1a64_str(tok);
            seed *= UINT64_C(1099511628211);
        }

        double l2 = 0.0;
        for (int i = 0; i < dim; ++i) {
            const float v = (nextFloat01(seed) * 2.0f) - 1.0f;
            result.embedding[static_cast<size_t>(i)] = v;
            l2 += static_cast<double>(v) * static_cast<double>(v);
        }

        if (l2 > 0.0) {
            const float inv = 1.0f / static_cast<float>(std::sqrt(l2));
            for (float& v : result.embedding) {
                v *= inv;
            }
        }

        result.success = true;
        result.degraded = degraded;
        result.degradation_reason = degraded ? degradation_reason : std::string{};
        return result;
    }
};

// ---------------------------------------------------------------------------
// RAII Request Tracking Guard (Phase 3B)
// ---------------------------------------------------------------------------
class RequestGuard {
public:
    /**
     * @brief Request Guard.
     * @param[in] impl Input parameter.
     * @return Return value.
     */
    explicit RequestGuard(std::shared_ptr<ONNXClipPlugin::Impl> impl)
        : impl_(std::move(impl)) {
        impl_->in_flight_requests_.fetch_add(1, std::memory_order_acquire);
    }

    ~RequestGuard() {
        int prev = impl_->in_flight_requests_.fetch_sub(1, std::memory_order_release);
        // If this is the last in-flight request, notify waiting threads.
        if (prev == 1) {
            impl_->cv_drain_complete.notify_all();
        }
    }

    // Non-copyable, non-movable
    RequestGuard(const RequestGuard&) = delete;
    RequestGuard& operator=(const RequestGuard&) = delete;
    RequestGuard(RequestGuard&&) = delete;
    RequestGuard& operator=(RequestGuard&&) = delete;

private:
    std::shared_ptr<ONNXClipPlugin::Impl> impl_;
};

static bool parseBackendName(const std::string& value, BackendType& backend) {
    if (value == "auto") {
        backend = BackendType::AUTO;
        return true;
    }
    if (value == "cpu") {
        backend = BackendType::CPU;
        return true;
    }
    return false;
}

static bool isSha256Hex(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        });
}

static bool verifyModelDigest(const std::string& path,
                              const std::string& expected,
                              std::string& error) {
    if (path.empty()) {
        error = "model.expected_sha256 requires model.path";
        return false;
    }
    if (!isSha256Hex(expected)) {
        error = "model.expected_sha256 must contain exactly 64 hexadecimal characters";
        return false;
    }

#ifdef THEMIS_HAS_OPENSSL
    const std::string actual = sha256HexOfFile(path);
    if (actual.empty()) {
        error = "model digest verification could not read model.path";
        return false;
    }
#else
    ONNXClipPlugin::ModelHashFn hasher;
    {
        std::lock_guard<std::mutex> lock(s_model_hash_fn_mutex);
        hasher = s_model_hash_fn;
    }
    if (!hasher) {
        error = "model digest verification is unavailable; install ModelHashFn";
        return false;
    }
    const std::string actual = hasher(path);
    if (actual.empty()) {
        error = "model digest verifier could not read model.path";
        return false;
    }
#endif

    if (actual != expected) {
        error = "model SHA-256 digest mismatch";
        return false;
    }
    return true;
}

static std::shared_ptr<ONNXClipPlugin::Impl> buildImpl(
    const PluginConfig& config,
    const BackendType* requested_backend,
    std::string& error) {
    auto candidate = std::make_shared<ONNXClipPlugin::Impl>();
    bool valid = true;

    candidate->model_name =
        config.getValidated<std::string>("model.name", "clip-vit-base-patch32", valid);
    candidate->embedding_dim =
        config.getValidated<int>("model.embedding_dim", 512, valid);
    candidate->max_batch_size =
        config.getValidated<int>("max_batch_size", 16, valid);
    const auto model_path =
        config.getValidated<std::string>("model.path", "", valid);
    const auto expected_sha256 =
        config.getValidated<std::string>("model.expected_sha256", "", valid);
    const bool enable_mmap =
        config.getValidated<bool>("enable_mmap_loading", false, valid);
    const auto max_image_bytes =
        config.getValidated<std::size_t>("limits.max_image_bytes",
                                        kMaxImageBytes, valid);
    const auto max_text_bytes =
        config.getValidated<std::size_t>("limits.max_text_bytes",
                                        kMaxTextBytes, valid);
    const auto max_batch_items =
        config.getValidated<std::size_t>("limits.max_batch_items",
                                        kMaxBatchItems, valid);

    if (!valid) {
        error = "invalid ONNX CLIP configuration type";
        return {};
    }
    if (candidate->model_name.empty()) {
        error = "model.name must not be empty";
        return {};
    }
    if (candidate->embedding_dim <= 0 ||
        candidate->embedding_dim > kMaxEmbeddingDimension) {
        error = "model.embedding_dim must be between 1 and 16384";
        return {};
    }
    if (candidate->max_batch_size <= 0 ||
        candidate->max_batch_size > kMaxBatchSize) {
        error = "max_batch_size must be between 1 and 4096";
        return {};
    }
    if (max_image_bytes == 0 || max_image_bytes > kMaxImageBytes ||
        max_text_bytes == 0 || max_text_bytes > kMaxTextBytes ||
        max_batch_items == 0 || max_batch_items > kMaxBatchItems) {
        error = "request limits exceed the supported hard bounds";
        return {};
    }
    candidate->max_image_bytes = max_image_bytes;
    candidate->max_text_bytes = max_text_bytes;
    candidate->max_batch_items = max_batch_items;

    BackendType backend = BackendType::AUTO;
    if (requested_backend) {
        backend = *requested_backend;
    } else {
        const auto backend_name =
            config.getValidated<std::string>("backend", "auto", valid);
        if (!valid || !parseBackendName(backend_name, backend)) {
            error = "backend must be 'auto' or 'cpu' for the reference implementation";
            return {};
        }
    }
    if (backend == BackendType::AUTO) {
        backend = BackendType::CPU;
    }
    if (backend != BackendType::CPU) {
        error = "the deterministic reference implementation supports only CPU";
        return {};
    }
    candidate->backend = backend;

    if (!expected_sha256.empty() &&
        !verifyModelDigest(model_path, expected_sha256, error)) {
        return {};
    }
    candidate->integrity_verified = !expected_sha256.empty();

    if (enable_mmap) {
        if (model_path.empty()) {
            error = "enable_mmap_loading requires model.path";
            return {};
        }
        if (!candidate->loadModelMmap(model_path)) {
            error = "requested memory-mapped model loading failed";
            return {};
        }
        candidate->mmap_enabled = true;
    }

    candidate->ready = true;
    return candidate;
}

ONNXClipPlugin::ONNXClipPlugin()
    : impl_(std::make_shared<Impl>()) {
}

ONNXClipPlugin::~ONNXClipPlugin() = default;

PluginInfo ONNXClipPlugin::getInfo() const {
    PluginInfo info;
    info.name = "onnx_clip";
    info.version = "1.0.0";
    info.description =
        "Degraded deterministic reference backend; no ONNX model inference";
    info.author = "ThemisDB Team";
    info.license = "Apache-2.0";
    info.model_name = "reference";
    info.model_version = "no-model";
    info.supported_formats = {"jpeg", "jpg", "png", "bmp", "webp", "tiff"};

    info.capabilities.supports_embedding = true;
    info.capabilities.supports_batch_processing = true;
    info.capabilities.thread_safe = true;
    info.capabilities.supported_backends = {
        BackendType::CPU,
        BackendType::AUTO
    };
    info.capabilities.min_memory_mb = 1024;
    info.capabilities.recommended_memory_mb = 4096;
    return info;
}

/**
 * @brief Initialize.
 * @param[in] config Input parameter.
 * @param[in] backend Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), std::max(), empty(), sha256HexOfFile(), lk(), fn(), loadModelMmap().
 */
bool ONNXClipPlugin::initialize(const PluginConfig& config, BackendType backend) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mtx_);
    std::string error;
    auto candidate = buildImpl(config, &backend, error);
    if (!candidate) {
        std::shared_ptr<Impl> current;
        {
            std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
            current = impl_;
        }
        std::lock_guard<std::mutex> current_lock(current->mutex);
        current->last_error = error;
        return false;
    }

    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        impl_ = std::move(candidate);
    }
    return true;
}

/**
 * @brief Shutdown.
 * @details Calls: lock(), cleanupMmap().
 */
void ONNXClipPlugin::shutdown() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mtx_);
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);
    snap->cleanupMmap();
    snap->ready = false;
}

bool ONNXClipPlugin::isReady() const {
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);
    return snap->ready;
}

BackendType ONNXClipPlugin::getBackend() const {
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);
    return snap->backend;
}

/**
 * @brief Generate Embedding.
 * @param[in] image_data Input parameter.
 * @param[in] metadata Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), pg(), req_guard(), lock(), computeEmbedding(), count().
 */
EmbeddingResult ONNXClipPlugin::generateEmbedding(
    const std::vector<uint8_t>& image_data,
    const ImageMetadata* metadata) {
    auto t0 = std::chrono::steady_clock::now();

    // Phase 3B: Snapshot impl_ under impl_swap_mtx_ to extend its lifetime across
    // potential concurrent reloadModel() hot-swaps, preventing use-after-free.
    std::shared_ptr<Impl> snap;
    std::unique_ptr<RequestGuard> req_guard;
    {
        std::lock_guard<std::mutex> pg(impl_swap_mtx_);
        snap = impl_;
        req_guard = std::make_unique<RequestGuard>(snap);
    }

    std::lock_guard<std::mutex> lock(snap->mutex);
    if (!snap->ready) {
        EmbeddingResult result;
        result.success = false;
        result.error_message = "ONNXClipPlugin not initialized";
        snap->total_errors++;
        return result;
    }

    EmbeddingResult result = snap->computeEmbedding(image_data, metadata,
                                                     snap->model_name,
                                                     snap->embedding_dim);

    auto t1 = std::chrono::steady_clock::now();
    const auto dt_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    result.inference_time_ms = dt_ms;

    snap->total_images++;
    snap->total_inferences++;
    snap->total_timed_requests++;
    snap->total_latency_ms += static_cast<double>(dt_ms);
    if (result.success) {
        snap->clip_embeddings_total++;
        snap->total_successes++;
    } else {
        snap->total_errors++;
    }

    return result;
}

/**
 * @brief Generate Embedding Batch.
 * @param[in] images Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), pg(), req_guard(), lock(), reserve(), size(), push_back(), std::move().
 */
std::vector<EmbeddingResult> ONNXClipPlugin::generateEmbeddingBatch(
    const std::vector<std::vector<uint8_t>>& images) {
    auto t0 = std::chrono::steady_clock::now();

    // Phase 3B: Snapshot impl_ under impl_swap_mtx_ to extend its lifetime.
    std::shared_ptr<Impl> snap;
    std::unique_ptr<RequestGuard> req_guard;
    {
        std::lock_guard<std::mutex> pg(impl_swap_mtx_);
        snap = impl_;
        req_guard = std::make_unique<RequestGuard>(snap);
    }

    std::lock_guard<std::mutex> lock(snap->mutex);
    std::vector<EmbeddingResult> results = {};

    if (!snap->ready) {
        for (size_t i = 0; i < images.size(); ++i) {
            EmbeddingResult result;
            result.success = false;
            result.error_message = "ONNXClipPlugin not initialized";
            results.push_back(std::move(result));
        }
        snap->total_errors += static_cast<uint64_t>(images.size());
        return results;
    }

    if (images.size() > snap->max_batch_items) {
        ++snap->total_batches;
        ++snap->total_errors;
        snap->last_error = "Batch item count exceeds configured limit";
        return results;
    }

    try {
        results.reserve(images.size());
    } catch (const std::bad_alloc&) {
        ++snap->total_batches;
        ++snap->total_errors;
        snap->last_error = "Batch result allocation failed";
        return results;
    }

    // Process in sub-batches of max_batch_size to bound memory usage.
    const size_t batch_limit = static_cast<size_t>(snap->max_batch_size);
    for (size_t start = 0; start < images.size(); start += batch_limit) {
        const size_t end = std::min(start + batch_limit, images.size());
        for (size_t i = start; i < end; ++i) {
            results.push_back(snap->computeEmbedding(images[i], nullptr,
                                                      snap->model_name,
                                                      snap->embedding_dim));
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    const auto dt_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    uint64_t successful_items = 0;
    for (auto& r : results) {
        r.inference_time_ms = dt_ms;
        if (!r.success) {
            snap->total_errors++;
        } else {
            ++successful_items;
            ++snap->total_successes;
        }
    }

    snap->total_batches++;
    snap->total_images += static_cast<uint64_t>(images.size());
    snap->total_inferences += static_cast<uint64_t>(images.size());
    snap->total_timed_requests++;
    snap->total_latency_ms += static_cast<double>(dt_ms);
    snap->clip_batch_embeddings_total += successful_items;

    return results;
}

bool ONNXClipPlugin::healthCheck() const {
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);
    return snap->ready && snap->embedding_dim > 0;
}

/**
 * @brief Generate Text Embedding.
 * @param[in] text Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), pg(), req_guard(), lock(), computeTextEmbedding(), count().
 */
EmbeddingResult ONNXClipPlugin::generateTextEmbedding(const std::string& text) {
    auto t0 = std::chrono::steady_clock::now();

    // Phase 3B: Snapshot impl_ under impl_swap_mtx_ to extend its lifetime.
    std::shared_ptr<Impl> snap;
    std::unique_ptr<RequestGuard> req_guard;
    {
        std::lock_guard<std::mutex> pg(impl_swap_mtx_);
        snap = impl_;
        req_guard = std::make_unique<RequestGuard>(snap);
    }

    std::lock_guard<std::mutex> lock(snap->mutex);
    if (!snap->ready) {
        EmbeddingResult result;
        result.success = false;
        result.error_message = "ONNXClipPlugin not initialized";
        snap->total_errors++;
        return result;
    }

    EmbeddingResult result = snap->computeTextEmbedding(text,
                                                         snap->model_name,
                                                         snap->embedding_dim);

    auto t1 = std::chrono::steady_clock::now();
    const auto dt_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    result.inference_time_ms = dt_ms;

    snap->total_text_inferences++;
    snap->total_inferences++;
    snap->total_timed_requests++;
    snap->total_latency_ms += static_cast<double>(dt_ms);
    if (result.success) {
        snap->clip_text_embeddings_total++;
        snap->total_successes++;
    } else {
        snap->total_errors++;
    }

    return result;
}

nlohmann::json ONNXClipPlugin::getStatistics() const {
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);

    const double avg_latency = snap->total_timed_requests > 0
        ? snap->total_latency_ms / static_cast<double>(snap->total_timed_requests)
        : 0.0;

    return nlohmann::json{
        {"ready", snap->ready},
        {"backend", backendToString(snap->backend)},
        {"model_name", snap->model_name},
        {"embedding_dim", snap->embedding_dim},
        {"max_batch_size", snap->max_batch_size},
        {"max_image_bytes", snap->max_image_bytes},
        {"max_text_bytes", snap->max_text_bytes},
        {"max_batch_items", snap->max_batch_items},
        {"runtime_mode", "reference"},
        {"degraded", snap->degraded},
        {"degradation_reason", snap->degradation_reason},
        {"integrity_verified", snap->integrity_verified},
        {"mmap_enabled", snap->mmap_enabled},
        {"last_error", snap->last_error},
        {"reload_generation", snap->reload_generation},
        {"reload_drain_timeout_total", snap->reload_drain_timeout_total},
        {"last_reload_drain_timeout", snap->last_reload_drain_timeout},
        {"total_inferences", snap->total_inferences},
        {"total_successes", snap->total_successes},
        {"total_batches", snap->total_batches},
        {"total_images", snap->total_images},
        {"total_text_inferences", snap->total_text_inferences},
        {"total_timed_requests", snap->total_timed_requests},
        {"total_errors", snap->total_errors},
        {"avg_latency_ms", avg_latency},
        {"clip_embeddings_total", snap->clip_embeddings_total},
        {"clip_text_embeddings_total", snap->clip_text_embeddings_total},
        {"clip_batch_embeddings_total", snap->clip_batch_embeddings_total}
    };
}

/**
 * @brief Warmup.
 * @details Calls: lock(), computeEmbedding().
 */
void ONNXClipPlugin::warmup() {
    std::shared_ptr<Impl> snap;
    {
        std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
        snap = impl_;
    }
    std::lock_guard<std::mutex> lock(snap->mutex);
    if (!snap->ready) {
        return;
    }

    // Deterministic, cheap warmup pass to prime code paths.
    const std::vector<uint8_t> dummy = {0x89, 0x50, 0x4E, 0x47};
    EmbeddingResult r = snap->computeEmbedding(dummy, nullptr,
                                                snap->model_name,
                                                snap->embedding_dim);
    if (!r.success) {
        snap->total_errors++;
    }
}

/**
 * @brief Reload Model.
 * @param[in] new_config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::max(), empty(), sha256HexOfFile(), lk(), fn(), pg(), ol(), std::chrono::seconds().
 */
bool ONNXClipPlugin::reloadModel(const PluginConfig& new_config) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mtx_);
    std::string error;
    auto new_impl = buildImpl(new_config, nullptr, error);
    if (!new_impl) {
        std::shared_ptr<Impl> current;
        {
            std::lock_guard<std::mutex> swap_lock(impl_swap_mtx_);
            current = impl_;
        }
        std::lock_guard<std::mutex> current_lock(current->mutex);
        current->last_error = error;
        return false;
    }

    std::shared_ptr<Impl> old_impl;
    {
        std::lock_guard<std::mutex> pg(impl_swap_mtx_);
        old_impl = impl_;
    }
    {
        std::lock_guard<std::mutex> ol(old_impl->mutex);
        if (!old_impl->ready) {
            return false;
        }

        new_impl->reload_generation = old_impl->reload_generation + 1;
        new_impl->reload_drain_timeout_total =
            old_impl->reload_drain_timeout_total;
        new_impl->total_inferences          = old_impl->total_inferences;
        new_impl->total_successes           = old_impl->total_successes;
        new_impl->total_batches             = old_impl->total_batches;
        new_impl->total_images              = old_impl->total_images;
        new_impl->total_text_inferences     = old_impl->total_text_inferences;
        new_impl->total_timed_requests      = old_impl->total_timed_requests;
        new_impl->total_errors              = old_impl->total_errors;
        new_impl->total_latency_ms          = old_impl->total_latency_ms;
        new_impl->clip_embeddings_total     = old_impl->clip_embeddings_total;
        new_impl->clip_text_embeddings_total      = old_impl->clip_text_embeddings_total;
        new_impl->clip_batch_embeddings_total     = old_impl->clip_batch_embeddings_total;
    }

    {
        std::lock_guard<std::mutex> pg(impl_swap_mtx_);
        impl_ = new_impl;  // Publish new Impl; new requests will snap it.
    }

    const auto drain_timeout = std::chrono::seconds(30);
    const auto deadline = std::chrono::steady_clock::now() + drain_timeout;

    std::unique_lock<std::mutex> ol(old_impl->mutex);
    const bool drain_success = old_impl->cv_drain_complete.wait_until(
        ol,
        deadline,
        [&old_impl]() {
            return old_impl->in_flight_requests_.load(std::memory_order_acquire) == 0;
        }
    );

    if (!drain_success) {
        std::lock_guard<std::mutex> new_lock(new_impl->mutex);
        new_impl->last_reload_drain_timeout = true;
        ++new_impl->reload_drain_timeout_total;
        new_impl->last_error =
            "reload activated but old generation did not drain within 30 seconds";
    }
    return drain_success;
}

} // namespace image
} // namespace plugins
} // namespace themis

// Export plugin entry points for dynamic loading (disabled for unit-test
// binaries that compile plugin sources directly).
#ifndef THEMIS_IMAGE_PLUGIN_DISABLE_EXPORT
THEMIS_IMAGE_PLUGIN(themis::plugins::image::ONNXClipPlugin)
#endif
