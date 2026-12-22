---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level2"
SOT domain: "benchmark-external-comparison"
---

# External Benchmark Comparison — 2026-12-19

## Zweck und Geltungsbereich

Dieser Bericht ordnet die freigegebenen ThemisDB-Produktionsprofile technisch
gegen öffentlich dokumentierte Datenbank- und LLM-Messungen ein.

Er ist **keine neue Release-Baseline** und kein direkter Siegernachweis.
Verbindlich bleiben die JSON-Baselines und versionierten Contracts unter
[`contracts/`](contracts/). Externe Werte sind nur dann `direct`, wenn derselbe
Workload-, Hardware-, Runtime- und Modellvertrag nachgewiesen ist.

Vergleichsklassen:

| Klasse | Bedeutung |
|---|---|
| `direct` | Identischer versionierter Contract und identische Definitionen |
| `proxy` | Ähnliche Größenklasse, aber mindestens ein materieller Unterschied |
| `diagnostic` | Ausschließlich technische Orientierung; nicht vergleichbar |

## ThemisDB-Vertragswerte

### Transaction-Core

Quelle: `v2.4.5-transaction-core-contract.json`,
`contracts/transaction-core-v1.json`.

| Fall | Median | P99 | CV | Einordnung |
|---|---:|---:|---:|---|
| Read, 10 Reads/Transaktion | 40,99 µs | 45,21 µs | 8,64 % | `contract-ready` |
| Read-Durchsatz | 244.008 Entity-Reads/s | — | — | ca. 24,4k Read-Transaktionen/s |
| Write, 10 Puts/Transaktion | 411,46 µs | 432,79 µs | 7,89 % | 2.431 Transaktionen/s |
| Uniform Contention, 1 Thread | 120,18 µs | 132,42 µs | 8,06 % | 8.324 Transaktionen/s |
| Uniform Contention, 8 Threads | 919,66 µs | 945,53 µs | 1,32 % | 969 Transaktionen/s |
| Uniform Contention, 32 Threads | 2.599,61 µs | 2.738,33 µs | 2,06 % | 245 Transaktionen/s |

Alle fünf Fälle sind stabil. OCC, transaktionaler CDC-Outbox und der aktuelle
RocksDB-Durability-Pfad bleiben Bestandteil des Contracts.

#### OCC-Skalierung unter Uniform Contention

Der Contract enthält 64 gleichverteilte Hot Keys. Bezogen auf den 1-Thread-Wert
fällt der beobachtete Durchsatz auf 11,6 % bei 8 Threads und 2,94 % bei
32 Threads:

```text
8 Threads:  969 / 8.324 = 11,6 %
32 Threads: 245 / 8.324 = 2,94 %
```

Gegen eine rein lineare Nichtkonflikt-Referenz entsprechen die Werte lediglich
1,46 % (`969 / (8 × 8.324)`) bzw. 0,09 %
(`245 / (32 × 8.324)`). Diese Linearreferenz ist kein OCC-Gate, sondern nur ein
oberes Vergleichsmodell: Konfliktaborts, Retries, OCC-Version-Locks,
Secondary-Index-Gates und transaktionaler CDC-Aufwand verändern die Servicezeit.

Eine zweite, ergänzende Rechnung nutzt die jeweils gemeldete Median-Latenz:

```text
8 Threads:  969 / (8  × 1e6 / 919,66 µs)  = 11,1 %
32 Threads: 245 / (32 × 1e6 / 2599,61 µs) = 2,0 %
```

Diese 11,1 %/2,0 % sind eine Concurrency-Effizienz bezogen auf die beobachtete
Median-Servicezeit, nicht die allgemein theoretisch maximal erreichbare TPS.

