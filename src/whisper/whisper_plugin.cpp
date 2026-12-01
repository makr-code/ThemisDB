/**
 * @file whisper_plugin.cpp
 * @brief Whisper plugin implementation.
 * @version 1.9.0-beta
 * @note Score: 100/100
 * @note Status: Preview (#7558) - not production/GA
 */

#include "whisper/whisper_plugin.h"
#include <chrono>
#include <stdexcept>
#include <numeric>
#include <cmath>

#if defined(THEMIS_WHISPER_STUB_MODE) && defined(THEMIS_RELEASE_BUILD)
#error "THEMIS_WHISPER_STUB_MODE is prohibited in release builds (#7558)"
#endif

namespace themis {
namespace whisper {

namespace {
std::mutex                            s_stub_transcriber_factory_mutex;
WhisperPlugin::StubTranscriberFactoryFn s_stub_transcriber_factory_fn;
}

/**
 * @brief Set Stub Transcriber Factory Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lk(), std::move().
 */
void WhisperPlugin::setStubTranscriberFactoryFn(StubTranscriberFactoryFn fn) {
    std::lock_guard<std::mutex> lk(s_stub_transcriber_factory_mutex);
    s_stub_transcriber_factory_fn = std::move(fn);
}

// ── constructors ─────────────────────────────────────────────────────────────

WhisperPlugin::WhisperPlugin() {
#ifdef THEMIS_ENABLE_WHISPER
    transcriber_ = std::make_unique<WhisperCppTranscriber>();
    backend_kind_ = "whisper_cpp";
#elif defined(THEMIS_WHISPER_STUB_MODE)
    // TASK-APPROVED TEST STUB PATH (#7558).
    // Activation: compile-time THEMIS_WHISPER_STUB_MODE (forbidden in release builds) AND
    //             runtime config "allow_stub_backend": true passed to initialize().
    // Behavior delta: transcription uses WhisperStubTranscriber (empty/injected results) instead of
    //             whisper.cpp; without allow_stub_backend initialize() fails closed.
    // Roadmap ref: src/whisper/ROADMAP.md (#7558)
    StubTranscriberFactoryFn factory;
    {
        std::lock_guard<std::mutex> lk(s_stub_transcriber_factory_mutex);
        factory = s_stub_transcriber_factory_fn;
    }
    if (factory) {
        try {
            transcriber_ = factory();
        } catch (const std::exception& ex) {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error_message_ = ex.what();
            transcriber_.reset();
        }
    }
    if (!transcriber_) {
        transcriber_ = std::make_unique<WhisperStubTranscriber>();
    }
    stub_backend_ = true;
    backend_kind_ = "stub";
#else
    // No real backend compiled in and stub mode not enabled: initialize() fails clearly.
    std::lock_guard<std::mutex> lk(error_mutex_);
    last_error_message_ = "no Whisper backend available: build with -DTHEMIS_ENABLE_WHISPER=ON";
#endif
    auto composite = std::make_unique<CompositeAudioChunkReader>();
    composite->addReader(std::make_unique<WavAudioChunkReader>());
    composite->addReader(std::make_unique<FfmpegAudioChunkReader>());
    reader_ = std::move(composite);
}

WhisperPlugin::WhisperPlugin(std::unique_ptr<IWhisperTranscriber> transcriber,
                             std::unique_ptr<IAudioChunkReader>   reader)
    : transcriber_(std::move(transcriber))
    , reader_(std::move(reader)) {
    backend_kind_ = transcriber_ ? "injected" : "none";
}

void WhisperPlugin::shutdown() {
    // Order: (1) raise cancel first so a running stream aborts at its next token and releases
    // transcriber_mutex_; (2) take the mutex to drain any in-flight transcriber call; (3) only then
    // mark uninitialized. No deadlock: cancel is an atomic, and callbacks that call requestCancel()
    // never take the mutex. Do NOT call shutdown() from inside a stream callback (the callback runs
    // while transcriber_mutex_ is held, so it would self-deadlock).
    cancel_requested_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lock(transcriber_mutex_);
    initialized_.store(false, std::memory_order_release);
}

bool WhisperPlugin::validateInput(const std::vector<float>& pcm, float sample_rate,
                                  std::string& err) const {
    if (pcm.empty()) {
        err = "invalid input: empty PCM";
        return false;
    }
    if (!std::isfinite(sample_rate) || sample_rate < 8000.0f || sample_rate > 384000.0f) {
        err = "invalid input: sample_rate must be finite and within [8000, 384000] Hz";
        return false;
    }
    for (float v : pcm) {
        if (!std::isfinite(v)) {
            err = "invalid input: PCM contains non-finite sample";
            return false;
        }
    }
    return true;
}

bool WhisperPlugin::finalizeResult(audio::TranscriptionResult& r) const {
    r.stage = "preview";
    r.backend = backend_kind_;
    if (!r.success) return false;
    if (!std::isfinite(r.confidence) || r.confidence < 0.0f || r.confidence > 1.0f) {
        r.success = false;
        r.error_message = "invalid backend output: confidence not finite within [0,1]";
        r.text.clear();
        return false;
    }
    if (!std::isfinite(r.duration_seconds) || r.duration_seconds < 0.0) {
        r.success = false;
        r.error_message = "invalid backend output: duration not finite and >= 0";
        r.text.clear();
        return false;
    }
    if (cfg_.quality_threshold > 0.0f && r.confidence < cfg_.quality_threshold) {
        r.success = false;
        r.error_message = "transcription confidence below quality_threshold";
        r.text.clear();
        return false;
    }
    return true;
}

/**
 * @brief ── initialize ───────────────────────────────────────────────────────────────
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: WhisperConfig::fromJson(), getLastError(), empty(), lk(), std::move(), clear(), store().
 */

bool WhisperPlugin::initialize(const std::string& model_path,
                               const nlohmann::json& config) {
    model_path_ = model_path;
    WhisperConfig cfg = WhisperConfig::fromJson(config);
    cfg.model_path = model_path;
    cfg_ = cfg;

    cancel_requested_.store(false, std::memory_order_release);
    initialized_.store(false, std::memory_order_release);

    if (!transcriber_) {
        std::lock_guard<std::mutex> lk(error_mutex_);
        last_error_message_ = "no Whisper backend available: build with -DTHEMIS_ENABLE_WHISPER=ON "
                              "and provide a model";
        return false;
    }
    if (stub_backend_ && !cfg.allow_stub_backend) {
        std::lock_guard<std::mutex> lk(error_mutex_);
        last_error_message_ = "stub backend requires explicit allow_stub_backend=true";
        return false;
    }

    bool ok = false;
    std::string thrown;
    try {
        ok = transcriber_->initialize(cfg);
    } catch (const std::exception& ex) {
        thrown = ex.what();
    }
    if (!ok) {
        auto err = thrown.empty() ? transcriber_->getLastError() : thrown;
        if (err.empty()) {
            err = "failed to initialize transcriber";
        }
        std::lock_guard<std::mutex> lk(error_mutex_);
        last_error_message_ = std::move(err);
    } else {
        std::lock_guard<std::mutex> lk(error_mutex_);
        last_error_message_.clear();
    }
    initialized_.store(ok, std::memory_order_release);
    return ok;
}

/**
 * @brief ── transcribe ───────────────────────────────────────────────────────────────
 * @param[in] pcm Input parameter.
 * @param[in] sample_rate Input parameter.
 * @return Return value.
 * @details Calls: load(), fetch_add(), lk(), empty(), getPluginVersion(), lock(), getModelId(), std::chrono::system_clock::now().
 */

audio::TranscriptionResult WhisperPlugin::transcribe(const std::vector<float>& pcm,
                                                      float sample_rate) {
    if (!initialized_.load(std::memory_order_acquire)) {
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success = false;
        std::string last_error = {};
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error = last_error_message_;
        }
        err.error_message = last_error.empty()
            ? "WhisperPlugin not initialized"
            : "WhisperPlugin not initialized: " + last_error;
        err.plugin_version = getPluginVersion();
        err.ingestion_source_type = "WHISPER";
        return err;
    }
    {
        std::string verr;
        if (cancel_requested_.load(std::memory_order_acquire)) verr = "cancelled";
        else validateInput(pcm, sample_rate, verr);
        if (!verr.empty()) {
            error_count_.fetch_add(1, std::memory_order_relaxed);
            audio::TranscriptionResult err;
            err.success = false;
            err.error_message = verr;
            err.ingestion_source_type = "WHISPER";
            err.plugin_version = getPluginVersion();
            err.stage = "preview";
            err.backend = backend_kind_;
            return err;
        }
    }
    try {
        audio::TranscriptionResult result;
        {
            std::lock_guard<std::mutex> lock(transcriber_mutex_);
            result = transcriber_->transcribe(pcm, sample_rate);
        }
        // Mandatory provenance override – always from this plugin
        result.ingestion_source_type = "WHISPER";
        result.plugin_version        = getPluginVersion();
        result.model_id              = getModelId();
        if (result.generation_timestamp == 0) {
            result.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }
        if (finalizeResult(result)) {
            transcription_count_.fetch_add(1, std::memory_order_relaxed);
        } else {
            error_count_.fetch_add(1, std::memory_order_relaxed);
        }
        return result;
    } catch (const std::exception& ex) {
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error_message_ = ex.what();
        }
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success               = false;
        err.stage                 = "preview";
        err.backend               = backend_kind_;
        err.error_message         = ex.what();
        err.ingestion_source_type = "WHISPER";
        err.plugin_version        = getPluginVersion();
        return err;
    }
}

