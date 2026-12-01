---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Voice Module — Implementation Architecture

This source-backed map describes the current in-tree voice components. It does
not assert production readiness, external service availability, or benchmark
performance. Public contracts are in [`../../include/voice/`](../../include/voice/).

Review provenance: level1, SOT domain **module-behavior** (HTTP/header handoffs
also use **api-contract**); milestone `DOC-WEEKLY-2026-49`. Canonical evidence is
the linked implementation, public headers and test registration below.

## Components and ownership

| Implementation | Public interface / responsibility |
|---|---|
| `voice_assistant.cpp`, `voice_assistant_llm.cpp` | `VoiceAssistant` orchestration; command, response, optional auth/wake-word and configured processing callbacks |
| `audio_preprocessing.cpp` | `AudioPreprocessingPipeline`; optional RNNoise path and spectral-gate fallback |
| `wake_word_detector.cpp` | PCM wake-word decision path; inspect the header for format/configuration |
| `voice_intent_detector.cpp` | Transcript-text classification and result/context construction |
| `voice_session_manager.cpp` | Session lifecycle, timeout/cleanup operations and optional `ISessionPersistenceBackend` |
| `voice_stream_validator.cpp` | `VoiceStreamValidator` chunk validation |
| `voice_browser_streaming.cpp` | `VoiceStreamingSession`/`VoiceStreamingManager`; callback/backend injection points |
| `voice_telephony.cpp` | In-tree telephony session/bridge and IVR interfaces; not proof of deployed SIP/WebRTC connectivity |
| `voice_authenticator.cpp`, `voice_liveness_checker.cpp`, `voice_liveness_detector.cpp`, `voice_anti_spoof_engine.cpp` | Speaker feature comparison and separate liveness/anti-spoof decision components |
| `voice_security.cpp`, `voice_audit_logger.cpp` | In-process security helper and audit logger behavior |
| `voice_audio_storage.cpp` | Audio records/storage helper; the interface does not itself establish encryption or durable storage |
| Other `src/voice/*.cpp` | Batch processing, accessibility, emotion, macro, meeting, model cache, error handling and TTS customization; see the matching public headers |

## Dataflow boundaries

```text
Caller / service
  ├─ assistant path: audio or text → VoiceAssistant → configured callbacks /
  │  in-tree intent, response and optional synthesis/auth helpers
  ├─ browser path: frames → VoiceStreamingSession → validation and callbacks
  ├─ telephony path: call/session records → telephony bridge / IVR interfaces
  └─ direct components: preprocessing, wake-word, intent, biometric, storage

Application owns: caller authorization, consent, transport decoding/origin policy,
backend provisioning, durable persistence, retention and operational telemetry.
```

The paths are separate interfaces, not a single guaranteed pipeline. The
assistant's configured callbacks and integrations determine which backend work
is actually performed. `VoiceStreamingSession` retains a compatibility
placeholder when no transcription callback is provided, but marks it degraded.
Finalization calls an injected transcription provider; TTS is never fabricated
from transcript bytes and requires an explicit synthesis provider plus a
non-degraded final result. Source: [`voice_browser_streaming.cpp`](voice_browser_streaming.cpp).

## Provider / consumer boundary

- **Provides:** [`VoiceAssistant`](../../include/voice/voice_assistant.h)
  offers command and session operations; the
  [voice API handler](../server/voice_api_handler.cpp) holds a shared assistant
  and calls text/voice processing. Browser streaming is a separate
  [`VoiceStreamingSession`](../../include/voice/voice_browser_streaming.h)
  interface, not proof of a deployed WebSocket transport.
- **Consumes:** The assistant and streaming paths use configured callbacks and
  helpers; streaming defaults are placeholders. The
  [build](../../cmake/CMakeLists.txt) gates voice sources on LLM and the
  handler on the separate voice option. Callback injection does not establish
  a connection to this repository's Whisper plugin.
- **Contract:** The handler requires a non-null shared assistant; streaming
  sessions have owned state and end/flush on teardown. Invalid chunks are
  rejected; see [focused tests](../../tests/voice/test_voice_browser_streaming.cpp).
  The manager serializes session-map access and backend/callback execution
  under its pool lock; reentrant/slow manager callbacks remain a release gap.
  Individual session operations require owner serialization. Handler token checks
  do not establish every operation's tenant authorization. Model/backend
  trust, native artifact admission and isolation are distinct from caller
  authentication and consent.
- **Target:** Use direct typed dependencies and callbacks without a universal
  base. [Roadmap](ROADMAP.md) tracks real providers, service authorization,
  lifecycle/concurrency verification and representative performance evidence.

## Source-traced command and frame contracts

These three representative flows were inspected on 2026-11-30; they are source
observations, not executed inference or transport evidence.

### 1. HTTP command to assistant and response

