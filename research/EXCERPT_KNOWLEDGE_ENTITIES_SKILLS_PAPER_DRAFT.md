---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Excerpt-Centered Knowledge Entities: Source-Grounded Memory and Bounded Skill Execution for Database-Native AI

**Status**: Draft / ACTIVE_DRAFT  
**Version**: 0.1  
**Last Updated**: 2026-11-30  
**Target Venue**: arXiv (cs.DB / cs.AI), exploratory

**Scientific delta:** A proposed system design combines question-led scientific
excerpting, independently governed personal and domain knowledge entities,
source-to-synthesis lineage, and entity-scoped procedural skills. The
contribution is this combination and its testable invariants, not a new
retrieval algorithm or a claim that its elements are individually novel.

**Evidence status:** Architecture and evaluation protocol only. The proposed
entity service, entity-aware skill execution, data migration and end-to-end
experiments do not exist as demonstrated production paths [E1–E6]. No results
or performance improvements are reported. This manuscript is not a release
or implementation authority; root and module sources prevail.

## Abstract

Retrieval-augmented language models can use external evidence, but retrieval
alone does not define how knowledge is incrementally curated, how derived
claims retain their source locations, or how personal and domain workspaces
share evidence without sharing authority. We propose Themis Excerpt, a
database-oriented architecture inspired by the LLM Wiki pattern and by
question-led scholarly excerpting. A dedicated knowledge base entity anchors
either a personal or a domain profile; source revisions, typed quotations and
paraphrases, annotations, syntheses, skill bindings and trusted execution
contexts have separate contracts. A host mediates source access and skill
execution; loading procedural guidance does not confer permissions. Evidence
is derived from source revisions through excerpts to synthesis, while
authorization and publication are checked independently. The proposed product
is distinguished from the repository's developer wiki, a derived documentation
context rather than a runtime knowledge store. We specify invariants, a failure
model and an evaluation protocol comparing matched retrieval and persistent
memory baselines, with citation, answer-faithfulness, isolation, freshness,
cost and latency outcomes. Repository evidence identifies existing registry
and plugin seams but also prototype gaps. The complete architecture and its
benefits remain unimplemented and unmeasured; claims of superior accuracy,
security or performance require the planned experiments.

## I. Introduction

Research and operational knowledge work involves repeated reading, selection,
interpretation and revision. RAG supplies external passages to a generator [1],
but an answer's retrieved passages are not automatically a reusable, reviewed
knowledge record. The LLM Wiki proposal [2] instead maintains a persistent,
interlinked synthesis over sources. It motivates accumulation, while leaving
application-specific authorization and data contracts to its implementer.
Scholarly excerpting emphasizes selecting source material for a purpose,
recording locations and separating quotations, paraphrases and own thoughts
[3]. The method is an inspiration, not a claim that one national standard
governs all scholarly practice.

The proposed design addresses a system boundary: how can reusable,
source-grounded knowledge and procedural skills operate under explicit
personal or domain scope without treating either model instructions or a
shared source as an access grant? For ThemisDB, the existing `llm_wiki` is
prototype/pre-production [E1]; the similarly named developer wiki describes
repository-derived context [E2]. Calling both a single knowledge system would
obscure their distinct sources, consumers and authority.

### Research questions and hypotheses

**RQ1 — Evidence quality.** Does a versioned excerpt-to-source representation
improve verifiable citation support and human-rated claim faithfulness over
matched raw-passage RAG and persistent-summary baselines?

**RQ2 — Isolation and change.** Can a concrete implementation enforce the
specified entity boundary and publication/revocation fences under concurrency,
restart and shared-source or shared-skill workloads?

**RQ3 — Cost and maintainability.** What are the ingestion, review, storage,
update and query-time costs of maintaining this representation, and how do
they change with corpus size and source revision rate?

**H1.** On a fixed, human-labeled corpus and matched inference budgets, the
excerpt condition has a higher supported-claim rate than raw-passage RAG.
**H2.** Explicit entity-bound authorization and revision fences prevent the
seeded cross-entity and stale-publication outcomes in the defined fault suite.
**H3.** Incremental reprocessing of changed source dependencies consumes fewer
resources than full rebuilds at sufficiently low change rates. These are
falsifiable hypotheses, not observed outcomes. Failure to detect an effect
or a single unauthorized disclosure must be reported, not reclassified.