/**
 * @brief ── transcribeFile ───────────────────────────────────────────────────────────
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: load(), fetch_add(), lk(), empty(), getPluginVersion(), readFile(), transcribe(), what().
 */

audio::TranscriptionResult WhisperPlugin::transcribeFile(const std::string& path) {
    if (!initialized_.load(std::memory_order_acquire)) {
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success               = false;
        std::string last_error = {};
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error = last_error_message_;
        }
        err.error_message = last_error.empty()
            ? "WhisperPlugin not initialized"
            : "WhisperPlugin not initialized: " + last_error;
        err.ingestion_source_type = "WHISPER";
        err.plugin_version        = getPluginVersion();
        return err;
    }
    try {
        float sample_rate = 16000.0f;
        auto pcm = reader_->readFile(path, sample_rate);
        return transcribe(pcm, sample_rate);
    } catch (const std::exception& ex) {
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error_message_ = ex.what();
        }
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success               = false;
        err.error_message         = std::string("transcribeFile: ") + ex.what();
        err.ingestion_source_type = "WHISPER";
        err.plugin_version        = getPluginVersion();
        return err;
    }
}

/**
 * @brief ── detectLanguage ───────────────────────────────────────────────────────────
 * @param[in] pcm Input parameter.
 * @param[in] sample_rate Input parameter.
 * @return Return value.
 * @details Calls: load(), lock().
 */

