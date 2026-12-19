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
Source level: "level1"
SOT domain: "benchmark-publication"
---

# Auftrag: WordPress-Plugin für reproduzierbare Benchmark-Auswertung

## Ziel

Ein WordPress-Plugin soll versionierte ThemisDB-Benchmark-Pakete validieren,
speichern und als technische Vergleichsansichten veröffentlichen. ThemisDB erzeugt
die Evidenz; das Plugin ist ausschließlich Import-, Normalisierungs-,
Validierungs- und Darstellungs-Consumer.

Das Plugin darf keine Benchmarks ausführen, keine Messwerte korrigieren und
keinen `Ready`-Status aus Markdown ableiten. Kanonisch sind ausschließlich die
JSON-Dateien aus `release_baseline_builder.py`,
`release_baseline_compare.py` und den versionierten Vergleichsverträgen unter
`contracts/`.

## Kanonische Eingangsdaten

- Vergleichsvertrag: `benchmarks/baselines/contracts/*.json`
- Baseline: `release_baselines/*.json`
- Vergleich: `release_baselines/*comparison*.json`
- Rohdaten: `release_baseline_raw/*.json`
- Lesbare Reports: `release_baselines/*.md`

Die Python-Erzeuger und ihr aktuelles Format sind in
[`README.md`](README.md) dokumentiert. WordPress ist kein Producer- oder
Release-Governance-System.

## Upload-Paket

```text
themis-benchmark-package-v1/
├── manifest.json
├── contracts/
│   └── read-fastpath-v1.json
├── baselines/
│   ├── themis-read-v1.json
│   └── candidate-read-v1.json
├── comparisons/
│   └── read-v1-comparison.json
├── reports/
│   └── read-v1-comparison.md
└── raw/
    ├── themis-read-raw.json
    └── candidate-read-raw.json
```

Das JSON-Schema ist
[`wordpress-package.schema.json`](wordpress-package.schema.json); ein gültiges
Mindestbeispiel ist
[`wordpress-package.example.json`](wordpress-package.example.json).

### Manifest-Regeln

1. `schema_version` ist derzeit `1`.
2. Alle Dateipfade sind relativ, portabel und ohne `..`, führende `/` oder
   Windows-Laufwerkspräfixe.
3. Jeder Eintrag enthält `path`, `sha256`, `kind` und `size_bytes`.
4. `comparison_contract_sha256` muss identisch sein mit den beiden Baselines.
5. Der Plugin-Importer muss jede Datei vor dem Parse-Vorgang gegen SHA-256 und
   Größe prüfen.
6. `release_status` und `comparison_ready` werden nie aus dem Dateinamen oder
   HTML-Text berechnet, sondern aus dem JSON übernommen und validiert.
7. Rohdaten sind optional für das Frontend, aber Pflicht im Audit-Download.

## Pflichtfunktionen

### 1. Admin-Import

- Menüpunkt `Themis Benchmarks`.
- ZIP-Upload nur für Rollen mit expliziter `manage_options`- oder
  angepasster `manage_themis_benchmarks`-Capability.
- Nonce- und Capability-Prüfung.
- Maximalgröße, Dateianzahl, Entpackungsquote und ZIP-Bomben-Schutz.
- Keine extrahierten PHP-, JavaScript-, HTML-, Shell- oder Executable-Dateien.
- Atomarer Import: Fehler führen weder zu Teilständen noch zu veröffentlichten
  Posts.
- SHA-256, JSON-Schema, relative Pfade und Media-Type-Restrictions validieren.

### 2. Persistenz

Empfohlen:

- Custom Post Type `benchmark_profile` für Contracts.
- Custom Post Type `benchmark_run` für Baselines.
- Custom Post Type `benchmark_comparison` für Vorher/Nachher- oder
  Kandidatenvergleiche.
- Normalisierte Tabelle `{prefix}themis_benchmark_metrics` für
  `profile_id`, `benchmark`, `metric`, `median`, `p95`, `p99`, `cv_pct`,
  `sample_count`, `release_status`, `source_sha256`.
- Optionaler Attachment-Pool für den verifizierten Original-Download.

Primär- und Fremdschlüssel, NOT-NULL-Grenzen, Indizes und Migrationsversion
gehören in ein `dbDelta()`-Schema. Alle SQL-Queries verwenden `$wpdb->prepare()`.

### 3. Frontend-Auswertung

- Filter nach Profil, System, Modell, Hardware, Branch und Status.
- Tabellen für Median, P95, P99, CV, Sample Count und Vergleichsratio.
- Diagramme dürfen nur `stable`-Metriken als Release-Vergleich anzeigen.
- `watch`, `unstable`, `not_measurable` und `insufficient_samples` erhalten
  eindeutige Warn-Badges.
- Vergleichsansicht zeigt Contract-Hash und vergleicht nur Baselines mit
  identischem Hash.
- Download-Link zum unveränderten, signierten bzw. geprüften Paket.
- Shortcode, zum Beispiel:

```text
[themis_benchmark profile="windows-release-read-fastpath-contract-v1"]
[themis_benchmark_comparison id="read-v1-comparison"]
```

- HTML mit `esc_html()`, `esc_attr()` und `wp_json_encode()` ausgeben.
- Numerische Formate nicht im Plugin aus Text-Reports parsen.

### 4. API

Optional unter `/wp-json/themis-benchmarks/v1`:

