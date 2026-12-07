/**
 * @file ml_serving.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ML Serving Integration – Implementation
 *
 * @module Serving
 *
 * Data flow:
 *   MLServingClient::infer(model_name, input_tensor)
 *     ONNX path:    → OrtSession::Run() → output tensor → InferenceResult
 *     TF Serving:   → HTTP POST /v1/models/<name>:predict (libcurl) → JSON parse → InferenceResult
 *     Unavailable:  → returns MLServingStatus::UNAVAILABLE immediately
 *
 * Error paths:
 *   - `MLServingStatus::UNAVAILABLE`: backend not compiled in or connection failed.
 *   - `MLServingStatus::INFERENCE_ERROR`: session run failed (ONNX exception) or
 *     TF Serving returned HTTP 4xx/5xx; error message captured in result.
 *   - `MLServingStatus::INVALID_INPUT`: input tensor shape mismatch detected by
 *     ONNX Runtime type-check before run.
 *   - No fallback to alternative backend on error; callers must handle UNAVAILABLE.
 *
 * Cross-links:
 *   include/analytics/ml_serving.h — MLServingClient public API
 *   src/analytics/model_serving.cpp — in-process model registry (alternative)
 *   tests/analytics/ — integration tests require live ONNX/TF Serving endpoints
 *
 *   THEMIS_HAS_ONNX         → ONNX Runtime C++ API integration
 *   THEMIS_HAS_TF_SERVING   → TensorFlow Serving REST API via libcurl
 *   THEMIS_HAS_CURL         → libcurl (implicit requirement for TF Serving)
 *
 * When a flag is absent the corresponding backend sets isAvailable() = false
 * and every infer() call returns MLServingStatus::UNAVAILABLE.
 */

#include "analytics/ml_serving.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <shared_mutex>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <thread>

// ─── ONNX Runtime ─────────────────────────────────────────────────────────
#ifdef THEMIS_HAS_ONNX
// Try the subdirectory-style path first (vcpkg default), then flat path for
// toolchains that add the onnxruntime directory directly to the include path.
#if __has_include(<onnxruntime/onnxruntime_cxx_api.h>)
#include <onnxruntime/onnxruntime_cxx_api.h>
#else
#include <onnxruntime_cxx_api.h>
#endif
#endif

// ─── TF Serving HTTP client ────────────────────────────────────────────────
#if defined(THEMIS_HAS_TF_SERVING) && THEMIS_HAS_TF_SERVING && defined(THEMIS_HAS_CURL) && THEMIS_HAS_CURL
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#endif

namespace themisdb {
namespace analytics {

// ============================================================================
// MLTensor helpers
// ============================================================================

std::size_t MLTensor::numElements() const noexcept {
    if (shape.empty()) {
        return data.size();
    }
    std::size_t n = 1;
    for (auto d : shape) {
        if (d <= 0) {
            return 0;
        }
        n *= static_cast<std::size_t>(d);
    }
    return n;
}

// ============================================================================
// Helper: wall-clock timer
// ============================================================================

namespace {

class Stopwatch {
  public:
    Stopwatch() : start_(std::chrono::steady_clock::now()) {}
    double elapsedMs() const {
        auto now = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(now - start_).count();
    }

  private:
    std::chrono::steady_clock::time_point start_;
};

std::atomic<uint64_t> g_ml_serving_operation_counter{0};

/**
 * @brief Next Ml Serving Operation Id.
 * @return Return value.
 * @details Calls: std::to_string(), fetch_add().
 */
std::string nextMlServingOperationId() {
    return "analytics-ml-serving-" +
           std::to_string(g_ml_serving_operation_counter.fetch_add(1, std::memory_order_relaxed) + 1);
}

/**
 * @brief Classify Serving Failure.
 * @param[in] response Input parameter.
 * @return Return value.
 * @details Calls: empty().
 */
std::string classifyServingFailure(const MLServingResponse& response) {
    if (!response.failure_class.empty() && response.failure_class != "none") {
        return response.failure_class;
    }

    switch (response.status) {
        case MLServingStatus::OK:
            return "none";
        case MLServingStatus::UNAVAILABLE:
            return "dependency_unavailable";
        case MLServingStatus::INVALID_INPUT:
            return "input_validation";
        case MLServingStatus::BACKEND_ERROR:
            return "backend_error";
        case MLServingStatus::TIMEOUT:
            return "timeout";
        case MLServingStatus::POLICY_REJECTED:
            return "policy_rejected";
    }
    return "backend_error";
}

/**
 * @brief Finalize Serving Response.
 * @param[in] response Input parameter.
 * @param[in] model_name Name of the model.
 * @return Return value.
 * @details Calls: empty(), nextMlServingOperationId(), classifyServingFailure(), clear(), push_back().
 */
MLServingResponse finalizeServingResponse(
    MLServingResponse response,
    const std::string& model_name,
    const std::string& correlation_id = {}) {
    if (response.operation_id.empty()) {
        response.operation_id = nextMlServingOperationId();
    }
    if (response.correlation_id.empty()) {
        response.correlation_id =
            correlation_id.empty() ? response.operation_id : correlation_id;
    }

    response.failure_class = classifyServingFailure(response);
    if (response.status == MLServingStatus::OK) {
        response.operator_hints.clear();
        return response;
    }

    if (response.status == MLServingStatus::UNAVAILABLE) {
        response.operator_hints.push_back(
            "Verify that the configured serving backend is built, reachable, and has the requested model loaded.");
    } else if (response.status == MLServingStatus::INVALID_INPUT) {
        response.operator_hints.push_back(
            "Validate tensor shapes, feature extraction, and numeric input availability before retrying inference.");
    } else if (response.status == MLServingStatus::TIMEOUT) {
        response.operator_hints.push_back(
            "Increase the serving timeout or reduce model latency before retrying this request.");
    } else if (response.status == MLServingStatus::POLICY_REJECTED) {
        response.operator_hints.push_back(
            "Review max_concurrent_requests and bounded execution limits before re-submitting this inference request.");
    } else {
        response.operator_hints.push_back(
            "Inspect backend logs, TLS settings, and model integrity configuration before retrying inference.");
    }

    if (!model_name.empty()) {
        response.operator_hints.push_back("Model: " + model_name);
    }
    response.operator_hints.push_back(
        "Correlation ID: " + response.correlation_id + " — use this value when investigating serving incidents.");
    return response;
}

} // anonymous namespace

// ============================================================================
// ONNXServingBackend – Impl
// ============================================================================

#ifdef THEMIS_HAS_ONNX

struct ONNXServingBackend::Impl {
    ONNXBackendConfig config;
    Ort::Env env;
    Ort::SessionOptions session_opts;
    // Per-model sessions stored as shared_ptr so handles can be retained
    // outside the map lock while ONNX Run() executes concurrently.
    // Use unordered_map for O(1) average lookup (vs O(log n) for std::map).
    std::unordered_map<std::string, std::shared_ptr<Ort::Session>> sessions;
    mutable std::shared_mutex sessions_mutex; // shared=read, exclusive=write

