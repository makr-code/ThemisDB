---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Whisper Plugin — Architecture Guide

<!-- Status: current | validated: 2026-10-31 | Primary: src/whisper/ -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

**Version:** 1.0
**Last Updated:** 2026-11-30
**Module Path:** `src/whisper/`

---

## 1. Overview

The Whisper plugin integrates [whisper.cpp](https://github.com/ggerganov/whisper.cpp) into
ThemisDB's plugin system as an `IAudioBackend`. It converts raw WAV audio into text
transcriptions enriched with mandatory provenance metadata. The plugin is structured around
three orthogonal concerns:

1. **Audio ingestion** — `WavAudioChunkReader` reads RIFF/WAV without an external audio library;
   `FfmpegAudioChunkReader` invokes the `ffmpeg` executable for supported extensions;
   the default `CompositeAudioChunkReader` tries WAV before FFmpeg.
2. **Inference** — `IWhisperTranscriber` (strategy) decouples model execution from plugin lifecycle.
3. **Provenance** — successful `WhisperPlugin` results receive source, plugin-version, and
   generation-time stamps. Error results carry source/version fields; some early error paths do
   not set a generation timestamp.

---

## 2. Design Principles

- **Test substitution is not inference evidence** — `WhisperStubTranscriber` is selected when whisper.cpp is not enabled.
  It returns an empty transcript (`language="unknown"`, confidence `0`); the result type defaults
  to `success=true`. This is an observed gap, not an approved production transcription path.
- **Injection-friendly** — the `WhisperPlugin` constructor accepts injected transcriber and reader
  dependencies, enabling unit testing without model files.
- **Plugin-owned provenance** — `WhisperPlugin` applies source/version fields to results and sets
  generation timestamps on successful results; some error results do not have a timestamp.
- **Zero external dependencies for ingestion** — `WavAudioChunkReader` requires only `<fstream>`
  and `<cstring>`.

## Provider / consumer boundary

- **Provides:** [`WhisperPlugin`](../../include/whisper/whisper_plugin.h)
  implements typed PCM/file/stream transcription. Its
  [adapter and registrar](whisper_plugin_registrar.cpp) expose PluginManager
  helpers; their existence does not establish a server or voice caller.
- **Consumes:** The plugin owns an injected transcriber and reader, or selects
  whisper.cpp/stub and a WAV/FFmpeg composite by default.
  [CMake](CMakeLists.txt) builds real inference only with the option and
  library; the [bridge test](../../tests/whisper/test_whisper_stub_transcribe_bridge.cpp)
  injects a stub, not a real model. The local static target does not list the
  registrar source.
- **Contract:** Transcriber calls serialize, while VAD has a separate lock;
  initialization itself is not covered by the transcriber lock. Adapter
  shutdown replaces its owned plugin, so callers must not retain its old
  instance. Errors are structured for the documented standard-exception
  paths; a stub may return an empty successful transcript. Model digest
  checking, decoder execution and native plugin admission/isolation do not
  establish signer trust or caller authorization.
- **Target:** Direct typed composition, not a universal base; see
  [ROADMAP.md](ROADMAP.md) for model-backed tests, bounded decoder behavior
  and initialization/lifecycle concurrency.

---

## 3. Component Diagram

```
┌────────────────────────────────────────────────────────────┐
│  IAudioBackend  (include/plugins/audio_backend_interface.h) │
└───────────────────────────┬────────────────────────────────┘
                            │ implements
                ┌───────────▼──────────────┐
                │      WhisperPlugin       │
                │  ┌───────────────────┐   │
                │  │ IWhisperTranscriber│   │  ← strategy
                │  │  ┌─────────────┐  │   │
                │  │  │ CppTranscrib│  │   │  (whisper.cpp, optional)
                │  │  ├─────────────┤  │   │
                │  │  │ StubTranscr │  │   │  (always available)
                │  │  ├─────────────┤  │   │
                │  │  │ InMemoryTr. │  │   │  (test double)
                │  │  └─────────────┘  │   │
                │  └───────────────────┘   │
                │  ┌───────────────────┐   │
                │  │CompositeChunkRdr  │   │  ← dispatches by extension
                │  │  ┌─────────────┐  │   │
                │  │  │WavChunkRdr  │  │   │  (RIFF/WAV, no deps)
                │  │  ├─────────────┤  │   │
                │  │  │FfmpegChkRdr │  │   │  (MP3/OGG/FLAC, ffmpeg)
                │  │  └─────────────┘  │   │
                │  └───────────────────┘   │
                └──────────────────────────┘
                           │ registered via
         ┌─────────────────▼──────────────────┐
         │ WhisperPluginAdapter : IThemisPlugin │  ← PluginManager integration
         │ WhisperPluginRegistrar              │  ← hot-plug lifecycle
         └─────────────────────────────────────┘
```

---

## 4. Key Data Flows

### 4.1 `transcribeFile(path)`

```
WhisperPlugin::transcribeFile(path)
  ├─ CompositeAudioChunkReader::readFile(path) → mono float32 PCM + sample rate
  ├─ IWhisperTranscriber::transcribe(pcm, sample_rate) → text / language
  ├─ apply provenance stamps
  └─ return TranscriptionResult
```

For in-memory input, `transcribe(pcm, sample_rate)` skips the reader. `transcribeStream()` applies
VAD when configured and calls the transcriber's streaming interface; the default implementation
emits one token containing the completed transcript, and `WhisperCppTranscriber` does not override
it.

`transcribeWithDiarisation()` calls the optional transcriber method. The current whisper.cpp
implementation wraps the full transcript in one segment with one speaker ID; it does not perform
speaker separation. The base interface default returns an empty successful result.

### 4.2 Error Paths

| Condition | Behaviour |
|-----------|-----------|
| Plugin not initialised | `success=false`, `error_message="not initialized"` |
| File not found | `success=false`, `error_message=<filesystem error>` |
| Invalid WAV format | `success=false`, `error_message=<parse error>` |
| Transcriber throws `std::exception` | `success=false`, `error_message=<exception.what()>`; non-standard exceptions may propagate |
| All success paths | `success=true`, provenance stamps set |

### 4.3 Source-traced functional contracts (2026-11-30)

Review scope: level1, `module-behavior` / `api-contract`; documentation milestone
`DOC-WEEKLY-2026-49`. The following three flows describe repository-owned glue, not
vendor internals, deployed host wiring or executed native-model evidence.
Execution packets [WHISPER-FUNC-01–04](ROADMAP.md#source-traced-functional-packets)
refine the existing release waves.

**Flow A — file → decoded samples → native transcript.**
[`transcribeFile`](whisper_plugin.cpp) (lines 187–222) obtains one complete
`vector<float>` and a rate from
[`IAudioChunkReader::readFile`](../../include/whisper/audio_chunk_reader.h)
(lines 25–47); despite its name this is not a pull/chunk reader. The composite
selects the first extension match and propagates its failure, rather than trying
another reader after decode failure (`audio_chunk_reader.cpp:394–403`).

- [`WAV parsing`](audio_chunk_reader.cpp) (lines 92–210) reads the entire file,
  supports PCM16 or IEEE float32, averages channels and retains the declared rate.
  Channel count is checked, but sample rate is not bounded/validated; the parser
  clips a declared data length to available bytes and floors incomplete frames.
  The `fmt` read checks file availability, not that its declared chunk size is at
  least 16. RIFF size, byte rate/block alignment, non-finite float samples and
  short file reads are not validated. Malformed/truncated input can therefore
  become apparently valid partial PCM, rather than a decode error.
- [`FFmpeg decoding`](audio_chunk_reader.cpp) (lines 279–355) instead requests
  16 kHz mono `f32le`. It fully materializes output, capped at 500 MiB by
  [`kMaxOutputBytes`](../../include/whisper/audio_chunk_reader.h) (line 127);
  this bounds accepted raw bytes, not vector capacity, process memory or time.
  Every `fread` discards `n % sizeof(float)` bytes instead of carrying them to the
  next read. It reinterprets a character buffer as native floats rather than
  explicitly decoding aligned little-endian values. Nonzero decoder exit is
  rejected **only if no samples were collected**; an exit-zero empty decode is
  also returned. `ferror` is not checked. There is no deadline/cancellation;
  read and `pclose`, including cleanup after the output-limit exception, can wait.
  The `_popen(..., "r")` Windows branch retains POSIX quoting/redirection and
  text-mode pipe assumptions; platform-correct binary decode is not established.
- [`Native transcription`](whisper_transcriber.cpp) (lines 251–293) uses the rate
  only for `duration_seconds = samples / rate`. It neither converts nor rejects
  non-16-kHz PCM before `whisper_full(ctx, params, samples, count)`, whose call
  carries no rate. WAV/direct PCM and FFmpeg thus do not establish the same
  effective inference time base. Zero/non-finite rates and empty/non-finite PCM
  have no common admission guard. The native segment loop concatenates text;
  `TranscriptionResult` has no segment collection. Native timestamps are not
  extracted, and confidence is the constant `1.0`, not a calibrated score.

Source identity is also narrower than the ingestion use case: the plugin stamps
backend/version/time/model ID, but file path, utterance/chunk ID, original channel
count and original/normalized sample offsets do not survive into the result.
[`TranscriptionToken`](../../include/plugins/audio_backend_interface.h) (lines
33–62) adds millisecond offsets and an index, not source identity. Callers must
retain their own request association; no RocksDB write, storage-backed ingestion
or persisted transcript contract is established by this flow.

**Flow B — PCM → VAD → callback/final result.**
[`transcribeStream` / `applyVad`](whisper_plugin.cpp) (lines 319–414) are
synchronous: callbacks run inside the calling thread under `transcriber_mutex_`,
not on a module-owned worker as the public interface comment suggests.
Re-entering transcribe/detectLanguage/stream on the same plugin can deadlock.
Even without VAD, `applyVad` returns a copy of the complete PCM. With VAD it
concatenates sample ranges without validating range order, bounds or overlap,
and discards the original-offset mapping. All-silence still calls the transcriber
with empty PCM; it does not explicitly skip native inference.

[`EnergyThresholdVad`](../../include/whisper/voice_activity_detector.h)
(lines 109–139) closes speech at the **end of the first silent frame**, so the
minimum-speech calculation includes that frame. At 16 kHz with 10 ms frames and
speech only in `[160,320)`, the current returned range is `[160,480)`.
There is an end-of-buffer close, but no cross-call utterance state or final-flush
operation. Short speech at one call's end cannot be joined to the next call;
finite/range checks for VAD configuration and injected segments remain absent.

The inherited
[`IWhisperTranscriber::transcribeStream`](../../include/whisper/whisper_transcriber.h)
(lines 131–144) emits completed text at index 0 with default `start_ms=end_ms=0`;
the native backend does not override it. These are not measured segment times.
Unlike the separate `IAudioBackend` default (which catches all callback exceptions),
this strategy default does **not** catch callbacks. The plugin catches only
`std::exception`: it returns a fresh error, losing already computed final text;
non-standard callback exceptions escape. Earlier callback side effects cannot
be rolled back. Returned `success=false` values still increment
`transcription_count`, not `error_count` (`whisper_plugin.cpp:149–164,344–358`).
Partial delivery, final failure and attempt/success statistics are not equivalent.

**Flow C — initialize/reload → effective native model/options/language.**
[`WhisperPlugin::initialize`](whisper_plugin.cpp) (lines 100–119) replaces its
requested configuration before the provider call and outside the request lock.
[`WhisperCppTranscriber::initialize`](whisper_transcriber.cpp) (lines 207–243)
returns true immediately once initialized: a second model/digest/options request
can report success without applying or validating it. `getModelId()` remains the
original path, not immutable model-byte identity. Context creation uses native
defaults; no effective device selection/reporting is exposed. Greedy sampling is
selected even though `beam_size` is assigned to the beam-search member; configured
beam size is not evidence that beam search ran. `quality_threshold` is unused.

More directly, native `detectLanguage` (`whisper_transcriber.cpp:302–317`) checks
only that supplied PCM is nonempty, never computes features from it, reads the
context's language ID **before** auto-detection, ignores auto-detection's return
status and indexes its probability array using that prior ID. A standalone call
does not establish detection of its input; after transcription it can reuse
unrelated context. Plugin confidence filtering cannot repair this data mismatch.
Reload must also coordinate the previously documented adapter replacement and
borrowed-instance lifetime; initialization success alone does not publish a new
model generation.

### 4.4 Composition target and evidence limits

Keep the existing direct composition: reader owns decode/normalization and
complete-vs-failed input; transcriber owns effective native context/options and
sample-derived outputs; plugin owns operation lifecycle, VAD mapping and callback
completion; the host owns request identity and adapter admission/drain. Resolve
these contracts in their existing typed APIs, without a universal facade,
provider/result wrapper, locator or new production stub route.

Bounded source search over `src/`, `plugins/`, `examples/` found plugin construction
in Whisper/registrar/tests; the `src/content/stt_processor.cpp` reference is an
injection example comment, not demonstrated host startup. No voice re-audit was
performed. Conditional C ABI factory/destructor definitions
(`whisper_plugin.cpp:450–473`)
do not establish dynamic publication: the local CMake target is **STATIC**, omits
the registrar and only defines native inference if the library is found.
It discovers a library, not the native include directory. Native build acceptance
must also verify declaration visibility for the inline deleter
(`include/whisper/whisper_transcriber.h:288–295`): it names `whisper_context` /
`whisper_free`, while the implementation includes `whisper.h` after its own header
(`whisper_transcriber.cpp:9–21`). This is a source-visible build risk, not a
reproduced compiler failure. Repository-wide host configuration may differ; it
was not built here.

[`Focused test source`](tests/test_whisper_plugin.cpp) N4 asserts frame count/rate
on zero stereo PCM, O2 forwards preset tokens without asserting their times, O3
throws only a standard exception, P3 checks loose ranges, and Q1 asserts provenance,
not that inference was skipped. U3 is conditional and rejects a digest before
model load. These do not prove decoded sample values, native timestamps, current
input language or approved real-provider inference.
[`Root test registration`](../../tests/CMakeLists.txt) (lines 23278–23302)
recompiles source without explicitly enabling/linking native Whisper in that
target; [`bridge registration`](../../tests/whisper/CMakeLists.txt) is fixture
evidence. The benchmark guard (`benchmarks/CMakeLists.txt:4242–4250`) checks the
wrong source path and excludes Windows. This review used text navigation because
C++ semantic/discovery tools were unavailable; no build, test, model/decoder run
or performance measurement was performed.

---

## 5. Configuration (`WhisperConfig`)

| Field | Default | Constraint |
|---|---|---|
| `model_path` | `""` | path to `.bin` model |
| `language` | `"auto"` | passed through to whisper.cpp; no language-code validation in `WhisperConfig` |
| `n_threads` | `4` | values below `1` are clamped to `1`; no upper clamp is implemented |
| `beam_size` | `5` | values below `1` are clamped to `1`; no upper clamp is implemented |
| `model_sha256` | empty | optional expected SHA-256; checked by the whisper.cpp backend before model load |
| `quality_threshold` | `0.0` | serialized, but no filtering behavior is implemented in the current transcriber |
| `language_confidence_threshold` | `0.0` | clamped to `[0, 1]`; lower-confidence language results become `"unknown"` |

---

## 6. Plugin Manifest

`plugins/whisper/plugin.json.in` is processed by `src/whisper/CMakeLists.txt` into a build-tree
`plugin.json`.
The manifest declares `type: AUDIO_PROCESSING`, `api_version: 1.0`, and optional dependency
on `whisper_cpp >= 1.5.0`.

---

## 7. Thread Safety

Transcriber operations invoked through `WhisperPlugin` are serialized by `transcriber_mutex_`;
the initialized flag and counters are atomic. VAD replacement and use are guarded separately.

---

## 8. Testing Strategy

| Type | Files | Count |
|---|---|---|
| Registered focused unit test | `src/whisper/tests/test_whisper_plugin.cpp` | 69 |
| Registrar test source | `src/whisper/tests/test_whisper_plugin_registrar.cpp` | 12; not registered by current CMake |
| Additional whisper tests | `tests/whisper/test_whisper_*.cpp` | 6 across two CMake-discovered targets |

The 69 registered plugin tests exercise stub/in-memory paths and do not require a model. The two
additional tests under `tests/whisper/` exercise an injected stub bridge and a synthetic
high-cardinality stress fixture; neither is real-model validation.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| whisper.cpp | `whisper.h` (external library) | Optional ASR inference runtime when `THEMIS_ENABLE_WHISPER` is enabled and `libwhisper` is found |
| FFmpeg executable | subprocess | Optional format decoding/resampling; no FFmpeg library binding is used |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| PluginManager | `WhisperPluginAdapter` / `WhisperPluginRegistrar` | Adapter and hot-plug helper APIs exist; an end-to-end server caller is not established by this module's CMake/source alone. |

## Integration Points

### Optional whisper.cpp binding
`WhisperCppTranscriber` is compiled only when `THEMIS_ENABLE_WHISPER` is defined by the build.
It loads the configured model at initialization; `WhisperPlugin` serializes calls into its
transcriber instance. Model-dependent behavior is not covered by the registered unit tests.
