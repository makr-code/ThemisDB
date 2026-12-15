---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-14"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Agent Skills architecture

## Kontext

The registry provides metadata discovery and explicit instruction/resource
reads to a host. The host supplies trusted roots and limits, handles errors,
and decides whether to expose the separate LLM ToolRegistry adapter. The
adapter retains a shared registry and uses the existing mode allow/deny
checks; package text grants no capabilities. `excerpt` neither calls the
registry nor receives implicit access through skill content.

The core target depends on yaml-cpp, OpenSSL and shared utility contracts, not on LLM
or Excerpt. The `themis::llm` namespace remains unchanged, although the
registry and adapter have separate public headers and targets. See the
[module README](README.md) for source migration and shared error-registry
linkage requirements.

Source level: **level1**, SOT: **module-behavior** (build registration:
**build-test**); review milestone: **DOC-WEEKLY-2026-49**. Canonical evidence
is the [public contract](../../include/agent_skills/skill_registry.h),
[implementation](skill_registry.cpp), [core build](CMakeLists.txt), and
[focused tests](../../tests/agent_skills/test_skill_registry.cpp), not the
derived wiki. This is a source review, not runtime or performance evidence.

## Komponenten

- `SkillRegistry` owns immutable options and a shared metadata snapshot, not
  a database connection. Filesystem helpers and yaml-cpp remain local
  implementation details. The typed operations return existing
  `themis::Result<T>` values; there is no RocksDB read/write, package executor,
  or dependency resolver in this flow.
- [Core CMake](CMakeLists.txt) lines 17–31 builds the C++20 static
  `themis_agent_skills` target, linking yaml-cpp, spdlog, nlohmann_json and
  OpenSSL::Crypto.
  Standalone development installs export `ThemisAgentSkills::themis_agent_skills`
  through a relocatable CMake config that discovers these dependencies. The
  host supplies the shared error-registry implementation when needed; the
  root-build install does not export this standalone package.
  The root [build](../../cmake/CMakeLists.txt) lines 3809–3814 adds it when
  `yaml-cpp::yaml-cpp` exists and errors if required by enabled LLM without
  that target. The monolithic LLM-enabled core links it at lines 4183–4185;
  [modular LLM](../../cmake/ModularBuild.cmake) lines 2983–2993 also links it.
  Compiling/linking the adapter is not runtime tool registration.
- The [optional adapter](../llm/skill_tool_adapter.cpp) lines 23–117 directly
  captures `shared_ptr<SkillRegistry>` in three ordinary ToolRegistry
  callbacks. The callbacks retain the registry; no background discovery,
  refresh timer or shutdown worker exists in the core. Hosts must refresh
  explicitly before use and retain the object for outstanding direct calls.
- The standalone [test registration](../../tests/agent_skills/CMakeLists.txt)
  creates `module_agent_skills_registry_focused`, registered as
  `registry_AgentSkillsFocusedTests` (120-second timeout). Root
  [test discovery](../../tests/CMakeLists.txt) lines 286–310 discovers module
  folders; the LLM fixture separately registers `LlmSkillRegistryFocusedTests`
  at lines 15068–15074.     scoped searches of `src/`, `include/`, and `examples/` found no production
  `registerSkillTools()` call. `HttpServer` constructs the registry when an
  operator configures its root. The optional ToolRegistry adapter remains
  unregistered; the separate HTTP RAG route accepts one explicitly pinned
  skill as read-only context.
- The [module benchmark](../../benchmarks/agent_skills/bench_agent_skills_registry.cpp)
  creates 1,000 packages outside the measured window and runs 20
  single-iteration repetitions for refresh, list and one explicit load. It
  reports package/manifest-byte counters plus mean, median and nearest-rank
  p95. The CTest smoke is `not_release_critical` until a storage and hardware
  profile is approved as a release baseline.

## Schnittstellen

## Datenfluss

```mermaid
flowchart LR
    Host[Trusted host] --> Options[SkillRegistryOptions]
    Options --> Refresh[refresh]
    Refresh --> Roots[Trusted package roots]
    Roots --> Manifest[SKILL.md]
    Manifest --> Snapshot[Metadata snapshot]
    Host --> Load[load/readResource]
    Snapshot --> Load
    Load --> Native[Validated native handle]
    Client -->|pinned skill + collection| RAG[HttpServer RAG]
    RAG -->|llm.skill.read + data.read| Policy[PolicyEngine]
    Policy -->|same principal and tenant| Load
    Load -->|untrusted instructions| RAG
    RAG -->|retrieval + generation only| Model[LLM plugin]
```

