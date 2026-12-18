---
Author: "ThemisDB Contributors"
Created: "2026-09-24"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Actions deterministic Markdown scanner"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Future Enhancements - Source Root

<!-- Status: generated aggregate plus human-maintained governance -->
<!-- Links: README.md · ROADMAP.md · ARCHITECTURE.md -->

## Scope

- improvements to source-root aggregation, cross-module documentation governance, and analysis workflows
- alignment work between module-local docs and source-root summary artifacts

## Design Constraints

- root-level docs must not replace module-local source-of-truth contracts.
- aggregation artifacts must stay clearly distinguished from owning implementation docs.
- inventory and matrix semantics must remain explicit for module rows versus the <root> row.
- module checkbox state is the only input to generated future backlog counts.

## Required Interfaces

| Interface | Requirement |
|---|---|
| root inventory docs | reflect current source-root and module aggregation semantics |
| root summary docs | explain the relationship between module-local docs and cross-module summaries |
| analysis artifacts | remain clearly labeled as review/planning aids rather than runtime contracts |

## Implementation Notes

- keep root-level summaries synchronized with inventory semantics and module counts.
- document root-level cross-module artifacts explicitly in navigation docs.
- tighten wording where earlier summaries implied only module directories under src mattered.
- refresh the managed aggregate through `scripts/developer_diary_sync.py --render-backlogs`.

## Test Strategy

- regenerate developer-doc inventory after root-level doc changes.
- verify filename matrix still represents <root> separately from module rows.
- cross-check root summaries against a representative sample of current module-local docs.

## Performance Targets

- no runtime performance target; this file governs documentation and aggregation quality.
- inventory regeneration should remain deterministic and reproducible.

## Security / Reliability

- prevent governance drift between root summaries and module-local docs.
- keep security-sensitive aggregation wording aligned with current audits.
- avoid ambiguous wording that conflates module rows and root-level summary docs.

<!-- source-future-enhancements-managed:start -->

## Generated Module Future-Enhancement Backlog

> Generated: 2026-12-18 · Source SHA: `4846aa67c9c4aeb60f83e0c5b3cb7c667e3aec84`

This managed section consolidates explicit future-enhancement checkboxes from `src/*/FUTURE_ENHANCEMENTS.md`; governance text outside this section remains human-maintained.

- Modules scanned: **75**
- Extracted `FUTURE_ENHANCEMENTS.md` entries: **134**
- Open: **131** · in progress: **3** · uncertain/blocked: **0**

Counts describe checkbox state in module-owned documents. They do not prove implementation, execution, acceptance, or release readiness.