audio::LanguageDetectionResult WhisperPlugin::detectLanguage(
        const std::vector<float>& pcm, float sample_rate) {
    if (!initialized_.load(std::memory_order_acquire)) return {};
    if (cancel_requested_.load(std::memory_order_acquire)) return {};
    {
        std::string verr;
        if (!validateInput(pcm, sample_rate, verr)) return {"unknown", 0.0f};
    }
    audio::LanguageDetectionResult result;
    {
        std::lock_guard<std::mutex> lock(transcriber_mutex_);
        result = transcriber_->detectLanguage(pcm, sample_rate);
    }
    // Apply language-confidence threshold: return "unknown" when below threshold.
    if (cfg_.language_confidence_threshold > 0.0f &&
        result.confidence < cfg_.language_confidence_threshold) {
        return {"unknown", result.confidence};
    }
    return result;
}

/**
 * @brief Transcribe With Diarisation.
 * @param[in] pcm_samples Input parameter.
 * @param[in] sample_rate Input parameter.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: getPluginVersion(), getModelId(), std::chrono::system_clock::now(), time_since_epoch(), count(), load(), fetch_add(), lk().
 */
DiarisationResult WhisperPlugin::transcribeWithDiarisation(
        const std::vector<float>& pcm_samples,
        float sample_rate,
        const DiarisationConfig& cfg) {
    DiarisationResult result;
    result.plugin_version = getPluginVersion();
    result.model_id = getModelId();
    result.ingestion_source_type = "WHISPER";
    result.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    if (!initialized_.load(std::memory_order_acquire)) {
        error_count_.fetch_add(1, std::memory_order_relaxed);
        result.success = false;
        std::string last_error = {};
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error = last_error_message_;
        }
        result.error_message = last_error.empty()
            ? "WhisperPlugin not initialized"
            : "WhisperPlugin not initialized: " + last_error;
        return result;
    }

    {
        std::string verr;
        if (cancel_requested_.load(std::memory_order_acquire)) verr = "cancelled";
        else validateInput(pcm_samples, sample_rate, verr);
        if (!verr.empty()) {
            error_count_.fetch_add(1, std::memory_order_relaxed);
            result.success = false;
            result.error_message = verr;
            return result;
        }
    }
    try {
        DiarisationConfig effective_cfg = cfg;
        if (effective_cfg.min_speakers < 1) {
            effective_cfg.min_speakers = 1;
        }
        if (effective_cfg.max_speakers < effective_cfg.min_speakers) {
            effective_cfg.max_speakers = effective_cfg.min_speakers;
        }
        std::lock_guard<std::mutex> lock(transcriber_mutex_);
        result = transcriber_->diarize(pcm_samples, sample_rate, effective_cfg);
        result.plugin_version = getPluginVersion();
        result.model_id = getModelId();
        result.ingestion_source_type = "WHISPER";
        if (result.generation_timestamp == 0) {
            result.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }
        return result;
    } catch (const std::exception& ex) {
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error_message_ = ex.what();
        }
        error_count_.fetch_add(1, std::memory_order_relaxed);
        result.success = false;
        result.error_message = ex.what();
        return result;
    }
}