- `GET /profiles`
- `GET /profiles/{id}`
- `GET /runs?profile=&system=&status=`
- `GET /comparisons/{id}`

Öffentliche Endpunkte sind read-only. Upload und Veröffentlichung erfordern
WordPress-Nonce, Capability und Rate Limit. Antworten enthalten Schema-Version,
Contract-Hash und `human_reviewed`-Status.

## Veröffentlichungsgates

Das Plugin darf einen Run nur als `vergleichbar` anzeigen, wenn:

- Baseline und Contract JSON syntaktisch valide sind.
- SHA-256 und Dateigröße stimmen.
- `comparison_contract_sha256` mit dem Contract übereinstimmt.
- `included_benchmarks` vollständig vorhanden sind.
- Jede in `comparison_metrics` benannte Metrik `stable` ist.
- Die Rohdaten den angegebenen Sample Count bestätigen.
- Reference und Candidate den gleichen Contract-Hash besitzen.

`Ready` in einem WordPress-Post bedeutet ausschließlich
`baseline contract matched + required metrics stable + human review permitted`.
Es bedeutet nicht GA, Security-Zulassung oder eine Behauptung über jedes
ThemisDB-Modul.

## UX-Gates

- Upload-Vorschau vor Veröffentlichung.
- Anzeige von Contract, Commit, Branch, Hardware, Runtime, Model-SHA256,
  Prompt-SHA256 und Sample Count.
- Fehlermeldungen nennen Datei, Schema-Pfad und konkrete Ursache.
- Keine automatische Veröffentlichung importierter Pakete.
- Human-in-the-loop: Draft speichern, Admin-Prüfung, dann `Publish`.

## Security / Reliability

- ZIP-Slip, Symlink, Pfadüberschreitung, doppelte Pfade, Null-Bytes und
  Archive mit verbotenen Erweiterungen ablehnen.
- JSON-Numbers müssen endlich sein; `NaN`/`Infinity` sind ungültig.
- Maximale JSON-Tiefe, Stringlänge, Arraygröße und Dateigröße konfigurieren.
- Keine Remote-URLs während des Imports ausführen oder abrufen.
- `unserialize()` nicht verwenden.
- Nonces, Sanitizer, Prepared Statements, Capability-Checks und Output-Escaping
  in Unit-/Integration-Tests nachweisen.
- Import-Events mit Actor, Zeitpunkt, Contract-Hash und Ergebnis auditieren.

## Umsetzung

1. **Phase 1 – Paketvertrag:** Schema-Dateien validieren, Path-/Hash-Guards und
   importierte DTOs implementieren.
2. **Phase 2 – Import/Persistenz:** ZIP-Prüfung, atomare DB-Migration,
   Checksummen und Originalpaket-Download.
3. **Phase 3 – Darstellung:** Tabellen, Diagramme, Badges, Filter, Shortcodes
   und Preview.
4. **Phase 4 – API/Publikation:** Read-only REST, Draft-Workflow,
   Capability-/Nonce-Gates.
5. **Phase 5 – Tests/Härtung:** Unit, Mutation, ZIP-Bomb, XSS, SQLi,
   Corrupt-JSON, Contract-Mismatch, stale evidence und Wiederholung.
6. **Phase 6 – Dokumentation/Abnahme:** Admin-Handbuch, Shortcode-Doku,
   Upgrade/Removal-Pfad, Security Review und Human Sign-off.

## Akzeptanzkriterien

- [ ] Das Beispielpaket wird vollständig importiert und bleibt Draft.
- [ ] Ein falscher SHA-256 oder Contract-Hash blockiert den gesamten Import.
- [ ] Ein Baseline mit `unstable`, `watch`, `not_measurable` oder
      `insufficient_samples` wird sichtbar, aber nicht als vergleichbar
      veröffentlicht.
- [ ] Zwei Baselines mit unterschiedlichem Contract können nicht graphisch
      verglichen werden.
- [ ] Der Read-Contract zeigt 33,29 µs Median und 39,38 µs P99.
- [ ] Der LLM-Contract zeigt 176,96 ms Median, 237,53 tokens/s und 197,43 ms P99.
- [ ] Alle Anzeigen sind gegen Stored-XSS und SQL-Injection getestet.
- [ ] Der ursprüngliche JSON-/ZIP-Download bleibt unverändert und
      SHA-256-prüfbar.
- [ ] `phpunit`, WordPress Coding Standards und JavaScript-Tests bestehen.
- [ ] Kein importiertes Markdown wird als HTML bzw. vertrauenswürdiger Status
      interpretiert.

## Nicht-Ziele

- Ausführung von Benchmarks auf WordPress-Hosts.
- Abruf externer Modelle oder privaten Benchmark-Daten ohne ausdrückliche
  Freigabe.
- Automatische Veröffentlichung oder GA-Freigabe.
- Rekonstruktion fehlender Contract-Felder aus Kommentaren oder Dateinamen.
- Vermischung von Rohdaten verschiedener Hardware-, Workload- oder
  Modellverträge.

## Kanonische Referenzen

- `benchmarks/release_baseline_builder.py`
- `benchmarks/release_baseline_compare.py`
- `benchmarks/baselines/contracts/read-fastpath-v1.json`
- `benchmarks/baselines/contracts/real-llm-v1.json`
- `benchmarks/baselines/README.md`
- `DOCUMENTATION_GOVERNANCE.md`
- `RELEASE_STRATEGY.md`

Exact model backend not verifiable from final document text alone.
