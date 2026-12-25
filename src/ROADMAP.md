> **Roadmap-Hinweis:** Modul-Roadmaps sind die kanonische Quelle. Dieses Dokument
> enthält ausschließlich den automatisiert erzeugten, repository-weiten Stand.

**Author:** ThemisDB Contributors
**Created:** 2026-09-30
**Last Updated:** 2026-12-24
**Status:** active
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Actions deterministic Markdown scanner
**Human_Review:** false
**Human_Author:** ThemisDB Contributors

> Exact model backend not verifiable from final document text alone.

# ThemisDB — Consolidated Source Roadmap

## Purpose

This aggregate provides the current source-backed development backlog across
`src/*/ROADMAP.md`. It is generated from module-owned checkbox state and must not
be used as evidence that an implementation, test, benchmark, acceptance gate,
release or security claim has been verified.

## Authority and refresh

- Implementation status and acceptance criteria are owned by
  `src/<module>/ROADMAP.md`.
- The managed section below is refreshed by
  `scripts/developer_diary_sync.py --render-backlogs`.
- Detailed, deduplicated task context is published in
  [DEVELOPER_DIARIES.md](DEVELOPER_DIARIES.md).
- Refresh proposals are review-only and require a human-reviewed Draft PR.
- Text outside the managed markers is maintained manually.

<!-- source-roadmap-managed:start -->

## Generated Module Roadmap Status

> Generated: 2026-12-24 · Source SHA: `c6508804e6e6904b02200089a62425587f90ffc9`

This managed section consolidates current checkbox posture from `src/*/ROADMAP.md`. Detailed implementation state and acceptance criteria remain in each module roadmap.

- Modules scanned: **75**
- Extracted `ROADMAP.md` entries: **3157**
- Open: **2319** · in progress: **731** · uncertain/blocked: **101**

Counts describe checkbox state in module-owned documents. They do not prove implementation, execution, acceptance, or release readiness.

