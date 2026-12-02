/**
 * @file whisper_plugin.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.9.0-beta
 * @note Maturity: PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include "plugins/audio_backend_interface.h"
#include "whisper/whisper_config.h"
#include "whisper/whisper_transcriber.h"
#include "whisper/audio_chunk_reader.h"
#include "whisper/voice_activity_detector.h"
#include <memory>
#include <atomic>
#include <mutex>
#include <nlohmann/json.hpp>

namespace themis {
namespace whisper {

/**
 * @brief Top-level audio-transcription plugin that implements IAudioBackend.
 *
 * Wires together:
 *  - IWhisperTranscriber  (model inference, injected or created from type)
 *  - IAudioChunkReader    (file I/O, injected or defaults to CompositeAudioChunkReader)
 *
 * Maturity: PREVIEW (#7558) - not a production/GA claim.
 *
 * The default constructor selects WhisperCppTranscriber when
 * THEMIS_ENABLE_WHISPER is defined. Otherwise no backend is created and
 * initialize() fails clearly. The stub/test backend is only available when
 * compiled with THEMIS_WHISPER_STUB_MODE (forbidden in release builds) AND
 * enabled at runtime via config "allow_stub_backend": true.
 * The injection constructor is always available for focused tests.
 *
 * Thread-safety: transcribe(), transcribeFile(), and detectLanguage() are
 * individually thread-safe.  Concurrent calls serialize through
 * transcriber_mutex_ so that the underlying whisper_context* is never
 * accessed from two threads simultaneously.  Counters are std::atomic.
 */
class WhisperPlugin : public audio::IAudioBackend {
public:
    using StubTranscriberFactoryFn = std::function<std::unique_ptr<IWhisperTranscriber>()>;

    /** Default constructor – real backend only (stub only under THEMIS_WHISPER_STUB_MODE). */
    WhisperPlugin();

    /** Injection constructor for tests. */
    WhisperPlugin(std::unique_ptr<IWhisperTranscriber> transcriber,
                  std::unique_ptr<IAudioChunkReader>   reader);

    ~WhisperPlugin() override = default;

    // ── IAudioBackend ──────────────────────────────────────────────────────
    bool initialize(const std::string& model_path,
                    const nlohmann::json& config) override;

    bool isInitialized() const override { return initialized_.load(std::memory_order_acquire); }

    audio::TranscriptionResult transcribe(const std::vector<float>& pcm_samples,
                                          float sample_rate) override;

    audio::TranscriptionResult transcribeFile(const std::string& path) override;

    /**
     * @brief Transcribe with incremental token streaming.
     *
     * If a VAD is installed, silent segments are skipped before the PCM is
     * forwarded to the transcriber.  The @p callback is invoked once per
     * token emitted by the underlying transcriber.  Any exception thrown by
     * the callback aborts the stream and the returned result has
     * success=false.
     */
    audio::TranscriptionResult transcribeStream(
            const std::vector<float>& pcm_samples,
            float sample_rate,
            audio::StreamCallback callback) override;

    audio::LanguageDetectionResult detectLanguage(const std::vector<float>& pcm_samples,
                                                  float sample_rate) override;

    /**
     * @brief Transcribe and optionally attach speaker diarisation segments.
     *
     * Uses the transcriber's optional diarize() capability and always applies
     * plugin-side provenance fields on the returned result.
     */
    DiarisationResult transcribeWithDiarisation(const std::vector<float>& pcm_samples,
                                                float sample_rate,
                                                const DiarisationConfig& cfg);

    /**
     * @brief Request cooperative cancellation.
     *
     * Purpose: abort in-flight streaming and reject new work.
     * Behavior: sets an atomic flag only; never blocks and never takes a lock, so it is safe to
     * call from any thread, including from inside a stream callback. A running transcribeStream()
     * aborts at its next emitted token and returns success=false, error_message="cancelled".
     * transcribe()/transcribeStream()/transcribeWithDiarisation() started afterwards fail with
     * "cancelled"; detectLanguage() returns an empty result. Cancellation is cooperative: a
     * backend call that emits no tokens (e.g. a bulk whisper.cpp inference) is not interrupted
     * and runs to completion. The flag is cleared by the next initialize().
     * @return void (no failure mode).
     */
    void requestCancel() { cancel_requested_.store(true, std::memory_order_release); }