Little's Law ist hier ausschließlich ein Konsistenztest zwischen Durchsatz,
Latenz und In-Flight-Transaktionen, nicht ein Beweis für lineare Skalierung.
Die Degradation entspricht dem bekannten Contention-Muster, dass OCC und
andere optimistic schemes nach einem Konflikt-Schwellenwert durch Abort- und
Retry-Arbeit deutlich schlechter skalieren können; aktuelle Forschung zeigt
zugleich, dass moderne OCC-Varianten diesen Kollaps nicht in jedem Workload
zeigen
([Opportunities for Optimism](https://www.vldb.org/pvldb/vol13/p629-huang.pdf),
[Brook-2PL preprint](https://arxiv.org/pdf/2508.18576)).

### Transaction-Savepoints

Quelle: `v2.4.5-transaction-savepoints-contract.json`,
`contracts/transaction-savepoints-v1.json`.

| Fall | Median | CV | Einordnung |
|---|---:|---:|---|
| Nested Savepoint, Tiefe 2 | 115,78 µs | 4,63 % | `contract-ready` |
| Nested Savepoint, Tiefe 5 | 212,36 µs | 7,30 % | `contract-ready` |
| Nested Savepoint, Tiefe 10 | 285,36 µs | 8,99 % | `contract-ready` |
| Release 5 Savepoints | 273,95 µs | 9,77 % | `contract-ready` |

`SavepointRelease/10` bleibt diagnostisch und ist absichtlich nicht Teil des
Production-Contracts, weil der 15-Run-Datensatz 16,68 % CV erreichte.

### Real-LLM

Quelle: `v2.4.0-real-llm-contract.json`,
`contracts/real-llm-v1.json`.

| Kennzahl | Wert |
|---|---:|
| Modell | TinyLlama 1.1B, GGUF Q4_0 |
| Modell-SHA256 | `2af3b818…c6c7816` |
| GPU | NVIDIA RTX 3060, Vulkan |
| Output | 42 erzeugte Tokens pro Lauf |
| Median E2E | 176,96 ms |
| P99 E2E | 197,43 ms |
| Median Tokens/s | 237,53 |
| Tokens/s-CV | 4,66 % |
| Prompt-SHA256 | `628749c8…caa5` |

#### Speicherbandbreiten-Roofline

Die RTX 3060 hat 360 GB/s Speicherbandbreite. Mit der gemessenen
637.699.456-Byte-GGUF-Datei ergibt sich:

```text
360.000.000.000 bytes/s / 637.699.456 bytes
≈ 564,5 tokens/s

237,53 / 564,5 ≈ 42,1 %
```

Dies ist nur eine obere Schätzung für bandbreitengebundenes Decode mit
vollständig residenten Gewichten. Der gemessene Wert liegt plausibel darunter;
Ergebnis ist keine Hard-Performance-Garantie.

Im Contract beträgt Prefill im Median 5,346 ms und Decode 171,388 ms. Prefill
macht damit etwa 3,0 % der End-to-End-Zeit aus. Die 42-Token-Ausgabe verzerrt
gegenüber einem längeren Decode-Lauf daher weniger stark als die reine Zahl
vermuten lässt, bleibt aber ein anderer Betriebspunkt. Eine direkte
Vergleichsmessung muss TTFT/Prefill, Decode/TPOT, Output-Länge und Batch/Context
separat ausweisen.

Methodische Grundlage:
[Efficient LLM Inference limit study](https://ar5iv.labs.arxiv.org/html/2507.14397)
und
[RTX 3060 family](https://www.nvidia.com/en-au/geforce/graphics-cards/30-series/rtx-3060-3060ti/).

## Externe DB-Referenzen

### RocksDB `db_bench`

**Klasse:** `proxy`

RocksDB 7.2.2 auf einem AWS `m5d.2xlarge`-Profil mit 32 GB RAM, 300 GB NVMe,
900 Mio. Keys, 6 GiB Cache und 5.400 Sekunden Messdauer meldete:

| Option | Random Reads/s | µs/op | P99 |
|---|---:|---:|---:|
| Normal | 136.915 | 467,4 | 1.270 µs |
| Direct I/O | 189.236 | 338,2 | 1.022 µs |

Quelle:
[RocksDB Performance Benchmarks](https://github.com/facebook/rocksdb/wiki/performance-benchmarks)

Technische Einordnung:

- ThemisDB misst 244.008 Entity-Reads/s im warmen 1.000-Datensatz.
- RocksDB misst einzelne Key-Reads auf 900 Mio. persistierten Keys.
- ThemisDB enthält Transaction-Setup, zehn Entity-Reads, Entität-zu-JSON und
  Read-Only-Commit-/Snapshot-Cleanup.
- RocksDB bildet eher den isolierten Engine-Pfad auf AWS-Linux/NVMe ab.
- Die Zahlen dürfen nicht als direkter Gewinnervergleich verwendet werden.

Rationale: Der Unterschied zwischen 244k Entity-Reads/s und 137–189k
RocksDB-Key-Reads/s ist technisch plausibel für den warmen, kleinen,
in-process gehaltenen ThemisDB-Contract, beweist aber nicht, dass ThemisDB den
RocksDB-Engine-Pfad bei gleich großer persistenter Datenmenge übertrifft.

### PostgreSQL `pgbench`

**Klasse:** `proxy`

Eine veröffentlichte pgbench-Einordnung auf einem 4-vCPU/8-GB-System mit
10 Clients meldete:

- 1.500 TPS für 1.000 Transaktionen je Client;
- ca. 2.800 TPS nach Upgrade auf 8 vCPU/16 GB.

Quelle:
[Benchmarking PostgreSQL Performance with pgbench](https://virtual-dba.com/blog/benchmarking-postgresql-performance-with-pgbench-before-and-after-hardware-upgrade/)

Technische Einordnung:

- `pgbench` misst SQL-Transaktionen mit Client- und Servergrenzen.
- ThemisDB Transaction-Core misst eine in-process kontrollierte OCC/CDC-Last.
- Für Read sind 24,4k ThemisDB-Transaktionen/s kein direkter Vergleich mit
  pgbench-TPS.
- Die Quelle ist brauchbar als Größenordnungsreferenz und als Hinweis, wie stark
  Hardware- und Tuningänderungen TPS beeinflussen.

OpenBenchmarking bietet zusätzlich eine breite PostgreSQL-pgbench-Sammlung
mit über 1.300 öffentlichen Ergebnissen, jedoch stark heterogener Hardware:
[pgbench performance overview](https://openbenchmarking.org/performance/test/pts/pgbench/60a7ab09a1fa1a277bcd52dd873fd32fd0af2a8c)

### pgvector Retrieval

**Klasse:** `diagnostic`

PostgreSQL 18.6 + pgvector 0.8.7, 4 vCPU/15 GB, 100.000 × 1.536D Embeddings:

- Recall@10 0,947
- P50 2,9 ms
- 304 QPS
- P95 5,3 ms

Quelle:
[pgvector benchmarks](https://pgvector.app/benchmarks/)

Diese Werte sind für die spätere Einordnung eines ThemisDB-Retrieval-Contracts
nützlich, gehören aber nicht zum aktuellen Transaction- oder LLM-Contract.
Aktuell fehlen im ThemisDB-Vergleich gleiche Recall-, Dataset-, Dimensions- und
Client-Concurrency-Definitionen.

## Externe LLM-Referenzen

### TinyLlama 1.1B Q4_0 / Ollama / RTX 3060

**Klasse:** `proxy`

Die nächste öffentlich dokumentierte Modell- und GPU-Referenz meldete auf
einer RTX 3060 12 GB:

- TinyLlama 1.1B Q4_0
- 197,6 Tokens/s warm
- Median aus drei Läufen
- 200 erzeugte Tokens
- Ollama
- Linux
- Xeon E5-2665, 63 GB RAM

Quelle:
[Arynwood local-ai-benchmarks](https://github.com/Arynwood-Technology/local-ai-benchmarks/blob/main/README.md)

ThemisDB meldet 237,53 Tokens/s; numerische Abweichung:

```text
(237,53 / 197,6 - 1) × 100 = +20,2 %
```

Die Zahl ist **kein direkter Siegernachweis**:

- ThemisDB verwendet 42 erzeugte Tokens; die externe Quelle 200.
- ThemisDB läuft über Vulkan/llama.cpp auf Windows.
- Die externe Quelle läuft über Ollama auf Linux.
- CPUs, Treiber, Prompt und Context-/Sampling-Details unterscheiden sich.
- Nur Modellklasse, Quantisierung und GPU-Familie sind ähnlich.

### llama.cpp Vulkan / RTX 3060

**Klasse:** `proxy`

Ein bounded Vulkan-Vergleichsprofil auf RTX 3060 meldete:

| Backend | Prompt Tokens/s | Generation Tokens/s |
|---|---:|---:|
| Vulkan | 3.070,42 | 132,81 |
| CUDA | 3.522,81 | 153,38 |

Quelle:
[Bounded Vulkan performance report](https://github.com/rcarmo/llama-cpp/blob/master/docs/local/cross-platform/vulkan-performance-report.md)

Der Report belegt, dass Vulkan auf der RTX 3060 technisch wettbewerbsfähig
ist, enthält jedoch kein identisches TinyLlama-1.1B-Q4_0-Contract. Die
Generationrate ist deshalb nur eine Backend-Größenordnung.

### 7B/8B RTX-3060-Profile

**Klasse:** `diagnostic`

Öffentliche RTX-3060-Messungen für Q4-Modelle im Bereich 7B–8B liegen häufig
bei etwa 50–76 Tokens/s. Diese Werte erklären die Modellgrößenwirkung, dürfen
aber nicht mit TinyLlama 1.1B verglichen werden.

## Was noch nicht extern verglichen werden darf

- Transaction-Read mit `db_bench` auf 900 Mio. Keys als direkter Benchmark.
- ThemisDB-Write mit pgbench-TPS als identischer OLTP-Vergleich.
- TinyLlama ThemisDB/Vulkan mit 7B-/8B-LLM-Werten.
- ThemisDB mit Ollama als gleicher Runtime/Backend.
- pgvector-Retrieval mit einem ThemisDB-Result ohne gleichen Dataset/Recall.
- Gemeinsamer DB+LLM-End-to-End-Durchsatz ohne externen Kandidatencontract.

### Multi-Model- und Graph-RAG-Referenzen

**Klasse:** `diagnostic` / zukünftiger `reference_workload`

M2Bench beziehungsweise UniBench zeigen weiterhin vorrangig relational-,
Dokument- und Graph-Komponenten. Der GredoDB-Preprint berichtet bis zu
107,89× für GCDI und 356,72× für GCDA; diese Zahlen charakterisieren das
GredoDB-Vergleichssystem und den jeweiligen M2Bench-Kontext, nicht ThemisDB.
Sie sind außerdem nicht als Vektor-/Graph-RAG-Evidenz verwendbar.

MAP-Bench v1 (`arXiv:2611.38913`) schließt diese methodische Lücke mit 19
Read-only-Pipelines (H/A/V/G) über semantisch konsistente OpenAlex-Entitäten.
Es misst relationale, Dokument-, Graph- und Vektoroperatoren sowie Cold/Hot-
Medianlatenz, Ressourcen und Query-Komplexität. Das macht MAP-Bench zum
geeigneten Kandidaten für einen direkten AQL-/Pre-Filtering-Contract.

ThemisDB besitzt dafür noch keine ausführbaren oder vergleichbaren Ergebnisse.
Der neue Contract unter `benchmarks/map_bench/` bleibt `blocked`, bis
MAP-S/M/L-Provenienz und -Rechte, Dataset-Hashes, alle 19 nativen AQL-Abfragen,
Result- und ANN-Qualität, Graphpfade, Ressourcen und Plan-Evidenz vorhanden
sind. Das vorhandene synthetische MMDB-Component-Profil ist kein Ersatz.

Quellen:
[MAP-Bench](https://arxiv.org/abs/2611.38913),
[MAP-Bench artifact repository](https://github.com/user-kk/MAP-Bench),
[GredoDB/M2Bench preprint](https://arxiv.org/abs/2603.01598v2).

## Historische Kennzahlen und Notebook-Hygiene

Ältere Dokumente enthalten Zielwerte oder narrative Speedups, die nicht mit
denselben Beweisartefakten wie die aktuellen Contracts belegt sind:

- `150.000–200.000 tpmC` ist in Benchmark-Dokumentation als ThemisDB-Ziel und
  Wettbewerbsorientierung dokumentiert, nicht als gemessener TPC-C-Baseline.
- `4x schnelleres RAG` und verwandte 3,3–4,4×-Aussagen existieren in
  archivierten/statusnahen Dokumenten. Ohne denselben Dataset-, Cache-,
  Quality-, Model- und Hardwarevertrag bleiben sie `unverified historical
  claim`.
- `379×` bzw. JCC-H-basierte Speedup-Aussagen wurden in den aktuellen Contracts
  und Raw-Input-Artefakten nicht als reproduzierbare Same-SHA-Evidenz gefunden
  und bleiben ebenfalls ausgeschlossen.

Diese Aussagen dürfen in Forschung, Frontend oder wissenschaftlicher
Publikation nur als historischer Anspruch mit explizitem Hinweis auf fehlende
Vertragsartefakte erscheinen — niemals als produktiver Messwert.

## Offene wissenschaftliche Messgates

1. **Statistische Präzision:** Bootstrap- oder robuste Konfidenzintervalle,
   P25/P75/IQR zusätzlich zu Median/P99/CV.
2. **Host-Pinning:** exaktes CPU-Modell, RAM, NVMe-Firmware/RAID, OS-Build,
   Vulkan-/NVIDIA-Treiber und RocksDB-WAL-Parameter.
3. **Warmup-Protokoll:** Anzahl ungemessener Iterationen, Page-Cache-
   Vorbereitung, Modell-Load und Kernel-Warmup im Manifest.
4. **LLM-Ablation:** TTFT, TPOT, reines Decode, Prefill, E2E und gleiche
   Output-Länge gegen llama.cpp/Ollama.
5. **Transaction-Ablation:** CDC-Outbox an/aus, Indexgate an/aus sowie OCC
   gegen pessimistische oder adaptive Konkurrenz auf identischem Hot-Key-Profil.
6. **Independent invocations:** getrennte Prozesse und, wo möglich, separate
   Runs statt nur Google-Benchmark-Wiederholungen im selben Prozess.

## Empfohlene Veröffentlichungsform

```text
ThemisDB on-contract: 237.53 tok/s
External TinyLlama/Ollama proxy: 197.6 tok/s
Classification: proxy, +20.2%, not a direct winner claim
Reasons: different runtime, OS, CPU, prompt and output length
```

Für DBs:

```text
ThemisDB on-contract: 244k entity reads/s
RocksDB public db_bench proxy: 137k-189k key reads/s
Classification: proxy, different dataset scale, persistence, OS and hardware
```

## Nächste Schritte für einen direkten Vergleich

1. Dieselbe Population und denselben Cachemodus in PostgreSQL/RocksDB
   reproduzieren.
2. Dasselbe Modell, denselben GGUF-Hash, Prompt-Hash, Sampler und Output-Count
   in Ollama/llama.cpp messen.
3. Die externe Maschine oder Benchmark-VM nach demselben Contract beschreiben.
4. Die Ergebnisse als Baseline-JSON exportieren.
5. `release_baseline_compare.py` mit identischem
   `comparison_contract_sha256` ausführen.
6. Nur `comparison_ready: true` als direkten Vergleich veröffentlichen.

## Quellen

- [ThemisDB comparison contracts](contracts/)
- [ThemisDB baseline methodology](README.md)
- [RocksDB official performance benchmarks](https://github.com/facebook/rocksdb/wiki/performance-benchmarks)
- [RocksDB db_bench methodology](https://github.com/meta/rocksdb/wiki/Benchmarking-tools)
- [PostgreSQL pgbench interpretation](https://virtual-dba.com/blog/benchmarking-postgresql-performance-with-pgbench-before-and-after-hardware-upgrade/)
- [OpenBenchmarking pgbench overview](https://openbenchmarking.org/performance/test/pts/pgbench/60a7ab09a1fa1a277bcd52dd873fd32fd0af2a8c)
- [pgvector benchmark methodology and results](https://pgvector.app/benchmarks/)
- [Arynwood local AI benchmark repository](https://github.com/Arynwood-Technology/local-ai-benchmarks)
- [Bounded llama.cpp Vulkan performance report](https://github.com/rcarmo/llama-cpp/blob/master/docs/local/cross-platform/vulkan-performance-report.md)
- [NVIDIA RTX 3060 family specifications](https://www.nvidia.com/en-au/geforce/graphics-cards/30-series/rtx-3060-3060ti/)
- [Efficient LLM Inference limit study](https://ar5iv.labs.arxiv.org/html/2507.14397)
- [Opportunities for Optimism in contended multicore transactions](https://www.vldb.org/pvldb/vol13/p629-huang.pdf)
- [Brook-2PL preprint](https://arxiv.org/pdf/2508.18576)
- [Staring into the Abyss](https://dspace.mit.edu/entities/publication/d96f339e-700e-4284-8716-9c9a84f23b40)

Exact model backend not verifiable from final document text alone.