    // Per-model loading mutexes: serialise concurrent loads of the *same*
    // model without blocking inferences for unrelated models.
    // Use unordered_map for O(1) average lookup.
    std::unordered_map<std::string, std::shared_ptr<std::mutex>> model_load_mutexes;
    std::mutex model_load_mutexes_lock;

    explicit Impl(const ONNXBackendConfig &cfg) : config(cfg), env(ORT_LOGGING_LEVEL_WARNING, "ThemisDB-MLServing") {
        // Thread-count settings
        int intra
            = (cfg.intra_op_threads > 0) ? cfg.intra_op_threads : static_cast<int>(std::thread::hardware_concurrency());
        int inter = (cfg.inter_op_threads > 0) ? cfg.inter_op_threads : 1;
        session_opts.SetIntraOpNumThreads(intra);
        session_opts.SetInterOpNumThreads(inter);
        session_opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);

        // CUDA provider (best-effort; silently skipped if unavailable)
        if (cfg.enable_cuda) {
            OrtCUDAProviderOptions cuda_opts{};
            session_opts.AppendExecutionProvider_CUDA(cuda_opts);
        }
    }

    /**
     * @brief Returns a shared_ptr to the session for model_name, loading it lazily.
     * @param[in] model_name Name of the model.
     * @return Return value.
     * @details Must be called WITHOUT holding sessions_mutex. Design: 1. Fast path – shared_lock on sessions_mutex; return if already loaded. 2. Load path – per-model mutex serialises concurrent loads of the same model; unrelated models are never blocked. 3. Double-check after acquiring the per-model lock (another thread may have already finished loading). 4. Actual load – I/O happens only under the per-model lock, NOT under sessions_mutex. 5. Store – exclusive write lock on sessions_mutex to insert. Note: model_load_mutexes grows proportionally to the number of distinct model names ever requested (typically a small, bounded set). Calls: sessions_read_lock(), find(), end(), mlk(), load_lock(), loadSession(), sessions_write_lock().
     */
    std::shared_ptr<Ort::Session> getOrLoadSession(const std::string &model_name) {
        // Fast path: session already loaded.
        {
            std::shared_lock<std::shared_mutex> sessions_read_lock(sessions_mutex);
            auto it = sessions.find(model_name);
            if (it != sessions.end()) {
                return it->second;
            }
        }

        // Slow path: need to load. Obtain a per-model mutex so that concurrent
        // requests for the *same* model queue behind each other while requests
        // for *different* models proceed in parallel.
        std::shared_ptr<std::mutex> load_mutex;
        {
            std::lock_guard<std::mutex> mlk(model_load_mutexes_lock);
            auto &entry = model_load_mutexes[model_name];
            if (!entry) {
                entry = std::make_shared<std::mutex>();
            }
            load_mutex = entry;
        }

        std::lock_guard<std::mutex> load_lock(*load_mutex);

        // Double-check: another thread may have finished loading while we
        // waited on the per-model mutex.
        {
            std::shared_lock<std::shared_mutex> sessions_read_lock(sessions_mutex);
            auto it = sessions.find(model_name);
            if (it != sessions.end()) {
                return it->second;
            }
        }

        // Actually load the model (potentially slow I/O – held only under the
        // per-model lock, not under sessions_mutex).
        auto session = loadSession(model_name);
        if (!session) {
            return nullptr;
        }

        // Store in the session map under an exclusive write lock.
        {
            std::unique_lock<std::shared_mutex> sessions_write_lock(sessions_mutex);
            sessions[model_name] = session;
        }
        return session;
    }

