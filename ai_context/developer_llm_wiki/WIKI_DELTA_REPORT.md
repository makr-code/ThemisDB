---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Delta Report

Datum: 2026-12-01
Status: Active

## Summary

- Added: 17
- Removed: 1
- Changed: 114

## Added

- .github/workflows/maintenance-ctest-evidence-monitor.yml
- .github/workflows/maintenance-developer-diaries.yml
- ai_context/api_contracts/excerpt_api_contracts.md
- ai_context/developer_llm_wiki/LLM_L_WIKI.md
- docs/operations/DEVELOPER_DIARY_SYNC.md
- include/agent_skills/skill_registry.h
- include/excerpt/excerpt_draft.h
- include/excerpt/knowledge_entity.h
- include/excerpt/synthesis_draft.h
- include/llm/inference_admission.h
- include/llm/skill_tool_adapter.h
- scripts/developer_diary_sync.py
- src/agent_skills/README.md
- src/agent_skills/ROADMAP.md
- src/excerpt/README.md
- src/llm_l_wiki/FUTURE_ENHANCEMENTS.md
- src/llm_l_wiki/README.md

## Removed

- include/llm/skill_registry.h

## Changed

- .github/workflows/build-mainline.yml
- .github/workflows/build-sanitizer-nightly.yml
- .github/workflows/release-build-matrix.yml
- .github/workflows/release-nightly.yml
- .github/workflows/reusable-cmake-build.yml
- .github/workflows/reusable-mainline-validation-gates.yml
- .github/workflows/reusable-pr-build-components-gate.yml
- .github/workflows/security-fuzzing.yml
- CHANGELOG.md
- ROADMAP.md
- ai_context/api_contracts/README.md
- ai_context/api_contracts/llm.md
- ai_context/api_contracts/storage.md
- ai_context/api_contracts/transaction.md
- ai_context/developer_llm_wiki/LLM_SKILLS.md
- ai_context/developer_llm_wiki/PROMPT_ENGINEERING.md
- ai_context/developer_llm_wiki/STORAGE.md
- docs/architecture/ADR-excerpt-knowledge-entities.md
- docs/architecture/EXCERPT_DATA_CONTRACTS.md
- docs/code_maturity_report.md
- docs/operations/README.md
- docs/packaging/runtime-layout.md
- docs/performance/BENCHMARK_RUNBOOK.md
- include/analytics/automl.h
- include/analytics/model_serving.h
- include/failover/auto_failover_manager.h
- include/llama_cpp/llama_cpp_plugin.h
- include/llm/llama_wrapper.h
- include/llm/llm_api_contract.h
- include/llm/llm_plugin_interface.h
- include/llm/llm_plugin_manager.h
- include/llm/llm_response_cache.h
- include/llm/lora_framework/lora_orchestrator.h
- include/llm/lora_framework/training_snapshot.h
- include/llm/multi_lora_manager.h
- include/llm/task_decomposer.h
- include/llm_wiki/llm_wiki_plugin_interface.h
- include/query/continuous_query_engine_impl.h
- include/server/entity_api_handler.h
- include/server/http_server.h
- include/sharding/cross_shard_transaction.h
- include/sharding/stream_protocol.h
- include/sharding/wal_manager.h
- include/storage/base_entity.h
- include/storage/mvcc_snapshot_pins.h
- include/storage/mvcc_store.h
- include/storage/rocksdb_wrapper.h
- include/storage/wal_storage.h
- include/tensor/adapter_repository.h
- include/tensor/compression_strategy.h
- include/tensor/tensor_fingerprint_graph.h
- include/tensor/tensor_index_manager.h
- include/tensor/tensor_mid_layer.h
- include/tensor/tensor_routing_strategy.h
- include/transaction/distributed_transaction_manager.h
- include/transaction/global_transaction_manager.h
- include/transaction/transaction_manager.h
- include/utils/audit_logger.h
- include/wikipedia/llm_wiki_plugin_impl.h
- scripts/ai-dev-llm-wiki-sync.py
- src/acceleration/ROADMAP.md
- src/access_model/ROADMAP.md
- src/analytics/FUTURE_ENHANCEMENTS.md
- src/analytics/ROADMAP.md
- src/api/ROADMAP.md
- src/aql/ROADMAP.md
- src/auth/ROADMAP.md
- src/cache/ROADMAP.md
- src/config/ROADMAP.md
- src/document/ROADMAP.md
- src/execution/ROADMAP.md
- src/exporters/ROADMAP.md
- src/failover/ROADMAP.md
- src/geo/ROADMAP.md
- src/governance/ROADMAP.md
- src/gpu/ROADMAP.md
- src/image_analysis/ROADMAP.md
- src/importers/ROADMAP.md
- src/ingestion/ROADMAP.md
- src/llama_cpp/ROADMAP.md
- src/llm/FUTURE_ENHANCEMENTS.md
- src/llm/ROADMAP.md
- src/llm_l_wiki/ROADMAP.md
- src/llm_streaming/ROADMAP.md
- src/llm_wiki/README.md
- src/llm_wiki/ROADMAP.md
- src/maintenance/ROADMAP.md
- src/metadata/ROADMAP.md
- src/network/ROADMAP.md
- src/observability/ROADMAP.md
- src/onnx_clip/ROADMAP.md
- src/process/ROADMAP.md
- src/projects/ROADMAP.md
- src/prompt_engineering/ROADMAP.md
- src/query/README.md
- src/rag/ROADMAP.md
- src/replication/ROADMAP.md
- src/retrieval/ROADMAP.md
- src/rpc_grpc/ROADMAP.md
- src/scheduler/ROADMAP.md
- src/server/FUTURE_ENHANCEMENTS.md
- src/server/ROADMAP.md
- src/sharding/ROADMAP.md
- src/stable_diffusion/ROADMAP.md
- src/storage/FUTURE_ENHANCEMENTS.md
- src/storage/README.md
- src/storage/ROADMAP.md
- src/tensor/ROADMAP.md
- src/toolbox/ROADMAP.md
- src/training/ROADMAP.md
- src/transaction/ROADMAP.md
- src/updates/ROADMAP.md
- src/voice/ROADMAP.md
- src/whisper/ROADMAP.md
