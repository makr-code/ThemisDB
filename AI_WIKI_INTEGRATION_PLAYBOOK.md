---
Author: "ThemisDB Team"
Created: "2026-07-28"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# AI Wiki Integration Playbook fuer ThemisDB

Datum: 2026-07-28
Status: Active
Bezug: Uebertragung des LLM-Wiki-Musters auf ThemisDB Development-Management und AI Vibe Coding
Primary (Quelle der Wahrheit): ROADMAP.md, FUTURE_ENHANCEMENTS.md, DOCUMENTATION_GOVERNANCE.md, BRANCHING_STRATEGY.md, RELEASE_STRATEGY.md, ai_context/COPILOT_INSTRUCTIONS.md

---

## 1. Zielbild

Dieses Dokument definiert, wie ThemisDB ein LLM-Wiki als produktives AI-Arbeitswerkzeug betreibt.

**Abgrenzung:** Dieses Playbook beschreibt das **Developer Wiki** fuer Menschen
und Coding-Agenten; Copilot ist ein Consumer. Davon getrennt ist das
Laufzeitmodul `llm_wiki`, dessen
[vorgeschlagener Nachfolger Themis Excerpt](docs/architecture/ADR-excerpt-knowledge-entities.md)
Wissen als Domain Entity oder Personal Entity organisiert. Dieser Vorschlag
ist keine bereits implementierte Umbenennung. Weder erfordert das Developer
Wiki das Runtime-Plugin noch darf persoenliches/privates Runtime-Wissen
automatisch in Repository-Dokumentation uebernommen werden. Root-SOT und
Modulquellen behalten Vorrang vor abgeleiteten Wissensartefakten.

Kernziel:
- Kontextverlust in grossen, komplexen Modulen reduzieren
- Entscheidungen, Invarianten und Testwissen persistent kompilieren
- AI-Agenten mit einem reproduzierbaren, governance-konformen Arbeitsprozess betreiben
- Offline-Ollama gezielt fuer Inference- und Coding-Workloads einsetzen

Das Modell folgt dem LLM-Wiki-Prinzip:
- Nicht nur Retrieval aus Rohdokumenten
- Sondern kontinuierliche Verdichtung in eine persistente, verlinkte Wissensschicht

---

## 2. Uebertragbarkeitsanalyse fuer ThemisDB

### 2.1 Ergebnis

Die Uebertragbarkeit auf ThemisDB ist hoch.