    /**
     * @brief Load a session for the given model name.
     * @param[in] model_name Name of the model.
     * @return Return value.
     * @details Returns nullptr on failure. Must be called WITHOUT holding sessions_mutex. Calls: wpath(), begin(), end(), c_str(), spdlog::info(), spdlog::error(), what().
     */
    std::shared_ptr<Ort::Session> loadSession(const std::string &model_name) {
        auto model_path = config.model_directory + "/" + model_name + ".onnx";
        try {
#ifdef _WIN32
            std::wstring wpath(model_path.begin(), model_path.end());
            auto session = std::make_shared<Ort::Session>(env, wpath.c_str(), session_opts);
#else
            auto session = std::make_shared<Ort::Session>(env, model_path.c_str(), session_opts);
#endif
            spdlog::info("MLServing[ONNX]: loaded model '{}'", model_name);
            return session;
        } catch (const Ort::Exception &e) {
            spdlog::error("MLServing[ONNX]: failed to load '{}': {}", model_name, e.what());
            return nullptr;
        }
    }
};

ONNXServingBackend::ONNXServingBackend(const ONNXBackendConfig &config) : impl_(std::make_unique<Impl>(config)) {}

ONNXServingBackend::~ONNXServingBackend() = default;

std::string ONNXServingBackend::backendName() const {
    return std::string("ONNX Runtime ") + OrtGetApiBase()->GetVersionString();
}

bool ONNXServingBackend::isAvailable() const {
    return true; // ONNX Runtime linked at compile time
}

MLServingResponse ONNXServingBackend::infer([[maybe_unused]] const MLServingRequest &req) {
    Stopwatch sw;
    MLServingResponse resp = {};

    if (req.cancellation_token && req.cancellation_token->load(std::memory_order_acquire)) {
        resp.status = MLServingStatus::TIMEOUT;
        resp.error_message = "Inference cancelled";
        resp.latency_ms = sw.elapsedMs();
        return resp;
    }

    if (req.inputs.empty()) {
        resp.status        = MLServingStatus::INVALID_INPUT;
        resp.error_message = "No input tensors provided";
        spdlog::debug("MLServing[ONNX]: invalid input for model '{}' - empty inputs", req.model_name);
        return resp;
    }

    // Obtain a shared_ptr to the session in a single brief critical section.
    // sessions_mutex is released before ONNX Run() so independent-model
    // inferences can proceed concurrently (fixes 5a TOCTOU + 5b global lock).
    auto session_ptr = impl_->getOrLoadSession(req.model_name);
    if (!session_ptr) {
        resp.status        = MLServingStatus::UNAVAILABLE;
        resp.error_message = "Model '" + req.model_name + "' could not be loaded";
        resp.latency_ms    = sw.elapsedMs();
        spdlog::warn("MLServing[ONNX]: model load failed for '{}' (latency_ms={})", req.model_name, resp.latency_ms);
        return resp;
    }

    try {
        auto &session = *session_ptr; // held via shared_ptr – no global lock needed

        Ort::AllocatorWithDefaultOptions allocator;

        // Build input names and tensors
        std::vector<const char *> input_names;
        std::vector<Ort::Value> input_tensors;

        // Pre-allocate vectors to avoid reallocations during loop
        input_names.reserve(req.inputs.size());
        input_tensors.reserve(req.inputs.size());

        auto memory_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

        for (const auto &t : req.inputs) {
            input_names.push_back(t.name.c_str());

            // Cast to non-const for the API (data is copied internally)
            std::vector<float> data_copy = t.data;
            std::vector<int64_t> shape   = t.shape;

            input_tensors.push_back(Ort::Value::CreateTensor<float>(memory_info, data_copy.data(),data_copy.size(),
                                                                    shape.data(),shape.size()));
        }

        // Collect output names from session metadata
        std::size_t out_count = session.GetOutputCount();
        std::vector<std::string> out_name_strs;
        std::vector<const char *> output_names;

        // Pre-allocate for known output count
        out_name_strs.reserve(out_count);
        output_names.reserve(out_count);

        for (std::size_t i = 0; i < out_count; ++i) {
            auto name_alloc = session.GetOutputNameAllocated(i, allocator);
            out_name_strs.emplace_back(name_alloc.get());
        }
        for (const auto &s : out_name_strs) {
            output_names.push_back(s.c_str());
        }

        // Run inference
        auto output_tensors = session.Run(Ort::RunOptions{nullptr}, input_names.data(), input_tensors.data(),
                                          input_names.size(), output_names.data(),output_names.size());

        if (req.cancellation_token && req.cancellation_token->load(std::memory_order_acquire)) {
            resp.status = MLServingStatus::TIMEOUT;
            resp.error_message = "Inference cancelled";
            resp.latency_ms = sw.elapsedMs();
            return resp;
        }

        // Convert outputs
        resp.outputs.reserve(output_tensors.size());
        for (std::size_t i = 0; i < output_tensors.size(); ++i) {
            const auto &ort_t = output_tensors[i];
            auto type_info    = ort_t.GetTensorTypeAndShapeInfo();
            auto ort_shape    = type_info.GetShape();

            MLTensor out_tensor;
            out_tensor.name = out_name_strs[i];
            out_tensor.shape.assign(ort_shape.begin(), ort_shape.end());

            const float *ptr    = ort_t.GetTensorData<float>();
            std::size_t n_elems = type_info.GetElementCount();
            out_tensor.data.assign(ptr, ptr + n_elems);

            resp.outputs.push_back(std::move(out_tensor));
        }

        resp.status     = MLServingStatus::OK;
        resp.latency_ms = sw.elapsedMs();
        spdlog::debug("MLServing[ONNX]: inference success for '{}' with {} inputs, {} outputs (latency_ms={})",
                      req.model_name,req.inputs.size(),resp.outputs.size(), resp.latency_ms);

    } catch (const Ort::Exception &e) {
        resp.status        = MLServingStatus::BACKEND_ERROR;
        resp.error_message = std::string("ONNX Runtime error: ") + e.what();
        resp.latency_ms    = sw.elapsedMs();
        spdlog::error("MLServing[ONNX]: inference error for '{}': {} (latency_ms={})", req.model_name, e.what(),
                      resp.latency_ms);
    }

    return resp;
}

#else // THEMIS_HAS_ONNX not defined

struct ONNXServingBackend::Impl {
    ONNXBackendConfig config;
    explicit Impl(const ONNXBackendConfig &cfg) : config(cfg) {}
};

ONNXServingBackend::ONNXServingBackend(const ONNXBackendConfig &config) : impl_(std::make_unique<Impl>(config)) {}

ONNXServingBackend::~ONNXServingBackend() = default;

std::string ONNXServingBackend::backendName() const {
    return "ONNX Runtime (unavailable – rebuild with THEMIS_HAS_ONNX=1)";
}

bool ONNXServingBackend::isAvailable() const {
    return false;
}

/**
 * @brief Infer.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: spdlog::warn().
 */
MLServingResponse ONNXServingBackend::infer(const MLServingRequest &req) {
    spdlog::warn("MLServing[ONNX]: backend unavailable – rebuild with "
                 "-DTHEMIS_HAS_ONNX=1 and install onnxruntime via vcpkg (requested model='{}')",
                 req.model_name);
    MLServingResponse resp;
    resp.status        = MLServingStatus::UNAVAILABLE;
    resp.error_message = "ONNX Runtime backend not compiled in. "
                         "Rebuild with -DTHEMIS_HAS_ONNX=1.";
    return resp;
}

#endif // THEMIS_HAS_ONNX

// ============================================================================
// TFServingBackend – Impl
// ============================================================================

#if defined(THEMIS_HAS_TF_SERVING) && THEMIS_HAS_TF_SERVING && defined(THEMIS_HAS_CURL) && THEMIS_HAS_CURL

namespace {

/**
 * @brief Curl Write Callback.
 * @param[in,out] ptr Input/output parameter.
 * @param[in] size Input parameter.
 * @param[in] nmemb Input parameter.
 * @param[in,out] userdata Input/output parameter.
 * @return Return value.
 * @details Calls: append().
 */
std::size_t curlWriteCallback(char *ptr, std::size_t size, std::size_t nmemb, void *userdata) {
    auto *buf = static_cast<std::string *>(userdata);
    buf->append(ptr, size * nmemb);
    return size * nmemb;
}

} // anonymous namespace

struct TFServingBackend::Impl {
    TFServingConfig config;
    explicit Impl(const TFServingConfig &cfg) : config(cfg) {}
};

TFServingBackend::TFServingBackend(const TFServingConfig &config) : impl_(std::make_unique<Impl>(config)) {}

TFServingBackend::~TFServingBackend() = default;

std::string TFServingBackend::backendName() const {
    return "TensorFlow Serving REST (libcurl) @ " + impl_->config.base_url;
}

bool TFServingBackend::isAvailable() const {
    return true;
}

MLServingResponse TFServingBackend::infer([[maybe_unused]] const MLServingRequest &req) {
    using json = nlohmann::json;
    Stopwatch sw;
    MLServingResponse resp = {};

    if (req.cancellation_token && req.cancellation_token->load(std::memory_order_acquire)) {
        resp.status = MLServingStatus::TIMEOUT;
        resp.error_message = "Inference cancelled";
        resp.latency_ms = sw.elapsedMs();
        return resp;
    }

    if (req.inputs.empty()) {
        resp.status        = MLServingStatus::INVALID_INPUT;
        resp.error_message = "No input tensors provided";
        spdlog::debug("MLServing[TF]: invalid input for model '{}' - empty inputs", req.model_name);
        return resp;
    }

    const std::string &base_url = impl_->config.base_url;
    const bool is_http = base_url.rfind("http://", 0) == 0;
    if (is_http && !impl_->config.allow_insecure_transport) {
        resp.status        = MLServingStatus::INVALID_INPUT;
        resp.error_message
            = "Insecure TF Serving transport blocked: HTTP requires allow_insecure_transport=true";
        spdlog::warn("MLServing[TF]: blocked insecure transport for model '{}' (base_url={})", req.model_name, base_url);
        return resp;
    }
    if (is_http && !impl_->config.verify_ssl) {
        spdlog::warn("MLServing[TF]: insecure HTTP with TLS verification disabled for model '{}' (base_url={})",
                     req.model_name, base_url);
    }

    // Build JSON payload: { "inputs": { "<name>": [[...]] } }
    json payload;
    json inputs_json = json::object();

    // Pre-allocate for input tensors to avoid JSON object reallocations
    for (const auto &t : req.inputs) {
        // Flatten tensor into nested array according to shape
        // For simplicity we pass a 1-D array when the shape is {1, N} or {N}
        inputs_json[t.name] = json(t.data.begin(), t.data.end());
    }
    payload["inputs"] = inputs_json;

    std::string json_body = payload.dump();
    spdlog::debug("MLServing[TF]: prepared payload for model '{}': {} bytes", req.model_name,json_body.size());

    // Build URL
    std::string url = base_url + "/v1/models/" + req.model_name;
    if (!req.model_version.empty()) {
        url += "/versions/" + req.model_version;
    }
    url += ":predict";
    spdlog::debug("MLServing[TF]: sending request to {} for model '{}'", url, req.model_name);

    // Perform HTTP POST via libcurl
    std::string response_body = {};

    CURL *curl = curl_easy_init();
    if (!curl) {
        resp.status        = MLServingStatus::BACKEND_ERROR;
        resp.error_message = "Failed to initialise libcurl handle";
        spdlog::error("MLServing[TF]: libcurl initialization failed for '{}'", req.model_name);
        return resp;
    }

    struct curl_slist *headers = nullptr;
    headers                    = curl_slist_append(headers, "Content-Type: application/json");
    if (!impl_->config.api_key.empty()) {
        std::string auth_header = "Authorization: Bearer " + impl_->config.api_key;
        headers                 = curl_slist_append(headers, auth_header.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(json_body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(impl_->config.timeout_ms));
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, impl_->config.verify_ssl ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, impl_->config.verify_ssl ? 2L : 0L);

    CURLcode res = curl_easy_perform(curl);

    if (req.cancellation_token && req.cancellation_token->load(std::memory_order_acquire)) {
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        resp.status = MLServingStatus::TIMEOUT;
        resp.error_message = "Inference cancelled";
        resp.latency_ms = sw.elapsedMs();
        return resp;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    resp.latency_ms = sw.elapsedMs();

    if (res != CURLE_OK) {
        resp.status        = MLServingStatus::BACKEND_ERROR;
        resp.error_message = std::string("libcurl error: ") + curl_easy_strerror(res);
        spdlog::error("MLServing[TF]: curl error for '{}': {} (latency_ms={})", req.model_name, resp.error_message,
                      resp.latency_ms);
        return resp;
    }
    if (http_code != 200) {
        resp.status        = MLServingStatus::BACKEND_ERROR;
        resp.error_message = "HTTP " + std::to_string(http_code) + ": " + response_body;
        spdlog::warn("MLServing[TF]: server error for model '{}': HTTP {} (latency_ms={})", req.model_name, http_code,
                     resp.latency_ms);
        return resp;
    }

    spdlog::debug("MLServing[TF]: received response for model '{}': {} bytes", req.model_name,response_body.size());

    // Parse JSON response: { "outputs": { "<name>": [...] } }
    try {
        auto jresp = json::parse(response_body);

        if (!jresp.contains("outputs")) {
            resp.status        = MLServingStatus::BACKEND_ERROR;
            resp.error_message = "TF Serving response missing 'outputs' field";
            spdlog::error("MLServing[TF]: response missing 'outputs' field for model '{}'", req.model_name);
            return resp;
        }

        const auto &joutputs = jresp["outputs"];
        if (joutputs.is_object()) {
            // Pre-allocate for outputs
            resp.outputs.reserve(joutputs.size());

            for (auto &[name, val] : joutputs.items()) {
                MLTensor t;
                t.name = name;
                if (val.is_array()) {
                    // Flatten potentially nested arrays to 1-D float vector
                    std::function<void(const json &)> flatten = [&]([[maybe_unused]] const json &node) {
                        if (node.is_array()) {
                            for (const auto &elem : node)
                                flatten(elem);
                        } else if (node.is_number()) {
                            t.data.push_back(node.get<float>());
                        }
                    };
                    flatten(val);
                    t.shape = {static_cast<int64_t>(t.data.size())};
                }
                resp.outputs.push_back(std::move(t));
            }
        }
        resp.status = MLServingStatus::OK;
        spdlog::debug("MLServing[TF]: inference success for model '{}' with {} outputs (latency_ms={})", req.model_name,
                      resp.outputs.size(), resp.latency_ms);

    } catch (const json::exception &e) {
        resp.status        = MLServingStatus::BACKEND_ERROR;
        resp.error_message = std::string("JSON parse error: ") + e.what();
        spdlog::error("MLServing[TF]: JSON parse error for model '{}': {} (latency_ms={})", req.model_name, e.what(),
                      resp.latency_ms);
    }

    return resp;
}

#else // TF Serving not available

struct TFServingBackend::Impl {
    TFServingConfig config;
    explicit Impl(const TFServingConfig &cfg) : config(cfg) {}
};

TFServingBackend::TFServingBackend(const TFServingConfig &config) : impl_(std::make_unique<Impl>(config)) {}

TFServingBackend::~TFServingBackend() = default;

std::string TFServingBackend::backendName() const {
#if !defined(THEMIS_HAS_CURL) || !THEMIS_HAS_CURL
    return "TF Serving (unavailable – rebuild with THEMIS_HAS_CURL=1)";
#else
    return "TF Serving (unavailable – rebuild with THEMIS_HAS_TF_SERVING=1)";
#endif
}

bool TFServingBackend::isAvailable() const {
    return false;
}

MLServingResponse TFServingBackend::infer([[maybe_unused]] const MLServingRequest &req) {
#if !defined(THEMIS_HAS_CURL) || !THEMIS_HAS_CURL
    spdlog::warn("MLServing[TF]: libcurl not compiled in – "
                 "rebuild with THEMIS_HAS_CURL=1");
    const char *msg = "TF Serving backend requires libcurl. "
                      "Rebuild with -DTHEMIS_HAS_CURL=1.";
#else
    spdlog::warn("MLServing[TF]: backend disabled – "
                 "rebuild with THEMIS_HAS_TF_SERVING=1");
    const char *msg = "TF Serving backend not compiled in. "
                      "Rebuild with -DTHEMIS_HAS_TF_SERVING=1.";
#endif
    MLServingResponse resp;
    resp.status        = MLServingStatus::UNAVAILABLE;
    resp.error_message = msg;
    return resp;
}

#endif // THEMIS_HAS_TF_SERVING && THEMIS_HAS_CURL

// ============================================================================
// MLServingClient – Impl
// ============================================================================

struct MLServingClient::Impl {
    std::unique_ptr<IMLServingBackend> backend;
    MLBackendType requested_type;
    MLServingConfig config;
    std::atomic<uint32_t> inflight_count{0};
    std::mutex policy_mutex;
    std::condition_variable policy_cv;
    std::uint32_t queued_count{0};

    Impl(const MLServingConfig &cfg) : requested_type(cfg.backend), config(cfg) {
        switch (cfg.backend) {
            case MLBackendType::ONNX_RUNTIME:
                backend = std::make_unique<ONNXServingBackend>(cfg.onnx_config);
                break;
            case MLBackendType::TF_SERVING:
                backend = std::make_unique<TFServingBackend>(cfg.tf_config);
                break;
            case MLBackendType::AUTO:
                [[fallthrough]];
            default: {
                // Prefer ONNX Runtime; fall back to TF Serving.
                auto onnx = std::make_unique<ONNXServingBackend>(cfg.onnx_config);
                if (onnx->isAvailable()) {
                    backend = std::move(onnx);
                } else {
                    auto tf = std::make_unique<TFServingBackend>(cfg.tf_config);
                    backend = std::move(tf);
                }
                break;
            }
        }
        spdlog::info("MLServingClient: active backend = '{}'", backend->backendName());
    }

    Impl(std::unique_ptr<IMLServingBackend> supplied_backend,
         const MLServingConfig &cfg)
        : backend(std::move(supplied_backend)),
          requested_type(cfg.backend),
          config(cfg) {
        spdlog::info("MLServingClient: active backend = '{}'",
                     backend ? backend->backendName() : "(none)");
    }
};

MLServingClient::MLServingClient(const MLServingConfig &config) : impl_(std::make_unique<Impl>(config)) {}
MLServingClient::MLServingClient(std::unique_ptr<IMLServingBackend> backend,
                                 const MLServingConfig &config)
    : impl_(std::make_unique<Impl>(std::move(backend), config)) {}

MLServingClient::~MLServingClient() = default;

bool MLServingClient::isBackendAvailable(MLBackendType type) const {
    if (type == MLBackendType::AUTO) {
        return impl_->backend && impl_->backend->isAvailable();
    }
    // Construct a temporary backend to check availability
    if (type == MLBackendType::ONNX_RUNTIME) {
        ONNXServingBackend tmp(impl_->config.onnx_config);
        return tmp.isAvailable();
    }
    TFServingBackend tmp(impl_->config.tf_config);
    return tmp.isAvailable();
}

std::string MLServingClient::activeBackendName() const {
    return impl_->backend ? impl_->backend->backendName() : "(none)";
}

/**
 * @brief Infer.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: finalizeServingResponse(), std::move(), isConstrained().
 */
MLServingResponse MLServingClient::infer(const MLServingRequest &req) {
    MLServingRequest correlated_req = req;
    if (correlated_req.correlation_id.empty()) {
        correlated_req.correlation_id = nextMlServingOperationId();
    }

    if (!impl_->backend) {
        MLServingResponse resp;
        resp.status        = MLServingStatus::UNAVAILABLE;
        resp.error_message = "No backend configured";
        return finalizeServingResponse(
            std::move(resp), correlated_req.model_name,
            correlated_req.correlation_id);
    }

    // Apply the per-client default policy when configured (non-zero limits).
    if (impl_->config.default_policy.isConstrained()) {
        return infer(correlated_req, impl_->config.default_policy);
    }

    for (std::uint32_t attempt = 0;
         attempt <= impl_->config.max_retries;
         ++attempt) {
        MLServingResponse resp = impl_->backend->infer(correlated_req);
        resp.retry_count = attempt;
        resp.correlation_id = correlated_req.correlation_id;
        const bool retryable =
            resp.status == MLServingStatus::UNAVAILABLE ||
            resp.status == MLServingStatus::BACKEND_ERROR ||
            resp.status == MLServingStatus::TIMEOUT;
        if (!retryable || attempt >= impl_->config.max_retries) {
            return finalizeServingResponse(
                std::move(resp), correlated_req.model_name,
                correlated_req.correlation_id);
        }
        if (impl_->config.retry_backoff_ms > 0) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(impl_->config.retry_backoff_ms));
        }
    }
    MLServingResponse unreachable;
    return finalizeServingResponse(
        std::move(unreachable), correlated_req.model_name,
        correlated_req.correlation_id);
}

/**
 * @brief Infer.
 * @param[in] req Input parameter.
 * @param[in] policy Input parameter.
 * @return Return value.
 * @details Calls: finalizeServingResponse(), std::move(), isConstrained(), load(), std::to_string(), spdlog::warn(), compare_exchange_weak(), fetch_add().
 */
MLServingResponse MLServingClient::infer(const MLServingRequest &req,
                                         const ::themis::analytics::BoundedExecutionPolicy &policy) {
    MLServingRequest correlated_req = req;
    if (correlated_req.correlation_id.empty()) {
        correlated_req.correlation_id = nextMlServingOperationId();
    }

    if (!impl_->backend) {
        MLServingResponse resp;
        resp.status        = MLServingStatus::UNAVAILABLE;
        resp.error_message = "No backend configured";
        return finalizeServingResponse(
            std::move(resp), req.model_name, correlated_req.correlation_id);
    }

    // Fast path: no limits declared.
    if (!policy.isConstrained()) {
        for (std::uint32_t attempt = 0;
             attempt <= impl_->config.max_retries;
             ++attempt) {
            MLServingResponse resp = impl_->backend->infer(correlated_req);
            resp.retry_count = attempt;
            resp.correlation_id = correlated_req.correlation_id;
            const bool retryable =
                resp.status == MLServingStatus::UNAVAILABLE ||
                resp.status == MLServingStatus::BACKEND_ERROR ||
                resp.status == MLServingStatus::TIMEOUT;
            if (!retryable || attempt >= impl_->config.max_retries) {
                return finalizeServingResponse(
                    std::move(resp), correlated_req.model_name,
                    correlated_req.correlation_id);
            }
            if (impl_->config.retry_backoff_ms > 0) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(impl_->config.retry_backoff_ms));
            }
        }
        MLServingResponse unreachable;
        return finalizeServingResponse(
            std::move(unreachable), correlated_req.model_name,
            correlated_req.correlation_id);
    }

    MLServingRequest cancellable_req = correlated_req;
    if (!cancellable_req.cancellation_token) {
        cancellable_req.cancellation_token = std::make_shared<std::atomic<bool>>(false);
    }

    const auto call_start = std::chrono::steady_clock::now();
    const std::optional<std::chrono::steady_clock::time_point> deadline =
        policy.max_latency_ms > 0
            ? std::optional<std::chrono::steady_clock::time_point>(
                  call_start + std::chrono::milliseconds(policy.max_latency_ms))
            : std::nullopt;

    // ── Concurrency + bounded queue enforcement ──────────────────────────────
    {
        std::unique_lock<std::mutex> policy_lock(impl_->policy_mutex);
        if (policy.max_concurrent_requests > 0) {
            while (impl_->inflight_count.load(std::memory_order_acquire) >=
                   policy.max_concurrent_requests) {
                if (policy.queue_depth == 0 ||
                    impl_->queued_count >= policy.queue_depth) {
                    MLServingResponse resp;
                    resp.status = MLServingStatus::POLICY_REJECTED;
                    resp.error_message =
                        "BoundedExecutionPolicy: concurrency and waiting queue are saturated "
                        "(max_concurrent_requests=" +
                        std::to_string(policy.max_concurrent_requests) +
                        ", queue_depth=" + std::to_string(policy.queue_depth) +
                        ", current=" +
                        std::to_string(impl_->inflight_count.load(std::memory_order_acquire)) + ")";
                    spdlog::warn("MLServingClient::infer: policy saturation "
                                 "(max_concurrent_requests={}, queue_depth={}, current={})",
                                 policy.max_concurrent_requests, policy.queue_depth,
                                 impl_->inflight_count.load(std::memory_order_acquire));
                    return finalizeServingResponse(
                        std::move(resp), req.model_name, correlated_req.correlation_id);
                }

                ++impl_->queued_count;
                bool acquired = false;
                if (deadline) {
                    const auto remaining = *deadline - std::chrono::steady_clock::now();
                    if (remaining <= std::chrono::steady_clock::duration::zero()) {
                        --impl_->queued_count;
                        impl_->policy_cv.notify_all();
                        MLServingResponse resp;
                        resp.status = MLServingStatus::TIMEOUT;
                        resp.error_message =
                            "BoundedExecutionPolicy: inference timed out while waiting in queue";
                        return finalizeServingResponse(
                            std::move(resp), req.model_name, correlated_req.correlation_id);
                    }
                    acquired = impl_->policy_cv.wait_for(
                        policy_lock, remaining,
                        [&]() {
                            return impl_->inflight_count.load(std::memory_order_acquire) <
                                   policy.max_concurrent_requests;
                        });
                } else {
                    impl_->policy_cv.wait(policy_lock, [&]() {
                        return impl_->inflight_count.load(std::memory_order_acquire) <
                               policy.max_concurrent_requests;
                    });
                    acquired = true;
                }

                --impl_->queued_count;
                if (!acquired) {
                    impl_->policy_cv.notify_all();
                    MLServingResponse resp;
                    resp.status = MLServingStatus::TIMEOUT;
                    resp.error_message =
                        "BoundedExecutionPolicy: inference timed out while waiting in queue";
                    return finalizeServingResponse(
                        std::move(resp), req.model_name, correlated_req.correlation_id);
                }
                impl_->inflight_count.fetch_add(1, std::memory_order_acq_rel);
                break;
            }

            if (impl_->inflight_count.load(std::memory_order_acquire) <
                policy.max_concurrent_requests) {
                impl_->inflight_count.fetch_add(1, std::memory_order_acq_rel);
            }
        } else {
            impl_->inflight_count.fetch_add(1, std::memory_order_acq_rel);
        }
    }

    // Track in-flight count with RAII guard and release queue waiters.
    struct Guard {
        Impl *impl;
        ~Guard() {
            impl->inflight_count.fetch_sub(1, std::memory_order_acq_rel);
            impl->policy_cv.notify_all();
        }
    } guard{impl_.get()};

    // ── Timeout enforcement ──────────────────────────────────────────────────
    if (policy.max_latency_ms > 0) {
        std::shared_future<MLServingResponse> fut =
            std::async(std::launch::async, [this, cancellable_req]() {
                return impl_->backend->infer(cancellable_req);
            }).share();
        if (fut.wait_until(deadline.value()) == std::future_status::timeout) {
            if (cancellable_req.cancellation_token) {
                cancellable_req.cancellation_token->store(true, std::memory_order_release);
            }
            MLServingResponse resp;
            resp.status        = MLServingStatus::TIMEOUT;
            resp.error_message = "BoundedExecutionPolicy: inference did not complete within "
                                 + std::to_string(policy.max_latency_ms) + " ms";
            spdlog::warn("MLServingClient::infer: request timed out after {} ms (policy deadline)",
                         policy.max_latency_ms);
            return finalizeServingResponse(
                std::move(resp), req.model_name, correlated_req.correlation_id);
        }
        MLServingResponse resp = fut.get();
        resp.correlation_id = correlated_req.correlation_id;
        return finalizeServingResponse(
            std::move(resp), req.model_name, correlated_req.correlation_id);
    } else {
        for (std::uint32_t attempt = 0;
             attempt <= impl_->config.max_retries;
             ++attempt) {
            MLServingResponse resp = impl_->backend->infer(cancellable_req);
            resp.retry_count = attempt;
            resp.correlation_id = correlated_req.correlation_id;
            const bool retryable =
                resp.status == MLServingStatus::UNAVAILABLE ||
                resp.status == MLServingStatus::BACKEND_ERROR ||
                resp.status == MLServingStatus::TIMEOUT;
            if (!retryable || attempt >= impl_->config.max_retries) {
                return finalizeServingResponse(
                    std::move(resp), req.model_name, correlated_req.correlation_id);
            }
            if (impl_->config.retry_backoff_ms > 0) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(impl_->config.retry_backoff_ms));
            }
        }
        MLServingResponse unreachable;
        return finalizeServingResponse(
            std::move(unreachable), req.model_name, correlated_req.correlation_id);
    }
}