### Contributions

1. A proposed separation of knowledge identity, profiles, evidence, skill
   bindings and trusted execution, with explicit non-inheritance of authority.
2. A source-revision-to-excerpt-to-synthesis model with publication and
   revocation obligations, distinguished from the Developer Wiki [E2–E3].
3. A repository-grounded research and evaluation plan with matched baselines,
   fault scenarios, claim-to-evidence boundaries and reproducibility controls.

## II. Related Work

| Work | Relevant contribution | Difference in this proposal |
|---|---|---|
| Lewis et al. [1] | Combines parametric generation with retrieved non-parametric memory. | We propose persistent, independently scoped knowledge and review contracts; the paper does not establish a RAG performance improvement. |
| Karpathy [2] | Describes raw sources, persistent LLM-maintained wiki pages and ingest/query/lint workflows. | We add a dedicated entity/profile distinction, source-bound excerpt types and explicit host authorization; [2] is a design note, not evaluated evidence. |
| Edge et al. [4] | GraphRAG derives a knowledge graph and community summaries for global sensemaking. | Excerpt does not require graph storage or community summaries; compare fairly rather than asserting GraphRAG lacks access controls or provenance. |
| W3C PROV-DM [5] | Models entities, activities, agents and derivation relationships. | It informs provenance concepts but does not by itself specify entity access, publication fencing or this proposed data schema. No PROV conformance is claimed. |
| BEIR and Ragas [6, 7] | Evaluate retrieval across varied tasks and distinguish dimensions of RAG quality. | We add controlled personal/domain, revision, review and permission scenarios; automated scores do not replace blinded human judgments. |

This is a targeted comparison, not a systematic literature review or proof
that the overall combination is unprecedented. Before submission, broaden
the search to related provenance-aware RAG, collaborative annotation, personal
knowledge management and capability-based agent systems; document search
date, query, inclusion criteria and closest comparisons.

## III. System Model / Architecture

### A. Scope and roles

The logical components are an explicitly trusted host, an Excerpt core,
source adapters, storage/index providers, an optional skill registry and
authorized RAG consumers [E2–E5]. The target `excerpt` and `agent_skills`
are separate, independently buildable modules; a host adapter coordinates
them, with no direct Excerpt-to-registry dependency. The current registry is
still implemented in `llm`; the independent modules are not implemented.
These components need not be separate processes.
The host establishes principal and tenant, evaluates current policy, selects
an entity and controls budgets. Model output, source content, skill bodies,
caller-supplied IDs and retrieved documents are untrusted inputs. Edition
admission, tool invocation and authorization of each data operation are
distinct decisions.

`KnowledgeBaseEntity` is a proposed knowledge aggregate root, not the existing
storage `themis::BaseEntity`. Its Domain or Personal profile is a separate
contract; exactly one matching profile is proposed for the initial slice.
Source/evidence, procedural skill bindings and non-persistent host execution
context remain distinct [E3]. A shared workspace, source, skill or tenant
does not imply permission to access another entity.

The Developer Wiki is a separate repository context generated from development
sources and governed by the repository's source-of-truth hierarchy [E2].
Neither developer-wiki generation nor server startup requires the other
system. A future adapter would require explicit authorization and must not
export private runtime knowledge automatically.

### B. Proposed data flow

```mermaid
flowchart LR
    U[User / application] --> H[Trusted host]
    H --> K[agent_skills: explicit guidance loading]
    H --> E[excerpt: entity-scoped operations]
    K -. instructions only .-> H
    S[Source revision and locator] --> X[Excerpt draft: quote / paraphrase / annotation]
    X --> Y[Synthesis draft with evidence]
    E --> X
    E --> Y
    Y --> P[Separate review and publication]
    P --> R[Authorized retrieval / RAG]
    D[Developer Wiki pipeline] --> W[Developer context]
```

**Figure 1.** Target logical flow; arrows do not imply implemented wiring or
authority. Original content and citations are not instructions. An LLM is
optional for generating drafts, not the source of entity identity [E2].

### C. Failure and threat model

Evaluate malicious or mistaken clients, untrusted prompt-injection content,
concurrent policy/source changes, stale indexes, partial ingest, modified
skill resources, crashes, timeouts and cancellation. The trusted host, its
policy authority, and protected skill roots are assumptions; compromised host
or storage administrators are not prevented by this design alone [E4, E5].
Authorization at retrieval and disclosure is required even if cache invalidation
is delayed. A source digest establishes content identity, not truth,
authorship, permission or authenticity.

