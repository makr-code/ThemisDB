---
Author: "ThemisDB Team"
Created: "2026-12-06"
Last Updated: "2026-12-06"
Status: "blocked"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# MCP Clean Release Evidence

## Verified

- A scoped MCP HTTP/WebSocket Release build configured successfully in
  `build-msvc-mcp-clean-nogrpc-nollm` with `THEMIS_ENABLE_MCP=ON`,
  `THEMIS_ENABLE_HTTP_SERVER=ON`, `THEMIS_ENABLE_WEBSOCKET=ON`,
  `THEMIS_ENABLE_GRPC=OFF`, and `THEMIS_ENABLE_LLM=OFF`.
- `themis_server` and the MCP graph, HTTP approval, KG, network and stdio
  focused targets built in the scoped Release build.
- The scoped 18-test baseline passed 17/18 before rebuilding exact traversal
  through the short `P:` drive; exact traversal then passed 1/1.
- Graph index and MCP graph passed in the scoped Release build.
- MCP HTTP approval, KG tools and all ten stdio CTests passed in the scoped
  Release build.
- MCP feature-default-off/on/off gates passed.
- A scoped no-gRPC/no-LLM Release build succeeded at
  `build-msvc-mcp-clean-nogrpc-nollm`.
- In that Release build, the MCP Network fail-closed CTest passed (131.86 s).
- The 18-test scoped graph/MCP baseline passed 18/18.
- SDK interop/startup tests 1553-1556 were skipped because the available
  Python environment contains MCP 1.21.0 and websockets 12.0, while the
  repository pins MCP 2.3.0 and websockets 15.0.1.

- The checks below predate the 2026-12-06 clean Release configure attempt; they
  do not prove that the new build completed.
- Graph index: rebuilt through the short `M:` drive mapping; direct
  `--gtest_list_tests` registered 17 GraphIndexTest cases.
- Exact traversal: rebuilt through the short `M:` drive mapping; direct
  `--gtest_list_tests` registered 6 GraphExactTraversalPhaseA cases.
- Comprehensive graph target: registered only the explicitly disabled
  DISABLED_Stub_graphindexcomprehensive.Skipped case.
- CTest:
  `test_graph_exact_traversal_GraphFocusedTests` passed.
- CTest:
  `test_graph_index_GraphFocusedTests` passed.
- MCP graph CTest passed 1/1.
- MCP SDK/startup HTTP and TLS/WSS checks were previously verified.
- Documentation metadata and wiki sync checks passed.

## 2026-12-06 Release Configure Follow-up

### Diagnosis

- The original long-path gRPC build failed in `call_creds_registry_init.cc`
  with MSVC C1083 for
  `envoy/extensions/grpc_service/call_credentials/access_token/v3/access_token_credentials.upb.h`.
- The header exists in the extracted gRPC 1.81.1 source, and the compiler
  command includes `src/core/ext/upb-gen`. Its absolute path from this checkout
  is 265 characters, beyond the classic Windows `MAX_PATH` limit.
- Re-running through `M:` reduced the same header path to 168 characters. The
  same translation unit appeared at `[166/1918]` without a missing-header
  failure, and the build advanced to `[853/1918]`. This isolates the original
  failure to the long Windows path, not a missing header or a bad include
  directory.
- vcpkg selected gRPC `1.81.1#1` from `ports/grpc`. The overlay fetches
  `v1.81.1` and reuses the bundled vcpkg patch set; no dependency version or
  overlay change was warranted.
- CMake's Visual Studio setup warned that `LIB`, `INCLUDE`, `LIBPATH`,
  `WindowsSdkDir`, and `VCToolsInstallDir` were missing after `VsDevCmd`, then
  applied its direct fallback. vcpkg found MSVC 14.44.35207 and gRPC compiled
  hundreds of objects, so this warning was not the retry failure.

### Separate Release configure command

The repository was mapped to a short drive and configured with the
`windows-release` preset in a separate build directory. Tests and MCP were
enabled for target availability; no network-MCP or REST-approval enablement
was added.

```powershell
subst M: <repository-root>
cmake --preset windows-release -S M:\ `
  -B M:\build-msvc-mcp-pathfix-release `
  -DTHEMIS_BUILD_TESTS=ON `
  -DTHEMIS_BUILD_BENCHMARKS=OFF `
  -DTHEMIS_ENABLE_MCP=ON `
  -DTHEMIS_ENABLE_HTTP_SERVER=ON `
  -DTHEMIS_ENABLE_WEBSOCKET=ON `
  -DTHEMIS_ENABLE_LLM=ON
```

### Results and remaining blocker

- Environment: CMake 4.3.3, Ninja 1.13.1, vcpkg
  `2026-09-26-51bf87ca6e9bf3e622d84ff323bd202ab1ca0c0b`, MSVC toolset
  14.44.35207 (compiler 19.44.35230).
- The short-path configure resolved Ninja and MSVC and entered vcpkg manifest
  installation. It failed while building `grpc:x64-windows`; the log reached
  `[853/1918]` and reports MSVC C1085, `No space left on device`, when writing
  gRPC object files. C: had about 0.009 GiB free afterward.
- CMake configuration did not complete. `themis_server` and MCP focused
  targets were not built or run. Free disk space before resuming with the same
  short-drive mapping.
- No source, CMake, vcpkg manifest, port, or approval behavior was changed.
- No valid production Release binary or Release CTest matrix was produced.
- MCP network mutation, REST approval execution and shared tenant MCP CRUD
  remain disabled.
- Graph comprehensive coverage remains an explicit disabled stub.
