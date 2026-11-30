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

# Developer LLM Wiki — Delta Report

Datum: 2026-11-30
Status: Active

## Retained snapshot and merge history

The retained `SOURCE_MANIFEST.json` and `WIKI_STATUS.json` describe the
2026-11-30 03:02:52 UTC incremental generator snapshot, not this merged
worktree. The SHA-256 of the retained manifest bytes is
`3a20b07df8e5c96cdae38d929ec0f1a1a1b817c43d2105ced04d373f2dae8654`.
The 2026-11-30 summary and lists below are that generator's historical delta;
the large counts are inventory differences, not proof of actual deletions or
semantic changes. This merge did not run a generator refresh.

## Earlier merge baseline: 2026-11-28

The other upstream full-sync snapshot reported 9,580 sources and zero added,
removed or changed entries. The merge did not run a generator refresh. Its
inventory is historical and does not establish current worktree consistency.
In that earlier merge, its manifest was retained as the historical baseline:
its original checksum covered CRLF bytes and the status checksum was adjusted
to the LF Git blob without regenerating the inventory. That manifest is not
the one retained in this merge. Reconcile metadata and manually curated pages
before any lossless full refresh.

## Read-only follow-up: 2026-11-29

The earlier report included a 2026-11-27 generator delta, preserved separately
below. An incremental source-inventory comparison against the then-retained
manifest observed 0 added, 0 removed and 14 changed paths at
approximately 11:26 UTC. An earlier comparison observed 12 changes: the
worktree can change during the scan. These are hash differences, not proof of
semantic drift or of a full wiki review. The later manual Graph correction is
not included in this pre-edit list:

- `.github/workflows/release-build-matrix.yml`
- `ai_context/api_contracts/storage.md`
- `ai_context/developer_llm_wiki/STORAGE.md`
- `include/index/graph_index.h`
- `include/index/property_graph.h`
- `include/index/vector_index.h`
- `include/query/query_engine.h`
- `include/query/query_resource_limits.h`
- `include/query/request_context.h`
- `include/server/http_server.h`
- `include/server/query_api_handler.h`
- `include/storage/rocksdb_wrapper.h`
- `src/server/ROADMAP.md`
- `src/storage/ROADMAP.md`

The incremental scan excludes most `src/**/*.cpp`, tests and non-README/
ROADMAP/FUTURE module documents; it is not a complete source or semantic
audit. These observations do not describe the current retained manifest or
merged worktree. A full synchronization is pending review against canonical
module/API sources, `ROADMAP.md`, and `DOCUMENTATION_GOVERNANCE.md`.
Do not run write-back over manual changes without a lossless merge: the
generator replaces its output files, and its normal read-only mode does not
run output validation. Follow-up milestone: `DOC-WEEKLY-2026-W48`.
Follow-up provenance: AI_Used: true; AI_Models: unknown; AI_Contributor:
GitHub Copilot; Human_Review: false.

## 2026-11-30 incremental snapshot summary

- Added: 4
- Removed: 1462
- Changed: 1057

## Added

- .github/workflows/release-devdb-vscode.yml
- docs/ARCHIVED/ai-working-history/PHASE3_IMPLEMENTATION_SUMMARY.md
- docs/architecture/ADR-sharding-peer-identity-genesis.md
- docs/audit/DOCS_INVENTORY_2026-Q3.md

## Removed