## IV. Method / Design

### A. Evidence model and invariants

Let a tenant-scoped entity reference be `e`, a source revision `s`, a locator
`l`, and an excerpt `x = (e, question, entries, annotations, revision)`.
Each entry is a quotation or paraphrase with `(s, l)`; annotations are separate.
A synthesis revision `y` refers to excerpt revisions and records claims,
counterevidence and unresolved questions [E2, E3]. This notation is a
conceptual model, not an implemented schema or a proof of semantic correctness.

Required target invariants:

1. Every accepted excerpt entry resolves to an authorized original source
   revision and locator; a quotation matches its selected source text. A
   resolvable citation is necessary but not sufficient for entailment or truth.
2. Evidence-bearing synthesis claims trace through excerpts to sources.
   Cyclic derivations are rejected; synthesized text is not promoted to an
   independent primary source.
3. Knowledge identity differs from source, record, user, tenant and skill
   identity. Each request and derived projection carries trusted entity scope.
4. A source or skill binding records an association, not a permission grant.
   A selected skill revision must cover the instruction body and resources
   actually loaded; the current registry does not provide immutable revisions
   [E4]. Nested execution cannot add grants or reset shared budgets [E5].
5. Query is read-only. Draft creation, review, publication, transfer and
   skill admission are separately authorized operations. Publication must
   fence relevant revisions and policy at an approved commit boundary.

Personal annotations and evidence are not silently published to a domain
entity. Sharing requires an explicit selection and authorization for both
source and destination. Stale, revoked, rejected and superseded are distinct;
retained audit information must not become an alternative disclosure path.

### B. Operational sequence

1. The host resolves principal, tenant, entity, source rights and budget.
   Missing, stale or conflicting scope fails before protected access.
2. Ingest associates a source revision with the entity; extracted fragments
   are not automatically accepted excerpts. Extraction produces typed,
   source-located draft entries and optional separate annotations.
3. A synthesis draft references selected excerpt revisions and indicates
   contradictions or missing evidence. If a skill is used, the host selects
   admitted guidance, verifies loaded content and separately authorizes tools.
4. An authorized reviewer decides on an exact revision. Publication rechecks
   relevant source, policy, entity and binding/skill state at the commit
   boundary over the complete contributing dependency set. A changed
   dependency requires an explicit stale/conflict outcome rather than
   publication based only on independent earlier checks. Mechanism and
   consistency bounds remain open design decisions under EXC-02 [E6].
5. Query/RAG returns only currently authorized eligible evidence, with citations
   and distinguishable empty, denied, failed, partial and stale outcomes.
   Source changes or revocation require dependent outputs to be revalidated.

EXC-02 must also define retry identity and durable outcome recovery after a
lost commit acknowledgment, including changed-payload rejection and per-source
partial-ingest results. Read authorization needs an approved disclosure
boundary for cached and in-flight output: tests must distinguish revocation
before disclosure, during materialization and during streaming. Output already
disclosed cannot be recalled. These are contract prerequisites for W3, not
implemented guarantees or a prescribed transaction mechanism.

There is no proposed guarantee that a language model recognizes all
contradictions, that a human review proves truth, or that RAG prevents prompt
injection. If the required fencing guarantee cannot be supported, the
affected operation fails closed rather than asserting immediate revocation.

### C. Cost model and edge cases

With `N` source revisions and `D` recorded derivation edges, a full lineage
traversal costs `O(N + D)` under an adjacency-list representation; this is a
model assumption, not a measurement. Revalidation of an affected dependency
subgraph can avoid full traversal only if dependency tracking is complete.
Index construction, authorization checks, model inference, I/O, review and
storage retention are additional costs and may dominate. Missing locators,
deleted source content, conflicting revisions, unknown skill identity,
publication races and exhausted budgets must yield explicit outcomes rather
than silently accepted evidence.

## V. Implementation Evidence (Repository-Grounded)

