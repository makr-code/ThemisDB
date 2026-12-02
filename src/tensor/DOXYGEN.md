# TENSOR DOXYGEN

Author: ThemisDB Contributors
Created: 2026-09-20
Last Updated: 2026-12-02
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot coding agent
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References: include/tensor/; src/tensor/; tests/tensor/; benchmarks/tensor/
source: include/tensor/; src/tensor/; tests/tensor/; benchmarks/tensor/
source_class: generated
source_weight: 60

> Exact model backend not verifiable from final document text alone.

## Source
- This file is generated from module-scoped Doxygen XML.
- XML index (relative to the artifact output root): `tensor/xml/index.xml`
- Warnings log (relative to the artifact output root): `tensor/doxygen-warnings.log`

## Structure Metrics
- C/C++ Files (scanned): 92
- Compounds: 338
- Classes/Structs: 178
- Namespaces: 58
- File Compounds: 92

## Namespaces
- @000333333032305021065053114105311124256002362203
- @032230045155156322342225234034010236236171336342
- @041032271047277312250127135003174250240061210316
- @047156221213046154155116077217161206010357026305
- @060145276113103070241317317213125043067244125337
- @112340230131265323323340373260341346063322051317
- @120062006037072056254052157166327036107275050162
- @124343162246030272175234277130145230014000051261
- @213130215070251145014170373111345366013001260123
- @217026202061167306130227073115145027207244216327
- @242106051232143241151004103353065023226115122140
- @250232301262310204363023042241364247244100214134
- @260316147132255370025366061000102054026126106013
- @347314271267234250232027156137362176315041132156
- benchmark
- ingestion
- stubs
- testing
- themis
- themis::acceleration
- themis::acceleration::tensor_core
- themis::bench
- themis::bench::trnrg
- themis::distributed_tensor
- themis::distributed_tensor::detail
- themis::graph
- themis::index
- themis::ingestion
- themis::observability
- themis::query
- themis::rag
- themis::storage
- themis::tensor
- themis::tensor::@031014347016241306105250332233315155161135003124
- themis::tensor::@043111103036044223355262220021076224335340153226
- themis::tensor::@046162371374173070107330352361246322047114104255
- themis::tensor::@047162220345260136137172251301177111041000241156
- themis::tensor::@071224060315254027135226063267147337216013352220
- themis::tensor::@072103065057201022230046367202143162241314346074
- themis::tensor::@101320364221245075314076131204037012045076111242
- themis::tensor::@113157347261117237351126260005366322304001077225
- themis::tensor::@115064224116165262301050250013236345364252373176
- themis::tensor::@122110030307354375007364216210377246126170122076
- themis::tensor::@122201077220107214156354334314026072042177266317
- themis::tensor::@145104112274170346371151373136101162141322304355
- themis::tensor::@170120241167261222346334351053016151066200013362
- themis::tensor::@215243050106047351271167256360047006322220344374
- themis::tensor::@231043161020137264124261075144245265374136224236
- themis::tensor::@242301343362157112136142124264375000074033027352
- themis::tensor::@267210114317170070345020074065217306267125046034
- themis::tensor::@304073001136027307340243312113307267057131034105
- themis::tensor::@304250122167102107031246217204060356105225364307
- themis::tensor::@360172146104230110165307172260120103124155022317
- themis::tensor::bench
- themis::tensor::detail
- themis::tensor::test
- themis::tensor::test::@263067355252312314122157231366203304227277173271
- themis::tensor::test::@375211161060175024014072262023311311247131173177

## Types
### Classes
- ChaosInjector
- DreamCandidateStore
- DreamOrchestrator
- DreamPromotionController
- FindSimilarFixture
- FingerprintInsertFixture
- IDreamPromotionTarget
- LatencyTracker
- MemoryTracker
- StorageReductionFixture
- TensorCoreRegistryTest
- TensorFingerprintGraphCritical1Test
- TensorIndexManagerConcurrentTest
- TensorIngestionBridgeConcurrentTest
- TensorStressTest
- WorkloadMixer
- themis::tensor::AdapterRepository
- themis::tensor::AdaptiveRouting
- themis::tensor::CompositeDetector
- themis::tensor::CompressionFactory
- themis::tensor::CompressionGuard
- themis::tensor::ContentHashDetector
- themis::tensor::CostBasedPrioritization
- themis::tensor::DreamCandidateStore
- themis::tensor::DreamOrchestrator
- themis::tensor::DreamPromotionController
- themis::tensor::EmbeddingBasedDetector
- themis::tensor::FallbackCompressionStrategy
- themis::tensor::FallbackRoutingStrategy
- themis::tensor::FlatHTIndex
- themis::tensor::HTContractionEngine
- themis::tensor::HashingStrategy
- themis::tensor::HissReshaper
- themis::tensor::HissStructuralSearchEngine
- themis::tensor::HnswTTBridge
- themis::tensor::HyperIndexBuilder
- themis::tensor::ICompressionStrategy
- themis::tensor::IDreamPromotionTarget
- themis::tensor::IHierarchicalTuckerIndex
- themis::tensor::IImageEncoder
- themis::tensor::IPrioritizationStrategy
- themis::tensor::IRedundancyDetector
- themis::tensor::IRoutingStrategy
- themis::tensor::ITensorIndex
- themis::tensor::ITextEncoder
- themis::tensor::MetadataBasedDetector
- themis::tensor::PersistentTensorFingerprintGraph
- themis::tensor::QualityBasedRouting
- themis::tensor::QuantizationStrategy
- themis::tensor::RankBasedPrioritization
- themis::tensor::RedundancyFactory
- themis::tensor::ResilienceMonitor
- themis::tensor::RoutingFactory
- themis::tensor::RoutingGuard
- themis::tensor::SamplingStrategy
- themis::tensor::ShardAwareRouting
- themis::tensor::SimilarityBasedDetector
- themis::tensor::SimilarityBasedPrioritization
- themis::tensor::SummaryFactory
- themis::tensor::TNSRTask
- themis::tensor::TTDecompositionStrategy
- themis::tensor::TemplateCatalog
- themis::tensor::TensorButterflyOperator
- themis::tensor::TensorCompressionRoutingAccelerator
- themis::tensor::TensorCoreStorageBridge
- themis::tensor::TensorEdgeCaseHandler
- themis::tensor::TensorErrorHandler
- themis::tensor::TensorFingerprintGraph
- themis::tensor::TensorIndexManager
- themis::tensor::TensorIngestionBridge
- themis::tensor::TensorMidLayer
- themis::tensor::TensorMmapBridge
- themis::tensor::TensorNetworkGraph
- themis::tensor::TensorWorkflowObservability
- themis::tensor::UTRConverter
- themis::tensor::bench::TensorGraphSearchMatrixFixture
- themis::tensor::bench::TensorPipelineFixture
- themis::tensor::detail::DreamManifestValidator
- themis::tensor::test::FederatedTensorSummariesTest
- themis::tensor::test::RegistryTestCompressionStrategy
- themis::tensor::test::TensorEdgeCaseHandlerFixture
- themis::tensor::test::TensorMidLayerIntegrationTest
- themis::tensor::test::Test

### Structs
- DreamCandidateProvenance
- DreamGateReport
- DreamPromotionController::ActivePilot
- DreamPromotionRequest
- DreamRollbackEvidence
- DreamRunDescriptor
- DreamValidationEvidence
- WorkloadMixer::ExecutionStats
- WorkloadProfile
- stubs::BridgeRouter
- stubs::DedupEngine
- stubs::DedupGraph
- stubs::GraphQuery
- stubs::GraphStore
- stubs::TensorIndex
- stubs::TensorStore
- themis::bench::trnrg::MockView
- themis::bench::trnrg::TensorShape
- themis::tensor::AdapterMetadata
- themis::tensor::AdapterRepository::RepositoryStats
- themis::tensor::AdapterSummary
- themis::tensor::AdaptiveRouting::RouteMetrics
- themis::tensor::BaseTensorSummary
- themis::tensor::ButterflyConfig
- themis::tensor::ChunkSummary
- themis::tensor::ColumnSchema
- themis::tensor::CompositeDetector::DetectorEntry
- themis::tensor::CompressionConfig
- themis::tensor::CompressionResult
- themis::tensor::DreamCandidateArtifact
- themis::tensor::DreamCandidateProvenance
- themis::tensor::DreamGateOutcome
- themis::tensor::DreamGateReport
- themis::tensor::DreamPromotionController::ActivePilot
- themis::tensor::DreamPromotionRequest
- themis::tensor::DreamRollbackEvidence
- themis::tensor::DreamRunAuditEvent
- themis::tensor::DreamRunDescriptor
- themis::tensor::DreamValidationEvidence
- themis::tensor::EdgeCaseResult
- themis::tensor::EntitySummary
- themis::tensor::ErrorContext
- themis::tensor::FederatedTensorSummary
- themis::tensor::FingerprintEntry
- themis::tensor::FingerprintSummary
- themis::tensor::FlatHTIndex::Entry
- themis::tensor::GgmlCoreDescriptor
- themis::tensor::HTNode
- themis::tensor::HTSearchResult
- themis::tensor::HTTrain
- themis::tensor::HissConfig
- themis::tensor::HnswTTBridge::HnswLayer
- themis::tensor::HnswTTBridge::TTStore
- themis::tensor::HnswTTConfig
- themis::tensor::HyperIndexConfig
- themis::tensor::HyperIndexConfig::ForeignKeyEdge
- themis::tensor::HyperIndexConfig::ForeignKeyGraphConfig
- themis::tensor::HyperIndexTensor
- themis::tensor::IndexHandle
- themis::tensor::MmapCoreSlice
- themis::tensor::PackageSummary
- themis::tensor::PersistentTensorFingerprintGraph::PersistedEntry
- themis::tensor::QTTMappingDescriptor
- themis::tensor::QTTrain
- themis::tensor::RasterGrid
- themis::tensor::RedundancyMetrics
- themis::tensor::ResilienceMetrics
- themis::tensor::RoutingDecision
- themis::tensor::ShardSummary
- themis::tensor::SimilarityResult
- themis::tensor::TNSRConfig
- themis::tensor::TNSRReport
- themis::tensor::TableRow
- themis::tensor::TenantSimilaritySnapshot
- themis::tensor::TensorAccelerationStats
- themis::tensor::TensorEdgeCaseHandler::EdgeCaseStats
- themis::tensor::TensorErrorHandler::OperationStats
- themis::tensor::TensorFingerprintGraph::GraphStats
- themis::tensor::TensorGraphEdge
- themis::tensor::TensorGraphNode
- themis::tensor::TensorIndexStats
- themis::tensor::TensorInt8AccelerationResult
- themis::tensor::TensorLayerContext
- themis::tensor::TensorLayerPlan
- themis::tensor::TensorLayerSummary
- themis::tensor::TensorMmapBridge::Region
- themis::tensor::TensorRoutingAccelerationResult
- themis::tensor::TensorSearchResult
- themis::tensor::TensorTrain
- themis::tensor::TensorTrainCore
- themis::tensor::TensorWorkflowHealthSummary
- themis::tensor::TensorWorkflowSloConfig
- themis::tensor::UTRConfig
- themis::tensor::test::MockTensor
- themis::tensor::test::MockView

## Notes
- This is a derived artifact. Do not manually edit semantic content.
- Exact model backend is not verifiable from the generated document.
- Regenerate with `python3 scripts/generate_module_doxygen_xml.py --repo-root . --modules tensor --output-root build/module-doxygen --manifest build/module-doxygen/manifest.json --summary-md build/module-doxygen/summary.md --write-module-markdown`.

## Detailed Function Documentation (Soll-Ist)
- Functions extracted: 1268

### ChaosInjector

#### `ChaosInjector(double failure_rate=0.05, uint64_t delay_us=10)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:179
- Brief: n/a
- Parameters:
  - `failure_rate` (double): n/a
  - `delay_us` (uint64_t): n/a

#### `void injectDelay()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:190
- Brief: Inject random delay.
- Parameters: none

#### `bool shouldFail()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:184
- Brief: Returns true if this operation should fail.
- Parameters: none

### DreamCandidateStore

#### `DreamCandidateStore()`
- Source: `include/tensor/dream_candidate_store.h`:52
- Brief: Creates a process-local store for callers that do not inject storage.
- Parameters: none
- Details: Data is volatile and is not shared with other store instances.

#### `DreamCandidateStore(std::shared_ptr< storage::ITensorStorageBackend > backend)`
- Source: `include/tensor/dream_candidate_store.h`:63
- Brief: Creates a store backed by an isolated tensor key namespace.
- Parameters:
  - `backend` (std::shared_ptr< storage::ITensorStorageBackend >): Non-null backend; use a durable backend to retain candidates across process restarts.
- Throws:
  - std::invalid_argument: if backend is null.
- Details: backend Non-null backend; use a durable backend to retain candidates across process restarts. std::invalid_argument if backend is null. Duplicate IDs are rejected atomically when the backend implements putIfAbsent(); unsupported backends fail closed. Backends shared across processes must provide storage-native atomic insertion.

#### `std::optional< std::string > exportArtifact(const std::string &candidate_id) const`
- Source: `include/tensor/dream_candidate_store.h`:95
- Brief: Exports a stored candidate as a checksummed JSON envelope.
- Parameters:
  - `candidate_id` (const std::string &): Identifier previously accepted by this store.
- Return: Serialized envelope, or std::nullopt when absent or invalid.
- Details: candidate_id Identifier previously accepted by this store. Serialized envelope, or std::nullopt when absent or invalid.

#### `std::optional< DreamCandidateArtifact > get(const std::string &candidate_id) const`
- Source: `include/tensor/dream_candidate_store.h`:87
- Brief: Reads a candidate only when its required provenance and checksum pass.
- Parameters:
  - `candidate_id` (const std::string &): Identifier previously accepted by store() or importArtifact().
- Return: Candidate copy, or std::nullopt when absent or invalid.
- Details: candidate_id Identifier previously accepted by store() or importArtifact(). Candidate copy, or std::nullopt when absent or invalid.

#### `bool importArtifact(const std::string &serialized, std::string *error=nullptr)`
- Source: `include/tensor/dream_candidate_store.h`:105
- Brief: Validates a serialized envelope before storing it in this isolated store.
- Parameters:
  - `serialized` (const std::string &): JSON envelope emitted by exportArtifact().
  - `error` (std::string *): Optional failure reason; cleared on success.
- Return: True when the envelope is valid and inserted atomically; false for malformed input, a duplicate ID, or a backend failure.
- Details: serialized JSON envelope emitted by exportArtifact(). error Optional failure reason; cleared on success. True when the envelope is valid and inserted atomically; false for malformed input, a duplicate ID, or a backend failure.

#### `std::string storageKeyFor(const std::string &candidate_id)`
- Source: `include/tensor/dream_candidate_store.h`:117
- Brief: n/a
- Parameters:
  - `candidate_id` (const std::string &): n/a

#### `bool store(const std::string &candidate_id, const nlohmann::json &payload, const DreamCandidateProvenance &provenance, std::string *error=nullptr)`
- Source: `include/tensor/dream_candidate_store.h`:77
- Brief: Validates and stores a synthetic candidate without overwriting IDs.
- Parameters:
  - `candidate_id` (const std::string &): Non-empty candidate identifier.
  - `payload` (const nlohmann::json &): Non-null JSON candidate payload.
  - `provenance` (const DreamCandidateProvenance &): Must contain both true labels and a non-blank run ID.
  - `error` (std::string *): Optional failure reason; cleared on success.
- Return: True when the candidate was stored; false for malformed input, a duplicate ID, or a backend failure.
- Details: candidate_id Non-empty candidate identifier. payload Non-null JSON candidate payload. provenance Must contain both true labels and a non-blank run ID. error Optional failure reason; cleared on success. True when the candidate was stored; false for malformed input, a duplicate ID, or a backend failure. The checksum detects accidental corruption; it is not an authenticity proof. Backend failures cause the write to fail without fallback.

#### `bool verifyArtifact(const DreamCandidateArtifact &artifact) noexcept`
- Source: `include/tensor/dream_candidate_store.h`:113
- Brief: Verifies required labels and the envelope checksum.
- Parameters:
  - `artifact` (const DreamCandidateArtifact &): Candidate artifact to validate.
- Return: True only when the complete provenance envelope is valid.
- Details: artifact Candidate artifact to validate. True only when the complete provenance envelope is valid.

### DreamGateReport

#### `bool permitsPromotionCandidate() const noexcept`
- Source: `include/tensor/dream_orchestrator.h`:120
- Brief: Returns true only when every required validation and security gate passes.
- Parameters: none
- Return: True when a promotion-candidate recommendation is permitted.
- Details: True when a promotion-candidate recommendation is permitted.

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_orchestrator.h`:114
- Brief: Serializes the normalized report, including reasons and metrics.
- Parameters: none
- Return: JSON report whose run_id identifies the validated run; unavailable metrics are null and all five gate statuses are present.
- Details: JSON report whose run_id identifies the validated run; unavailable metrics are null and all five gate statuses are present.

### DreamOrchestrator

#### `DreamOrchestrator()`
- Source: `include/tensor/dream_orchestrator.h`:166
- Brief: n/a
- Parameters: none

#### `std::optional< DreamRunDescriptor > StartDreamRun(const std::string &mode, const std::string &policy_version, const std::string &dataset_ref, const std::vector< std::int64_t > &seed_set, std::string *error=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:203
- Brief: Creates a new Dream run and fails closed when the mode is not dream_research.
- Parameters:
  - `mode` (const std::string &): Runtime mode. Must be exactly dream_research.
  - `policy_version` (const std::string &): Policy version string attached to the descriptor.
  - `dataset_ref` (const std::string &): Nonempty dataset name/reference, bound to manifest.dataset.name. Snapshot and split hashes are not captured or authenticated here.
  - `seed_set` (const std::vector< std::int64_t > &): Nonempty, nonnegative seed set used for deterministic replay.
  - `error` (std::string *): Optional text reason returned on rejection.
  - `reason_class` (DreamRunAuditReasonClass *): Optional explicit failure class returned on rejection.
- Return: Persisted descriptor on success; std::nullopt on rejection.
- Details: mode Runtime mode. Must be exactly dream_research. policy_version Policy version string attached to the descriptor. dataset_ref Nonempty dataset name/reference, bound to manifest.dataset.name. Snapshot and split hashes are not captured or authenticated here. seed_set Nonempty, nonnegative seed set used for deterministic replay. error Optional text reason returned on rejection. reason_class Optional explicit failure class returned on rejection. Persisted descriptor on success; std::nullopt on rejection.

#### `bool abortRun(const std::string &run_id, const std::string &reason)`
- Source: `include/tensor/dream_orchestrator.h`:249
- Brief: Records a run abort in the audit log and resets to the safe baseline state.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
- Details: Any existing gate report remains available for audit but cannot authorize transitions until fresh validation completes. Clears the finalized manifest, if any; finalization must be repeated.

#### `std::vector< DreamRunAuditEvent > auditLog() const`
- Source: `include/tensor/dream_orchestrator.h`:330
- Brief: Returns the full audit trail for start, abort, and failure events.
- Parameters: none

#### `bool failRun(const std::string &run_id, const std::string &reason, DreamRunAuditReasonClass reason_class=DreamRunAuditReasonClass::generic_failure)`
- Source: `include/tensor/dream_orchestrator.h`:258
- Brief: Records an explicit failure reason and preserves the audit trail.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `reason_class` (DreamRunAuditReasonClass): n/a
- Details: Any existing gate report remains available for audit but cannot authorize transitions until fresh validation completes. Clears the finalized manifest, if any; finalization must be repeated.

#### `std::optional< nlohmann::json > finalizeManifest(const std::string &run_id, const nlohmann::json &manifest)`
- Source: `include/tensor/dream_orchestrator.h`:308
- Brief: Validates and stores an unchanged canonical Dream-Mode manifest.
- Parameters:
  - `run_id` (const std::string &): Existing run whose identity, mode, dataset name and seeds must match.
  - `manifest` (const nlohmann::json &): Complete JSON packet conforming to the embedded canonical DREAM_MODE_MANIFEST_SCHEMA.json; fields are never repaired. Decision rationale and approved_by must be nonblank for every decision. Promotion additionally requires a stored, non-reset, passing report keyed by run_id. An optional results.gate_report_ref must equal that same report's run_id.
- Return: Owned copy of the stored manifest, or std::nullopt on rejection. All rejections include a reason in the audit trail; no fallback manifest is emitted. no_go is always permitted for valid matching evidence; research_only requires no failed or reset evidence.
- Details: run_id Existing run whose identity, mode, dataset name and seeds must match. manifest Complete JSON packet conforming to the embedded canonical DREAM_MODE_MANIFEST_SCHEMA.json; fields are never repaired. Decision rationale and approved_by must be nonblank for every decision. Promotion additionally requires a stored, non-reset, passing report keyed by run_id. An optional results.gate_report_ref must equal that same report's run_id. Owned copy of the stored manifest, or std::nullopt on rejection. All rejections include a reason in the audit trail; no fallback manifest is emitted. no_go is always permitted for valid matching evidence; research_only requires no failed or reset evidence. Thread-safe and in-memory only. Gate and safety claims must match current evidence (hold/false without a fresh report), as must available finite report metrics. Snapshot/split hashes, missing metrics and latency are caller-supplied, not independently verified. Finalization performs no activation or transfer. Identical retries return the stored packet; changed packets, validation, and transitions are rejected after success. Abort/failure clears the trusted packet and invalidates evidence before a new finalization.

#### `std::string gateStatusToString(DreamGateStatus status) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:189
- Brief: Converts the shared gate status to its stable schema spelling.
- Parameters:
  - `status` (DreamGateStatus): n/a
- Return: pass, hold, or fail; unknown enum values fail closed as fail.
- Details: pass, hold, or fail; unknown enum values fail closed as fail.

#### `std::optional< nlohmann::json > getFinalizedManifestByRunId(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:318
- Brief: Retrieves a previously finalized manifest without exposing mutable storage.
- Parameters:
  - `run_id` (const std::string &): Run identifier to look up.
- Return: Owned copy, or std::nullopt if unknown, not finalized, or reset.
- Details: run_id Run identifier to look up. Owned copy, or std::nullopt if unknown, not finalized, or reset. Thread-safe; copies cannot mutate the trusted manifest. Storage lasts only for this orchestrator's lifetime, until an abort or failure.

#### `std::optional< DreamGateReport > getGateReportByRunId(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:283
- Brief: Retrieves the most recently stored validation report for a run.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run identifier.
- Return: Stored report, or std::nullopt when no report exists.
- Details: run_id Existing Dream run identifier. Stored report, or std::nullopt when no report exists. Thread-safe; reports do not survive orchestrator destruction.

#### `std::optional< DreamRunDescriptor > getRunById(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:324
- Brief: Returns a persisted descriptor keyed by run_id.
- Parameters:
  - `run_id` (const std::string &): n/a

#### `bool isAllowedTransition(DreamRunState from_state, DreamRunState to_state) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:171
- Brief: Returns true when the requested transition is part of the canonical matrix.
- Parameters:
  - `from_state` (DreamRunState): n/a
  - `to_state` (DreamRunState): n/a

#### `std::string reasonClassToString(DreamRunAuditReasonClass reason_class) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:182
- Brief: Converts reason class to a stable audit label.
- Parameters:
  - `reason_class` (DreamRunAuditReasonClass): n/a

#### `void recordAuditLocked(const std::string &run_id, DreamRunState state, const std::string &phase, const std::string &reason, DreamRunAuditReasonClass reason_class)`
- Source: `include/tensor/dream_orchestrator.h`:339
- Brief: n/a
- Parameters:
  - `run_id` (const std::string &): n/a
  - `state` (DreamRunState): n/a
  - `phase` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `reason_class` (DreamRunAuditReasonClass): n/a

#### `std::string serializeRunDescriptor(const DreamRunDescriptor &descriptor) const`
- Source: `include/tensor/dream_orchestrator.h`:335
- Brief: Serializes a run descriptor into a canonical JSON packet.
- Parameters:
  - `descriptor` (const DreamRunDescriptor &): n/a

#### `std::optional< DreamRunDescriptor > startRun(const std::string &mode, const std::string &policy_version, const std::string &dataset_ref, const std::vector< std::int64_t > &seed_set, std::string *error=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:214
- Brief: Backwards-compatible alias for StartDreamRun(); matches issue wording.
- Parameters:
  - `mode` (const std::string &): n/a
  - `policy_version` (const std::string &): n/a
  - `dataset_ref` (const std::string &): n/a
  - `seed_set` (const std::vector< std::int64_t > &): n/a
  - `error` (std::string *): n/a
  - `reason_class` (DreamRunAuditReasonClass *): n/a

#### `std::string toString(DreamRunState state) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:177
- Brief: Converts a run state to an explicit and stable string.
- Parameters:
  - `state` (DreamRunState): n/a

#### `bool transitionRun(const std::string &run_id, DreamRunState next_state, std::string *detail=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:238
- Brief: Applies a lifecycle transition only when its required gates pass.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run identifier.
  - `next_state` (DreamRunState): Requested lifecycle state.
  - `detail` (std::string *): Optional error or rejection explanation.
  - `reason_class` (DreamRunAuditReasonClass *): Optional failure classification.
- Return: True when the state changes; false for invalid transitions, missing reports, or non-passing required gates.
- Details: run_id Existing Dream run identifier. next_state Requested lifecycle state. detail Optional error or rejection explanation. reason_class Optional failure classification. True when the state changes; false for invalid transitions, missing reports, or non-passing required gates. R0->R1, R1->R2, and R2->R3 require all five gates and the security outcome to pass. Reaching R3 records lifecycle state only; it does not authorize or execute promotion transfer. Finalized runs reject transitions until abortRun()/failRun() clears the manifest and requires fresh validation.

#### `void updateDescriptorTimestampLocked(std::string &run_id)`
- Source: `include/tensor/dream_orchestrator.h`:345
- Brief: n/a
- Parameters:
  - `run_id` (std::string &): n/a

#### `std::optional< DreamGateReport > validateRun(const std::string &run_id, const DreamValidationEvidence &evidence)`
- Source: `include/tensor/dream_orchestrator.h`:273
- Brief: Aggregates module-produced evidence and stores its report by run ID.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run receiving the validation result.
  - `evidence` (const DreamValidationEvidence &): Completed evaluation, ethics, and security evidence; absent measurements remain on hold.
- Return: Stored report, or std::nullopt when run_id is unknown or the run has a finalized manifest (rejection is audited).
- Details: run_id Existing Dream run receiving the validation result. evidence Completed evaluation, ethics, and security evidence; absent measurements remain on hold. Stored report, or std::nullopt when run_id is unknown or the run has a finalized manifest (rejection is audited). Thread-safe. The report is retained in this orchestrator's in-memory store for the lifetime of the instance.

### DreamPromotionController

#### `DreamPromotionController(IDreamPromotionTarget &target)`
- Source: `include/tensor/dream_promotion_controller.h`:96
- Brief: n/a
- Parameters:
  - `target` (IDreamPromotionTarget &): n/a

#### `bool activatePilot(const DreamPromotionRequest &request, const DreamGateReport &report, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:106
- Brief: Transfers and activates a candidate only after all safety prerequisites pass.
- Parameters:
  - `request` (const DreamPromotionRequest &): Candidate, manifest, and human approval references.
  - `report` (const DreamGateReport &): Validated report for the same run.
  - `error` (std::string *): Optional denial or backend failure reason.
- Return: True only when the pilot was activated.
- Details: request Candidate, manifest, and human approval references. report Validated report for the same run. error Optional denial or backend failure reason. True only when the pilot was activated.

#### `std::optional< DreamRollbackEvidence > deactivate(const std::string &run_id, const std::string &reason, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:124
- Brief: Deactivates a pilot through the same idempotent rollback path.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `std::optional< DreamRollbackEvidence > rollback(const std::string &run_id, const std::string &reason, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:116
- Brief: Restores the active pilot and emits quarantine/rollback evidence.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `error` (std::string *): n/a
- Details: Repeating a completed rollback returns the original evidence without invoking the target again.

### DreamRollbackEvidence

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_promotion_controller.h`:37
- Brief: n/a
- Parameters: none

### DreamRunDescriptor

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_orchestrator.h`:141
- Brief: Serializes the descriptor into a JSON document for persistence/audit.
- Parameters: none

### FindSimilarFixture

#### `void SetUp(const ::benchmark::State &state) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:147
- Brief: n/a
- Parameters:
  - `state` (const ::benchmark::State &): n/a

#### `void TearDown(const ::benchmark::State &) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ::benchmark::State &): n/a

### FingerprintInsertFixture

#### `void SetUp(const ::benchmark::State &state) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:78
- Brief: n/a
- Parameters:
  - `state` (const ::benchmark::State &): n/a

#### `void TearDown(const ::benchmark::State &) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:101
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ::benchmark::State &): n/a

### IDreamPromotionTarget

#### `bool activatePilot(const std::string &run_id, const std::string &checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:73
- Brief: Activates the already checkpointed pilot state.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `bool createRollbackCheckpoint(const std::string &run_id, const std::string &manifest_ref, std::string *checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:54
- Brief: Persists the pre-activation state and returns its durable reference.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `manifest_ref` (const std::string &): n/a
  - `checkpoint_ref` (std::string *): n/a
  - `error` (std::string *): n/a

#### `bool rollbackPilot(const std::string &run_id, const std::string &checkpoint_ref, const std::string &reason, DreamRollbackEvidence *evidence, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:83
- Brief: Restores the checkpoint and emits quarantine and manifest evidence atomically.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `evidence` (DreamRollbackEvidence *): n/a
  - `error` (std::string *): n/a
- Details: Implementations must leave the pilot restored, or leave it unchanged if any part of the operation cannot be committed.

#### `bool transferToPilot(const std::string &run_id, const std::vector< std::string > &candidate_ids, const std::string &manifest_ref, const std::string &checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:63
- Brief: Atomically transfers candidates into the controlled pilot staging boundary.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `candidate_ids` (const std::vector< std::string > &): n/a
  - `manifest_ref` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `~IDreamPromotionTarget()=default`
- Source: `include/tensor/dream_promotion_controller.h`:49
- Brief: n/a
- Parameters: none

### LatencyTracker

#### `uint64_t count() const`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:153
- Brief: n/a
- Parameters: none

#### `double p50_ms() const`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:149
- Brief: n/a
- Parameters: none

#### `double p95_ms() const`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:150
- Brief: n/a
- Parameters: none

#### `double p99_ms() const`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:151
- Brief: n/a
- Parameters: none

#### `double percentile(int p) const`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:156
- Brief: n/a
- Parameters:
  - `p` (int): n/a

#### `void record(uint64_t latency_ns)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:145
- Brief: n/a
- Parameters:
  - `latency_ns` (uint64_t): n/a

### MemoryTracker

#### `uint64_t currentUsageBytes()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:216
- Brief: n/a
- Parameters: none

### StorageReductionFixture

#### `void SetUp(const ::benchmark::State &state) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:209
- Brief: n/a
- Parameters:
  - `state` (const ::benchmark::State &): n/a

#### `void TearDown(const ::benchmark::State &) override`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:255
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ::benchmark::State &): n/a

### TensorCoreRegistryTest

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:294
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:299
- Brief: n/a
- Parameters: none

### TensorFingerprintGraphCritical1Test

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:45
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:53
- Brief: n/a
- Parameters: none

#### `size_t countDiagnosticsWithCode(const std::string &error_code)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:63
- Brief: Count emitted diagnostics matching a specific error code.
- Parameters:
  - `error_code` (const std::string &): The TENSOR error code to search for (e.g., "TENSOR-9510")
- Return: Number of matching diagnostic events
- Details: error_code The TENSOR error code to search for (e.g., "TENSOR-9510") Number of matching diagnostic events

### TensorIndexManagerConcurrentTest

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:27
- Brief: n/a
- Parameters: none

### TensorIngestionBridgeConcurrentTest

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:56
- Brief: n/a
- Parameters: none

### TensorStressTest

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:360
- Brief: n/a
- Parameters: none

### WorkloadMixer

#### `WorkloadMixer(const WorkloadProfile &profile, TensorFingerprintGraph &graph)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:229
- Brief: n/a
- Parameters:
  - `profile` (const WorkloadProfile &): n/a
  - `graph` (TensorFingerprintGraph &): n/a

#### `ExecutionStats execute()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:246
- Brief: n/a
- Parameters: none

#### `void executeQuery()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:318
- Brief: n/a
- Parameters: none

#### `void executeRemove()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:337
- Brief: n/a
- Parameters: none

#### `void executeStore()`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:331
- Brief: n/a
- Parameters: none

#### `void populateOperationSequence(std::vector< int > &seq)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:301
- Brief: n/a
- Parameters:
  - `seq` (std::vector< int > &): n/a

### bench_tensor_dedicated_gates.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:153
- Brief: n/a
- Parameters: none

#### `void BM_TN_BM_01_TensorInsertP95(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:74
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TN_BM_02_GraphQueryP95(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:98
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TN_BM_03_DedupThroughput(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:118
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TN_BM_04_BridgeRoutingP99(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:138
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `Threads(1) -> Threads(4) ->UseRealTime()`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (1): n/a

### bench_tensor_deduplication_manager.cpp

#### `Arg(100) -> Arg(1000) ->Unit(benchmark::kMillisecond)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (100): n/a

#### `Arg(1000) -> Arg(10000) ->Unit(benchmark::kMillisecond) ->Repetitions(3) ->UseRealTime()`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:281
- Brief: n/a
- Parameters:
  - `<unnamed>` (1000): n/a

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:287
- Brief: n/a
- Parameters: none

#### `void BM_TDM_JournalReplayThroughput(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:103
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TDM_MixedReadHeavyWorkload(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:229
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TDM_SnapshotRestoreRoundTrip(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:69
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TDM_StoreInsert(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:187
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TDM_StoreOverwrite(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_deduplication_manager.cpp`:152
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

### bench_tensor_dynamic_update.cpp

#### `Arg(100) -> Arg(1000) ->Arg(10000) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:102
- Brief: n/a
- Parameters:
  - `<unnamed>` (100): n/a

#### `void BDU01_DeltaLogAppendThroughput(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:86
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU02_ExtractWindowSmall(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:110
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU03_ExtractWindowLarge(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:125
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU04_EstimateChangeFraction(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:141
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU05_SerializeDeserializeRoundTrip(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:154
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU06_DecideStrategyPatch(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:177
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU07_DecideStrategyPartialRefit(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:195
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU08_DecideStrategyRebuild(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:213
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU09_GarbageCollectCost(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:231
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU10_GetStatsHighEntryCount(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:249
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU_Smoke_AppendAndExtract(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:264
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BDU_Smoke_DecideStrategy(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:276
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `BENCHMARK(BDU02_ExtractWindowSmall) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU02_ExtractWindowSmall): n/a

#### `BENCHMARK(BDU03_ExtractWindowLarge) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:136
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU03_ExtractWindowLarge): n/a

#### `BENCHMARK(BDU04_EstimateChangeFraction) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:149
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU04_EstimateChangeFraction): n/a

#### `BENCHMARK(BDU05_SerializeDeserializeRoundTrip) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:172
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU05_SerializeDeserializeRoundTrip): n/a

#### `BENCHMARK(BDU06_DecideStrategyPatch) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:190
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU06_DecideStrategyPatch): n/a

#### `BENCHMARK(BDU07_DecideStrategyPartialRefit) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:208
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU07_DecideStrategyPartialRefit): n/a

#### `BENCHMARK(BDU08_DecideStrategyRebuild) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:226
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU08_DecideStrategyRebuild): n/a

#### `BENCHMARK(BDU09_GarbageCollectCost) -> Unit(benchmark::kMillisecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:244
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU09_GarbageCollectCost): n/a

#### `BENCHMARK(BDU10_GetStatsHighEntryCount) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:258
- Brief: n/a
- Parameters:
  - `<unnamed>` (BDU10_GetStatsHighEntryCount): n/a

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:288
- Brief: n/a
- Parameters: none

#### `Iterations(1000) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_dynamic_update.cpp`:273
- Brief: n/a
- Parameters:
  - `<unnamed>` (1000): n/a

### bench_tensor_fingerprint.cpp

#### `Arg(10) -> Arg(100) ->Unit(benchmark::kMillisecond)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:293
- Brief: n/a
- Parameters:
  - `<unnamed>` (10): n/a

#### `Arg(100000) -> Unit(benchmark::kMillisecond)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:197
- Brief: n/a
- Parameters:
  - `<unnamed>` (100000): n/a

#### `Arg(2) -> Arg(4) ->Arg(8) ->Unit(benchmark::kMillisecond) ->Iterations(200)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:132
- Brief: n/a
- Parameters:
  - `<unnamed>` (2): n/a

#### `BENCHMARK_DEFINE_F(FindSimilarFixture, BM_FindSimilar_100K)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (FindSimilarFixture): n/a
  - `<unnamed>` (BM_FindSimilar_100K): n/a

#### `BENCHMARK_DEFINE_F(FingerprintInsertFixture, BM_FingerprintInsert)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:113
- Brief: n/a
- Parameters:
  - `<unnamed>` (FingerprintInsertFixture): n/a
  - `<unnamed>` (BM_FingerprintInsert): n/a

#### `BENCHMARK_DEFINE_F(StorageReductionFixture, BM_StorageReductionRatio)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:267
- Brief: n/a
- Parameters:
  - `<unnamed>` (StorageReductionFixture): n/a
  - `<unnamed>` (BM_StorageReductionRatio): n/a

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:297
- Brief: n/a
- Parameters: none

#### `std::shared_ptr< TensorNetworkStorageEngine > makeBenchEngine()`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:61
- Brief: n/a
- Parameters: none

#### `TTTrain makeBenchTrain(const std::vector< float > &data, const std::vector< std::size_t > &shape, double eps=0.05)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:50
- Brief: n/a
- Parameters:
  - `data` (const std::vector< float > &): n/a
  - `shape` (const std::vector< std::size_t > &): n/a
  - `eps` (double): n/a

#### `std::vector< float > makeRandVec(std::size_t n, unsigned seed=42)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:29
- Brief: n/a
- Parameters:
  - `n` (std::size_t): n/a
  - `seed` (unsigned): n/a

#### `std::vector< float > makeSharedVec(std::size_t n, unsigned base_seed, float noise_scale=0.001f)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint.cpp`:39
- Brief: n/a
- Parameters:
  - `n` (std::size_t): n/a
  - `base_seed` (unsigned): n/a
  - `noise_scale` (float): n/a

### bench_tensor_fingerprint_graph.cpp

#### `Arg(1) -> Arg(2) ->Arg(4) ->Arg(8) ->Unit(benchmark::kMillisecond) ->MinTime(0.5) ->UseRealTime()`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:295
- Brief: n/a
- Parameters:
  - `<unnamed>` (1): n/a

#### `Arg(100) -> Arg(1000) ->Arg(10000) ->Unit(benchmark::kMillisecond) ->MinTime(0.5)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:136
- Brief: n/a
- Parameters:
  - `<unnamed>` (100): n/a

#### `Arg(1000) -> Arg(10000) ->Unit(benchmark::kNanosecond) ->MinTime(0.1)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:327
- Brief: n/a
- Parameters:
  - `<unnamed>` (1000): n/a

#### `Args({100, 10}) -> Args({1000, 10}) ->Args({10000, 10}) ->Args({50000, 10}) ->Unit(benchmark::kMillisecond) ->MinTime(0.5) ->Repetitions(5) ->UseRealTime()`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` ({100, 10}): n/a

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:364
- Brief: n/a
- Parameters: none

#### `void BM_TFG_ConcurrentReads(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:258
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_ExportPersistedGraph(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:339
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_FindSimilar(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:185
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_Insert_SingleNode(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:150
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_Insert_Throughput(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:108
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_Neighbours(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:223
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TFG_NodeCount(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_fingerprint_graph.cpp`:310
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

### bench_tensor_integration_baseline.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:880
- Brief: n/a
- Parameters: none

### bench_tensor_release_gates.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:336
- Brief: n/a
- Parameters: none

### stubs::BridgeRouter

#### `bool route(uint64_t tok)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:53
- Brief: n/a
- Parameters:
  - `tok` (uint64_t): n/a

### stubs::DedupEngine

#### `bool dedup(uint64_t fp)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:44
- Brief: n/a
- Parameters:
  - `fp` (uint64_t): n/a

### stubs::DedupGraph

#### `bool replay(uint64_t fp)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:40
- Brief: n/a
- Parameters:
  - `fp` (uint64_t): n/a

### stubs::GraphQuery

#### `bool query(uint64_t id)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:35
- Brief: n/a
- Parameters:
  - `id` (uint64_t): n/a

### stubs::GraphStore

#### `bool read_node(uint64_t id)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:58
- Brief: n/a
- Parameters:
  - `id` (uint64_t): n/a

#### `bool write_node(uint64_t id)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:54
- Brief: n/a
- Parameters:
  - `id` (uint64_t): n/a

### stubs::TensorIndex

#### `bool insert(uint64_t id, const std::vector< float > &vec)`
- Source: `benchmarks/tensor/bench_tensor_dedicated_gates.cpp`:26
- Brief: n/a
- Parameters:
  - `id` (uint64_t): n/a
  - `vec` (const std::vector< float > &): n/a

### stubs::TensorStore

#### `bool insert(uint64_t tensor_id, std::vector< float > &)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:30
- Brief: n/a
- Parameters:
  - `tensor_id` (uint64_t): n/a
  - `<unnamed>` (std::vector< float > &): n/a

### test_tensor_core_matmul.cpp

#### `TEST(TensorCoreMatmul, BackendCapabilitiesHasMatrixOpsField)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:280
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (BackendCapabilitiesHasMatrixOpsField): n/a

#### `TEST(TensorCoreMatmul, CPULauncher2x2Times2x2)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncher2x2Times2x2): n/a

#### `TEST(TensorCoreMatmul, CPULauncherAlpha)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherAlpha): n/a

#### `TEST(TensorCoreMatmul, CPULauncherBeta)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:139
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherBeta): n/a

#### `TEST(TensorCoreMatmul, CPULauncherIdentityMatrix)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:109
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherIdentityMatrix): n/a

#### `TEST(TensorCoreMatmul, CPULauncherNonSquare)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:150
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherNonSquare): n/a

#### `TEST(TensorCoreMatmul, CPULauncherNullInputReturnsError)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:164
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherNullInputReturnsError): n/a

#### `TEST(TensorCoreMatmul, CPULauncherZeroDimensionReturnsError)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:169
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPULauncherZeroDimensionReturnsError): n/a

#### `TEST(TensorCoreMatmul, CPUMatrixBackendCapabilities)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:232
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPUMatrixBackendCapabilities): n/a

#### `TEST(TensorCoreMatmul, CPUMatrixBackendDispatchTable)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:259
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPUMatrixBackendDispatchTable): n/a

#### `TEST(TensorCoreMatmul, CPUMatrixBackendInitializeAndShutdown)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:224
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPUMatrixBackendInitializeAndShutdown): n/a

#### `TEST(TensorCoreMatmul, CPUMatrixBackendIsAlwaysAvailable)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:217
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPUMatrixBackendIsAlwaysAvailable): n/a

#### `TEST(TensorCoreMatmul, CPUMatrixBackendMatmul)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:242
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (CPUMatrixBackendMatmul): n/a

#### `TEST(TensorCoreMatmul, DequantizeBasic)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:460
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DequantizeBasic): n/a

#### `TEST(TensorCoreMatmul, DequantizeNullDstNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:487
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DequantizeNullDstNoOp): n/a

#### `TEST(TensorCoreMatmul, DequantizeNullSrcNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:479
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DequantizeNullSrcNoOp): n/a

#### `TEST(TensorCoreMatmul, DequantizeWithScale)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:470
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DequantizeWithScale): n/a

#### `TEST(TensorCoreMatmul, DequantizeZeroNNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:493
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DequantizeZeroNNoOp): n/a

#### `TEST(TensorCoreMatmul, DispatchMatmulFP32NoCuda)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:180
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DispatchMatmulFP32NoCuda): n/a

#### `TEST(TensorCoreMatmul, DispatchMatmulRejectsNullPointers)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:205
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (DispatchMatmulRejectsNullPointers): n/a

#### `TEST(TensorCoreMatmul, MatrixKernelDispatchCanBePopulated)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixKernelDispatchCanBePopulated): n/a

#### `TEST(TensorCoreMatmul, MatrixKernelDispatchDefaultIsNull)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:81
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixKernelDispatchDefaultIsNull): n/a

#### `TEST(TensorCoreMatmul, MatrixKernelParamsCanBePopulated)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:57
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixKernelParamsCanBePopulated): n/a

#### `TEST(TensorCoreMatmul, MatrixKernelParamsDefaultValues)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:44
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixKernelParamsDefaultValues): n/a

#### `TEST(TensorCoreMatmul, MatrixPrecisionINT8IsThree)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:362
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixPrecisionINT8IsThree): n/a

#### `TEST(TensorCoreMatmul, MatrixPrecisionParamsCanSetINT8)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:366
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixPrecisionParamsCanSetINT8): n/a

#### `TEST(TensorCoreMatmul, MatrixPrecisionUnderlyingTypeIsUint32)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:33
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixPrecisionUnderlyingTypeIsUint32): n/a

#### `TEST(TensorCoreMatmul, MatrixPrecisionValues)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:27
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (MatrixPrecisionValues): n/a

#### `TEST(TensorCoreMatmul, PrecisionModeHasPrecision)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:352
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (PrecisionModeHasPrecision): n/a

#### `TEST(TensorCoreMatmul, PrecisionModeOrOperator)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:345
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (PrecisionModeOrOperator): n/a

#### `TEST(TensorCoreMatmul, QuantizeBasic)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:376
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeBasic): n/a

#### `TEST(TensorCoreMatmul, QuantizeClampMax)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:398
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeClampMax): n/a

#### `TEST(TensorCoreMatmul, QuantizeClampMin)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:407
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeClampMin): n/a

#### `TEST(TensorCoreMatmul, QuantizeDequantizeRoundTrip)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:500
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeDequantizeRoundTrip): n/a

#### `TEST(TensorCoreMatmul, QuantizeNonPositiveScaleNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:438
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeNonPositiveScaleNoOp): n/a

#### `TEST(TensorCoreMatmul, QuantizeNullDstNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:425
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeNullDstNoOp): n/a

#### `TEST(TensorCoreMatmul, QuantizeNullSrcNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:416
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeNullSrcNoOp): n/a

#### `TEST(TensorCoreMatmul, QuantizeRounding)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:447
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeRounding): n/a

#### `TEST(TensorCoreMatmul, QuantizeWithScale)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:387
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeWithScale): n/a

#### `TEST(TensorCoreMatmul, QuantizeZeroNNoOp)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:431
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreMatmul): n/a
  - `<unnamed>` (QuantizeZeroNNoOp): n/a

#### `TEST_F(TensorCoreRegistryTest, GetBestMatrixBackend)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:304
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreRegistryTest): n/a
  - `<unnamed>` (GetBestMatrixBackend): n/a

#### `TEST_F(TensorCoreRegistryTest, SatisfiesMatrixOpsRequirement)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:321
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreRegistryTest): n/a
  - `<unnamed>` (SatisfiesMatrixOpsRequirement): n/a

#### `TEST_F(TensorCoreRegistryTest, SelectMatrixBackendForFP32)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:310
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCoreRegistryTest): n/a
  - `<unnamed>` (SelectMatrixBackendForFP32): n/a

#### `void expectNear(const float *got, const std::vector< float > &expected, float tol=1e-5f)`
- Source: `tests/tensor/test_tensor_core_matmul.cpp`:101
- Brief: n/a
- Parameters:
  - `got` (const float *): n/a
  - `expected` (const std::vector< float > &): n/a
  - `tol` (float): n/a

### test_tensor_dream_candidate_store.cpp

#### `TEST(DreamCandidateStore, ConcurrentWritersCannotOverwriteSharedBackendCandidate)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:269
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (ConcurrentWritersCannotOverwriteSharedBackendCandidate): n/a

#### `TEST(DreamCandidateStore, ImportRejectsMissingTagsMalformedEnvelopeAndChecksumMismatch)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:146
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (ImportRejectsMissingTagsMalformedEnvelopeAndChecksumMismatch): n/a

#### `TEST(DreamCandidateStore, ImportedEnvelopePersistsAcrossSharedBackendInstances)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:250
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (ImportedEnvelopePersistsAcrossSharedBackendInstances): n/a

#### `TEST(DreamCandidateStore, InstancesRemainIsolatedAndDuplicateIdsAreRejected)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:173
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (InstancesRemainIsolatedAndDuplicateIdsAreRejected): n/a

#### `TEST(DreamCandidateStore, PersistsProvenanceAcrossStoreInstancesInIsolatedNamespace)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:184
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (PersistsProvenanceAcrossStoreInstancesInIsolatedNamespace): n/a

#### `TEST(DreamCandidateStore, RejectsCorruptedPersistedEnvelopeOnRead)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:212
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (RejectsCorruptedPersistedEnvelopeOnRead): n/a

#### `TEST(DreamCandidateStore, RejectsMissingOrMalformedProvenance)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:126
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (RejectsMissingOrMalformedProvenance): n/a

#### `TEST(DreamCandidateStore, RejectsNullInjectedBackend)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:228
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (RejectsNullInjectedBackend): n/a

#### `TEST(DreamCandidateStore, RocksDBPersistenceIsSeparateFromTruthDatabase)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:304
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (RocksDBPersistenceIsSeparateFromTruthDatabase): n/a

#### `TEST(DreamCandidateStore, StoresReadsAndRoundTripsProvenance)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (StoresReadsAndRoundTripsProvenance): n/a

#### `TEST(DreamCandidateStore, UnsupportedBackendFailsClosed)`
- Source: `tests/tensor/test_tensor_dream_candidate_store.cpp`:232
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamCandidateStore): n/a
  - `<unnamed>` (UnsupportedBackendFailsClosed): n/a

### test_tensor_dream_orchestrator_lifecycle.cpp

#### `TEST(DreamOrchestratorLifecycle, DOR01_StartDreamRunRequiresDreamResearchMode)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:96
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR01_StartDreamRunRequiresDreamResearchMode): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR02_StartDreamRunPersistsDescriptorByRunId)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:115
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR02_StartDreamRunPersistsDescriptorByRunId): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR03_AllowedTransitionMatrixRestrictsR0ToR3)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:136
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR03_AllowedTransitionMatrixRestrictsR0ToR3): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR04_FailedStartIsLoggedWithReasonClass)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:159
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR04_FailedStartIsLoggedWithReasonClass): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR05_AbortAndFailureAreAudited)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:179
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR05_AbortAndFailureAreAudited): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR06_PassReportIsPersistedAndSchemaConformant)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:197
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR06_PassReportIsPersistedAndSchemaConformant): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR07_MissingEvidenceHoldsAndBlocksPromotion)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:231
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR07_MissingEvidenceHoldsAndBlocksPromotion): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR08_EthicsAndSecurityVetoesAreExplicit)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:256
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR08_EthicsAndSecurityVetoesAreExplicit): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR09_NonregressionFailureBlocksCandidateTransition)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:284
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR09_NonregressionFailureBlocksCandidateTransition): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR10_UnknownRunCannotPersistGateReport)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:309
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR10_UnknownRunCannotPersistGateReport): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR11_DetectedSecurityLeakageFailsIsolation)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:315
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR11_DetectedSecurityLeakageFailsIsolation): n/a

#### `TEST(DreamOrchestratorLifecycle, DOR12_AbortAndFailureInvalidateStoredGateReports)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:334
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamOrchestratorLifecycle): n/a
  - `<unnamed>` (DOR12_AbortAndFailureInvalidateStoredGateReports): n/a

#### `TEST_F(DreamManifestFinalization, AbortAndFailureRemoveTrustedManifestAndRequireFreshEvidence)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:786
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (AbortAndFailureRemoveTrustedManifestAndRequireFreshEvidence): n/a

#### `TEST_F(DreamManifestFinalization, DateTimeAcceptsLeapDaysOffsetsAndFractionalSeconds)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:750
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (DateTimeAcceptsLeapDaysOffsetsAndFractionalSeconds): n/a

#### `TEST_F(DreamManifestFinalization, DateTimeRejectsInvalidCalendarTimeAndZone)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:731
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (DateTimeRejectsInvalidCalendarTimeAndZone): n/a

#### `TEST_F(DreamManifestFinalization, EnforcesAdditionalPropertiesConstraintsEnumsAndConstants)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:501
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (EnforcesAdditionalPropertiesConstraintsEnumsAndConstants): n/a

#### `TEST_F(DreamManifestFinalization, EveryDecisionRequiresExplicitClassRationaleAndApprover)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:537
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (EveryDecisionRequiresExplicitClassRationaleAndApprover): n/a

#### `TEST_F(DreamManifestFinalization, EveryRequiredFieldAndPropertyTypeIsEnforced)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:441
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (EveryRequiredFieldAndPropertyTypeIsEnforced): n/a

#### `TEST_F(DreamManifestFinalization, ExactlyRepresentableIntegralFloatSeedsRemainValid)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:840
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (ExactlyRepresentableIntegralFloatSeedsRemainValid): n/a

#### `TEST_F(DreamManifestFinalization, FailedAndHeldGatesCannotBeOverstatedOrPromoted)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:602
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (FailedAndHeldGatesCannotBeOverstatedOrPromoted): n/a

#### `TEST_F(DreamManifestFinalization, FinalizedPacketsAreImmutableAndIdenticalRetriesAreIdempotent)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:763
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (FinalizedPacketsAreImmutableAndIdenticalRetriesAreIdempotent): n/a

#### `TEST_F(DreamManifestFinalization, IdentitySeedsSafetyMetricsAndOptionalReferenceAreBound)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:655
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (IdentitySeedsSafetyMetricsAndOptionalReferenceAreBound): n/a

#### `TEST_F(DreamManifestFinalization, LargeSeedsBindExactlyWithoutFloatingPointRounding)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:822
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (LargeSeedsBindExactlyWithoutFloatingPointRounding): n/a

#### `TEST_F(DreamManifestFinalization, MatchingFailedEvidenceCanFinalizeNoGo)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:638
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (MatchingFailedEvidenceCanFinalizeNoGo): n/a

#### `TEST_F(DreamManifestFinalization, MatchingHeldEvidenceCanFinalizeResearchOnly)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:647
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (MatchingHeldEvidenceCanFinalizeResearchOnly): n/a

#### `TEST_F(DreamManifestFinalization, NegativeReplaySeedsAreRejectedAtRunCreation)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:816
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (NegativeReplaySeedsAreRejectedAtRunCreation): n/a

#### `TEST_F(DreamManifestFinalization, NoGoCanFinalizeWithoutValidation)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:592
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (NoGoCanFinalizeWithoutValidation): n/a

#### `TEST_F(DreamManifestFinalization, NoGoMayConservativelyDeclinePromotion)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:572
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (NoGoMayConservativelyDeclinePromotion): n/a

#### `TEST_F(DreamManifestFinalization, NoReportCannotBeReplacedByFabricatedPassingClaims)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:577
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (NoReportCannotBeReplacedByFabricatedPassingClaims): n/a

#### `TEST_F(DreamManifestFinalization, NonfiniteAndNonJsonValuesAreRejectedIncludingExtensions)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:696
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (NonfiniteAndNonJsonValuesAreRejectedIncludingExtensions): n/a

#### `TEST_F(DreamManifestFinalization, PromotionSucceedsWithOnlyCanonicalFieldsAndFreshPassingReport)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:559
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (PromotionSucceedsWithOnlyCanonicalFieldsAndFreshPassingReport): n/a

#### `TEST_F(DreamManifestFinalization, RejectsMalformedTypesNotCoercedToCanonicalTypes)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:475
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (RejectsMalformedTypesNotCoercedToCanonicalTypes): n/a

#### `TEST_F(DreamManifestFinalization, ResearchOnlyMayConservativelyDeclinePromotion)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:567
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (ResearchOnlyMayConservativelyDeclinePromotion): n/a

#### `TEST_F(DreamManifestFinalization, ResetBeforeAnyReportStillRequiresFreshValidation)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:804
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (ResetBeforeAnyReportStillRequiresFreshValidation): n/a

#### `TEST_F(DreamManifestFinalization, RetryCannotHideChangedLargeExtensionNumbersThroughRounding)`
- Source: `tests/tensor/test_tensor_dream_orchestrator_lifecycle.cpp`:845
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamManifestFinalization): n/a
  - `<unnamed>` (RetryCannotHideChangedLargeExtensionNumbersThroughRounding): n/a

### test_tensor_dream_promotion_controller.cpp

#### `TEST(DreamPromotionController, ActivationFailureRestoresCheckpoint)`
- Source: `tests/tensor/test_tensor_dream_promotion_controller.cpp`:115
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamPromotionController): n/a
  - `<unnamed>` (ActivationFailureRestoresCheckpoint): n/a

#### `TEST(DreamPromotionController, CheckpointsBeforeTransferAndActivation)`
- Source: `tests/tensor/test_tensor_dream_promotion_controller.cpp`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamPromotionController): n/a
  - `<unnamed>` (CheckpointsBeforeTransferAndActivation): n/a

#### `TEST(DreamPromotionController, DeniesIncompleteTransferPrerequisites)`
- Source: `tests/tensor/test_tensor_dream_promotion_controller.cpp`:92
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamPromotionController): n/a
  - `<unnamed>` (DeniesIncompleteTransferPrerequisites): n/a

#### `TEST(DreamPromotionController, RollbackEmitsQuarantineEvidenceAndIsIdempotent)`
- Source: `tests/tensor/test_tensor_dream_promotion_controller.cpp`:127
- Brief: n/a
- Parameters:
  - `<unnamed>` (DreamPromotionController): n/a
  - `<unnamed>` (RollbackEmitsQuarantineEvidenceAndIsIdempotent): n/a

### test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp

#### `TEST_F(TensorFingerprintGraphCritical1Test, ExceptionInSimilarityComputationEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:105
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (ExceptionInSimilarityComputationEmitsDiagnostic): n/a
- Details: TestP2-A2-01-2: Exception in exact similarity computation emits diagnostic When exact_similarity_fn throws an exception during similarity computation, the function should emit TENSOR-9511 diagnostic and continue to next candidate.

#### `TEST_F(TensorFingerprintGraphCritical1Test, InvalidCrossInnerProductEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:158
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (InvalidCrossInnerProductEmitsDiagnostic): n/a
- Details: TestP2-A2-01-6: Invalid cross inner product emits diagnostic When cross inner product computation fails (NaN/Inf), the function should emit TENSOR-9514 diagnostic.

#### `TEST_F(TensorFingerprintGraphCritical1Test, InvalidDenominatorEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:170
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (InvalidDenominatorEmitsDiagnostic): n/a
- Details: TestP2-A2-01-7: Invalid denominator emits diagnostic When denominator in similarity calculation is invalid or ≤0, the function should emit TENSOR-9514 diagnostic.

#### `TEST_F(TensorFingerprintGraphCritical1Test, InvalidExactSimilarityScoreEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:121
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (InvalidExactSimilarityScoreEmitsDiagnostic): n/a
- Details: TestP2-A2-01-3: Invalid exact similarity score emits diagnostic When computed similarity score is NaN or Inf, the function should emit TENSOR-9512 diagnostic before skipping to next candidate.

#### `TEST_F(TensorFingerprintGraphCritical1Test, InvalidOtherSelfInnerProductEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:146
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (InvalidOtherSelfInnerProductEmitsDiagnostic): n/a
- Details: TestP2-A2-01-5: Invalid other self inner product emits diagnostic When another tensor's self inner product is invalid (NaN, Inf, or ≤0), the function should emit TENSOR-9510 diagnostic for the candidate.

#### `TEST_F(TensorFingerprintGraphCritical1Test, InvalidQuerySelfInnerProductEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (InvalidQuerySelfInnerProductEmitsDiagnostic): n/a
- Details: TestP2-A2-01-1: Invalid query self inner product emits diagnostic When query's self inner product is invalid (NaN, Inf, or ≤0), the function should emit TENSOR-9510 diagnostic before returning empty result.

#### `TEST_F(TensorFingerprintGraphCritical1Test, NoSilentFailuresInFindSimilar)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (NoSilentFailuresInFindSimilar): n/a
- Details: TestP2-A2-01-Regression: No silent failures in findSimilar Regression test: Verify that findSimilar no longer silently fails without emitting diagnostics in any error path.

#### `TEST_F(TensorFingerprintGraphCritical1Test, ReferencedTrainNotFoundEmitsDiagnostic)`
- Source: `tests/tensor/test_tensor_fingerprint_graph_critical1_diagnostics_focused.cpp`:133
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorFingerprintGraphCritical1Test): n/a
  - `<unnamed>` (ReferencedTrainNotFoundEmitsDiagnostic): n/a
- Details: TestP2-A2-01-4: Referenced tensor train not found emits diagnostic When a candidate's tensor train entry is not found in the internal map, the function should emit TENSOR-9513 diagnostic before continuing.

### test_tensor_highcardinality_stress.cpp

#### `TEST(TensorHighCardinalityStress, ConcurrentGraphReadWrite)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:105
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHighCardinalityStress): n/a
  - `<unnamed>` (ConcurrentGraphReadWrite): n/a

#### `TEST(TensorHighCardinalityStress, DedupReplayStress)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:156
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHighCardinalityStress): n/a
  - `<unnamed>` (DedupReplayStress): n/a

#### `TEST(TensorHighCardinalityStress, HighCardinalityTensorInsert)`
- Source: `tests/tensor/test_tensor_highcardinality_stress.cpp`:72
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHighCardinalityStress): n/a
  - `<unnamed>` (HighCardinalityTensorInsert): n/a

### test_tensor_hiss_structural_search.cpp

#### `TEST(HissReshaper, DenseRoundtripViaMapping)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:434
- Brief: n/a
- Parameters:
  - `<unnamed>` (HissReshaper): n/a
  - `<unnamed>` (DenseRoundtripViaMapping): n/a

#### `TEST(HissReshaper, ExposeQuanticsPopulatesMapping)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:407
- Brief: n/a
- Parameters:
  - `<unnamed>` (HissReshaper): n/a
  - `<unnamed>` (ExposeQuanticsPopulatesMapping): n/a

#### `TEST(HissReshaper, QuanticsFnBridgeCallbackInvoked)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:678
- Brief: n/a
- Parameters:
  - `<unnamed>` (HissReshaper): n/a
  - `<unnamed>` (QuanticsFnBridgeCallbackInvoked): n/a

#### `TEST(HissReshaper, QuanticsFnBridgeClearRestoresFallback)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:658
- Brief: n/a
- Parameters:
  - `<unnamed>` (HissReshaper): n/a
  - `<unnamed>` (QuanticsFnBridgeClearRestoresFallback): n/a

#### `TEST(HissReshaper, QuanticsFnBridgeSetAndGet)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:640
- Brief: n/a
- Parameters:
  - `<unnamed>` (HissReshaper): n/a
  - `<unnamed>` (QuanticsFnBridgeSetAndGet): n/a

#### `TEST(QTTMappingDescriptor, EdgeCaseDimensionOne)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:376
- Brief: n/a
- Parameters:
  - `<unnamed>` (QTTMappingDescriptor): n/a
  - `<unnamed>` (EdgeCaseDimensionOne): n/a

#### `TEST(QTTMappingDescriptor, NonPowerOfTwoMapping)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:324
- Brief: n/a
- Parameters:
  - `<unnamed>` (QTTMappingDescriptor): n/a
  - `<unnamed>` (NonPowerOfTwoMapping): n/a

#### `TEST(QTTMappingDescriptor, PaddingRegionReturnsNullopt)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:347
- Brief: n/a
- Parameters:
  - `<unnamed>` (QTTMappingDescriptor): n/a
  - `<unnamed>` (PaddingRegionReturnsNullopt): n/a

#### `TEST(QTTMappingDescriptor, PowerOfTwoRoundtrip)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:293
- Brief: n/a
- Parameters:
  - `<unnamed>` (QTTMappingDescriptor): n/a
  - `<unnamed>` (PowerOfTwoRoundtrip): n/a

#### `TEST(TNSRTask, AbsentKeySkipped)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:511
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (AbsentKeySkipped): n/a

#### `TEST(TNSRTask, CancelFlagStopsRun)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:545
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (CancelFlagStopsRun): n/a

#### `TEST(TNSRTask, DurationNonNegative)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:570
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (DurationNonNegative): n/a

#### `TEST(TNSRTask, EmptyKeyRange)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:473
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (EmptyKeyRange): n/a

#### `TEST(TNSRTask, MinBytesSavedGuard)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:527
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (MinBytesSavedGuard): n/a

#### `TEST(TNSRTask, NullEngineThrows)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:464
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (NullEngineThrows): n/a

#### `TEST(TNSRTask, RerouteSerializeFnBridgeSetAndGet)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:711
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (RerouteSerializeFnBridgeSetAndGet): n/a

#### `TEST(TNSRTask, RerouteSerializeFnCallbackInvoked)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:753
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (RerouteSerializeFnCallbackInvoked): n/a

#### `TEST(TNSRTask, RerouteSerializeFnClearNoError)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:727
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (RerouteSerializeFnClearNoError): n/a

#### `TEST(TNSRTask, SingleKeyRunSucceeds)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:489
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (SingleKeyRunSucceeds): n/a

#### `TEST(TNSRTask, TrivialTrainSkipsTopologySearch)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:608
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (TrivialTrainSkipsTopologySearch): n/a

#### `TEST(TNSRTask, TwoKeysRankDeltaNonNegative)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:583
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask): n/a
  - `<unnamed>` (TwoKeysRankDeltaNonNegative): n/a

#### `TEST(TensorHissSearch, GraphAddNodeEdgeAndNeighbors)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:107
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (GraphAddNodeEdgeAndNeighbors): n/a

#### `TEST(TensorHissSearch, GraphRerouteEdge)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (GraphRerouteEdge): n/a

#### `TEST(TensorHissSearch, HissReshaperExposeQuanticsReshapesModes)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:163
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperExposeQuanticsReshapesModes): n/a

#### `TEST(TensorHissSearch, HissReshaperInfersBitDepthsFromTrainModes)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperInfersBitDepthsFromTrainModes): n/a

#### `TEST(TensorHissSearch, HissReshaperPreservesDenseTensorValues)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:209
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperPreservesDenseTensorValues): n/a

#### `TEST(TensorHissSearch, HissReshaperRejectsMismatchedGridProduct)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:198
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperRejectsMismatchedGridProduct): n/a

#### `TEST(TensorHissSearch, HissReshaperRejectsMismatchedGridSizeCount)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:187
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperRejectsMismatchedGridSizeCount): n/a

#### `TEST(TensorHissSearch, HissReshaperUsesResidualFactorForNonPowerModes)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:222
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissReshaperUsesResidualFactorForNonPowerModes): n/a

#### `TEST(TensorHissSearch, HissSearchBuildsDeterministicGraph)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:129
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (HissSearchBuildsDeterministicGraph): n/a

#### `TEST(TensorHissSearch, TemplateCatalogRegisterLookup)`
- Source: `tests/tensor/test_tensor_hiss_structural_search.cpp`:151
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorHissSearch): n/a
  - `<unnamed>` (TemplateCatalogRegisterLookup): n/a

### test_tensor_ht.cpp

#### `TEST(HierarchicalTucker, HT01_Decompose2D)`
- Source: `tests/tensor/test_tensor_ht.cpp`:145
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT01_Decompose2D): n/a

#### `TEST(HierarchicalTucker, HT02_Decompose4D)`
- Source: `tests/tensor/test_tensor_ht.cpp`:161
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT02_Decompose4D): n/a

#### `TEST(HierarchicalTucker, HT03_InnerProductSelf)`
- Source: `tests/tensor/test_tensor_ht.cpp`:178
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT03_InnerProductSelf): n/a

#### `TEST(HierarchicalTucker, HT04_CosineSelf)`
- Source: `tests/tensor/test_tensor_ht.cpp`:191
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT04_CosineSelf): n/a

#### `TEST(HierarchicalTucker, HT05_CosineOrthogonal)`
- Source: `tests/tensor/test_tensor_ht.cpp`:202
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT05_CosineOrthogonal): n/a

#### `TEST(HierarchicalTucker, HT06_IndexSearchReturnsAdded)`
- Source: `tests/tensor/test_tensor_ht.cpp`:222
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT06_IndexSearchReturnsAdded): n/a

#### `TEST(HierarchicalTucker, HT07_SearchK1)`
- Source: `tests/tensor/test_tensor_ht.cpp`:239
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT07_SearchK1): n/a

#### `TEST(HierarchicalTucker, HT08_Remove)`
- Source: `tests/tensor/test_tensor_ht.cpp`:256
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT08_Remove): n/a

#### `TEST(HierarchicalTucker, HT09_SerializeRoundTrip)`
- Source: `tests/tensor/test_tensor_ht.cpp`:275
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT09_SerializeRoundTrip): n/a

#### `TEST(HierarchicalTucker, HT10_Compression)`
- Source: `tests/tensor/test_tensor_ht.cpp`:300
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT10_Compression): n/a

#### `TEST(HierarchicalTucker, HT11_CompressionRatio)`
- Source: `tests/tensor/test_tensor_ht.cpp`:313
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT11_CompressionRatio): n/a

#### `TEST(HierarchicalTucker, HT12_NormConsistency)`
- Source: `tests/tensor/test_tensor_ht.cpp`:323
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT12_NormConsistency): n/a

#### `TEST(HierarchicalTucker, HT13_DistinctInnerProducts)`
- Source: `tests/tensor/test_tensor_ht.cpp`:335
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT13_DistinctInnerProducts): n/a

#### `TEST(HierarchicalTucker, HT14_Clone)`
- Source: `tests/tensor/test_tensor_ht.cpp`:352
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT14_Clone): n/a

#### `TEST(HierarchicalTucker, HT15_Rank1Compress)`
- Source: `tests/tensor/test_tensor_ht.cpp`:370
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT15_Rank1Compress): n/a

#### `TEST(HierarchicalTucker, HT16_IndexSerializeDeserialize)`
- Source: `tests/tensor/test_tensor_ht.cpp`:384
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT16_IndexSerializeDeserialize): n/a

#### `TEST(HierarchicalTucker, HT17_IndexGet)`
- Source: `tests/tensor/test_tensor_ht.cpp`:404
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT17_IndexGet): n/a

#### `TEST(HierarchicalTucker, HT18_IndexReplace)`
- Source: `tests/tensor/test_tensor_ht.cpp`:420
- Brief: n/a
- Parameters:
  - `<unnamed>` (HierarchicalTucker): n/a
  - `<unnamed>` (HT18_IndexReplace): n/a

### test_tensor_index_manager.cpp

#### `TEST(FlatTensorIndexPersistence, TFI01_SaveEmptyIndexSucceeds)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:237
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI01_SaveEmptyIndexSucceeds): n/a

#### `TEST(FlatTensorIndexPersistence, TFI02_LoadEmptyIndexRestoresSizeZero)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:251
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI02_LoadEmptyIndexRestoresSizeZero): n/a

#### `TEST(FlatTensorIndexPersistence, TFI03_SaveNonEmptyIndexSucceeds)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:266
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI03_SaveNonEmptyIndexSucceeds): n/a

#### `TEST(FlatTensorIndexPersistence, TFI04_LoadAfterSaveRestoresAllVectors)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:281
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI04_LoadAfterSaveRestoresAllVectors): n/a

#### `TEST(FlatTensorIndexPersistence, TFI05_LoadedIndexIsSearchable)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:305
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI05_LoadedIndexIsSearchable): n/a

#### `TEST(FlatTensorIndexPersistence, TFI06_LoadNonExistentPathReturnsFalse)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:330
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI06_LoadNonExistentPathReturnsFalse): n/a

#### `TEST(FlatTensorIndexPersistence, TFI07_TruncatedFileRejectedAndContentsKept)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:383
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI07_TruncatedFileRejectedAndContentsKept): n/a

#### `TEST(FlatTensorIndexPersistence, TFI08_HugeEntryCountRejectedWithoutThrowing)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:399
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI08_HugeEntryCountRejectedWithoutThrowing): n/a

#### `TEST(FlatTensorIndexPersistence, TFI09_CoreSizeMismatchRejected)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:414
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI09_CoreSizeMismatchRejected): n/a

#### `TEST(FlatTensorIndexPersistence, TFI10_BrokenRankChainRejected)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:428
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI10_BrokenRankChainRejected): n/a

#### `TEST(FlatTensorIndexPersistence, TFI11_ModeSizeMismatchRejectedAndContentsKept)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:443
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI11_ModeSizeMismatchRejectedAndContentsKept): n/a

#### `TEST(FlatTensorIndexPersistence, TFI13_ModeCoreCountMismatchRejected)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:489
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI13_ModeCoreCountMismatchRejected): n/a

#### `TEST(FlatTensorIndexPersistence, TFI14_MixedEntryModeSizesRejectedAndContentsKept)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:514
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexPersistence): n/a
  - `<unnamed>` (TFI14_MixedEntryModeSizesRejectedAndContentsKept): n/a

#### `TEST(FlatTensorIndexSearch, TFI12_IncompatibleQueryModeSizesRejected)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:471
- Brief: n/a
- Parameters:
  - `<unnamed>` (FlatTensorIndexSearch): n/a
  - `<unnamed>` (TFI12_IncompatibleQueryModeSizesRejected): n/a

#### `TEST(TensorIndexManager, TIM06_CreateIndexReturnsNonNull)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:118
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM06_CreateIndexReturnsNonNull): n/a

#### `TEST(TensorIndexManager, TIM07_CreateIndexIdempotent)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:124
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM07_CreateIndexIdempotent): n/a

#### `TEST(TensorIndexManager, TIM08_GetIndexReturnsNullForMissing)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:131
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM08_GetIndexReturnsNullForMissing): n/a

#### `TEST(TensorIndexManager, TIM09_DropIndexRemovesFromRegistry)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:137
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM09_DropIndexRemovesFromRegistry): n/a

#### `TEST(TensorIndexManager, TIM09b_DropNonExistentReturnsFalse)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:147
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM09b_DropNonExistentReturnsFalse): n/a

#### `TEST(TensorIndexManager, TIM10_DropTenantIndexesRemovesAll)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:152
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM10_DropTenantIndexesRemovesAll): n/a

#### `TEST(TensorIndexManager, TIM11_RouteForLargeDimYieldsTensorTrain)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:170
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM11_RouteForLargeDimYieldsTensorTrain): n/a

#### `TEST(TensorIndexManager, TIM12_RouteForMediumDimYieldsHybrid)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM12_RouteForMediumDimYieldsHybrid): n/a

#### `TEST(TensorIndexManager, TIM13_RouteForSmallDimYieldsHNSW)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM13_RouteForSmallDimYieldsHNSW): n/a

#### `TEST(TensorIndexManager, TIM14_ListIndexesFiltersbyTenant)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:192
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM14_ListIndexesFiltersbyTenant): n/a

#### `TEST(TensorIndexManager, TIM27_CreateIndexRejectsInvalidEpsilon)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:551
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM27_CreateIndexRejectsInvalidEpsilon): n/a

#### `TEST(TensorIndexManager, TIM28_MaxRankIsAppliedToAddFlat)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:560
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManager): n/a
  - `<unnamed>` (TIM28_MaxRankIsAppliedToAddFlat): n/a

#### `TEST(TensorIndexManagerPersistence, AmbiguousLegacySnapshotBlocksRestoreAndTenantDrop)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:774
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (AmbiguousLegacySnapshotBlocksRestoreAndTenantDrop): n/a

#### `TEST(TensorIndexManagerPersistence, CorruptSnapshotDoesNotRegisterAnEmptyIndex)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:736
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (CorruptSnapshotDoesNotRegisterAnEmptyIndex): n/a

#### `TEST(TensorIndexManagerPersistence, IndexScopesWithLegacyPathAliasesRemainIsolated)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:680
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (IndexScopesWithLegacyPathAliasesRemainIsolated): n/a

#### `TEST(TensorIndexManagerPersistence, LengthPrefixedRegistryKeysDoNotAliasColonScopes)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:723
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (LengthPrefixedRegistryKeysDoNotAliasColonScopes): n/a

#### `TEST(TensorIndexManagerPersistence, TIM15_FlushAllWritesFile)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:585
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (TIM15_FlushAllWritesFile): n/a

#### `TEST(TensorIndexManagerPersistence, TIM16_CreateIndexLoadsExistingFile)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:608
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (TIM16_CreateIndexLoadsExistingFile): n/a

#### `TEST(TensorIndexManagerPersistence, TIM17_DropIndexDeletesFile)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:640
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (TIM17_DropIndexDeletesFile): n/a

#### `TEST(TensorIndexManagerPersistence, TIM18_FlushAllEmptyManagerReturnsZero)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:674
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (TIM18_FlushAllEmptyManagerReturnsZero): n/a

#### `TEST(TensorIndexManagerPersistence, TenantDropRemovesSnapshotsAcrossRestart)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:794
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerPersistence): n/a
  - `<unnamed>` (TenantDropRemovesSnapshotsAcrossRestart): n/a

#### `TEST(TensorMmapBridge, MMB_INJ_01_no_fn_data_matches_original)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:1036
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (MMB_INJ_01_no_fn_data_matches_original): n/a

#### `TEST(TensorMmapBridge, MMB_INJ_02_injected_sst_fn_is_called)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:1059
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (MMB_INJ_02_injected_sst_fn_is_called): n/a

#### `TEST(TensorMmapBridge, MMB_INJ_03_clear_fn_reverts_to_anonymous_mmap)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:1083
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (MMB_INJ_03_clear_fn_reverts_to_anonymous_mmap): n/a

#### `TEST(TensorMmapBridge, TIM19_MapCoresReturnsNonNullForExistingVector)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:894
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM19_MapCoresReturnsNonNullForExistingVector): n/a

#### `TEST(TensorMmapBridge, TIM20_MapCoresReturnsNullForMissingId)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:904
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM20_MapCoresReturnsNullForMissingId): n/a

#### `TEST(TensorMmapBridge, TIM21_MapCoresReturnsNullForMissingIndex)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:912
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM21_MapCoresReturnsNullForMissingIndex): n/a

#### `TEST(TensorMmapBridge, TIM22_CoreDataMatchesOriginalTTCoreValues)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:919
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM22_CoreDataMatchesOriginalTTCoreValues): n/a

#### `TEST(TensorMmapBridge, TIM23_TotalBytesMatchesSumOfCoreSizes)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:951
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM23_TotalBytesMatchesSumOfCoreSizes): n/a

#### `TEST(TensorMmapBridge, TIM24_ReleaseInvalidatesRegions)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:969
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM24_ReleaseInvalidatesRegions): n/a

#### `TEST(TensorMmapBridge, TIM25_GgmlCorePtrsReturnsNonEmptySlicesForExistingVector)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:988
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM25_GgmlCorePtrsReturnsNonEmptySlicesForExistingVector): n/a

#### `TEST(TensorMmapBridge, TIM26_GgmlCorePtrsDataMatchesStoredTrainCores)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:1002
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMmapBridge): n/a
  - `<unnamed>` (TIM26_GgmlCorePtrsDataMatchesStoredTrainCores): n/a

#### `TEST(TensorRouterDecide, TIM03_LargeDimHighKappaYieldsTensorTrain)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:68
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (TIM03_LargeDimHighKappaYieldsTensorTrain): n/a

#### `TEST(TensorRouterDecide, TIM04_MediumDimMediumKappaYieldsHybrid)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:77
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (TIM04_MediumDimMediumKappaYieldsHybrid): n/a

#### `TEST(TensorRouterDecide, TIM05_LowKappaYieldsHNSW)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (TIM05_LowKappaYieldsHNSW): n/a

#### `TEST(TensorRouterDecide, TIM05b_HighKappaButSmallDimYieldsHybridNotTensorTrain)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:95
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (TIM05b_HighKappaButSmallDimYieldsHybridNotTensorTrain): n/a

#### `TEST(TensorRouterDecide, TIM05c_ZeroKappaAlwaysHNSW)`
- Source: `tests/tensor/test_tensor_index_manager.cpp`:105
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (TIM05c_ZeroKappaAlwaysHNSW): n/a

### test_tensor_index_manager_concurrent_focused.cpp

#### `TEST_F(TensorIndexManagerConcurrentTest, FlushAndDropKeepIndexLifetimeSynchronized)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:373
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (FlushAndDropKeepIndexLifetimeSynchronized): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, MapCoresAndDropKeepIndexLifetimeSynchronized)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:409
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (MapCoresAndDropKeepIndexLifetimeSynchronized): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI01_MultithreadedCreateSameKey)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:44
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI01_MultithreadedCreateSameKey): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI02_MultithreadedCreateDifferentKeys)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:69
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI02_MultithreadedCreateDifferentKeys): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI03_ConcurrentGetDuringCreate)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI03_ConcurrentGetDuringCreate): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI04_RacingDropIndex)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:126
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI04_RacingDropIndex): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI05_MixedOperationsSameKey)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:152
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI05_MixedOperationsSameKey): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI06_ExtendedMixedOperations)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI06_ExtendedMixedOperations): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI07_ConcurrentFlushAll)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:213
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI07_ConcurrentFlushAll): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI08_DropTenantWhileAdding)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:238
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI08_DropTenantWhileAdding): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI09_ConcurrentAggregatStats)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:271
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI09_ConcurrentAggregatStats): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI10_ConcurrentMapCores)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:294
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI10_ConcurrentMapCores): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI11_LegacyCacheBoundedGrowth)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:317
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI11_LegacyCacheBoundedGrowth): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI12_ListIndexesThreadSafety)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:340
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI12_ListIndexesThreadSafety): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI13_MaxConcurrentCreates)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:460
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI13_MaxConcurrentCreates): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI14_HighFrequencyListIndexes)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:478
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI14_HighFrequencyListIndexes): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI15_AlternatingCreateDropCycles)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:500
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI15_AlternatingCreateDropCycles): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI16_IndexLifetimeUnderConcurrentAccess)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:522
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI16_IndexLifetimeUnderConcurrentAccess): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI17_MutexFairnessReaderWriter)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:547
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI17_MutexFairnessReaderWriter): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI18_ConcurrentDropTenantAndCreate)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:591
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI18_ConcurrentDropTenantAndCreate): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI19_ConcurrentMapCoresSameVector)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:618
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI19_ConcurrentMapCoresSameVector): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI20_CacheEvictionUnderLoad)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:639
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI20_CacheEvictionUnderLoad): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI21_LegacyAPIUnderConcurrentLoad)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:667
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI21_LegacyAPIUnderConcurrentLoad): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI22_CacheHitRatioUnderZipfian)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:688
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI22_CacheHitRatioUnderZipfian): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI23_ConcurrentCacheMutationAndDropIndex)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:720
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI23_ConcurrentCacheMutationAndDropIndex): n/a

#### `TEST_F(TensorIndexManagerConcurrentTest, TNCI24_MemoryPressureSimulation)`
- Source: `tests/tensor/test_tensor_index_manager_concurrent_focused.cpp`:753
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIndexManagerConcurrentTest): n/a
  - `<unnamed>` (TNCI24_MemoryPressureSimulation): n/a

### test_tensor_ingestion_bridge.cpp

#### `TEST(ChunkTtDecomposeStep, TIB13_NullBackendSkipsWhenSkipEnabled)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:223
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB13_NullBackendSkipsWhenSkipEnabled): n/a

#### `TEST(ChunkTtDecomposeStep, TIB14_NullBackendErrorsWhenSkipDisabled)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:243
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB14_NullBackendErrorsWhenSkipDisabled): n/a

#### `TEST(ChunkTtDecomposeStep, TIB15_StepIsNoOpWhenEmbeddingsEmpty)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:258
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB15_StepIsNoOpWhenEmbeddingsEmpty): n/a

#### `TEST(ChunkTtDecomposeStep, TIB16_StepProducesTensorCoresForCompressibleEmbeddings)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:272
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB16_StepProducesTensorCoresForCompressibleEmbeddings): n/a

#### `TEST(ChunkTtDecomposeStep, TIB17_StepPropagatesProvenanceMetadata)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:288
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB17_StepPropagatesProvenanceMetadata): n/a

#### `TEST(ChunkTtDecomposeStep, TIB18_StepSkipsIncompressibleChunks)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:307
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB18_StepSkipsIncompressibleChunks): n/a

#### `TEST(ChunkTtDecomposeStep, TIB21_ToolboxFactoryUsesLiveTensorBridges)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkTtDecomposeStep): n/a
  - `<unnamed>` (TIB21_ToolboxFactoryUsesLiveTensorBridges): n/a

#### `TEST(ExtractionContextExtensions, TIB19_HasTensorCoresReturnsFalseOnEmpty)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:360
- Brief: n/a
- Parameters:
  - `<unnamed>` (ExtractionContextExtensions): n/a
  - `<unnamed>` (TIB19_HasTensorCoresReturnsFalseOnEmpty): n/a

#### `TEST(ExtractionContextExtensions, TIB20_HasTensorCoresReturnsTrueAfterWrite)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:365
- Brief: n/a
- Parameters:
  - `<unnamed>` (ExtractionContextExtensions): n/a
  - `<unnamed>` (TIB20_HasTensorCoresReturnsTrueAfterWrite): n/a

#### `TEST(TensorIngestionBridge, TIB01_NullBackendIsAvailableFalse)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:127
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB01_NullBackendIsAvailableFalse): n/a

#### `TEST(TensorIngestionBridge, TIB02_NullBackendDecomposeReturnsEmptyTrain)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:132
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB02_NullBackendDecomposeReturnsEmptyTrain): n/a

#### `TEST(TensorIngestionBridge, TIB03_NullBackendShouldDecomposeReturnsFalse)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:138
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB03_NullBackendShouldDecomposeReturnsFalse): n/a

#### `TEST(TensorIngestionBridge, TIB04_InterfaceUsableViaSharedPtr)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:143
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB04_InterfaceUsableViaSharedPtr): n/a

#### `TEST(TensorIngestionBridge, TIB05_NullBackendDescriptionNonEmpty)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:155
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB05_NullBackendDescriptionNonEmpty): n/a

#### `TEST(TensorIngestionBridge, TIB06_NullBackendPropagatesChunkId)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:160
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB06_NullBackendPropagatesChunkId): n/a

#### `TEST(TensorIngestionBridge, TIB07_NullBackendPropagatesSourceFileId)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:166
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB07_NullBackendPropagatesSourceFileId): n/a

#### `TEST(TensorIngestionBridge, TIB08_IsAvailableTrue)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB08_IsAvailableTrue): n/a

#### `TEST(TensorIngestionBridge, TIB09_DecomposeConstantVectorReturnsPopulatedRecord)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:181
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB09_DecomposeConstantVectorReturnsPopulatedRecord): n/a

#### `TEST(TensorIngestionBridge, TIB10_ShouldDecomposeReturnsFalseForZeroVector)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:194
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB10_ShouldDecomposeReturnsFalseForZeroVector): n/a

#### `TEST(TensorIngestionBridge, TIB11_DecomposeRecordCarriesCorrectIds)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:204
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB11_DecomposeRecordCarriesCorrectIds): n/a

#### `TEST(TensorIngestionBridge, TIB12_DescriptionContainsEpsilonAndKappa)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:212
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB12_DescriptionContainsEpsilonAndKappa): n/a

#### `TEST(TensorIngestionBridge, TIB21_ShouldDecomposeHandlesLargeDimWithRademacher)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:377
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB21_ShouldDecomposeHandlesLargeDimWithRademacher): n/a

#### `TEST(TensorIngestionBridge, TIB22_RademacherProjectionIsDeterministic)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:393
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge): n/a
  - `<unnamed>` (TIB22_RademacherProjectionIsDeterministic): n/a

#### `StepConfig makeConfig(const nlohmann::json &cfg_obj={})`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:117
- Brief: Helper StepConfig factory.
- Parameters:
  - `cfg_obj` (const nlohmann::json &): n/a

#### `std::vector< float > makeConstantEmbedding(std::size_t dim, float val=1.0f)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:68
- Brief: Build a flat embedding of constant value val with dim floats.
- Parameters:
  - `dim` (std::size_t): n/a
  - `val` (float): n/a

#### `ExtractionContext makeContextWithEmbedding(const std::string &file_id, const std::vector< float > &emb, const std::string &section_ref="", const std::string &page="")`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:90
- Brief: Create a minimal ExtractionContext with one VectorRecord.
- Parameters:
  - `file_id` (const std::string &): n/a
  - `emb` (const std::vector< float > &): n/a
  - `section_ref` (const std::string &): n/a
  - `page` (const std::string &): n/a

#### `std::vector< float > makeRankOneEmbedding(std::size_t rows, std::size_t cols)`
- Source: `tests/tensor/test_tensor_ingestion_bridge.cpp`:74
- Brief: n/a
- Parameters:
  - `rows` (std::size_t): n/a
  - `cols` (std::size_t): n/a
- Details: Build an embedding with low-rank structure (compressible): outer product of two short vectors → expected κ is high.

### test_tensor_ingestion_bridge_concurrent_focused.cpp

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC01_ConcurrentDecomposeMultipleEmbeddings)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:67
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC01_ConcurrentDecomposeMultipleEmbeddings): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC02_ConfigRaceDuringDecompose)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC02_ConfigRaceDuringDecompose): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC03_ConcurrentShouldDecomposeSameEmbedding)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC03_ConcurrentShouldDecomposeSameEmbedding): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC04_MixedDecomposeAndShouldDecompose)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:159
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC04_MixedDecomposeAndShouldDecompose): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC05_AtomicCounterThreadSafety)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:186
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC05_AtomicCounterThreadSafety): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC06_RNGDeterminismSameSeed)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:213
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC06_RNGDeterminismSameSeed): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC07_LargeEmbeddingPilotProjection)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:237
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC07_LargeEmbeddingPilotProjection): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC08_RNGSeedCollisionTest)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:261
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC08_RNGSeedCollisionTest): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC09_PilotWorkUnderHighConcurrency)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:283
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC09_PilotWorkUnderHighConcurrency): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC10_HighConcurrentDecompositions)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:307
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC10_HighConcurrentDecompositions): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC11_DecomposerWorkQueueFairness)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:328
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC11_DecomposerWorkQueueFairness): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC12_KappaSkipCountAccuracy)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:360
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC12_KappaSkipCountAccuracy): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC13_ConfigChangeDuringActiveDecompositions)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:382
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC13_ConfigChangeDuringActiveDecompositions): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC14_ConcurrentDecomposeCountReads)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:418
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC14_ConcurrentDecomposeCountReads): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC15_DescriptionThreadSafety)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:445
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC15_DescriptionThreadSafety): n/a

#### `TEST_F(TensorIngestionBridgeConcurrentTest, TNIC16_OverflowHandlingLongRunning)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:487
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridgeConcurrentTest): n/a
  - `<unnamed>` (TNIC16_OverflowHandlingLongRunning): n/a

#### `std::vector< float > generateRandomEmbedding(size_t dim, unsigned seed=42)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:26
- Brief: n/a
- Parameters:
  - `dim` (size_t): n/a
  - `seed` (unsigned): n/a

#### `std::vector< float > generateRankOneEmbedding(size_t rows, size_t cols)`
- Source: `tests/tensor/test_tensor_ingestion_bridge_concurrent_focused.cpp`:37
- Brief: n/a
- Parameters:
  - `rows` (size_t): n/a
  - `cols` (size_t): n/a

### test_tensor_recompress.cpp

#### `TEST(TensorCompactionFilter, TCF01_KeepNonTTKey)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:248
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCompactionFilter): n/a
  - `<unnamed>` (TCF01_KeepNonTTKey): n/a

#### `TEST(TensorCompactionFilter, TCF02_ChangeValueForCompressible)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:269
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCompactionFilter): n/a
  - `<unnamed>` (TCF02_ChangeValueForCompressible): n/a

#### `TEST(TensorCompactionFilter, TCF03_KeepAlreadyMinimalRank)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:317
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorCompactionFilter): n/a
  - `<unnamed>` (TCF03_KeepAlreadyMinimalRank): n/a

#### `TEST(TensorRecompress, TRD01_RankNeverIncreases)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:90
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD01_RankNeverIncreases): n/a

#### `TEST(TensorRecompress, TRD02_ReconErrorBound)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD02_ReconErrorBound): n/a

#### `TEST(TensorRecompress, TRD03_ZeroEpsPreservesRank)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:129
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD03_ZeroEpsPreservesRank): n/a

#### `TEST(TensorRecompress, TRD04_RankReducesOnCompressible)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:147
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD04_RankReducesOnCompressible): n/a

#### `TEST(TensorRecompress, TRD05_SingleCorePassthrough)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:173
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD05_SingleCorePassthrough): n/a

#### `TEST(TensorRecompress, TRD06_FrobeniusNormPreserved)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:196
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD06_FrobeniusNormPreserved): n/a

#### `TEST(TensorRecompress, TRD07_AgreeWithRound)`
- Source: `tests/tensor/test_tensor_recompress.cpp`:219
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRecompress): n/a
  - `<unnamed>` (TRD07_AgreeWithRound): n/a

### test_tensor_router.cpp

#### `TEST(TensorRouterDecide, KappaHighLargeDim)`
- Source: `tests/tensor/test_tensor_router.cpp`:55
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (KappaHighLargeDim): n/a

#### `TEST(TensorRouterDecide, KappaLow)`
- Source: `tests/tensor/test_tensor_router.cpp`:78
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (KappaLow): n/a

#### `TEST(TensorRouterDecide, KappaMedium)`
- Source: `tests/tensor/test_tensor_router.cpp`:67
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterDecide): n/a
  - `<unnamed>` (KappaMedium): n/a

#### `TEST(TensorRouterRoute, DomainTagNoCatalogFallsToHeuristic)`
- Source: `tests/tensor/test_tensor_router.cpp`:159
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (DomainTagNoCatalogFallsToHeuristic): n/a

#### `TEST(TensorRouterRoute, DomainTagTemplateCatalogPromotesLift)`
- Source: `tests/tensor/test_tensor_router.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (DomainTagTemplateCatalogPromotesLift): n/a

#### `TEST(TensorRouterRoute, DomainTagWithoutTopologyApplyCallbackDoesNotForceLift)`
- Source: `tests/tensor/test_tensor_router.cpp`:186
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (DomainTagWithoutTopologyApplyCallbackDoesNotForceLift): n/a

#### `TEST(TensorRouterRoute, EmptyDataReturnsKeep)`
- Source: `tests/tensor/test_tensor_router.cpp`:89
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (EmptyDataReturnsKeep): n/a

#### `TEST(TensorRouterRoute, EmptyTemplateGraphFallsBackToHeuristic)`
- Source: `tests/tensor/test_tensor_router.cpp`:325
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (EmptyTemplateGraphFallsBackToHeuristic): n/a

#### `TEST(TensorRouterRoute, GeoDataForceLifts)`
- Source: `tests/tensor/test_tensor_router.cpp`:98
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (GeoDataForceLifts): n/a

#### `TEST(TensorRouterRoute, NullCatalogDisablesPromotion)`
- Source: `tests/tensor/test_tensor_router.cpp`:173
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (NullCatalogDisablesPromotion): n/a

#### `TEST(TensorRouterRoute, RelationalForceKeep)`
- Source: `tests/tensor/test_tensor_router.cpp`:109
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (RelationalForceKeep): n/a

#### `TEST(TensorRouterRoute, TemplateCatalogAccessor)`
- Source: `tests/tensor/test_tensor_router.cpp`:210
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (TemplateCatalogAccessor): n/a

#### `TEST(TensorRouterRoute, TemplateTopologyApplyCallbackAccessor)`
- Source: `tests/tensor/test_tensor_router.cpp`:241
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (TemplateTopologyApplyCallbackAccessor): n/a

#### `TEST(TensorRouterRoute, TemplateTopologyApplyCallbackFalseFallsBackToHeuristic)`
- Source: `tests/tensor/test_tensor_router.cpp`:291
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (TemplateTopologyApplyCallbackFalseFallsBackToHeuristic): n/a

#### `TEST(TensorRouterRoute, TemplateTopologyApplyCallbackInvokedOnHit)`
- Source: `tests/tensor/test_tensor_router.cpp`:260
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (TemplateTopologyApplyCallbackInvokedOnHit): n/a

#### `TEST(TensorRouterRoute, TemplateTopologyMismatchFallsBackToHeuristic)`
- Source: `tests/tensor/test_tensor_router.cpp`:360
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterRoute): n/a
  - `<unnamed>` (TemplateTopologyMismatchFallsBackToHeuristic): n/a

#### `TEST(TensorRouterValidate, EmptyGraphIsInvalid)`
- Source: `tests/tensor/test_tensor_router.cpp`:409
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterValidate): n/a
  - `<unnamed>` (EmptyGraphIsInvalid): n/a

#### `TEST(TensorRouterValidate, EmptyModeSizesIsInvalid)`
- Source: `tests/tensor/test_tensor_router.cpp`:437
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterValidate): n/a
  - `<unnamed>` (EmptyModeSizesIsInvalid): n/a

#### `TEST(TensorRouterValidate, NodeModeIndexOutOfRangeIsInvalid)`
- Source: `tests/tensor/test_tensor_router.cpp`:422
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterValidate): n/a
  - `<unnamed>` (NodeModeIndexOutOfRangeIsInvalid): n/a

#### `TEST(TensorRouterValidate, SingleNodeExactlyAtModeBoundaryIsValid)`
- Source: `tests/tensor/test_tensor_router.cpp`:451
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterValidate): n/a
  - `<unnamed>` (SingleNodeExactlyAtModeBoundaryIsValid): n/a

#### `TEST(TensorRouterValidate, ValidTemplateReturnsValid)`
- Source: `tests/tensor/test_tensor_router.cpp`:394
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorRouterValidate): n/a
  - `<unnamed>` (ValidTemplateReturnsValid): n/a

### test_tensor_stress_suite_focused.cpp

#### `TEST_F(TensorStressTest, TSTRESS01_BasicThroughput10kOps)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:371
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS01_BasicThroughput10kOps): n/a

#### `TEST_F(TensorStressTest, TSTRESS02_BasicThroughput50kOps)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:388
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS02_BasicThroughput50kOps): n/a

#### `TEST_F(TensorStressTest, TSTRESS03_BasicThroughput100kOps)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:403
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS03_BasicThroughput100kOps): n/a

#### `TEST_F(TensorStressTest, TSTRESS04_MemoryStability100kOps)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:422
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS04_MemoryStability100kOps): n/a

#### `TEST_F(TensorStressTest, TSTRESS05_MemoryStability500kOps)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:437
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS05_MemoryStability500kOps): n/a

#### `TEST_F(TensorStressTest, TSTRESS06_MemoryStabilityChurning)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:450
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS06_MemoryStabilityChurning): n/a

#### `TEST_F(TensorStressTest, TSTRESS07_P99LatencyQueryHeavy)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:466
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS07_P99LatencyQueryHeavy): n/a

#### `TEST_F(TensorStressTest, TSTRESS08_P99LatencyMixed)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:478
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS08_P99LatencyMixed): n/a

#### `TEST_F(TensorStressTest, TSTRESS09_P99LatencyStoreHeavy)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:493
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS09_P99LatencyStoreHeavy): n/a

#### `TEST_F(TensorStressTest, TSTRESS10_ConcurrentMixed4Threads)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:509
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS10_ConcurrentMixed4Threads): n/a

#### `TEST_F(TensorStressTest, TSTRESS11_ConcurrentMixed8Threads)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:522
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS11_ConcurrentMixed8Threads): n/a

#### `TEST_F(TensorStressTest, TSTRESS12_HighConcurrency16Threads)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:535
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS12_HighConcurrency16Threads): n/a

#### `TEST_F(TensorStressTest, TSTRESS13_ChaosRandomFailures)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:550
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS13_ChaosRandomFailures): n/a

#### `TEST_F(TensorStressTest, TSTRESS14_ChaosRandomDelays)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:565
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS14_ChaosRandomDelays): n/a

#### `TEST_F(TensorStressTest, TSTRESS15_ChaosCombinedFailuresAndDelays)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:578
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS15_ChaosCombinedFailuresAndDelays): n/a

#### `TEST_F(TensorStressTest, TSTRESS16_ExtremeChurn)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:597
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS16_ExtremeChurn): n/a

#### `TEST_F(TensorStressTest, TSTRESS17_SaturatedReads)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:608
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS17_SaturatedReads): n/a

#### `TEST_F(TensorStressTest, TSTRESS18_SustainedLoad500k)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:621
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS18_SustainedLoad500k): n/a

#### `TEST_F(TensorStressTest, TSTRESS19_ProfileConsistency)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:639
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS19_ProfileConsistency): n/a

#### `TEST_F(TensorStressTest, TSTRESS20_LongDurationDesign)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:656
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorStressTest): n/a
  - `<unnamed>` (TSTRESS20_LongDurationDesign): n/a

#### `TTTrain generateTestTrain(const std::string &seed_str, size_t dim=kDefaultVectorDim)`
- Source: `tests/tensor/test_tensor_stress_suite_focused.cpp`:106
- Brief: Generate a deterministic, compressible TT-train for testing.
- Parameters:
  - `seed_str` (const std::string &): n/a
  - `dim` (size_t): n/a
- Details: Uses a seeded RNG to ensure reproducibility across test runs.

### test_tensor_utr.cpp

#### `TEST(UTRConverter, ClearEmbedFnAllowsExplicitLexicalFallback)`
- Source: `tests/tensor/test_tensor_utr.cpp`:735
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ClearEmbedFnAllowsExplicitLexicalFallback): n/a

#### `TEST(UTRConverter, ClearImageEmbedFnRevertsToRawPixelFallback)`
- Source: `tests/tensor/test_tensor_utr.cpp`:811
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ClearImageEmbedFnRevertsToRawPixelFallback): n/a

#### `TEST(UTRConverter, ClearImageEncoderRevertsToPatchFallback)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1036
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ClearImageEncoderRevertsToPatchFallback): n/a

#### `TEST(UTRConverter, ClearTextEncoderAllowsExplicitLexicalFallback)`
- Source: `tests/tensor/test_tensor_utr.cpp`:962
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ClearTextEncoderAllowsExplicitLexicalFallback): n/a

#### `TEST(UTRConverter, EmbedFnBridgeIsCalledFromDocument)`
- Source: `tests/tensor/test_tensor_utr.cpp`:711
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (EmbedFnBridgeIsCalledFromDocument): n/a

#### `TEST(UTRConverter, EmbedFnWrongSizeThrows)`
- Source: `tests/tensor/test_tensor_utr.cpp`:756
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (EmbedFnWrongSizeThrows): n/a

#### `TEST(UTRConverter, FromDocumentLexicalEmbeddingChangesAcrossTopics)`
- Source: `tests/tensor/test_tensor_utr.cpp`:425
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromDocumentLexicalEmbeddingChangesAcrossTopics): n/a

#### `TEST(UTRConverter, FromDocumentParagraphVsSentenceProduceDifferentShapes)`
- Source: `tests/tensor/test_tensor_utr.cpp`:404
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromDocumentParagraphVsSentenceProduceDifferentShapes): n/a

#### `TEST(UTRConverter, FromDocumentRejectsEmptyText)`
- Source: `tests/tensor/test_tensor_utr.cpp`:399
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromDocumentRejectsEmptyText): n/a

#### `TEST(UTRConverter, FromDocumentReturnValidHTTrain)`
- Source: `tests/tensor/test_tensor_utr.cpp`:385
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromDocumentReturnValidHTTrain): n/a

#### `TEST(UTRConverter, FromGeospatialPadsToHilbertPowerOfTwoGrid)`
- Source: `tests/tensor/test_tensor_utr.cpp`:285
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialPadsToHilbertPowerOfTwoGrid): n/a

#### `TEST(UTRConverter, FromGeospatialRejectsEmptyGrid)`
- Source: `tests/tensor/test_tensor_utr.cpp`:222
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialRejectsEmptyGrid): n/a

#### `TEST(UTRConverter, FromGeospatialRejectsMismatchedValues)`
- Source: `tests/tensor/test_tensor_utr.cpp`:237
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialRejectsMismatchedValues): n/a

#### `TEST(UTRConverter, FromGeospatialRejectsZeroCellSize)`
- Source: `tests/tensor/test_tensor_utr.cpp`:230
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialRejectsZeroCellSize): n/a

#### `TEST(UTRConverter, FromGeospatialReturnValidTrain)`
- Source: `tests/tensor/test_tensor_utr.cpp`:216
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialReturnValidTrain): n/a

#### `TEST(UTRConverter, FromGeospatialRoundTripRMSE)`
- Source: `tests/tensor/test_tensor_utr.cpp`:244
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromGeospatialRoundTripRMSE): n/a

#### `TEST(UTRConverter, FromImageGrayscaleReturnValidTrain)`
- Source: `tests/tensor/test_tensor_utr.cpp`:317
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromImageGrayscaleReturnValidTrain): n/a

#### `TEST(UTRConverter, FromImagePatchStatisticsPreserveMeanAndStddev)`
- Source: `tests/tensor/test_tensor_utr.cpp`:326
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromImagePatchStatisticsPreserveMeanAndStddev): n/a

#### `TEST(UTRConverter, FromImageRGBReturnValidTrain)`
- Source: `tests/tensor/test_tensor_utr.cpp`:308
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromImageRGBReturnValidTrain): n/a

#### `TEST(UTRConverter, FromImageRejectsMismatchedPixelCount)`
- Source: `tests/tensor/test_tensor_utr.cpp`:375
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromImageRejectsMismatchedPixelCount): n/a

#### `TEST(UTRConverter, FromImageRejectsZeroDimension)`
- Source: `tests/tensor/test_tensor_utr.cpp`:366
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromImageRejectsZeroDimension): n/a

#### `TEST(UTRConverter, FromTabularRejectsEmptyRows)`
- Source: `tests/tensor/test_tensor_utr.cpp`:475
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromTabularRejectsEmptyRows): n/a

#### `TEST(UTRConverter, FromTabularRejectsSchemaWithOneColumn)`
- Source: `tests/tensor/test_tensor_utr.cpp`:465
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromTabularRejectsSchemaWithOneColumn): n/a

#### `TEST(UTRConverter, FromTabularReturnValidHyperIndex)`
- Source: `tests/tensor/test_tensor_utr.cpp`:457
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (FromTabularReturnValidHyperIndex): n/a

#### `TEST(UTRConverter, HyperIndexBuilderBucketAssignmentBridgeAccessor)`
- Source: `tests/tensor/test_tensor_utr.cpp`:540
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderBucketAssignmentBridgeAccessor): n/a

#### `TEST(UTRConverter, HyperIndexBuilderBucketAssignmentBridgeIsInvoked)`
- Source: `tests/tensor/test_tensor_utr.cpp`:560
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderBucketAssignmentBridgeIsInvoked): n/a

#### `TEST(UTRConverter, HyperIndexBuilderBucketAssignmentBridgeRejectsInvalidSize)`
- Source: `tests/tensor/test_tensor_utr.cpp`:583
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderBucketAssignmentBridgeRejectsInvalidSize): n/a

#### `TEST(UTRConverter, HyperIndexBuilderFkCycleTraversalIsProtected)`
- Source: `tests/tensor/test_tensor_utr.cpp`:641
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderFkCycleTraversalIsProtected): n/a

#### `TEST(UTRConverter, HyperIndexBuilderFkJoinSignalPropagatesAcrossTwoHopPath)`
- Source: `tests/tensor/test_tensor_utr.cpp`:599
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderFkJoinSignalPropagatesAcrossTwoHopPath): n/a

#### `TEST(UTRConverter, HyperIndexBuilderMissingFkStatsUsesConfiguredFallback)`
- Source: `tests/tensor/test_tensor_utr.cpp`:672
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderMissingFkStatsUsesConfiguredFallback): n/a

#### `TEST(UTRConverter, HyperIndexBuilderQuantileBucketingPreservesTailSignal)`
- Source: `tests/tensor/test_tensor_utr.cpp`:503
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexBuilderQuantileBucketingPreservesTailSignal): n/a

#### `TEST(UTRConverter, HyperIndexTensorContractPinnedModeReturnsSubset)`
- Source: `tests/tensor/test_tensor_utr.cpp`:495
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexTensorContractPinnedModeReturnsSubset): n/a

#### `TEST(UTRConverter, HyperIndexTensorContractReturnPositive)`
- Source: `tests/tensor/test_tensor_utr.cpp`:485
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (HyperIndexTensorContractReturnPositive): n/a

#### `TEST(UTRConverter, ImageEmbedFnBridgeIsCalledFromImage)`
- Source: `tests/tensor/test_tensor_utr.cpp`:778
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ImageEmbedFnBridgeIsCalledFromImage): n/a

#### `TEST(UTRConverter, ImageEncoderBridgeIsCalledFromImage)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1019
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ImageEncoderBridgeIsCalledFromImage): n/a

#### `TEST(UTRConverter, ImageEncoderEmptyResultThrowsRuntimeError)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1050
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ImageEncoderEmptyResultThrowsRuntimeError): n/a

#### `TEST(UTRConverter, LexicalEncoderProducesNonZeroEmbedding)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1063
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (LexicalEncoderProducesNonZeroEmbedding): n/a

#### `TEST(UTRConverter, LexicalFallbackMetadataSurvivesSerialization)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1115
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (LexicalFallbackMetadataSurvivesSerialization): n/a

#### `TEST(UTRConverter, MissingEmbeddingProviderRejectsByDefault)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1171
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (MissingEmbeddingProviderRejectsByDefault): n/a

#### `TEST(UTRConverter, ProductionModeRejectsMissingEmbeddingProvider)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1181
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (ProductionModeRejectsMissingEmbeddingProvider): n/a

#### `TEST(UTRConverter, RequiredEmbeddingProviderRejectsMissingProvider)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1159
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (RequiredEmbeddingProviderRejectsMissingProvider): n/a

#### `TEST(UTRConverter, TextEncoderBridgeIsCalledFromDocument)`
- Source: `tests/tensor/test_tensor_utr.cpp`:944
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (TextEncoderBridgeIsCalledFromDocument): n/a

#### `TEST(UTRConverter, TextEncoderTakesPriorityOverEmbedFn)`
- Source: `tests/tensor/test_tensor_utr.cpp`:1090
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (TextEncoderTakesPriorityOverEmbedFn): n/a

#### `TEST(UTRConverter, TextEncoderWrongSizeThrowsRuntimeError)`
- Source: `tests/tensor/test_tensor_utr.cpp`:978
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (TextEncoderWrongSizeThrowsRuntimeError): n/a

#### `TEST(UTRConverter, UnavailableTextEncoderFallsBackToEmbedFn)`
- Source: `tests/tensor/test_tensor_utr.cpp`:993
- Brief: n/a
- Parameters:
  - `<unnamed>` (UTRConverter): n/a
  - `<unnamed>` (UnavailableTextEncoderFallsBackToEmbedFn): n/a

### themis::bench::trnrg

#### `void BM_TRNRG01_MatMul128(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:156
- Brief: TRNRG-01: 128×128 float32 matrix multiplication on CPU.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-01: ≥ 100 MFLOPS.

#### `void BM_TRNRG02_TensorReshape(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:194
- Brief: TRNRG-02: Zero-copy reshape of a 1M-element flat tensor.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-02: p99 ≤ 100 µs.

#### `void BM_TRNRG03_ElementWiseAdd(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:222
- Brief: TRNRG-03: Element-wise float32 addition over 1k elements.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-03: p99 ≤ 100 µs.

#### `void BM_TRNRG04_DtypeConversion(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:250
- Brief: TRNRG-04: float32 to float16 conversion for 1k elements.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-04: p99 ≤ 200 µs.

#### `void BM_TRNRG05_DeviceSelection(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:284
- Brief: TRNRG-05: Device selection (CPU vs GPU) decision latency.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-05: p99 ≤ 10 µs.

#### `void BM_TRNRG06_SliceViewCreation(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:310
- Brief: TRNRG-06: Zero-copy slice view creation into a 1M-element buffer.
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: GATE-TRNRG-06: p99 ≤ 50 µs.

#### `Repetitions(kRepetitions) -> ReportAggregatesOnly(true)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (kRepetitions): n/a

#### `void convertF32ToF16(const float *src, Float16 *dst, std::size_t n)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:126
- Brief: Dtype conversion: float32 → float16.
- Parameters:
  - `src` (const float *): n/a
  - `dst` (Float16 *): n/a
  - `n` (std::size_t): n/a

#### `void elementWiseAdd(const float *a, const float *b, float *out, std::size_t n)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:119
- Brief: Element-wise add: out[i] = a[i] + b[i].
- Parameters:
  - `a` (const float *): n/a
  - `b` (const float *): n/a
  - `out` (float *): n/a
  - `n` (std::size_t): n/a

#### `Float16 f32ToF16(float v)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:82
- Brief: Convert float32 → mock float16 (round to nearest, drop lower bits).
- Parameters:
  - `v` (float): n/a

#### `void matMul128(const std::vector< float > &A, const std::vector< float > &B, std::vector< float > &C)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:92
- Brief: n/a
- Parameters:
  - `A` (const std::vector< float > &): n/a
  - `B` (const std::vector< float > &): n/a
  - `C` (std::vector< float > &): n/a
- Details: Simple 128×128 matrix multiply (C = A * B), accumulating into output. N=128: 128*128*128*2 = ~4.2M FLOPs per call.

#### `TensorShape mockReshape(const float *data, const std::vector< std::size_t > &new_dims)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:113
- Brief: n/a
- Parameters:
  - `data` (const float *): n/a
  - `new_dims` (const std::vector< std::size_t > &): n/a

#### `MockDevice mockSelectDevice(bool gpu_available)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:133
- Brief: n/a
- Parameters:
  - `gpu_available` (bool): n/a

#### `MockView mockSliceView(const float *base, std::size_t offset, std::size_t count)`
- Source: `benchmarks/tensor/bench_tensor_release_gates.cpp`:143
- Brief: n/a
- Parameters:
  - `base` (const float *): n/a
  - `offset` (std::size_t): n/a
  - `count` (std::size_t): n/a

### themis::tensor

#### `bool areDtypesCompatible(TensorDtype a, TensorDtype b) noexcept`
- Source: `include/tensor/tensor_api_contract.h`:233
- Brief: Returns true when two dtypes are compatible for binary arithmetic.
- Parameters:
  - `a` (TensorDtype): n/a
  - `b` (TensorDtype): n/a
- Details: Compatibility requires identical dtype; mixed-precision requires explicit accumulation_dtype parameter (out-of-scope for this predicate).

#### `float computeCosineSimilarity(const std::vector< float > &a, const std::vector< float > &b)`
- Source: `src/tensor/tensor_redundancy_detection.cpp`:31
- Brief: Compute Cosine Similarity.
- Parameters:
  - `a` (const std::vector< float > &): Input parameter.
  - `b` (const std::vector< float > &): Input parameter.
- Return: Return value.
- Details: a Input parameter. b Input parameter. Return value. Calls: empty(), std::min(), size(), std::sqrt().

#### `float computeFreshnessDecay(double created_at_timestamp) noexcept`
- Source: `src/tensor/tensor_routing_strategy.cpp`:121
- Brief: Compute freshness score based on age of tensor (0.0=stale, 1.0=fresh).
- Parameters:
  - `created_at_timestamp` (double): Creation time in seconds since epoch
- Return: Freshness score in [0.0, 1.0]
- Details: Freshness decay model: Younger than 1 hour: freshness = 1.0 1 to 24 hours: linear decay from 1.0 to 0.5 24+ hours: linear decay from 0.5 to 0.0 over next 24 hours Older than 48 hours: freshness = 0.0 created_at_timestamp Creation time in seconds since epoch Freshness score in [0.0, 1.0]

#### `std::unique_ptr< ITensorIndex > createFlatTensorIndex(size_t max_rank=32, double epsilon=0.01)`
- Source: `src/tensor/tensor_index.cpp`:679
- Brief: Create the reference linear-scan TT index (FlatTensorIndex).
- Parameters:
  - `max_rank` (size_t): Maximum TT bond dimension; 0 means uncapped (rank is driven solely by epsilon).
  - `epsilon` (double): Relative Frobenius truncation tolerance; must be finite and in the open interval (0, 1).
- Return: Owning pointer to a new, empty index. Thread-safe for concurrent reads; writes are serialised internally.
- Throws:
  - std::invalid_argument: if epsilon is not finite or outside (0, 1).
- Details: The parameters control the TT-SVD used by addFlat() and searchFlat(); trains passed directly to add()/search() are not re-compressed. max_rank Maximum TT bond dimension; 0 means uncapped (rank is driven solely by epsilon). epsilon Relative Frobenius truncation tolerance; must be finite and in the open interval (0, 1). Owning pointer to a new, empty index. Thread-safe for concurrent reads; writes are serialised internally. std::invalid_argument if epsilon is not finite or outside (0, 1).

#### `std::size_t dtypeByteSize(TensorDtype dtype) noexcept`
- Source: `include/tensor/tensor_api_contract.h`:213
- Brief: Returns the byte size of one element for the given dtype.
- Parameters:
  - `dtype` (TensorDtype): n/a

#### `void emitBridgeDiagnostic(const std::string &error_code, const std::string &detail, const std::string &bridge_id="") noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:712
- Brief: Convenience wrapper for bridge-layer diagnostics (unified).
- Parameters:
  - `error_code` (const std::string &): TENSOR-specific error code
  - `detail` (const std::string &): Error detail (e.g., backend, serialization error)
  - `bridge_id` (const std::string &): Optional bridge identifier
- Details: Automatically categorizes incident as BRIDGE class. error_code TENSOR-specific error code detail Error detail (e.g., backend, serialization error) bridge_id Optional bridge identifier

#### `void emitDedupDiagnostic(const std::string &error_code, const std::string &detail, const std::string &dedup_id="") noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:729
- Brief: Convenience wrapper for deduplication diagnostics (unified).
- Parameters:
  - `error_code` (const std::string &): TENSOR-specific error code
  - `detail` (const std::string &): Error detail (e.g., memory bound, latency violation)
  - `dedup_id` (const std::string &): Optional deduplication component identifier
- Details: Automatically categorizes incident as DEDUP class. error_code TENSOR-specific error code detail Error detail (e.g., memory bound, latency violation) dedup_id Optional deduplication component identifier

#### `void emitFingerprintDiagnostic(const std::string &error_code, const std::string &detail, const std::string &adapter_key="") noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:678
- Brief: Convenience wrapper for fingerprint graph diagnostics (unified).
- Parameters:
  - `error_code` (const std::string &): TENSOR-specific error code
  - `detail` (const std::string &): Error detail (e.g., operation, reason, value)
  - `adapter_key` (const std::string &): Optional adapter identifier
- Details: Automatically categorizes incident as FINGERPRINT class. error_code TENSOR-specific error code detail Error detail (e.g., operation, reason, value) adapter_key Optional adapter identifier

#### `void emitIndexDiagnostic(const std::string &error_code, const std::string &detail, const std::string &index_key="") noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:695
- Brief: Convenience wrapper for index manager diagnostics (unified).
- Parameters:
  - `error_code` (const std::string &): TENSOR-specific error code
  - `detail` (const std::string &): Error detail
  - `index_key` (const std::string &): Optional index identifier
- Details: Automatically categorizes incident as INDEX class. error_code TENSOR-specific error code detail Error detail index_key Optional index identifier

#### `void emitTensorDiagnostic(TensorIncidentClass incident_class, const std::string &error_code, const std::string &error_message, const std::map< std::string, std::string > &context={}) noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:669
- Brief: Emit a diagnostic event for tensor module operations (unified interface).
- Parameters:
  - `incident_class` (TensorIncidentClass): Classification from TensorIncidentClass enum
  - `error_code` (const std::string &): Semantic error code (e.g., "TENSOR-9510", "TENSOR-9520")
  - `error_message` (const std::string &): Human-readable error message
  - `context` (const std::map< std::string, std::string > &): Optional context key-value pairs (module, adapter_id, etc.)
- Details: Thread-safe helper for emitting structured diagnostic events during error handling and recovery. Used to ensure all error paths produce diagnostic telemetry for MTTR reduction. This unified function is called by all phase 3 error handling paths (TNCH-01..TNCH-16 contract hardening tests). incident_class Classification from TensorIncidentClass enum error_code Semantic error code (e.g., "TENSOR-9510", "TENSOR-9520") error_message Human-readable error message context Optional context key-value pairs (module, adapter_id, etc.) Phase 3 Task 3.2: "All 8+ error paths in tensor_fingerprint_graph.cpp + 4+ paths in tensor_index_manager.cpp use unified emission"

#### `void emitUnifiedDiagnostic(TensorIncidentClass incident_class, const std::string &error_code, const std::string &error_message, const std::map< std::string, std::string > &context) noexcept`
- Source: `src/tensor/tensor_error_handling.cpp`:635
- Brief: n/a
- Parameters:
  - `incident_class` (TensorIncidentClass): n/a
  - `error_code` (const std::string &): n/a
  - `error_message` (const std::string &): n/a
  - `context` (const std::map< std::string, std::string > &): n/a

#### `std::string getCurrentTimestamp()`
- Source: `src/tensor/tensor_error_handling.cpp`:29
- Brief: ============================================================================ Helper: Get current ISO-8601 timestamp ============================================================================
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), std::put_time(), std::gmtime(), str().

#### `std::string getCurrentTimestamp()`
- Source: `src/tensor/tensor_summary_types.cpp`:21
- Brief: ============================================================================ Helper: Get current ISO-8601 timestamp ============================================================================
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), std::put_time(), std::gmtime(), str().

#### `TensorFingerprintGraph::ExactSimilarityFn getExactSimilarityFn()`
- Source: `src/tensor/tensor_fingerprint_graph.cpp`:60
- Brief: Get Exact Similarity Fn.
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: lock().

#### `const char * incidentClassToString(TensorIncidentClass incident_class) noexcept`
- Source: `include/tensor/tensor_error_handling.h`:545
- Brief: Convert incident class to human-readable string for logging.
- Parameters:
  - `incident_class` (TensorIncidentClass): The incident class to convert
- Return: String representation (e.g., "BRIDGE", "FINGERPRINT")
- Details: incident_class The incident class to convert String representation (e.g., "BRIDGE", "FINGERPRINT")

#### `bool isHardTensorError(TensorErrorCode code) noexcept`
- Source: `include/tensor/tensor_api_contract.h`:175
- Brief: Returns true when the error code is a non-retryable hard error.
- Parameters:
  - `code` (TensorErrorCode): n/a

#### `bool isResourceError(TensorErrorCode code) noexcept`
- Source: `include/tensor/tensor_api_contract.h`:187
- Brief: Returns true when the error code is a resource-exhaustion condition that may be retried after releasing resources.
- Parameters:
  - `code` (TensorErrorCode): n/a

#### `double parseISO8601(const std::string &iso_timestamp) noexcept`
- Source: `src/tensor/tensor_routing_strategy.cpp`:31
- Brief: Parse a UTC ISO-8601 timestamp and return seconds since Unix epoch.
- Parameters:
  - `iso_timestamp` (const std::string &): ISO-8601 timestamp string
- Return: Time as seconds since Unix epoch, or 0 if parsing fails
- Details: Supports YYYY-MM-DDTHH:MM:SSZ and fractional seconds. Invalid dates, times, suffixes, and incomplete fractions are rejected. iso_timestamp ISO-8601 timestamp string Time as seconds since Unix epoch, or 0 if parsing fails

### themis::tensor::AdapterRepository

#### `AdapterRepository()`
- Source: `include/tensor/adapter_repository.h`:147
- Brief: Default constructor for tests and quick setups.
- Parameters: none
- Details: Constructs an AdapterRepository with an in-memory backend and the default tenant. This keeps existing tests that call AdapterRepository() working without changes.

#### `AdapterRepository(std::shared_ptr< storage::ITensorStorageBackend > backend, std::string tenant_id="default")`
- Source: `include/tensor/adapter_repository.h`:136
- Brief: Construct a repository backed by the given storage backend.
- Parameters:
  - `backend` (std::shared_ptr< storage::ITensorStorageBackend >): Storage backend (InMemoryTensorBackend for tests; RocksDBTensorBackend for production).
  - `tenant_id` (std::string): Tenant namespace. All keys are scoped under this tenant.
- Details: backend Storage backend (InMemoryTensorBackend for tests; RocksDBTensorBackend for production). tenant_id Tenant namespace. All keys are scoped under this tenant.

#### `void clearExactSimilarityFn()`
- Source: `include/tensor/adapter_repository.h`:361
- Brief: Remove a previously injected exact similarity backend.
- Parameters: none
- Details: static Calls: lk(), exactSimilarityFnMutex(), exactSimilarityFnStorage().

#### `void clearMmapLoadFn()`
- Source: `include/tensor/adapter_repository.h`:356
- Brief: Remove a previously injected mmap-style loader backend.
- Parameters: none
- Details: static Calls: lk(), mmapLoadFnMutex(), mmapLoadFnStorage().

#### `std::vector< SimilarityResult > findSimilarAdapters(const std::string &domain, const std::string &base_model_id, std::size_t k) const`
- Source: `include/tensor/adapter_repository.h`:336
- Brief: Find the top-k adapters most similar to the given adapter.
- Parameters:
  - `domain` (const std::string &): Domain tag of the query adapter.
  - `base_model_id` (const std::string &): Base model identifier of the query adapter.
  - `k` (std::size_t): Maximum number of results to return.
- Return: Sorted list (descending cosine score) of similar adapters. Empty when the graph is not set, the adapter is not registered, or k == 0.
- Details: Delegates to the wired TensorFingerprintGraph. By default, key-based similarity uses TT cosine (inner-product based). If setExactSimilarityFn() is set, that backend overrides scoring. // STUB/SIMULATION NOTE (STUB #177): // Purpose: Expose adapter similarity search backed by fingerprint graph. // Activation: Only when setFingerprintGraph() has been called. // Production Delta: Uses exact TT cosine by default and supports // optional backend override via setExactSimilarityFn(); does not yet // include ANN acceleration/indexing for large candidate pools. // Removal Plan: Q3 2027 — replace with full TTTrain::innerProduct() // similarity + HNSW index over fingerprints (Phase 4 AdaLoRA bridge). domain Domain tag of the query adapter. base_model_id Base model identifier of the query adapter. k Maximum number of results to return. Sorted list (descending cosine score) of similar adapters. Empty when the graph is not set, the adapter is not registered, or k == 0.

#### `std::vector< std::pair< std::string, std::string > > listAdapters() const`
- Source: `include/tensor/adapter_repository.h`:289
- Brief: List all (domain, base_model_id) pairs stored for this tenant.
- Parameters: none
- Throws:
  - std::runtime_error: if the backend contains a malformed adapter key.
- Details: std::runtime_error if the backend contains a malformed adapter key.

#### `std::vector< std::string > listDomains() const`
- Source: `include/tensor/adapter_repository.h`:282
- Brief: List all domain tags that have at least one stored adapter.
- Parameters: none
- Return: Sorted, deduplicated vector of domain strings.
- Details: Sorted, deduplicated vector of domain strings.

#### `GgmlCoreDescriptor loadAdapter(const std::string &domain, const std::string &base_model_id) const`
- Source: `include/tensor/adapter_repository.h`:274
- Brief: Load an adapter and prepare it for ggml injection.
- Parameters:
  - `domain` (const std::string &): Domain tag.
  - `base_model_id` (const std::string &): Base model identifier.
- Return: GgmlCoreDescriptor with valid = true on success, valid = false if the adapter is not found.
- Details: Retrieves the serialised TTTrain and deserialises it into a GgmlCoreDescriptor. In the current implementation (STUB #172) the TT-core data is heap-copied; the production path uses mmap. domain Domain tag. base_model_id Base model identifier. GgmlCoreDescriptor with valid = true on success, valid = false if the adapter is not found.

#### `std::string makeKey(const std::string &domain, const std::string &base_model_id) const`
- Source: `include/tensor/adapter_repository.h`:377
- Brief: Build the RocksDB key for a given (domain, base_model_id) pair.
- Parameters:
  - `domain` (const std::string &): n/a
  - `base_model_id` (const std::string &): n/a

#### `bool remove(const std::string &domain, const std::string &base_model_id)`
- Source: `include/tensor/adapter_repository.h`:255
- Brief: Remove a stored adapter.
- Parameters:
  - `domain` (const std::string &): Input parameter.
  - `base_model_id` (const std::string &): Identifier of the base model.
- Return: true if the adapter was found and deleted, false otherwise.
- Details: Remove. true if the adapter was found and deleted, false otherwise. domain Input parameter. base_model_id Identifier of the base model. True when the operation succeeds. Calls: makeKey(), get(), has_value(), del(), lock(), glock(), removeAdapter(), registerScopeKind().

#### `void setAnnFrontdoor(std::shared_ptr< index::AnnFrontdoor > frontdoor)`
- Source: `include/tensor/adapter_repository.h`:373
- Brief: Inject an ANN frontdoor for adapter-scoped routing metadata.
- Parameters:
  - `frontdoor` (std::shared_ptr< index::AnnFrontdoor >): Input parameter.
- Details: Set Ann Frontdoor. When configured, findSimilarAdapters() exposes the adapter scope to the ANN frontdoor so the retrieval plan can be tracked uniformly alongside other ANN consumers. Safe to call concurrently with repository reads and writes. Each operation uses a shared snapshot of the configured frontdoor. frontdoor Input parameter. Calls: std::move().

#### `void setExactSimilarityFn(ExactSimilarityFn fn)`
- Source: `include/tensor/adapter_repository.h`:359
- Brief: Inject an exact similarity backend for findSimilarAdapters().
- Parameters:
  - `fn` (ExactSimilarityFn): Input parameter.
- Details: static fn Input parameter. Calls: lk(), exactSimilarityFnMutex(), exactSimilarityFnStorage(), std::move(), std::fprintf().

#### `void setFingerprintGraph(std::shared_ptr< TensorFingerprintGraph > graph)`
- Source: `include/tensor/adapter_repository.h`:308
- Brief: Wire a TensorFingerprintGraph to this repository.
- Parameters:
  - `graph` (std::shared_ptr< TensorFingerprintGraph >): Input parameter.
- Throws:
  - std::runtime_error: if a persisted adapter cannot be decoded, validated, or registered in the graph. On failure the repository disables graph integration rather than querying a partial rebuild.
- Details: Set Fingerprint Graph. When set, existing tenant adapters are loaded and replace that tenant's entries in the graph. Every store() call then registers the adapter fingerprint, and every remove() call deregisters it. findSimilarAdapters() requires the graph to be set. Thread-safe; may be called at any time after construction. graph Shared fingerprint graph (nullptr disables integration). std::runtime_error if a persisted adapter cannot be decoded, validated, or registered in the graph. On failure the repository disables graph integration rather than querying a partial rebuild. graph Input parameter. Calls: lock(), std::move().

#### `void setMmapLoadFn(MmapLoadFn fn)`
- Source: `include/tensor/adapter_repository.h`:354
- Brief: Inject a mmap-style loader backend for loadAdapter().
- Parameters:
  - `fn` (MmapLoadFn): Input parameter.
- Details: static fn Input parameter. Calls: lk(), mmapLoadFnMutex(), mmapLoadFnStorage(), std::move().

#### `RepositoryStats stats() const noexcept`
- Source: `include/tensor/adapter_repository.h`:349
- Brief: n/a
- Parameters: none

#### `bool store(const std::string &domain, const std::string &base_model_id, const storage::TTTrain &adapter_train, const AdapterMetadata &meta={})`
- Source: `include/tensor/adapter_repository.h`:178
- Brief: Persist a LoRA adapter as a TT graph.
- Parameters:
  - `domain` (const std::string &): Input parameter.
  - `base_model_id` (const std::string &): Identifier of the base model.
  - `adapter_train` (const storage::TTTrain &): Input parameter.
  - `meta` (const AdapterMetadata &): Optional provenance metadata. Non-empty metadata is rejected until the backend format stores it.
- Return: true on success; false for invalid identifiers or tensor shape, or if serialization or the backend write failed. Non-empty metadata is rejected rather than silently discarded.
- Throws:
  - std::exception: if serialization, backend, or graph operations throw; an incomplete graph rollback throws std::runtime_error.
- Details: Store. Serialises adapter_train and writes it to the storage backend under key __adapters__:<tenant_id>:<domain>:<base_model_id>. Overwrites any existing adapter at the same key. domain Domain tag (e.g. "legal", "medical", "scientific"). base_model_id Identifier for the base model (e.g. "llama3-8b"). adapter_train TT-format adapter weights. meta Optional provenance metadata. Non-empty metadata is rejected until the backend format stores it. true on success; false for invalid identifiers or tensor shape, or if serialization or the backend write failed. Non-empty metadata is rejected rather than silently discarded. std::exception if serialization, backend, or graph operations throw; an incomplete graph rollback throws std::runtime_error. domain Input parameter. base_model_id Identifier of the base model. adapter_train Input parameter. param Input parameter. True when the operation succeeds. Calls: empty(), serialize(), makeKey(), get(), has_value(), storage::TTTrain::deserialize(), totalParams(), put().

#### `bool store(const std::string &tenant_id, const std::string &domain, const std::string &adapter_key, const TensorTrainCore &core)`
- Source: `include/tensor/adapter_repository.h`:198
- Brief: Store a TT core through the explicit-tenant adapter contract.
- Parameters:
  - `tenant_id` (const std::string &): Must exactly match the repository's configured tenant.
  - `domain` (const std::string &): Domain tag; must not be empty.
  - `adapter_key` (const std::string &): Base-model identifier; must not be empty.
  - `core` (const TensorTrainCore &): TT-format adapter weights; validated and stored by the canonical TTTrain overload.
- Return: True when stored; false when the tenant mismatches or canonical validation/storage rejects the adapter.
- Throws:
  - std::exception: if canonical serialization, backend, or graph operations throw; an incomplete graph rollback throws std::runtime_error.
- Details: tenant_id Must exactly match the repository's configured tenant. domain Domain tag; must not be empty. adapter_key Base-model identifier; must not be empty. core TT-format adapter weights; validated and stored by the canonical TTTrain overload. True when stored; false when the tenant mismatches or canonical validation/storage rejects the adapter. std::exception if canonical serialization, backend, or graph operations throw; an incomplete graph rollback throws std::runtime_error. The tenant argument selects no namespace and conveys no authentication; the repository remains fixed to tenantId().

#### `bool store(const std::string &tenant_id, const std::string &domain, const std::string &adapter_key, const std::string &serialized_train)`
- Source: `include/tensor/adapter_repository.h`:225
- Brief: Decode and store a serialized TTTrain through the explicit-tenant adapter contract.
- Parameters:
  - `tenant_id` (const std::string &): Must exactly match the repository's configured tenant.
  - `domain` (const std::string &): Domain tag; must not be empty.
  - `adapter_key` (const std::string &): Base-model identifier; must not be empty.
  - `serialized_train` (const std::string &): Complete binary TTTrain serialization.
- Return: True when decoded and stored; false for tenant mismatch, malformed serialization, or canonical validation/storage rejection.
- Throws:
  - std::bad_alloc: if copying or decoding the serialized bytes cannot allocate.
  - std::exception: if canonical storage or graph operations throw; an incomplete graph rollback throws std::runtime_error.
- Details: tenant_id Must exactly match the repository's configured tenant. domain Domain tag; must not be empty. adapter_key Base-model identifier; must not be empty. serialized_train Complete binary TTTrain serialization. True when decoded and stored; false for tenant mismatch, malformed serialization, or canonical validation/storage rejection. std::bad_alloc if copying or decoding the serialized bytes cannot allocate. std::exception if canonical storage or graph operations throw; an incomplete graph rollback throws std::runtime_error. The tenant argument selects no namespace and conveys no authentication; the repository remains fixed to tenantId().

#### `const std::string & tenantId() const noexcept`
- Source: `include/tensor/adapter_repository.h`:155
- Brief: Return the tenant namespace fixed when this repository was created.
- Parameters: none
- Return: Borrowed reference valid while this repository remains alive.
- Details: Borrowed reference valid while this repository remains alive. This value identifies the storage namespace; it does not authenticate or authorize the caller.

### themis::tensor::AdaptiveRouting

#### `AdaptiveRouting()=default`
- Source: `include/tensor/tensor_routing_strategy.h`:326
- Brief: n/a
- Parameters: none

#### `AdaptiveRouting(const AdaptiveRouting &other)`
- Source: `include/tensor/tensor_routing_strategy.h`:334
- Brief: Copy an adaptive strategy and its current metrics snapshot.
- Parameters:
  - `other` (const AdaptiveRouting &): Strategy whose learned metrics are copied.
- Throws:
  - std::bad_alloc: if copying the metrics snapshot cannot allocate.
  - std::system_error: if locking the source metrics fails.
- Details: other Strategy whose learned metrics are copied. std::bad_alloc if copying the metrics snapshot cannot allocate. std::system_error if locking the source metrics fails.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:345
- Brief: Get the name of this routing strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `AdaptiveRouting & operator=(const AdaptiveRouting &other)`
- Source: `include/tensor/tensor_routing_strategy.h`:343
- Brief: Replace this strategy's learned metrics with a locked snapshot.
- Parameters:
  - `other` (const AdaptiveRouting &): Strategy whose current metrics are copied.
- Return: Reference to this strategy.
- Throws:
  - std::bad_alloc: if copying the metrics snapshot cannot allocate.
  - std::system_error: if locking either metrics state fails.
- Details: other Strategy whose current metrics are copied. Reference to this strategy. std::bad_alloc if copying the metrics snapshot cannot allocate. std::system_error if locking either metrics state fails.

#### `void recordOutcome(const RoutingDecision &decision, bool success, float latency_ms)`
- Source: `include/tensor/tensor_routing_strategy.h`:381
- Brief: Record the outcome of a routing decision for learning.
- Parameters:
  - `decision` (const RoutingDecision &): The routing decision made.
  - `success` (bool): Whether the downstream processing succeeded.
  - `latency_ms` (float): Observed latency in milliseconds; must be finite and non-negative.
- Throws:
  - std::bad_alloc: if a new target's metrics cannot be stored.
  - std::system_error: if locking the metrics state fails.
- Details: decision The routing decision made. success Whether the downstream processing succeeded. latency_ms Observed latency in milliseconds; must be finite and non-negative. Empty targets and invalid latencies are ignored. Calls are synchronized. std::bad_alloc if a new target's metrics cannot be stored. std::system_error if locking the metrics state fails.

#### `RoutingDecision route(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:360
- Brief: Select the best observed target using success and latency metrics.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries; currently not used by adaptive metrics.
  - `candidate_count` (std::size_t): Number of candidates; currently not used by adaptive metrics.
  - `compression_ratio` (float): Achieved compression ratio, used to compute priority.
  - `query_context` (const index::AnnQueryContext &): Original ANN context; currently not used by adaptive metrics.
- Return: A deterministic decision based on a synchronized metrics snapshot; defaults to GRAPH_VALIDATION when no positive-scoring observation exists.
- Throws:
  - std::bad_alloc: if a metrics snapshot cannot be allocated.
  - std::system_error: if locking the metrics state fails.
- Details: summaries Tensor summaries; currently not used by adaptive metrics. candidate_count Number of candidates; currently not used by adaptive metrics. compression_ratio Achieved compression ratio, used to compute priority. query_context Original ANN context; currently not used by adaptive metrics. A deterministic decision based on a synchronized metrics snapshot; defaults to GRAPH_VALIDATION when no positive-scoring observation exists. Score is success_rate - 0.1 * min(avg_latency_ms / 1000, 1); equal positive scores select the lexicographically smaller target. std::bad_alloc if a metrics snapshot cannot be allocated. std::system_error if locking the metrics state fails.

#### `bool shouldRetryOnFailure(const std::string &reason, int attempt_count, int max_attempts) const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:366
- Brief: Evaluate whether to retry on routing failure.
- Parameters:
  - `reason` (const std::string &): Failure reason from primary path.
  - `attempt_count` (int): Number of retry attempts so far.
  - `max_attempts` (int): Maximum allowed retry attempts.
- Return: true if should retry with fallback strategy.
- Details: reason Failure reason from primary path. attempt_count Number of retry attempts so far. max_attempts Maximum allowed retry attempts. true if should retry with fallback strategy.

### themis::tensor::CompositeDetector

#### `void addDetector(std::unique_ptr< IRedundancyDetector > detector, float weight=1.0f)`
- Source: `include/tensor/tensor_redundancy_detection.h`:256
- Brief: Add a detection strategy to the composite detector.
- Parameters:
  - `detector` (std::unique_ptr< IRedundancyDetector >): Input parameter.
  - `weight` (float): Input parameter.
- Throws:
  - std::invalid_argument: if detector is null or weight is non-finite or outside [0.0, 1.0].
- Details: Add Detector. detector Non-null strategy; ownership transfers on success. If validation fails, the passed unique pointer is destroyed. weight Finite strategy weight in [0.0, 1.0]. A zero weight excludes the strategy from weighted detection results. std::invalid_argument if detector is null or weight is non-finite or outside [0.0, 1.0]. detector Input parameter. weight Input parameter. Calls: push_back(), std::move().

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:270
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold) override`
- Source: `include/tensor/tensor_redundancy_detection.h`:266
- Brief: Deduplicate.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Input/output parameter.
  - `threshold` (float): Input parameter.
- Return: Return value.
- Details: summaries Input/output parameter. threshold Input parameter. Return value. Calls: insert(), end(), begin().

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const override`
- Source: `include/tensor/tensor_redundancy_detection.h`:262
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:260
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

### themis::tensor::CompressionFactory

#### `std::unique_ptr< ICompressionStrategy > create(const std::string &strategy_name)`
- Source: `include/tensor/compression_strategy.h`:399
- Brief: Create a compression strategy by name.
- Parameters:
  - `strategy_name` (const std::string &): Built-in or registered strategy name.
- Return: An owned strategy instance/handle, or nullptr if the name is unknown. Registered handles retain the implementation even if it is later replaced in the registry.
- Details: strategy_name Built-in or registered strategy name. An owned strategy instance/handle, or nullptr if the name is unknown. Registered handles retain the implementation even if it is later replaced in the registry. Registry access is synchronized; invoking a returned registered strategy is not serialized by the factory.

#### `void registerStrategy(const std::string &name, std::unique_ptr< ICompressionStrategy > strategy)`
- Source: `include/tensor/compression_strategy.h`:411
- Brief: Register or replace a custom compression strategy.
- Parameters:
  - `name` (const std::string &): Strategy name for lookup; an empty name is permitted.
  - `strategy` (std::unique_ptr< ICompressionStrategy >): Strategy implementation whose ownership is transferred; a null strategy is ignored.
- Details: name Strategy name for lookup; an empty name is permitted. strategy Strategy implementation whose ownership is transferred; a null strategy is ignored. Existing handles remain valid after replacement. New handles share the registered implementation through an owned forwarding object. Concurrent registration and lookup are synchronized.

### themis::tensor::CompressionGuard

#### `CompressionGuard(std::shared_ptr< ICompressionStrategy > strategy, std::shared_ptr< TensorErrorHandler > error_handler)`
- Source: `include/tensor/tensor_error_handling.h`:199
- Brief: Construct a compression guard.
- Parameters:
  - `strategy` (std::shared_ptr< ICompressionStrategy >): Compression strategy to use.
  - `error_handler` (std::shared_ptr< TensorErrorHandler >): Error handler for failures.
- Details: strategy Compression strategy to use. error_handler Error handler for failures.

#### `CompressionResult execute(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) noexcept`
- Source: `include/tensor/tensor_error_handling.h`:214
- Brief: Safely execute compression.
- Parameters:
  - `data` (const float *): Data to compress.
  - `dim` (std::size_t): Dimension.
  - `mode_sizes` (const std::vector< size_t > &): Mode sizes.
  - `config` (const CompressionConfig &): Compression config.
- Return: Compression result with error handling.
- Details: data Data to compress. dim Dimension. mode_sizes Mode sizes. config Compression config. Compression result with error handling.

#### `CompressionResult getResultOrFallback(float fallback_ratio=1.0f) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:229
- Brief: Return the stored result without substituting a fallback ratio.
- Parameters:
  - `fallback_ratio` (float): Any supplied value is ignored; retained for source compatibility.
- Return: The exact stored result, preserving failure diagnostics and any measured payload/metrics from a real compression attempt.
- Details: fallback_ratio Any supplied value is ignored; retained for source compatibility. The exact stored result, preserving failure diagnostics and any measured payload/metrics from a real compression attempt. Callers must inspect success and compressed_data; a ratio is not evidence that compression or recovery executed.

#### `bool isHealthy() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:244
- Brief: Backwards-compatible alias used by older tests.
- Parameters: none
- Return: true if compression succeeded.
- Details: true if compression succeeded.

#### `bool succeeded() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:237
- Brief: Check if compression succeeded.
- Parameters: none
- Return: true if compression succeeded.
- Details: true if compression succeeded.

#### `~CompressionGuard()`
- Source: `include/tensor/tensor_error_handling.h`:203
- Brief: n/a
- Parameters: none

### themis::tensor::ContentHashDetector

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:163
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold) override`
- Source: `include/tensor/tensor_redundancy_detection.h`:159
- Brief: Deduplicate.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Input/output parameter.
  - `threshold` (float): Input parameter.
- Return: Return value.
- Details: summaries Input/output parameter. threshold Input parameter. Return value. Calls: size(), hashSummary(), count(), push_back(), insert(), std::sort(), rbegin(), rend().

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const override`
- Source: `include/tensor/tensor_redundancy_detection.h`:155
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string hashSummary(const BaseTensorSummary &s) const noexcept`
- Source: `include/tensor/tensor_redundancy_detection.h`:170
- Brief: Compute hash of a summary's content.
- Parameters:
  - `s` (const BaseTensorSummary &): n/a

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:153
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

### themis::tensor::CostBasedPrioritization

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:190
- Brief: Get the name of this prioritization strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `std::vector< float > prioritize(const std::vector< const BaseTensorSummary * > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:192
- Brief: Compute priority scores for candidates.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to prioritize.
- Return: Vector of priority scores (0.0-1.0), same length as summaries.
- Details: summaries Vector of tensor summaries to prioritize. Vector of priority scores (0.0-1.0), same length as summaries.

#### `bool sort(std::vector< BaseTensorSummary > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:195
- Brief: Sort summaries by priority (highest first).
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Vector of summaries to sort (modified in-place).
- Return: true if sorting was successful.
- Details: summaries Vector of summaries to sort (modified in-place). true if sorting was successful.

### themis::tensor::DreamCandidateArtifact

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_candidate_store.h`:36
- Brief: Serializes the candidate and provenance as a versioned JSON envelope.
- Parameters: none
- Return: JSON object containing the envelope and its checksum.
- Details: JSON object containing the envelope and its checksum.

### themis::tensor::DreamCandidateStore

#### `DreamCandidateStore()`
- Source: `include/tensor/dream_candidate_store.h`:52
- Brief: Creates a process-local store for callers that do not inject storage.
- Parameters: none
- Details: Data is volatile and is not shared with other store instances.

#### `DreamCandidateStore(std::shared_ptr< storage::ITensorStorageBackend > backend)`
- Source: `include/tensor/dream_candidate_store.h`:63
- Brief: Creates a store backed by an isolated tensor key namespace.
- Parameters:
  - `backend` (std::shared_ptr< storage::ITensorStorageBackend >): Non-null backend; use a durable backend to retain candidates across process restarts.
- Throws:
  - std::invalid_argument: if backend is null.
- Details: backend Non-null backend; use a durable backend to retain candidates across process restarts. std::invalid_argument if backend is null. Duplicate IDs are rejected atomically when the backend implements putIfAbsent(); unsupported backends fail closed. Backends shared across processes must provide storage-native atomic insertion.

#### `std::optional< std::string > exportArtifact(const std::string &candidate_id) const`
- Source: `include/tensor/dream_candidate_store.h`:95
- Brief: Exports a stored candidate as a checksummed JSON envelope.
- Parameters:
  - `candidate_id` (const std::string &): Identifier previously accepted by this store.
- Return: Serialized envelope, or std::nullopt when absent or invalid.
- Details: candidate_id Identifier previously accepted by this store. Serialized envelope, or std::nullopt when absent or invalid.

#### `std::optional< DreamCandidateArtifact > get(const std::string &candidate_id) const`
- Source: `include/tensor/dream_candidate_store.h`:87
- Brief: Reads a candidate only when its required provenance and checksum pass.
- Parameters:
  - `candidate_id` (const std::string &): Identifier previously accepted by store() or importArtifact().
- Return: Candidate copy, or std::nullopt when absent or invalid.
- Details: candidate_id Identifier previously accepted by store() or importArtifact(). Candidate copy, or std::nullopt when absent or invalid.

#### `bool importArtifact(const std::string &serialized, std::string *error=nullptr)`
- Source: `include/tensor/dream_candidate_store.h`:105
- Brief: Validates a serialized envelope before storing it in this isolated store.
- Parameters:
  - `serialized` (const std::string &): JSON envelope emitted by exportArtifact().
  - `error` (std::string *): Optional failure reason; cleared on success.
- Return: True when the envelope is valid and inserted atomically; false for malformed input, a duplicate ID, or a backend failure.
- Details: serialized JSON envelope emitted by exportArtifact(). error Optional failure reason; cleared on success. True when the envelope is valid and inserted atomically; false for malformed input, a duplicate ID, or a backend failure.

#### `std::string storageKeyFor(const std::string &candidate_id)`
- Source: `include/tensor/dream_candidate_store.h`:117
- Brief: n/a
- Parameters:
  - `candidate_id` (const std::string &): n/a

#### `bool store(const std::string &candidate_id, const nlohmann::json &payload, const DreamCandidateProvenance &provenance, std::string *error=nullptr)`
- Source: `include/tensor/dream_candidate_store.h`:77
- Brief: Validates and stores a synthetic candidate without overwriting IDs.
- Parameters:
  - `candidate_id` (const std::string &): Non-empty candidate identifier.
  - `payload` (const nlohmann::json &): Non-null JSON candidate payload.
  - `provenance` (const DreamCandidateProvenance &): Must contain both true labels and a non-blank run ID.
  - `error` (std::string *): Optional failure reason; cleared on success.
- Return: True when the candidate was stored; false for malformed input, a duplicate ID, or a backend failure.
- Details: candidate_id Non-empty candidate identifier. payload Non-null JSON candidate payload. provenance Must contain both true labels and a non-blank run ID. error Optional failure reason; cleared on success. True when the candidate was stored; false for malformed input, a duplicate ID, or a backend failure. The checksum detects accidental corruption; it is not an authenticity proof. Backend failures cause the write to fail without fallback.

#### `bool verifyArtifact(const DreamCandidateArtifact &artifact) noexcept`
- Source: `include/tensor/dream_candidate_store.h`:113
- Brief: Verifies required labels and the envelope checksum.
- Parameters:
  - `artifact` (const DreamCandidateArtifact &): Candidate artifact to validate.
- Return: True only when the complete provenance envelope is valid.
- Details: artifact Candidate artifact to validate. True only when the complete provenance envelope is valid.

### themis::tensor::DreamGateReport

#### `bool permitsPromotionCandidate() const noexcept`
- Source: `include/tensor/dream_orchestrator.h`:120
- Brief: Returns true only when every required validation and security gate passes.
- Parameters: none
- Return: True when a promotion-candidate recommendation is permitted.
- Details: True when a promotion-candidate recommendation is permitted.

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_orchestrator.h`:114
- Brief: Serializes the normalized report, including reasons and metrics.
- Parameters: none
- Return: JSON report whose run_id identifies the validated run; unavailable metrics are null and all five gate statuses are present.
- Details: JSON report whose run_id identifies the validated run; unavailable metrics are null and all five gate statuses are present.

### themis::tensor::DreamOrchestrator

#### `DreamOrchestrator()`
- Source: `include/tensor/dream_orchestrator.h`:166
- Brief: n/a
- Parameters: none

#### `std::optional< DreamRunDescriptor > StartDreamRun(const std::string &mode, const std::string &policy_version, const std::string &dataset_ref, const std::vector< std::int64_t > &seed_set, std::string *error=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:203
- Brief: Creates a new Dream run and fails closed when the mode is not dream_research.
- Parameters:
  - `mode` (const std::string &): Runtime mode. Must be exactly dream_research.
  - `policy_version` (const std::string &): Policy version string attached to the descriptor.
  - `dataset_ref` (const std::string &): Nonempty dataset name/reference, bound to manifest.dataset.name. Snapshot and split hashes are not captured or authenticated here.
  - `seed_set` (const std::vector< std::int64_t > &): Nonempty, nonnegative seed set used for deterministic replay.
  - `error` (std::string *): Optional text reason returned on rejection.
  - `reason_class` (DreamRunAuditReasonClass *): Optional explicit failure class returned on rejection.
- Return: Persisted descriptor on success; std::nullopt on rejection.
- Details: mode Runtime mode. Must be exactly dream_research. policy_version Policy version string attached to the descriptor. dataset_ref Nonempty dataset name/reference, bound to manifest.dataset.name. Snapshot and split hashes are not captured or authenticated here. seed_set Nonempty, nonnegative seed set used for deterministic replay. error Optional text reason returned on rejection. reason_class Optional explicit failure class returned on rejection. Persisted descriptor on success; std::nullopt on rejection.

#### `bool abortRun(const std::string &run_id, const std::string &reason)`
- Source: `include/tensor/dream_orchestrator.h`:249
- Brief: Records a run abort in the audit log and resets to the safe baseline state.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
- Details: Any existing gate report remains available for audit but cannot authorize transitions until fresh validation completes. Clears the finalized manifest, if any; finalization must be repeated.

#### `std::vector< DreamRunAuditEvent > auditLog() const`
- Source: `include/tensor/dream_orchestrator.h`:330
- Brief: Returns the full audit trail for start, abort, and failure events.
- Parameters: none

#### `bool failRun(const std::string &run_id, const std::string &reason, DreamRunAuditReasonClass reason_class=DreamRunAuditReasonClass::generic_failure)`
- Source: `include/tensor/dream_orchestrator.h`:258
- Brief: Records an explicit failure reason and preserves the audit trail.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `reason_class` (DreamRunAuditReasonClass): n/a
- Details: Any existing gate report remains available for audit but cannot authorize transitions until fresh validation completes. Clears the finalized manifest, if any; finalization must be repeated.

#### `std::optional< nlohmann::json > finalizeManifest(const std::string &run_id, const nlohmann::json &manifest)`
- Source: `include/tensor/dream_orchestrator.h`:308
- Brief: Validates and stores an unchanged canonical Dream-Mode manifest.
- Parameters:
  - `run_id` (const std::string &): Existing run whose identity, mode, dataset name and seeds must match.
  - `manifest` (const nlohmann::json &): Complete JSON packet conforming to the embedded canonical DREAM_MODE_MANIFEST_SCHEMA.json; fields are never repaired. Decision rationale and approved_by must be nonblank for every decision. Promotion additionally requires a stored, non-reset, passing report keyed by run_id. An optional results.gate_report_ref must equal that same report's run_id.
- Return: Owned copy of the stored manifest, or std::nullopt on rejection. All rejections include a reason in the audit trail; no fallback manifest is emitted. no_go is always permitted for valid matching evidence; research_only requires no failed or reset evidence.
- Details: run_id Existing run whose identity, mode, dataset name and seeds must match. manifest Complete JSON packet conforming to the embedded canonical DREAM_MODE_MANIFEST_SCHEMA.json; fields are never repaired. Decision rationale and approved_by must be nonblank for every decision. Promotion additionally requires a stored, non-reset, passing report keyed by run_id. An optional results.gate_report_ref must equal that same report's run_id. Owned copy of the stored manifest, or std::nullopt on rejection. All rejections include a reason in the audit trail; no fallback manifest is emitted. no_go is always permitted for valid matching evidence; research_only requires no failed or reset evidence. Thread-safe and in-memory only. Gate and safety claims must match current evidence (hold/false without a fresh report), as must available finite report metrics. Snapshot/split hashes, missing metrics and latency are caller-supplied, not independently verified. Finalization performs no activation or transfer. Identical retries return the stored packet; changed packets, validation, and transitions are rejected after success. Abort/failure clears the trusted packet and invalidates evidence before a new finalization.

#### `std::string gateStatusToString(DreamGateStatus status) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:189
- Brief: Converts the shared gate status to its stable schema spelling.
- Parameters:
  - `status` (DreamGateStatus): n/a
- Return: pass, hold, or fail; unknown enum values fail closed as fail.
- Details: pass, hold, or fail; unknown enum values fail closed as fail.

#### `std::optional< nlohmann::json > getFinalizedManifestByRunId(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:318
- Brief: Retrieves a previously finalized manifest without exposing mutable storage.
- Parameters:
  - `run_id` (const std::string &): Run identifier to look up.
- Return: Owned copy, or std::nullopt if unknown, not finalized, or reset.
- Details: run_id Run identifier to look up. Owned copy, or std::nullopt if unknown, not finalized, or reset. Thread-safe; copies cannot mutate the trusted manifest. Storage lasts only for this orchestrator's lifetime, until an abort or failure.

#### `std::optional< DreamGateReport > getGateReportByRunId(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:283
- Brief: Retrieves the most recently stored validation report for a run.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run identifier.
- Return: Stored report, or std::nullopt when no report exists.
- Details: run_id Existing Dream run identifier. Stored report, or std::nullopt when no report exists. Thread-safe; reports do not survive orchestrator destruction.

#### `std::optional< DreamRunDescriptor > getRunById(const std::string &run_id) const`
- Source: `include/tensor/dream_orchestrator.h`:324
- Brief: Returns a persisted descriptor keyed by run_id.
- Parameters:
  - `run_id` (const std::string &): n/a

#### `bool isAllowedTransition(DreamRunState from_state, DreamRunState to_state) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:171
- Brief: Returns true when the requested transition is part of the canonical matrix.
- Parameters:
  - `from_state` (DreamRunState): n/a
  - `to_state` (DreamRunState): n/a

#### `std::string reasonClassToString(DreamRunAuditReasonClass reason_class) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:182
- Brief: Converts reason class to a stable audit label.
- Parameters:
  - `reason_class` (DreamRunAuditReasonClass): n/a

#### `void recordAuditLocked(const std::string &run_id, DreamRunState state, const std::string &phase, const std::string &reason, DreamRunAuditReasonClass reason_class)`
- Source: `include/tensor/dream_orchestrator.h`:339
- Brief: n/a
- Parameters:
  - `run_id` (const std::string &): n/a
  - `state` (DreamRunState): n/a
  - `phase` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `reason_class` (DreamRunAuditReasonClass): n/a

#### `std::string serializeRunDescriptor(const DreamRunDescriptor &descriptor) const`
- Source: `include/tensor/dream_orchestrator.h`:335
- Brief: Serializes a run descriptor into a canonical JSON packet.
- Parameters:
  - `descriptor` (const DreamRunDescriptor &): n/a

#### `std::optional< DreamRunDescriptor > startRun(const std::string &mode, const std::string &policy_version, const std::string &dataset_ref, const std::vector< std::int64_t > &seed_set, std::string *error=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:214
- Brief: Backwards-compatible alias for StartDreamRun(); matches issue wording.
- Parameters:
  - `mode` (const std::string &): n/a
  - `policy_version` (const std::string &): n/a
  - `dataset_ref` (const std::string &): n/a
  - `seed_set` (const std::vector< std::int64_t > &): n/a
  - `error` (std::string *): n/a
  - `reason_class` (DreamRunAuditReasonClass *): n/a

#### `std::string toString(DreamRunState state) noexcept`
- Source: `include/tensor/dream_orchestrator.h`:177
- Brief: Converts a run state to an explicit and stable string.
- Parameters:
  - `state` (DreamRunState): n/a

#### `bool transitionRun(const std::string &run_id, DreamRunState next_state, std::string *detail=nullptr, DreamRunAuditReasonClass *reason_class=nullptr)`
- Source: `include/tensor/dream_orchestrator.h`:238
- Brief: Applies a lifecycle transition only when its required gates pass.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run identifier.
  - `next_state` (DreamRunState): Requested lifecycle state.
  - `detail` (std::string *): Optional error or rejection explanation.
  - `reason_class` (DreamRunAuditReasonClass *): Optional failure classification.
- Return: True when the state changes; false for invalid transitions, missing reports, or non-passing required gates.
- Details: run_id Existing Dream run identifier. next_state Requested lifecycle state. detail Optional error or rejection explanation. reason_class Optional failure classification. True when the state changes; false for invalid transitions, missing reports, or non-passing required gates. R0->R1, R1->R2, and R2->R3 require all five gates and the security outcome to pass. Reaching R3 records lifecycle state only; it does not authorize or execute promotion transfer. Finalized runs reject transitions until abortRun()/failRun() clears the manifest and requires fresh validation.

#### `void updateDescriptorTimestampLocked(std::string &run_id)`
- Source: `include/tensor/dream_orchestrator.h`:345
- Brief: n/a
- Parameters:
  - `run_id` (std::string &): n/a

#### `std::optional< DreamGateReport > validateRun(const std::string &run_id, const DreamValidationEvidence &evidence)`
- Source: `include/tensor/dream_orchestrator.h`:273
- Brief: Aggregates module-produced evidence and stores its report by run ID.
- Parameters:
  - `run_id` (const std::string &): Existing Dream run receiving the validation result.
  - `evidence` (const DreamValidationEvidence &): Completed evaluation, ethics, and security evidence; absent measurements remain on hold.
- Return: Stored report, or std::nullopt when run_id is unknown or the run has a finalized manifest (rejection is audited).
- Details: run_id Existing Dream run receiving the validation result. evidence Completed evaluation, ethics, and security evidence; absent measurements remain on hold. Stored report, or std::nullopt when run_id is unknown or the run has a finalized manifest (rejection is audited). Thread-safe. The report is retained in this orchestrator's in-memory store for the lifetime of the instance.

### themis::tensor::DreamPromotionController

#### `DreamPromotionController(IDreamPromotionTarget &target)`
- Source: `include/tensor/dream_promotion_controller.h`:96
- Brief: n/a
- Parameters:
  - `target` (IDreamPromotionTarget &): n/a

#### `bool activatePilot(const DreamPromotionRequest &request, const DreamGateReport &report, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:106
- Brief: Transfers and activates a candidate only after all safety prerequisites pass.
- Parameters:
  - `request` (const DreamPromotionRequest &): Candidate, manifest, and human approval references.
  - `report` (const DreamGateReport &): Validated report for the same run.
  - `error` (std::string *): Optional denial or backend failure reason.
- Return: True only when the pilot was activated.
- Details: request Candidate, manifest, and human approval references. report Validated report for the same run. error Optional denial or backend failure reason. True only when the pilot was activated.

#### `std::optional< DreamRollbackEvidence > deactivate(const std::string &run_id, const std::string &reason, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:124
- Brief: Deactivates a pilot through the same idempotent rollback path.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `std::optional< DreamRollbackEvidence > rollback(const std::string &run_id, const std::string &reason, std::string *error=nullptr)`
- Source: `include/tensor/dream_promotion_controller.h`:116
- Brief: Restores the active pilot and emits quarantine/rollback evidence.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `error` (std::string *): n/a
- Details: Repeating a completed rollback returns the original evidence without invoking the target again.

### themis::tensor::DreamRollbackEvidence

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_promotion_controller.h`:37
- Brief: n/a
- Parameters: none

### themis::tensor::DreamRunAuditEvent

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_orchestrator.h`:155
- Brief: n/a
- Parameters: none

### themis::tensor::DreamRunDescriptor

#### `nlohmann::json toJson() const`
- Source: `include/tensor/dream_orchestrator.h`:141
- Brief: Serializes the descriptor into a JSON document for persistence/audit.
- Parameters: none

### themis::tensor::EdgeCaseResult

#### `EdgeCaseResult Error(int code, const std::string &message, const std::string &recovery_action="fail-closed", bool recoverable=false) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:146
- Brief: Failure factory method.
- Parameters:
  - `code` (int): n/a
  - `message` (const std::string &): n/a
  - `recovery_action` (const std::string &): n/a
  - `recoverable` (bool): n/a

#### `EdgeCaseResult Ok(const std::string &message="") noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:143
- Brief: Success factory method.
- Parameters:
  - `message` (const std::string &): n/a

### themis::tensor::EmbeddingBasedDetector

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:195
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `float cosineSimilarity(const std::vector< float > &a, const std::vector< float > &b) const noexcept`
- Source: `include/tensor/tensor_redundancy_detection.h`:202
- Brief: Compute cosine similarity between two embedding vectors.
- Parameters:
  - `a` (const std::vector< float > &): n/a
  - `b` (const std::vector< float > &): n/a

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold) override`
- Source: `include/tensor/tensor_redundancy_detection.h`:191
- Brief: Deduplicate.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Input/output parameter.
  - `threshold` (float): Input parameter.
- Return: Return value.
- Details: summaries Input/output parameter. threshold Input parameter. Return value. Calls: size(), push_back().

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const override`
- Source: `include/tensor/tensor_redundancy_detection.h`:187
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:185
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

### themis::tensor::FallbackCompressionStrategy

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const override`
- Source: `include/tensor/tensor_error_handling.h`:343
- Brief: Compress dense input using configured or built-in strategies.
- Parameters:
  - `data` (const float *): Dense float input passed to each candidate strategy.
  - `dim` (std::size_t): Number of input elements.
  - `mode_sizes` (const std::vector< size_t > &): Tensor shape passed to each candidate strategy.
  - `config` (const CompressionConfig &): Compression settings passed to each candidate strategy.
- Return: The first successful result containing a serialized payload, or an unsuccessful result with diagnostics if all candidates fail within the bounded eight-attempt budget.
- Throws:
  - std::bad_alloc: if candidate creation or diagnostic construction cannot allocate; exceptions from candidate strategies propagate.
- Details: data Dense float input passed to each candidate strategy. dim Number of input elements. mode_sizes Tensor shape passed to each candidate strategy. config Compression settings passed to each candidate strategy. The first successful result containing a serialized payload, or an unsuccessful result with diagnostics if all candidates fail within the bounded eight-attempt budget. std::bad_alloc if candidate creation or diagnostic construction cannot allocate; exceptions from candidate strategies propagate. Pushed strategies, when any are configured, replace the built-in fallback list and run in insertion order. Without pushed strategies, only the built-in TT-SVD strategy is tried because the other built-in compressors do not currently produce serialized payloads. At most eight non-null configured strategies are attempted per call.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const override`
- Source: `include/tensor/tensor_error_handling.h`:361
- Brief: Compress a TTTrain using configured or built-in strategies.
- Parameters:
  - `train` (const storage::TTTrain &): Existing TT representation passed unchanged to each candidate.
  - `config` (const CompressionConfig &): Compression settings passed to each candidate.
- Return: The first successful result containing a serialized payload, or an unsuccessful result with diagnostics if none can produce one.
- Throws:
  - std::bad_alloc: if candidate creation or diagnostic construction cannot allocate; exceptions from candidate strategies propagate.
- Details: train Existing TT representation passed unchanged to each candidate. config Compression settings passed to each candidate. The first successful result containing a serialized payload, or an unsuccessful result with diagnostics if none can produce one. std::bad_alloc if candidate creation or diagnostic construction cannot allocate; exceptions from candidate strategies propagate. No synthetic success or compression metrics are returned when every available strategy rejects or omits a payload. At most eight non-null configured strategies are attempted per call.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const override`
- Source: `include/tensor/tensor_error_handling.h`:365
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_error_handling.h`:324
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

#### `void pushStrategy(std::shared_ptr< ICompressionStrategy > strategy)`
- Source: `include/tensor/tensor_error_handling.h`:377
- Brief: Append a strategy to the configured fallback chain.
- Parameters:
  - `strategy` (std::shared_ptr< ICompressionStrategy >): Strategy to try after previously pushed strategies; null values are ignored during compression.
- Details: strategy Strategy to try after previously pushed strategies; null values are ignored during compression. When at least one non-null strategy is pushed, the built-in list is not used. Pushed strategies run in insertion order.

#### `CompressionResult trySequentially(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const`
- Source: `include/tensor/tensor_error_handling.h`:383
- Brief: Try strategies in order until one returns success with a non-empty payload.
- Parameters:
  - `data` (const float *): n/a
  - `dim` (std::size_t): n/a
  - `mode_sizes` (const std::vector< size_t > &): n/a
  - `config` (const CompressionConfig &): n/a

### themis::tensor::FallbackRoutingStrategy

#### `RoutingDecision createSafeDefault(const std::vector< BaseTensorSummary > &summaries) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:414
- Brief: Create a conservative default routing decision.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): n/a

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_error_handling.h`:399
- Brief: Get the name of this routing strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `RoutingDecision route(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) const override`
- Source: `include/tensor/tensor_error_handling.h`:401
- Brief: Make a routing decision for tensor-layer results.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries produced by compression.
  - `candidate_count` (std::size_t): Total candidates before compression.
  - `compression_ratio` (float): Achieved compression ratio.
  - `query_context` (const index::AnnQueryContext &): Original ANN query context.
- Return: Routing decision specifying where to forward results.
- Details: summaries Tensor summaries produced by compression. candidate_count Total candidates before compression. compression_ratio Achieved compression ratio. query_context Original ANN query context. Routing decision specifying where to forward results.

#### `bool shouldRetryOnFailure(const std::string &reason, int attempt_count, int max_attempts) const noexcept override`
- Source: `include/tensor/tensor_error_handling.h`:407
- Brief: Evaluate whether to retry on routing failure.
- Parameters:
  - `reason` (const std::string &): Failure reason from primary path.
  - `attempt_count` (int): Number of retry attempts so far.
  - `max_attempts` (int): Maximum allowed retry attempts.
- Return: true if should retry with fallback strategy.
- Details: reason Failure reason from primary path. attempt_count Number of retry attempts so far. max_attempts Maximum allowed retry attempts. true if should retry with fallback strategy.

### themis::tensor::FlatHTIndex

#### `FlatHTIndex()=default`
- Source: `include/tensor/ht_index.h`:110
- Brief: n/a
- Parameters: none

#### `void add(const std::string &id, HTTrain train) override`
- Source: `include/tensor/ht_index.h`:115
- Brief: Add.
- Parameters:
  - `id` (const std::string &): Input parameter.
  - `train` (HTTrain): Input parameter.
- Details: id Input parameter. train Input parameter. Calls: lk(), std::move(), push_back().

#### `bool deserialize(const std::vector< uint8_t > &bytes) override`
- Source: `include/tensor/ht_index.h`:124
- Brief: Deserialize.
- Parameters:
  - `bytes` (const std::vector< uint8_t > &): Input parameter.
- Return: True when the operation succeeds.
- Details: bytes Input parameter. True when the operation succeeds. Calls: data(), size(), u64(), u8(), lk(), clear(), reserve(), std::memcpy().

#### `std::optional< const HTTrain * > get(const std::string &id) const`
- Source: `include/tensor/ht_index.h`:129
- Brief: Retrieve an HTTrain by id; returns nullopt if not found.
- Parameters:
  - `id` (const std::string &): n/a

#### `bool remove(const std::string &id) override`
- Source: `include/tensor/ht_index.h`:116
- Brief: Remove.
- Parameters:
  - `id` (const std::string &): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. True when the operation succeeds. Calls: lk(), std::find_if(), begin(), end(), erase().

#### `std::vector< HTSearchResult > search(const HTTrain &query, std::size_t k) const override`
- Source: `include/tensor/ht_index.h`:119
- Brief: k-nearest-neighbour search by cosine similarity.
- Parameters:
  - `query` (const HTTrain &): HTTrain encoding the query tensor.
  - `k` (std::size_t): Maximum number of results.
- Return: Up to k results in descending similarity order.
- Details: query HTTrain encoding the query tensor. k Maximum number of results. Up to k results in descending similarity order.

#### `std::vector< uint8_t > serialize() const override`
- Source: `include/tensor/ht_index.h`:123
- Brief: Serialise the full index to a byte blob.
- Parameters: none

#### `std::size_t size() const override`
- Source: `include/tensor/ht_index.h`:121
- Brief: Number of tensors currently stored.
- Parameters: none

#### `~FlatHTIndex() override=default`
- Source: `include/tensor/ht_index.h`:111
- Brief: n/a
- Parameters: none

### themis::tensor::GgmlCoreDescriptor

#### `std::size_t paramCount() const noexcept`
- Source: `include/tensor/adapter_repository.h`:65
- Brief: Number of parameters across all TT-cores.
- Parameters: none

### themis::tensor::HTContractionEngine

#### `std::vector< double > computeGram(const HTNode &A, const HTNode &B)`
- Source: `include/tensor/ht_train.h`:255
- Brief: n/a
- Parameters:
  - `A` (const HTNode &): n/a
  - `B` (const HTNode &): n/a
- Details: Recursive helper: returns the Gram matrix Γ_t[α, β] as a flat row-major vector of shape [r_A × r_B].

#### `double cosineSimilarity(const HTTrain &A, const HTTrain &B)`
- Source: `include/tensor/ht_train.h`:250
- Brief: Cosine similarity ∈ [−1, 1]; returns 0.0 if either tensor has zero norm.
- Parameters:
  - `A` (const HTTrain &): n/a
  - `B` (const HTTrain &): n/a

#### `double frobeniusNorm(const HTTrain &A)`
- Source: `include/tensor/ht_train.h`:247
- Brief: Compute ‖A‖_F = sqrt(⟨A, A⟩).
- Parameters:
  - `A` (const HTTrain &): n/a

#### `double innerProduct(const HTTrain &A, const HTTrain &B)`
- Source: `include/tensor/ht_train.h`:244
- Brief: Compute ⟨A, B⟩ without decompression.
- Parameters:
  - `A` (const HTTrain &): n/a
  - `B` (const HTTrain &): n/a
- Details: Both A and B must have the same tree topology (same shape and rank layout). Returns 0.0 if the trees are structurally incompatible.

### themis::tensor::HTNode

#### `float & atB(std::size_t l, std::size_t r, std::size_t alpha)`
- Source: `include/tensor/ht_train.h`:75
- Brief: n/a
- Parameters:
  - `l` (std::size_t): n/a
  - `r` (std::size_t): n/a
  - `alpha` (std::size_t): n/a

#### `float atB(std::size_t l, std::size_t r, std::size_t alpha) const`
- Source: `include/tensor/ht_train.h`:73
- Brief: B[l, r, alpha] — only valid for internal nodes.
- Parameters:
  - `l` (std::size_t): n/a
  - `r` (std::size_t): n/a
  - `alpha` (std::size_t): n/a

#### `float & atU(std::size_t i, std::size_t alpha)`
- Source: `include/tensor/ht_train.h`:70
- Brief: n/a
- Parameters:
  - `i` (std::size_t): n/a
  - `alpha` (std::size_t): n/a

#### `float atU(std::size_t i, std::size_t alpha) const`
- Source: `include/tensor/ht_train.h`:69
- Brief: U[i, alpha] — only valid for leaf nodes.
- Parameters:
  - `i` (std::size_t): n/a
  - `alpha` (std::size_t): n/a

#### `std::unique_ptr< HTNode > clone() const`
- Source: `include/tensor/ht_train.h`:85
- Brief: Deep copy of this subtree.
- Parameters: none

#### `std::size_t numParams() const noexcept`
- Source: `include/tensor/ht_train.h`:79
- Brief: Total float parameters stored in this node (not recursing into children).
- Parameters: none

#### `std::size_t totalParams() const noexcept`
- Source: `include/tensor/ht_train.h`:82
- Brief: Recursive total: all float parameters in this subtree.
- Parameters: none

### themis::tensor::HTTrain

#### `HTTrain()=default`
- Source: `include/tensor/ht_train.h`:172
- Brief: n/a
- Parameters: none

#### `HTTrain(HTTrain &&other) noexcept`
- Source: `include/tensor/ht_train.h`:176
- Brief: n/a
- Parameters:
  - `other` (HTTrain &&): n/a

#### `HTTrain(const HTTrain &)=delete`
- Source: `include/tensor/ht_train.h`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HTTrain &): n/a

#### `HTTrain clone() const`
- Source: `include/tensor/ht_train.h`:211
- Brief: Deep-copy the entire HT tree.
- Parameters: none

#### `double compressionRatio() const noexcept`
- Source: `include/tensor/ht_train.h`:138
- Brief: Compression ratio: (∏ n_k) / totalParams. > 1 means compressed.
- Parameters: none

#### `std::optional< HTTrain > deserialize(const std::vector< uint8_t > &bytes)`
- Source: `include/tensor/ht_train.h`:168
- Brief: Deserialise from bytes; returns std::nullopt on format error.
- Parameters:
  - `bytes` (const std::vector< uint8_t > &): n/a

#### `HTTrain & operator=(HTTrain &&other) noexcept`
- Source: `include/tensor/ht_train.h`:190
- Brief: n/a
- Parameters:
  - `other` (HTTrain &&): n/a

#### `HTTrain & operator=(const HTTrain &)=delete`
- Source: `include/tensor/ht_train.h`:208
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HTTrain &): n/a

#### `std::size_t order() const noexcept`
- Source: `include/tensor/ht_train.h`:133
- Brief: Number of modes d.
- Parameters: none

#### `std::vector< float > reconstruct() const`
- Source: `include/tensor/ht_train.h`:160
- Brief: Reconstruct the dense tensor (slow; for correctness testing only).
- Parameters: none

#### `std::vector< uint8_t > serialize() const`
- Source: `include/tensor/ht_train.h`:165
- Brief: Serialise to a byte blob for persistent storage.
- Parameters: none

#### `storage::TTTrain toTTTrain() const`
- Source: `include/tensor/ht_train.h`:157
- Brief: Flatten the HT representation to a TT-train (memoized).
- Parameters: none
- Details: On the first call, reconstructs the full dense tensor and re-decomposes it as a TT-train using TensorTrainDecomposer. The result is cached behind a mutex so subsequent calls return the cached value without recomputing. Intended for compatibility with ITensorIndex; not efficient for large tensors on the initial call. Cache is invalidated when the HTTrain is move-assigned. Stub #286 resolved: memoization behind tt_cache_mtx_ / tt_cache_ eliminates repeated O(∏ n_k) reconstruction cost. The long-term removal plan (Q2 2028) is to extend ITensorIndex to support IHierarchicalTuckerIndex directly, removing the round-trip entirely.

#### `std::size_t totalParams() const noexcept`
- Source: `include/tensor/ht_train.h`:136
- Brief: Total float parameters stored in the HT tree.
- Parameters: none

### themis::tensor::HashingStrategy

#### `HashingStrategy(uint8_t bits=64)`
- Source: `include/tensor/compression_strategy.h`:336
- Brief: n/a
- Parameters:
  - `bits` (uint8_t): n/a

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:349
- Brief: Reject hashing through the compression API until a payload contract exists.
- Parameters:
  - `data` (const float *): Dense float input; not read by this unsupported implementation.
  - `dim` (std::size_t): Number of input elements.
  - `mode_sizes` (const std::vector< size_t > &): Tensor shape.
  - `config` (const CompressionConfig &): Compression settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: data Dense float input; not read by this unsupported implementation. dim Number of input elements. mode_sizes Tensor shape. config Compression settings. An unsuccessful result with no payload or compression metrics. Fails regardless of the supplied arguments.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:363
- Brief: Reject TTTrain hashing through the compression API.
- Parameters:
  - `train` (const storage::TTTrain &): Existing TT representation; not modified.
  - `config` (const CompressionConfig &): Compression settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: train Existing TT representation; not modified. config Compression settings. An unsuccessful result with no payload or compression metrics. A fingerprint is not a replacement for the source TT representation. This method fails regardless of the supplied arguments.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:367
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `include/tensor/compression_strategy.h`:338
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

### themis::tensor::HissReshaper

#### `void clearQuanticsFn()`
- Source: `include/tensor/hiss_structural_search.h`:205
- Brief: Remove the custom quantics backend; the built-in path is used again. Thread-safe.
- Parameters: none
- Details: Clear Quantics Fn. Calls: lk().

#### `QTTrain exposeQuantics(const storage::TTTrain &train, const std::vector< std::size_t > &grid_sizes)`
- Source: `include/tensor/hiss_structural_search.h`:242
- Brief: Reinterprets a TT train in a pure-binary quantics-friendly layout.
- Parameters:
  - `train` (const storage::TTTrain &): Input TT train. Must be non-empty.
  - `grid_sizes` (const std::vector< std::size_t > &): Physical dimension sizes for the reshaped view. If empty, train.mode_sizes is used verbatim. Must have the same length as train.mode_sizes and the same element product when non-empty.
- Return: QTTrain in the pure-binary quantics layout.
- Throws:
  - std::invalid_argument: if train is empty, grid_sizes length mismatches train.mode_sizes, or element products differ.
- Details: Reconstructs the dense tensor, pads each physical dimension to the next power-of-two extent with trailing zeros (in flat C-contiguous element order), and decomposes the padded tensor into an all-2 quantics-mode train. The returned QTTrain carries: grid_sizes / padded_grid_sizes — original and padded extents, bit_depths — binary depth per dimension (log₂(padded_grid_sizes[d])), original_element_count — number of valid (non-padding) elements, mapping — QTTMappingDescriptor for lossless physical↔QTT index conversion; use it to distinguish valid payload from zero-padding when round-tripping back to the original dense tensor. Dimensions that are already a power of two are not padded further (grid_sizes[d] == padded_grid_sizes[d]). When a QuanticsFn backend is installed via setQuanticsFn(), the backend is called instead of the built-in path; in that case mapping is the responsibility of the custom backend. train Input TT train. Must be non-empty. grid_sizes Physical dimension sizes for the reshaped view. If empty, train.mode_sizes is used verbatim. Must have the same length as train.mode_sizes and the same element product when non-empty. QTTrain in the pure-binary quantics layout. std::invalid_argument if train is empty, grid_sizes length mismatches train.mode_sizes, or element products differ.

#### `QuanticsFn getQuanticsFn()`
- Source: `include/tensor/hiss_structural_search.h`:208
- Brief: Return the currently installed QuanticsFn (empty if none).
- Parameters: none
- Return: Return value.
- Details: Get Quantics Fn. Return value. Calls: lk().

#### `void setQuanticsFn(QuanticsFn fn)`
- Source: `include/tensor/hiss_structural_search.h`:202
- Brief: Install a custom quantics encode backend.
- Parameters:
  - `fn` (QuanticsFn): Input parameter.
- Details: Set Quantics Fn. Thread-safe. Replaces any previously installed backend. Pass nullptr (or call clearQuanticsFn()) to restore the built-in pure-binary padded-QTT path. fn Input parameter. Calls: lk(), std::move().

### themis::tensor::HissStructuralSearchEngine

#### `TensorNetworkGraph search(const storage::TTTrain &train, const HissConfig &cfg) const`
- Source: `include/tensor/hiss_structural_search.h`:77
- Brief: Builds an optimized TensorNetworkGraph from a TT train.
- Parameters:
  - `train` (const storage::TTTrain &): n/a
  - `cfg` (const HissConfig &): n/a

### themis::tensor::HnswTTBridge

#### `HnswTTBridge(HnswTTConfig config={}, size_t dim=0)`
- Source: `include/tensor/hnsw_tt_bridge.h`:69
- Brief: Construct with configuration.
- Parameters:
  - `config` (HnswTTConfig): Tuning parameters for both layers.
  - `dim` (size_t): Vector dimension (must match all added vectors).
- Details: config Tuning parameters for both layers. dim Vector dimension (must match all added vectors).

#### `bool add(int64_t id, const storage::TTTrain &train) override`
- Source: `include/tensor/hnsw_tt_bridge.h`:74
- Brief: Add.
- Parameters:
  - `id` (int64_t): Input parameter.
  - `train` (const storage::TTTrain &): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. train Input parameter. True when the operation succeeds. Calls: lock(), insert(), extractSketch(), std::move(), size(), empty(), front().

#### `bool addFlat(int64_t id, const float *vector, size_t dim) override`
- Source: `include/tensor/hnsw_tt_bridge.h`:77
- Brief: Add Flat.
- Parameters:
  - `id` (int64_t): Input parameter.
  - `vector` (const float *): Input parameter.
  - `dim` (size_t): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. vector Input parameter. dim Input parameter. True when the operation succeeds. Calls: data(), decompose(), add().

#### `const HnswTTConfig & config() const`
- Source: `include/tensor/hnsw_tt_bridge.h`:117
- Brief: Expose current configuration.
- Parameters: none

#### `std::vector< float > extractSketch(const storage::TTTrain &train) const`
- Source: `include/tensor/hnsw_tt_bridge.h`:125
- Brief: Extract the first-core sketch from a TTTrain for HNSW insertion.
- Parameters:
  - `train` (const storage::TTTrain &): n/a

#### `const storage::TTTrain * get(int64_t id) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:94
- Brief: Retrieve the raw TT-train for an entry.
- Parameters:
  - `id` (int64_t): n/a
- Return: Pointer to internal storage (valid until next mutation). Returns nullptr if not found.
- Details: Pointer to internal storage (valid until next mutation). Returns nullptr if not found.

#### `std::vector< float > getSketch(int64_t id) const`
- Source: `include/tensor/hnsw_tt_bridge.h`:112
- Brief: Return the first-core sketch for a stored vector.
- Parameters:
  - `id` (int64_t): Vector ID.
- Return: Float sketch of dimension min(n_1, sketch_dim), or empty.
- Details: Used by the HNSW layer internally; exposed for testing. id Vector ID. Float sketch of dimension min(n_1, sketch_dim), or empty.

#### `std::optional< float > innerProduct(int64_t id_a, int64_t id_b) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:89
- Brief: Inner product of two stored TT-trains in compressed domain.
- Parameters:
  - `id_a` (int64_t): ID of the first stored vector.
  - `id_b` (int64_t): ID of the second stored vector.
- Return: Inner product value, or std::nullopt if either ID not found.
- Details: Complexity: O(d · r³) (TT-inner-product algorithm, Holtz 2012). id_a ID of the first stored vector. id_b ID of the second stored vector. Inner product value, or std::nullopt if either ID not found.

#### `bool load(const std::string &path) override`
- Source: `include/tensor/hnsw_tt_bridge.h`:97
- Brief: Load.
- Parameters:
  - `path` (const std::string &): Input parameter.
- Return: True when the operation succeeds.
- Details: path Input parameter. True when the operation succeeds. Calls: in(), read(), fail(), std::memcmp(), resize(), data(), extractSketch(), insert().

#### `std::optional< float > norm(int64_t id) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:92
- Brief: Frobenius norm of a stored TT-train, computed without reconstruction.
- Parameters:
  - `id` (int64_t): Vector ID.
- Return: Norm value, or std::nullopt if id not found.
- Details: Uses the identity ‖T‖_F = sqrt(<T,T>_TT) in O(d·r³). id Vector ID. Norm value, or std::nullopt if id not found.

#### `bool remove(int64_t id) override`
- Source: `include/tensor/hnsw_tt_bridge.h`:81
- Brief: Remove.
- Parameters:
  - `id` (int64_t): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. True when the operation succeeds. Calls: lock().

#### `bool save(const std::string &path) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:96
- Brief: Persist the index to a binary file (.ttidx format).
- Parameters:
  - `path` (const std::string &): Destination file; overwritten if it exists.
- Return: true if every byte was written successfully.
- Details: path Destination file; overwritten if it exists. true if every byte was written successfully.

#### `std::vector< TensorSearchResult > search(const storage::TTTrain &query, int k) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:83
- Brief: Approximate k-nearest-neighbour search in the compressed domain.
- Parameters:
  - `query` (const storage::TTTrain &): TT-train of the query vector.
  - `k` (int): Number of results requested.
- Return: Up to k results sorted by ascending distance. Empty when the query is malformed or has mode sizes incompatible with this index.
- Details: Distance computation runs entirely on TT cores: O(d·r²) per candidate. The caller does NOT need to decompress the stored vectors. query TT-train of the query vector. k Number of results requested. Up to k results sorted by ascending distance. Empty when the query is malformed or has mode sizes incompatible with this index.

#### `std::vector< TensorSearchResult > searchFlat(const float *query, size_t dim, int k) const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:86
- Brief: Flat-vector query convenience overload.
- Parameters:
  - `query` (const float *): n/a
  - `dim` (size_t): n/a
  - `k` (int): n/a
- Details: Compresses query internally, then delegates to search(train, k).

#### `size_t size() const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:99
- Brief: n/a
- Parameters: none

#### `TensorIndexStats stats() const override`
- Source: `include/tensor/hnsw_tt_bridge.h`:100
- Brief: n/a
- Parameters: none

#### `float ttCosineSimilarity(const storage::TTTrain &a, const storage::TTTrain &b) const`
- Source: `include/tensor/hnsw_tt_bridge.h`:128
- Brief: TT-domain cosine similarity: <A,B>_TT / (||A||_TT · ||B||_TT).
- Parameters:
  - `a` (const storage::TTTrain &): n/a
  - `b` (const storage::TTTrain &): n/a

#### `float ttInnerProductFromTrains(const storage::TTTrain &A, const storage::TTTrain &B)`
- Source: `include/tensor/hnsw_tt_bridge.h`:135
- Brief: TT inner-product — same sweep as FlatTensorIndex.
- Parameters:
  - `A` (const storage::TTTrain &): Input parameter.
  - `B` (const storage::TTTrain &): Input parameter.
- Return: Return value.
- Details: A Input parameter. B Input parameter. Return value. Calls: size(), T_new(), std::move(), empty().

#### `float ttNormFromTrain(const storage::TTTrain &T)`
- Source: `include/tensor/hnsw_tt_bridge.h`:137
- Brief: Tt Norm From Train.
- Parameters:
  - `T` (const storage::TTTrain &): Input parameter.
- Return: Return value.
- Details: T Input parameter. Return value. Calls: ttInnerProductFromTrains(), std::sqrt().

#### `~HnswTTBridge() override`
- Source: `include/tensor/hnsw_tt_bridge.h`:70
- Brief: n/a
- Parameters: none

### themis::tensor::HnswTTBridge::HnswLayer

#### `HnswLayer(const HnswLayer &)=delete`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:110
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HnswLayer &): n/a

#### `HnswLayer(size_t M=16, size_t ef_construction=200)`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:92
- Brief: n/a
- Parameters:
  - `M` (size_t): n/a
  - `ef_construction` (size_t): n/a

#### `void insert(int64_t id, std::vector< float > sketch)`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:123
- Brief: Insert.
- Parameters:
  - `id` (int64_t): Input parameter.
  - `sketch` (std::vector< float >): Input parameter.
- Details: id Input parameter. sketch Input parameter. Calls: empty(), ensureInit(), size(), resizeIndex(), addPoint(), data(), emplace(), THEMIS_WARN().

#### `HnswLayer & operator=(const HnswLayer &)=delete`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:111
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HnswLayer &): n/a

#### `void remove(int64_t id)`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:152
- Brief: Remove.
- Parameters:
  - `id` (int64_t): Input parameter.
- Details: id Input parameter. Calls: find(), end(), markDelete(), erase().

#### `std::vector< int64_t > search(const std::vector< float > &query, size_t ef) const`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:176
- Brief: n/a
- Parameters:
  - `query` (const std::vector< float > &): n/a
  - `ef` (size_t): n/a

#### `size_t size() const`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:223
- Brief: n/a
- Parameters: none

#### `~HnswLayer()`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:103
- Brief: n/a
- Parameters: none

### themis::tensor::HnswTTBridge::TTStore

#### `const storage::TTTrain * get(int64_t id) const`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:261
- Brief: n/a
- Parameters:
  - `id` (int64_t): n/a

#### `bool insert(int64_t id, storage::TTTrain t)`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:247
- Brief: Insert.
- Parameters:
  - `id` (int64_t): Input parameter.
  - `t` (storage::TTTrain): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. t Input parameter. True when the operation succeeds. Calls: count(), emplace(), std::move().

#### `bool remove(int64_t id)`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:260
- Brief: Remove.
- Parameters:
  - `id` (int64_t): Input parameter.
- Return: True when the operation succeeds.
- Details: id Input parameter. True when the operation succeeds. Calls: erase().

#### `size_t size() const`
- Source: `src/tensor/hnsw_tt_bridge.cpp`:265
- Brief: n/a
- Parameters: none

### themis::tensor::HyperIndexBuilder

#### `void clearBucketAssignmentFn()`
- Source: `include/tensor/hyper_index_builder.h`:187
- Brief: Clear Bucket Assignment Fn.
- Parameters: none
- Details: Calls: lk().

#### `HyperIndexTensor fromSchema(const std::string &tenant_id, const std::vector< ColumnSchema > &schema, const std::vector< TableRow > &rows, const HyperIndexConfig &cfg={})`
- Source: `include/tensor/hyper_index_builder.h`:177
- Brief: Construct a HyperIndexTensor from rows and schema.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `schema` (const std::vector< ColumnSchema > &): Input parameter.
  - `rows` (const std::vector< TableRow > &): Input parameter.
  - `cfg` (const HyperIndexConfig &): Input parameter.
- Return: Return value.
- Throws:
  - std::invalid_argument: if schema has < 2 columns, rows is empty, or FK graph references invalid column indices.
  - std::runtime_error: if FK graph is configured to fail when join-strength statistics are missing.
  - std::invalid_argument: if an error occurs.
  - std::overflow_error: if an error occurs.
  - std::runtime_error: if an error occurs.
- Details: ============================================================================ HyperIndexBuilder::fromSchema ============================================================================ tenant_id Owning tenant (isolation guarantee). schema Column descriptors; length d ≥ 2. rows Data rows (parallel to schema). cfg Build configuration. std::invalid_argument if schema has < 2 columns, rows is empty, or FK graph references invalid column indices. std::runtime_error if FK graph is configured to fail when join-strength statistics are missing. Default path uses built-in numeric/category/bool bucketisation. If cfg.fk_graph.edges is non-empty, FK join-signal propagation is applied with cycle-protected graph traversal before counting. For FK-aware/custom assignment, install BucketAssignmentFn. tenant_id Identifier of the tenant. schema Input parameter. rows Input parameter. cfg Input parameter. Return value. std::invalid_argument if an error occurs. std::overflow_error if an error occurs. std::runtime_error if an error occurs. Calls: size(), std::to_string(), empty(), shape(), max(), count_tensor(), buildNumericThresholds(), buildCategoryOrders().

#### `BucketAssignmentFn getBucketAssignmentFn()`
- Source: `include/tensor/hyper_index_builder.h`:188
- Brief: Get Bucket Assignment Fn.
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: lk().

#### `void setBucketAssignmentFn(BucketAssignmentFn fn)`
- Source: `include/tensor/hyper_index_builder.h`:186
- Brief: Thread-safe bridge management for custom bucket assignment.
- Parameters:
  - `fn` (BucketAssignmentFn): Input parameter.
- Details: Set Bucket Assignment Fn. fn Input parameter. Calls: lk(), std::move().

### themis::tensor::HyperIndexTensor

#### `double contract(const std::vector< std::pair< std::size_t, std::size_t > > &pinned_modes) const`
- Source: `include/tensor/hyper_index_builder.h`:77
- Brief: Contract over a subset of modes to obtain a marginal distribution.
- Parameters:
  - `pinned_modes` (const std::vector< std::pair< std::size_t, std::size_t > > &): n/a
- Details: pinned_modes[k] = b means mode k is pinned to bucket b. Modes not in pinned_modes are summed out. Returns the scalar count estimate.

### themis::tensor::ICompressionStrategy

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const =0`
- Source: `include/tensor/compression_strategy.h`:126
- Brief: Compress a candidate represented as a flat vector.
- Parameters:
  - `data` (const float *): Flat vector data (dim elements of float).
  - `dim` (std::size_t): Vector dimension.
  - `mode_sizes` (const std::vector< size_t > &): Tensor mode sizes (for reshape operations).
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Compression result with success flag and metrics.
- Details: data Flat vector data (dim elements of float). dim Vector dimension. mode_sizes Tensor mode sizes (for reshape operations). config Compression configuration parameters. Compression result with success flag and metrics.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const =0`
- Source: `include/tensor/compression_strategy.h`:139
- Brief: Compress a Tensor-Train representation.
- Parameters:
  - `train` (const storage::TTTrain &): TT-format candidate.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Compression result.
- Details: train TT-format candidate. config Compression configuration parameters. Compression result.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const =0`
- Source: `include/tensor/compression_strategy.h`:151
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept=0`
- Source: `include/tensor/compression_strategy.h`:115
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

#### `~ICompressionStrategy()=default`
- Source: `include/tensor/compression_strategy.h`:109
- Brief: n/a
- Parameters: none

### themis::tensor::IDreamPromotionTarget

#### `bool activatePilot(const std::string &run_id, const std::string &checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:73
- Brief: Activates the already checkpointed pilot state.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `bool createRollbackCheckpoint(const std::string &run_id, const std::string &manifest_ref, std::string *checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:54
- Brief: Persists the pre-activation state and returns its durable reference.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `manifest_ref` (const std::string &): n/a
  - `checkpoint_ref` (std::string *): n/a
  - `error` (std::string *): n/a

#### `bool rollbackPilot(const std::string &run_id, const std::string &checkpoint_ref, const std::string &reason, DreamRollbackEvidence *evidence, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:83
- Brief: Restores the checkpoint and emits quarantine and manifest evidence atomically.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `reason` (const std::string &): n/a
  - `evidence` (DreamRollbackEvidence *): n/a
  - `error` (std::string *): n/a
- Details: Implementations must leave the pilot restored, or leave it unchanged if any part of the operation cannot be committed.

#### `bool transferToPilot(const std::string &run_id, const std::vector< std::string > &candidate_ids, const std::string &manifest_ref, const std::string &checkpoint_ref, std::string *error)=0`
- Source: `include/tensor/dream_promotion_controller.h`:63
- Brief: Atomically transfers candidates into the controlled pilot staging boundary.
- Parameters:
  - `run_id` (const std::string &): n/a
  - `candidate_ids` (const std::vector< std::string > &): n/a
  - `manifest_ref` (const std::string &): n/a
  - `checkpoint_ref` (const std::string &): n/a
  - `error` (std::string *): n/a

#### `~IDreamPromotionTarget()=default`
- Source: `include/tensor/dream_promotion_controller.h`:49
- Brief: n/a
- Parameters: none

### themis::tensor::IHierarchicalTuckerIndex

#### `void add(const std::string &id, HTTrain train)=0`
- Source: `include/tensor/ht_index.h`:58
- Brief: Add an HT tensor to the index.
- Parameters:
  - `id` (const std::string &): Unique string identifier. Replaces any existing entry with the same id.
  - `train` (HTTrain): HT representation of the tensor to add.
- Details: id Unique string identifier. Replaces any existing entry with the same id. train HT representation of the tensor to add.

#### `bool deserialize(const std::vector< uint8_t > &bytes)=0`
- Source: `include/tensor/ht_index.h`:92
- Brief: Deserialise in-place from bytes.
- Parameters:
  - `bytes` (const std::vector< uint8_t > &): n/a
- Return: true on success; false on format error.
- Details: true on success; false on format error.

#### `bool remove(const std::string &id)=0`
- Source: `include/tensor/ht_index.h`:64
- Brief: Remove an entry from the index.
- Parameters:
  - `id` (const std::string &): n/a
- Return: true if the entry existed and was removed; false otherwise.
- Details: true if the entry existed and was removed; false otherwise.

#### `std::vector< HTSearchResult > search(const HTTrain &query, std::size_t k) const =0`
- Source: `include/tensor/ht_index.h`:76
- Brief: k-nearest-neighbour search by cosine similarity.
- Parameters:
  - `query` (const HTTrain &): HTTrain encoding the query tensor.
  - `k` (std::size_t): Maximum number of results.
- Return: Up to k results in descending similarity order.
- Details: query HTTrain encoding the query tensor. k Maximum number of results. Up to k results in descending similarity order.

#### `std::vector< uint8_t > serialize() const =0`
- Source: `include/tensor/ht_index.h`:86
- Brief: Serialise the full index to a byte blob.
- Parameters: none

#### `std::size_t size() const =0`
- Source: `include/tensor/ht_index.h`:79
- Brief: Number of tensors currently stored.
- Parameters: none

#### `~IHierarchicalTuckerIndex()=default`
- Source: `include/tensor/ht_index.h`:47
- Brief: n/a
- Parameters: none

### themis::tensor::IImageEncoder

#### `std::string_view description() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:158
- Brief: Human-readable description for logging and diagnostics.
- Parameters: none
- Return: A stable, non-null string view (e.g. "ViT-B/16 patch encoder").
- Details: A stable, non-null string view (e.g. "ViT-B/16 patch encoder").

#### `storage::TTTrain encode(const std::vector< float > &pixels, std::size_t h, std::size_t w, std::size_t c, const UTRConfig &cfg) const =0`
- Source: `include/tensor/encoder_interface.h`:136
- Brief: Encode an HWC image into a TT-train.
- Parameters:
  - `pixels` (const std::vector< float > &): Flat HWC float buffer (length = h × w × c, raw not pre-normalised).
  - `h` (std::size_t): Image height in pixels (> 0).
  - `w` (std::size_t): Image width in pixels (> 0).
  - `c` (std::size_t): Number of channels (> 0).
  - `cfg` (const UTRConfig &): UTR configuration (eps, max_rank, etc.)
- Return: A non-empty TTTrain encoding the image.
- Throws:
  - std::runtime_error: if the encoder is unavailable or fails to produce a valid output.
  - std::invalid_argument: if h, w, or c is 0, or pixels.size() != h * w * c.
- Details: pixels Flat HWC float buffer (length = h × w × c, raw not pre-normalised). h Image height in pixels (> 0). w Image width in pixels (> 0). c Number of channels (> 0). cfg UTR configuration (eps, max_rank, etc.) A non-empty TTTrain encoding the image. std::runtime_error if the encoder is unavailable or fails to produce a valid output. std::invalid_argument if h, w, or c is 0, or pixels.size() != h * w * c.

#### `bool isAvailable() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:146
- Brief: Returns true when the encoder is ready to accept requests.
- Parameters: none
- Details: A false return causes UTRConverter::fromImage() to fall back to the next lower-tier encoder without throwing.

#### `EncoderQuality quality() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:151
- Brief: Returns the semantic quality tier of this encoder.
- Parameters: none

#### `~IImageEncoder()=default`
- Source: `include/tensor/encoder_interface.h`:117
- Brief: n/a
- Parameters: none

### themis::tensor::IPrioritizationStrategy

#### `std::string name() const noexcept=0`
- Source: `include/tensor/tensor_routing_strategy.h`:94
- Brief: Get the name of this prioritization strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `std::vector< float > prioritize(const std::vector< const BaseTensorSummary * > &summaries) const =0`
- Source: `include/tensor/tensor_routing_strategy.h`:102
- Brief: Compute priority scores for candidates.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to prioritize.
- Return: Vector of priority scores (0.0-1.0), same length as summaries.
- Details: summaries Vector of tensor summaries to prioritize. Vector of priority scores (0.0-1.0), same length as summaries.

#### `bool sort(std::vector< BaseTensorSummary > &summaries) const =0`
- Source: `include/tensor/tensor_routing_strategy.h`:111
- Brief: Sort summaries by priority (highest first).
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Vector of summaries to sort (modified in-place).
- Return: true if sorting was successful.
- Details: summaries Vector of summaries to sort (modified in-place). true if sorting was successful.

#### `~IPrioritizationStrategy()=default`
- Source: `include/tensor/tensor_routing_strategy.h`:88
- Brief: n/a
- Parameters: none

### themis::tensor::IRedundancyDetector

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept=0`
- Source: `include/tensor/tensor_redundancy_detection.h`:101
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold)=0`
- Source: `include/tensor/tensor_redundancy_detection.h`:89
- Brief: Remove redundant candidates, keeping the highest-ranked one.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Vector of summaries (modified in-place).
  - `threshold` (float): Similarity threshold for considering items redundant.
- Return: Indices of removed redundant items.
- Details: summaries Vector of summaries (modified in-place). threshold Similarity threshold for considering items redundant. Indices of removed redundant items.

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const =0`
- Source: `include/tensor/tensor_redundancy_detection.h`:78
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string name() const noexcept=0`
- Source: `include/tensor/tensor_redundancy_detection.h`:68
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `~IRedundancyDetector()=default`
- Source: `include/tensor/tensor_redundancy_detection.h`:62
- Brief: n/a
- Parameters: none

### themis::tensor::IRoutingStrategy

#### `std::string name() const noexcept=0`
- Source: `include/tensor/tensor_routing_strategy.h`:216
- Brief: Get the name of this routing strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `RoutingDecision route(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) const =0`
- Source: `include/tensor/tensor_routing_strategy.h`:227
- Brief: Make a routing decision for tensor-layer results.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries produced by compression.
  - `candidate_count` (std::size_t): Total candidates before compression.
  - `compression_ratio` (float): Achieved compression ratio.
  - `query_context` (const index::AnnQueryContext &): Original ANN query context.
- Return: Routing decision specifying where to forward results.
- Details: summaries Tensor summaries produced by compression. candidate_count Total candidates before compression. compression_ratio Achieved compression ratio. query_context Original ANN query context. Routing decision specifying where to forward results.

#### `bool shouldRetryOnFailure(const std::string &reason, int attempt_count, int max_attempts) const noexcept=0`
- Source: `include/tensor/tensor_routing_strategy.h`:241
- Brief: Evaluate whether to retry on routing failure.
- Parameters:
  - `reason` (const std::string &): Failure reason from primary path.
  - `attempt_count` (int): Number of retry attempts so far.
  - `max_attempts` (int): Maximum allowed retry attempts.
- Return: true if should retry with fallback strategy.
- Details: reason Failure reason from primary path. attempt_count Number of retry attempts so far. max_attempts Maximum allowed retry attempts. true if should retry with fallback strategy.

#### `~IRoutingStrategy()=default`
- Source: `include/tensor/tensor_routing_strategy.h`:210
- Brief: n/a
- Parameters: none

### themis::tensor::ITensorIndex

#### `bool add(int64_t id, const storage::TTTrain &train)=0`
- Source: `include/tensor/tensor_index.h`:75
- Brief: Add a vector stored as a Tensor-Train to the index.
- Parameters:
  - `id` (int64_t): User-assigned identifier (must be unique).
  - `train` (const storage::TTTrain &): TT-compressed representation produced by TensorTrainDecomposer.
- Return: true on success; false if id already exists, the train violates TT shape/rank invariants, or its mode sizes differ from this index.
- Details: id User-assigned identifier (must be unique). train TT-compressed representation produced by TensorTrainDecomposer. true on success; false if id already exists, the train violates TT shape/rank invariants, or its mode sizes differ from this index.

#### `bool addFlat(int64_t id, const float *vector, size_t dim)=0`
- Source: `include/tensor/tensor_index.h`:90
- Brief: Add a flat float vector by compressing it internally.
- Parameters:
  - `id` (int64_t): User-assigned identifier.
  - `vector` (const float *): Pointer to dim float values.
  - `dim` (size_t): Vector dimension.
- Return: true on success.
- Details: Convenience overload — calls TensorTrainDecomposer::decompose() with the index's default rank / epsilon settings before delegating to add(id, train). id User-assigned identifier. vector Pointer to dim float values. dim Vector dimension. true on success.

#### `const storage::TTTrain * get(int64_t id) const =0`
- Source: `include/tensor/tensor_index.h`:154
- Brief: Retrieve the raw TT-train for an entry.
- Parameters:
  - `id` (int64_t): n/a
- Return: Pointer to internal storage (valid until next mutation). Returns nullptr if not found.
- Details: Pointer to internal storage (valid until next mutation). Returns nullptr if not found.

#### `std::optional< float > innerProduct(int64_t id_a, int64_t id_b) const =0`
- Source: `include/tensor/tensor_index.h`:135
- Brief: Inner product of two stored TT-trains in compressed domain.
- Parameters:
  - `id_a` (int64_t): ID of the first stored vector.
  - `id_b` (int64_t): ID of the second stored vector.
- Return: Inner product value, or std::nullopt if either ID not found.
- Details: Complexity: O(d · r³) (TT-inner-product algorithm, Holtz 2012). id_a ID of the first stored vector. id_b ID of the second stored vector. Inner product value, or std::nullopt if either ID not found.

#### `bool load(const std::string &path)=0`
- Source: `include/tensor/tensor_index.h`:186
- Brief: Replace the index contents with a previously persisted file.
- Parameters:
  - `path` (const std::string &): Source file written by save().
- Return: true on success. On any failure (missing file, bad magic or version, truncation, structural violation, allocation failure) returns false and leaves the current contents unchanged.
- Details: The file is treated as untrusted input: entry/core counts are bounded by the remaining file size, mode count must equal core count, each core's mode size must match its declared mode size, all entries must share one mode shape, every core must satisfy data.size() == r_left * n * r_right, the rank chain must be consistent (first r_left == 1, r_right[k] == r_left[k+1], last r_right == 1), and IDs must be unique. path Source file written by save(). true on success. On any failure (missing file, bad magic or version, truncation, structural violation, allocation failure) returns false and leaves the current contents unchanged. Files persisted with incomplete or inconsistent mode metadata are rejected and must be rebuilt from their source vectors.

#### `std::optional< float > norm(int64_t id) const =0`
- Source: `include/tensor/tensor_index.h`:146
- Brief: Frobenius norm of a stored TT-train, computed without reconstruction.
- Parameters:
  - `id` (int64_t): Vector ID.
- Return: Norm value, or std::nullopt if id not found.
- Details: Uses the identity ‖T‖_F = sqrt(<T,T>_TT) in O(d·r³). id Vector ID. Norm value, or std::nullopt if id not found.

#### `bool remove(int64_t id)=0`
- Source: `include/tensor/tensor_index.h`:97
- Brief: Remove a vector by id. Returns false if not found.
- Parameters:
  - `id` (int64_t): n/a

#### `bool save(const std::string &path) const =0`
- Source: `include/tensor/tensor_index.h`:166
- Brief: Persist the index to a binary file (.ttidx format).
- Parameters:
  - `path` (const std::string &): Destination file; overwritten if it exists.
- Return: true if every byte was written successfully.
- Details: path Destination file; overwritten if it exists. true if every byte was written successfully.

#### `std::vector< TensorSearchResult > search(const storage::TTTrain &query, int k) const =0`
- Source: `include/tensor/tensor_index.h`:115
- Brief: Approximate k-nearest-neighbour search in the compressed domain.
- Parameters:
  - `query` (const storage::TTTrain &): TT-train of the query vector.
  - `k` (int): Number of results requested.
- Return: Up to k results sorted by ascending distance. Empty when the query is malformed or has mode sizes incompatible with this index.
- Details: Distance computation runs entirely on TT cores: O(d·r²) per candidate. The caller does NOT need to decompress the stored vectors. query TT-train of the query vector. k Number of results requested. Up to k results sorted by ascending distance. Empty when the query is malformed or has mode sizes incompatible with this index.

#### `std::vector< TensorSearchResult > searchFlat(const float *query, size_t dim, int k) const =0`
- Source: `include/tensor/tensor_index.h`:123
- Brief: Flat-vector query convenience overload.
- Parameters:
  - `query` (const float *): n/a
  - `dim` (size_t): n/a
  - `k` (int): n/a
- Details: Compresses query internally, then delegates to search(train, k).

#### `size_t size() const =0`
- Source: `include/tensor/tensor_index.h`:192
- Brief: n/a
- Parameters: none

#### `TensorIndexStats stats() const =0`
- Source: `include/tensor/tensor_index.h`:193
- Brief: n/a
- Parameters: none

#### `~ITensorIndex()=default`
- Source: `include/tensor/tensor_index.h`:61
- Brief: n/a
- Parameters: none

### themis::tensor::ITextEncoder

#### `std::string_view description() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:96
- Brief: Human-readable description for logging and diagnostics.
- Parameters: none
- Return: A stable, non-null string view (e.g. "BERT-base quantised Q4_0").
- Details: A stable, non-null string view (e.g. "BERT-base quantised Q4_0").

#### `std::vector< float > encode(const std::string &segment, std::size_t embed_dim) const =0`
- Source: `include/tensor/encoder_interface.h`:76
- Brief: Encode a UTF-8 text segment into a dense float vector.
- Parameters:
  - `segment` (const std::string &): UTF-8 encoded text segment (non-empty).
  - `embed_dim` (std::size_t): Required output dimensionality (> 0).
- Return: Float vector of exactly embed_dim elements.
- Throws:
  - std::runtime_error: if the encoder is unavailable, the segment cannot be processed, or the implementation produces a vector of the wrong size.
  - std::invalid_argument: if embed_dim is 0 or segment is empty.
- Details: segment UTF-8 encoded text segment (non-empty). embed_dim Required output dimensionality (> 0). Float vector of exactly embed_dim elements. std::runtime_error if the encoder is unavailable, the segment cannot be processed, or the implementation produces a vector of the wrong size. std::invalid_argument if embed_dim is 0 or segment is empty.

#### `bool isAvailable() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:84
- Brief: Returns true when the encoder is ready to accept requests.
- Parameters: none
- Details: A false return causes UTRConverter::fromDocument() to fall back to the next lower-tier encoder without throwing.

#### `EncoderQuality quality() const noexcept=0`
- Source: `include/tensor/encoder_interface.h`:89
- Brief: Returns the semantic quality tier of this encoder.
- Parameters: none

#### `~ITextEncoder()=default`
- Source: `include/tensor/encoder_interface.h`:61
- Brief: n/a
- Parameters: none

### themis::tensor::IndexHandle

#### `std::string key() const`
- Source: `include/tensor/tensor_index_manager.h`:47
- Brief: Return an unambiguous registry key for this index scope.
- Parameters: none
- Return: Length-prefixed tenant, collection, and field identity.
- Details: Length-prefixed tenant, collection, and field identity.

### themis::tensor::MetadataBasedDetector

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:229
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold) override`
- Source: `include/tensor/tensor_redundancy_detection.h`:225
- Brief: Deduplicate.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Input/output parameter.
  - `threshold` (float): Input parameter.
- Return: Return value.
- Details: summaries Input/output parameter. threshold Input parameter. Return value. Calls: size(), push_back(), std::sort(), rbegin(), rend(), erase(), begin().

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const override`
- Source: `include/tensor/tensor_redundancy_detection.h`:221
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:219
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

### themis::tensor::PersistentTensorFingerprintGraph

#### `PersistentTensorFingerprintGraph(std::shared_ptr< TensorFingerprintGraph > graph, std::shared_ptr< storage::ITensorStorageBackend > backend, std::string tenant_id, std::string domain)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:32
- Brief: n/a
- Parameters:
  - `graph` (std::shared_ptr< TensorFingerprintGraph >): n/a
  - `backend` (std::shared_ptr< storage::ITensorStorageBackend >): n/a
  - `tenant_id` (std::string): n/a
  - `domain` (std::string): n/a

#### `bool addAdapter(const std::string &adapter_key, const storage::TTTrain &train, const std::string &base_model_id)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:60
- Brief: Persist an adapter and update the graph.
- Parameters:
  - `adapter_key` (const std::string &): Input parameter.
  - `train` (const storage::TTTrain &): Input parameter.
  - `base_model_id` (const std::string &): Identifier of the base model.
- Return: True when the entry is written or retained as a replayable operation; false on invalid input, a conflicting namespace, or failure before the operation is accepted.
- Details: Add Adapter. adapter_key Non-empty graph key, owned by this tenant and domain. train Adapter tensor train. base_model_id Adapter model identifier. True when the entry is written or retained as a replayable operation; false on invalid input, a conflicting namespace, or failure before the operation is accepted. adapter_key Input parameter. train Input parameter. base_model_id Identifier of the base model. True when the operation succeeds. Calls: empty(), serialize(), writeEntry(), removeAdapter().

#### `void appendBytes(std::vector< uint8_t > &out, const std::vector< uint8_t > &v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:116
- Brief: Append Bytes.
- Parameters:
  - `out` (std::vector< uint8_t > &): Input/output parameter.
  - `v` (const std::vector< uint8_t > &): Input parameter.
- Details: out Input/output parameter. v Input parameter. Calls: appendU32(), size(), insert(), end(), begin().

#### `void appendString(std::vector< uint8_t > &out, const std::string &v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:114
- Brief: Append String.
- Parameters:
  - `out` (std::vector< uint8_t > &): Input/output parameter.
  - `v` (const std::string &): Input parameter.
- Details: out Input/output parameter. v Input parameter. Calls: appendU32(), size(), insert(), end(), begin().

#### `void appendU32(std::vector< uint8_t > &out, uint32_t v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:112
- Brief: Append U32.
- Parameters:
  - `out` (std::vector< uint8_t > &): Input/output parameter.
  - `v` (uint32_t): Input parameter.
- Details: out Input/output parameter. v Input parameter. Calls: push_back().

#### `bool deleteEntry(const std::string &adapter_key)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:91
- Brief: Delete Entry.
- Parameters:
  - `adapter_key` (const std::string &): Input parameter.
- Return: True when the operation succeeds.
- Details: adapter_key Input parameter. True when the operation succeeds. Calls: entryKeyFor(), writeWithJournal().

#### `std::optional< PersistedEntry > deserializeEntry(const std::vector< uint8_t > &bytes)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:102
- Brief: n/a
- Parameters:
  - `bytes` (const std::vector< uint8_t > &): n/a

#### `bool deserializeJournalRecord(const std::vector< uint8_t > &bytes, JournalOp &op, std::string &target_key, std::vector< uint8_t > &payload)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:107
- Brief: Deserialize Journal Record.
- Parameters:
  - `bytes` (const std::vector< uint8_t > &): Input parameter.
  - `op` (JournalOp &): Input/output parameter.
  - `target_key` (std::string &): Input/output parameter.
  - `payload` (std::vector< uint8_t > &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: bytes Input parameter. op Input/output parameter. target_key Input/output parameter. payload Input/output parameter. True when the operation succeeds. Calls: readU32(), size(), readString(), readBytes().

#### `std::string entryKeyFor(const std::string &adapter_key) const`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:87
- Brief: n/a
- Parameters:
  - `adapter_key` (const std::string &): n/a

#### `bool entryMatchesKey(const PersistedEntry &entry, const std::string &key) const`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:93
- Brief: n/a
- Parameters:
  - `entry` (const PersistedEntry &): n/a
  - `key` (const std::string &): n/a

#### `std::string entryPrefix() const`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:86
- Brief: n/a
- Parameters: none

#### `std::shared_ptr< TensorFingerprintGraph > graph() const noexcept`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:73
- Brief: n/a
- Parameters: none

#### `std::string journalPrefix() const`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:88
- Brief: n/a
- Parameters: none

#### `bool readBytes(const std::vector< uint8_t > &in, std::size_t &off, std::vector< uint8_t > &v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:117
- Brief: Read Bytes.
- Parameters:
  - `in` (const std::vector< uint8_t > &): Input parameter.
  - `off` (std::size_t &): Input/output parameter.
  - `v` (std::vector< uint8_t > &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: in Input parameter. off Input/output parameter. v Input/output parameter. True when the operation succeeds. Calls: readU32(), size(), assign(), begin().

#### `std::optional< PersistedEntry > readEntry(const std::string &key) const`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:92
- Brief: n/a
- Parameters:
  - `key` (const std::string &): n/a

#### `bool readString(const std::vector< uint8_t > &in, std::size_t &off, std::string &v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:115
- Brief: Read String.
- Parameters:
  - `in` (const std::vector< uint8_t > &): Input parameter.
  - `off` (std::size_t &): Input/output parameter.
  - `v` (std::string &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: in Input parameter. off Input/output parameter. v Input/output parameter. True when the operation succeeds. Calls: readU32(), size(), assign(), data().

#### `bool readU32(const std::vector< uint8_t > &in, std::size_t &off, uint32_t &v)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:113
- Brief: Read U32.
- Parameters:
  - `in` (const std::vector< uint8_t > &): Input parameter.
  - `off` (std::size_t &): Input/output parameter.
  - `v` (uint32_t &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: in Input parameter. off Input/output parameter. v Input/output parameter. True when the operation succeeds. Calls: size().

#### `bool recoverJournal()`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:99
- Brief: Recover Journal.
- Parameters: none
- Return: True when the operation succeeds.
- Details: True when the operation succeeds. Calls: listKeys(), journalPrefix(), get(), deserializeJournalRecord(), put(), deleteIfPresent(), del().

#### `bool rehydrate()`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:49
- Brief: Recover the journal and replace this tenant/domain's graph entries.
- Parameters: none
- Return: False for invalid, out-of-scope, or ambiguous journal/entry records or failed writes; unrelated tenant/domain graph entries are preserved.
- Throws:
  - std::runtime_error: when a backend reports a read or scan failure.
- Details: Rehydrate. False for invalid, out-of-scope, or ambiguous journal/entry records or failed writes; unrelated tenant/domain graph entries are preserved. std::runtime_error when a backend reports a read or scan failure. Readers see either the previous or recovered graph contents. Callers must exclude concurrent graph and backend mutations throughout recovery. All journal records are validated before replay; replay may still modify the backend before a later write or cleanup failure leaves recovery incomplete. True when the operation succeeds. Calls: recoverJournal(), adapterKeys(), removeAdapter(), listKeys(), entryPrefix(), readEntry(), storage::TTTrain::deserialize(), addAdapter().

#### `bool removeAdapter(const std::string &adapter_key)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:71
- Brief: Remove an adapter belonging to this tenant and domain.
- Parameters:
  - `adapter_key` (const std::string &): Input parameter.
- Return: True when removal is written or retained as a replayable operation; false if absent, conflicting, or the operation cannot be accepted.
- Details: Remove Adapter. adapter_key Non-empty graph key. True when removal is written or retained as a replayable operation; false if absent, conflicting, or the operation cannot be accepted. adapter_key Input parameter. True when the operation succeeds. Calls: empty(), entry(), deleteEntry(), addAdapter().

#### `std::vector< uint8_t > serializeEntry(const PersistedEntry &entry)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:101
- Brief: n/a
- Parameters:
  - `entry` (const PersistedEntry &): n/a

#### `std::vector< uint8_t > serializeJournalRecord(JournalOp op, const std::string &target_key, const std::vector< uint8_t > &payload)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:104
- Brief: n/a
- Parameters:
  - `op` (JournalOp): n/a
  - `target_key` (const std::string &): n/a
  - `payload` (const std::vector< uint8_t > &): n/a

#### `bool writeEntry(const PersistedEntry &entry)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:90
- Brief: Write Entry.
- Parameters:
  - `entry` (const PersistedEntry &): Input parameter.
- Return: True when the operation succeeds.
- Details: entry Input parameter. True when the operation succeeds. Calls: entryKeyFor(), writeWithJournal(), serializeEntry().

#### `bool writeWithJournal(JournalOp op, const std::string &target_key, const std::vector< uint8_t > &payload)`
- Source: `include/tensor/persistent_tensor_fingerprint_graph.h`:96
- Brief: Write With Journal.
- Parameters:
  - `op` (JournalOp): Input parameter.
  - `target_key` (const std::string &): Input parameter.
  - `payload` (const std::vector< uint8_t > &): Input parameter.
- Return: True when the operation succeeds.
- Details: op Input parameter. target_key Input parameter. payload Input parameter. True when the operation succeeds. Calls: journalPrefix(), serializeJournalRecord(), put(), deleteIfPresent(), del().

### themis::tensor::QTTMappingDescriptor

#### `std::size_t physicalToQTT(std::size_t physical_idx) const`
- Source: `include/tensor/hiss_structural_search.h`:127
- Brief: Convert a flat physical index to a flat QTT index.
- Parameters:
  - `physical_idx` (std::size_t): Flat index into the unpadded tensor. Must satisfy physical_idx < product(grid_sizes).
- Return: Flat QTT index into the quantics-mode tensor.
- Throws:
  - std::out_of_range: if physical_idx >= product(grid_sizes).
  - std::invalid_argument: if the descriptor is empty or inconsistent.
- Details: Interprets physical_idx as a C-contiguous (row-major) flat index into a tensor of shape grid_sizes, extracts the per-dimension indices, and encodes each dimension's index into bit_depths[d] binary QTT modes (MSB first), yielding a flat C-contiguous index into the all-2 quantics-mode tensor. physical_idx Flat index into the unpadded tensor. Must satisfy physical_idx < product(grid_sizes). Flat QTT index into the quantics-mode tensor. std::out_of_range if physical_idx >= product(grid_sizes). std::invalid_argument if the descriptor is empty or inconsistent.

#### `std::optional< std::size_t > qttToPhysical(std::size_t qtt_idx) const`
- Source: `include/tensor/hiss_structural_search.h`:145
- Brief: Convert a flat QTT index to a flat physical index.
- Parameters:
  - `qtt_idx` (std::size_t): Flat index into the quantics-mode tensor. Must satisfy qtt_idx < product(padded_grid_sizes).
- Return: The corresponding flat physical index in the unpadded tensor, or std::nullopt when qtt_idx addresses a zero-padded element (any reconstructed per-dimension index ≥ grid_sizes[d]).
- Throws:
  - std::out_of_range: if qtt_idx >= product(padded_grid_sizes).
  - std::invalid_argument: if the descriptor is empty or inconsistent.
- Details: Interprets qtt_idx as a C-contiguous (row-major) flat index into the all-2 quantics-mode tensor, reconstructs the per-dimension indices from the packed bit sequence (MSB first per dimension), and maps them back to a flat physical index in the original unpadded tensor. qtt_idx Flat index into the quantics-mode tensor. Must satisfy qtt_idx < product(padded_grid_sizes). The corresponding flat physical index in the unpadded tensor, or std::nullopt when qtt_idx addresses a zero-padded element (any reconstructed per-dimension index ≥ grid_sizes[d]). std::out_of_range if qtt_idx >= product(padded_grid_sizes). std::invalid_argument if the descriptor is empty or inconsistent.

### themis::tensor::QTTrain

#### `storage::TTTrain toTTTrain() const`
- Source: `include/tensor/hiss_structural_search.h`:169
- Brief: n/a
- Parameters: none

### themis::tensor::QualityBasedRouting

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:265
- Brief: Get the name of this routing strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `RoutingDecision route(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:267
- Brief: Make a routing decision for tensor-layer results.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries produced by compression.
  - `candidate_count` (std::size_t): Total candidates before compression.
  - `compression_ratio` (float): Achieved compression ratio.
  - `query_context` (const index::AnnQueryContext &): Original ANN query context.
- Return: Routing decision specifying where to forward results.
- Details: summaries Tensor summaries produced by compression. candidate_count Total candidates before compression. compression_ratio Achieved compression ratio. query_context Original ANN query context. Routing decision specifying where to forward results.

#### `bool shouldRetryOnFailure(const std::string &reason, int attempt_count, int max_attempts) const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:273
- Brief: Evaluate whether to retry on routing failure.
- Parameters:
  - `reason` (const std::string &): Failure reason from primary path.
  - `attempt_count` (int): Number of retry attempts so far.
  - `max_attempts` (int): Maximum allowed retry attempts.
- Return: true if should retry with fallback strategy.
- Details: reason Failure reason from primary path. attempt_count Number of retry attempts so far. max_attempts Maximum allowed retry attempts. true if should retry with fallback strategy.

### themis::tensor::QuantizationStrategy

#### `QuantizationStrategy(uint8_t bits=8)`
- Source: `include/tensor/compression_strategy.h`:228
- Brief: n/a
- Parameters:
  - `bits` (uint8_t): n/a

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:241
- Brief: Reject dense quantization until a payload encoder is available.
- Parameters:
  - `data` (const float *): Dense float input; not read by this unsupported implementation.
  - `dim` (std::size_t): Number of input elements.
  - `mode_sizes` (const std::vector< size_t > &): Tensor shape.
  - `config` (const CompressionConfig &): Quantization settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: data Dense float input; not read by this unsupported implementation. dim Number of input elements. mode_sizes Tensor shape. config Quantization settings. An unsuccessful result with no payload or compression metrics. Fails regardless of the supplied arguments.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:254
- Brief: Reject TTTrain quantization until a payload format is available.
- Parameters:
  - `train` (const storage::TTTrain &): Existing TT representation; not modified.
  - `config` (const CompressionConfig &): Quantization settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: train Existing TT representation; not modified. config Quantization settings. An unsuccessful result with no payload or compression metrics. Fails regardless of the supplied arguments.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:258
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `include/tensor/compression_strategy.h`:230
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

### themis::tensor::RankBasedPrioritization

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:164
- Brief: Get the name of this prioritization strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `std::vector< float > prioritize(const std::vector< const BaseTensorSummary * > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:166
- Brief: Compute priority scores for candidates.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to prioritize.
- Return: Vector of priority scores (0.0-1.0), same length as summaries.
- Details: summaries Vector of tensor summaries to prioritize. Vector of priority scores (0.0-1.0), same length as summaries.

#### `bool sort(std::vector< BaseTensorSummary > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:169
- Brief: Sort summaries by priority (highest first).
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Vector of summaries to sort (modified in-place).
- Return: true if sorting was successful.
- Details: summaries Vector of summaries to sort (modified in-place). true if sorting was successful.

### themis::tensor::RedundancyFactory

#### `std::unique_ptr< IRedundancyDetector > create(const std::string &strategy_name)`
- Source: `include/tensor/tensor_redundancy_detection.h`:299
- Brief: Create a redundancy detector by name.
- Parameters:
  - `strategy_name` (const std::string &): Name of the strategy.
- Return: Pointer to detector, or nullptr if name not recognized.
- Details: Create. strategy_name Strategy name (e.g., "SIMILARITY_BASED", "CONTENT_HASH"). Pointer to detector, or nullptr if name not recognized. strategy_name Name of the strategy. Return value. Implements create without additional internal calls.

#### `std::unique_ptr< CompositeDetector > createDefaultComposite()`
- Source: `include/tensor/tensor_redundancy_detection.h`:307
- Brief: Create a composite detector with recommended default strategies.
- Parameters: none
- Return: CompositeDetector with built-in strategies and weights.
- Details: Create Default Composite. CompositeDetector with built-in strategies and weights. Return value. Calls: addDetector().

### themis::tensor::ResilienceMonitor

#### `std::string getHealthStatus() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:499
- Brief: Get a human-readable health status.
- Parameters: none
- Return: Status string with metrics summary.
- Details: Status string with metrics summary.

#### `ResilienceMetrics getMetrics() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:467
- Brief: Get current resilience metrics.
- Parameters: none
- Return: Current metrics snapshot.
- Details: Current metrics snapshot.

#### `bool isHealthy(float min_success_rate=0.95f) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:492
- Brief: Check if system is healthy (success rate above threshold).
- Parameters:
  - `min_success_rate` (float): Minimum acceptable success rate.
- Return: true if healthy.
- Details: min_success_rate Minimum acceptable success rate. true if healthy.

#### `void recordResult(bool success, const std::string &error_message="", double recovery_time_ms=0.0) noexcept`
- Source: `include/tensor/tensor_error_handling.h`:481
- Brief: Record operation result.
- Parameters:
  - `success` (bool): Whether operation succeeded.
  - `error_message` (const std::string &): Error message if failed.
  - `recovery_time_ms` (double): Time to recover if recovered.
- Details: success Whether operation succeeded. error_message Error message if failed. recovery_time_ms Time to recover if recovered.

#### `void resetMetrics() noexcept`
- Source: `include/tensor/tensor_error_handling.h`:472
- Brief: Reset all metrics.
- Parameters: none

### themis::tensor::RoutingFactory

#### `std::unique_ptr< IPrioritizationStrategy > createPrioritization(const std::string &strategy_name)`
- Source: `include/tensor/tensor_routing_strategy.h`:421
- Brief: Create a prioritization strategy by name.
- Parameters:
  - `strategy_name` (const std::string &): Name of the strategy.
- Return: Pointer to strategy, or nullptr if name not recognized.
- Details: Create Prioritization. strategy_name Strategy name (e.g., "SIMILARITY_BASED", "RANK_BASED"). Pointer to strategy, or nullptr if name not recognized. strategy_name Name of the strategy. Return value. Implements createPrioritization without additional internal calls.

#### `std::unique_ptr< IRoutingStrategy > createRouting(const std::string &strategy_name)`
- Source: `include/tensor/tensor_routing_strategy.h`:412
- Brief: Create a routing strategy by name.
- Parameters:
  - `strategy_name` (const std::string &): Name of the strategy.
- Return: Pointer to strategy, or nullptr if name not recognized.
- Details: Create Routing. strategy_name Strategy name (e.g., "QUALITY_BASED", "SHARD_AWARE"). Pointer to strategy, or nullptr if name not recognized. strategy_name Name of the strategy. Return value. Implements createRouting without additional internal calls.

### themis::tensor::RoutingGuard

#### `RoutingGuard(std::shared_ptr< IRoutingStrategy > strategy, std::shared_ptr< TensorErrorHandler > error_handler)`
- Source: `include/tensor/tensor_error_handling.h`:270
- Brief: Construct a routing guard.
- Parameters:
  - `strategy` (std::shared_ptr< IRoutingStrategy >): Routing strategy to use.
  - `error_handler` (std::shared_ptr< TensorErrorHandler >): Error handler for failures.
- Details: strategy Routing strategy to use. error_handler Error handler for failures.

#### `RoutingDecision execute(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) noexcept`
- Source: `include/tensor/tensor_error_handling.h`:285
- Brief: Safely execute routing decision.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries.
  - `candidate_count` (std::size_t): Total candidates.
  - `compression_ratio` (float): Compression ratio.
  - `query_context` (const index::AnnQueryContext &): ANN query context.
- Return: Routing decision with error handling.
- Details: summaries Tensor summaries. candidate_count Total candidates. compression_ratio Compression ratio. query_context ANN query context. Routing decision with error handling.

#### `RoutingDecision getResultOrDefault() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:296
- Brief: Get the result or a safe default.
- Parameters: none
- Return: Result or default routing decision.
- Details: Result or default routing decision.

#### `bool succeeded() const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:303
- Brief: Check if routing succeeded.
- Parameters: none
- Return: true if routing succeeded.
- Details: true if routing succeeded.

#### `~RoutingGuard()`
- Source: `include/tensor/tensor_error_handling.h`:274
- Brief: n/a
- Parameters: none

### themis::tensor::SamplingStrategy

#### `SamplingStrategy(float ratio=0.5f)`
- Source: `include/tensor/compression_strategy.h`:282
- Brief: n/a
- Parameters:
  - `ratio` (float): n/a

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:295
- Brief: Reject dense sampling until sampled values can be serialized.
- Parameters:
  - `data` (const float *): Dense float input; not read by this unsupported implementation.
  - `dim` (std::size_t): Number of input elements.
  - `mode_sizes` (const std::vector< size_t > &): Tensor shape.
  - `config` (const CompressionConfig &): Sampling settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: data Dense float input; not read by this unsupported implementation. dim Number of input elements. mode_sizes Tensor shape. config Sampling settings. An unsuccessful result with no payload or compression metrics. Fails regardless of the supplied arguments.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:308
- Brief: Reject TTTrain sampling until sampled cores can be serialized.
- Parameters:
  - `train` (const storage::TTTrain &): Existing TT representation; not modified.
  - `config` (const CompressionConfig &): Sampling settings.
- Return: An unsuccessful result with no payload or compression metrics.
- Details: train Existing TT representation; not modified. config Sampling settings. An unsuccessful result with no payload or compression metrics. Fails regardless of the supplied arguments.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:312
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `include/tensor/compression_strategy.h`:284
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

### themis::tensor::ShardAwareRouting

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:297
- Brief: Get the name of this routing strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `RoutingDecision route(const std::vector< BaseTensorSummary > &summaries, std::size_t candidate_count, float compression_ratio, const index::AnnQueryContext &query_context) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:299
- Brief: Make a routing decision for tensor-layer results.
- Parameters:
  - `summaries` (const std::vector< BaseTensorSummary > &): Tensor summaries produced by compression.
  - `candidate_count` (std::size_t): Total candidates before compression.
  - `compression_ratio` (float): Achieved compression ratio.
  - `query_context` (const index::AnnQueryContext &): Original ANN query context.
- Return: Routing decision specifying where to forward results.
- Details: summaries Tensor summaries produced by compression. candidate_count Total candidates before compression. compression_ratio Achieved compression ratio. query_context Original ANN query context. Routing decision specifying where to forward results.

#### `bool shouldRetryOnFailure(const std::string &reason, int attempt_count, int max_attempts) const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:305
- Brief: Evaluate whether to retry on routing failure.
- Parameters:
  - `reason` (const std::string &): Failure reason from primary path.
  - `attempt_count` (int): Number of retry attempts so far.
  - `max_attempts` (int): Maximum allowed retry attempts.
- Return: true if should retry with fallback strategy.
- Details: reason Failure reason from primary path. attempt_count Number of retry attempts so far. max_attempts Maximum allowed retry attempts. true if should retry with fallback strategy.

### themis::tensor::ShardSummary

#### `bool isStale(const std::string &now_timestamp="") const noexcept`
- Source: `include/tensor/tensor_summary_types.h`:212
- Brief: Check if this summary is stale based on current time.
- Parameters:
  - `now_timestamp` (const std::string &): ISO-8601 timestamp for comparison (defaults to now)
- Return: true if summary is stale or invalid
- Details: A summary is considered stale if: freshness_state == STALE or INVALID, OR Current time > last_update_timestamp + freshness_ttl_seconds now_timestamp ISO-8601 timestamp for comparison (defaults to now) true if summary is stale or invalid

#### `void markAsFresh(bool update_timestamp=false) noexcept`
- Source: `include/tensor/tensor_summary_types.h`:239
- Brief: Mark this summary as fresh.
- Parameters:
  - `update_timestamp` (bool): if true, sets created_at to current time
- Details: Updates freshness_state to FRESH and optionally updates timestamp. update_timestamp if true, sets created_at to current time

#### `void markAsInvalid() noexcept`
- Source: `include/tensor/tensor_summary_types.h`:228
- Brief: Mark this summary as invalid.
- Parameters: none
- Details: Used when discovery detects corruption or integrity failure.

#### `void markAsStale() noexcept`
- Source: `include/tensor/tensor_summary_types.h`:219
- Brief: Mark this summary as stale.
- Parameters: none
- Details: Used when discovery or validation detects that the summary is outdated.

### themis::tensor::SimilarityBasedDetector

#### `bool areRedundant(const BaseTensorSummary &a, const BaseTensorSummary &b, float threshold) const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:129
- Brief: Check if two summaries are redundant.
- Parameters:
  - `a` (const BaseTensorSummary &): First summary.
  - `b` (const BaseTensorSummary &): Second summary.
  - `threshold` (float): Similarity threshold.
- Return: true if a and b are considered redundant.
- Details: a First summary. b Second summary. threshold Similarity threshold. true if a and b are considered redundant.

#### `std::vector< std::size_t > deduplicate(std::vector< BaseTensorSummary > &summaries, float threshold) override`
- Source: `include/tensor/tensor_redundancy_detection.h`:125
- Brief: Deduplicate.
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Input/output parameter.
  - `threshold` (float): Input parameter.
- Return: Return value.
- Details: summaries Input/output parameter. threshold Input parameter. Return value. Calls: size(), std::abs(), push_back(), std::sort(), begin(), end(), erase(), std::unique().

#### `RedundancyMetrics detect(const std::vector< const BaseTensorSummary * > &summaries, float threshold) const override`
- Source: `include/tensor/tensor_redundancy_detection.h`:121
- Brief: Detect redundant candidates in a summary list.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to analyze.
  - `threshold` (float): Similarity threshold for redundancy (0.0-1.0).
- Return: Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.
- Details: summaries Vector of tensor summaries to analyze. threshold Similarity threshold for redundancy (0.0-1.0). Strategy metrics with candidate-level counts; matching pairs do not count the same candidate more than once.

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_redundancy_detection.h`:119
- Brief: Get the name of this detector strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

### themis::tensor::SimilarityBasedPrioritization

#### `std::string name() const noexcept override`
- Source: `include/tensor/tensor_routing_strategy.h`:132
- Brief: Get the name of this prioritization strategy.
- Parameters: none
- Return: Human-readable strategy name.
- Details: Human-readable strategy name.

#### `std::vector< float > prioritize(const std::vector< const BaseTensorSummary * > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:134
- Brief: Compute priority scores for candidates.
- Parameters:
  - `summaries` (const std::vector< const BaseTensorSummary * > &): Vector of tensor summaries to prioritize.
- Return: Vector of priority scores (0.0-1.0), same length as summaries.
- Details: summaries Vector of tensor summaries to prioritize. Vector of priority scores (0.0-1.0), same length as summaries.

#### `bool sort(std::vector< BaseTensorSummary > &summaries) const override`
- Source: `include/tensor/tensor_routing_strategy.h`:137
- Brief: Sort summaries by priority (highest first).
- Parameters:
  - `summaries` (std::vector< BaseTensorSummary > &): Vector of summaries to sort (modified in-place).
- Return: true if sorting was successful.
- Details: summaries Vector of summaries to sort (modified in-place). true if sorting was successful.

### themis::tensor::SummaryFactory

#### `AdapterSummary createAdapterSummary(const std::string &adapter_key, const std::string &base_model_id, const CompressionResult &compression_result)`
- Source: `include/tensor/tensor_summary_types.h`:382
- Brief: Create an adapter summary from compression result.
- Parameters:
  - `adapter_key` (const std::string &): Input parameter.
  - `base_model_id` (const std::string &): Identifier of the base model.
  - `compression_result` (const CompressionResult &): Input parameter.
- Return: AdapterSummary with populated fields.
- Details: Create Adapter Summary. adapter_key Adapter storage key. base_model_id Base model identifier. compression_result Compression operation result. AdapterSummary with populated fields. adapter_key Input parameter. base_model_id Identifier of the base model. compression_result Input parameter. Return value. Calls: getCurrentTimestamp().

#### `PackageSummary createPackageSummary(const std::string &package_id, const std::vector< std::string > &adapter_keys)`
- Source: `include/tensor/tensor_summary_types.h`:394
- Brief: Create a package summary from contained adapters.
- Parameters:
  - `package_id` (const std::string &): Identifier of the package.
  - `adapter_keys` (const std::vector< std::string > &): Input parameter.
- Return: PackageSummary with aggregated metadata.
- Details: Create Package Summary. package_id Package identifier. adapter_keys Adapter keys in the package. PackageSummary with aggregated metadata. package_id Identifier of the package. adapter_keys Input parameter. Return value. Calls: size(), getCurrentTimestamp(), std::to_string().

#### `ShardSummary createShardSummary(const std::string &shard_id, std::size_t candidates_before, const CompressionResult &compression_result)`
- Source: `include/tensor/tensor_summary_types.h`:406
- Brief: Create a shard summary from shard-local candidates.
- Parameters:
  - `shard_id` (const std::string &): Identifier of the shard.
  - `candidates_before` (std::size_t): Input parameter.
  - `compression_result` (const CompressionResult &): Input parameter.
- Return: ShardSummary with shard metadata.
- Details: Create Shard Summary. shard_id Shard identifier. candidates_before Candidate count before compression. compression_result Compression operation result. ShardSummary with shard metadata. shard_id Identifier of the shard. candidates_before Input parameter. compression_result Input parameter. Return value. Calls: getCurrentTimestamp().

### themis::tensor::TNSRTask

#### `TNSRTask(TNSRTask &&) noexcept=delete`
- Source: `include/tensor/tnsr_task.h`:208
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask &&): n/a

#### `TNSRTask(const TNSRTask &)=delete`
- Source: `include/tensor/tnsr_task.h`:206
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TNSRTask &): n/a

#### `TNSRTask(std::shared_ptr< storage::TensorNetworkStorageEngine > engine, storage::TensorTrainDecomposer decomposer={})`
- Source: `include/tensor/tnsr_task.h`:199
- Brief: Construct with an engine and optional decomposer.
- Parameters:
  - `engine` (std::shared_ptr< storage::TensorNetworkStorageEngine >): The tensor storage engine to process.
  - `decomposer` (storage::TensorTrainDecomposer): Decomposer used for recompress(). Defaults to a freshly constructed (stateless) instance.
- Details: engine The tensor storage engine to process. decomposer Decomposer used for recompress(). Defaults to a freshly constructed (stateless) instance.

#### `void clearCancel() noexcept`
- Source: `include/tensor/tnsr_task.h`:238
- Brief: Clear the cancel flag (call before a new run after cancellation).
- Parameters: none

#### `void clearRerouteSerializeFn()`
- Source: `include/tensor/tnsr_task.h`:190
- Brief: Remove the topology re-serialization backend.
- Parameters: none
- Details: Clear Reroute Serialize Fn. Subsequent reroute operations fall back to count-only behaviour until a new backend is installed. Calls: lk().

#### `RerouteSerializeFn getRerouteSerializeFn()`
- Source: `include/tensor/tnsr_task.h`:248
- Brief: Get Reroute Serialize Fn.
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: lk().

#### `bool hasRerouteSerializeFn()`
- Source: `include/tensor/tnsr_task.h`:247
- Brief: Has Reroute Serialize Fn.
- Parameters: none
- Return: True when the operation succeeds.
- Details: True when the operation succeeds. Calls: lock().

#### `bool isCancelRequested() const noexcept`
- Source: `include/tensor/tnsr_task.h`:243
- Brief: Return true if a cancel has been requested.
- Parameters: none

#### `TNSRTask & operator=(TNSRTask &&) noexcept=delete`
- Source: `include/tensor/tnsr_task.h`:209
- Brief: n/a
- Parameters:
  - `<unnamed>` (TNSRTask &&): n/a

#### `TNSRTask & operator=(const TNSRTask &)=delete`
- Source: `include/tensor/tnsr_task.h`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TNSRTask &): n/a

#### `void requestCancel() noexcept`
- Source: `include/tensor/tnsr_task.h`:233
- Brief: Cancel a running run() call from another thread.
- Parameters: none
- Details: Sets an atomic flag that run() checks between keys. The current key is completed before the run exits. Safe to call concurrently.

#### `TNSRReport run(const std::vector< storage::TensorFieldKey > &index_key_range, const TNSRConfig &cfg={})`
- Source: `include/tensor/tnsr_task.h`:223
- Brief: Run TNSR on a set of storage keys.
- Parameters:
  - `index_key_range` (const std::vector< storage::TensorFieldKey > &): Input parameter.
  - `cfg` (const TNSRConfig &): Input parameter.
- Return: TNSRReport summarising the run.
- Details: ============================================================================ TNSRTask::run ============================================================================ Iterates over index_key_range, recompresses each TTTrain with the configured epsilon, analyses topology with HissStructuralSearchEngine, and writes back any train whose serialised size decreases by at least cfg.min_bytes_saved_to_commit bytes. index_key_range Storage keys to process (logical field addresses). cfg Task configuration. TNSRReport summarising the run. index_key_range Input parameter. cfg Input parameter. Return value.

#### `void setRerouteSerializeFn(RerouteSerializeFn fn)`
- Source: `include/tensor/tnsr_task.h`:182
- Brief: Install a topology re-serialization backend. Thread-safe.
- Parameters:
  - `fn` (RerouteSerializeFn): Input parameter.
- Details: Set Reroute Serialize Fn. fn Input parameter. Calls: lk(), std::move().

#### `~TNSRTask()=default`
- Source: `include/tensor/tnsr_task.h`:203
- Brief: n/a
- Parameters: none

### themis::tensor::TTDecompositionStrategy

#### `TTDecompositionStrategy()=default`
- Source: `include/tensor/compression_strategy.h`:169
- Brief: n/a
- Parameters: none

#### `CompressionResult compress(const float *data, std::size_t dim, const std::vector< size_t > &mode_sizes, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:190
- Brief: Decompose dense input with TT-SVD and report measured results.
- Parameters:
  - `data` (const float *): Dense float input; must contain dim finite elements.
  - `dim` (std::size_t): Number of input elements; must be non-zero.
  - `mode_sizes` (const std::vector< size_t > &): At least two positive tensor dimensions whose product must equal dim.
  - `config` (const CompressionConfig &): TT epsilon must be finite and in (0, 1]; max_tt_rank must be at least -1.
- Return: Compression metrics, measured relative error, and serialized TTTrain bytes in compressed_data. original_size and compressed_size count the dense input and complete serialized representation, respectively. success is false for invalid input or when the error is non-finite or exceeds tt_epsilon; measured payload and metrics are retained on tolerance failure.
- Throws:
  - std::bad_alloc: if allocating the dense work buffer, TT cores, or serialized result fails.
- Details: data Dense float input; must contain dim finite elements. dim Number of input elements; must be non-zero. mode_sizes At least two positive tensor dimensions whose product must equal dim. config TT epsilon must be finite and in (0, 1]; max_tt_rank must be at least -1. Compression metrics, measured relative error, and serialized TTTrain bytes in compressed_data. original_size and compressed_size count the dense input and complete serialized representation, respectively. success is false for invalid input or when the error is non-finite or exceeds tt_epsilon; measured payload and metrics are retained on tolerance failure. A tolerance violation retains measured metrics and sets error_message; it is never hidden by clamping the reported error. The compression ratio includes TT serialization metadata rather than estimating core storage alone. std::bad_alloc if allocating the dense work buffer, TT cores, or serialized result fails.

#### `CompressionResult compressTTTrain(const storage::TTTrain &train, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:203
- Brief: Reject TT-on-TT recompression because this strategy has no TT-rounding path.
- Parameters:
  - `train` (const storage::TTTrain &): Existing TT representation; it is not modified.
  - `config` (const CompressionConfig &): Requested tolerance and rank limit; neither is applied.
- Return: An unsuccessful result with an explanatory error and no compression metrics.
- Details: train Existing TT representation; it is not modified. config Requested tolerance and rank limit; neither is applied. An unsuccessful result with an explanatory error and no compression metrics. Use compress() for dense inputs. This method does not invent an achieved ratio.

#### `float estimateRatio(const float *data, std::size_t dim, const CompressionConfig &config) const override`
- Source: `include/tensor/compression_strategy.h`:207
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `include/tensor/compression_strategy.h`:171
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

### themis::tensor::TemplateCatalog

#### `std::optional< TensorNetworkGraph > lookup(const std::string &domain_tag) const`
- Source: `include/tensor/hiss_structural_search.h`:249
- Brief: n/a
- Parameters:
  - `domain_tag` (const std::string &): n/a

#### `void registerTemplate(const std::string &domain_tag, TensorNetworkGraph graph)`
- Source: `include/tensor/hiss_structural_search.h`:248
- Brief: Register Template.
- Parameters:
  - `domain_tag` (const std::string &): Input parameter.
  - `graph` (TensorNetworkGraph): Input parameter.
- Details: domain_tag Input parameter. graph Input parameter. Calls: lk(), std::move().

#### `std::size_t size() const`
- Source: `include/tensor/hiss_structural_search.h`:250
- Brief: n/a
- Parameters: none

### themis::tensor::TensorButterflyOperator

#### `TensorButterflyOperator(ButterflyConfig cfg)`
- Source: `include/tensor/tensor_butterfly_operator.h`:206
- Brief: n/a
- Parameters:
  - `cfg` (ButterflyConfig): n/a

#### `storage::TTTrain apply(const storage::TTTrain &data) const`
- Source: `include/tensor/tensor_butterfly_operator.h`:140
- Brief: Apply the operator to a TT-format data tensor.
- Parameters:
  - `data` (const storage::TTTrain &): Input TTTrain. data.mode_sizes must match grid_shape used in build().
- Return: Transformed TTTrain with the same shape as data.
- Throws:
  - std::invalid_argument: If the mode shape, rank chain, core data lengths, or values are invalid.
  - std::logic_error: If a bridge backend was removed after build or changes the supplied fiber length.
- Details: Performs a mode-wise butterfly transform: for each mode k the n_k-length fibers of core G_k are transformed by the corresponding butterfly matrix. Complexity O(n · d · log₂(n) · r²) where n = max mode size, d = order, r = max rank. Reported as O(n·d) when n and r are treated as fixed constants (typical for structured compression workloads where r ≤ 16 and n ≤ 256 per mode). data Input TTTrain. data.mode_sizes must match grid_shape used in build(). Transformed TTTrain with the same shape as data. std::invalid_argument If the mode shape, rank chain, core data lengths, or values are invalid. std::logic_error If a bridge backend was removed after build or changes the supplied fiber length.

#### `TensorButterflyOperator build(OperatorType type, const std::vector< std::size_t > &grid_shape, float precision=1e-6f)`
- Source: `include/tensor/tensor_butterfly_operator.h`:113
- Brief: Build the butterfly operator for the requested type and grid shape.
- Parameters:
  - `type` (OperatorType): Operator family (FOURIER, RADON, GREENS_FUNCTION).
  - `grid_shape` (const std::vector< std::size_t > &): Mode sizes matching the target TTTrain (must be powers of 2 for FOURIER).
  - `precision` (float): Relative reconstruction error tolerance.
- Throws:
  - std::invalid_argument: If grid_shape is empty, any mode is zero, precision is not finite/positive, or a FOURIER mode is not a power of two.
  - std::logic_error: If RADON or GREENS_FUNCTION has neither its compiled native backend nor an injected backend.
- Details: type Operator family (FOURIER, RADON, GREENS_FUNCTION). grid_shape Mode sizes matching the target TTTrain (must be powers of 2 for FOURIER). precision Relative reconstruction error tolerance. std::invalid_argument If grid_shape is empty, any mode is zero, precision is not finite/positive, or a FOURIER mode is not a power of two. std::logic_error If RADON or GREENS_FUNCTION has neither its compiled native backend nor an injected backend.

#### `void clearFourierTransformFn()`
- Source: `include/tensor/tensor_butterfly_operator.h`:167
- Brief: static
- Parameters: none
- Details: Calls: lk(), fourierTransformFnMutex(), fourierTransformFnStorage().

#### `void clearGreensTransformFn()`
- Source: `include/tensor/tensor_butterfly_operator.h`:203
- Brief: static
- Parameters: none
- Details: Calls: lk(), greensTransformFnMutex(), greensTransformFnStorage().

#### `void clearRadonTransformFn()`
- Source: `include/tensor/tensor_butterfly_operator.h`:194
- Brief: static
- Parameters: none
- Details: Calls: lk(), radonTransformFnMutex(), radonTransformFnStorage().

#### `storage::TTTrain contractOperator(const storage::TTTrain &data_tt, const TensorButterflyOperator &op)`
- Source: `include/tensor/tensor_butterfly_operator.h`:153
- Brief: Apply this operator to data_tt (free-function style alias).
- Parameters:
  - `data_tt` (const storage::TTTrain &): Input TTTrain.
  - `op` (const TensorButterflyOperator &): Butterfly operator to apply.
- Return: Transformed TTTrain.
- Details: Identical to apply(data_tt). Exists for symmetry with the paper's contractOperator(data, op) notation. data_tt Input TTTrain. op Butterfly operator to apply. Transformed TTTrain.

#### `std::string describe() const`
- Source: `include/tensor/tensor_butterfly_operator.h`:163
- Brief: Human-readable description (useful for AQL EXPLAIN output).
- Parameters: none

#### `const std::vector< std::size_t > & gridShape() const noexcept`
- Source: `include/tensor/tensor_butterfly_operator.h`:159
- Brief: n/a
- Parameters: none

#### `float precision() const noexcept`
- Source: `include/tensor/tensor_butterfly_operator.h`:160
- Brief: n/a
- Parameters: none

#### `void setFourierTransformFn(FourierTransformFn fn)`
- Source: `include/tensor/tensor_butterfly_operator.h`:166
- Brief: static
- Parameters:
  - `fn` (FourierTransformFn): Input parameter.
- Details: fn Input parameter. Calls: lk(), fourierTransformFnMutex(), fourierTransformFnStorage(), std::move().

#### `void setGreensTransformFn(GreensTransformFn fn)`
- Source: `include/tensor/tensor_butterfly_operator.h`:202
- Brief: Inject a GREENS_FUNCTION per-fiber backend.
- Parameters:
  - `fn` (GreensTransformFn): Input parameter.
- Details: static Once set, build(GREENS_FUNCTION, ...) no longer throws std::logic_error; apply() delegates each mode-fiber transform to this function. fn Input parameter. Calls: lk(), greensTransformFnMutex(), greensTransformFnStorage(), std::move().

#### `void setRadonTransformFn(RadonTransformFn fn)`
- Source: `include/tensor/tensor_butterfly_operator.h`:193
- Brief: Inject a RADON per-fiber backend.
- Parameters:
  - `fn` (RadonTransformFn): Input parameter.
- Details: static Once set, build(RADON, ...) no longer throws std::logic_error; apply() delegates each mode-fiber transform to this function. fn Input parameter. Calls: lk(), radonTransformFnMutex(), radonTransformFnStorage(), std::move().

#### `OperatorType type() const noexcept`
- Source: `include/tensor/tensor_butterfly_operator.h`:158
- Brief: n/a
- Parameters: none

### themis::tensor::TensorCompressionRoutingAccelerator

#### `TensorCompressionRoutingAccelerator()=default`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:54
- Brief: n/a
- Parameters: none

#### `std::vector< int8_t > compressToInt8(const std::vector< float > &input, float scale, bool force_cpu=false)`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:85
- Brief: Convenience wrapper. Throws std::invalid_argument for invalid input.
- Parameters:
  - `input` (const std::vector< float > &): n/a
  - `scale` (float): n/a
  - `force_cpu` (bool): n/a

#### `std::vector< int8_t > compressToInt8Cpu(const std::vector< float > &input, float scale) const`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:98
- Brief: n/a
- Parameters:
  - `input` (const std::vector< float > &): n/a
  - `scale` (float): n/a

#### `std::vector< float > computeRoutingScores(const std::vector< float > &tensor, const std::vector< std::vector< float > > &route_weights, bool force_cpu=false)`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:91
- Brief: Convenience wrapper. Throws invalid_argument for invalid shape/input and runtime_error for non-finite arithmetic output.
- Parameters:
  - `tensor` (const std::vector< float > &): n/a
  - `route_weights` (const std::vector< std::vector< float > > &): n/a
  - `force_cpu` (bool): n/a

#### `std::vector< float > computeRoutingScoresCpu(const std::vector< float > &tensor, const std::vector< std::vector< float > > &route_weights) const`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:99
- Brief: n/a
- Parameters:
  - `tensor` (const std::vector< float > &): n/a
  - `route_weights` (const std::vector< std::vector< float > > &): n/a

#### `TensorAccelerationStats stats() const noexcept`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:95
- Brief: n/a
- Parameters: none

#### `TensorInt8AccelerationResult tryCompressToInt8(const std::vector< float > &input, float scale, bool force_cpu=false)`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:65
- Brief: Compress finite float values to int8 with explicit outcome state.
- Parameters:
  - `input` (const std::vector< float > &): Finite input values. An empty input is valid and produces an empty successful result.
  - `scale` (float): Finite, positive quantization scale.
  - `force_cpu` (bool): Skip CUDA dispatch when true.
- Return: Quantized values and per-call fallback/degradation state.
- Details: input Finite input values. An empty input is valid and produces an empty successful result. scale Finite, positive quantization scale. force_cpu Skip CUDA dispatch when true. Quantized values and per-call fallback/degradation state. Non-finite values and invalid scales fail without a silent payload.

#### `TensorRoutingAccelerationResult tryComputeRoutingScores(const std::vector< float > &tensor, const std::vector< std::vector< float > > &route_weights, bool force_cpu=false)`
- Source: `include/tensor/tensor_compression_routing_accelerator.h`:79
- Brief: Compute routing dot products with explicit validation and outcome state.
- Parameters:
  - `tensor` (const std::vector< float > &): Finite routing feature vector.
  - `route_weights` (const std::vector< std::vector< float > > &): One finite weight vector per route; every vector must have the same length as tensor.
  - `force_cpu` (bool): Skip CUDA dispatch when true.
- Return: Scores and per-call fallback/degradation state. A BackendFailure is returned if arithmetic produces non-finite output.
- Details: tensor Finite routing feature vector. route_weights One finite weight vector per route; every vector must have the same length as tensor. force_cpu Skip CUDA dispatch when true. Scores and per-call fallback/degradation state. A BackendFailure is returned if arithmetic produces non-finite output.

### themis::tensor::TensorCoreStorageBridge

#### `TensorCoreStorageBridge(std::shared_ptr< storage::ITensorStorageBackend > backend=nullptr)`
- Source: `include/tensor/tensor_core_bridge.h`:49
- Brief: Construct with an injectable storage backend.
- Parameters:
  - `backend` (std::shared_ptr< storage::ITensorStorageBackend >): KV-store backend. Uses InMemoryTensorBackend when nullptr.
- Throws:
  - std::invalid_argument: if backend is explicitly constructed but null.
- Details: backend KV-store backend. Uses InMemoryTensorBackend when nullptr. std::invalid_argument if backend is explicitly constructed but null.

#### `const storage::ITensorStorageBackend & backend() const`
- Source: `include/tensor/tensor_core_bridge.h`:72
- Brief: Backend used for storage (for inspection in tests).
- Parameters: none

#### `void clearDefaultBackendFactory()`
- Source: `include/tensor/tensor_core_bridge.h`:114
- Brief: Clear the default backend factory (STUB #269 bridge).
- Parameters: none
- Details: static After this call the constructor falls back to InMemoryTensorBackend. Calls: lk(), backendFactoryMutex(), backendFactoryStorage().

#### `std::optional< std::vector< uint8_t > > getRaw(const std::string &tenant_id, const std::string &source_file_id, const std::string &chunk_id) const`
- Source: `include/tensor/tensor_core_bridge.h`:75
- Brief: Retrieve raw bytes for a given tenant + chunk_id (returns empty when absent).
- Parameters:
  - `tenant_id` (const std::string &): n/a
  - `source_file_id` (const std::string &): n/a
  - `chunk_id` (const std::string &): n/a

#### `std::string makeKey(const std::string &tenant_id, const std::string &source_file_id, const std::string &chunk_id)`
- Source: `include/tensor/tensor_core_bridge.h`:140
- Brief: Build the storage key for a TT-core record.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `source_file_id` (const std::string &): Identifier of the source file.
  - `chunk_id` (const std::string &): Identifier of the chunk.
- Return: Return value.
- Throws:
  - std::invalid_argument: when any argument is empty or contains '/'.
  - std::invalid_argument: if an error occurs.
- Details: Make Key. Format: __ttcore__:<tenant_id>:<source_file_id>:<chunk_id> std::invalid_argument when any argument is empty or contains '/'. tenant_id Identifier of the tenant. source_file_id Identifier of the source file. chunk_id Identifier of the chunk. Return value. std::invalid_argument if an error occurs. Calls: validateTenantId(), empty().

#### `void setDefaultBackendFactory(BackendFactory fn)`
- Source: `include/tensor/tensor_core_bridge.h`:107
- Brief: Set the process-wide default backend factory (STUB #269 bridge).
- Parameters:
  - `fn` (BackendFactory): Input parameter.
- Details: static Thread-safe. Replaces any previously set factory. fn Input parameter. Calls: lk(), backendFactoryMutex(), backendFactoryStorage(), std::move().

#### `void validateTenantId(const std::string &tenant_id)`
- Source: `include/tensor/tensor_core_bridge.h`:148
- Brief: Validate Tenant Id.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
- Throws:
  - std::invalid_argument: if an error occurs.
- Details: tenant_id Identifier of the tenant. std::invalid_argument if an error occurs. Calls: empty(), find(), std::any_of(), begin(), end().

#### `Result< void > write(const ingestion::TensorCoreRecord &record, const std::string &tenant_id) override`
- Source: `include/tensor/tensor_core_bridge.h`:64
- Brief: Persist one TensorCoreRecord.
- Parameters:
  - `record` (const ingestion::TensorCoreRecord &): Input parameter.
  - `tenant_id` (const std::string &): Identifier of the tenant.
- Return: Error on invalid input or backend write failure.
- Details: ───────────────────────────────────────────────────────────────────────────── ITensorCoreBridge::write ───────────────────────────────────────────────────────────────────────────── The serialized_train bytes are stored under the structured key: __ttcore__:<tenant_id>:<source_file_id>:<chunk_id> record Pre-computed TT-core record. tenant_id Tenant scope; must be non-empty and free of '/' and '\0'. Error on invalid input or backend write failure. record Input parameter. tenant_id Identifier of the tenant. Return value.

#### `std::size_t writeCount() const override`
- Source: `include/tensor/tensor_core_bridge.h`:67
- Brief: n/a
- Parameters: none

### themis::tensor::TensorEdgeCaseHandler

#### `TensorEdgeCaseHandler() noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:165
- Brief: Constructor: initializes the handler with default recovery strategies.
- Parameters: none

#### `void emitDiagnostic(const std::string &scenario, const EdgeCaseResult &result) const noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:523
- Brief: Emit diagnostic event for error tracking.
- Parameters:
  - `scenario` (const std::string &): n/a
  - `result` (const EdgeCaseResult &): n/a

#### `std::string formatErrorMessage(const std::string &base_message, const std::string &context) const noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:526
- Brief: Format error message with context.
- Parameters:
  - `base_message` (const std::string &): n/a
  - `context` (const std::string &): n/a

#### `EdgeCaseStats getStats() const noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:505
- Brief: Get current error statistics.
- Parameters: none

#### `EdgeCaseResult handleAdapterCommunicationFailure(const std::string &adapter_key, uint32_t timeout_ms) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:323
- Brief: Handle adapter communication timeout/disconnect.
- Parameters:
  - `adapter_key` (const std::string &): The unreachable adapter.
  - `timeout_ms` (uint32_t): Timeout duration in milliseconds.
- Return: Result with error code 9532 and retry/fallback recovery.
- Details: Scenario (TEDGE-08): Adapter service is unreachable, network timeout, or connection drop during decomposition request. Error Code: ERR_TENSOR_ADAPTER_COMMUNICATION_ERROR (9532) Recovery: Retry with backoff, or fallback to cached/degraded results. adapter_key The unreachable adapter. timeout_ms Timeout duration in milliseconds. Result with error code 9532 and retry/fallback recovery.

#### `EdgeCaseResult handleBridgeRoutingFailure(double load_level, std::size_t queue_depth) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:305
- Brief: Handle bridge routing failures under load.
- Parameters:
  - `load_level` (double): Current system load (0.0..1.0+).
  - `queue_depth` (std::size_t): Current routing queue depth.
- Return: Result with error code 9522 and retry recovery.
- Details: Scenario (TEDGE-07): Ingestion bridge cannot route request to appropriate decomposer (queue full, all decomposers busy). Error Code: ERR_TENSOR_INDEX_ROUTING_FAILED (9522) Recovery: Retry with exponential backoff, or queue for later. load_level Current system load (0.0..1.0+). queue_depth Current routing queue depth. Result with error code 9522 and retry recovery.

#### `EdgeCaseResult handleConcurrentMemoryExhaustion(std::size_t current_memory_bytes, std::size_t max_memory_bytes, std::size_t concurrent_threads) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:462
- Brief: Handle memory exhaustion under concurrent access.
- Parameters:
  - `current_memory_bytes` (std::size_t): Current memory usage.
  - `max_memory_bytes` (std::size_t): Memory limit.
  - `concurrent_threads` (std::size_t): Number of concurrent threads.
- Return: Result with error code 9571 and throttle/fail-closed recovery.
- Details: Scenario (TEDGE-15): During high concurrency (many threads accessing graph), memory growth becomes unbounded or exceeds limit. Error Code: ERR_TENSOR_LOCK_ACQUISITION_FAILED (9571) Recovery: Throttle new requests, trigger cleanup, or fail-closed. current_memory_bytes Current memory usage. max_memory_bytes Memory limit. concurrent_threads Number of concurrent threads. Result with error code 9571 and throttle/fail-closed recovery.

#### `EdgeCaseResult handleConcurrentModification(const std::string &operation, const std::string &affected_key="") noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:283
- Brief: Handle concurrent modification detected during traversal.
- Parameters:
  - `operation` (const std::string &): Operation being performed ("findSimilar", etc.).
  - `affected_key` (const std::string &): Adapter key that was modified.
- Return: Result with error code 9570 and retry/fail-closed recovery.
- Details: Scenario (TEDGE-06): Graph structure changes during an ongoing query (adapter added/removed while findSimilar is executing). Error Code: ERR_TENSOR_CONCURRENT_MODIFICATION (9570) Recovery: Retry with full read-lock, or fail-closed if contention high. operation Operation being performed ("findSimilar", etc.). affected_key Adapter key that was modified. Result with error code 9570 and retry/fail-closed recovery.

#### `EdgeCaseResult handleExportSerializationFailure(const std::string &export_path, const std::string &error_detail) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:383
- Brief: Handle export serialization failures.
- Parameters:
  - `export_path` (const std::string &): Target export path.
  - `error_detail` (const std::string &): System error message.
- Return: Result with error code 9561 and retry/fail-closed recovery.
- Details: Scenario (TEDGE-11): Serializing graph to file/buffer fails: I/O error, permission denied, or serializer exception. Error Code: ERR_TENSOR_PERSISTENCE_FAILED (9561) Recovery: Retry with different path, or fail-closed. export_path Target export path. error_detail System error message. Result with error code 9561 and retry/fail-closed recovery.

#### `EdgeCaseResult handleInvalidAdapterReference(const std::string &adapter_key, const std::string &context_op="graph_query") noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:190
- Brief: Handle invalid adapter reference in graph.
- Parameters:
  - `adapter_key` (const std::string &): The invalid adapter key.
  - `context_op` (const std::string &): Context operation ("findSimilar", "entry", etc.).
- Return: Result with error code 9531 and fail-closed recovery.
- Details: Scenario (TEDGE-01): Caller references an adapter key that does not exist in the graph. This is a common failure when adapters are removed or the graph becomes stale. Error Code: ERR_TENSOR_ADAPTER_NOT_FOUND (9531) Recovery: Fail-closed with clear error indication. Caller must verify adapter exists before calling graph methods. adapter_key The invalid adapter key. context_op Context operation ("findSimilar", "entry", etc.). Result with error code 9531 and fail-closed recovery.

#### `EdgeCaseResult handleInvalidDecompositionResult(const std::string &chunk_id, const std::string &error_detail) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:341
- Brief: Handle invalid decomposition results.
- Parameters:
  - `chunk_id` (const std::string &): Chunk being decomposed.
  - `error_detail` (const std::string &): Description of invalid result.
- Return: Result with error code 9540 and retry recovery.
- Details: Scenario (TEDGE-09): Bridge receives decomposition result with invalid data: rank overflow, NaN in cores, dimension mismatch. Error Code: ERR_TENSOR_FINGERPRINT_COMPUTATION_FAILED (9540) Recovery: Reject result, retry decomposition with different params. chunk_id Chunk being decomposed. error_detail Description of invalid result. Result with error code 9540 and retry recovery.

#### `EdgeCaseResult handleKappaGateViolation(std::size_t embedding_dim, double estimated_kappa, double min_kappa) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:360
- Brief: Handle kappa-gate threshold violation.
- Parameters:
  - `embedding_dim` (std::size_t): Embedding dimension.
  - `estimated_kappa` (double): Estimated compression ratio.
  - `min_kappa` (double): Minimum required ratio.
- Return: Result with error code and degrade/fail-closed recovery.
- Details: Scenario (TEDGE-10): κ-gate (kappa gate) estimates that compression won't achieve min_kappa threshold, but caller ignores and forces decompose. Error Code: ERR_TENSOR_FINGERPRINT_COMPUTATION_FAILED (9540) Recovery: Graceful degradation or fail-closed based on policy. embedding_dim Embedding dimension. estimated_kappa Estimated compression ratio. min_kappa Minimum required ratio. Result with error code and degrade/fail-closed recovery.

#### `EdgeCaseResult handleNullTrainComparison(const std::string &key_a, const std::string &key_b, const std::string &null_train_key="") noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:264
- Brief: Handle cross-adapter comparison with null/empty trains.
- Parameters:
  - `key_a` (const std::string &): First adapter key.
  - `key_b` (const std::string &): Second adapter key.
  - `null_train_key` (const std::string &): Which adapter has null/empty train (if known).
- Return: Result with error code 9513 and fail-closed recovery.
- Details: Scenario (TEDGE-05): Attempting to compare adapters where one or both have empty or null TT-train representations. Error Code: ERR_TENSOR_GRAPH_OTHER_TRAIN_NOT_FOUND (9513) Recovery: Fail-closed. Trains must be non-empty for comparison. key_a First adapter key. key_b Second adapter key. null_train_key Which adapter has null/empty train (if known). Result with error code 9513 and fail-closed recovery.

#### `EdgeCaseResult handleOutOfBoundsIndex(std::size_t requested_k, std::size_t actual_size) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:208
- Brief: Handle out-of-bounds index access.
- Parameters:
  - `requested_k` (std::size_t): The requested number of results.
  - `actual_size` (std::size_t): Actual number of adapters in graph.
- Return: Result with error code, recovery="degrade".
- Details: Scenario (TEDGE-02): Caller requests top-k results where k > graph size. Requesting top-1000 adapters when graph has only 50 adapters. Error Code: ERR_TENSOR_INDEX_LOOKUP_FAILED (9521) Recovery: Graceful degradation. Return top-min(k, size) results. requested_k The requested number of results. actual_size Actual number of adapters in graph. Result with error code, recovery="degrade".

#### `EdgeCaseResult handleOutOfMemoryDuringComputation(std::size_t requested_bytes, const std::string &operation) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:443
- Brief: Handle out-of-memory during fingerprint computation.
- Parameters:
  - `requested_bytes` (std::size_t): Bytes that could not be allocated.
  - `operation` (const std::string &): Operation that failed ("fingerprint_compute", etc.).
- Return: Result with error code 9540 and fail-closed recovery.
- Details: Scenario (TEDGE-14): Allocating fingerprint structures, TT-cores, or temporary buffers fails due to insufficient memory. Error Code: ERR_TENSOR_FINGERPRINT_COMPUTATION_FAILED (9540) Recovery: Fail-closed with memory exhaustion indication. Requires freeing memory or rejecting new requests. requested_bytes Bytes that could not be allocated. operation Operation that failed ("fingerprint_compute", etc.). Result with error code 9540 and fail-closed recovery.

#### `EdgeCaseResult handlePartialGraphLossRecovery(std::size_t total_entries, std::size_t recovered_entries) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:420
- Brief: Handle partial graph loss recovery.
- Parameters:
  - `total_entries` (std::size_t): Expected number of graph entries.
  - `recovered_entries` (std::size_t): Actual entries successfully recovered.
- Return: Result with error code 9561 and degrade/rebuild recovery.
- Details: Scenario (TEDGE-13): Detecting that graph persistence is incomplete: some entries missing, or state file truncated/partial. Error Code: ERR_TENSOR_PERSISTENCE_FAILED (9561) Recovery: Partial recovery (load what's available) with warning, or full reconstruction from source. total_entries Expected number of graph entries. recovered_entries Actual entries successfully recovered. Result with error code 9561 and degrade/rebuild recovery.

#### `EdgeCaseResult handleReplayDeserialization(const std::string &adapter_key, const std::string &corruption_type) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:401
- Brief: Handle corrupted fingerprint during replay.
- Parameters:
  - `adapter_key` (const std::string &): The corrupt entry's adapter key.
  - `corruption_type` (const std::string &): Description ("invalid_checksum", "deserialization_error", etc.).
- Return: Result with error code 9561 and skip/rebuild recovery.
- Details: Scenario (TEDGE-12): Replaying graph from persisted state, but fingerprint data is corrupted: deserialization fails, checksums mismatch. Error Code: ERR_TENSOR_PERSISTENCE_FAILED (9561) Recovery: Skip corrupt entry, or abort replay with full rebuild. adapter_key The corrupt entry's adapter key. corruption_type Description ("invalid_checksum", "deserialization_error", etc.). Result with error code 9561 and skip/rebuild recovery.

#### `EdgeCaseResult handleSelfSimilarityFailure(const std::string &adapter_key, float computed_score) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:245
- Brief: Handle self-similarity computation failure.
- Parameters:
  - `adapter_key` (const std::string &): The adapter being compared to itself.
  - `computed_score` (float): The invalid similarity score.
- Return: Result with error code and retry/fail-closed recovery.
- Details: Scenario (TEDGE-04): Computing adapter's similarity to itself should yield 1.0, but computation fails or returns invalid value. Error Code: ERR_TENSOR_GRAPH_INVALID_SELF_IP (9510) Recovery: Retry with validation, then fail-closed if persistent. adapter_key The adapter being compared to itself. computed_score The invalid similarity score. Result with error code and retry/fail-closed recovery.

#### `EdgeCaseResult handleStaleFingerprint(const std::string &adapter_key, float norm_value) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:227
- Brief: Handle stale/invalid fingerprints (NaN/Inf/invalid norm).
- Parameters:
  - `adapter_key` (const std::string &): The adapter with invalid fingerprint.
  - `norm_value` (float): The invalid norm value (NaN/Inf).
- Return: Result with error code 9510 and fail-closed recovery.
- Details: Scenario (TEDGE-03): Fingerprint entry has NaN, Inf, or invalid norm. This indicates data corruption or computation failure upstream. Error Code: ERR_TENSOR_GRAPH_INVALID_SELF_IP (9510) Recovery: Fail-closed with data corruption indication. Requires fingerprint recomputation or graph reconstruction. adapter_key The adapter with invalid fingerprint. norm_value The invalid norm value (NaN/Inf). Result with error code 9510 and fail-closed recovery.

#### `bool isRecoverable(int error_code) const noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:530
- Brief: Determine if error is recoverable based on type.
- Parameters:
  - `error_code` (int): n/a

#### `void resetStats() noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:508
- Brief: Reset error statistics.
- Parameters: none

#### `void setDetailedDiagnostics(bool enable) noexcept`
- Source: `include/tensor/tensor_edge_case_handler.h`:479
- Brief: Enable detailed error diagnostics for debugging.
- Parameters:
  - `enable` (bool): If true, enable diagnostics; if false, use minimal logging.
- Details: When enabled, all error handlers emit detailed diagnostics including stack traces and context snapshots. enable If true, enable diagnostics; if false, use minimal logging.

#### `~TensorEdgeCaseHandler() noexcept=default`
- Source: `include/tensor/tensor_edge_case_handler.h`:168
- Brief: Destructor: cleans up all resources.
- Parameters: none

### themis::tensor::TensorErrorHandler

#### `TensorErrorHandler()=default`
- Source: `include/tensor/tensor_error_handling.h`:82
- Brief: n/a
- Parameters: none

#### `std::tuple< int, int, int > getErrorStats(const std::string &operation) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:156
- Brief: Get error statistics for an operation.
- Parameters:
  - `operation` (const std::string &): Operation name.
- Return: Tuple of (success_count, failure_count, last_error_code).
- Details: operation Operation name. Tuple of (success_count, failure_count, last_error_code).

#### `std::shared_ptr< ResilienceMonitor > getResilienceMonitor() const`
- Source: `include/tensor/tensor_error_handling.h`:165
- Brief: Access a ResilienceMonitor for external inspection or tests.
- Parameters: none
- Details: Provided as a lightweight testing helper; returns a fresh monitor instance representing the current metrics snapshot.

#### `std::pair< bool, std::string > handleCompressionFailure(const ErrorContext &original_error, std::unique_ptr< ICompressionStrategy > fallback_strategy, const CompressionConfig &config)`
- Source: `include/tensor/tensor_error_handling.h`:107
- Brief: Handle a compression failure with fallback.
- Parameters:
  - `original_error` (const ErrorContext &): Original error context.
  - `fallback_strategy` (std::unique_ptr< ICompressionStrategy >): Alternative compression strategy to try.
  - `config` (const CompressionConfig &): Compression configuration.
- Return: Recovery result (success flag and recovery action taken).
- Details: original_error Original error context. fallback_strategy Alternative compression strategy to try. config Compression configuration. Recovery result (success flag and recovery action taken).

#### `RoutingDecision handleRoutingFailure(const ErrorContext &original_error, const std::string &fallback_target)`
- Source: `include/tensor/tensor_error_handling.h`:119
- Brief: Handle a routing failure with fallback decision.
- Parameters:
  - `original_error` (const ErrorContext &): Input parameter.
  - `fallback_target` (const std::string &): Input parameter.
- Return: RoutingDecision with fallback settings.
- Details: Handle Routing Failure. original_error Original error context. fallback_target Fallback routing target. RoutingDecision with fallback settings. original_error Input parameter. fallback_target Input parameter. Return value. Calls: logError().

#### `void logError(const ErrorContext &context) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:128
- Brief: Log an error with full context.
- Parameters:
  - `context` (const ErrorContext &): Error context to log.
- Details: context Error context to log.

#### `void recordOperation(const std::string &operation, bool success, int error_code=0) noexcept`
- Source: `include/tensor/tensor_error_handling.h`:145
- Brief: Update error statistics.
- Parameters:
  - `operation` (const std::string &): Operation name.
  - `success` (bool): Whether operation succeeded.
  - `error_code` (int): Error code if failed.
- Details: operation Operation name. success Whether operation succeeded. error_code Error code if failed.

#### `void registerRecoveryFn(const std::string &operation, RecoveryFn recovery_fn)`
- Source: `include/tensor/tensor_error_handling.h`:97
- Brief: Register a custom recovery function.
- Parameters:
  - `operation` (const std::string &): Input parameter.
  - `recovery_fn` (RecoveryFn): Input parameter.
- Details: Register Recovery Fn. operation Operation name (e.g., "COMPRESSION"). recovery_fn Function to call for recovery. operation Input parameter. recovery_fn Input parameter. Calls: std::move().

#### `void setErrorCallback(ErrorCallback callback)`
- Source: `include/tensor/tensor_error_handling.h`:89
- Brief: Register a callback for error notifications.
- Parameters:
  - `callback` (ErrorCallback): Input parameter.
- Details: Set Error Callback. callback Function to call when error occurs. callback Input parameter. Calls: std::move().

#### `bool shouldRetry(const ErrorContext &context) const noexcept`
- Source: `include/tensor/tensor_error_handling.h`:136
- Brief: Check if operation should be retried.
- Parameters:
  - `context` (const ErrorContext &): Error context.
- Return: true if retry should be attempted.
- Details: context Error context. true if retry should be attempted.

### themis::tensor::TensorFingerprintGraph

#### `TensorFingerprintGraph()=default`
- Source: `include/tensor/tensor_fingerprint_graph.h`:98
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > adapterKeys() const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:252
- Brief: List all registered adapter keys (sorted).
- Parameters: none

#### `bool addAdapter(const std::string &adapter_key, const TensorTrainCore &core, const std::string &domain, const std::string &base_model_id, const std::string &tenant_id="default")`
- Source: `include/tensor/tensor_fingerprint_graph.h`:134
- Brief: n/a
- Parameters:
  - `adapter_key` (const std::string &): n/a
  - `core` (const TensorTrainCore &): n/a
  - `domain` (const std::string &): n/a
  - `base_model_id` (const std::string &): n/a
  - `tenant_id` (const std::string &): n/a

#### `bool addAdapter(const std::string &adapter_key, const storage::TTTrain &train, const std::string &domain, const std::string &base_model_id, const std::string &tenant_id="default")`
- Source: `include/tensor/tensor_fingerprint_graph.h`:127
- Brief: Add or update an adapter's fingerprint in the graph.
- Parameters:
  - `adapter_key` (const std::string &): Unique storage key of the adapter.
  - `train` (const storage::TTTrain &): Full TT-format adapter weights.
  - `domain` (const std::string &): Domain tag.
  - `base_model_id` (const std::string &): Base model identifier.
  - `tenant_id` (const std::string &): Owning tenant namespace.
- Return: false without modifying the graph if the train is empty, has inconsistent mode sizes or adjacent ranks, overflowing core dimensions, or non-finite core values.
- Details: Extracts the column-mean fingerprint from train.cores[0] and registers it under adapter_key. If an entry already exists for the same key it is replaced. adapter_key Unique storage key of the adapter. train Full TT-format adapter weights. domain Domain tag. base_model_id Base model identifier. tenant_id Owning tenant namespace. false without modifying the graph if the train is empty, has inconsistent mode sizes or adjacent ranks, overflowing core dimensions, or non-finite core values.

#### `void clearExactSimilarityFn()`
- Source: `include/tensor/tensor_fingerprint_graph.h`:284
- Brief: Remove the exact-similarity override (reverts to TT cosine path).
- Parameters: none
- Details: Clear Exact Similarity Fn. Calls: lock().

#### `std::vector< float > columnMeans(const std::vector< float > &data, std::size_t n_rows, std::size_t n_cols)`
- Source: `include/tensor/tensor_fingerprint_graph.h`:305
- Brief: n/a
- Parameters:
  - `data` (const std::vector< float > &): n/a
  - `n_rows` (std::size_t): n/a
  - `n_cols` (std::size_t): n/a
- Details: Compute column means of a TT-core data block. data layout: [n_rows × n_cols] row-major.

#### `float cosineSimilarity(const std::vector< float > &a, const std::vector< float > &b) noexcept`
- Source: `include/tensor/tensor_fingerprint_graph.h`:311
- Brief: n/a
- Parameters:
  - `a` (const std::vector< float > &): n/a
  - `b` (const std::vector< float > &): n/a
- Details: Cosine similarity between two equal-length vectors. Returns 0.0 if either vector is zero.

#### `float cosineSimilarityZeroPadded(const std::vector< float > &a, float a_sq_norm, const std::vector< float > &b, float b_sq_norm) noexcept`
- Source: `include/tensor/tensor_fingerprint_graph.h`:316
- Brief: n/a
- Parameters:
  - `a` (const std::vector< float > &): n/a
  - `a_sq_norm` (float): n/a
  - `b` (const std::vector< float > &): n/a
  - `b_sq_norm` (float): n/a
- Details: Cosine similarity with explicit zero-padding semantics and cached norms. Returns 0.0 if either vector has near-zero norm.

#### `std::optional< FingerprintEntry > entry(const std::string &adapter_key) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:246
- Brief: Retrieve the stored fingerprint entry for a given key.
- Parameters:
  - `adapter_key` (const std::string &): n/a

#### `std::vector< SimilarityResult > findSimilar(const std::string &query_key, std::size_t k) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:168
- Brief: Find the top-k adapters most similar to the query adapter.
- Parameters:
  - `query_key` (const std::string &): Storage key of the query adapter (must be registered).
  - `k` (std::size_t): Maximum number of results to return.
- Return: Sorted list (descending score) of similar adapters. Empty if query_key is not registered or k == 0.
- Details: Similarity is computed as cosine similarity in the TT domain using TensorTrainDecomposer::innerProduct(). The query adapter itself is excluded from the result list. Only adapters with the same stored tenant as the query adapter are considered; this is not caller authorization. query_key Storage key of the query adapter (must be registered). k Maximum number of results to return. Sorted list (descending score) of similar adapters. Empty if query_key is not registered or k == 0. Complexity: O(N * C_ip) for N candidates and TT inner-product cost C_ip. With setExactSimilarityFn(), complexity becomes O(N * C_backend).

#### `std::vector< SimilarityResult > findSimilar(const std::string &query_key, std::size_t k, const query::RequestContext &request, query::StopReason *stop_reason=nullptr) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:217
- Brief: Find similar adapters while observing request cancellation and deadline.
- Parameters:
  - `query_key` (const std::string &): Storage key of the query adapter; must be registered.
  - `k` (std::size_t): Maximum number of results; zero returns an empty result.
  - `request` (const query::RequestContext &): Absolute deadline and cancellation state; not retained.
  - `stop_reason` (query::StopReason *): Receives the stop cause, or None on completion; may be null.
- Return: Sorted top-k results from the query adapter's stored tenant, or empty when the query is invalid or stopped.
- Details: query_key Storage key of the query adapter; must be registered. k Maximum number of results; zero returns an empty result. request Absolute deadline and cancellation state; not retained. stop_reason Receives the stop cause, or None on completion; may be null. Sorted top-k results from the query adapter's stored tenant, or empty when the query is invalid or stopped. Candidate collection and inter-score boundaries poll cooperatively. Each TT inner-product, injected exact-similarity callback, and result sort is synchronous and checkpoint-only; partial results are discarded if the request stops. The caller must authorize access to the query key.

#### `std::vector< SimilarityResult > findSimilarByFingerprint(const std::vector< float > &fingerprint, std::size_t k, const std::string &tenant_id="") const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:236
- Brief: Find the top-k adapters most similar to the given raw fingerprint.
- Parameters:
  - `fingerprint` (const std::vector< float > &): Query fingerprint vector.
  - `k` (std::size_t): Maximum number of results to return.
  - `tenant_id` (const std::string &): If non-empty, restrict results to this tenant.
- Details: Useful when the caller holds a fingerprint not yet stored in the graph. This path is intentionally approximate and does not use TT inner-product. fingerprint Query fingerprint vector. k Maximum number of results to return. tenant_id If non-empty, restrict results to this tenant. Complexity: O(N * D_overlap) where D_overlap is the shared prefix length of compared fingerprints. Missing dimensions are treated as zeros.

#### `std::vector< SimilarityResult > findSimilarForTenant(const std::string &query_key, const std::string &tenant_id, std::size_t k) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:183
- Brief: Find similar adapters only if the query belongs to the expected tenant.
- Parameters:
  - `query_key` (const std::string &): Registered adapter key.
  - `tenant_id` (const std::string &): Non-empty tenant established by the caller's authorization policy.
  - `k` (std::size_t): Maximum number of results; zero returns an empty result.
- Return: Sorted results from the tenant, or empty for an absent query.
- Throws:
  - std::invalid_argument: if the tenant is empty or a registered query belongs to another tenant when k is nonzero.
- Details: query_key Registered adapter key. tenant_id Non-empty tenant established by the caller's authorization policy. k Maximum number of results; zero returns an empty result. Sorted results from the tenant, or empty for an absent query. std::invalid_argument if the tenant is empty or a registered query belongs to another tenant when k is nonzero. The tenant check and candidate snapshot use the same graph lock. This method does not authenticate the caller. An injected scoring callback is responsible for its own data access and synchronization.

#### `std::vector< SimilarityResult > findSimilarImpl(const std::string &query_key, std::size_t k, const query::RequestContext &request, query::StopReason *stop_reason, const std::string *expected_tenant, std::optional< TenantSimilaritySnapshot > *snapshot=nullptr) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:297
- Brief: n/a
- Parameters:
  - `query_key` (const std::string &): n/a
  - `k` (std::size_t): n/a
  - `request` (const query::RequestContext &): n/a
  - `stop_reason` (query::StopReason *): n/a
  - `expected_tenant` (const std::string *): n/a
  - `snapshot` (std::optional< TenantSimilaritySnapshot > *): n/a

#### `bool isTrainValid(const storage::TTTrain &train) noexcept`
- Source: `include/tensor/tensor_fingerprint_graph.h`:109
- Brief: Check whether a train is structurally safe for graph scoring.
- Parameters:
  - `train` (const storage::TTTrain &): Train to validate; cores and modes must be nonempty and aligned.
- Return: True when core sizes, bond ranks, boundary ranks, and finite values are valid.
- Details: train Train to validate; cores and modes must be nonempty and aligned. True when core sizes, bond ranks, boundary ranks, and finite values are valid. This does not authenticate data or impose a fixed computation limit.

#### `bool removeAdapter(const std::string &adapter_key)`
- Source: `include/tensor/tensor_fingerprint_graph.h`:147
- Brief: Remove an adapter's fingerprint from the graph.
- Parameters:
  - `adapter_key` (const std::string &): Input parameter.
- Return: true if the key was found and removed, false otherwise.
- Details: Remove Adapter. true if the key was found and removed, false otherwise. adapter_key Input parameter. True when the operation succeeds. Calls: lock(), erase(), slock(), size().

#### `bool replaceTenantDomainEntries(const std::string &tenant_id, const std::string &domain, const TensorFingerprintGraph &validated)`
- Source: `include/tensor/tensor_fingerprint_graph.h`:290
- Brief: n/a
- Parameters:
  - `tenant_id` (const std::string &): n/a
  - `domain` (const std::string &): n/a
  - `validated` (const TensorFingerprintGraph &): n/a

#### `bool replaceTenantEntries(const std::string &tenant_id, const TensorFingerprintGraph &validated)`
- Source: `include/tensor/tensor_fingerprint_graph.h`:293
- Brief: n/a
- Parameters:
  - `tenant_id` (const std::string &): n/a
  - `validated` (const TensorFingerprintGraph &): n/a

#### `void setExactSimilarityFn(ExactSimilarityFn fn)`
- Source: `include/tensor/tensor_fingerprint_graph.h`:279
- Brief: Install an exact-similarity function for key-based similarity queries.
- Parameters:
  - `fn` (ExactSimilarityFn): Input parameter.
- Details: Set Exact Similarity Fn. When set, findSimilar() delegates per-pair scoring to this function instead of computing TT cosine similarity via inner products. findSimilarByFingerprint() remains a fingerprint-only approximate path. fn Callable receiving two adapter keys and returning a score in [0, 1]. fn Input parameter. Calls: lock(), std::move().

#### `std::size_t size() const noexcept`
- Source: `include/tensor/tensor_fingerprint_graph.h`:249
- Brief: Number of adapters currently registered.
- Parameters: none

#### `std::optional< TenantSimilaritySnapshot > snapshotSimilarForTenant(const std::string &query_key, const std::string &tenant_id, std::size_t k) const`
- Source: `include/tensor/tensor_fingerprint_graph.h`:199
- Brief: Retrieve query metadata and similar candidates for a tenant.
- Parameters:
  - `query_key` (const std::string &): Registered adapter key.
  - `tenant_id` (const std::string &): Non-empty tenant authorized by the caller.
  - `k` (std::size_t): Positive maximum candidate count.
- Return: Empty if the query is absent; otherwise metadata from the same locked query snapshot and its similarity results.
- Throws:
  - std::invalid_argument: for empty tenant, zero k, or a tenant mismatch.
- Details: query_key Registered adapter key. tenant_id Non-empty tenant authorized by the caller. k Positive maximum candidate count. Empty if the query is absent; otherwise metadata from the same locked query snapshot and its similarity results. std::invalid_argument for empty tenant, zero k, or a tenant mismatch. Candidate scoring may occur after the snapshot; injected scoring callbacks must enforce their own access and synchronization.

#### `GraphStats stats() const noexcept`
- Source: `include/tensor/tensor_fingerprint_graph.h`:262
- Brief: n/a
- Parameters: none

### themis::tensor::TensorIndexManager

#### `TensorIndexManager(std::shared_ptr< RocksDBWrapper > db)`
- Source: `include/tensor/tensor_index_manager.h`:280
- Brief: n/a
- Parameters:
  - `db` (std::shared_ptr< RocksDBWrapper >): n/a

#### `TensorIndexStats aggregateStats() const`
- Source: `include/tensor/tensor_index_manager.h`:187
- Brief: Aggregate statistics across all TT indexes.
- Parameters: none

#### `std::shared_ptr< TensorIndexManager > create(std::shared_ptr< RocksDBWrapper > db)`
- Source: `include/tensor/tensor_index_manager.h`:78
- Brief: Factory — creates a manager backed by the supplied RocksDB instance.
- Parameters:
  - `db` (std::shared_ptr< RocksDBWrapper >): n/a

#### `ITensorIndex * createIndex(const std::string &tenant_id, const std::string &collection, const std::string &field, size_t dim=0, size_t max_rank=32, double epsilon=0.01)`
- Source: `include/tensor/tensor_index_manager.h`:132
- Brief: Create (or open existing) TT index for a collection field.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `collection` (const std::string &): Input parameter.
  - `field` (const std::string &): Input parameter.
  - `dim` (size_t): Reserved; currently unused (dimension is inferred from the first inserted vector).
  - `max_rank` (size_t): Max TT bond dimension for addFlat()/searchFlat(); 0 = uncapped.
  - `epsilon` (double): TT-SVD relative tolerance; must be finite and in (0, 1).
- Return: Pointer to the ITensorIndex (owned by this manager, valid until dropIndex()/dropTenantIndexes() or manager destruction), or nullptr if parameters are invalid or persisted data cannot be restored. If the index already exists, the existing instance is returned and max_rank / epsilon are ignored.
- Details: Create Index. Always creates a linear-scan FlatTensorIndex; routing to HNSW is the caller's responsibility via routeFor(). If a data directory is set, the versioned scope-specific snapshot is loaded. Corrupt snapshots and snapshots in the ambiguous pre-v2 flat layout cause creation to fail rather than exposing an empty index. tenant_id Tenant namespace. collection Collection / table name. field Field / column name. dim Reserved; currently unused (dimension is inferred from the first inserted vector). max_rank Max TT bond dimension for addFlat()/searchFlat(); 0 = uncapped. epsilon TT-SVD relative tolerance; must be finite and in (0, 1). Pointer to the ITensorIndex (owned by this manager, valid until dropIndex()/dropTenantIndexes() or manager destruction), or nullptr if parameters are invalid or persisted data cannot be restored. If the index already exists, the existing instance is returned and max_rank / epsilon are ignored. Thread-safe. At most 256 creations run concurrently; further callers spin-yield until a slot is free. tenant_id Identifier of the tenant. collection Input parameter. field Input parameter. size_t Input parameter. size_t Input parameter. double Input parameter. Pointer to the result. Calls: load(), std::this_thread::yield(), fetch_add(), OpGuard(), fetch_sub(), rlock(), find(), key().

#### `bool dropIndex(const std::string &tenant_id, const std::string &collection, const std::string &field)`
- Source: `include/tensor/tensor_index_manager.h`:154
- Brief: Drop an index and delete its persisted data.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `collection` (const std::string &): Input parameter.
  - `field` (const std::string &): Input parameter.
- Return: true on success; false if not found or persisted-file deletion failed. On deletion failure the live index remains registered.
- Details: Drop Index. true on success; false if not found or persisted-file deletion failed. On deletion failure the live index remains registered. tenant_id Identifier of the tenant. collection Input parameter. field Input parameter. True when the operation succeeds. Calls: lock(), erase(), key(), empty(), indexFilePath(), std::filesystem::remove(), THEMIS_WARN(), message().

#### `void dropTenantIndexes(const std::string &tenant_id)`
- Source: `include/tensor/tensor_index_manager.h`:162
- Brief: Drop all indexes and persisted state belonging to a tenant.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
- Details: Drop Tenant Indexes. tenant_id Tenant namespace. tenant_id Identifier of the tenant. Calls: lock(), begin(), end(), substr(), size(), erase(), scanPrefixChecked(), createWriteBatch(), emplace_back().

#### `size_t flushAll()`
- Source: `include/tensor/tensor_index_manager.h`:277
- Brief: Save all currently loaded indexes to their respective files.
- Parameters: none
- Return: Return value.
- Details: Flush All. Returns the number of indexes successfully saved. Return value. Calls: lock(), reserve(), size(), emplace_back(), get(), indexFilePath(), save(), THEMIS_WARN().

#### `ITensorIndex * getIndex(const std::string &tenant_id, const std::string &collection, const std::string &field) const`
- Source: `include/tensor/tensor_index_manager.h`:144
- Brief: Retrieve an existing index without creating.
- Parameters:
  - `tenant_id` (const std::string &): n/a
  - `collection` (const std::string &): n/a
  - `field` (const std::string &): n/a
- Return: Pointer, or nullptr if not found.
- Details: Pointer, or nullptr if not found.

#### `std::vector< std::pair< const float *, size_t > > ggmlCorePtrs(const std::string &tenant_id, const std::string &collection, const std::string &field, int64_t id) const`
- Source: `include/tensor/tensor_index_manager.h`:247
- Brief: Raw-pointer variant (kept for backward compatibility).
- Parameters:
  - `tenant_id` (const std::string &): Tenant namespace.
  - `collection` (const std::string &): Collection / table name.
  - `field` (const std::string &): Field / column name.
  - `id` (int64_t): Vector ID.
- Return: Borrowed TT-core pointers paired with their byte lengths, or an empty vector when the vector is missing or has no mapped slices.
- Details: Prefer mapCores() for new code. This legacy helper now builds on mapCores() internally and caches a pinned bridge per vector ID so returned pointers remain valid independently of index mutation. tenant_id Tenant namespace. collection Collection / table name. field Field / column name. id Vector ID. Borrowed TT-core pointers paired with their byte lengths, or an empty vector when the vector is missing or has no mapped slices. Pointers are backed by this manager's legacy bridge cache. Cache eviction or manager destruction invalidates them; prefer mapCores() when an explicit owning lifetime is required. DeprecatedUse mapCores() instead. Legacy compatibility path: returns raw pointers but keeps the underlying mmap bridge cached so pointer data remains stable across index mutations.

#### `std::string indexFilePath(const IndexHandle &handle) const`
- Source: `include/tensor/tensor_index_manager.h`:283
- Brief: Derive the versioned, collision-free path for an index.
- Parameters:
  - `handle` (const IndexHandle &): n/a

#### `std::string legacyIndexFilePath(const IndexHandle &handle) const`
- Source: `include/tensor/tensor_index_manager.h`:285
- Brief: Locate an old flat-layout snapshot only to reject unsafe implicit restore.
- Parameters:
  - `handle` (const IndexHandle &): n/a

#### `std::vector< IndexHandle > listIndexes() const`
- Source: `include/tensor/tensor_index_manager.h`:181
- Brief: List all (tenant, collection, field) triples managed.
- Parameters: none

#### `std::vector< IndexHandle > listIndexes(const std::string &tenant_id) const`
- Source: `include/tensor/tensor_index_manager.h`:184
- Brief: List indexes for a specific tenant.
- Parameters:
  - `tenant_id` (const std::string &): n/a

#### `std::unique_ptr< TensorMmapBridge > mapCores(const std::string &tenant_id, const std::string &collection, const std::string &field, int64_t id) const`
- Source: `include/tensor/tensor_index_manager.h`:218
- Brief: Pin TT-core pages in RAM and return an RAII bridge object.
- Parameters:
  - `tenant_id` (const std::string &): Tenant namespace.
  - `collection` (const std::string &): Collection name.
  - `field` (const std::string &): Field name.
  - `id` (int64_t): Vector ID.
- Return: Owning bridge; nullptr if the index or vector does not exist.
- Details: Each TT-core for the requested vector is placed into a dedicated mmap(MAP_ANONYMOUS\|MAP_PRIVATE) region and locked via mlock(). The returned TensorMmapBridge owns all regions; its destructor calls munlock() + munmap() automatically. Clients should store the bridge object alive as long as any pointer from bridge->slices() is being used (e.g. by a GGML graph node). The lookup and copy are serialized against manager drop operations; the returned bridge remains valid after its source index is dropped. tenant_id Tenant namespace. collection Collection name. field Field name. id Vector ID. Owning bridge; nullptr if the index or vector does not exist. STUB #176 — currently uses MAP_ANONYMOUS + memcpy. Real zero-copy (MAP_SHARED on RocksDB SST pages) is deferred to Q1 2027 (see src/tensor/FUTURE_ENHANCEMENTS.md).

#### `storage::TensorRouter::Route routeFor(const std::string &tenant_id, const std::string &collection, const std::string &field, size_t dim, size_t num_vectors) const`
- Source: `include/tensor/tensor_index_manager.h`:96
- Brief: Ask the router whether data should use TT, HNSW, or HYBRID.
- Parameters:
  - `tenant_id` (const std::string &): Tenant namespace.
  - `collection` (const std::string &): Collection / table name.
  - `field` (const std::string &): Field / column name.
  - `dim` (size_t): Vector dimension.
  - `num_vectors` (size_t): Estimated number of vectors.
- Return: Routing decision (includes κ compressibility estimate).
- Details: tenant_id Tenant namespace. collection Collection / table name. field Field / column name. dim Vector dimension. num_vectors Estimated number of vectors. Routing decision (includes κ compressibility estimate).

#### `void setDataDir(const std::string &dir)`
- Source: `include/tensor/tensor_index_manager.h`:270
- Brief: Configure the directory used to persist index files.
- Parameters:
  - `dir` (const std::string &): Input parameter.
- Details: Set Data Dir. When set, createIndex() restores an index from the versioned <data_dir>/v2/<tenant>/<collection>/<field>.ttidx layout and dropIndex() removes that file. Components are encoded independently, so punctuation and tenant boundaries cannot alias. Snapshots from the previous flat layout are not migrated because their scope cannot be established safely; rebuild those indexes from source data. Call flushAll() to atomically replace all in-memory index snapshots. dir Absolute or relative base path; snapshot subdirectories are created by flushAll(). dir Input parameter. Implements setDataDir without additional internal calls.

#### `std::string tenantDataDir(const std::string &tenant_id) const`
- Source: `include/tensor/tensor_index_manager.h`:287
- Brief: Return the versioned directory containing all snapshots for a tenant.
- Parameters:
  - `tenant_id` (const std::string &): n/a

#### `bool tryDropTenantIndexes(const std::string &tenant_id)`
- Source: `include/tensor/tensor_index_manager.h`:174
- Brief: Drop tenant indexes and report whether persistent cleanup succeeded.
- Parameters:
  - `tenant_id` (const std::string &): Tenant namespace.
- Return: true when file and database state was removed; false when filesystem or database deletion failed.
- Throws:
  - std::runtime_error: if the backing database scan fails.
- Details: tenant_id Tenant namespace. true when file and database state was removed; false when filesystem or database deletion failed. std::runtime_error if the backing database scan fails. Matching database keys are deleted in one atomic WriteBatch, but filesystem, database, and in-memory cleanup do not share a transaction. Retry deletion after a reported failure.

#### `~TensorIndexManager()`
- Source: `include/tensor/tensor_index_manager.h`:80
- Brief: n/a
- Parameters: none

### themis::tensor::TensorIngestionBridge

#### `TensorIngestionBridge(TensorIngestionBridge &&) noexcept=delete`
- Source: `include/tensor/tensor_ingestion_bridge.h`:63
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge &&): n/a

#### `TensorIngestionBridge(const TensorIngestionBridge &)=delete`
- Source: `include/tensor/tensor_ingestion_bridge.h`:61
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TensorIngestionBridge &): n/a

#### `TensorIngestionBridge(double default_epsilon=0.01, std::size_t default_max_rank=0, double default_min_kappa=1.3)`
- Source: `include/tensor/tensor_ingestion_bridge.h`:54
- Brief: Construct with optional global configuration overrides.
- Parameters:
  - `default_epsilon` (double): Default ε for TT-SVD (default: 0.01).
  - `default_max_rank` (std::size_t): Default bond-dimension cap (0 = no cap).
  - `default_min_kappa` (double): Default κ-gate threshold (default: 1.3).
- Details: Configuration can be overridden per-call via the decompose() arguments. These settings serve as defaults when the ingestion step config does not specify values. default_epsilon Default ε for TT-SVD (default: 0.01). default_max_rank Default bond-dimension cap (0 = no cap). default_min_kappa Default κ-gate threshold (default: 1.3).

#### `ingestion::TensorCoreRecord decompose(const std::vector< float > &embedding, const std::string &chunk_id, const std::string &source_file_id, double epsilon=0.0, std::size_t max_rank=0) override`
- Source: `include/tensor/tensor_ingestion_bridge.h`:92
- Brief: Decompose a dense embedding into TT-format.
- Parameters:
  - `embedding` (const std::vector< float > &): Input parameter.
  - `chunk_id` (const std::string &): Identifier of the chunk.
  - `source_file_id` (const std::string &): Identifier of the source file.
  - `epsilon` (double): Input parameter.
  - `max_rank` (std::size_t): Input parameter.
- Return: Populated TensorCoreRecord. serialized_train is empty on error (caller should log the warning in ctx.warnings).
- Details: Decompose. Infers mode-shapes automatically (balanced 2D factorisation) and delegates to TensorTrainDecomposer::decompose(). embedding Dense float32 vector produced by chunk_embed. chunk_id Identifier linking result to the chunk. source_file_id SHA-256 of the source file. epsilon Relative error ε (overrides default_epsilon_ when > 0). max_rank Bond cap (overrides default_max_rank_ when > 0). Populated TensorCoreRecord. serialized_train is empty on error (caller should log the warning in ctx.warnings). embedding Input parameter. chunk_id Identifier of the chunk. source_file_id Identifier of the source file. epsilon Input parameter. max_rank Input parameter. Return value.

#### `long long decomposeCount() const noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:126
- Brief: Return the total number of attempted decompositions.
- Parameters: none
- Return: Count of decompose() calls, including κ-gated decisions.
- Details: Count of decompose() calls, including κ-gated decisions.

#### `std::string description() const override`
- Source: `include/tensor/tensor_ingestion_bridge.h`:118
- Brief: Human-readable description for logging.
- Parameters: none

#### `std::vector< std::size_t > inferModeShape(std::size_t n)`
- Source: `include/tensor/tensor_ingestion_bridge.h`:164
- Brief: Infer Mode Shape.
- Parameters:
  - `n` (std::size_t): Input parameter.
- Return: Return value.
- Details: Infer a balanced 2D mode-shape for a vector of length n. Returns {rows, cols} such that rows * cols == n and \|rows - cols\| is minimised. Pads n to the next perfect product when necessary. n Input parameter. Return value. Calls: std::sqrt().

#### `bool isAvailable() const override`
- Source: `include/tensor/tensor_ingestion_bridge.h`:115
- Brief: Returns true — TensorTrainDecomposer is always available.
- Parameters: none

#### `long long kappaSkipCount() const noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:133
- Brief: Return the total number of κ-gate skips.
- Parameters: none
- Return: Count of embeddings rejected before full decomposition.
- Details: Count of embeddings rejected before full decomposition.

#### `TensorIngestionBridge & operator=(TensorIngestionBridge &&) noexcept=delete`
- Source: `include/tensor/tensor_ingestion_bridge.h`:64
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorIngestionBridge &&): n/a

#### `TensorIngestionBridge & operator=(const TensorIngestionBridge &)=delete`
- Source: `include/tensor/tensor_ingestion_bridge.h`:62
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TensorIngestionBridge &): n/a

#### `std::size_t peakPendingDecompositions() const noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:143
- Brief: Return the maximum concurrently active decomposition count observed.
- Parameters: none

#### `std::size_t pendingDecompositions() const noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:138
- Brief: Return the number of decompositions currently holding an execution permit.
- Parameters: none

#### `void setEpsilon(double eps) noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:69
- Brief: Override the default reconstruction error tolerance ε.
- Parameters:
  - `eps` (double): n/a

#### `void setMaxRank(std::size_t rank) noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:71
- Brief: Override the default bond-dimension cap (0 = no cap).
- Parameters:
  - `rank` (std::size_t): n/a

#### `void setMinKappa(double kappa) noexcept`
- Source: `include/tensor/tensor_ingestion_bridge.h`:73
- Brief: Override the default κ-gate threshold.
- Parameters:
  - `kappa` (double): n/a

#### `bool shouldDecompose(const std::vector< float > &embedding, double min_kappa=1.3) const override`
- Source: `include/tensor/tensor_ingestion_bridge.h`:110
- Brief: κ-gate: returns true when estimated compression ratio ≥ min_kappa.
- Parameters:
  - `embedding` (const std::vector< float > &): n/a
  - `min_kappa` (double): n/a
- Details: Runs a pilot TT-decomposition with a coarser tolerance (pilot_eps = epsilon / 5, min 0.05) to quickly estimate the achievable compression ratio without the full cost. For embeddings with dim ≤ 1024, the full embedding is used for the pilot. For dim > 1024, a random projection to 1024 elements is used to keep the pilot cost bounded.

#### `~TensorIngestionBridge() override=default`
- Source: `include/tensor/tensor_ingestion_bridge.h`:58
- Brief: n/a
- Parameters: none

### themis::tensor::TensorMidLayer

#### `TensorMidLayer()=default`
- Source: `include/tensor/tensor_mid_layer.h`:98
- Brief: n/a
- Parameters: none

#### `index::AnnScopeKind annScopeKindForLayer(TensorLayerKind kind) noexcept`
- Source: `include/tensor/tensor_mid_layer.h`:132
- Brief: n/a
- Parameters:
  - `kind` (TensorLayerKind): n/a

#### `std::string buildScopeKey(const TensorLayerContext &context)`
- Source: `include/tensor/tensor_mid_layer.h`:133
- Brief: Build Scope Key.
- Parameters:
  - `context` (const TensorLayerContext &): Input parameter.
- Return: Return value.
- Details: context Input parameter. Return value. Calls: empty().

#### `TensorLayerKind classify(const TensorLayerContext &context) noexcept`
- Source: `include/tensor/tensor_mid_layer.h`:131
- Brief: n/a
- Parameters:
  - `context` (const TensorLayerContext &): n/a

#### `std::vector< SimilarityResult > mergeSimilarityResults(const std::vector< TensorLayerSummary > &summaries, std::size_t top_k)`
- Source: `include/tensor/tensor_mid_layer.h`:134
- Brief: Merge Similarity Results.
- Parameters:
  - `summaries` (const std::vector< TensorLayerSummary > &): Input parameter.
  - `top_k` (std::size_t): Input parameter.
- Return: Return value.
- Details: summaries Input parameter. top_k Input parameter. Return value. Calls: empty(), reserve(), size(), push_back(), std::move(), std::sort(), begin(), end().

#### `TensorLayerPlan plan(const TensorLayerContext &context) const noexcept`
- Source: `include/tensor/tensor_mid_layer.h`:105
- Brief: n/a
- Parameters:
  - `context` (const TensorLayerContext &): n/a

#### `void setAdapterRepository(std::shared_ptr< AdapterRepository > repository)`
- Source: `include/tensor/tensor_mid_layer.h`:101
- Brief: Set Adapter Repository.
- Parameters:
  - `repository` (std::shared_ptr< AdapterRepository >): Input parameter.
- Details: repository Input parameter. Calls: std::move().

#### `void setAnnFrontdoor(std::shared_ptr< index::AnnFrontdoor > frontdoor)`
- Source: `include/tensor/tensor_mid_layer.h`:103
- Brief: Set Ann Frontdoor.
- Parameters:
  - `frontdoor` (std::shared_ptr< index::AnnFrontdoor >): Input parameter.
- Details: frontdoor Input parameter. Calls: std::move().

#### `void setFingerprintGraph(std::shared_ptr< TensorFingerprintGraph > graph)`
- Source: `include/tensor/tensor_mid_layer.h`:102
- Brief: Set Fingerprint Graph.
- Parameters:
  - `graph` (std::shared_ptr< TensorFingerprintGraph >): Input parameter.
- Details: graph Input parameter. Calls: std::move().

#### `TensorLayerSummary summarize(const TensorLayerContext &context) const`
- Source: `include/tensor/tensor_mid_layer.h`:116
- Brief: Summarize candidates for a tensor scope.
- Parameters:
  - `context` (const TensorLayerContext &): Caller-supplied scope and tenant; callers must authenticate and authorize this tenant and scope before invoking the method.
- Return: Routing information and available similarity candidates.
- Throws:
  - std::invalid_argument: when a repository or graph query has an empty tenant, or the query's tenant differs from the context.
- Details: context Caller-supplied scope and tenant; callers must authenticate and authorize this tenant and scope before invoking the method. Routing information and available similarity candidates. std::invalid_argument when a repository or graph query has an empty tenant, or the query's tenant differs from the context. This check does not authenticate candidates returned by injected similarity backends or authenticate the caller.

#### `FederatedTensorSummary summarizeFederatedShards(const TensorLayerContext &context) const`
- Source: `include/tensor/tensor_mid_layer.h`:127
- Brief: Summarize each supplied scope locally and merge its candidates.
- Parameters:
  - `context` (const TensorLayerContext &): Shard scopes and tenant, authenticated and authorized by the caller.
- Return: Per-scope summaries and merged local candidates, or an empty result if no scopes are supplied. A scope contributes to participating_shards only when it returns candidates.
- Throws:
  - std::invalid_argument: if a repository query has a mismatched tenant.
- Details: context Shard scopes and tenant, authenticated and authorized by the caller. Per-scope summaries and merged local candidates, or an empty result if no scopes are supplied. A scope contributes to participating_shards only when it returns candidates. This tensor-layer method performs no RPC or remote shard fan-out; transport and remote result verification belong to the host layer. std::invalid_argument if a repository query has a mismatched tenant.

#### `~TensorMidLayer()=default`
- Source: `include/tensor/tensor_mid_layer.h`:99
- Brief: n/a
- Parameters: none

### themis::tensor::TensorMmapBridge

#### `TensorMmapBridge()=default`
- Source: `include/tensor/tensor_mmap_bridge.h`:126
- Brief: n/a
- Parameters: none

#### `TensorMmapBridge(TensorMmapBridge &&) noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:118
- Brief: n/a
- Parameters:
  - `other` (TensorMmapBridge &&): n/a

#### `TensorMmapBridge(const TensorMmapBridge &)=delete`
- Source: `include/tensor/tensor_mmap_bridge.h`:115
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TensorMmapBridge &): n/a

#### `std::unique_ptr< TensorMmapBridge > buildFromFd(const storage::TTTrain &train, int fd, std::size_t byte_offset=0)`
- Source: `include/tensor/tensor_mmap_bridge.h`:168
- Brief: Build a bridge using MAP_SHARED on a backing file descriptor.
- Parameters:
  - `train` (const storage::TTTrain &): Decomposed TT-train whose float data populates the map.
  - `fd` (int): Open read-only file descriptor for the backing SST file. Pass -1 to always use the MAP_ANONYMOUS fallback.
  - `byte_offset` (std::size_t): Byte offset inside fd where the TT data starts.
- Details: When fd is a valid open file descriptor (≥ 0) and the platform supports mmap(MAP_SHARED), each TT-core region is mapped directly from the file at the given byte_offset without any memcpy. This is the production zero-copy path for SST-resident TT-trains. Ownership: the caller retains ownership of fd; the bridge does not close it. Regions mapped with MAP_SHARED are tracked as externally_owned = true (the destructor calls munmap but NOT close). PERMANENT FALLBACK NOTE: When fd < 0, or when the platform does not support mmap(MAP_SHARED), the call transparently falls back to buildFromTrain(train) (MAP_ANONYMOUS memcpy). train Decomposed TT-train whose float data populates the map. fd Open read-only file descriptor for the backing SST file. Pass -1 to always use the MAP_ANONYMOUS fallback. byte_offset Byte offset inside fd where the TT data starts.

#### `std::unique_ptr< TensorMmapBridge > buildFromTrain(const storage::TTTrain &train)`
- Source: `include/tensor/tensor_mmap_bridge.h`:143
- Brief: Build a bridge from a TTTrain using MAP_ANONYMOUS + memcpy.
- Parameters:
  - `train` (const storage::TTTrain &): n/a
- Details: Page-pins each TT-core array in an anonymous mmap region so that the GGML bridge can reference data pointers without holding the index lock. When an SST-map function is injected via setSstMapFn(), the zero-copy MAP_SHARED path is used for any core for which the function returns a non-null pointer. PERMANENT FALLBACK NOTE: This is the always-available fallback path. For zero-copy MAP_SHARED over real SST file pages, inject a SstMapFn via setSstMapFn() or use buildFromFd() when a backing file descriptor is available.

#### `void clearSstMapFn()`
- Source: `include/tensor/tensor_mmap_bridge.h`:199
- Brief: Clear the SST page-map backend. Falls back to MAP_ANONYMOUS+memcpy.
- Parameters: none
- Details: static Calls: lk(), sstMapFnMutex(), sstMapFnStorage().

#### `std::size_t coreCount() const noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:74
- Brief: Number of TT-cores (equals the order of the represented tensor).
- Parameters: none

#### `bool isLocked() const noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:90
- Brief: Whether mlock() succeeded for at least one region.
- Parameters: none
- Details: Returns false when running in environments where RLIMIT_MEMLOCK is 0 (e.g. unprivileged CI containers). Data pointers remain valid regardless; only swapability is affected.

#### `std::size_t lockedRegions() const noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:93
- Brief: Number of regions for which mlock() succeeded.
- Parameters: none

#### `TensorMmapBridge & operator=(TensorMmapBridge &&) noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:119
- Brief: n/a
- Parameters:
  - `other` (TensorMmapBridge &&): n/a

#### `TensorMmapBridge & operator=(const TensorMmapBridge &)=delete`
- Source: `include/tensor/tensor_mmap_bridge.h`:116
- Brief: n/a
- Parameters:
  - `<unnamed>` (const TensorMmapBridge &): n/a

#### `void release() noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:107
- Brief: Release all pinned regions early.
- Parameters: none
- Details: After release(), all pointers from slices() are invalid. Calling release() multiple times is safe.

#### `void setSstMapFn(SstMapFn fn)`
- Source: `include/tensor/tensor_mmap_bridge.h`:197
- Brief: Inject the SST page-map backend (STUB #270). Thread-safe.
- Parameters:
  - `fn` (SstMapFn): Input parameter.
- Details: static fn Input parameter. Calls: lk(), sstMapFnMutex(), sstMapFnStorage(), std::move().

#### `const std::vector< MmapCoreSlice > & slices() const noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:69
- Brief: All pinned core slices, in TT-core order (core 0 … core d-1).
- Parameters: none

#### `std::size_t totalBytes() const noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:79
- Brief: Total bytes across all pinned regions.
- Parameters: none

#### `~TensorMmapBridge() noexcept`
- Source: `include/tensor/tensor_mmap_bridge.h`:113
- Brief: n/a
- Parameters: none

### themis::tensor::TensorNetworkGraph

#### `bool addEdge(TensorGraphEdge edge)`
- Source: `include/tensor/hiss_structural_search.h`:47
- Brief: Add Edge.
- Parameters:
  - `edge` (TensorGraphEdge): Input parameter.
- Return: True when the operation succeeds.
- Details: edge Input parameter. True when the operation succeeds. Calls: size(), std::any_of(), begin(), end(), push_back(), std::move().

#### `std::size_t addNode(TensorGraphNode node)`
- Source: `include/tensor/hiss_structural_search.h`:46
- Brief: Add Node.
- Parameters:
  - `node` (TensorGraphNode): Input parameter.
- Return: Return value.
- Details: node Input parameter. Return value. Calls: push_back(), std::move(), size().

#### `std::size_t edgeCount() const noexcept`
- Source: `include/tensor/hiss_structural_search.h`:50
- Brief: n/a
- Parameters: none

#### `const std::vector< TensorGraphEdge > & edges() const noexcept`
- Source: `include/tensor/hiss_structural_search.h`:52
- Brief: n/a
- Parameters: none

#### `std::vector< std::size_t > neighbors(std::size_t node_index) const`
- Source: `include/tensor/hiss_structural_search.h`:55
- Brief: n/a
- Parameters:
  - `node_index` (std::size_t): n/a

#### `std::size_t nodeCount() const noexcept`
- Source: `include/tensor/hiss_structural_search.h`:49
- Brief: n/a
- Parameters: none

#### `const std::vector< TensorGraphNode > & nodes() const noexcept`
- Source: `include/tensor/hiss_structural_search.h`:51
- Brief: n/a
- Parameters: none

#### `bool rerouteEdge(std::size_t from, std::size_t to, const std::string &new_topology)`
- Source: `include/tensor/hiss_structural_search.h`:54
- Brief: Reroute Edge.
- Parameters:
  - `from` (std::size_t): Input parameter.
  - `to` (std::size_t): Input parameter.
  - `new_topology` (const std::string &): Input parameter.
- Return: True when the operation succeeds.
- Details: from Input parameter. to Input parameter. new_topology Input parameter. True when the operation succeeds. Implements rerouteEdge without additional internal calls.

### themis::tensor::TensorTrainCore

#### `TensorTrainCore()`
- Source: `include/tensor/tensor_compat.h`:30
- Brief: n/a
- Parameters: none

#### `operator const themis::storage::TTTrain &() const`
- Source: `include/tensor/tensor_compat.h`:33
- Brief: n/a
- Parameters: none

#### `operator themis::storage::TTTrain &()`
- Source: `include/tensor/tensor_compat.h`:34
- Brief: n/a
- Parameters: none

### themis::tensor::TensorWorkflowObservability

#### `TensorWorkflowHealthSummary evaluateSlo(const TensorWorkflowSloConfig &cfg) const`
- Source: `include/tensor/tensor_workflow_observability.h`:59
- Brief: n/a
- Parameters:
  - `cfg` (const TensorWorkflowSloConfig &): n/a

#### `std::string exportPrometheusText() const`
- Source: `include/tensor/tensor_workflow_observability.h`:58
- Brief: n/a
- Parameters: none

#### `double percentile95(std::vector< double > values)`
- Source: `include/tensor/tensor_workflow_observability.h`:62
- Brief: Percentile95.
- Parameters:
  - `values` (std::vector< double >): Input parameter.
- Return: Return value.
- Details: values Input parameter. Return value. Calls: empty(), std::sort(), begin(), end(), std::floor(), size().

#### `void recordCompressionLatency(double latency_ms)`
- Source: `include/tensor/tensor_workflow_observability.h`:55
- Brief: Record Compression Latency.
- Parameters:
  - `latency_ms` (double): Input parameter.
- Details: latency_ms Input parameter. Calls: lock(), push_back().

#### `void recordGpuDispatch(bool used_gpu, bool used_fallback, bool error)`
- Source: `include/tensor/tensor_workflow_observability.h`:54
- Brief: Record Gpu Dispatch.
- Parameters:
  - `used_gpu` (bool): Input parameter.
  - `used_fallback` (bool): Input parameter.
  - `error` (bool): Input parameter.
- Details: used_gpu Input parameter. used_fallback Input parameter. error Input parameter. Calls: lock().

#### `void recordPersistenceOp(double latency_ms, bool success)`
- Source: `include/tensor/tensor_workflow_observability.h`:51
- Brief: Record Persistence Op.
- Parameters:
  - `latency_ms` (double): Input parameter.
  - `success` (bool): Input parameter.
- Details: latency_ms Input parameter. success Input parameter. Calls: lock(), push_back().

#### `void recordRoutingLatency(double latency_ms)`
- Source: `include/tensor/tensor_workflow_observability.h`:56
- Brief: Record Routing Latency.
- Parameters:
  - `latency_ms` (double): Input parameter.
- Details: latency_ms Input parameter. Calls: lock(), push_back().

#### `void recordTrainingLatency(double latency_ms)`
- Source: `include/tensor/tensor_workflow_observability.h`:53
- Brief: Record Training Latency.
- Parameters:
  - `latency_ms` (double): Input parameter.
- Details: latency_ms Input parameter. Calls: lock(), push_back().

#### `void recordTrainingTransition(TrainingState state)`
- Source: `include/tensor/tensor_workflow_observability.h`:52
- Brief: Record Training Transition.
- Parameters:
  - `state` (TrainingState): Input parameter.
- Details: state Input parameter. Calls: lock().

### themis::tensor::UTRConverter

#### `void clearEmbedFn()`
- Source: `include/tensor/utr_converter.h`:137
- Brief: Clear the bridge; lexical encoding still requires allow_lexical_fallback.
- Parameters: none
- Details: Clear Embed Fn. Calls: lk().

#### `void clearImageEmbedFn()`
- Source: `include/tensor/utr_converter.h`:165
- Brief: Revert fromImage() to the built-in raw-pixel fallback.
- Parameters: none
- Details: Clear Image Embed Fn. Calls: lk().

#### `void clearImageEncoder()`
- Source: `include/tensor/utr_converter.h`:212
- Brief: Clear Image Encoder.
- Parameters: none
- Details: Clear the registered image encoder; fromImage() reverts to the ImageEmbedFn bridge tier or the built-in patch-statistics encoder. Calls: lk(), reset().

#### `void clearTextEncoder()`
- Source: `include/tensor/utr_converter.h`:190
- Brief: Clear Text Encoder.
- Parameters: none
- Details: Clear the registered text encoder; lexical encoding still requires UTRConfig::allow_lexical_fallback when no bridge is available. Calls: lk(), reset().

#### `nlohmann::json documentMetadata(const HTTrain &encoded)`
- Source: `include/tensor/utr_converter.h`:320
- Brief: Serialize document-embedding quality as result metadata.
- Parameters:
  - `encoded` (const HTTrain &): HT representation returned by fromDocument().
- Return: JSON with embedding_quality, degraded, and degradation_reason. Lexical fallback is reported as degraded with reason "lexical_fallback"; other encoders are not described as semantic unless they report semantic quality.
- Details: encoded HT representation returned by fromDocument(). JSON with embedding_quality, degraded, and degradation_reason. Lexical fallback is reported as degraded with reason "lexical_fallback"; other encoders are not described as semantic unless they report semantic quality.

#### `tensor::HTTrain fromDocument(const std::string &text, DocumentStructureHint hint=DocumentStructureHint::PARAGRAPHS, const UTRConfig &cfg={})`
- Source: `include/tensor/utr_converter.h`:308
- Brief: Encode a document as a hierarchical TT (HTTrain).
- Parameters:
  - `text` (const std::string &): Input parameter.
  - `hint` (DocumentStructureHint): Input parameter.
  - `cfg` (const UTRConfig &): Input parameter.
- Return: HTTrain encoding the document, including embedding quality and degraded-state metadata.
- Throws:
  - std::invalid_argument: if text is empty or produces no segments.
  - std::runtime_error: if the active EmbedFn or ITextEncoder returns a vector of the wrong size, or no provider is available and lexical fallback is not explicitly enabled, or if cfg.require_embedding_provider is true or production mode is active.
  - std::invalid_argument: if an error occurs.
  - std::runtime_error: if an error occurs.
- Details: ============================================================================ UTRConverter::fromDocument ============================================================================ The document is split into segments (paragraphs or sentences depending on hint). Each segment is encoded as a fixed-length embedding vector. The encoding tier is selected by priority: Registered ITextEncoder (if isAvailable()) Injected EmbedFn bridge (STUB #257) Built-in lexical encoder only when cfg.allow_lexical_fallback is true outside production mode; it is marked degraded in result metadata. The resulting segment × embed_dim matrix is decomposed via HT-SVD into an HTTrain. text Raw document text (UTF-8). hint Segmentation strategy. cfg UTR configuration; lexical fallback is denied unless allow_lexical_fallback is true. HTTrain encoding the document, including embedding quality and degraded-state metadata. std::invalid_argument if text is empty or produces no segments. std::runtime_error if the active EmbedFn or ITextEncoder returns a vector of the wrong size, or no provider is available and lexical fallback is not explicitly enabled, or if cfg.require_embedding_provider is true or production mode is active. Production mode rejects lexical fallback even when explicitly enabled in cfg. text Input parameter. hint Input parameter. cfg Input parameter. Return value. std::invalid_argument if an error occurs. std::runtime_error if an error occurs. Calls: empty(), splitSentences(), splitParagraphs(), size(), resize(), lk(), isAvailable(), reserve().

#### `storage::TTTrain fromGeospatial(const RasterGrid &grid, const UTRConfig &cfg={})`
- Source: `include/tensor/utr_converter.h`:230
- Brief: Encode a geospatial raster grid as a TT-train.
- Parameters:
  - `grid` (const RasterGrid &): Input parameter.
  - `cfg` (const UTRConfig &): Input parameter.
- Return: TT-train encoding the geospatial field.
- Throws:
  - std::invalid_argument: if grid is empty or cell_size_deg ≤ 0.
  - std::invalid_argument: if an error occurs.
- Details: ============================================================================ UTRConverter::fromGeospatial ============================================================================ The grid is treated as a 2-D tensor T ∈ ℝ^{rows × cols} and decomposed via TT-SVD after Hilbert-curve reordering on a power-of-two square grid. grid Input raster grid (rows × cols scalar values). cfg UTR configuration (eps, max_rank). TT-train encoding the geospatial field. std::invalid_argument if grid is empty or cell_size_deg ≤ 0. grid Input parameter. cfg Input parameter. Return value. std::invalid_argument if an error occurs. Calls: size(), std::to_string(), max(), lowest(), std::min(), std::max(), normalised(), clampf().

#### `storage::TTTrain fromImage(const std::vector< float > &pixels, std::size_t h, std::size_t w, std::size_t c, const UTRConfig &cfg={})`
- Source: `include/tensor/utr_converter.h`:273
- Brief: Encode pixel data as a TT-train.
- Parameters:
  - `pixels` (const std::vector< float > &): Input parameter.
  - `h` (std::size_t): Input parameter.
  - `w` (std::size_t): Input parameter.
  - `c` (std::size_t): Input parameter.
  - `cfg` (const UTRConfig &): Input parameter.
- Return: TT-train encoding the image tensor.
- Throws:
  - std::invalid_argument: if h, w, or c is 0 or pixels.size() != h*w*c.
  - std::runtime_error: if a registered IImageEncoder produces an empty TTTrain (fail-closed on encoder contract violation).
  - std::invalid_argument: if an error occurs.
  - std::runtime_error: if an error occurs.
- Details: ============================================================================ UTRConverter::fromImage ============================================================================ Input shape is (h × w × c) stored in row-major HWC order. Values are normalised to [0, 1] before patch-statistics extraction and TT decomposition. If a learned IImageEncoder is registered and isAvailable(), it is used in preference to the built-in patch-statistics encoder. pixels Flat HWC float values (length = h × w × c). h Image height in pixels. w Image width in pixels. c Number of channels (1 = grayscale, 3 = RGB, etc.) cfg UTR configuration. TT-train encoding the image tensor. std::invalid_argument if h, w, or c is 0 or pixels.size() != h*w*c. std::runtime_error if a registered IImageEncoder produces an empty TTTrain (fail-closed on encoder contract violation). pixels Input parameter. h Input parameter. w Input parameter. c Input parameter. cfg Input parameter. Return value. std::invalid_argument if an error occurs. std::runtime_error if an error occurs. Calls: size(), std::to_string(), lk(), isAvailable(), encode(), empty(), std::string(), description().

#### `HyperIndexTensor fromTabular(const std::string &tenant_id, const std::vector< ColumnSchema > &schema, const std::vector< TableRow > &rows, const UTRConfig &cfg={})`
- Source: `include/tensor/utr_converter.h`:246
- Brief: Encode tabular data as a HyperIndexTensor (TT-encoded co-occurrence).
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `schema` (const std::vector< ColumnSchema > &): Input parameter.
  - `rows` (const std::vector< TableRow > &): Input parameter.
  - `cfg` (const UTRConfig &): Input parameter.
- Return: HyperIndexTensor encoding cross-column relationships.
- Throws:
  - std::invalid_argument: if schema has < 2 columns or rows is empty.
- Details: ============================================================================ UTRConverter::fromTabular ============================================================================ Delegates to HyperIndexBuilder::fromSchema(). tenant_id Owning tenant. schema Column descriptors. rows Data rows. cfg UTR configuration. HyperIndexTensor encoding cross-column relationships. std::invalid_argument if schema has < 2 columns or rows is empty. tenant_id Identifier of the tenant. schema Input parameter. rows Input parameter. cfg Input parameter. Return value. Calls: HyperIndexBuilder::fromSchema().

#### `EmbedFn getEmbedFn()`
- Source: `include/tensor/utr_converter.h`:140
- Brief: Returns the currently installed EmbedFn, or an empty std::function if none.
- Parameters: none
- Return: Return value.
- Details: Get Embed Fn. Return value. Calls: lk().

#### `ImageEmbedFn getImageEmbedFn()`
- Source: `include/tensor/utr_converter.h`:168
- Brief: Returns the currently installed ImageEmbedFn, or an empty std::function.
- Parameters: none
- Return: Return value.
- Details: Get Image Embed Fn. Return value. Calls: lk().

#### `std::shared_ptr< IImageEncoder > getImageEncoder()`
- Source: `include/tensor/utr_converter.h`:215
- Brief: Returns the currently registered IImageEncoder, or nullptr if none.
- Parameters: none
- Return: Return value.
- Details: Get Image Encoder. Return value. Calls: lk().

#### `std::shared_ptr< ITextEncoder > getTextEncoder()`
- Source: `include/tensor/utr_converter.h`:193
- Brief: Returns the currently registered ITextEncoder, or nullptr if none.
- Parameters: none
- Return: Return value.
- Details: Get Text Encoder. Return value. Calls: lk().

#### `void setEmbedFn(EmbedFn fn)`
- Source: `include/tensor/utr_converter.h`:134
- Brief: Replace the FNV-1a hash-projection fallback with a real encoder.
- Parameters:
  - `fn` (EmbedFn): Input parameter.
- Details: Set Embed Fn. fn Input parameter. Calls: lk(), std::move().

#### `void setImageEmbedFn(ImageEmbedFn fn)`
- Source: `include/tensor/utr_converter.h`:162
- Brief: Replace the raw-pixel TT encoding with a real patch-embedding backend.
- Parameters:
  - `fn` (ImageEmbedFn): Input parameter.
- Details: Set Image Embed Fn. fn Input parameter. Calls: lk(), std::move().

#### `void setImageEncoder(std::shared_ptr< IImageEncoder > encoder)`
- Source: `include/tensor/utr_converter.h`:208
- Brief: Register a learned or high-quality image encoder.
- Parameters:
  - `encoder` (std::shared_ptr< IImageEncoder >): Input parameter.
- Details: Set Image Encoder. The encoder replaces the built-in patch-statistics fallback in fromImage(). If encoder->isAvailable() returns false at call time, the system falls back to the ImageEmbedFn bridge (if set) or the built-in patch-statistics encoder. Pass nullptr to clear any previously registered encoder. encoder Shared pointer to an IImageEncoder implementation, or nullptr to clear. encoder Input parameter. Calls: lk(), std::move().

#### `void setTextEncoder(std::shared_ptr< ITextEncoder > encoder)`
- Source: `include/tensor/utr_converter.h`:186
- Brief: Register a learned or high-quality text encoder.
- Parameters:
  - `encoder` (std::shared_ptr< ITextEncoder >): Input parameter.
- Details: ============================================================================ Encoder object registration — ITextEncoder / IImageEncoder ============================================================================ The encoder replaces the built-in lexical fallback in fromDocument(). If encoder->isAvailable() returns false at call time, the system falls back to the EmbedFn bridge (if set) or the built-in lexical encoder. Pass nullptr to clear any previously registered encoder. encoder Shared pointer to an ITextEncoder implementation, or nullptr to clear. encoder Input parameter. Calls: lk(), std::move().

### themis::tensor::bench

#### `Args({1000, 1, 0, 2}) -> Args({1000, 10, 0, 2}) ->Args({10000, 1, 0, 2}) ->Args({10000, 10, 0, 2}) ->Args({50000, 1, 0, 2}) ->Args({50000, 10, 0, 2}) ->Args({1000, 1, 0, 4}) ->Args({1000, 1, 1, 2}) ->Args({1000, 1, 1, 4}) ->Args({1000, 10, 0, 4}) ->Args({1000, 10, 1, 2}) ->Args({1000, 10, 1, 4}) ->Args({10000, 1, 0, 4}) ->Args({10000, 1, 1, 2}) ->Args({10000, 1, 1, 4}) ->Args({10000, 10, 0, 4}) ->Args({10000, 10, 1, 2}) ->Args({10000, 10, 1, 4}) ->Args({50000, 1, 0, 4}) ->Args({50000, 1, 1, 2}) ->Args({50000, 1, 1, 4}) ->Args({50000, 10, 0, 4}) ->Args({50000, 10, 1, 2}) ->Args({50000, 10, 1, 4}) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:438
- Brief: n/a
- Parameters:
  - `<unnamed>` ({1000, 1, 0, 2}): n/a

#### `BENCHMARK(BM_CompressionStrategy_TTSVDDecomposition) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:732
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_CompressionStrategy_TTSVDDecomposition): n/a

#### `BENCHMARK(BM_RedundancyDetection_SimilarityBased) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:876
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_RedundancyDetection_SimilarityBased): n/a

#### `BENCHMARK(BM_RoutingStrategy_QualityBased) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:774
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_RoutingStrategy_QualityBased): n/a

#### `BENCHMARK(BM_RoutingStrategy_ShardAware) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:817
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_RoutingStrategy_ShardAware): n/a

#### `BENCHMARK(BM_TensorIngestionBridge_DecomposeRankOne1024) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:80
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_TensorIngestionBridge_DecomposeRankOne1024): n/a

#### `BENCHMARK_DEFINE_F(TensorGraphSearchMatrixFixture, ExactTop10)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:412
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorGraphSearchMatrixFixture): n/a
  - `<unnamed>` (ExactTop10): n/a

#### `BENCHMARK_DEFINE_F(TensorGraphSearchMatrixFixture, FingerprintTop10)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:464
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorGraphSearchMatrixFixture): n/a
  - `<unnamed>` (FingerprintTop10): n/a

#### `BENCHMARK_F(TensorPipelineFixture, AdapterRepositoryFindSimilar)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:562
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (AdapterRepositoryFindSimilar): n/a

#### `BENCHMARK_F(TensorPipelineFixture, AdapterRepositoryStore)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:544
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (AdapterRepositoryStore): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FederatedShardSummarization_10Shards)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:627
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FederatedShardSummarization_10Shards): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FederatedShardSummarization_3Shards)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:594
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FederatedShardSummarization_3Shards): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FingerprintGraphAddAdapter)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:518
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FingerprintGraphAddAdapter): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilarByFingerprint_Top10)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:377
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FingerprintGraphFindSimilarByFingerprint_Top10): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilar_Top10)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:327
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FingerprintGraphFindSimilar_Top10): n/a

#### `BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilar_Top100)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:352
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (FingerprintGraphFindSimilar_Top100): n/a

#### `BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_AdapterScope)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:203
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (MidLayerPlanning_AdapterScope): n/a

#### `BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_PackageScope)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:232
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (MidLayerPlanning_PackageScope): n/a

#### `BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_ShardScope)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:259
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (MidLayerPlanning_ShardScope): n/a

#### `BENCHMARK_F(TensorPipelineFixture, MidLayerSummarization_SingleScope)(benchmark`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:291
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorPipelineFixture): n/a
  - `<unnamed>` (MidLayerSummarization_SingleScope): n/a

#### `void BM_CompressionStrategy_TTSVDDecomposition(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:670
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_RedundancyDetection_SimilarityBased(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:823
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_RoutingStrategy_QualityBased(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:738
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_RoutingStrategy_ShardAware(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:776
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_TensorIngestionBridge_DecomposeRankOne1024(benchmark::State &state)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:48
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `bool hasExpectedPlan(const TensorLayerPlan &plan, TensorLayerKind expected_kind)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:195
- Brief: n/a
- Parameters:
  - `plan` (const TensorLayerPlan &): n/a
  - `expected_kind` (TensorLayerKind): n/a

#### `TensorTrainCore makeSyntheticTrain(std::uint32_t seed)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:44
- Brief: n/a
- Parameters:
  - `seed` (std::uint32_t): n/a

#### `TensorTrainCore makeSyntheticTrain(std::uint32_t seed, const std::vector< std::size_t > &mode_sizes, std::size_t rank)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:19
- Brief: n/a
- Parameters:
  - `seed` (std::uint32_t): n/a
  - `mode_sizes` (const std::vector< std::size_t > &): n/a
  - `rank` (std::size_t): n/a

### themis::tensor::bench::TensorGraphSearchMatrixFixture

#### `void SetUp(const ::benchmark::State &state) override`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:125
- Brief: n/a
- Parameters:
  - `state` (const ::benchmark::State &): n/a

### themis::tensor::bench::TensorPipelineFixture

#### `void SetUp(const ::benchmark::State &) override`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ::benchmark::State &): n/a

#### `void TearDown(const ::benchmark::State &) override`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:102
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ::benchmark::State &): n/a

#### `void populateAdapters(int count)`
- Source: `benchmarks/tensor/bench_tensor_integration_baseline.cpp`:107
- Brief: n/a
- Parameters:
  - `count` (int): n/a

### themis::tensor::detail::DreamManifestValidator

#### `void checkJson(const Json &value, unsigned depth=0)`
- Source: `src/tensor/dream_manifest_validator.h`:56
- Brief: n/a
- Parameters:
  - `value` (const Json &): n/a
  - `depth` (unsigned): n/a

#### `void checkSchema(const Json &schema, unsigned depth=0)`
- Source: `src/tensor/dream_manifest_validator.h`:25
- Brief: n/a
- Parameters:
  - `schema` (const Json &): n/a
  - `depth` (unsigned): n/a

#### `bool dateTime(const std::string &value)`
- Source: `src/tensor/dream_manifest_validator.h`:69
- Brief: n/a
- Parameters:
  - `value` (const std::string &): n/a

#### `void require(bool condition, const std::string &reason)`
- Source: `src/tensor/dream_manifest_validator.h`:19
- Brief: n/a
- Parameters:
  - `condition` (bool): n/a
  - `reason` (const std::string &): n/a

#### `void validate(const Json &manifest)`
- Source: `src/tensor/dream_manifest_validator.h`:197
- Brief: n/a
- Parameters:
  - `manifest` (const Json &): n/a

#### `void validate(const Json &value, const Json &schema, const Json &root, const std::string &path, unsigned depth=0)`
- Source: `src/tensor/dream_manifest_validator.h`:122
- Brief: n/a
- Parameters:
  - `value` (const Json &): n/a
  - `schema` (const Json &): n/a
  - `root` (const Json &): n/a
  - `path` (const std::string &): n/a
  - `depth` (unsigned): n/a

### themis::tensor::test

#### `TEST(AdaptiveRoutingTest, ConcurrentOutcomesAndRoutingAreSafe)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:662
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdaptiveRoutingTest): n/a
  - `<unnamed>` (ConcurrentOutcomesAndRoutingAreSafe): n/a

#### `TEST(AdaptiveRoutingTest, CopiesKeepIndependentMetricSnapshots)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:642
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdaptiveRoutingTest): n/a
  - `<unnamed>` (CopiesKeepIndependentMetricSnapshots): n/a

#### `TEST(AdaptiveRoutingTest, RecordOutcome)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:582
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdaptiveRoutingTest): n/a
  - `<unnamed>` (RecordOutcome): n/a

#### `TEST(AdaptiveRoutingTest, UsesFiniteBaselineAndDeterministicScoring)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:600
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdaptiveRoutingTest): n/a
  - `<unnamed>` (UsesFiniteBaselineAndDeterministicScoring): n/a

#### `TEST(CompressionFactoryTest, ConcurrentCreateAndReplacementRemainValid)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:366
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionFactoryTest): n/a
  - `<unnamed>` (ConcurrentCreateAndReplacementRemainValid): n/a

#### `TEST(CompressionFactoryTest, CreateInvalidStrategy)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:329
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionFactoryTest): n/a
  - `<unnamed>` (CreateInvalidStrategy): n/a

#### `TEST(CompressionFactoryTest, CreateValidStrategies)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:317
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionFactoryTest): n/a
  - `<unnamed>` (CreateValidStrategies): n/a

#### `TEST(CompressionFactoryTest, RegisteredHandlesRetainSafeSharedOwnershipOnReplacement)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:334
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionFactoryTest): n/a
  - `<unnamed>` (RegisteredHandlesRetainSafeSharedOwnershipOnReplacement): n/a

#### `TEST(CompressionStrategyTest, HashingDoesNotReportUnsupportedCompression)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:295
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (HashingDoesNotReportUnsupportedCompression): n/a

#### `TEST(CompressionStrategyTest, QuantizationDoesNotReportUnsupportedCompression)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:245
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (QuantizationDoesNotReportUnsupportedCompression): n/a

#### `TEST(CompressionStrategyTest, QuantizationINT16)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:264
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (QuantizationINT16): n/a

#### `TEST(CompressionStrategyTest, SamplingDoesNotReportUnsupportedCompression)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:273
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (SamplingDoesNotReportUnsupportedCompression): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionBasic)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:114
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionBasic): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionEstimate)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:217
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionEstimate): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionRejectsInvalidEpsilon)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionRejectsInvalidEpsilon): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionRejectsInvalidShapeRankAndNonFiniteInput)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:179
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionRejectsInvalidShapeRankAndNonFiniteInput): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionRejectsModeProductOverflow)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:204
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionRejectsModeProductOverflow): n/a

#### `TEST(CompressionStrategyTest, TTDecompositionReportsAndRejectsToleranceViolation)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:142
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTDecompositionReportsAndRejectsToleranceViolation): n/a

#### `TEST(CompressionStrategyTest, TTTrainRecompressionFailsWithoutSyntheticMetrics)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:228
- Brief: n/a
- Parameters:
  - `<unnamed>` (CompressionStrategyTest): n/a
  - `<unnamed>` (TTTrainRecompressionFailsWithoutSyntheticMetrics): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RecoversPendingMutationBeforeNextWrite)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:166
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RecoversPendingMutationBeforeNextWrite): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RehydratePreservesOtherTenantsAndRejectsCorruptEntries)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:206
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RehydratePreservesOtherTenantsAndRejectsCorruptEntries): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RehydrateRejectsDecodedShapeMismatch)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:271
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RehydrateRejectsDecodedShapeMismatch): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RehydrateRejectsMalformedTrainWithoutReplacingGraph)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:223
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RehydrateRejectsMalformedTrainWithoutReplacingGraph): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RehydratesAcrossRestartSimulation)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:146
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RehydratesAcrossRestartSimulation): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RejectsAmbiguousJournalsBeforeFurtherWrites)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:187
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RejectsAmbiguousJournalsBeforeFurtherWrites): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RejectsCrossTenantGraphKeyCollision)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:307
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RejectsCrossTenantGraphKeyCollision): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RejectsInconsistentTrainShapes)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:242
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RejectsInconsistentTrainShapes): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, RejectsJournalDeletingAnotherNamespace)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:291
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (RejectsJournalDeletingAnotherNamespace): n/a

#### `TEST(PersistentTensorFingerprintGraphTest, SaveLoadRemoveAndTenantIsolation)`
- Source: `tests/tensor/test_persistent_tensor_fingerprint_graph.cpp`:117
- Brief: n/a
- Parameters:
  - `<unnamed>` (PersistentTensorFingerprintGraphTest): n/a
  - `<unnamed>` (SaveLoadRemoveAndTenantIsolation): n/a

#### `TEST(PrioritizationTest, CostBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:534
- Brief: n/a
- Parameters:
  - `<unnamed>` (PrioritizationTest): n/a
  - `<unnamed>` (CostBased): n/a

#### `TEST(PrioritizationTest, RankBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:492
- Brief: n/a
- Parameters:
  - `<unnamed>` (PrioritizationTest): n/a
  - `<unnamed>` (RankBased): n/a

#### `TEST(PrioritizationTest, RankBasedParsesStrictUtcTimestamps)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:504
- Brief: n/a
- Parameters:
  - `<unnamed>` (PrioritizationTest): n/a
  - `<unnamed>` (RankBasedParsesStrictUtcTimestamps): n/a

#### `TEST(PrioritizationTest, SimilarityBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:471
- Brief: n/a
- Parameters:
  - `<unnamed>` (PrioritizationTest): n/a
  - `<unnamed>` (SimilarityBased): n/a

#### `TEST(RedundancyDetectionTest, CompositeDetector)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:871
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (CompositeDetector): n/a

#### `TEST(RedundancyDetectionTest, CompositeMetricsStayBoundedForDenseMatches)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:909
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (CompositeMetricsStayBoundedForDenseMatches): n/a

#### `TEST(RedundancyDetectionTest, CompositeRejectsInvalidStrategiesAndWeights)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:884
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (CompositeRejectsInvalidStrategiesAndWeights): n/a

#### `TEST(RedundancyDetectionTest, ContentHashDetector)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:775
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (ContentHashDetector): n/a

#### `TEST(RedundancyDetectionTest, DenseEmbeddingMatchesCountCandidatesNotPairs)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:820
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (DenseEmbeddingMatchesCountCandidatesNotPairs): n/a

#### `TEST(RedundancyDetectionTest, DenseSimilarityMatchesCountCandidatesNotPairs)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:756
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (DenseSimilarityMatchesCountCandidatesNotPairs): n/a

#### `TEST(RedundancyDetectionTest, EmbeddingBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:798
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (EmbeddingBased): n/a

#### `TEST(RedundancyDetectionTest, MetadataBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:837
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (MetadataBased): n/a

#### `TEST(RedundancyDetectionTest, SimilarityBased)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:726
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyDetectionTest): n/a
  - `<unnamed>` (SimilarityBased): n/a

#### `TEST(RedundancyFactoryTest, CreateDetectors)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:930
- Brief: n/a
- Parameters:
  - `<unnamed>` (RedundancyFactoryTest): n/a
  - `<unnamed>` (CreateDetectors): n/a

#### `TEST(RoutingFactoryTest, CreateValidPrioritizationStrategies)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:711
- Brief: n/a
- Parameters:
  - `<unnamed>` (RoutingFactoryTest): n/a
  - `<unnamed>` (CreateValidPrioritizationStrategies): n/a

#### `TEST(RoutingFactoryTest, CreateValidRoutingStrategies)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:700
- Brief: n/a
- Parameters:
  - `<unnamed>` (RoutingFactoryTest): n/a
  - `<unnamed>` (CreateValidRoutingStrategies): n/a

#### `TEST(RoutingStrategyTest, QualityBasedRouting)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:547
- Brief: n/a
- Parameters:
  - `<unnamed>` (RoutingStrategyTest): n/a
  - `<unnamed>` (QualityBasedRouting): n/a

#### `TEST(RoutingStrategyTest, ShardAwareRouting)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:565
- Brief: n/a
- Parameters:
  - `<unnamed>` (RoutingStrategyTest): n/a
  - `<unnamed>` (ShardAwareRouting): n/a

#### `TEST(TensorAccelerationTest, CompressionAndRoutingMatchCpuReference)`
- Source: `tests/tensor/test_tensor_acceleration_observability.cpp`:11
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorAccelerationTest): n/a
  - `<unnamed>` (CompressionAndRoutingMatchCpuReference): n/a

#### `TEST(TensorAccelerationTest, EmptyInputsAreSuccessfulAndDistinguishable)`
- Source: `tests/tensor/test_tensor_acceleration_observability.cpp`:62
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorAccelerationTest): n/a
  - `<unnamed>` (EmptyInputsAreSuccessfulAndDistinguishable): n/a

#### `TEST(TensorAccelerationTest, InvalidInputsHaveExplicitFailureState)`
- Source: `tests/tensor/test_tensor_acceleration_observability.cpp`:34
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorAccelerationTest): n/a
  - `<unnamed>` (InvalidInputsHaveExplicitFailureState): n/a

#### `TEST(TensorContractHardening, TNCH01_ReshapePreservesElements)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:139
- Brief: TNCH-01: Reshape preserving element count succeeds.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH01_ReshapePreservesElements): n/a

#### `TEST(TensorContractHardening, TNCH02_ReshapeMismatchError)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:149
- Brief: TNCH-02: Reshape changing element count raises SHAPE_MISMATCH.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH02_ReshapeMismatchError): n/a

#### `TEST(TensorContractHardening, TNCH03_SliceViewZeroCopy)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:160
- Brief: TNCH-03: Slice view creation is zero-copy (same underlying pointer).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH03_SliceViewZeroCopy): n/a

#### `TEST(TensorContractHardening, TNCH04_EmptyTensorIsValid)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:178
- Brief: TNCH-04: Empty tensor (a dimension = 0) is valid per contract.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH04_EmptyTensorIsValid): n/a

#### `TEST(TensorContractHardening, TNCH05_CpuGpuResultsAgree)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:193
- Brief: TNCH-05: CPU and GPU results agree within kDeviceDispatchToleranceF32.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH05_CpuGpuResultsAgree): n/a

#### `TEST(TensorContractHardening, TNCH06_GpuUnavailableFallbackToCpu)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:209
- Brief: TNCH-06: When GPU is unavailable, dispatch falls back to CPU.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH06_GpuUnavailableFallbackToCpu): n/a

#### `TEST(TensorContractHardening, TNCH07_DeviceSelectionO1)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:215
- Brief: TNCH-07: Device selection decision completes in O(1) (mock is synchronous).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH07_DeviceSelectionO1): n/a

#### `TEST(TensorContractHardening, TNCH08_CpuAlwaysAvailable)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:225
- Brief: TNCH-08: CPU device is always available (no DEVICE_UNAVAILABLE on CPU path).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH08_CpuAlwaysAvailable): n/a

#### `TEST(TensorContractHardening, TNCH09_OwningTensorRaii)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:239
- Brief: TNCH-09: Owning tensor frees data on destruction (RAII mock check).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH09_OwningTensorRaii): n/a

#### `TEST(TensorContractHardening, TNCH10_SliceNoCopy)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:252
- Brief: TNCH-10: Slice view does not copy data.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH10_SliceNoCopy): n/a

#### `TEST(TensorContractHardening, TNCH11_ViewLifetimeTracking)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:263
- Brief: TNCH-11: View lifetime is tied to parent (parent_alive flag).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH11_ViewLifetimeTracking): n/a

#### `TEST(TensorContractHardening, TNCH12_MaxTensorElementsPositive)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:277
- Brief: TNCH-12: kMaxTensorElements is positive (contract sanity).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH12_MaxTensorElementsPositive): n/a

#### `TEST(TensorContractHardening, TNCH13_CompatibleDtypesAccepted)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:287
- Brief: TNCH-13: Same dtype (F32 op F32) is compatible.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH13_CompatibleDtypesAccepted): n/a

#### `TEST(TensorContractHardening, TNCH14_IncompatibleDtypesError)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:293
- Brief: TNCH-14: Incompatible dtypes (F32 op Int8) → DTYPE_INCOMPATIBLE.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH14_IncompatibleDtypesError): n/a

#### `TEST(TensorContractHardening, TNCH15_DtypeCompatibilityReflexive)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:301
- Brief: TNCH-15: areDtypesCompatible is reflexive (every dtype is compatible with itself).
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH15_DtypeCompatibilityReflexive): n/a

#### `TEST(TensorContractHardening, TNCH16_DtypeByteSizeCorrect)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:313
- Brief: TNCH-16: dtypeByteSize returns correct element sizes.
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH16_DtypeByteSizeCorrect): n/a

#### `TEST(TensorContractHardening, TNCH17_ProductionShapeValidationRejectsMismatch)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:324
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH17_ProductionShapeValidationRejectsMismatch): n/a

#### `TEST(TensorContractHardening, TNCH18_ProductionShapeValidationRejectsOverflow)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorContractHardening): n/a
  - `<unnamed>` (TNCH18_ProductionShapeValidationRejectsOverflow): n/a

#### `TEST(TensorObservabilityTest, EmitsPrometheusAndDetectsSloViolation)`
- Source: `tests/tensor/test_tensor_acceleration_observability.cpp`:74
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorObservabilityTest): n/a
  - `<unnamed>` (EmitsPrometheusAndDetectsSloViolation): n/a

#### `TEST(TensorSummaryTypesTest, AdapterSummaryCreation)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:410
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorSummaryTypesTest): n/a
  - `<unnamed>` (AdapterSummaryCreation): n/a

#### `TEST(TensorSummaryTypesTest, BaseSummaryMetadata)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:454
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorSummaryTypesTest): n/a
  - `<unnamed>` (BaseSummaryMetadata): n/a

#### `TEST(TensorSummaryTypesTest, PackageSummaryCreation)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:425
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorSummaryTypesTest): n/a
  - `<unnamed>` (PackageSummaryCreation): n/a

#### `TEST(TensorSummaryTypesTest, ShardSummaryCreation)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:440
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorSummaryTypesTest): n/a
  - `<unnamed>` (ShardSummaryCreation): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_01_ShardSummaryCreation)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:78
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_01_ShardSummaryCreation): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_02_MultipleSummariesDifferentSizes)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_02_MultipleSummariesDifferentSizes): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_03_FederatedAggregation)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:142
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_03_FederatedAggregation): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_04_ShardMetadataInFederated)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_04_ShardMetadataInFederated): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_05_SummaryFirstRoutingContext)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:196
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_05_SummaryFirstRoutingContext): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_06_MergingShardResults)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:219
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_06_MergingShardResults): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_07_EmptyShardScopes)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:268
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_07_EmptyShardScopes): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_08_ShardHealthMetadata)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:290
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_08_ShardHealthMetadata): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_09_CompressionMetrics)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:314
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_09_CompressionMetrics): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_10_ShardAwareClassification)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:340
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_10_ShardAwareClassification): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_11_AggregatedCandidateCounts)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:357
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_11_AggregatedCandidateCounts): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_12_CrossShardRetrievalFlow)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:406
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_12_CrossShardRetrievalFlow): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_13_ShardScopePrefixes)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:433
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_13_ShardScopePrefixes): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_14_TimestampMetadata)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:456
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_14_TimestampMetadata): n/a

#### `TEST_F(FederatedTensorSummariesTest, FS_15_FalseNegativeRiskMetrics)`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:479
- Brief: n/a
- Parameters:
  - `<unnamed>` (FederatedTensorSummariesTest): n/a
  - `<unnamed>` (FS_15_FalseNegativeRiskMetrics): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_01_InvalidAdapterReference)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:61
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_01_InvalidAdapterReference): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_02_OutOfBoundsIndexAccess)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:79
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_02_OutOfBoundsIndexAccess): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_03_StaleFingerprintNaN)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:97
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_03_StaleFingerprintNaN): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_04_SelfSimilarityComputationFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:114
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_04_SelfSimilarityComputationFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_05_NullTrainInComparison)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_05_NullTrainInComparison): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_06_ConcurrentModificationConflict)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_06_ConcurrentModificationConflict): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_07_BridgeRoutingFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:166
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_07_BridgeRoutingFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_08_AdapterCommunicationFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:183
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_08_AdapterCommunicationFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_09_InvalidDecompositionParameters)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:200
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_09_InvalidDecompositionParameters): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_10_KappaGateViolation)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:216
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_10_KappaGateViolation): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_11_ExportSerializationFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:233
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_11_ExportSerializationFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_12_ReplayDeserializationFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:249
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_12_ReplayDeserializationFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_13_PartialGraphLoss)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:265
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_13_PartialGraphLoss): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_14_OutOfMemoryDuringComputation)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:282
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_14_OutOfMemoryDuringComputation): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_15_ConcurrentMemoryExhaustion)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:299
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_15_ConcurrentMemoryExhaustion): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_16_MultipleConsecutiveOutOfBoundsAccesses)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:320
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_16_MultipleConsecutiveOutOfBoundsAccesses): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_17_RecoveryPathRetryLoop)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_17_RecoveryPathRetryLoop): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_18_FallbackPathAfterPrimaryFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:345
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_18_FallbackPathAfterPrimaryFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_19_DegradationPathPartialResults)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:357
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_19_DegradationPathPartialResults): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_20_FailClosedPathUnrecoverableError)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:368
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_20_FailClosedPathUnrecoverableError): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_21_StaleFingerprintAndConcurrentModification)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:380
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_21_StaleFingerprintAndConcurrentModification): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_22_SelfSimilarityAndKappaGateCombined)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:390
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_22_SelfSimilarityAndKappaGateCombined): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_23_AdapterCommunicationAndBridgeRoutingFailure)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:399
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_23_AdapterCommunicationAndBridgeRoutingFailure): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_24_LargeSerializationAndPartialLoss)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:408
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_24_LargeSerializationAndPartialLoss): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_25_InvalidAdapterAndOutOfBoundsCascading)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:417
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_25_InvalidAdapterAndOutOfBoundsCascading): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_26_NaNInfDetectionInFingerprint)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:428
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_26_NaNInfDetectionInFingerprint): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_27_ZeroRecoveryEntryEdgeCase)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:437
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_27_ZeroRecoveryEntryEdgeCase): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_28_MultipleMemoryAllocationFailures)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:445
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_28_MultipleMemoryAllocationFailures): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_29_ConcurrentModificationStressTest)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:460
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_29_ConcurrentModificationStressTest): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, TEDGE_30_FullRecoveryPathSimulation)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:474
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (TEDGE_30_FullRecoveryPathSimulation): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, ValidateDiagnosticMessageGeneration)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:499
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (ValidateDiagnosticMessageGeneration): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, ValidateErrorCodeMapping)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:505
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (ValidateErrorCodeMapping): n/a

#### `TEST_F(TensorEdgeCaseHandlerFixture, ValidateStatisticsTracking)`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:490
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorEdgeCaseHandlerFixture): n/a
  - `<unnamed>` (ValidateStatisticsTracking): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackAttemptCountIsBounded)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:378
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackAttemptCountIsBounded): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackChain)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:351
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackChain): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackDoesNotClaimTTTrainSuccess)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:419
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackDoesNotClaimTTTrainSuccess): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackRejectsMissingPayload)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:365
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackRejectsMissingPayload): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackRejectsSyntheticBuiltInResults)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:405
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackRejectsSyntheticBuiltInResults): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackUsesBuiltInTTResult)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:392
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionFallbackUsesBuiltInTTResult): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, CompressionGuardPreservesMeasuredFailure)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:230
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (CompressionGuardPreservesMeasuredFailure): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, ErrorHandlingRecovery)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:198
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (ErrorHandlingRecovery): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, FederatedShardSummarization)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:292
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (FederatedShardSummarization): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, FullEndToEndPipeline)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:438
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (FullEndToEndPipeline): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, FullPipelineWithRepositoryAndGraph)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:162
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (FullPipelineWithRepositoryAndGraph): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, PlanningPerformanceBaseline)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:490
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (PlanningPerformanceBaseline): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, RedundancyDetection)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:328
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (RedundancyDetection): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, RedundancyDetectionPerformanceBaseline)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:551
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (RedundancyDetectionPerformanceBaseline): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, RoutingStrategySelection)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:258
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (RoutingStrategySelection): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, SimilaritySearchPerformanceBaseline)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:522
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (SimilaritySearchPerformanceBaseline): n/a

#### `TEST_F(TensorMidLayerIntegrationTest, TenantIsolation)`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:465
- Brief: n/a
- Parameters:
  - `<unnamed>` (TensorMidLayerIntegrationTest): n/a
  - `<unnamed>` (TenantIsolation): n/a

#### `void expectUnsupportedCompression(const CompressionResult &result)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:54
- Brief: n/a
- Parameters:
  - `result` (const CompressionResult &): n/a

#### `std::optional< TensorErrorCode > mockDtypeCheck(TensorDtype a, TensorDtype b)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:127
- Brief: Validates dtype compatibility for binary ops.
- Parameters:
  - `a` (TensorDtype): n/a
  - `b` (TensorDtype): n/a

#### `std::optional< TensorErrorCode > mockReshapeValidate(const std::vector< std::size_t > &old_shape, const std::vector< std::size_t > &new_shape)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:78
- Brief: Validates a reshape: same element count required.
- Parameters:
  - `old_shape` (const std::vector< std::size_t > &): n/a
  - `new_shape` (const std::vector< std::size_t > &): n/a

#### `bool mockResultsAgree(float cpu_val, float gpu_val, double tol)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:121
- Brief: Simulates elementwise add with tolerance check.
- Parameters:
  - `cpu_val` (float): n/a
  - `gpu_val` (float): n/a
  - `tol` (double): n/a

#### `MockDevice mockSelectDevice(bool gpu_available)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:116
- Brief: n/a
- Parameters:
  - `gpu_available` (bool): n/a

#### `MockView mockSlice(MockTensor &parent, std::size_t offset, std::size_t count)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:110
- Brief: n/a
- Parameters:
  - `parent` (MockTensor &): n/a
  - `offset` (std::size_t): n/a
  - `count` (std::size_t): n/a

#### `std::size_t shapeProduct(const std::vector< std::size_t > &shape)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:69
- Brief: Computes the product of a shape vector (element count).
- Parameters:
  - `shape` (const std::vector< std::size_t > &): n/a

#### `std::string utcTimestamp(std::chrono::seconds offset=std::chrono::seconds{0})`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:35
- Brief: n/a
- Parameters:
  - `offset` (std::chrono::seconds): n/a

### themis::tensor::test::FederatedTensorSummariesTest

#### `void SetUp() override`
- Source: `tests/tensor/test_federated_tensor_summaries.cpp`:54
- Brief: n/a
- Parameters: none

### themis::tensor::test::MockTensor

#### `MockTensor(const MockTensor &)=delete`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (const MockTensor &): n/a

#### `MockTensor(std::size_t n)`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:95
- Brief: n/a
- Parameters:
  - `n` (std::size_t): n/a

#### `MockTensor & operator=(const MockTensor &)=delete`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:100
- Brief: n/a
- Parameters:
  - `<unnamed>` (const MockTensor &): n/a

#### `~MockTensor()`
- Source: `tests/tensor/test_tensor_contract_hardening_focused.cpp`:96
- Brief: n/a
- Parameters: none

### themis::tensor::test::RegistryTestCompressionStrategy

#### `RegistryTestCompressionStrategy(std::string strategy_name, std::shared_ptr< std::atomic< std::size_t > > call_count)`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:68
- Brief: n/a
- Parameters:
  - `strategy_name` (std::string): n/a
  - `call_count` (std::shared_ptr< std::atomic< std::size_t > >): n/a

#### `CompressionResult compress(const float *, std::size_t, const std::vector< size_t > &, const CompressionConfig &) const override`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:78
- Brief: Compress a candidate represented as a flat vector.
- Parameters:
  - `data` (const float *): Flat vector data (dim elements of float).
  - `dim` (std::size_t): Vector dimension.
  - `mode_sizes` (const std::vector< size_t > &): Tensor mode sizes (for reshape operations).
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Compression result with success flag and metrics.
- Details: data Flat vector data (dim elements of float). dim Vector dimension. mode_sizes Tensor mode sizes (for reshape operations). config Compression configuration parameters. Compression result with success flag and metrics.

#### `CompressionResult compressTTTrain(const storage::TTTrain &, const CompressionConfig &) const override`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:89
- Brief: Compress a Tensor-Train representation.
- Parameters:
  - `train` (const storage::TTTrain &): TT-format candidate.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Compression result.
- Details: train TT-format candidate. config Compression configuration parameters. Compression result.

#### `float estimateRatio(const float *, std::size_t, const CompressionConfig &) const override`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:98
- Brief: Estimate compression ratio without performing actual compression.
- Parameters:
  - `data` (const float *): Sample data (may be partial).
  - `dim` (std::size_t): Vector dimension.
  - `config` (const CompressionConfig &): Compression configuration parameters.
- Return: Estimated compression ratio.
- Details: data Sample data (may be partial). dim Vector dimension. config Compression configuration parameters. Estimated compression ratio.

#### `std::string name() const noexcept override`
- Source: `tests/tensor/test_tensor_mid_layer_abstractions.cpp`:74
- Brief: Get the name of this compression strategy.
- Parameters: none
- Return: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
- Details: Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").

### themis::tensor::test::TensorEdgeCaseHandlerFixture

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:28
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:32
- Brief: n/a
- Parameters: none

#### `TensorEdgeCaseHandlerFixture()`
- Source: `tests/tensor/test_tensor_bridge_edge_cases_focused.cpp`:26
- Brief: n/a
- Parameters: none

### themis::tensor::test::TensorMidLayerIntegrationTest

#### `void SetUp() override`
- Source: `tests/tensor/test_tensor_mid_layer_integration.cpp`:140
- Brief: n/a
- Parameters: none