**Kurzinterpretation:** Discovery erzeugt ausschließlich einen atomisch publizierten
Metadaten-Snapshot; tatsächliche Manifest- und Resource-Reads öffnen separat
validierte native Handles.

### 1. Configured roots to published metadata

Host input `SkillRegistryOptions{roots=[R], limits=...}` is copied/moved into
the registry; construction performs no scan. `refresh()` canonicalizes each
root, scans immediate children (not recursively), ignores non-directories
and directories without a manifest, and rejects symlinked entries. The
default budget is 4,096 immediate entries and 64 MiB of aggregate manifest
bytes per refresh across all roots; both are configurable and must be positive.
Every immediate entry, including non-directories, counts toward the entry
budget. It reads `R/weather/SKILL.md`, parses YAML and validates unique scalar
keys, a 1–64-byte lowercase alphanumeric/hyphen name matching the directory,
and a nonempty UTF-8 description of at most 1,024 bytes. Non-ASCII package
directory names do not match valid skill names and return a metadata error;
comparison does not depend on the host's narrow-character code page. Unknown
metadata fields are not execution declarations or validated dependency contracts.
Output is `Result<size_t>{count}` and a published map of
`SkillDescriptor{name, description, canonical package_root, revision_sha256}`.
Each manifest is read once, bounded by the combined frontmatter/instruction
limit and the remaining aggregate byte budget; the same bytes provide parsed
metadata and the digest. If either per-refresh budget is exceeded, refresh
returns `ERR_LLM_SKILL_SCAN_LIMIT` and preserves the previous snapshot. If a
manifest grows after its size preflight, a read may consume one extra
overflow-detection byte. This does not make file opening or concurrent
filesystem replacement atomic.
See the [parser and refresh implementation](skill_registry.cpp).

The candidate is built outside the mutex and published under an exclusive
lock only after every root succeeds. Discovery enforces both the combined
manifest byte limit and the separate instruction-body limit, so it cannot
publish a descriptor that `load()` will reject solely because its body exceeds
that limit. Invalid roots, duplicate names, malformed metadata,
size/scan/encoding/path or I/O errors return an error without replacing the
old snapshot. Before any successful refresh, reads return
`ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED`. A successful empty scan publishes an
empty snapshot. `list()` copies descriptors and sorts by name; it returns no
instructions. Failure preserves metadata, not availability of the old files.

### 2. Selected metadata to actual file contents

`load("weather")` takes a shared snapshot, finds the exact name and selected
root, validates `SKILL.md`, then reads the current whole file. It reparses
frontmatter and compares name, description and the SHA-256 of the entire
manifest with the descriptor. A changed description or body yields
`ERR_LLM_SKILL_INVALID_METADATA` if otherwise valid. Output is
`SkillDocument{descriptor, instructions}` with owned string/path values and
a manifest SHA-256. This digest proves only the opened manifest bytes; it
is not an immutable package or signed release revision.
See [load](skill_registry.cpp) and the
[contract](../../include/agent_skills/skill_registry.h).

`readResource("weather", "references/format.md")` selects the same metadata
root and checks the current manifest digest against the selected descriptor.
It returns only `Result<string>{"Use Celsius.\n"}`; the companion
`readResourceWithRevision()` also returns the manifest and resource hashes.
Resource bytes can change independently and are hashed when read; neither
operation pins resources across calls. A missing or changed manifest fails.
`openPackageFile()` rejects empty/absolute/rooted paths and dot/traversal
components before opening. POSIX traverses from a pinned root directory with
`openat`/`O_NOFOLLOW`; Windows rejects reparse components and verifies the
opened handle's final path. The selected bytes are then read through that same
native handle, so replacement after validation cannot redirect the read.
Malformed UTF-8/NUL paths fail before conversion. Missing files produce
NOT_FOUND, other filesystem failures IO_FAILED, invalid content INVALID_CONTENT
and oversize SIZE_LIMIT (all with the `ERR_LLM_SKILL_` prefix).
See [path checks and resource read](skill_registry.cpp). This hardens each
individual read; separate manifest and resource calls still are not one
atomic package revision.

### 3. Optional tools to explicit host handoff