| Module | Open | In progress | Uncertain/blocked | Active total | Source |
|---|---:|---:|---:|---:|---|
| `llm_wiki` | 33 | 0 | 0 | **33** | [FUTURE_ENHANCEMENTS.md](llm_wiki/FUTURE_ENHANCEMENTS.md) |
| `observability` | 14 | 0 | 0 | **14** | [FUTURE_ENHANCEMENTS.md](observability/FUTURE_ENHANCEMENTS.md) |
| `core` | 11 | 0 | 0 | **11** | [FUTURE_ENHANCEMENTS.md](core/FUTURE_ENHANCEMENTS.md) |
| `ingestion` | 11 | 0 | 0 | **11** | [FUTURE_ENHANCEMENTS.md](ingestion/FUTURE_ENHANCEMENTS.md) |
| `server` | 9 | 1 | 0 | **10** | [FUTURE_ENHANCEMENTS.md](server/FUTURE_ENHANCEMENTS.md) |
| `query` | 7 | 0 | 0 | **7** | [FUTURE_ENHANCEMENTS.md](query/FUTURE_ENHANCEMENTS.md) |
| `security` | 7 | 0 | 0 | **7** | [FUTURE_ENHANCEMENTS.md](security/FUTURE_ENHANCEMENTS.md) |
| `acceleration` | 6 | 0 | 0 | **6** | [FUTURE_ENHANCEMENTS.md](acceleration/FUTURE_ENHANCEMENTS.md) |
| `image_analysis` | 5 | 0 | 0 | **5** | [FUTURE_ENHANCEMENTS.md](image_analysis/FUTURE_ENHANCEMENTS.md) |
| `network` | 5 | 0 | 0 | **5** | [FUTURE_ENHANCEMENTS.md](network/FUTURE_ENHANCEMENTS.md) |
| `sharding` | 5 | 0 | 0 | **5** | [FUTURE_ENHANCEMENTS.md](sharding/FUTURE_ENHANCEMENTS.md) |
| `transaction` | 5 | 0 | 0 | **5** | [FUTURE_ENHANCEMENTS.md](transaction/FUTURE_ENHANCEMENTS.md) |
| `rag` | 4 | 0 | 0 | **4** | [FUTURE_ENHANCEMENTS.md](rag/FUTURE_ENHANCEMENTS.md) |
| `ai` | 3 | 0 | 0 | **3** | [FUTURE_ENHANCEMENTS.md](ai/FUTURE_ENHANCEMENTS.md) |
| `graph` | 2 | 0 | 0 | **2** | [FUTURE_ENHANCEMENTS.md](graph/FUTURE_ENHANCEMENTS.md) |
| `index` | 2 | 0 | 0 | **2** | [FUTURE_ENHANCEMENTS.md](index/FUTURE_ENHANCEMENTS.md) |
| `llm` | 2 | 0 | 0 | **2** | [FUTURE_ENHANCEMENTS.md](llm/FUTURE_ENHANCEMENTS.md) |
| `aql` | 0 | 1 | 0 | **1** | [FUTURE_ENHANCEMENTS.md](aql/FUTURE_ENHANCEMENTS.md) |
| `storage` | 0 | 1 | 0 | **1** | [FUTURE_ENHANCEMENTS.md](storage/FUTURE_ENHANCEMENTS.md) |
| `access_model` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](access_model/FUTURE_ENHANCEMENTS.md) |
| `ai_working` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](ai_working/FUTURE_ENHANCEMENTS.md) |
| `analytics` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](analytics/FUTURE_ENHANCEMENTS.md) |
| `api` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](api/FUTURE_ENHANCEMENTS.md) |
| `auth` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](auth/FUTURE_ENHANCEMENTS.md) |
| `base` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](base/FUTURE_ENHANCEMENTS.md) |
| `cache` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](cache/FUTURE_ENHANCEMENTS.md) |
| `cdc` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](cdc/FUTURE_ENHANCEMENTS.md) |
| `chaos` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](chaos/FUTURE_ENHANCEMENTS.md) |
| `chimera` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](chimera/FUTURE_ENHANCEMENTS.md) |
| `config` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](config/FUTURE_ENHANCEMENTS.md) |
| `content` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](content/FUTURE_ENHANCEMENTS.md) |
| `distributed_knowledge` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](distributed_knowledge/FUTURE_ENHANCEMENTS.md) |
| `distributed_tensor` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](distributed_tensor/FUTURE_ENHANCEMENTS.md) |
| `document` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](document/FUTURE_ENHANCEMENTS.md) |
| `ethics_ai` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](ethics_ai/FUTURE_ENHANCEMENTS.md) |
| `evaluation` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](evaluation/FUTURE_ENHANCEMENTS.md) |
| `excerpt` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](excerpt/FUTURE_ENHANCEMENTS.md) |
| `execution` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](execution/FUTURE_ENHANCEMENTS.md) |
| `exporters` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](exporters/FUTURE_ENHANCEMENTS.md) |
| `failover` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](failover/FUTURE_ENHANCEMENTS.md) |
| `geo` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](geo/FUTURE_ENHANCEMENTS.md) |
| `governance` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](governance/FUTURE_ENHANCEMENTS.md) |
| `gpu` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](gpu/FUTURE_ENHANCEMENTS.md) |
| `importers` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](importers/FUTURE_ENHANCEMENTS.md) |
| `llama_cpp` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](llama_cpp/FUTURE_ENHANCEMENTS.md) |
| `llm_l_wiki` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](llm_l_wiki/FUTURE_ENHANCEMENTS.md) |
| `llm_streaming` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](llm_streaming/FUTURE_ENHANCEMENTS.md) |
| `maintenance` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](maintenance/FUTURE_ENHANCEMENTS.md) |
| `metadata` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](metadata/FUTURE_ENHANCEMENTS.md) |
| `onnx_clip` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](onnx_clip/FUTURE_ENHANCEMENTS.md) |
| `performance` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](performance/FUTURE_ENHANCEMENTS.md) |
| `plugins` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](plugins/FUTURE_ENHANCEMENTS.md) |
| `process` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](process/FUTURE_ENHANCEMENTS.md) |
| `projects` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](projects/FUTURE_ENHANCEMENTS.md) |
| `prompt_engineering` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](prompt_engineering/FUTURE_ENHANCEMENTS.md) |
| `replication` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](replication/FUTURE_ENHANCEMENTS.md) |
| `retrieval` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](retrieval/FUTURE_ENHANCEMENTS.md) |
| `rpc_grpc` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](rpc_grpc/FUTURE_ENHANCEMENTS.md) |
| `scheduler` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](scheduler/FUTURE_ENHANCEMENTS.md) |
| `scraper` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](scraper/FUTURE_ENHANCEMENTS.md) |
| `search` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](search/FUTURE_ENHANCEMENTS.md) |
| `stable_diffusion` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](stable_diffusion/FUTURE_ENHANCEMENTS.md) |
| `temporal` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](temporal/FUTURE_ENHANCEMENTS.md) |
| `tensor` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](tensor/FUTURE_ENHANCEMENTS.md) |
| `themis` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](themis/FUTURE_ENHANCEMENTS.md) |
| `timeseries` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](timeseries/FUTURE_ENHANCEMENTS.md) |
| `toolbox` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](toolbox/FUTURE_ENHANCEMENTS.md) |
| `training` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](training/FUTURE_ENHANCEMENTS.md) |
| `updates` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](updates/FUTURE_ENHANCEMENTS.md) |
| `user_storage_encrypted` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](user_storage_encrypted/FUTURE_ENHANCEMENTS.md) |
| `utils` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](utils/FUTURE_ENHANCEMENTS.md) |
| `vector_search` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](vector_search/FUTURE_ENHANCEMENTS.md) |
| `voice` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](voice/FUTURE_ENHANCEMENTS.md) |
| `whisper` | 0 | 0 | 0 | **0** | [FUTURE_ENHANCEMENTS.md](whisper/FUTURE_ENHANCEMENTS.md) |

