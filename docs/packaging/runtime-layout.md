---
Author: "ThemisDB Team"
Created: "2026-04-26"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# ThemisDB Runtime Layout (Canonical)

Diese Datei ist die zentrale Definition der Laufzeitumgebung fuer Packaging und Deployment.

## Zielstruktur im Release-Paket

- `bin/`: Server, CLI-Tools, Tests, Benchmarks, Runtime-DLLs (inkl. vcpkg-abhaengig)
- `lib/`: optionale Bibliotheken/Archive
- `config/`: Laufzeitkonfigurationen, einschließlich optionaler Agent-Skill-Pakete
- `data/`: Laufzeitdaten und optionale Dokumentationsdatenbank
- `models/`: deploybare Laufzeitmodelle (derzeit TinyLlama-Baseline)
- `certs/`: Zertifikatsmaterial
- `plugins/`: Plugin-Manifeste und pluginbezogene Ressourcen
- `docs/`: Packaging-/Runtime-Dokumentation

## Packaging-Regeln

1. `cmake/packaging/RuntimeLayout.cmake` ist die maschinenlesbare Quelle fuer Komponenten, Pflichtordner und Doku-Dateien.
2. ZIP-Packages kopieren zusaetzlich Build-`bin/` nach den Test-/Benchmark-Schaltern. Windows-Staging filtert dabei die kanonisch erfassten OS-DLLs; verteilbare VC- und Drittanbieter-Runtimes bleiben erhalten.
3. Windows-Install-Regeln erfassen Runtime-DLL-Abhaengigkeiten ueber `RUNTIME_DEPENDENCY_SET`, filtern OS-Abhaengigkeiten und installieren verteilbare Runtimes nach `bin/`. [`WindowsRuntimePolicy.cmake`](../../cmake/packaging/WindowsRuntimePolicy.cmake) ist die gemeinsame Namens-/Pfadrichtlinie; CPack und das ZIP-Packaging pruefen das Staging bzw. finale ZIP. Der finale Windows-Runtime-Gate prueft jedes extrahierte Paket mit derselben Richtlinie **vor** `--version` oder Serverstart und benoetigt dafuer CMake und die Policy-Dateien der Workflow-Revision. Ein fehlgeschlagener Check blockiert das Paket; er entfernt keine DLLs und belegt keinen erfolgreichen Serverstart.
   Der Runtime-Sync prueft bei DLL-Symlinks die Groesse des aufgeloesten Ziels statt der Linkdatei. Gueltige Links bleiben Links; leere Ziele und haengende Links werden nicht kopiert.
4. Runtime-Install und ZIP-Staging uebernehmen das komplette `config/`-Verzeichnis; enthaltene Skill-Pakete werden dadurch ausgeliefert, aber weder entdeckt noch aktiviert.
5. Einstiegsdokumente (`README.md`, `CHANGELOG.md`, `SETUP.md`, usw.) muessen im Paket-Root vorhanden sein.
6. `scripts/setup-runtime-env.ps1` ist das Standard-Setup-Tool fuer Windows-Laufzeitvariablen.
7. Runtime-Install, ZIP-Staging und CPack-Quellarchive schliessen den getrackten `plugins/themisdb_llm_wiki/`-Quellbaum in Community-/Minimal-Paketen aus. Die Registrierung des privaten Wiki-Plugins ist in diesen Editionen auch bei `WITH_PRIVATE_LLM_WIKI=ON` ein Konfigurationsfehler; Enterprise-Editionen behalten ihr bisheriges Verhalten.

Edition-Feature-Faehigkeiten und Packaging sind getrennte Evidenzebenen:
`THEMIS_CI_MODE=ON` entspannt REQUIRED-Edition-Features fuer CI-Kompatibilitaet
und darf nicht als Release-Nachweis fuer eine fehlende REQUIRED-Funktion
interpretiert werden. Release-Artefakte muessen Edition, effektive
CMake-Featurewerte, aktive Runtime-Capabilities und privaten
Plugin-Ausschluss gemeinsam dokumentieren. Ein erfolgreich erzeugtes ZIP
oder CPack-Artefakt beweist weder Serverstart noch die Verfuegbarkeit
editionspflichtiger Laufzeitfunktionen.

## Schalter fuer Test-/Benchmark-Deploy

- `THEMIS_PACKAGE_INCLUDE_TESTS`: Wenn `ON`, werden gebaute CTest-Binaries mit ausgeliefert.
- `THEMIS_PACKAGE_INCLUDE_BENCHMARKS`: Wenn `ON`, werden gebaute Benchmark-Binaries mit ausgeliefert.
- Standardwerte folgen den Build-Schaltern:
  - `THEMIS_BUILD_TESTS` -> `THEMIS_PACKAGE_INCLUDE_TESTS`
  - `THEMIS_BUILD_BENCHMARKS` -> `THEMIS_PACKAGE_INCLUDE_BENCHMARKS`

## OS-Zielorte

- Windows ZIP/MSI:
  - Paket-Root ist die Installationsbasis.
  - Ausfuehrbare Dateien und DLLs: `bin/`
  - Setup-Tool: `bin/setup-runtime-env.ps1`
- Linux TGZ/DEB/RPM:
  - Prefix: `/usr`
  - Binaries: `/usr/bin`
  - Libraries: `/usr/lib`
  - Includes: `/usr/include`
  - Runtime-Daten: `/usr/data`, `/usr/models` (paketabhaengig)
  - Konfiguration: CMake installiert `config/` nach `/usr/etc/themisdb`; eine Kompatibilitaetskopie liegt unter `/usr/bin/config`
- macOS TGZ/ZIP:
  - Paket-Root analog Windows-ZIP (relativer Prefix)
  - Binaries in `bin/`, Runtime-Daten in den gleichnamigen Top-Level-Ordnern

## Wartung

Bei Anpassungen an Runtime-Ordnern, Einstiegsdokumenten oder Packaging-Komponenten muessen aktualisiert werden:

- `cmake/packaging/RuntimeLayout.cmake`
- `cmake/packaging/CreateZipPackage.cmake` (falls Verteilungslogik geaendert wird)
- `cmake/CMakeLists.txt` Install-Regeln (Runtime-Dependencies, Ordnerinstallation)
- diese Datei
