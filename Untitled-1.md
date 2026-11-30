Ergänze die laufende Arbeit am Modul <MODUL> um eine quellenbasierte Prüfung
seiner funktionalen Zusammenhänge und Datenverträge. Führe die ursprüngliche
Modulaufgabe weiter; ersetze sie nicht durch ein allgemeines Architekturaudit.

Ziel
Untersuche das Modul als Provider und Consumer innerhalb der tatsächlichen
ThemisDB-Datenpfade: vom RocksDB-/Storage-Kern über die Domänenlogik bis zu
seinen aufrufenden Modulen und Anbindungen. Provider und Consumer sind
kontextabhängige Rollen, keine vorgeschriebenen Basisklassen.

Vorgehen
1. Beachte Repository-Governance und relevante Wiki-Kontexte. Lies bestehende
   Modularchitektur, Roadmap und API-Verträge. Sourcecode hat Vorrang vor
   Architekturbehauptungen; Wiki-Frische und fehlende Inhalte offen benennen.

2. Verfolge zunächst 2–3 zentrale, tatsächlich implementierte Abläufe.
   Nutze semantische Symbolwerkzeuge, soweit verfügbar, und prüfe konkrete
   Aufrufstellen. Unterscheide produktive Verdrahtung, optionale Aktivierung,
   Testfixtures, bloße Deklarationen und geplante Funktionen.

3. Dokumentiere je Ablauf:
   - Auslöser/Consumer → aufgerufene Operation → Provider → Datenablage
     beziehungsweise nachgelagerter Consumer.
   - Eingaben und Ergebnisse: Typen, Identität, Schlüsselraum, Tenant-/
     Collection-Scope, Format, Version und relevante Validierungsregeln.
   - Zustandsverantwortung: Wer besitzt Primärdaten, abgeleitete Daten,
     Indizes und Caches? Wer aktualisiert oder invalidiert sie?
   - Ownership, Lebensdauer, Nebenläufigkeit, Cancellation und Shutdown.
   - Fehlervertrag: Not-found versus Backendfehler, partielle Ergebnisse,
     Commit-Grenze, Wiederholung/Idempotenz und Wiederanlauf.
   - Welche Garantien liefert der Provider tatsächlich und welche setzt
     der Consumer voraus? Markiere Abweichungen ausdrücklich.

4. Prüfe Best Practices, SoC, OOP und flache Strukturen anhand dieser Abläufe:
   - Liegt Domänenlogik beim zuständigen Modul statt in Transporthandlern?
   - Gibt es konkurrierende Schreibwege oder doppelte Zustandsverantwortung?
   - Sind Abhängigkeiten explizit und direkt komponiert?
   - Welche Wrapper, Manager-Kaskaden oder Abstraktionen tragen keinen
     eigenen fachlichen, Ownership- oder Substitutionsvertrag?
   Fordere keine universelle Provider-Basisklasse, keinen Service Locator,
   keinen globalen Datenbus und keinen Wrapper pro Operation.

5. Prüfe Performance entlang des realen Datenpfads: unnötige Kopien,
   Serialisierung, N+1-Zugriffe, Vollscans, Materialisierung, Lock-Grenzen,
   Queue-Wachstum und Cache-Verhalten. Trenne Quellcode-Risiken von gemessenen
   Problemen. Keine erfundenen Geschwindigkeits- oder Reifegradangaben.
   Limits müssen explizit sein; begründe und dokumentiere ihre Konfiguration.

Ergebnis und Dokumentationsänderungen
- Priorisiere wenige wesentliche Befunde mit konkretem Ablauf, Auswirkung
  und Sourcecode-Belegen einschließlich Datei und Zeile.
- Aktualisiere bestehende ARCHITECTURE.md-/API-Verträge und ROADMAP-Aufgaben
  des verantwortlichen Moduls. Präzisiere vorhandene Aufgaben statt Duplikate
  anzulegen. Synchronisiere relevante Wiki-Verweise gemäß Governance.
- Jede Aufgabe benötigt betroffene Provider/Consumer, verletzte Invariante,
  minimale Zieländerung und überprüfbare Akzeptanzfälle einschließlich Fehler-
  und Wiederanlaufverhalten, soweit relevant.
- Trenne Ist-Verhalten, vorgeschlagene Zielstruktur und ausstehende Evidenz.
  Paper und Zielbilder sind keine Implementierungsnachweise.
- Keine eigenmächtige Produktionscode-Änderung oder breite Refaktorierung
  allein aufgrund dieses Prüfauftrags. Fremde Worktree-Änderungen erhalten.

Abschluss
Nenne die wichtigsten Vertragsbrüche, die angepassten Modulaufgaben und eine
begründete Einschätzung des Entwicklungsstands dieses Moduls. Verwende
absolute Repository-Pfade und benenne ausdrücklich, was nicht verifiziert ist.