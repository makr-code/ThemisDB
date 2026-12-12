---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Agent Skills

## Zweck

`themis_agent_skills` provides bounded, read-only discovery and explicit
loading of filesystem skill packages. It depends on yaml-cpp, OpenSSL and shared ThemisDB
utility contracts, not on LLM inference, ToolRegistry or Excerpt. The trusted
host supplies roots and separately authorizes operations; packages are
untrusted text and cannot grant permissions or execute scripts.

## Scope

The public API remains in `themis::llm`, but its header is now
`agent_skills/skill_registry.h`. Consumers must update the include and link
`themis_agent_skills`; no old-header compatibility shim is provided. Hosts
using `registerSkillTools` additionally include `llm/skill_tool_adapter.h`
and link the LLM adapter. The adapter retains the shared registry and its mode
allowlist checks; it does not activate tools or authorize database access.

`refresh()` atomically replaces metadata only after a successful scan;
`load()` and `readResource()` return content on request, subject to configured
limits. Each refresh defaults to at most 4,096 immediate entries and 64 MiB of
manifest bytes across all configured roots; raising these explicit limits is
the host's responsibility. These defaults reject larger catalogs with
`ERR_LLM_SKILL_SCAN_LIMIT`; recompiled callers can raise the limits explicitly.
Discovery reads each whole bounded manifest once to compute its SHA-256;
load and resource reads reject a manifest whose digest changed since discovery.
Resource reads hash the bytes returned, but do not pin resource contents across
calls. Selected manifests and resources are opened component-by-component
without following POSIX symlinks or Windows reparse points and are read through
the validated native handle. Separate manifest/resource calls still do not form
one atomic package revision, and configured roots remain trusted admission
sources.

Package names are not immutable revision identities. An atomic package revision,
host-side provenance, performance evidence and entity binding remain open;
see the [roadmap](ROADMAP.md). The optional bundled packages and host
setup are described in the [catalog](../../config/agent_skills/README.md).

The module can be configured independently from this directory using installed
yaml-cpp, spdlog, nlohmann_json, OpenSSL and, for tests, Google Test. The standalone
CTest target links the registry without `themis_llm`. Standalone development
installs provide `ThemisAgentSkillsConfig.cmake`; consumers can use:

```cmake
find_package(ThemisAgentSkills CONFIG REQUIRED)
target_link_libraries(my_target PRIVATE ThemisAgentSkills::themis_agent_skills)
```

The package locates its dependencies but does not install them or provide a
version file. Consumers using `themis::Error::message()` must also link the
shared error-registry implementation provided by the host and keep its error
registrations aligned, including `ERR_LLM_SKILL_SCAN_LIMIT`. This package
export is specific to the standalone install; root-build installation is
unchanged.

## Quickstart (Build/Run)

Build and run the standalone focused target:

```sh
cmake -S src/agent_skills -B build-agent-skills -DBUILD_TESTING=ON
cmake --build build-agent-skills --target module_agent_skills_registry_focused
ctest --test-dir build-agent-skills -R registry_AgentSkillsFocusedTests
```

## API/CLI Einstieg

Use `themis::llm::SkillRegistry` from
`agent_skills/skill_registry.h`. Call `refresh()` before `list()`, `load()`,
`readResource()` or `readResourceWithRevision()`. The optional LLM adapter is
exposed through `llm/skill_tool_adapter.h`.

## Integrationsueberblick

```mermaid
flowchart LR
    Host[Trusted host] --> Registry[SkillRegistry]
    Registry --> Roots[Trusted package roots]
    Host --> ToolRegistry[Optional ToolRegistry adapter]
    ToolRegistry --> Registry
```

**Kurzinterpretation:** Der Host besitzt Root-, Refresh- und Autorisierungsentscheidungen;
der Registry-Core verbindet ausschließlich die bestätigten Paketwurzeln und den
optional registrierten Tool-Adapter.

The host owns refresh scheduling, trusted-root admission, tool allow/deny
policy and authorization for subsequent database or tool operations.

## Known Limitations

The registry is not a package transaction, resource pinning mechanism or
automatic authorization system. Production host activation, host identity
association and clean supported-platform build-matrix evidence remain open.

## Verweise

- [Architecture](ARCHITECTURE.md)
- [Roadmap](ROADMAP.md)
- [Public registry contract](../../include/agent_skills/skill_registry.h)