| Module | Open | In progress | Uncertain/blocked | Active total | Source |
|---|---:|---:|---:|---:|---|
| `query` | 60 | 47 | 4 | **107** | [ROADMAP.md](query/ROADMAP.md) |
| `transaction` | 55 | 47 | 7 | **102** | [ROADMAP.md](transaction/ROADMAP.md) |
| `rag` | 53 | 47 | 0 | **100** | [ROADMAP.md](rag/ROADMAP.md) |
| `llm_wiki` | 66 | 14 | 1 | **80** | [ROADMAP.md](llm_wiki/ROADMAP.md) |
| `server` | 40 | 40 | 0 | **80** | [ROADMAP.md](server/ROADMAP.md) |
| `index` | 41 | 36 | 1 | **77** | [ROADMAP.md](index/ROADMAP.md) |
| `llm` | 36 | 40 | 1 | **76** | [ROADMAP.md](llm/ROADMAP.md) |
| `tensor` | 52 | 18 | 0 | **70** | [ROADMAP.md](tensor/ROADMAP.md) |
| `training` | 66 | 4 | 0 | **70** | [ROADMAP.md](training/ROADMAP.md) |
| `importers` | 65 | 0 | 0 | **65** | [ROADMAP.md](importers/ROADMAP.md) |
| `config` | 60 | 0 | 0 | **60** | [ROADMAP.md](config/ROADMAP.md) |
| `acceleration` | 26 | 33 | 4 | **59** | [ROADMAP.md](acceleration/ROADMAP.md) |
| `analytics` | 48 | 10 | 0 | **58** | [ROADMAP.md](analytics/ROADMAP.md) |
| `gpu` | 36 | 22 | 0 | **58** | [ROADMAP.md](gpu/ROADMAP.md) |
| `llm_streaming` | 55 | 3 | 0 | **58** | [ROADMAP.md](llm_streaming/ROADMAP.md) |
| `image_analysis` | 55 | 2 | 0 | **57** | [ROADMAP.md](image_analysis/ROADMAP.md) |
| `storage` | 24 | 31 | 1 | **55** | [ROADMAP.md](storage/ROADMAP.md) |
| `access_model` | 35 | 16 | 0 | **51** | [ROADMAP.md](access_model/ROADMAP.md) |
| `distributed_tensor` | 23 | 28 | 3 | **51** | [ROADMAP.md](distributed_tensor/ROADMAP.md) |
| `projects` | 50 | 1 | 0 | **51** | [ROADMAP.md](projects/ROADMAP.md) |
| `content` | 50 | 0 | 0 | **50** | [ROADMAP.md](content/ROADMAP.md) |
| `stable_diffusion` | 43 | 7 | 4 | **50** | [ROADMAP.md](stable_diffusion/ROADMAP.md) |
| `ethics_ai` | 37 | 12 | 0 | **49** | [ROADMAP.md](ethics_ai/ROADMAP.md) |
| `geo` | 42 | 7 | 0 | **49** | [ROADMAP.md](geo/ROADMAP.md) |
| `sharding` | 25 | 22 | 7 | **47** | [ROADMAP.md](sharding/ROADMAP.md) |
| `api` | 33 | 12 | 6 | **45** | [ROADMAP.md](api/ROADMAP.md) |
| `whisper` | 43 | 2 | 4 | **45** | [ROADMAP.md](whisper/ROADMAP.md) |
| `cdc` | 32 | 12 | 0 | **44** | [ROADMAP.md](cdc/ROADMAP.md) |
| `search` | 26 | 18 | 0 | **44** | [ROADMAP.md](search/ROADMAP.md) |
| `vector_search` | 36 | 8 | 0 | **44** | [ROADMAP.md](vector_search/ROADMAP.md) |
| `execution` | 41 | 0 | 0 | **41** | [ROADMAP.md](execution/ROADMAP.md) |
| `updates` | 39 | 2 | 0 | **41** | [ROADMAP.md](updates/ROADMAP.md) |
| `llm_l_wiki` | 40 | 0 | 0 | **40** | [ROADMAP.md](llm_l_wiki/ROADMAP.md) |
| `observability` | 31 | 9 | 0 | **40** | [ROADMAP.md](observability/ROADMAP.md) |
| `scraper` | 39 | 1 | 0 | **40** | [ROADMAP.md](scraper/ROADMAP.md) |
| `aql` | 36 | 2 | 0 | **38** | [ROADMAP.md](aql/ROADMAP.md) |
| `failover` | 37 | 1 | 0 | **38** | [ROADMAP.md](failover/ROADMAP.md) |
| `graph` | 20 | 17 | 0 | **37** | [ROADMAP.md](graph/ROADMAP.md) |
| `replication` | 35 | 2 | 0 | **37** | [ROADMAP.md](replication/ROADMAP.md) |
| `voice` | 36 | 1 | 0 | **37** | [ROADMAP.md](voice/ROADMAP.md) |
| `ai` | 33 | 3 | 0 | **36** | [ROADMAP.md](ai/ROADMAP.md) |
| `document` | 26 | 9 | 0 | **35** | [ROADMAP.md](document/ROADMAP.md) |
| `retrieval` | 29 | 6 | 0 | **35** | [ROADMAP.md](retrieval/ROADMAP.md) |
| `temporal` | 32 | 3 | 20 | **35** | [ROADMAP.md](temporal/ROADMAP.md) |
| `utils` | 33 | 2 | 0 | **35** | [ROADMAP.md](utils/ROADMAP.md) |
| `maintenance` | 22 | 12 | 4 | **34** | [ROADMAP.md](maintenance/ROADMAP.md) |
| `network` | 24 | 9 | 0 | **33** | [ROADMAP.md](network/ROADMAP.md) |
| `cache` | 26 | 6 | 0 | **32** | [ROADMAP.md](cache/ROADMAP.md) |
| `scheduler` | 31 | 1 | 0 | **32** | [ROADMAP.md](scheduler/ROADMAP.md) |
| `user_storage_encrypted` | 32 | 0 | 0 | **32** | [ROADMAP.md](user_storage_encrypted/ROADMAP.md) |
| `rpc_grpc` | 28 | 3 | 0 | **31** | [ROADMAP.md](rpc_grpc/ROADMAP.md) |
| `exporters` | 24 | 6 | 0 | **30** | [ROADMAP.md](exporters/ROADMAP.md) |
| `ingestion` | 18 | 12 | 0 | **30** | [ROADMAP.md](ingestion/ROADMAP.md) |
| `metadata` | 21 | 8 | 6 | **29** | [ROADMAP.md](metadata/ROADMAP.md) |
| `auth` | 25 | 1 | 4 | **26** | [ROADMAP.md](auth/ROADMAP.md) |
| `security` | 10 | 16 | 0 | **26** | [ROADMAP.md](security/ROADMAP.md) |
| `core` | 21 | 4 | 3 | **25** | [ROADMAP.md](core/ROADMAP.md) |
| `llama_cpp` | 24 | 0 | 0 | **24** | [ROADMAP.md](llama_cpp/ROADMAP.md) |
| `distributed_knowledge` | 16 | 5 | 0 | **21** | [ROADMAP.md](distributed_knowledge/ROADMAP.md) |
| `excerpt` | 11 | 10 | 0 | **21** | [ROADMAP.md](excerpt/ROADMAP.md) |
| `prompt_engineering` | 16 | 5 | 0 | **21** | [ROADMAP.md](prompt_engineering/ROADMAP.md) |
| `chimera` | 20 | 0 | 0 | **20** | [ROADMAP.md](chimera/ROADMAP.md) |
| `process` | 18 | 2 | 0 | **20** | [ROADMAP.md](process/ROADMAP.md) |
| `toolbox` | 20 | 0 | 0 | **20** | [ROADMAP.md](toolbox/ROADMAP.md) |
| `base` | 15 | 2 | 2 | **17** | [ROADMAP.md](base/ROADMAP.md) |
| `ai_working` | 12 | 2 | 0 | **14** | [ROADMAP.md](ai_working/ROADMAP.md) |
| `evaluation` | 13 | 0 | 0 | **13** | [ROADMAP.md](evaluation/ROADMAP.md) |
| `performance` | 13 | 0 | 0 | **13** | [ROADMAP.md](performance/ROADMAP.md) |
| `agent_skills` | 2 | 10 | 0 | **12** | [ROADMAP.md](agent_skills/ROADMAP.md) |
| `governance` | 11 | 1 | 0 | **12** | [ROADMAP.md](governance/ROADMAP.md) |
| `timeseries` | 4 | 8 | 0 | **12** | [ROADMAP.md](timeseries/ROADMAP.md) |
| `plugins` | 10 | 1 | 2 | **11** | [ROADMAP.md](plugins/ROADMAP.md) |
| `themis` | 0 | 10 | 17 | **10** | [ROADMAP.md](themis/ROADMAP.md) |
| `onnx_clip` | 7 | 0 | 0 | **7** | [ROADMAP.md](onnx_clip/ROADMAP.md) |
| `chaos` | 5 | 0 | 0 | **5** | [ROADMAP.md](chaos/ROADMAP.md) |

