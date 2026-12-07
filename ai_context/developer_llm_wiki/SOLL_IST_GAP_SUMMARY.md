# Soll-Ist Gap Summary

- Generated At: 2026-12-07T08:21:50Z
- Modules: 72
- Modules with docs gaps: 5
- Modules with implementation gaps: 4
- Modules with release-gate gaps (tests/benchmarks): 0
- Documentation `OK` means the required module-file inventory and alignment are
  present; test execution, Doxygen quality, and production readiness remain
  separate evidence gates.

| Module | Docs Status | Docs Score | Missing Docs | Impl Actionable | Critical | High | Medium | Tests | Bench | Failing Tests | Failing Bench |
|---|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| acceleration | OK | 100% | - | 0 | 0 | 0 | 0 | 24 | 6 | 0 | 0 |
| access_model | OK | 100% | - | 0 | 0 | 0 | 0 | 7 | 1 | 0 | 0 |
| ai | OK | 100% | - | 0 | 0 | 0 | 0 | 239 | 42 | 0 | 0 |
| ai_working | OK | 100% | - | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 |
| analytics | OK | 100% | - | 0 | 0 | 0 | 0 | 49 | 14 | 0 | 0 |
| api | OK | 100% | - | 0 | 0 | 0 | 0 | 120 | 4 | 0 | 0 |
| aql | OK | 100% | - | 0 | 0 | 0 | 0 | 165 | 8 | 0 | 0 |
| auth | OK | 100% | - | 0 | 0 | 0 | 0 | 81 | 3 | 0 | 0 |
| base | OK | 100% | - | 0 | 0 | 0 | 0 | 30 | 33 | 0 | 0 |
| cache | OK | 100% | - | 0 | 0 | 0 | 0 | 109 | 8 | 0 | 0 |
| cdc | OK | 100% | - | 0 | 0 | 0 | 0 | 74 | 4 | 0 | 0 |
| chaos | OK | 100% | - | 0 | 0 | 0 | 0 | 33 | 5 | 0 | 0 |
| chimera | OK | 100% | - | 0 | 0 | 0 | 0 | 8 | 4 | 0 | 0 |
| config | OK | 100% | - | 0 | 0 | 0 | 0 | 41 | 6 | 0 | 0 |
| content | OK | 100% | - | 0 | 0 | 0 | 0 | 54 | 6 | 0 | 0 |
| core | OK | 100% | - | 0 | 0 | 0 | 0 | 29 | 2 | 0 | 0 |
| distributed_knowledge | OK | 100% | - | 0 | 0 | 0 | 0 | 17 | 4 | 0 | 0 |
| distributed_tensor | OK | 100% | - | 0 | 0 | 0 | 0 | 16 | 13 | 0 | 0 |
| document | OK | 100% | - | 0 | 0 | 0 | 0 | 12 | 8 | 0 | 0 |
| ethics_ai | OK | 100% | - | 0 | 0 | 0 | 0 | 28 | 3 | 0 | 0 |
| evaluation | OK | 100% | - | 0 | 0 | 0 | 0 | 19 | 12 | 0 | 0 |
| execution | LOW | 30% | AUDIT, CHANGELOG, FUTURE, GAPS, PERF, PROD, SEC | 0 | 0 | 0 | 0 | 9 | 1 | 0 | 0 |
| exporters | OK | 100% | - | 0 | 0 | 0 | 0 | 17 | 6 | 0 | 0 |
| failover | OK | 100% | - | 0 | 0 | 0 | 0 | 20 | 4 | 0 | 0 |
| geo | OK | 100% | - | 0 | 0 | 0 | 0 | 68 | 12 | 0 | 0 |
| governance | OK | 100% | - | 0 | 0 | 0 | 0 | 40 | 7 | 0 | 0 |
| gpu | OK | 100% | - | 0 | 0 | 0 | 0 | 145 | 32 | 0 | 0 |
| graph | OK | 100% | - | 0 | 0 | 0 | 0 | 106 | 8 | 0 | 0 |
| image_analysis | LOW | 30% | AUDIT, CHANGELOG, FUTURE, GAPS, PERF, PROD, SEC | 0 | 0 | 0 | 0 | 7 | 3 | 0 | 0 |
| importers | OK | 100% | - | 0 | 0 | 0 | 0 | 15 | 4 | 0 | 0 |
| index | OK | 100% | - | 0 | 0 | 0 | 0 | 108 | 15 | 0 | 0 |
| ingestion | OK | 100% | - | 0 | 0 | 0 | 0 | 81 | 7 | 0 | 0 |
| llama_cpp | OK | 100% | - | 0 | 0 | 0 | 0 | 10 | 2 | 0 | 0 |
| llm | OK | 100% | - | 5 | 2 | 3 | 0 | 208 | 28 | 0 | 0 |
| llm_streaming | LOW | 30% | AUDIT, CHANGELOG, FUTURE, GAPS, PERF, PROD, SEC | 0 | 0 | 0 | 0 | 2 | 1 | 0 | 0 |
| llm_wiki | OK | 100% | - | 0 | 0 | 0 | 0 | 17 | 2 | 0 | 0 |
| maintenance | OK | 100% | - | 0 | 0 | 0 | 0 | 13 | 11 | 0 | 0 |
| metadata | OK | 100% | - | 0 | 0 | 0 | 0 | 51 | 4 | 0 | 0 |
| network | OK | 100% | - | 13 | 4 | 7 | 2 | 81 | 4 | 0 | 0 |
| observability | OK | 100% | - | 0 | 0 | 0 | 0 | 32 | 7 | 0 | 0 |
| onnx_clip | OK | 100% | - | 0 | 0 | 0 | 0 | 10 | 4 | 0 | 0 |
| performance | OK | 100% | - | 0 | 0 | 0 | 0 | 43 | 35 | 0 | 0 |
| plugins | OK | 100% | - | 0 | 0 | 0 | 0 | 25 | 4 | 0 | 0 |
| process | OK | 100% | - | 0 | 0 | 0 | 0 | 65 | 17 | 0 | 0 |
| projects | OK | 100% | - | 0 | 0 | 0 | 0 | 4 | 2 | 0 | 0 |
| prompt_engineering | OK | 100% | - | 0 | 0 | 0 | 0 | 21 | 3 | 0 | 0 |
| query | OK | 100% | - | 9 | 2 | 7 | 0 | 148 | 9 | 0 | 0 |
| rag | OK | 100% | - | 0 | 0 | 0 | 0 | 186 | 29 | 0 | 0 |
| replication | OK | 100% | - | 0 | 0 | 0 | 0 | 42 | 7 | 0 | 0 |
| retrieval | OK | 100% | - | 0 | 0 | 0 | 0 | 21 | 10 | 0 | 0 |
| rpc_grpc | OK | 100% | - | 0 | 0 | 0 | 0 | 7 | 3 | 0 | 0 |
| scheduler | OK | 100% | - | 0 | 0 | 0 | 0 | 35 | 5 | 0 | 0 |
| scraper | OK | 100% | - | 0 | 0 | 0 | 0 | 10 | 3 | 0 | 0 |
| search | OK | 100% | - | 0 | 0 | 0 | 0 | 56 | 14 | 0 | 0 |
| security | OK | 100% | - | 0 | 0 | 0 | 0 | 150 | 15 | 0 | 0 |
| server | OK | 100% | - | 0 | 0 | 0 | 0 | 48 | 10 | 0 | 0 |
| sharding | OK | 100% | - | 0 | 0 | 0 | 0 | 47 | 16 | 0 | 0 |
| stable_diffusion | OK | 100% | - | 0 | 0 | 0 | 0 | 2 | 3 | 0 | 0 |
| storage | OK | 100% | - | 0 | 0 | 0 | 0 | 61 | 18 | 0 | 0 |
| temporal | OK | 100% | - | 0 | 0 | 0 | 0 | 31 | 5 | 0 | 0 |
| tensor | OK | 100% | - | 0 | 0 | 0 | 0 | 58 | 26 | 0 | 0 |
| themis | OK | 100% | - | 0 | 0 | 0 | 0 | 19 | 7 | 0 | 0 |
| timeseries | OK | 100% | - | 0 | 0 | 0 | 0 | 14 | 5 | 0 | 0 |
| toolbox | OK | 100% | - | 0 | 0 | 0 | 0 | 11 | 4 | 0 | 0 |
| training | OK | 100% | - | 0 | 0 | 0 | 0 | 54 | 6 | 0 | 0 |
| transaction | OK | 100% | - | 4 | 0 | 3 | 1 | 66 | 7 | 0 | 0 |
| updates | OK | 100% | - | 0 | 0 | 0 | 0 | 19 | 7 | 0 | 0 |
| user_storage_encrypted | OK | 100% | - | 0 | 0 | 0 | 0 | 9 | 5 | 0 | 0 |
| utils | OK | 100% | - | 0 | 0 | 0 | 0 | 45 | 6 | 0 | 0 |
| vector_search | OK | 100% | - | 0 | 0 | 0 | 0 | 9 | 3 | 0 | 0 |
| voice | OK | 100% | - | 0 | 0 | 0 | 0 | 46 | 11 | 0 | 0 |
| whisper | OK | 100% | - | 0 | 0 | 0 | 0 | 4 | 2 | 0 | 0 |