[`VoiceApiHandler::handleVoiceCommand`](../server/voice_api_handler.cpp#L659-L753)
prefers `text` when both inputs exist; otherwise it base64-decodes audio. Omitted
session identity becomes `"default"`; an empty ID is also accepted. It calls
`processTextCommand` or `processVoiceCommand` synchronously, then reports
`success=true`; audio is always labeled `audio/wav`, including empty results.
There is no request/correlation ID carried through these command APIs.

The [assistant audio path](voice_assistant.cpp#L249-L358) rejects empty or
greater-than-64-KiB payloads, gets a session snapshot, calls its privately owned
`STTProcessor`, appends transcript/history, calls `generateLLMResponse`, writes
the session back, and requests WAV TTS. This command path does not call the
separate preprocessing, intent detector or browser stream validator.
`STTProcessor::convertToWav16kHz` is actually
[byte passthrough](../content/stt_processor.cpp#L513-L518); its WAV parser
[averages channels into normalized float samples](../content/stt_processor.cpp#L693-L786)
but does not resample. Thus non-16-kHz WAV is not normalized to the fixed 16-kHz
backend/timebase assumption; raw PCM/Opus/WebM is not decoded by this function.

The [text path](voice_assistant.cpp#L366-L417) tries macros first (failed macros
fall through to generation). Both command paths append the current user turn
before generation; [prompt construction](voice_assistant_llm.cpp#L119-L171)
includes up to ten history entries and appends the same current input again.
Stored history itself is not bounded by that prompt window.
[Generation](voice_assistant_llm.cpp#L173-L206) uses `THEMIS_LLM_GENERATE`,
which selects the
[EmbeddedLLM singleton](../../include/llm/embedded_llm.h#L271-L273), not the
separate `LlamaWrapper` constructed/model-loaded by
[`initialize()`](voice_assistant.cpp#L148-L210). Its 30-second check occurs
**after** synchronous generation returns; it does not interrupt work.

Assistant initialization constructs private STT/TTS processors; the inspected
public assistant surface does not expose their backend setters. Processor-level
injection is not proof of assistant provisioning. Without the relevant backend,
[STT can report a notice string as successful transcription](../content/stt_processor.cpp#L889-L934)
and [TTS can generate silence](../content/tts_processor.cpp#L431-L458), then
[mark the wrapped audio successful](../content/tts_processor.cpp#L326-L358).
TTS defaults to [22050-Hz output](../../include/content/tts_processor.h#L22-L30);
the assistant requests WAV/voice/speed/language but returns only audio bytes,
discarding TTS status/rate/MIME. STT failure speech is outside its final TTS
exception guard; final synthesis failure may instead return empty bytes.
History is already committed before that final synthesis. See
[`VOICE-FUNC-01`](ROADMAP.md#voice-func-01--effective-command-format-and-backend)
and [`VOICE-FUNC-02`](ROADMAP.md#voice-func-02--command-completion-and-session-identity).

### 2. HTTP stream command is a collected response, not browser transport

[`handleStreamCommand`](../server/voice_api_handler.cpp#L762-L858) decodes a
complete request payload, collects segment callbacks synchronously, and returns
one JSON response containing transcript/segments and TTS bytes.
[`streamProcessVoiceCommand`](voice_assistant.cpp#L419-L544) uses the same
64-KiB input bound and session map. The
[STT loop](../content/stt_processor.cpp#L359-L425) operates on three-second
windows stepping one second, translates millisecond timestamps and filters by
an end-time watermark. If streaming fails or yields no text, the assistant
batch-transcribes; successful streaming with `stt_language="auto"` also triggers
a batch call for language. Batch-fallback text is not forwarded to the handler's
segment callback, so returned transcript/segments can be empty or partial while
response audio was generated from a different, complete transcript. No deadline,
disconnect or cancellation signal is passed through this chain. These are
[`VOICE-FUNC-02`](ROADMAP.md#voice-func-02--command-completion-and-session-identity)
acceptance cases, not approval of a second streaming API.

### 3. Browser frame to partial, final and close

[`sendAudioChunk`](voice_browser_streaming.cpp#L294-L436) checks active state,
nonempty/aligned PCM frames, frame size, duration and buffer size, then appends
bytes. The standalone
[`VoiceStreamValidator`](voice_stream_validator.cpp#L119-L160) is **not called**
here: its externally supplied sequence/timestamp/final flag and malformed-data
rules are a different contract. Browser sequence numbers are locally generated,
not read from incoming frames. PCM alignment uses `bits_per_sample/8 × channels`;
construction validates frame/duration limits, not the full format tuple.
Opus/WebM declarations do not establish decoding.

Each partial callback receives the **whole accumulated byte buffer**, no explicit
format/language argument, `is_final=false` and a local sequence. Injected output
keeps its text/confidence/words; the session overwrites stream ID and fills a
zero timestamp. Callbacks run inline, not on the worker threads claimed by the
header. [`endOfUtterance`](voice_browser_streaming.cpp) invokes the injected
backend once with `is_final=true`, preserves text/confidence/word timings and
clears accepted audio. Missing, empty, or throwing providers produce a final
result marked degraded and emit an observable error. `run_nlu` remains
unsupported. TTS requires a separate synthesis callback and is suppressed for
degraded final results. See [`VOICE-FUNC-03`](ROADMAP.md#voice-func-03--browser-final-provider-handoff).

Bounds are 64 KiB maximum configured frame, 50 MiB current utterance audio,
10,000 pending sequence entries and default 200 manager sessions; none is a
throughput guarantee. Utterance completion clears audio but not pending sequences;
only the ACK-accounting helper prunes those entries (it does not resend audio).
The 90% pressure helper only sets a boolean and ingestion does not consult it.
Duration expiry is checked only on a subsequent send, not by an idle timer.
Cumulative partial submission costs `c + 2c + … + nc` backend input bytes for
`n` equal chunks until flush, despite linear resident audio size.

[`routeAudio` and `closeSession`](voice_browser_streaming.cpp) hold the manager
lock across synchronous processing/callbacks; reentrant manager calls can
deadlock and slow providers block unrelated streams. Session state has no
internal lock and requires owner serialization. `end()` flushes before marking
inactive; a throwing final callback cannot prevent cleanup, while the
destructor swallows teardown exceptions. There is still no propagated
cancellation/deadline. See
[`VOICE-FUNC-04`](ROADMAP.md#voice-func-04--bounded-stream-lifetime-and-progress).

### Host and storage evidence boundary

The inspected [main host](../main_server.cpp#L2458) constructs `HttpServer`.
A bounded search of `src/main_server.cpp` and `src/server/*.cpp` found voice
handler definitions but no construction/dispatch binding from that host to
`VoiceApiHandler`, nor a browser stream host. Handler routes are therefore
callable handler code, not established deployed endpoints. The
[handler fixture](../../tests/voice/test_voice_api_handler.cpp#L38-L61)
constructs an uninitialized assistant; the
[browser backend fixture](../../tests/voice/test_voice_browser_streaming.cpp#L249-L276)
returns scripted partial text, while final/TTS tests assert callback occurrence,
not backend finalization or decodable speech. The
[E2E journey suite](../../tests/voice/test_voice_e2e_journey_focused.cpp#L41-L68)
defines its own simulator. None proves the above production chain.

These flows use assistant/stream RAM, not an observed direct RocksDB handoff;
the separate `VoiceSessionManager` persistence/timeout settings do not govern
the assistant's private session map. Target composition remains direct:
host → existing handler → assistant → explicitly provisioned existing
STT/LLM/TTS providers, and a separately owned browser session → its existing
typed callback/provider. Reconcile effective format, finalization and ownership
at those handoffs; no universal facade, result wrapper or service locator is
proposed, and no new public/legacy API or simulation path is approved here.

## Configuration and build

- `THEMIS_ENABLE_VOICE_ASSISTANT` is declared in `cmake/CMakeLists.txt` and
  defaults to `OFF`; it gates the server voice API handler. The voice
  implementation sources in `cmake/CMakeLists.txt` are gated by
  `THEMIS_ENABLE_LLM` instead. Do not treat these flags as interchangeable.
- `THEMIS_ENABLE_RNNOISE` defaults to `OFF`. The preprocessing implementation
  uses its non-RNNoise fallback when it is not compiled in.
- `VoiceAssistant::Config` defaults `enable_voice_auth` and `enable_wake_word`
  to `false`.
- `VoiceSessionManager` defaults are 5-minute idle timeout, 30-minute maximum
  duration, and 30-second cleanup interval, as declared in
  [`voice_session_manager.h`](../../include/voice/voice_session_manager.h).
- Browser stream defaults and accepted bounds are declared separately in
  [`voice_browser_streaming.h`](../../include/voice/voice_browser_streaming.h);
  validator chunk limits are in
  [`voice_stream_validator.h`](../../include/voice/voice_stream_validator.h).

## Test and benchmark discovery

- `tests/CMakeLists.txt` discovers `tests/voice/CMakeLists.txt` as a module
  directory. The voice file globs `test_*.cpp`, constructs focused unit-test
  targets, and assigns `wave_a`/`release_critical` labels only to the named
  patterns in its label condition. Presence/registration does not show a pass.
- `benchmarks/CMakeLists.txt` conditionally adds `benchmarks/voice`; the module
  globs `bench_*.cpp` and registers them with the standard benchmark helper
  when `THEMIS_BUILD_BENCHMARKS` is enabled (default `OFF` in the root options).
- Current registration details are canonical in
  [`../../tests/voice/CMakeLists.txt`](../../tests/voice/CMakeLists.txt) and
  [`../../benchmarks/voice/CMakeLists.txt`](../../benchmarks/voice/CMakeLists.txt).
  Representative-hardware results and release-gate execution are not inferred
  from CMake registration.

## Limits of this description

There is no source basis here for a universal thread-safety guarantee, a frozen
cross-component state machine, a 100+ stream throughput claim, a complete
security/compliance guarantee, or a particular external STT/TTS provider.
Consult the public headers and implementation for the individual contracts;
record integration-specific claims at the owning service layer.
