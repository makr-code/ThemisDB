---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Voice Module Context

## Scope and authority

This page is an operational index. Canonical behavior comes from
[`src/voice/`](../../../src/voice/), public
[`include/voice/`](../../../include/voice/) contracts, and focused tests and
benchmarks. Root [`ROADMAP.md`](../../../ROADMAP.md) remains authoritative for
aggregate release state.

## Current runtime contract

- Browser streaming rejects empty, misaligned, oversized, and resource-limit
  inputs through its local session contract. Session owners must serialize use
  of one `VoiceStreamingSession`.
- Missing STT retains a compatibility placeholder, but returns it with
  `degraded=true` and a reason. Consumers must not treat it as recognition.
- An injected STT backend receives partial calls and one final call for the
  accepted utterance bytes. Empty or throwing provider results are degraded and
  observable.
- TTS does not synthesize by echoing transcript bytes. It requires an injected
  synthesis callback and an authoritative final transcript; unavailable,
  degraded, throwing, or empty synthesis produces no audio and an error event.
- The streaming manager still executes backend/callback work under its pool
  mutex. Slow or reentrant callbacks therefore remain an operational gap;
  individual sessions also require owner serialization.
- Intent configuration validates finite confidence values in `[0, 1]` and
  positive timeout/context bounds. Empty, low-confidence, exception, and
  timeout decisions remain `UNKNOWN/0.0`.
- Retry and circuit configuration reject invalid bounds. HALF_OPEN recovery
  admits only one recorded probe at a time, and retry attempts remain bounded by
  `max_attempts`.

## Evidence and validation boundaries

- Focused regression evidence is source-registered in
  [`tests/voice/test_voice_browser_streaming.cpp`](../../../tests/voice/test_voice_browser_streaming.cpp)
  and [`tests/voice/test_voice_production.cpp`](../../../tests/voice/test_voice_production.cpp).
  Registration alone is not a passing test result.
- Existing benchmark sources and baseline fixtures are fixture/latency
  evidence, not inference-quality or production-backend evidence.
- Release quality gates still require a versioned held-out corpus, explicit
  STT/TTS/LLM backend identity, representative hardware, p50/p95/p99 latency,
  condition-specific WER/CER, degraded/fallback counters, and retained raw
  artifacts.
- Assistant HTTP success semantics, STT sample-rate conversion, host wiring,
  cancellation, and independent service authorization remain open gaps.

## Operational ownership

The integrating service owns caller authorization, consent, transport decoding,
origin policy, durable audit/session storage, retention, encryption/key
management, model/artifact admission, and telemetry. Voice helper classes do not
replace those controls.

## Canonical references

- [`src/voice/ROADMAP.md`](../../../src/voice/ROADMAP.md)
- [`src/voice/ARCHITECTURE.md`](../../../src/voice/ARCHITECTURE.md)
- [`src/voice/API.md`](../../../src/voice/API.md)
- [`src/voice/IMPLEMENTATION.md`](../../../src/voice/IMPLEMENTATION.md)
- [`src/voice/PERFORMANCE_EXPECTATIONS.md`](../../../src/voice/PERFORMANCE_EXPECTATIONS.md)
- [`include/voice/voice_browser_streaming.h`](../../../include/voice/voice_browser_streaming.h)
- [`include/voice/voice_intent_detector.h`](../../../include/voice/voice_intent_detector.h)
- [`include/voice/voice_error_handler.h`](../../../include/voice/voice_error_handler.h)