Bereits vorhanden:
- Eigene AI-Kontextschicht in ai_context/
- Arbeits- und Evidenzschicht in ai_working/
- Modulnahe, strukturierte Dokumentation in src/<module>/*.md
- Governance fuer Source-of-Truth, Dokumentationsfluss und Branching

Luecken fuer eine vollstaendige LLM-Wiki-Operationalisierung:
- Einheitlicher Ingest-Query-Lint Loop
- Globaler Knowledge-Index mit stabiler Seitentypisierung
- Chronologisches Knowledge-Log als Audit-Trail
- Verbindliche Drift- und Widerspruchspruefungen
- Tool-Routing-Regeln (offline/online) als operative SOP

### 2.2 Erwarteter Nutzen

- Schnellere Einarbeitung in Module trotz hoher Codebasis-Komplexitaet
- Weniger Wiederholungsarbeit bei Agenten-Sessions
- Reduzierte Halluzinationsrate durch kompilierte Wissensbasis
- Bessere Nachvollziehbarkeit von Architektur- und Testentscheidungen
- Reproduzierbare AI-Lieferprozesse statt ad-hoc Prompting

### 2.3 Pflicht-Referenzen fuer aktive AI-Context-Dateien

Aktive Wissensartefakte muessen aus dem Root-Index oder diesem Playbook erreichbar sein. Die aktuelle minimale Referenzbasis lautet:

- [INDEX.md](INDEX.md) — Root-Index und Einstieg in AI-Wiki- und Governance-Dokumente
- [ai_context/README.md](ai_context/README.md) — Hub fuer persistente Wissensbasis und Retention-Regeln
- [ai_context/developer_llm_wiki/INDEX.md](ai_context/developer_llm_wiki/INDEX.md) — zentraler Index der Developer-LLM-Wiki-Dokumente
- [ai_context/developer_llm_wiki/MODULES_AND_APIS.md](ai_context/developer_llm_wiki/MODULES_AND_APIS.md) — Modul- und API-Contracts
- [ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md](ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md) — Build-, Test- und Ops-Kontext
- [ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md](ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md) — Governance-, Release- und Roadmap-Status
- [ai_context/api_contracts/README.md](ai_context/api_contracts/README.md) — API-Vertragslandingpage
- [ai_context/COPILOT_INSTRUCTIONS.md](ai_context/COPILOT_INSTRUCTIONS.md) — agentische Arbeitsregeln
- [ai_context/legacy_status/STATUS_2026_08_01.md](ai_context/legacy_status/STATUS_2026_08_01.md) — historische Legacy-Status-Snapshot fuer Audit- und Migrationsnachvollziehbarkeit

Historische oder supersedete AI-Artefakte, die nicht mehr aktiv verwendet werden, sind in [docs/ARCHIVED/ai-working-history/README.md](docs/ARCHIVED/ai-working-history/README.md) zu archivieren, nicht im aktiven Root-Index zu verankern.

---

## 3. Zielarchitektur (4 Schichten)

### 3.1 Layer A: Raw Sources (immutable)

Beispiele:
- Code, Header, Tests, Benchmarks
- PRs, Issues, Incident-Logs
- Build- und Test-Reports
- Externe Spezifikationen

Regeln:
- Raw Sources werden nicht von AI umgeschrieben
- Nur append/aktualisieren ueber normalen Dev-Prozess

### 3.2 Layer B: Compiled Wiki (LLM-maintained)

Beispiele:
- Modul-Status-Synthesen
- Entity/Subsystem-Pages
- Decision-Pages
- Incident-Pages
- Contract- und Benchmark-Pages

Regeln:
- AI darf diese Schicht aktiv schreiben/aktualisieren
- Jede relevante Query-Erkenntnis kann als neue Wiki-Seite persistiert werden

### 3.3 Layer C: Schema and Rules (governance)

Beispiele:
- ai_context/COPILOT_INSTRUCTIONS.md
- .github/copilot-instructions.md
- DOCUMENTATION_GOVERNANCE.md
- Dieses Playbook

Regeln:
- Schema-Aenderungen mit hoeherer Review-Huerde
- Regeln muessen branch- und release-konform bleiben

### 3.4 Layer D: Delivery/Publication

Beispiele:
- Root-Reports
- docs/ Publikationsartefakte
- Release-nahe Uebersichten

Regeln:
- Nur downstream aus A bis C
- Keine isolierte Parallel-Wahrheit

---

## 4. Pflichtobjekte des LLM-Wiki-Betriebs

Im Root sind folgende Dateien verpflichtend bzw. empfohlen:

Pflicht:
- Ein globaler Index: INDEX.md
- Ein append-only Log: LOG.md
- Dieses Betriebsdokument: AI_WIKI_INTEGRATION_PLAYBOOK.md

Empfohlen:
- ai_context/KNOWLEDGE_LINT_REPORT.md (periodische Lint-Ergebnisse)
- ai_context/KNOWLEDGE_CONFLICTS.md (offene Widersprueche und Klaerungen)

Formatregeln:
- Jede Wiki-Seite hat klaren Scope
- Jede starke Status-Behauptung verweist auf kanonische Quellen
- Keine semantischen Duplikatseiten

---

## 5. Standard-Workflow (Ingest -> Query -> Lint)

### 5.1 Ingest

Trigger:
- Neue Quelle (Issue, PR, Incident, Benchmark, Design-Entscheidung)

Schritte:
1. Quelle klassifizieren (Modul, SOT-Domain, Kritikalitaet)
2. Zielseiten im Wiki bestimmen (bestehende Seite aktualisieren oder neue Seite)
3. Index aktualisieren
4. Log-Eintrag schreiben
5. Bei Konflikten conflict-Entry erzeugen

### 5.2 Query

Schritte:
1. Zuerst INDEX.md lesen
2. Relevante 3-7 Seiten priorisieren
3. Antwort mit Quellenverweisen erzeugen
4. Bei hoher Wiederverwendungswahrscheinlichkeit Ergebnis als Wiki-Seite persistieren

### 5.3 Lint

Minimale Lint-Pruefungen:
- Orphan-Seiten
- Defekte interne Links
- Stale Claims gegen neuere Quellen
- Widerspruechliche Kern-Claims
- Fehlende Cross-Links bei stark gekoppelten Modulen

Frequenz:
- Nach groesseren Ingest-Batches
- Mindestens nightly
- Zusaetzlich vor Release-Readiness-Gates

### 5.4 Automatisierter Developer-Doc-Refresh

Der verbindliche Ausgabevertrag steht in
`ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`; der
Betriebsablauf steht in `docs/operations/DEVELOPER_DOC_REFRESH.md`.

Der Refresh laeuft auf einer exakten Zielbranch-Revision und kombiniert:

1. `src/**`, `include/**`, CMake- und modulnahe Dokumentation;
2. statische Test-/Benchmark-Registrierung und Doxygen-Evidenz;
3. nur an dieselbe Revision gebundene, aufbewahrte Test-, Benchmark- und
   Coverage-Artefakte;
4. den freigegebenen Audit-Baseline-Nachweis unter `audit/source/**`.

`ai_working/**`, Issues und PRs koennen ebenfalls als Rohquelle einbezogen
werden. Sie liefern Historie, Diagnose, Absicht, Ownership und Review-Kontext,
nicht aber automatisch eine Implementierungs-, Release- oder Sicherheits-
behauptung. Offene Issues/PRs sind Vorschlaege; ein gemergter PR wird weiterhin
gegen dieselbe Source-Revision und die aufbewahrte Ausfuehrung geprueft.

Die Architektur ist eine belastbare AI-Development-Praxis, weil Rohquellen,
deterministische Evidenz/Drift und menschlich freigegebene Ausgaben getrennt
bleiben. Ein gemeinsames Evidenzpaket wird in drei Pfade geroutet:

1. **Development status:** Audit, Governance/Runbooks, Developer Diaries,
   release-bewertete Changelog-Vorschlaege sowie Issues und Draft-PRs.
2. **Documentation:** Doxygen/API-Referenz, Modul-/Operator-Dokumentation,
   Compendium und Developer Wiki.
3. **Research:** reproduzierbare Experimente, aktive Drafts,
   ADR-/Implementierungseinfluss-Vorschlaege und Traceability.

Die bestehenden Diary-, Compendium- und Research-Vertraege werden
wiederverwendet, nicht durch einen parallelen Scanner ersetzt.

Er darf die folgenden Zustandsdimensionen nicht gleichsetzen: Quelle
vorhanden, CMake registriert, Test/Benchmark vorhanden, ausgefuehrt, Coverage
gemessen, akzeptiert und von Menschen geprueft. Fehlende Ausfuehrung ist
`execution-unavailable` oder `execution-stale`, nicht `pass`. Neue
Benchmark-/Coverage-Werte sind nur innerhalb des dokumentierten Workloads,
Build-Profils, Hosts und Laufumfangs gueltig.

Die erzeugten Modulevidenzen muessen mindestens Source SHA, Branch,
Generatorversion, Baseline-Fingerprint, Quell- und Evidenzdelta, Provenienz,
Konfidenz, Evidenzgrenzen, Widersprueche und `human-review-pending` enthalten.
`SOURCE_MANIFEST.json` bleibt Inventar; `WIKI_STATUS.json` bleibt Lauf- und
Frischemetadatum; beide sind keine Semantik- oder Ausfuehrungsquelle.

Route-spezifische Leitplanken:

- Developer-Status-Ausgaben duerfen offene Arbeit nicht als abgeschlossen
  ausgeben und Changelog nur in explizitem Release-/User-visible-Scope
  aendern.
- Doxygen- oder Compendium-Output darf Source und Root-SOT nicht ueberschreiben;
  Doxygen meldet Symbol-/Dokumentationsluecken, nicht nicht vorhandenes
  Runtime-Verhalten.
- Research-Ausgaben bleiben Draft/Experiment/Traceability, bis ein separater
  Research-Owner sie akzeptiert; Automatik erzeugt keine statistische,
  Kausalitaets-, Publikations- oder ADR-Akzeptanzbehauptung.
- Generierte Wiki-, Diary-, Issue-, Changelog- oder Research-Texte gelten in
  derselben Ausfuehrung nicht als Evidenz fuer sich selbst.
- Private Issue-/PR-Inhalte, unveroeffentlichte Forschungsdaten und
  externe Quellen ohne Provenienz/Lizenzpruefung werden fail-closed behandelt.

Bei einem materialen Delta:

1. Maschine erzeugt den deterministischen Evidenzsatz.
2. Genau ein dedupliziertes Issue enthaelt SHA, Run, Baseline, Delta,
   Widersprueche, Reproduktion und Stopbedingungen.
3. Der Coding-Agent oeffnet einen **Draft-PR** gegen den geprueften Branch.
4. Generierte und manuell geaenderte Dateien sind im PR getrennt ausgewiesen.
5. Der neue Baseline-Stand gilt erst nach menschlicher Pruefung und Merge.

Direktes Schreiben auf geschuetzte Branches, Auto-Approval, Auto-Merge,
Release-Freigabe oder Zertifizierung ist fuer diesen Pipeline-Typ unzulaessig.
Eine unklare kanonische Autoritaet oder ein SHA-ungebundenes
Evidenzartefakt erzeugt einen blockierenden Dokumentationsbefund.

---

## 6. Tooling-Integration Offline und Online

## 6.1 Offline-Werkzeuge (Default-Backbone)

### VS Code (offline)

Use Cases:
- Code Navigation, Symbolsuche, lokale Aufgaben
- CMake/CTest-Tasks
- Problems/Diagnostics
- Lokale Markdown-Pflege und Review

Regeln:
- Erst lokale Build/Test-Evidenz, dann Wiki-Status aktualisieren
- Task-Ausgaben als Evidenz in Ingest/Log beruecksichtigen

### Git lokal (offline)

Use Cases:
- Versionierung des Wikis
- Reviewbare Diffs fuer Wissensaenderungen
- Branch-basierte Wissensarbeit

Regeln:
- Knowledge-Aenderungen in nachvollziehbaren Commits
- Kein ungepruefter Massenrewrite

### Optionaler Ollama-Router

Rolle:
- Optionaler Inference- und Coding-Beschleuniger fuer Aufgaben, bei denen der
  Nutzer ausdruecklich ein konfiguriertes lokales Modell auswaehlt
- Keine verpflichtende Delegation und kein automatisches Umleiten von Aufgaben

Nutzungsregeln:
- Der Nutzer waehlt Modell und Ziel ausdruecklich; bei nicht verfuegbarer
  Bridge wird die Aufgabe ohne Umleitung im aktuellen Arbeitsablauf fortgesetzt.
- Vor einer Datenuebertragung an einen separaten Endpoint muss der Nutzer
  Kontextumfang und Ziel kennen und freigeben.
- Sicherheits-, Governance- und Release-Entscheidungen benoetigen unabhaengige
  Evidenz und menschliche Pruefung; keine Modellwahl ersetzt diese Freigabe.

## 6.2 Online-Werkzeuge (Erweiterung)

### GitHub Online

Use Cases:
- Issues/PRs als Quellen und Governance-Trigger
- Review-Threads als Wissensinput
- Milestones/Labels fuer Dokumentationsorchestrierung

Regeln:
- Jede kritische Wissensaenderung auf nachvollziehbare PR/Issue-Evidenz stuetzen
- Keine unverifizierten Behauptungen aus Chat allein

### GitHub Actions / CI

Use Cases:
- Automatische Lint- und Drift-Pruefung
- Link-Validierung
- Optional: Scheduled Knowledge-Lint

Implementierung in diesem Repository:
- `.github/workflows/maintenance-docs.yml`
- `scripts/ai-context-lint.py`
- Der source/evidence-basierte Refresh liefert ein Issue und einen Draft-PR;
  bestehender Auto-Write-Back darf nicht als Human-Review-Ersatz verwendet
  werden.
- Update-Modus:
	- `draft-pull-request` (verbindlich fuer source-/evidence-gesteuerte
	  Aktualisierung)
	- `run-summary-only` (keine materialen Aenderungen oder Dry-run)

Regeln:
- CI-Fehler in Wissensartefakten blockieren bei kritischen Claims
- Rein kosmetische Findings separat behandeln

### Cloud-Copilot / Cloud-LLMs

Use Cases:
- Security-Review
- Komplexe, moduluebergreifende Architekturentscheidungen
- Externe Aktualitaetspruefungen (z. B. CVE-relevante Kontexte)

Regeln:
- Ergebnisse in Compiled Wiki nur mit Quellenbezug persistieren

---

## 7. Rollenmodell (Human-in-the-loop)

### Role: Knowledge Maintainer
- Pflegt Schema-Regeln
- Priorisiert Konfliktaufloesung
- Gibt kritische Claims frei

### Role: AI Compiler (Ollama/Copilot)
- Kompiliert neue Quellen in Wiki-Seiten
- Aktualisiert Cross-Links, Index und Log
- Fuehrt Erstklassifikation von Konflikten durch

### Role: Reviewer
- Prueft Evidenzkette und SOT-Konformitaet
- Kontrolliert Drift-, Duplikat- und Widerspruchsrisiken

---

## 8. Umsetzungsrichtlinie (SOP) fuer ThemisDB

### 8.1 Phase 1 (1-2 Wochen)

1. Root-Dateien INDEX.md und LOG.md anlegen
2. Seitentypen finalisieren (Entity, Decision, Incident, Contract, Benchmark)
3. Pilotmodule bestimmen (empfohlen: graph, scheduler, rag)
4. Minimalen Lint-Job (Links + Orphans) lokal und CI-seitig definieren

### 8.2 Phase 2 (2-4 Wochen)

1. Ingest-Template und Query-Persist-Regel verpflichtend machen
2. Konfliktregister ai_context/KNOWLEDGE_CONFLICTS.md einfuehren
3. Nightly-Lint fuer Stale Claims und Widersprueche etablieren
4. Optionalen lokalen Modell-Router nur bei Nutzerbedarf dokumentieren

### 8.3 Phase 3 (ab Woche 5)

1. KPI-Messung pro Sprint
2. Qualitaetsgates vor Release-Hardening
3. Kontinuierliche Schema-Nachschaerfung aus wiederkehrenden Fehlern

---

## 9. KPI- und Qualitaetsmetriken

Empfohlene Kennzahlen:
- Time-to-Context pro Modul-Onboarding
- Anteil beantwortbarer Fragen ohne Rohquellen-Recherche
- Anzahl erkannter/aufgeloester Wissenskonflikte pro Sprint
- Anteil veralteter Claims ueber Zeit
- Delta Build/Test-Failures durch bessere Wissensfuehrung

Qualitaetsziel:
- Die Wiki ist nicht nur Dokumentablage, sondern aktives AI-Betriebssystem fuer Entwicklungsentscheidungen.

---

## 10. Verbindliche Regeln fuer AI Vibe Coding

1. Vor jeder groesseren Codeaenderung: Query gegen Compiled Wiki + Moduldocs
2. Nach jeder relevanten Erkenntnis: Entscheidung/Ergebnis in Wiki persistieren
3. Bei Widerspruch zwischen Seiten: Konflikt markieren, nicht still ueberbuegeln
4. Bei fehlender Evidenz: Claim als unsicher kennzeichnen
5. Lokale Modell-Delegation nur nach ausdruecklicher Auswahl und bewusster
   Kontextfreigabe verwenden; sie ist keine Voraussetzung fuer Coding-Aufgaben
6. Fuer Security/Governance/Release-Entscheidungen: Evidenz und Human-Signoff
   sicherstellen; das ist unabhaengig von einer bestimmten Modellroute
7. Branch-Governance strikt einhalten (develop/community/military etc. nach Regelwerk)
8. Keine Legacy- oder Stub-Pfade ohne explizite menschliche Freigabe

---

## 11. Risiken und Gegenmassnahmen

Risiko:
- Wiki-Drift durch inkonsistente Agentenupdates

Gegenmassnahme:
- Scheduled Lint + PR-Gate + klare Schema-Regeln

Risiko:
- Tool-Sprawl ohne klare Zustandsgrenzen

Gegenmassnahme:
- Layer-Verantwortung strikt trennen (Raw unveraenderlich, Compiled editierbar)

Risiko:
- Ueberdelegation an lokale Modelle bei sicherheitskritischen Themen

Gegenmassnahme:
- Keine Modellroute als alleinige Entscheidungsinstanz fuer Security/Audit/Go-No-Go;
  Evidenz und menschliche Pruefung bleiben erforderlich

---

## 12. Entscheidungsvorlage fuer sofortige Aktivierung

Go-Live-Checkliste:
- INDEX.md vorhanden
- LOG.md vorhanden
- ai_context/KNOWLEDGE_LINT_REPORT.md vorhanden
- ai_context/KNOWLEDGE_CONFLICTS.md vorhanden
- Pilotmodule benannt
- Optionalen Modell-Router dokumentiert, falls er im Pilot eingesetzt wird
- Lint-Minimum aktiv
- Reviewer-Rolle benannt

Wenn alle Punkte erfuellt sind, ist das LLM-Wiki-Modell fuer ThemisDB operativ einsetzbar.
