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

## Summary

- Added: 4
- Removed: 0
- Changed: 136

## Added

- ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md
- docs/architecture/ADR-excerpt-knowledge-entities.md
- docs/architecture/EXCERPT_DATA_CONTRACTS.md
- docs/production/RUNBOOKS/DRILL_RECORD_TEMPLATE.md

## Removed

- none

## Changed

- .github/workflows/build-sanitizer-nightly.yml
- .github/workflows/gate-pr-doc-metadata.yml
- .github/workflows/gate-release-benchmark-validation.yml
- .github/workflows/release-build-matrix.yml
- .github/workflows/reusable-cmake-build.yml
- AI_WIKI_INTEGRATION_PLAYBOOK.md
- CHANGELOG.md
- DOCUMENTATION_GOVERNANCE.md
- RELEASE_STRATEGY.md
- ROADMAP.md
- VERSIONING.md
- ai_context/COPILOT_INSTRUCTIONS.md
- ai_context/api_contracts/storage.md
- ai_context/api_contracts/transaction.md
- ai_context/developer_llm_wiki/DISTRIBUTED_TENSOR.md
- ai_context/developer_llm_wiki/GRAPH.md
- ai_context/developer_llm_wiki/IMPORTERS.md
- ai_context/developer_llm_wiki/LLM_SKILLS.md
- ai_context/developer_llm_wiki/STORAGE.md
- ai_context/developer_llm_wiki/UPDATES.md
- ai_context/developer_llm_wiki/USER_STORAGE_ENCRYPTED.md
- docs/OPERATIONS.md
- docs/code_maturity_report.md
- docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md
- docs/de/scheduled_edge_refresh.md
- docs/performance/BENCHMARK_RUNBOOK.md
- docs/production/DISASTER_RECOVERY_PLAN.md
- docs/production/README.md
- docs/production/RUNBOOKS/FAILOVER_RUNBOOK.md
- docs/production/RUNBOOKS/RESTORE_RUNBOOK.md
- include/content/content_manager.h
- include/graph/scheduled_edge_refresh.h
- include/index/ann_index.h
- include/index/approximate_radius_search.h
- include/index/graph_index.h
- include/index/property_graph.h
- include/index/vector_auto_buffer.h
- include/index/vector_index.h
- include/ingestion/ingestion_sinks.h
- include/llama_cpp/llama_cpp_plugin.h
- include/llm/embedded_llm.h
- include/llm/llama_wrapper.h
- include/llm/llm_api_contract.h
- include/llm/llm_plugin_interface.h
- include/llm/llm_plugin_manager.h
- include/observability/provenance_store.h
- include/query/cte_subquery.h
- include/query/query_engine.h
- include/query/query_resource_limits.h
- include/query/request_context.h
- include/security/pki_key_provider.h
- include/server/buffer_api_handler.h
- include/server/buffer_binary_protocol.h
- include/server/http_server.h
- include/server/query_api_handler.h
- include/server/vector_api_handler.h
- include/sharding/cross_shard_transaction.h
- include/sharding/raft_two_phase_commit_decision_store.h
- include/sharding/two_phase_commit_coordinator.h
- include/sharding/two_phase_commit_participant.h
- include/storage/base_entity.h
- include/storage/rocksdb_wrapper.h
- include/tensor/utr_converter.h
- include/transaction/global_transaction_manager.h
- include/transaction/recoverable_two_phase_coordinator.h
- include/transaction/transaction_manager.h
- include/transaction/two_phase_commit_wal_recovery.h
- scripts/ai-dev-llm-wiki-sync.py
- src/acceleration/ROADMAP.md
- src/ai/ROADMAP.md
- src/analytics/ROADMAP.md
- src/api/ROADMAP.md
- src/base/ROADMAP.md
- src/cache/ROADMAP.md
- src/cdc/README.md
- src/cdc/ROADMAP.md
- src/chaos/ROADMAP.md
- src/chimera/ROADMAP.md
- src/content/ROADMAP.md
- src/core/ROADMAP.md
- src/distributed_knowledge/ROADMAP.md
- src/distributed_tensor/ROADMAP.md
- src/execution/ROADMAP.md
- src/exporters/ROADMAP.md
- src/failover/README.md
- src/failover/ROADMAP.md
- src/governance/ROADMAP.md
- src/gpu/ROADMAP.md
- src/graph/ROADMAP.md
- src/importers/ROADMAP.md
- src/index/FUTURE_ENHANCEMENTS.md
- src/index/ROADMAP.md
- src/ingestion/ROADMAP.md
- src/llama_cpp/FUTURE_ENHANCEMENTS.md
- src/llama_cpp/README.md
- src/llama_cpp/ROADMAP.md
- src/llm/FUTURE_ENHANCEMENTS.md
- src/llm/ROADMAP.md
- src/llm_streaming/ROADMAP.md
- src/llm_wiki/FUTURE_ENHANCEMENTS.md
- src/llm_wiki/README.md
- src/llm_wiki/ROADMAP.md
- src/maintenance/ROADMAP.md
- src/metadata/ROADMAP.md
- src/network/ROADMAP.md
- src/performance/ROADMAP.md
- src/plugins/ROADMAP.md
- src/process/ROADMAP.md
- src/projects/ROADMAP.md
- src/query/ROADMAP.md
- src/rag/ROADMAP.md
- src/replication/ROADMAP.md
- src/rpc_grpc/ROADMAP.md
- src/scheduler/ROADMAP.md
- src/scraper/ROADMAP.md
- src/search/ROADMAP.md
- src/server/ROADMAP.md
- src/sharding/FUTURE_ENHANCEMENTS.md
- src/sharding/ROADMAP.md
- src/stable_diffusion/ROADMAP.md
- src/storage/FUTURE_ENHANCEMENTS.md
- src/storage/README.md
- src/storage/ROADMAP.md
- src/temporal/ROADMAP.md
- src/tensor/ROADMAP.md
- src/themis/ROADMAP.md
- src/timeseries/ROADMAP.md
- src/toolbox/ROADMAP.md
- src/transaction/README.md
- src/transaction/ROADMAP.md
- src/updates/ROADMAP.md
- src/user_storage_encrypted/ROADMAP.md
- src/utils/ROADMAP.md
- src/vector_search/ROADMAP.md
- src/voice/ROADMAP.md
- src/whisper/ROADMAP.md
