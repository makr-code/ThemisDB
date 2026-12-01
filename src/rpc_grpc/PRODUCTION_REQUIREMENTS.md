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

Exact model backend not verifiable from final document text alone.

> **Status:** 2026-12-01 – mit aktuellem Rpc_grpc-Code (`grpc_plugin.cpp`) abgeglichen.

# ThemisDB Rpc_grpc Module - Production Requirements

## Zweck und Geltungsbereich

Dieses Dokument ist der **kanonische Referenzpunkt für produktive Mindestanforderungen** des Rpc_grpc-Moduls.
Es definiert verbindliche Betriebs- und Sicherheitsanforderungen für gRPC-Plugin, RPC-Dispatch, gRPC-Transport.

## Dokumentabgrenzung (Canonical Split)

- **`src/rpc_grpc/PRODUCTION_REQUIREMENTS.md` (dieses Dokument):** verpflichtende Produktionsanforderungen (MUST/MUST NOT), Sicherheitsannahmen, Betriebsgrenzen.
- **`src/rpc_grpc/README.md`:** Funktionsübersicht, Architekturkontext, API- und Nutzungsbeispiele.
- **`src/rpc_grpc/ROADMAP.md`:** Lieferphasen, offene/abgeschlossene Features, Readiness-Planung.
- **`src/rpc_grpc/FUTURE_ENHANCEMENTS.md`:** mittelfristige/langfristige Erweiterungen und Forschungsfelder.

## Verbindliche Produktionsanforderungen

- **MUST:** gRPC-Verbindungen mit TLS und Auth-Interceptor konfiguriert; kein unauthentifizierter RPC-Zugriff.
- **MUST:** RPC-Timeout-Metadaten werden verarbeitet; verbleibende Deadline wird in alle Downstream-Calls propagiert.
- **MUST:** Alle sicherheitsrelevanten Konfigurationswerte beim Start validiert; fehlende oder ungültige Werte führen zu Fail-Closed-Verhalten.
- **MUST:** Ein TLS-aktivierter Admin-Listener verwendet dieselben TLS/mTLS-Zugangsdaten
  und dieselbe Client-Zertifikatsrichtlinie wie der Hauptlistener.
- **MUST NOT:** Ein Plaintext-Admin-Listener darf nur im Entwicklungsmodus auf
  Loopback binden; Produktionsmodus und Nicht-Loopback-Binds werden beim Start
  abgewiesen.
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

- [ ] Modul-Konfiguration vollständig und beim Start validiert
- [ ] Sicherheits- und Autorisierungs-Checks aktiv
- [ ] Ressourcen-Limits explizit konfiguriert (keine Unlimited-Defaults)
- [ ] Audit-Logging aktiv
- [ ] Externe Abhängigkeiten mit Timeout und Retry konfiguriert
- [ ] Produktionsmodus via `THEMIS_PRODUCTION_MODE` oder `THEMIS_ENVIRONMENT` gesetzt

## Review / Sourcecode-Audit-Nachweis

### Betroffene Dateien im Review

- `src/rpc_grpc/PRODUCTION_REQUIREMENTS.md`
- `src/rpc_grpc/grpc_plugin.cpp`
