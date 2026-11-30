---
Author: ThemisDB Contributors
Created: unknown
Creation_Date_Note: Original document creation date is not established; no date is inferred.
Last Updated: 2026-11-30
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: "themisdb-doc-orchestrator, GitHub Copilot"
Human_Review: false
Human_Author: unknown
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References:
  - benchmarks/security/CMakeLists.txt
  - benchmarks/CMakeLists.txt
  - benchmarks/security/bench_security.cpp
  - benchmarks/security/bench_security_release_gates.cpp
Related_Issue: "#7379"
Related_Milestone: DOC-WEEKLY-2026-W44
---

Exact model backend not verifiable from final document text alone.

# PERFORMANCE_EXPECTATIONS — src/security

## Scope
- Modul: `src/security`
- Diese Datei dokumentiert die modulspezifischen, messbaren Performance-Erwartungswerte (Ops/s, Latenz, Throughput) für Release-Gates.
- Primärquelle fuer die aktuellen Release-Gates ist `benchmarks/security/bench_security_release_gates.cpp`; Phase-2/3-Spezialgates liegen in den fokussierten Security-Benchmarkdateien.

## Benchmark-Bezug
- Relevante Benchmark-Dateien:
  - `benchmarks/security/bench_security_release_gates.cpp`
  - `benchmarks/security/bench_security_phase2_crypto_gates.cpp`
  - `benchmarks/security/bench_security_phase3_policy_gates.cpp`
  - `benchmarks/security/bench_security.cpp` (breitere Modul-Baseline; source exists, but is not registered by the security subdirectory's auto-glob)

`bench_security.cpp` is explicitly skipped by
`benchmarks/security/CMakeLists.txt`'s auto-discovery loop. When benchmarks are
enabled, `benchmarks/CMakeLists.txt` separately registers the source as target
`bench_security`. Thus the source exists and is a broad baseline, but it is not
an auto-registered target from the security subdirectory.

## Harte Release-Gates (aktuell)

| Gate-ID | Erwartungswert | Benchmark-Fall |
|---|---|---|
| SRG-01 | p99 <= 1 ms | Policy evaluation hot path |
| SRG-02 | p99 <= 500 us | JWT token signature verify |
| SRG-03 | p99 <= 100 us | Key lookup (in-memory) |
| SRG-04 | p99 <= 500 us | Audit write (mock in-memory) |
| SRG-05 | p99 <= 200 us | RBAC permission check |
| SRG-06 | p99 <= 2 ms | Certificate validation overhead |

## Focused hardening benchmark families

| Family | Evidence file | Coverage |
|---|---|---|
| Phase 2 Crypto | `benchmarks/security/bench_security_phase2_crypto_gates.cpp` | key lifecycle, provider failover, crypto error-path guardrails |
| Phase 3 Policy | `benchmarks/security/bench_security_phase3_policy_gates.cpp` | RLS, policy merge, deny-by-default, masking guardrails |
| Release gates | `benchmarks/security/bench_security_release_gates.cpp` | promotion-blocking hot-path latency limits |

## Validierung
- The Windows full run on 2026-11-29 reported audit file-export p99
  649.074 ms against the 500 ms gate, using 50 samples. A focused rerun
  measured 6.822 ms; this variance does not establish a stable pass or isolate
  the outlier's cause. File-export and recovery benchmark directories are now
  uniquely owned; failed exports invalidate the case.
- Each audit benchmark invocation writes its gate manifest to an exclusively
  created `benchmarks/wave9/audit_export_*/audit_export_gate_manifest.json`
  directory relative to its working directory and prints the absolute path.
  Existing manifests, including the historical fixed-path baseline, are not
  overwritten. A manifest write failure makes the process fail.
- `bench_audit_export_gates.cpp` now seeds 1,000 real, hash-chained audit
  records, verifies the collected count and chain, and checks a written file
  against its collected audit contents. Latency and rate include collection
  and file export; rate is 1,000 divided by the sampled p99 batch latency.
  The file-only gate measures serialization and file export. The fixture uses
  plaintext records and a mock key provider, without PKI or SIEM delivery, so
  it does not establish encrypted production or remote-delivery performance.
  In a focused Windows run with a concurrent Debug build, latency p99 was
  263.053 ms, file-export p99 373.236 ms and rate 5,288 events/s (FAIL against
  10,000/s). A second focused run measured 6,445 events/s, with collection
  p99 94.679 ms and file-stage p99 66.015 ms; these stage percentiles are
  independent and must not be added as a batch p99. A quiet-host rerun is
  required; these results are not comparable to the earlier empty-logger
  measurements. After the hash-encoding optimization, the two registered CTests
  completed in 68.16 and 60.07 seconds but failed the unchanged rate gate at
  3,243 and 6,630 events/s respectively, under a concurrent Debug build. The
  benchmark process budget is 300 seconds for each registration after a
  120-second timeout with a 26.1-second individual file-export outlier.
- A five-sample direct diagnostic averaged 28.45 ms in chain verification
  before the shared hex-encoder change and 16.60 ms afterward. This is not a
  controlled or statistically stable comparison; verification, SHA-256, audit
  contents and gate thresholds were not relaxed.
- A later two-registration run measured 10,363 events/s (PASS) and 7,272
  events/s (FAIL); no stable gate pass is established. A five-sample
  diagnostic measured 2.10 ms to copy 1,000 returned JSON records. The
  collector now moves those owned records instead; a focused real-logger test
  checks record contents and ordering, and the 35-test focused executable
  passed in an isolated temporary directory. One subsequent direct run still
  measured only 6,218 events/s, so this is not evidence that the gate is fixed.
  A subsequent CTest under shared-host build activity measured 839.7 events/s,
  680.847 ms batch-latency p99 and 1,190.58 ms file-latency p99; all three
  gates failed.
- The recovery case now induces a local filesystem destination failure by
  blocking the destination parent path, removes the blocker, and verifies a
  successful retry. The p99 measures local file-path recovery only; it is not
  evidence of network disconnect, SIEM, or remote-destination recovery.
- The 2026-11-30 focused CTest after combining report/entry collection into one
  log scan and using compact JSON passed all four manifest gates: latency
  148.296 ms, rate 11,277.82 events/s, file export 49.981 ms, and local recovery
  25.555 ms. An immediate repeat passed the other three gates but measured
  6,497.78 events/s, below the unchanged 10,000/s target; another run measured
  6,353.5 events/s. The variable results do not establish a reproducible rate
  pass on this shared Windows host. A further Release-profile run measured
  5,940.5 events/s, with 32.068 ms collection p99 and 146.067 ms file-export
  p99 in the rate workload; the separate file-only p99 was 25.579 ms and local
  recovery p99 was 26.659 ms. This confirms a variable file-export tail, but
  does not isolate its host or filesystem cause. The next two consecutive
  focused Release CTests passed all gates at 16,693.13 and 10,983.59 events/s;
  their file-only p99 values were 33.555 ms and 31.190 ms. The current two-run
  result passes the unchanged 10,000/s threshold, although earlier failures
  show the rate remains sensitive to host/I/O variance. Workload size and
  thresholds are unchanged.
- Erwartungswerte gelten als erfüllt, wenn die zugeordneten Benchmarks im Release-Profil reproduzierbar laufen und die Zielwerte erreichen.
- Bei `proxy`/`not_measurable`-Ziel-IDs ist ein dedizierter Messpfad als Folgeaufgabe zu tracken; bis dahin gilt das dokumentierte Proxy-Ziel.

## Hinweise zur Bewertung

- Die harten `SRG-*`-Grenzen sind die aktuell verbindlichen release-blocking Ziele fuer das Modul.
- Phase-2/3-Benchmarks sind Härtungs- und Regressionsgates; sie ergänzen die Release-Hot-Path-Grenzen statt sie zu ersetzen.
- Wave-C-Produktionsvalidierung (`tests/security/test_security_wavec_production_validation_focused.cpp`) liefert Integrations- und Fehlermatrix-Evidenz, ist aber kein eigener Benchmark-Ersatz.

## Sourcecode Verification (Module: security/performance)

- Gepruefte Benchmark-Quelle:
  - `benchmarks/security/bench_security_release_gates.cpp`
  - `benchmarks/security/bench_security_phase2_crypto_gates.cpp`
  - `benchmarks/security/bench_security_phase3_policy_gates.cpp`
  - `benchmarks/security/bench_security.cpp`
- Gepruefte Target-Registrierung:
  - `benchmarks/security/CMakeLists.txt` excludes `bench_security` from its auto-glob.
  - `benchmarks/CMakeLists.txt` separately creates target `bench_security` when the source exists.
- Gepruefte Ziel-Fall-Zuordnung:
  - `SRG-01..SRG-06` release-gate mappings
  - Phase-2 crypto gate mappings
  - Phase-3 policy gate mappings
- Ergebnis:
  - Die aktuell dokumentierten fokussierten Security-Benchmarkdateien existieren im Repository.
  - Release-Gates bleiben an reproduzierbare Messlaeufe im Release-Profil gebunden.