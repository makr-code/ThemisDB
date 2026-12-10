---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# VS Code Configuration

The repository uses the root [`CMakePresets.json`](../CMakePresets.json) as the
single shared source for configure, build, and test profiles. VS Code CMake
Tools is set to use presets; the legacy `.vscode/cmake-kits.json` and
`.vscode/cmake-variants.json` configurations are not used.

## Configure and build

1. Install the recommended extensions listed in `extensions.json`.
2. Open the repository root in VS Code.
3. Run **CMake: Select Configure Preset** and choose a profile for the host
   platform. On this Windows workspace, use the local
   `vscode-windows-debug-isolated`, `vscode-windows-release`, or
   `vscode-windows-bench-release` preset from the ignored
   `CMakeUserPresets.json`. These keep build outputs, vcpkg artifacts, compiler
   cache, and temporary files under `F:/CopilotSessionBuilds/ThemisDB`.
   Without a machine-local preset, use the portable `windows-debug`,
   `windows-release`, or `windows-bench` profile.
4. Run **CMake: Configure**, then **CMake: Build**. Use **CMake: Run Tests**
   to run the selected preset's tests.

Compiler, feature flags, generator, and build directory belong in configure
presets. On Windows, CMake Tools supplies the Visual Studio developer
environment. If nested builds cannot find the SDK or toolchain, define
machine-specific paths once in the ignored `cmake.environment` workspace setting
so both configure and build receive them.

Use the ignored root `CMakeUserPresets.json` for machine-specific presets or
overrides. The shared `CMakePresets.json` keeps its portable source-relative
build directories; use the local `vscode-*` preset aliases when outputs must
stay off the source drive. The separate `cmake/CMakePresets.json` belongs to
the `cmake/` subproject.

## IntelliSense

`c_cpp_properties.json` provides IntelliSense configurations for GCC, Clang,
MSVC, WSL, and ARM64. The C/C++ extension uses the CMake Tools configuration
provider and the active configure preset.

If IntelliSense is stale, configure the selected preset again and run
**C/C++: Reset IntelliSense Database**.

## Local tasks

`.vscode/tasks.json` is user-local and ignored. Reusable root-hygiene task
definitions are tracked in `.vscode/tasks.root-hygiene.json`; copy only the
needed task entries into the local tasks file.

Local CodeQL tasks use the `themis.codeql.*` settings in `.vscode/settings.json`
for the CLI path, database, and SARIF result paths. Update the CLI path to match
the local CodeQL installation.

## References

- [VS Code C++ documentation](https://code.visualstudio.com/docs/languages/cpp)
- [CMake Tools extension](https://github.com/microsoft/vscode-cmake-tools)
- [VS Code development guide](../.github/copilot/VSCODE_CONTEXT.md)
- [Build guide](../.github/copilot/BUILD_GUIDE.md)