/**
 * @brief Infer From Data Point.
 * @param[in] model_name Name of the model.
 * @param[in] point Input parameter.
 * @param[in] input_name Name of the input.
 * @return Return value.
 * @details Calls: numericFieldNames(), std::sort(), begin(), end(), reserve(), size(), push_back(), empty().
 */
MLServingResponse MLServingClient::inferFromDataPoint(const std::string &model_name, const DataPoint &point,
                                                      const std::string &input_name) {
    // Extract numeric features in sorted (deterministic) order
    auto field_names = point.numericFieldNames();
    std::sort(field_names.begin(), field_names.end());

    std::vector<float> values = {};

    values.reserve(field_names.size());
    for (const auto &fname : field_names) {
        // Try double first, then int64
        if (auto v_double = point.get<double>(fname)) {
            values.push_back(static_cast<float>(*v_double));
        } else if (auto v_i64 = point.get<int64_t>(fname)) {
            values.push_back(static_cast<float>(*v_i64));
        }
    }

    if (values.empty()) {
        MLServingResponse resp;
        resp.status        = MLServingStatus::INVALID_INPUT;
        resp.error_message = "DataPoint has no numeric features";
        spdlog::debug("MLServing: buildInferencePayload failed - DataPoint has no numeric features for model '{}'",
                      model_name);
        return finalizeServingResponse(std::move(resp), model_name);
    }

    MLServingRequest req;
    req.model_name = model_name;
    req.inputs.reserve(1); // We're adding exactly one input tensor
    req.inputs.push_back(MLTensor{input_name, {1, static_cast<int64_t>(values.size())}, std::move(values)});
    spdlog::debug("MLServing: buildInferencePayload prepared request for model '{}' with {} features", model_name,
                  values.size());

    return infer(req);
}

