[docs](../../README.md) > [de](../README.md) > [execution](README.md)
**Datum:** 2026-12-15
**Status:** stable
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot
**Human_Review:** false
**Human_Author:** ThemisDB Team
**Primary (Quelle der Wahrheit):**
- `src/execution/README.md`
- `include/execution/query_scheduler.h`
- `include/execution/thread_pool_manager.h`

**Bezug / Reference:**
- Issue: [#9075](https://github.com/makr-code/ThemisDB/issues/9075)

---

Exact model backend not verifiable from final document text alone.

# Execution-Modul

## Overview

Das `execution`-Modul stellt begrenzte In-Process-Primitiven für
Deadline-Ablaufplanung und Task-Dispatch bereit. Es ist weder ein verteilter
Executor noch eine produktiv verdrahtete Query-Ausführung.

## Primary sources

- `src/execution/` — execution scheduler and runtime coordination
- `include/execution/` — public execution interfaces and policy contracts
- `src/execution/ARCHITECTURE.md` — execution flow and worker model
- `src/execution/ROADMAP.md` — implementation and production milestones

## Key responsibilities

- begrenzte Query-Aufnahme mit Timeout und LOW-Prioritäts-Shedding
- Deadline-Sortierung mit deterministischer Query-ID-Reihenfolge
- begrenzter Task-Dispatch auf eine feste Zahl von Worker-Threads
- In-Memory-Metriken für Scheduler und Worker-Pool

`WorkStealingThreadPool` verwendet aktuell eine zentrale Dispatch-Queue; echte
Work-Stealing-Pfade, elastische Worker-Skalierung und Task-Abbruch sind nicht
implementiert. `HttpServer` erzeugt und beendet die Primitiven optional, reicht
Anfragen aber nicht produktiv an sie weiter.

## Related documentation

- [src/execution/README.md](../../../src/execution/README.md)
- [src/execution/ARCHITECTURE.md](../../../src/execution/ARCHITECTURE.md)
- [Public QueryScheduler API](../../../include/execution/query_scheduler.h)
- [Public ThreadPool API](../../../include/execution/thread_pool_manager.h)

## Validation

Die kanonischen, quellennahen Contracts liegen unter `src/execution/` und in
den öffentlichen Headern. Diese Landingpage übernimmt keine abweichenden
Laufzeitgarantien.
