---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt module

`themis_excerpt` is a standalone knowledge-entity module, independent of the
Developer Wiki, the legacy `llm_wiki` implementation and Agent Skills. Public
interfaces are under `include/excerpt/`; source and focused tests are under
`src/excerpt/` and `tests/excerpt/`. The version-1 JSON codecs validate one
base with a matching domain or personal profile, a separate source-located
evidence draft and a synthesis draft referencing excerpt revisions. The bounded
`checkExcerptDraftBindings` API checks source selectors against an
entity-scoped caller snapshot. An evidence
draft distinguishes quotations from paraphrases and keeps annotations separate;
a synthesis keeps support, counterevidence and open questions distinct. These
codecs do not verify source fidelity or rights, authorize access, create
durable entities, publish, ingest sources or execute skills.
The source and synthesis reference checks validate exact revisions and entity
scope against bounded caller-supplied snapshots; they do not resolve trusted
storage or establish admission, authorization, freshness or publication
readiness.
See the [data contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md).

The root project adds this target separately before module tests. It can also
be configured independently with CMake from this directory; provide installed
`nlohmann_json` and, with `BUILD_TESTING=ON`, Google Test. The
standalone build uses the same focused source tests but not the root project's
CTest registration wrapper. On Windows, make the dependencies' runtime DLLs
available on `PATH` when running tests. Standalone installation provides the
library, its public header and the relocatable `ThemisExcerpt` CMake package
in the `development` component. Consumers need a discoverable
`nlohmann_json` CMake package as well:

```cmake
find_package(ThemisExcerpt CONFIG REQUIRED)
target_link_libraries(my_target PRIVATE ThemisExcerpt::themis_excerpt)
```

Set `CMAKE_PREFIX_PATH` to the installation prefix and, if needed, a prefix
containing `nlohmann_json`. This is a standalone-install contract, not an
export from the root-project installation. No package-version compatibility
file or ABI stability guarantee is provided yet. Native standalone CTest
includes a separate install, relocation and consumer build/run; that consumer
test is not registered when cross-compiling.

The existing Wiki plugin, SDK, private-plugin boundary, persisted formats and
consumers have **not** yet been migrated. The
[migration backlog](../llm_wiki/ROADMAP.md#excerpt-migration-proposal) and
[ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md) retain their
cutover and evidence requirements; do not treat the standalone target as a
completed product migration.