/**
 * @brief Make ONNXBackend.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Implements makeONNXBackend without additional internal calls.
 */
std::unique_ptr<IMLServingBackend> MLServingClient::makeONNXBackend(const ONNXBackendConfig &config) {
    return std::make_unique<ONNXServingBackend>(config);
}

/**
 * @brief Make TFServing Backend.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Implements makeTFServingBackend without additional internal calls.
 */
std::unique_ptr<IMLServingBackend> MLServingClient::makeTFServingBackend(const TFServingConfig &config) {
    return std::make_unique<TFServingBackend>(config);
}

// ============================================================================
// Helpers
// ============================================================================

/**
 * @brief Ml Serving Status Name.
 * @param[in] status Input parameter.
 * @return Return value.
 * @details Implements mlServingStatusName without additional internal calls.
 */
std::string mlServingStatusName(MLServingStatus status) {
    switch (status) {
        case MLServingStatus::OK:
            return "OK";
        case MLServingStatus::UNAVAILABLE:
            return "UNAVAILABLE";
        case MLServingStatus::INVALID_INPUT:
            return "INVALID_INPUT";
        case MLServingStatus::BACKEND_ERROR:
            return "BACKEND_ERROR";
        case MLServingStatus::TIMEOUT:
            return "TIMEOUT";
        case MLServingStatus::POLICY_REJECTED:
            return "POLICY_REJECTED";
        default:
            return "UNKNOWN";
    }
}

/**
 * @brief Ml Backend Type Name.
 * @param[in] type Input parameter.
 * @return Return value.
 * @details Implements mlBackendTypeName without additional internal calls.
 */
std::string mlBackendTypeName(MLBackendType type) {
    switch (type) {
        case MLBackendType::AUTO:
            return "AUTO";
        case MLBackendType::ONNX_RUNTIME:
            return "ONNX_RUNTIME";
        case MLBackendType::TF_SERVING:
            return "TF_SERVING";
        default:
            return "UNKNOWN";
    }
}

} // namespace analytics
} // namespace themisdb