`registerSkillTools(tools, shared_registry)` registers ordinary handlers:
`list_skills({}) -> {skills:[{name,description,revision_sha256}]}`,
`load_skill({name}) -> {name,description,revision_sha256,instructions}`, and
`read_skill_resource({name,path}) -> {name,path,content,manifest_sha256,resource_sha256}`.
The [adapter](../llm/skill_tool_adapter.cpp) lines 15–117 drops the core
descriptor's root from list/load output; resource output echoes the requested
path, not an opened-file identity. The digests identify the bytes read, not
an atomic package revision.
Registry failures become `{error,error_code}` without success content.
Null registry or a detected name conflict throws before registration;
the three prechecks/registrations are not an atomic registration transaction.
Schema declarations do not establish full validation: load/resource handlers
check required string fields, while the list handler ignores arguments.

[ToolRegistry dispatch](../llm/ai_orchestrator.cpp) lines 450–550 applies
deny-before-allow and invokes a copied handler outside its mutex. Empty allow
lists deny all; dispatch denial/exception output can be `{error}` without a
registry error code. These ordinary handlers do not accept or consume a
`SkillDelegationContext`; its separate delegated-dispatch path is not a
registry execution guarantee. The host must associate selected root/path and
actual returned bytes with any subsequently admitted operation and authorize
that operation separately. Instructions are text, not admitted execution
authority. [Adapter fixtures](../../tests/llm/test_skill_registry.cpp) lines
744–845 cover mode gates, errors and a preexisting-name conflict, not a
production end-to-end handoff.

### 4. HttpServer read-only catalog surface

When `THEMIS_AGENT_SKILLS_ROOT` is configured, `main_server` passes the absolute
operator-managed root to `HttpServer::Config`. The server constructs and
refreshes one owned `SkillRegistry` during startup; invalid or failed scans
abort construction. An unset root leaves the catalog endpoints unavailable.
The server does not refresh the snapshot until restart.

The authenticated LLM ingress exposes `GET /api/v1/llm/skills` for metadata and
`POST /api/v1/llm/skills/load` for a selected name plus exact manifest SHA-256.
Both require the general `llm` access gate and a policy action:
`llm.skill.list` on the catalog path or `llm.skill.read` on the exact selected
skill path. Authorization uses the verified principal and optional tenant;
payload fields never select identity. Responses omit filesystem paths. Load
returns instructions as untrusted text and calls only the registry.

`POST /api/v1/llm/rag` can additionally take one `skill_name` and its exact
`skill_revision_sha256`. The route checks `data.read` for the requested
collection and `llm.skill.read` for the selected package, then requires the
same non-empty verified principal and non-empty tenant from both decisions
before loading the skill or embedding the query. A selected skill is capped at
16 KiB by default and is added to the existing bounded RAG context as untrusted
data.
Response provenance contains only the name and pinned digest. The flow creates
no reusable capability: authorization is request-scoped and rechecked for each
request. It performs retrieval and generation only; it does not dispatch tools,
invoke scripts, mutate data, or publish results. When no skill is selected, the
existing RAG path is unchanged.