| ID | File / scope | What it establishes | Status |
|---|---|---|---|
| E1 | [`llm_wiki_plugin_impl.cpp`, ingest/query/dump](../src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp) and [`ROADMAP.md`, Current Status](../src/llm_wiki/ROADMAP.md#current-status) | Current core uses placeholder ingestion, in-memory query filtering and fixed dump counts. | Source inspection; not Excerpt functionality. |
| E2 | [Excerpt ADR](../docs/architecture/ADR-excerpt-knowledge-entities.md) and [Developer Wiki playbook](../AI_WIKI_INTEGRATION_PLAYBOOK.md) | Proposed product/developer boundary, operation and rollout invariants. | Draft design; no approval or execution evidence. |
| E3 | [Excerpt data contracts](../docs/architecture/EXCERPT_DATA_CONTRACTS.md) and [existing record schema](../src/llm_wiki/schema/llm_wiki_entity.schema.json) | Proposed separate contracts; existing `entity_type` describes Wiki records, not personal/domain entities. | Design and schema inspection; proposed types not implemented. |
| E4 | [`skill_registry.h`](../include/agent_skills/skill_registry.h), [`skill_registry.cpp`](../src/agent_skills/skill_registry.cpp) and [skill package](../config/agent_skills/excerpt-knowledge-entity/SKILL.md) | Existing explicit catalog/load/resource APIs and opt-in Excerpt guidance. No production call site for `registerSkillTools()` was found in the inspected tree; API and package presence do not establish active host registration. | Package and component source; not entity binding, enabled host wiring, or an executor. |
| E5 | [`skill_delegation_context.h`](../include/llm/skill_delegation_context.h) and [LLM Skills context](../ai_context/developer_llm_wiki/LLM_SKILLS.md) | Exact grant attenuation and shared budgets exist as host-side primitives; the context carries no knowledge-entity identity and applies through delegated-handler paths, not automatically to ordinary handlers or RAG. | Source/API evidence; no end-to-end entity isolation result. |
| E6 | [Excerpt migration backlog](../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal) | Tracks open entity, migration, skill and acceptance work. | Plan only, not passing tests. |

E2–E3 support statements about a proposal, not operational guarantees. E1,
E4 and E5 establish source-level boundaries only; their presence does not
prove the proposed integrated path or its quality.

## VI. Experimental Methodology

### A. Setup

Prerequisite: implement and approve the entity, binding, version-fencing and
authorized execution paths, then preregister the exact test plan. Freeze
source commit, build/configuration, OS, hardware, corpus license and version,
index parameters, policy model, model/tokenizer/version, prompts, tool budget,
seeds, and package/resource digests. Record local versus external inference,
egress approval and costs. Freeze all systems before the held-out test set.
Use licensed/public or consented de-identified sources; never publish private
personal/entity data or credentials.

Construct a versioned corpus with several domains, source revisions, document
types, conflicting claims, unanswerable questions and synthetic personal/domain
permissions. Split by source family and time to avoid near-duplicate leakage;
publish split rules. At least two independent annotators label source locations,
claim support and conflicts on a blinded sample; measure agreement and
adjudicate disagreements. Determine sample size and minimum detectable effect
before execution; do not report a small convenience set as population evidence.

### B. Workloads and baselines

| Workload | Comparison / procedure | Question |
|---|---|---|
| W1: grounded answering | Raw-passage lexical/hybrid RAG, persistent-summary wiki, and Excerpt; optionally GraphRAG as a separately configured baseline. Match corpus snapshot, authorized scope, model, retrieval and final context budgets. | RQ1 |
| W2: entity and skill isolation | Same source/skill across personal and domain entities; attempt wrong tenant, forged IDs, nested escalation, exhausted shared budgets and context-free handler bypass. Include allowed operations as positive controls. | RQ2 |
| W3: revision and recovery | Race publication/read against source/policy changes and revocation; inject crash, cancellation, retry and restore; compare expected and actual authorized state. | RQ2 |
| W4: update and scale | Vary corpus size, changed-source fraction and dependency fan-out; compare full rebuild with dependency-based update when available. | RQ3 |

For W1, use identical task prompts and generation settings where possible;
report any unavoidable difference. Run repeated seeded trials where supported,
randomize condition order, and separate ingestion/review cost from query cost.
Preregister who curates and reviews each condition, their training, permitted
source access, review procedure and effort cap. Keep curation separate from
held-out evaluation labels and questions. Compare conditions at matched
curation/review effort as well as matched inference budgets; report quality
versus review time and disclose any unequal assistance rather than attributing
its benefit solely to the representation.
Include a no-persistence ablation and separate ablations for typed excerpts,
lineage and policy fencing; do not disable safeguards on real sensitive data.
Collect false positives as well as successful attacks and report unsupported
baseline capabilities rather than silently adding them.

### C. Metrics and analysis

- **Evidence:** resolvable citation fraction = accepted entries whose original
  revision and locator resolve / all accepted entries. Report denominator,
  unresolved and inaccessible sources separately. The architecture target is
  100% for acceptance, not an observed result.
- **Answer quality:** supported-claim fraction = human-supported factual claims
  / factual claims evaluated; report unsupported, contradicted and uncited
  counts, abstentions, answer coverage, inter-annotator agreement and
  per-domain distributions. Do not treat an empty answer as perfect.
- **Retrieval:** Recall@k against held-out labeled evidence and nDCG@k;
  report missing judgments and source-versus-excerpt matching rules. The
  module's proposed Recall@k >= 0.80 is an acceptance target, not a baseline.
- **Isolation and freshness:** count attempted and successful unauthorized
  disclosures and stale publications, including in-flight and cached cases;
  report coverage and denominators. Zero observed violations is not proof of
  zero risk. Measure revocation-to-last-disclosure and the policy-consistency
  conditions under which it is meaningful.
- **Cost:** p50/p95/p99 end-to-end and per-stage latency, throughput,
  ingestion/update time, peak memory, index/storage growth, tokens, cost and
  human review time. Include error/timeout rates and resource limits.

Report per-query paired effects with confidence intervals clustered by source
family, along with per-domain breakdowns. Preregister primary outcomes,
multiple-comparison treatment and practical effect thresholds; retain
inconclusive outcomes. Ragas-style automated diagnostics [7] are supplementary
and calibrated against human judgments, not ground truth.

## VII. Results

### A. Primary results

**Not measured.** The proposed runtime, evaluation corpus and experiment
harness are not yet available [E1–E6]. No empirical answer to RQ1–RQ3 is
claimed. Planned reporting: paired baseline comparisons, effect sizes and
confidence intervals for W1, a complete W2/W3 failure matrix, and W4
cost-versus-change-rate curves.

### B. Ablations / sensitivity

**Pending:** lineage, typed excerpt and bounded-skill ablations, scale and
revision-rate sweeps, model and retrieval sensitivity. Report failures and
reproducibility variance as well as favorable effects.

### C. Negative results

The current prototype's placeholder ingestion, local substring retrieval and
fixed dump counts [E1] are source-observed limitations, not experiment
outcomes. No planned hypothesis has yet been evaluated or falsified.

## VIII. Discussion

The design favors reviewable provenance and authority separation over a
single mutable summary. Potential costs include higher ingestion and review
work, lineage storage, revalidation fan-out, stricter denials and more complex
recovery. An index can reduce retrieval work but is a derived projection,
not independent authority [E2, E3]. The proposed architecture does not require
a graph database, a new microservice or a universal entity superclass.

### Claim boundaries

**Supported:** the repository contains the prototype limitations [E1], the
proposed architectural contracts [E2, E3], and explicit skill registry and
delegation primitives [E4, E5]. These observations are not measurements of
an end-to-end Excerpt deployment.

**Deferred:** improved faithfulness, complete provenance, immediate revocation,
absence of leakage, model-independent quality, throughput, costs and
production readiness require implementation and recorded evidence.

### Threats to validity

**Internal:** differing models, prompt lengths, retrieval budgets, annotation
effort or indexing freshness confound comparisons; match and report them.
**Construct:** citation resolution is not entailment, answer faithfulness is
not truth, and a synthetic attack suite is not a security proof.
**External:** public corpora, synthetic permissions and selected models may
not represent private, multilingual or evolving organizational data.
**Conclusion:** annotation disagreements, small samples, multiple comparisons
and stochastic generation can produce inconclusive or spurious effects.

## IX. Reproducibility & Artifact

Design sources are [E1–E6]. The observed repository base was
`f43916a9a30bc88ab10495c03d2ebf653a18b1aa`; this manuscript and linked
architecture changes were in a dirty working tree and are **not represented
by that commit alone**. Before experiments, publish the actual committed
revision and artifact manifest, or an explicitly reviewable patch with content
hashes. The historical Developer Wiki inventory is not a verified snapshot
of this worktree.

No experiment commands, expected duration or measurement artifacts are
available yet; fabricating them would make the protocol irreproducible.
After implementation, publish exact configure/build/test and benchmark
commands, datasets, seeds, environment, exclusions and machine-readable
outputs, subject to source rights and privacy restrictions.

## X. Limitations, Risk, Ethics

Source rights, copyright, retention and deletion obligations depend on the
deployment and jurisdiction; the design is not a compliance determination.
Protect personal notes, query logs, skill resources and audit metadata from
unauthorized access, including indirect leakage through counts and caches.
Redact or restrict research artifacts; approvals and informed consent are
necessary when appropriate. Secure deletion of already exported copies cannot
be guaranteed by the source system. Model-provider egress requires explicit
authorization. Human review, access controls and source citations reduce
specific risks but cannot guarantee factual correctness or prevent misuse.

## XI. Conclusion

We propose a testable architecture linking scoped knowledge entities,
scientific excerpts and bounded procedural skills while separating the
Developer Wiki from runtime knowledge. The contribution currently consists
of contracts and a research program; RQ1–RQ3 remain unanswered. Next steps
are human review of the design, implementation of the explicitly gated
paths, preregistration and execution of the comparative and fault workloads.

## References

[1] P. Lewis et al., “Retrieval-Augmented Generation for Knowledge-Intensive
NLP Tasks,” NeurIPS 2020, arXiv:2005.11401v4, 2021.
https://doi.org/10.48550/arXiv.2005.11401

[2] A. Karpathy, “LLM Wiki,” design note, 2026. Version accessed 2026-11-30:
https://gist.github.com/karpathy/442a6bf555914893e9891c11519de94f/raw/ac46de1ad27f92b28ac95459c782c07f6b8c964a/llm-wiki.md

[3] Universität Bonn, Institut für Archäologie und Kulturanthropologie,
“Leitfaden zum Lesen & Exzerpieren wissenschaftlicher Literatur,” teaching
guide, version 02/2023, accessed 2026-11-30.
https://www.iak.uni-bonn.de/de/institut/abteilungen/ekw/studium/downloads/leitfaden_exzerpt_02-23.pdf/@@download/file/Leitfaden_Exzerpt_02-23.pdf

[4] D. Edge et al., “From Local to Global: A Graph RAG Approach to
Query-Focused Summarization,” arXiv:2404.16130v2, 2025.
https://doi.org/10.48550/arXiv.2404.16130

[5] L. Moreau and P. Missier, eds., “PROV-DM: The PROV Data Model,” W3C
Recommendation, 30 April 2013. https://www.w3.org/TR/2013/REC-prov-dm-20130430/

[6] N. Thakur et al., “BEIR: A Heterogenous Benchmark for Zero-shot Evaluation
of Information Retrieval Models,” NeurIPS Datasets and Benchmarks 2021,
arXiv:2104.08663v4. https://doi.org/10.48550/arXiv.2104.08663

[7] S. Es, J. James, L. Espinosa-Anke and S. Schockaert, “Ragas: Automated
Evaluation of Retrieval Augmented Generation,” arXiv:2309.15217v2, 2025.
https://doi.org/10.48550/arXiv.2309.15217

---

## Appendix A. arXiv Submission Readiness Checklist

- [x] Title is specific and technically scoped.
- [x] Architecture, assumptions and proposed claim boundaries are stated.
- [ ] Closest related work and scientific novelty receive comprehensive review.
- [ ] Human reviewers approve data contracts, policy and research protocol.
- [ ] Target implementation and baseline systems are available and versioned.
- [ ] Corpus, annotation, sample size and analysis are preregistered.
- [ ] Experiments, negative results and reproducibility artifacts are recorded.
- [ ] Headline claims and references receive independent review.
- [ ] Final author attribution, commit and submission venue are approved.

## Appendix B. Claim-to-Evidence Traceability

| Claim | Evidence / status |
|---|---|
| A distinct entity-based architecture and separate data contracts are proposed. | E2–E3; design only. |
| Current plugin behavior is not a completed source-to-Excerpt path. | E1; source inspection. |
| Existing skills supply explicit guidance and delegation primitives, not entity authorization by default. | E4–E5; source inspection. |
| Quality, isolation and cost gains over baselines. | RQ1–RQ3 / W1–W4; unmeasured. |