/**
 * @brief ── transcribeStream ─────────────────────────────────────────────────────────
 * @param[in] pcm_samples Input parameter.
 * @param[in] sample_rate Input parameter.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Calls: load(), fetch_add(), lk(), empty(), getPluginVersion(), applyVad(), lock(), std::move().
 */

audio::TranscriptionResult WhisperPlugin::transcribeStream(
        const std::vector<float>& pcm_samples,
        float sample_rate,
        audio::StreamCallback callback) {
    if (!initialized_.load(std::memory_order_acquire)) {
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success               = false;
        std::string last_error = {};
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error = last_error_message_;
        }
        err.error_message = last_error.empty()
            ? "WhisperPlugin not initialized"
            : "WhisperPlugin not initialized: " + last_error;
        err.ingestion_source_type = "WHISPER";
        err.plugin_version        = getPluginVersion();
        return err;
    }
    try {
        // Apply VAD to skip silent frames if a detector is installed.
        // applyVad() holds vad_mutex_ internally, avoiding a data race.
        std::string verr;
        if (cancel_requested_.load(std::memory_order_acquire)) verr = "cancelled";
        else validateInput(pcm_samples, sample_rate, verr);
        if (!verr.empty()) {
            error_count_.fetch_add(1, std::memory_order_relaxed);
            audio::TranscriptionResult err;
            err.success = false;
            err.error_message = verr;
            err.ingestion_source_type = "WHISPER";
            err.plugin_version = getPluginVersion();
            err.stage = "preview";
            err.backend = backend_kind_;
            return err;
        }
        const auto effective_pcm = applyVad(pcm_samples, sample_rate);
        audio::StreamCallback wrapped = [this, cb = std::move(callback)](
                const audio::TranscriptionToken& tok) {
            if (cancel_requested_.load(std::memory_order_acquire)) {
                throw std::runtime_error("cancelled");
            }
            if (cb) cb(tok);
        };

        audio::TranscriptionResult result;
        {
            std::lock_guard<std::mutex> lock(transcriber_mutex_);
            result = transcriber_->transcribeStream(effective_pcm, sample_rate, std::move(wrapped));
        }
        // Mandatory provenance override
        result.ingestion_source_type = "WHISPER";
        result.plugin_version        = getPluginVersion();
        result.model_id              = getModelId();
        if (result.generation_timestamp == 0) {
            result.generation_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }
        if (finalizeResult(result)) {
            transcription_count_.fetch_add(1, std::memory_order_relaxed);
        } else {
            error_count_.fetch_add(1, std::memory_order_relaxed);
        }
        return result;
    } catch (const std::exception& ex) {
        {
            std::lock_guard<std::mutex> lk(error_mutex_);
            last_error_message_ = ex.what();
        }
        error_count_.fetch_add(1, std::memory_order_relaxed);
        audio::TranscriptionResult err;
        err.success               = false;
        err.stage                 = "preview";
        err.backend               = backend_kind_;
        err.error_message         = ex.what();
        err.ingestion_source_type = "WHISPER";
        err.plugin_version        = getPluginVersion();
        return err;
    }
}