Policy revocation applies to subsequent requests after the active policy engine
has accepted the change; an in-flight request can finish. Static policy-file
changes require the host's supported reload or restart. A changed or removed
pinned manifest fails its next load; new packages require restart to enter the
registry snapshot. Request-local selection is not a time-bounded delegation
lease, and the existing cooperative retrieval deadline does not cancel
synchronous inference. The operator-trusted root, package signing, immutable
multi-file revisions, tool delegation, Excerpt evidence, federation, and
platform qualification remain outside this read-only slice. See the
[server API contract](../server/API.md) and
[SKILL-HOST-01](ROADMAP.md#priority-action-packets).

## Data, failure and trust boundaries

Each configured root contains package directories with a `SKILL.md` manifest.
A successful `refresh()` atomically publishes a metadata snapshot; a failed
refresh preserves the previous snapshot. Loading and resource reads validate
their selected paths and bounded content, returning structured errors. The
snapshot is not an immutable package revision, and resource files are not
pinned to a revision.

Registry content is untrusted. Configured roots remain trusted admission
sources: refresh may publish newly admitted valid packages, but selected-file
validation and read are now bound to no-follow native handles. Discovery reads
the bounded whole manifest. Neither discovery nor loading runs scripts,
authorizes tools or persists package state in ThemisDB. Immutable package
revisions, multi-file transaction identity and end-to-end authorization remain
tracked in the [roadmap](ROADMAP.md).

### Lifetime, concurrent reads and resource costs

[Snapshot acquisition](skill_registry.cpp) lines 431–434 holds a shared lock
only while copying the shared pointer. A reader retains its selected snapshot
through its operation; returned values are copies. Concurrent refreshes may
scan concurrently and publish in completion order, with no generation token
or multi-call list/load consistency guarantee. This is the public scheduling
contract: hosts requiring invocation order or latest-started-wins behavior
must serialize `refresh()` calls externally. Existing
[concurrency coverage](../../tests/agent_skills/test_skill_registry.cpp)
lines 163–209 uses stable package bytes, not concurrent filesystem mutation.

Default limits are 16 KiB frontmatter, 1 MiB instructions and 1 MiB resources;
each refresh also defaults to 4,096 immediate entries and 64 MiB of aggregate
manifest bytes across all roots
([options](../../include/agent_skills/skill_registry.h) lines 29–41).
Discovery bounds frontmatter parsing and the whole manifest by both its
combined frontmatter/body limit and the remaining aggregate budget, and
separately applies the body limit. [Whole-file reads](skill_registry.cpp)
open a validated native handle, inspect its file size and use 4,096-byte reads
capped at the remaining allowance plus one overflow-detection byte. A manifest that
grows after its size check can consume one such sentinel byte; the entry cap
bounds how many manifest reads may do so, but physical reads are not
instrumented. Load checks frontmatter-plus-instruction addition for overflow,
then separately checks body size. UTF-8 validation and parsing scan buffered
content; load also copies the body. `list()` copies N descriptors and sorts
O(N log N). There is no configured-root-count, deadline, refresh-concurrency
or aggregate concurrent-read memory limit. Candidate maps, old snapshots and
caller copies can coexist. These are source-derived risks, not measured
regressions or latency claims.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Host
    participant Registry as SkillRegistry
    participant FS as Trusted filesystem
    Host->>Registry: refresh()
    Registry->>FS: scan roots and open manifests
    FS-->>Registry: bounded manifest bytes
    Registry-->>Host: snapshot count or typed error
    Host->>Registry: load(name, revision)
    Registry->>FS: no-follow native open
    FS-->>Registry: validated manifest bytes
    Registry-->>Host: document or typed error
```

**Kurzinterpretation:** Refresh und spätere Reads sind getrennte Operationen;
ein fehlgeschlagener Refresh erhält den alten Snapshot, ein fehlgeschlagener
Read liefert keinen success payload.

## Fehlerpfade und Resilienz

Refresh failures retain the prior snapshot. Missing/unreadable roots, invalid
metadata, duplicate names, size/scan limits and unsafe paths return typed
`ERR_LLM_SKILL_*` errors. Load/resource failures do not return success fields
or instructions. Package replacement, FIFO/nonregular files and symlink paths
fail closed.

## Nicht-Ziele

The registry does not execute package scripts, authorize database/tool effects,
pin resources across calls or implement an atomic multi-file package revision.

## Verweise

- [Module README](README.md)
- [Roadmap](ROADMAP.md)
- [Public API](../../include/agent_skills/skill_registry.h)
- [Implementation](skill_registry.cpp)
- [Focused tests](../../tests/agent_skills/test_skill_registry.cpp)

## Target, missing context and non-goals

Preserve flat composition: host -> typed `SkillRegistry`, optionally host ->
existing `ToolRegistry` adapter. Keep parser/path helpers internal and policy
decisions host-owned; do not introduce a universal provider/result/facade,
service locator or another delegation mechanism. The optional HTTP catalog and pinned read-only RAG guidance slice are
source-wired, but test execution, request-lifetime/timeout qualification,
remaining concurrency/performance bounds and any host-to-operation tool
execution flow remain open under
[SKILL-FUNC-01–04 and SKILL-HOST-01](ROADMAP.md#priority-action-packets).

This new module directory currently contains three Markdown documents,
`CMakeLists.txt` and one implementation source. There are no module-local
FEATURES, CHANGELOG, FUTURE_ENHANCEMENTS, audit/security/performance/readiness
or gap documents, and the expected developer-wiki `modules/` evidence directory
is absent. Record missing context rather than inventing files or qualification.
The read [wiki context](../../ai_context/developer_llm_wiki/LLM_SKILLS.md)
already describes read-only discovery and separate delegation. Its
[inventory status](../../ai_context/developer_llm_wiki/WIKI_STATUS.json)
is `2026-11-30T19:03:26+00:00`, source_count 8126, one changed
`STORAGE.md`; that snapshot is not proof of this dirty worktree.
No broad LLM, toolbox, Excerpt, security or storage audit is implied.