## Highest active backlog

This ranking is calculated from explicit open plus in-progress checkboxes in `src/*/ROADMAP.md` only.

1. `query` — **107 active** (60 open, 47 in progress)
2. `transaction` — **102 active** (55 open, 47 in progress)
3. `rag` — **100 active** (53 open, 47 in progress)
4. `llm_wiki` — **80 active** (66 open, 14 in progress)
5. `server` — **80 active** (40 open, 40 in progress)
6. `index` — **77 active** (41 open, 36 in progress)
7. `llm` — **76 active** (36 open, 40 in progress)
8. `tensor` — **70 active** (52 open, 18 in progress)
9. `training` — **70 active** (66 open, 4 in progress)
10. `importers` — **65 active** (65 open, 0 in progress)
11. `config` — **60 active** (60 open, 0 in progress)
12. `acceleration` — **59 active** (26 open, 33 in progress)
13. `analytics` — **58 active** (48 open, 10 in progress)
14. `gpu` — **58 active** (36 open, 22 in progress)
15. `llm_streaming` — **58 active** (55 open, 3 in progress)

Full task context, supported-module gaps, and deduplicated cross-document tasks are available in [DEVELOPER_DIARIES.md](DEVELOPER_DIARIES.md).

<!-- source-roadmap-managed:end -->