    /** @brief True if requestCancel()/shutdown() was called and initialize() has not reset it.
     *  Thread-safe, lock-free, non-blocking. */
    bool isCancelRequested() const { return cancel_requested_.load(std::memory_order_acquire); }

    /**
     * @brief Cancel outstanding work, drain in-flight calls, and mark the plugin uninitialized.
     *
     * Ordering: raises the cancel flag first, then acquires the transcriber mutex (waiting for any
     * running transcriber call to return), then clears the initialized flag. After return no
     * transcriber call is executing and isInitialized() is false; later calls fail with
     * "not initialized". Cooperative limitation: a running backend call is waited for, not
     * interrupted, so shutdown() may block for the duration of a non-streaming inference.
     * Thread-safe and idempotent. Must NOT be called from within a stream callback (the callback
     * runs under the transcriber mutex; use requestCancel() there). Re-enable with initialize().
     * @return void (no failure mode).
     */
    void shutdown();

    std::string getModelId() const override;
    std::string getPluginVersion() const override { return "2.3.0"; }
    nlohmann::json getStatistics() const override;

    static void setStubTranscriberFactoryFn(StubTranscriberFactoryFn fn);

    // ── VAD injection ──────────────────────────────────────────────────────
    /**
     * @brief Inject a custom Voice Activity Detector.
     *
     * If set, transcribeStream() (and transcribe() when vad_config is non-
     * default) uses the VAD to skip silent segments before inference.
     * Passing nullptr disables VAD.
     */
    void setVoiceActivityDetector(std::unique_ptr<IVoiceActivityDetector> vad,
                                  const VadConfig& cfg = {});

private:
    // Applies VAD: returns only speech samples if a VAD is installed, otherwise pcm unchanged.
    std::vector<float> applyVad(const std::vector<float>& pcm, float sample_rate) const;

    std::unique_ptr<IWhisperTranscriber> transcriber_;
    std::unique_ptr<IAudioChunkReader>   reader_;
    std::unique_ptr<IVoiceActivityDetector> vad_;
    VadConfig vad_cfg_;
    std::atomic<bool>     initialized_{false};
    std::atomic<bool>     cancel_requested_{false};  ///< cooperative cancel flag; cleared by initialize()
    bool                  stub_backend_ = false;   ///< default ctor selected the test-only stub
    /// Backend identity advertised in results/statistics: whisper_cpp | stub (test-only) |
    /// injected (test constructor) | none (no backend; initialize() fails).
    std::string           backend_kind_ = "none";
    /// Validates PCM (non-empty, all samples finite) and sample rate (finite, 8000..384000 Hz).
    /// @param[out] err human-readable reason on failure. @return true when input is acceptable.
    bool validateInput(const std::vector<float>& pcm, float sample_rate, std::string& err) const;
    /// Stamps stage="preview" and backend metadata, validates output (confidence in [0,1],
    /// duration finite and >= 0) and applies quality_threshold. On violation converts the result to
    /// success=false with an error_message and cleared text. @return true iff result is accepted.
    bool finalizeResult(audio::TranscriptionResult& result) const;
    std::atomic<uint64_t> transcription_count_{0};
    std::atomic<uint64_t> error_count_{0};
    std::string model_path_;
    WhisperConfig cfg_;                         ///< config snapshot from initialize()
    std::string last_error_message_ = {};
    mutable std::mutex transcriber_mutex_;      ///< serializes transcriber calls
    mutable std::mutex vad_mutex_;              ///< guards vad_ and vad_cfg_ for thread-safe swap
    mutable std::mutex error_mutex_;            ///< guards last_error_message_
};

} // namespace whisper
} // namespace themis

// Export symbols for dynamic loading
THEMIS_AUDIO_PLUGIN();