## Highest active backlog

This ranking is calculated from explicit open plus in-progress checkboxes in `src/*/FUTURE_ENHANCEMENTS.md` only.

1. `llm_wiki` — **33 active** (33 open, 0 in progress)
2. `observability` — **14 active** (14 open, 0 in progress)
3. `core` — **11 active** (11 open, 0 in progress)
4. `ingestion` — **11 active** (11 open, 0 in progress)
5. `server` — **10 active** (9 open, 1 in progress)
6. `query` — **7 active** (7 open, 0 in progress)
7. `security` — **7 active** (7 open, 0 in progress)
8. `acceleration` — **6 active** (6 open, 0 in progress)
9. `image_analysis` — **5 active** (5 open, 0 in progress)
10. `network` — **5 active** (5 open, 0 in progress)
11. `sharding` — **5 active** (5 open, 0 in progress)
12. `transaction` — **5 active** (5 open, 0 in progress)
13. `rag` — **4 active** (4 open, 0 in progress)
14. `ai` — **3 active** (3 open, 0 in progress)
15. `graph` — **2 active** (2 open, 0 in progress)

Full task context, supported-module gaps, and deduplicated cross-document tasks are available in [DEVELOPER_DIARIES.md](DEVELOPER_DIARIES.md).

<!-- source-future-enhancements-managed:end -->