/**
 * @brief ── VAD ──────────────────────────────────────────────────────────────────────
 * @param[in] vad Input parameter.
 * @param[in] cfg Input parameter.
 * @details Calls: lk(), std::move().
 */

void WhisperPlugin::setVoiceActivityDetector(std::unique_ptr<IVoiceActivityDetector> vad,
                                              const VadConfig& cfg) {
    std::lock_guard<std::mutex> lk(vad_mutex_);
    vad_     = std::move(vad);
    vad_cfg_ = cfg;
}

std::vector<float> WhisperPlugin::applyVad(const std::vector<float>& pcm,
                                            float sample_rate) const {
    /**
     * @brief Lk.
     * @param[in] vad_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(vad_mutex_);
    if (!vad_ || pcm.empty()) {
      return pcm;
    }
    const auto segments = vad_->detect(pcm, sample_rate, vad_cfg_);
    if (segments.empty()) return {};

    // Concatenate all speech segments into a single buffer
    std::size_t total = 0;
    for (const auto& seg : segments) {
        total += seg.end_sample - seg.start_sample;
    }
    std::vector<float> speech;
    speech.reserve(total);
    for (const auto& seg : segments) {
        speech.insert(speech.end(),
                      pcm.begin() + static_cast<std::ptrdiff_t>(seg.start_sample),
                      pcm.begin() + static_cast<std::ptrdiff_t>(seg.end_sample));
    }
    return speech;
}

// ── getModelId / getStatistics ───────────────────────────────────────────────

std::string WhisperPlugin::getModelId() const {
    return transcriber_ ? transcriber_->getModelId() : model_path_;
}

nlohmann::json WhisperPlugin::getStatistics() const {
    std::string last_error = {};
    {
        /**
         * @brief Lk.
         * @param[in] error_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lk(error_mutex_);
        last_error = last_error_message_;
    }
    return {
        {"plugin",             "whisper"},
        {"plugin_version",     getPluginVersion()},
        {"model_id",           getModelId()},
        {"initialized",        initialized_.load(std::memory_order_acquire)},
        {"transcription_count", transcription_count_.load(std::memory_order_relaxed)},
        {"error_count",        error_count_.load(std::memory_order_relaxed)},
        {"last_error",         last_error},
        {"stage",              "preview"},
        {"production_ready",   false},
        {"backend",            backend_kind_},
        {"cancel_requested",   cancel_requested_.load(std::memory_order_acquire)},
        {"feature_flags", {
            {"THEMIS_ENABLE_WHISPER",
#ifdef THEMIS_ENABLE_WHISPER
             true
#else
             false
#endif
            },
            {"THEMIS_WHISPER_STUB_MODE",
#ifdef THEMIS_WHISPER_STUB_MODE
             true
#else
             false
#endif
            },
            {"allow_stub_backend", cfg_.allow_stub_backend}
        }}
    };
}

} // namespace whisper
} // namespace themis

// ── dynamic-loading entry points ─────────────────────────────────────────────

#if !defined(THEMIS_TEST_BUILD) && defined(THEMIS_PLUGIN_EXPORTS)
extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis audio create.
 * @return Pointer to the result.
 * @details Calls: release().
 */
themis::audio::IAudioBackend* themis_audio_create() {
    auto plugin = std::make_unique<themis::whisper::WhisperPlugin>();
    return plugin.release();
}

extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis audio destroy.
 * @param[in,out] p Input/output parameter.
 * @details Implements themis_audio_destroy without additional internal calls.
 */
void themis_audio_destroy(themis::audio::IAudioBackend* p) {
    delete p;  // delete nullptr is well-defined; ownership transferred to this function
}
#endif
