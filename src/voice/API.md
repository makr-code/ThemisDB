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

# Voice API Reference

> Exact model backend not verifiable from final document text alone.

**Audience:** C++ developers integrating voice sessions, command processing, streaming, or biometric checks. Public declarations in [`include/voice`](../../include/voice) are authoritative; this guide summarizes their current behavior and does not add a new API.

## Primary interfaces

| Header / type | Purpose and contract |
|---|---|
| [`voice_assistant.h`](../../include/voice/voice_assistant.h) — `VoiceAssistant` | Initializes and shuts down the combined voice runtime; processes audio or text commands; exposes optional wake-word, speaker-auth, macro, audio-storage, recording, and synthesis operations. `processVoiceCommand` returns response bytes and rejects empty/oversized input fail-closed. Optional voice authentication and wake-word detection are disabled in the default `Config`. |
| [`voice_session_manager.h`](../../include/voice/voice_session_manager.h) — `VoiceSessionManager` | `createSession(user_id, device_id)` rejects an empty user ID and returns a session with an empty ID on creation failure. Lookups return `optional`; mutation methods return `bool`; termination and cleanup have explicit timeout behavior. Methods are documented thread-safe. |
| [`voice_browser_streaming.h`](../../include/voice/voice_browser_streaming.h) — `VoiceStreamingSession`, `VoiceStreamingManager` | Create/start a stream, register transcript/TTS/error callbacks, send ordered audio chunks, signal utterance end, and close. A frame outside configured bounds or misaligned PCM is rejected and signaled through the error callback; a manager at capacity returns an empty stream ID. |
| [`voice_stream_validator.h`](../../include/voice/voice_stream_validator.h) — `VoiceStreamValidator` | Validates non-empty chunks, accepted format metadata, sequence, timestamp, and malformed content. Constructor rejects invalid session/format settings; `validate_chunk` throws `StreamValidationError` on rejected chunks. |
| [`voice_intent_detector.h`](../../include/voice/voice_intent_detector.h) — `VoiceIntentDetector` | Maps transcript text to intent and named entities. Low confidence or timeout can yield `UNKNOWN`; callers should inspect confidence and `requires_context`. |
| [`voice_auth.h`](../../include/voice/voice_auth.h) — `VoiceBiometricAuthenticator` | Enrolls one profile per user, performs 1:1 verification or candidate-limited 1:N identification, and combines liveness plus verification in `authenticate`. Enrollment and authentication return explicit failure results; biometric checks are not a replacement for application authorization. |
| [`voice_security.h`](../../include/voice/voice_security.h) — `VoiceSecurityManager` | Provides PII redaction, consent records, audit events, rate-limiting helpers, data export/deletion operations, and security statistics. Callers must persist/secure data at the application boundary where required; this class's in-memory state is not a durable compliance ledger. |
| [`voice_error_handler.h`](../../include/voice/voice_error_handler.h) — `VoiceCircuitBreaker`, `VoiceRetryHandler` | Provides bounded retry and circuit recovery. Invalid thresholds, delays, or multipliers are rejected; HALF_OPEN admission permits one recorded probe at a time. |

## Streaming contract

`VoiceStreamingSession::Config` defaults to 16 kHz mono PCM16, partial results enabled, a 64 KiB maximum frame, and a 600-second maximum duration. `origin_allowlist` is unrestricted when empty; when populated, `checkOrigin` requires an exact, case-sensitive match, so normalize the origin before checking it. PCM16 frames must align to sample/channel boundaries. `sendAudioChunk` returns an empty partial result when no result is available or input is rejected; use the registered error callback to observe rejections.

Browser compatibility placeholders are explicitly marked with
`degraded=true` and a non-sensitive `degradation_reason`. Injected
transcription backends receive both partial and final calls. TTS is emitted only
through an injected synthesis backend for a non-degraded final transcript;
missing, throwing, or empty providers report an error and emit no synthetic
audio. Do not treat degraded results as recognized speech. See
[`IMPLEMENTATION.md`](IMPLEMENTATION.md).

## Session and result semantics

- The session manager uses `ACTIVE`, `IDLE`, `EXPIRED`, `CLOSING`, and `TERMINATED` states; unknown session IDs report `TERMINATED` via `getSessionState`.
- Manager APIs return snapshots or value results; an empty `session_id`, `nullopt`, `false`, no matches, or `UNKNOWN` represents a failed/not-found/low-confidence outcome according to the method.
- `VoiceIntentDetector` rejects invalid confidence and timeout configuration.
  Empty, low-confidence, exception, and timeout outcomes remain `UNKNOWN` with
  confidence zero rather than being promoted to an actionable category.
- [`VOICE_SESSION_CONTRACT.md`](../../include/voice/VOICE_SESSION_CONTRACT.md)
  is a historical, non-normative snapshot and contains claims not established
  by current source. Use current public header comments and implementations for
  behavior; raise discrepancies for maintainer review rather than relying on
  the old contract text.

## Compatibility and validation

This page does not establish a frozen v1.x compatibility contract. Apply the
repository's active versioning policy to proposed API changes. Add tests for
both return value and side effects at boundary conditions. Existing focused
tests include session manager, stream validation, browser streaming,
telephony, and auth security suites in [`tests/voice`](../../tests/voice);
registration is not evidence that they passed.

For subsystem boundaries and failure flow, see [`ARCHITECTURE.md`](ARCHITECTURE.md); for integration sequencing and validation, see [`MODULE_GUIDE.md`](MODULE_GUIDE.md).