- docs/build-guide/BUILD_DIRECTORY_NAMING.md
- docs/build-guide/BUILD_INFO_FEATURE.md
- docs/build-guide/BUILD_OPTIMIZATION_SUMMARY.md
- docs/build-guide/BUILD_STRATEGIES.md
- docs/build-guide/BUILD_SYSTEM_COMPARISON.md
- docs/build-guide/DOCKER_CACHE_GUIDE.md
- docs/build-guide/PDF_BUILD_NOTES.md
- docs/build-guide/PDF_OPTIMIZATION_GUIDE.md
- docs/build-guide/VCPKG_DOCKER_CACHE_STRATEGY.md
- docs/build-guide/how-to-build-docs.md
- docs/build/DEPENDENCY_CONTRACT.md
- docs/compendium/releases/README.md
- src/ARCHITECTURE.md
- src/AUDIT.md
- src/CHANGELOG.md
- src/CONSOLIDATION_ANALYSIS.md
- src/CROSS_MODULE_INTEGRATION.md
- src/MODULE_FUNCTION_USAGE_MAP.md
- src/MODULE_GAP_ANALYSIS_WAVE2.md
- src/SECURITY.md
- src/STUB_INVENTORY.md
- src/TODO_ALL_CRITICAL_GAPS.md
- src/UNUSED_FUNCTIONS_REPORT.md
- src/acceleration/API.md
- src/acceleration/ARCHITECTURE.md
- src/acceleration/AUDIT.md
- src/acceleration/CHANGELOG.md
- src/acceleration/DOXYGEN.md
- src/acceleration/EMBEDDING.md
- src/acceleration/FEATURES.md
- src/acceleration/GPU_BACKEND_INTEGRATION.md
- src/acceleration/IMPLEMENTATION.md
- src/acceleration/MODELING.md
- src/acceleration/MODULE_GAPS.md
- src/acceleration/MODULE_GAPS_BATCH4.md
- src/acceleration/MODULE_GUIDE.md
- src/acceleration/OPERATIONS.md
- src/acceleration/PERFORMANCE_BASELINES.md
- src/acceleration/PERFORMANCE_EXPECTATIONS.md
- src/acceleration/PRODUCTION_REQUIREMENTS.md
- src/acceleration/RESEARCH.md
- src/acceleration/RUNBOOK.md
- src/acceleration/SECURITY.md
- src/acceleration/TRUST.md
- src/access_model/API.md
- src/access_model/ARCHITECTURE.md
- src/access_model/AUDIT.md
- src/access_model/CHANGELOG.md
- src/access_model/DOXYGEN.md
- src/access_model/EMBEDDING.md
- src/access_model/FEATURES.md
- src/access_model/IMPLEMENTATION.md
- src/access_model/MODELING.md
- src/access_model/MODULE_GAPS.md
- src/access_model/MODULE_GUIDE.md
- src/access_model/OPERATIONS.md
- src/access_model/PERFORMANCE_EXPECTATIONS.md
- src/access_model/PRODUCTION_REQUIREMENTS.md
- src/access_model/RESEARCH.md
- src/access_model/RUNBOOK.md
- src/access_model/SECURITY.md
- src/access_model/TRUST.md
- src/access_model/WAVE_B_BENCHMARK_EVIDENCE_BUNDLE.md
- src/ai/API.md
- src/ai/ARCHITECTURE.md
- src/ai/AUDIT.md
- src/ai/CHANGELOG.md
- src/ai/DOXYGEN.md
- src/ai/EMBEDDING.md
- src/ai/FEATURES.md
- src/ai/IMPLEMENTATION.md
- src/ai/MODELING.md
- src/ai/MODULE_GAPS.md
- src/ai/MODULE_GUIDE.md
- src/ai/OPERATIONS.md
- src/ai/PERFORMANCE_EXPECTATIONS.md
- src/ai/PRODUCTION_REQUIREMENTS.md
- src/ai/RESEARCH.md
- src/ai/RUNBOOK.md
- src/ai/SECURITY.md
- src/ai/TRUST.md
- src/ai/WAVE_A_CLOSURE_EVIDENCE_BUNDLE.md
- src/ai/WAVE_B_CLOSURE_EVIDENCE_BUNDLE.md
- src/ai/WAVE_C_CLOSURE_EVIDENCE_BUNDLE.md
- src/ai/WAVE_D_ROADMAP.md
- src/ai_working/ARCHITECTURE.md
- src/ai_working/AUDIT.md
- src/ai_working/CHANGELOG.md
- src/ai_working/MODULE_GAPS.md
- src/ai_working/PERFORMANCE_EXPECTATIONS.md
- src/ai_working/PRODUCTION_REQUIREMENTS.md
- src/ai_working/SECURITY.md
- src/analytics/API.md
- src/analytics/ARCHITECTURE.md
- src/analytics/AUDIT.md
- src/analytics/CHANGELOG.md
- src/analytics/CLOSURE_CHECKLIST.md
- src/analytics/DOXYGEN.md
- src/analytics/EMBEDDING.md
- src/analytics/FEATURES.md
- src/analytics/IMPLEMENTATION.md
- src/analytics/MODELING.md
- src/analytics/MODULE_EVIDENCE.md
- src/analytics/MODULE_GAPS.md
- src/analytics/MODULE_GUIDE.md
- src/analytics/OPERATIONS.md
- src/analytics/PERFORMANCE_EXPECTATIONS.md
- src/analytics/PRODUCTION_REQUIREMENTS.md
- src/analytics/REPRESENTATIVE_HARDWARE_BASELINES.md
- src/analytics/RESEARCH.md
- src/analytics/RUNBOOK.md
- src/analytics/SECURITY.md
- src/analytics/TRUST.md
- src/api/API.md
- src/api/ARCHITECTURE.md
- src/api/AUDIT.md
- src/api/CHANGELOG.md
- src/api/DOXYGEN.md
- src/api/EMBEDDING.md
- src/api/FEATURES.md
- src/api/IMPLEMENTATION.md
- src/api/IMPLEMENTATION_SUMMARY.md
- src/api/MODELING.md
- src/api/MODULE_GAPS.md
- src/api/MODULE_GUIDE.md
- src/api/OPERATIONS.md
- src/api/PERFORMANCE_EXPECTATIONS.md
- src/api/PRODUCTION_REQUIREMENTS.md
- src/api/RESEARCH.md
- src/api/RUNBOOK.md
- src/api/SECURITY.md
- src/api/TRUST.md
- src/aql/API.md
- src/aql/AQL_ASSISTANCE_CONTRACT.md
- src/aql/ARCHITECTURE.md
- src/aql/AUDIT.md
- src/aql/CHANGELOG.md
- src/aql/DOXYGEN.md
- src/aql/EMBEDDING.md
- src/aql/ERROR_RECOVERY_MATRIX.md
- src/aql/FEATURES.md
- src/aql/IMPLEMENTATION.md
- src/aql/MODELING.md
- src/aql/MODULE_GAPS.md
- src/aql/MODULE_GUIDE.md
- src/aql/OPERATIONS.md
- src/aql/PERFORMANCE_EXPECTATIONS.md
- src/aql/PRODUCTION_REQUIREMENTS.md
- src/aql/RESEARCH.md
- src/aql/RUNBOOK.md
- src/aql/SECURITY.md
- src/aql/TESTING_COVERAGE.md
- src/aql/TRUST.md
- src/auth/API.md
- src/auth/ARCHITECTURE.md
- src/auth/ASYNC_AND_DISTRIBUTED_OPERATIONS.md
- src/auth/AUDIT.md
- src/auth/CHANGELOG.md
- src/auth/DOXYGEN.md
- src/auth/EMBEDDING.md
- src/auth/FEATURES.md
- src/auth/IMPLEMENTATION.md
- src/auth/MODELING.md
- src/auth/MODULE_GAPS.md
- src/auth/MODULE_GAPS_BATCH4.md
- src/auth/MODULE_GUIDE.md
- src/auth/OPERATIONS.md
- src/auth/PERFORMANCE_EXPECTATIONS.md
- src/auth/PRODUCTION_REQUIREMENTS.md
- src/auth/RESEARCH.md
- src/auth/RUNBOOK.md
- src/auth/SECURITY.md
- src/auth/TRUST.md
- src/base/API.md
- src/base/ARCHITECTURE.md
- src/base/AUDIT.md
- src/base/CHANGELOG.md
- src/base/DOXYGEN.md
- src/base/EMBEDDING.md
- src/base/FEATURES.md
- src/base/IMPLEMENTATION.md
- src/base/MODELING.md
- src/base/MODULE_GAPS.md
- src/base/MODULE_GUIDE.md
- src/base/OPERATIONS.md
- src/base/PERFORMANCE_EXPECTATIONS.md
- src/base/PRODUCTION_REQUIREMENTS.md
- src/base/RESEARCH.md
- src/base/RUNBOOK.md
- src/base/SECURITY.md
- src/base/TRUST.md
- src/cache/API.md
- src/cache/ARCHITECTURE.md
- src/cache/AUDIT.md
- src/cache/CHANGELOG.md
- src/cache/DOXYGEN.md
- src/cache/EMBEDDING.md
- src/cache/FEATURES.md
- src/cache/IMPLEMENTATION.md
- src/cache/MODELING.md
- ... truncated (1262 more)

