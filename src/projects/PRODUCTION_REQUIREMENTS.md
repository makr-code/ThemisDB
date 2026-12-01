---
Author: "ThemisDB Team"
Created: "2026-06-01"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

> **Status:** Anforderungen, keine vollständige Implementierungsbestätigung.
> Stand der Quellenprüfung: 2026-10-31.
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

# ThemisDB Projects Module - Production Requirements

## Zweck und Geltungsbereich

Dieses Dokument ist der **kanonische Referenzpunkt für produktive Mindestanforderungen** des Projects-Moduls.
Es definiert verbindliche Betriebs- und Sicherheitsanforderungen für Project-Template, Project-Diff, Project-Verwaltung.

## Dokumentabgrenzung (Canonical Split)

- **`src/projects/PRODUCTION_REQUIREMENTS.md` (dieses Dokument):** verpflichtende Produktionsanforderungen (MUST/MUST NOT), Sicherheitsannahmen, Betriebsgrenzen.
- **`src/projects/README.md`:** Funktionsübersicht, Architekturkontext, API- und Nutzungsbeispiele.
- **`src/projects/ROADMAP.md`:** Lieferphasen, offene/abgeschlossene Features, Readiness-Planung.
- **`src/projects/FUTURE_ENHANCEMENTS.md`:** mittelfristige/langfristige Erweiterungen und Forschungsfelder.

## Verbindliche Produktionsanforderungen

Die folgenden MUST-Anforderungen sind Abnahmekriterien, keine Aussage über
bereits vorhandene Modulmechanismen. Der aktuelle Projects-Code stellt keine
allgemeine Authentifizierung, Deployment-Konfigurationsvalidierung oder
Autorisierungs-Middleware bereit. `shareProject()` und die Objekt-Locks
implementieren ihre jeweiligen Moduloperationen, aber keinen allgemeinen
Zugriffsschutz für beliebige Project-State-Schreibzugriffe. Dieses Modul
enthält außerdem keine produktive Bundle-Implementierung.

- **MUST:** Project-API mit Zugriffskontrolle; kein unauthentifizierter Schreibzugriff auf Project-State.
- **MUST:** Project-Templates werden vor Instanziierung validiert; Template-Injection-Vektoren werden geprüft.
- **MUST:** Alle sicherheitsrelevanten Konfigurationswerte beim Start validiert; fehlende oder ungültige Werte führen zu Fail-Closed-Verhalten.
- **MUST NOT:** Sicherheits- oder Autorisierungs-Checks in Produktionspfaden deaktivieren.

## Verbindliche Sicherheitsanforderungen

- Sicherheitsrelevante Operationen werden über dedizierte Kontroll-Surfaces geleitet.
- Fehler in sicherheitskritischen Pfaden werden als explizite Fehlercodes propagiert; kein Silent-Permit.
- Audit-Logging für sicherheitsrelevante Operationen aktiv in Produktionsdeployments.

## Betriebsgrenzen

- Konfigurationswerte müssen deployment-spezifisch gesetzt sein; Default-Werte gelten nicht als produktionssicher.
- Ressourcen-Limits (Größen, Counts, Timeouts) müssen mit den Deployment-Anforderungen übereinstimmen.
- Externe Abhängigkeiten müssen mit expliziten Verbindungs-Timeouts und Retry-Policies konfiguriert sein.

## Minimaler Produktions-Check (Audit-fähig)

- [ ] Modul-Konfiguration vollständig und beim Start validiert. **Gap:** das
  Modul besitzt kein Deployment-Konfigurationsobjekt; der aufrufende Dienst
  muss Authentifizierung, Autorisierung, Storage-Ownership und Limits vor der
  Konstruktion validieren.
- [ ] Sicherheits- und Autorisierungs-Checks aktiv
- [ ] Ressourcen-Limits explizit konfiguriert (keine Unlimited-Defaults)
- [~] Lifecycle-Audit: Zustand und Audit-Eintrag werden in einer gelockten
  RocksDB-Transaktion committed;
  fehlgeschlagene oder degradierte Reads sind sichtbar. **Gap:** kein
  tamper-evidenter, dauerhaft aufbewahrter Audit-Service und kein globaler
  Cross-Instance-Mutationsfence.
- [ ] Externe Abhängigkeiten mit Timeout und Retry konfiguriert. Aktuelle
  Projekt-Lifecycle-Operationen führen keinen automatischen Retry aus; ein
  Transitionsfehler wird einmal explizit an den Aufrufer zurückgegeben.
- [ ] Produktionsmodus via `THEMIS_PRODUCTION_MODE` oder `THEMIS_ENVIRONMENT` gesetzt

## Korrektheits- und Release-Gates

| Gate | Akzeptanz |
|---|---|
| PRJ-LC-01 | Leerer `project_id`, leerer Actor oder Null-Storage darf keinen Lebenszykluszustand erzeugen oder mutieren. |
| PRJ-LC-02 | Erfolg von `initProject`/Transition bedeutet atomischen State+Audit-Commit; Fehler erzeugt keinen bestätigten Teilzustand. |
| PRJ-LC-03 | `getAuditTrailChecked()` meldet COMPLETE, DEGRADED (mit Anzahl invalider Einträge) oder UNAVAILABLE; Teilresultate werden nicht als vollständig beschriftet. |
| PRJ-LC-04 | FENCED-Deployments müssen Lease-Token mit Owner, Project und monotoner Epoch persistieren. Derselbe Storage darf eine Transition nur für den aktuellen Token bestätigen. Release und explizites Force-Acquire invalidieren alte Epochen; Wall-Clock-Rollback darf keinen Token wiederbeleben. Unabhängige Datenbank-Replikate benötigen weiterhin eine externe Consensus-/Fencing-Grenze. |
| PRJ-LC-05 | Produktions-Mehrprozessbetrieb muss `ProjectLifecycleCoordination::FENCED` explizit auswählen. Der Legacy-Konstruktor ist nur `LOCAL_SINGLE_WRITER`, erkennt aber aktive persistierte Fences und darf diese niemals umgehen. |
| PRJ-LC-06 | Force-Acquire muss Actor, Reason, Previous Owner und beide Epochen atomar mit dem neuen Fence persistieren. Ein leerer Actor oder Grund ist blockierend. |
| PRJ-PERF-01 | Kein numerisches Latenz- oder Durchsatzziel gilt als erfüllt, bevor fünf unabhängige Release-Profil-Läufe mit vollständiger Hardware-, Dataset- und RocksDB-Metadaten gespeichert sind. |

## Review / Sourcecode-Audit-Nachweis

### Betroffene Dateien im Review

- `src/projects/PRODUCTION_REQUIREMENTS.md`
- `src/projects/project_template.cpp`
- `src/projects/project_diff.cpp`
