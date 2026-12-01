> WARNING: Historical changelog entries describe implementation state at the time they were recorded.

<!-- Status: current | validated: 2026-05-31 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

# Changelog - Plugins Module

All notable changes to the plugins module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Changed
- Documentation governance sync: README, ARCHITECTURE, SECURITY, ROADMAP, FUTURE_ENHANCEMENTS, AUDIT, and PERFORMANCE_EXPECTATIONS aligned to source-verifiable module behavior.
- Performance expectations updated to explicit verified benchmark symbols across plugin system, hot-plug, and plugin-adjacent AI plugin benchmark suites.
- Manifest admission now fails closed on malformed type, visibility,
  dependency, edition, capability, hash, ABI, and runtime-version metadata.
- Capability escalation now covers VRAM and shard provider policy grants.
- Health recovery uses a shared bounded attempt budget and reports degraded
  post-recovery state explicitly.

## [1.3.x] - 2026

### Added
- plugin lifecycle/security/hot-plug hardening and integration maturity improvements.

## [1.2.x] - 2025-2026

### Added
- signed repository, capability negotiation, health/metrics, and remote integration evolution.

## [1.x] - 2024-2025

### Added
- foundational plugin loading, registry, and runtime management infrastructure.