## Changed

- .github/workflows/build-mainline.yml
- .github/workflows/reusable-mainline-validation-gates.yml
- BRANCHING_STRATEGY.md
- CHANGELOG.md
- docs/MODULE_EVOLUTION_ISSUE_BLUEPRINT.md
- docs/MODULE_ISSUE_MASTER_CATALOG.md
- docs/MODULE_ISSUE_PORTFOLIO_BATCH_1.md
- docs/MODULE_ISSUE_PORTFOLIO_BATCH_2.md
- docs/analysis/ANALYSE_IMPLEMENTIERUNGS_ROADMAP.md
- docs/code_maturity_report.md
- docs/governance/ROOT_HYGIENE_POLICY.md
- docs/performance/BENCHMARK_RUNBOOK.md
- docs/release/MACOS_LANE_GA_CHECKLIST.md
- docs/reports/BENCHMARK_PERFORMANCE_EVALUATION_2026-11-09.md
- docs/website/README.md
- docs/website/pages/developer.md
- docs/website/pages/enterprise.md
- docs/website/pages/kritis-airgap.md
- docs/website/pages/militaer-verteidigung.md
- docs/website/pages/themisdb.md
- include/acceleration/ai_hardware_dispatcher.h
- include/acceleration/batch_validator.h
- include/acceleration/break_even_validator.h
- include/acceleration/compute_backend.h
- include/acceleration/compute_future.h
- include/acceleration/compute_graph.h
- include/acceleration/cpu_backend.h
- include/acceleration/cuda_backend.h
- include/acceleration/device_manager.h
- include/acceleration/error_codes.h
- include/acceleration/error_context.h
- include/acceleration/faiss_gpu_backend.h
- include/acceleration/fp16_vector_kernels.h
- include/acceleration/geo_acceleration_bridge.h
- include/acceleration/graph_kernel_classification.h
- include/acceleration/graphics_backends.h
- include/acceleration/hip_backend.h
- include/acceleration/kernel_invocation.h
- include/acceleration/metrics/backend_metrics.h
- include/acceleration/metrics/metrics_collector.h
- include/acceleration/multi_gpu_backend.h
- include/acceleration/nccl_vector_backend.h
- include/acceleration/opencl_backend.h
- include/acceleration/quantized_backend.h
- include/acceleration/raii/cuda_raii.h
- include/acceleration/raii/hip_raii.h
- include/acceleration/raii/opencl_raii.h
- include/acceleration/raii/vulkan_raii.h
- include/acceleration/rccl_vector_backend.h
- include/acceleration/shader_integrity.h
- include/acceleration/tensor_core_matmul.h
- include/acceleration/vec_knn.h
- include/acceleration/vllm_resource_manager.h
- include/acceleration/vulkan_backend.h
- include/acceleration/zluda_backend.h
- include/analytics/aggregation.h
- include/analytics/analytics_export.h
- include/analytics/anomaly_detection.h
- include/analytics/arrow_export.h
- include/analytics/arrow_flight.h
- include/analytics/automl.h
- include/analytics/cep_engine.h
- include/analytics/columnar_execution.h
- include/analytics/detail/lru_cache.h
- include/analytics/detail/ring_buffer.h
- include/analytics/detail/stats.h
- include/analytics/diff_engine.h
- include/analytics/expert_system_engine.h
- include/analytics/forecasting.h
- include/analytics/incremental_view.h
- include/analytics/jit_aggregation.h
- include/analytics/knowledge_base.h
- include/analytics/lora_pattern_classifier.h
- include/analytics/ml_serving.h
- include/analytics/model_serving.h
- include/analytics/nlp_text_analyzer.h
- include/analytics/olap.h
- include/analytics/process_mining.h
- include/analytics/process_pattern_matcher.h
- include/analytics/streaming_join.h
- include/analytics/streaming_window.h
- include/analytics/thread_guard.h
- include/analytics/time_series.h
- include/api/api_error_taxonomy.h
- include/api/api_gateway_hook.h
- include/api/api_transport_policy.h
- include/api/api_version_router.h
- include/api/aql_utils.h
- include/api/correlation_id.h
- include/api/geo_index_hooks.h
- include/api/graphql_audit_logger.h
- include/api/graphql_cache.h
- include/api/graphql_metrics.h
- include/api/graphql_schema_builder.h
- include/api/graphql_ws_handler.h
- include/api/grpc_bridge.h
- include/api/grpc_server.h
- include/api/http_handler.h
- include/api/persisted_queries.h
- include/api/rate_limiter.h
- include/api/subscription_multiplexer.h
- include/api/themisdb_grpc_service.h
- include/api/themisdb_grpc_service_factory.h
- include/api/tracing_middleware.h
- include/api/websocket_handler.h
- include/api/ws_handler.h
- include/aql/aql_agent.h
- include/aql/aql_autocomplete.h
- include/aql/aql_confidence_scorer.h
- include/aql/aql_conversation_context.h
- include/aql/aql_error_types.h
- include/aql/aql_fewshot_example_library.h
- include/aql/aql_ingestion_bridge.h
- include/aql/aql_lora_finetuner.h
- include/aql/aql_migration_assistant.h
- include/aql/aql_model_router.h
- include/aql/aql_optimizer_advisor.h
- include/aql/aql_query_builder.h
- include/aql/aql_query_diff_explainer.h
- include/aql/aql_query_template_library.h
- include/aql/aql_query_validator.h
- include/aql/aql_rollback_suggester.h
- include/aql/aql_schema_provider.h
- include/aql/aql_syntax_highlighter.h
- include/aql/aql_token_stream.h
- include/aql/classify_bridge.h
- include/aql/docs_assistant_functions.h
- include/aql/iasync_llm_backend.h
- include/aql/llm_aql_embedding_bridge.h
- include/aql/llm_error_codes.h
- include/aql/llm_metrics_collector.h
- include/aql/llm_semantic_validator.h
- include/aql/llm_timeout_manager.h
- include/aql/llm_token_estimator.h
- include/aql/llm_validation_pipeline.h
- include/aql/multimodal_infer_request.h
- include/auth/api_key_authenticator.h
- include/auth/auth_audit_logger.h
- include/auth/auth_error.h
- include/auth/auth_event_bus.h
- include/auth/auth_metrics.h
- include/auth/auth_rate_limiter.h
- include/auth/auth_worker_thread_pool.h
- include/auth/authorization_policy.h
- include/auth/distributed_token_blacklist.h
- include/auth/eid_authenticator.h
- include/auth/federated_identity_manager.h
- include/auth/gssapi_authenticator.h
- include/auth/http_auth_async.h
- include/auth/jwks_security.h
- include/auth/jwks_validator.h
- include/auth/jwt_key_rotation_manager.h
- include/auth/kerberos_security.h
- include/auth/ldap_authenticator.h
- include/auth/ldap_connection_pool.h
- include/auth/mfa_authenticator.h
- include/auth/oauth_device_flow.h
- include/auth/oauth_pkce_flow.h
- include/auth/oidc_provider.h
- include/auth/passkey_authenticator.h
- include/auth/password_policy.h
- include/auth/principal_validator.h
- include/auth/rate_limiter_backend.h
- include/auth/redis_token_blacklist.h
- include/auth/rocksdb_token_blacklist.h
- include/auth/secure_memory.h
- include/auth/session_manager.h
- include/auth/token_blacklist.h
- include/auth/totp_secret_encryption.h
- include/auth/webauthn_authenticator.h
- include/auth/zero_trust_auth_verifier.h
- include/cache/adaptive_query_cache.h
- include/cache/adaptive_ttl_policy.h
- include/cache/aligned_vector_allocator.h
- include/cache/arc_cache.h
- include/cache/bounded_lru_cache.h
- include/cache/cache_eviction_policy.h
- include/cache/cache_hit_rate_slo_monitor.h
- include/cache/cache_interfaces.h
- include/cache/cache_manager.h
- include/cache/cache_metrics.h
- include/cache/cache_partition.h
- include/cache/cache_provider.h
- include/cache/cache_replication.h
- include/cache/cache_replication_coordinator.h
- include/cache/distributed_eviction.h
- include/cache/embedding_cache.h
- include/cache/enhanced_query_cache.h
- include/cache/eviction.h
- include/cache/eviction_listener.h
- include/cache/eviction_policy.h
- include/cache/grpc_remote_cache_peer.h
- include/cache/l1_tinylfu_cache.h
- include/cache/l3_encryption_config.h
- include/cache/lru_cache.h
- include/cache/predictive_prefetcher.h
- include/cache/redis_tls_config.h
- include/cache/request_coalescer.h
- include/cache/result_cache.h
- include/cache/semantic_cache.h
- ... truncated (857 more)

## 2026-11-27 historical generator delta

- Added: 0
- Removed: 0
- Changed: 11

Changed paths:

- ai_context/developer_llm_wiki/GRAPH.md
- ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md
- include/content/content_manager.h
- include/index/approximate_radius_search.h
- include/index/graph_index.h
- include/index/property_graph.h
- include/index/vector_index.h
- include/ingestion/ingestion_sinks.h
- include/server/vector_api_handler.h
- scripts/ai-dev-llm-wiki-sync.py
- src/index/ROADMAP.md
